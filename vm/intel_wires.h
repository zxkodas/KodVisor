// Two small chips next to the Intel network card (intel_card.h), which the guest reaches in an old
// and slow way: it moves single wires up and down, by writing bits to a register of the card.
//
// The EEPROM is a memory of 64 words of 2 bytes that stays without power. It has the card's MAC.
// The PHY is the part that is connected to the cable. The guest asks it if the cable is plugged in,
// and how fast it is.
//
// Each has a "clock" wire. Whenever it goes up, one bit goes through the data wire.
#ifndef INTEL_WIRES_H
#define INTEL_WIRES_H

#include <stdbool.h>
#include <stdint.h>

#define EEPROM_WORDS 64
#define PHY_REGISTERS 32
#define PHY_NUMBER 1 // several could share the wires. Intel's cards always have theirs at 1

typedef struct {
    uint16_t words[EEPROM_WORDS];
    bool clock;       // how the wire was
    uint32_t request; // the bits that came, after a first 1
    int left;         // bits of the answer that the guest hasn't read yet
    int word;         // where they come from
    bool output;      // the wire from the EEPROM to the card
} Eeprom;

// "mac" has 6 bytes. "vendor" and "device" are the card's PCI numbers.
void eeprom_init(Eeprom *eeprom, const uint8_t *mac, uint16_t vendor, uint16_t device);
// The guest changed the wires. "chosen": the EEPROM only listens while this one is up.
void eeprom_use(Eeprom *eeprom, bool chosen, bool clock, bool input);

typedef struct {
    uint16_t registers[PHY_REGISTERS];
    bool clock;
    uint32_t request;
    int count;   // of its bits. 0: we wait for the start
    int answer;  // the step of the answer, or 0
    bool is_ours; // the guest asks this PHY, and not one with another number
    bool output;
} Phy;

void phy_init(Phy *phy);
void phy_write(Phy *phy, int number, uint16_t value); // some registers never change
// "to_phy": the guest sends "input". Otherwise it listens, and reads "output".
void phy_use(Phy *phy, bool clock, bool to_phy, bool input);

#endif
