#include "intel_wires.h"

// --- The EEPROM ---

// A request is a 1, the order, and the number of a word.
#define ORDER_BITS 2
#define WORD_BITS 6
#define REQUEST_BITS (1 + ORDER_BITS + WORD_BITS)
#define ORDER_READ 2

// Positions in it.
#define CARD_SETTINGS 0x0A
#define CHECK_WORD 0x3F
#define CHECK_SUM 0xBABA // all words together must give this

void eeprom_init(Eeprom *eeprom, const uint8_t *mac, uint16_t vendor, uint16_t device)
{
    *eeprom = (Eeprom){.output = true};
    uint16_t *words = eeprom->words;
    for (int i = 0; i < 3; i++) words[i] = (uint16_t)(mac[i * 2] | mac[i * 2 + 1] << 8);
    words[CARD_SETTINGS] = 0x4408; // what Intel writes there for this card
    words[CARD_SETTINGS + 1] = words[CARD_SETTINGS + 3] = device;
    words[CARD_SETTINGS + 2] = words[CARD_SETTINGS + 4] = vendor;
    uint16_t sum = 0;
    for (int i = 0; i < CHECK_WORD; i++) sum += words[i];
    words[CHECK_WORD] = (uint16_t)(CHECK_SUM - sum);
}

void eeprom_use(Eeprom *eeprom, bool chosen, bool clock, bool input)
{
    bool goes_up = clock && !eeprom->clock;
    eeprom->clock = clock;
    if (!chosen) {
        eeprom->request = 0;
        eeprom->left = 0;
        eeprom->output = true; // "I'm not busy"
        return;
    }
    if (!goes_up) return;
    if (eeprom->left) {
        eeprom->left--;
        eeprom->output = eeprom->words[eeprom->word] >> eeprom->left & 1;
        if (!eeprom->left) { // whoever goes on gets the next word
            eeprom->word = (eeprom->word + 1) % EEPROM_WORDS;
            eeprom->left = 16;
        }
        return;
    }
    eeprom->request = eeprom->request << 1 | input; // the 0s before the first 1 change nothing
    if (!(eeprom->request >> (REQUEST_BITS - 1))) return;
    // Nobody needs to write there, so other orders do nothing.
    if ((eeprom->request >> WORD_BITS & 3) == ORDER_READ) {
        eeprom->word = eeprom->request % EEPROM_WORDS;
        eeprom->left = 16;
        eeprom->output = false; // a 0 comes before the answer
    }
    eeprom->request = 0;
}

// --- The PHY ---

// A request starts with many 1s. Then come 2 bits for the start (01), 2 for the order, 5 for which
// PHY and 5 for which register. When the guest writes, 2 more bits and the 16 of the value follow.
#define PHY_ASK_BITS 14
#define PHY_WRITE_BITS 32
#define PHY_READ 2
#define PHY_WRITE 1

enum { CONTROL = 0, STATUS = 1, MAKER = 2, OUR_SPEEDS = 4, THEIR_SPEEDS = 5, OUR_GIGABIT = 9,
       THEIR_GIGABIT = 10, MORE_STATUS = 15, CABLE_STATUS = 17 };

#define CONTROL_ORDERS 0x8200 // "reset" and "talk with the other side again". They're done at once

void phy_init(Phy *phy)
{
    *phy = (Phy){.output = true};
    uint16_t *registers = phy->registers;
    registers[CONTROL] = 0x1140;         // 1000 Mbit per second, in both directions at once
    registers[STATUS] = 0x796D;          // the cable is plugged in, and both sides agreed
    registers[MAKER] = 0x0141;           // Marvell's 88E1000
    registers[MAKER + 1] = 0x0C50;
    registers[OUR_SPEEDS] = 0x01E1;      // everything up to 100 Mbit per second
    registers[THEIR_SPEEDS] = 0x45E1;
    registers[OUR_GIGABIT] = 0x0300;     // and 1000
    registers[THEIR_GIGABIT] = 0x7C00;
    registers[MORE_STATUS] = 0x3000;
    registers[CABLE_STATUS] = 0xAC00;    // what they agreed on: 1000, in both directions
}

void phy_write(Phy *phy, int number, uint16_t value)
{
    if (number == CONTROL) {
        if (value & 0x8000) {
            bool clock = phy->clock;
            phy_init(phy);
            phy->clock = clock;
        }
        phy->registers[CONTROL] = value & ~CONTROL_ORDERS;
        return;
    }
    // The others say what the PHY is and found out, so the guest can't change them.
    bool is_fixed = (number >= STATUS && number <= MAKER + 1) || number == THEIR_SPEEDS
                 || number == THEIR_GIGABIT || number == MORE_STATUS || number == CABLE_STATUS;
    if (!is_fixed) phy->registers[number] = value;
}

void phy_use(Phy *phy, bool clock, bool to_phy, bool input)
{
    bool goes_up = clock && !phy->clock;
    phy->clock = clock;
    if (!goes_up) return;
    if (!to_phy) {
        if (!phy->answer) return;
        // The first step only gives the wire from one side to the other.
        int bit = 17 - phy->answer;
        int number = phy->request & 31;
        if (bit < 16 && bit >= 0) {
            phy->output = !phy->is_ours || (phy->registers[number] >> bit & 1);
        }
        phy->answer = bit > 0 ? phy->answer + 1 : 0;
        if (!phy->answer) phy->count = 0;
        return;
    }
    phy->answer = 0; // the guest stopped listening
    if (phy->count == 0) {
        if (input) return; // still before the start
        phy->request = 0;
    }
    phy->request = phy->request << 1 | input;
    phy->count++;
    if (phy->count == PHY_ASK_BITS) {
        phy->is_ours = (phy->request >> 5 & 31) == PHY_NUMBER;
        if ((phy->request >> 10 & 3) == PHY_READ) {
            phy->answer = 1;
            phy->count = 0;
        }
    } else if (phy->count == PHY_WRITE_BITS) {
        if (phy->is_ours) phy_write(phy, phy->request >> 18 & 31, (uint16_t)phy->request);
        phy->count = 0;
    }
}
