// Tests the Intel network card alone. The test plays the part of the guest, and does what Intel's
// own drivers do: it reads the EEPROM and the PHY wire by wire, and fills the two rings.
#include "intel_card.h"
#include "network.h"
#include "tests.h"

#include <string.h>

// Where things are in the fake guest's memory.
#define SEND_RING 0x1000
#define RECEIVE_RING 0x2000
#define ENTRIES 8
#define BUFFER(number) (0x4000 + 0x800 * (number))

static uint8_t memory[0x10000];
static IntelCard card;
static uint8_t sent[1600]; // the last packet that came out of the card
static size_t sent_size;
static int sent_count;
static const uint8_t mac[6] = {2, 1, 3, 5, 7, 9};

static void keep_packet(void *context, const uint8_t *packet, size_t size)
{
    (void)context;
    memcpy(sent, packet, size);
    sent_size = size;
    sent_count++;
}

static void write_number(size_t address, uint64_t value, size_t size)
{
    memcpy(memory + address, &value, size);
}

// --- The wires ---

// Moves the clock up and down, and returns what the EEPROM says in between.
static int eeprom_step(int bit)
{
    uint32_t wires = 0x2 | (bit ? 0x4 : 0);
    intel_card_write(&card, 0x10, wires);
    intel_card_write(&card, 0x10, wires | 1);
    int answer = intel_card_read(&card, 0x10) >> 3 & 1;
    intel_card_write(&card, 0x10, wires);
    return answer;
}

static uint16_t read_eeprom(int word)
{
    int request = 0x6 << 6 | word; // a 1, "read" and the word
    for (int i = 8; i >= 0; i--) eeprom_step(request >> i & 1);
    uint16_t value = 0;
    for (int i = 0; i < 16; i++) value = (uint16_t)(value << 1 | eeprom_step(0));
    intel_card_write(&card, 0x10, 0); // not chosen anymore
    intel_card_write(&card, 0x10, 1);
    intel_card_write(&card, 0x10, 0);
    return value;
}

static void phy_send(uint32_t bits, int count)
{
    for (int i = count - 1; i >= 0; i--) {
        uint32_t wires = 1u << 24 | 1u << 25 | (bits >> i & 1) << 20;
        intel_card_write(&card, 0, wires);
        intel_card_write(&card, 0, wires | 1u << 21);
        intel_card_write(&card, 0, wires);
    }
}

static int phy_step(void)
{
    intel_card_write(&card, 0, 1u << 25 | 1u << 21);
    int answer = intel_card_read(&card, 0) >> 20 & 1;
    intel_card_write(&card, 0, 1u << 25);
    return answer;
}

static uint16_t read_phy(int phy, int number)
{
    phy_send(0xFFFFFFFF, 32);
    phy_send(1 << 12 | 2 << 10 | phy << 5 | number, 14);
    phy_step();
    uint16_t value = 0;
    for (int i = 0; i < 16; i++) value = (uint16_t)(value << 1 | phy_step());
    phy_step();
    return value;
}

static void write_phy(int number, uint16_t value)
{
    phy_send(0xFFFFFFFF, 32);
    phy_send(1u << 30 | 1u << 28 | 1u << 23 | (uint32_t)number << 18 | 2u << 16 | value, 32);
}

static void test_wires(void)
{
    CHECK(read_eeprom(0), 0x0102); // the MAC, the lower byte first
    CHECK(read_eeprom(2), 0x0907);
    CHECK(read_eeprom(0x0D), INTEL_CARD_DEVICE);
    uint16_t sum = 0;
    for (int i = 0; i < 64; i++) sum += read_eeprom(i);
    CHECK(sum, 0xBABA);

    CHECK(read_phy(1, 2), 0x0141); // Marvell
    CHECK(read_phy(1, 3), 0x0C50);
    CHECK(read_phy(1, 1) & 0x24, 0x24); // the cable is in, and both sides agreed
    CHECK(read_phy(2, 2), 0xFFFF); // nobody is there
    write_phy(4, 0x1234);
    write_phy(2, 0x1234); // this one says who made it
    CHECK(read_phy(1, 4), 0x1234);
    CHECK(read_phy(1, 2), 0x0141);
    write_phy(0, 0x9200); // reset. It's done at once
    CHECK(read_phy(1, 0), 0x1000);
    CHECK(read_phy(1, 4), 0x01E1);

    // The newer way, without wires.
    intel_card_write(&card, 0x14, 2 << 8 | 1);
    CHECK(intel_card_read(&card, 0x14), 0x09070210);
    intel_card_write(&card, 0x20, 1u << 26 | 1 << 21 | 4 << 16 | 0x5678);
    CHECK(read_phy(1, 4), 0x5678);
    intel_card_write(&card, 0x20, 1u << 27 | 1 << 21 | 4 << 16);
    CHECK(intel_card_read(&card, 0x20), 0x18245678);
    intel_card_write(&card, 0x20, 1u << 27 | 2 << 21 | 4 << 16);
    CHECK(intel_card_read(&card, 0x20) >> 30, 1); // nobody is there
}

// --- The packets ---

static void start_card(void)
{
    memset(memory, 0, sizeof(memory));
    sent_count = 0;
    intel_card_init(&card, memory, sizeof(memory), mac, NULL, keep_packet);
    intel_card_write(&card, 0x3800, SEND_RING);
    intel_card_write(&card, 0x3808, ENTRIES * 16);
    intel_card_write(&card, 0x400, 2);
    for (int i = 0; i < ENTRIES; i++) write_number(RECEIVE_RING + i * 16, BUFFER(i), 8);
    intel_card_write(&card, 0x2800, RECEIVE_RING);
    intel_card_write(&card, 0x2808, ENTRIES * 16);
    intel_card_write(&card, 0x100, 2);
    intel_card_read(&card, 0xC0); // forget that the cable was plugged in
}

static void put_entry(int number, uint64_t first, uint64_t second)
{
    write_number(SEND_RING + number * 16, first, 8);
    write_number(SEND_RING + number * 16 + 8, second, 8);
}

static void test_sending(void)
{
    start_card();
    CHECK(intel_card_read(&card, 0x5400), 0x05030102); // it knows its MAC
    CHECK(intel_card_read(&card, 0x5404), 0x80000907);
    CHECK(intel_card_read(&card, 8) & 2, 2);

    // One packet in two pieces. The orders are in the highest byte of the lower half: 1 is "the
    // packet ends", and 8 is "say when it's done".
    memcpy(memory + BUFFER(0), "Hello, ", 7);
    memcpy(memory + BUFFER(1), "network", 7);
    put_entry(0, BUFFER(0), 7);
    put_entry(1, BUFFER(1), 7 | 0x09ull << 24);
    intel_card_write(&card, 0x3818, 1); // only the first piece
    CHECK(sent_count, 0);
    CHECK(intel_card_read(&card, 0x3810), 1);
    intel_card_write(&card, 0x3818, 2);
    CHECK(sent_count, 1);
    CHECK(sent_size, 14);
    CHECK(memcmp(sent, "Hello, network", 14), 0);
    CHECK(memory[SEND_RING + 12], 0);
    CHECK(memory[SEND_RING + 16 + 12], 1); // done

    // It only calls if the guest wants to know. Reading the reasons ends the call.
    CHECK(intel_card_is_calling(&card), false);
    intel_card_write(&card, 0xD0, 1);
    CHECK(intel_card_is_calling(&card), true);
    CHECK(intel_card_is_calling(&card), true);
    CHECK(intel_card_read(&card, 0xC0), 3);
    CHECK(intel_card_is_calling(&card), false);
    CHECK(intel_card_read(&card, 0xD0), 1);
    intel_card_write(&card, 0xD8, 1);
    CHECK(intel_card_read(&card, 0xD0), 0);

    // Around the end of the ring.
    for (int i = 0; i < 20; i++) {
        put_entry((2 + i) % ENTRIES, BUFFER(0), 7 | 0x01ull << 24);
        intel_card_write(&card, 0x3818, (3 + i) % ENTRIES);
    }
    CHECK(sent_count, 21);

    // What a broken guest may do: a tail past the end of the ring, too long, outside the memory.
    intel_card_write(&card, 0x3818, ENTRIES);
    intel_card_write(&card, 0x3818, 0xFFFFFFFF);
    CHECK(sent_count, 21);
    CHECK(intel_card_read(&card, 0x3810), 22 % ENTRIES); // it waits for a better tail
    int next = 22 % ENTRIES;
    put_entry(next, BUFFER(0), 1515 | 0x01ull << 24);
    put_entry(next + 1, 0xFFFFFFFFFFFFFFF0, 100 | 0x01ull << 24);
    intel_card_write(&card, 0x3818, 0);
    CHECK(sent_count, 21);
    CHECK(intel_card_read(&card, 0x3810), 0);
    intel_card_write(&card, 0x3800, 0xFFFFFFF0);
    intel_card_write(&card, 0x3818, 5);
    CHECK(sent_count, 21);
}

// The guest lets the card add the checksums: first an entry that says where, then the packet.
static void test_checksums(void)
{
    start_card();
    uint8_t *packet = memory + BUFFER(0);
    for (int i = 0; i < 60; i++) packet[i] = (uint8_t)(i * 37);
    packet[24] = packet[25] = packet[50] = packet[51] = 0;
    // The IP header is at 14 to 33, with its checksum at 24. The rest starts at 34, with its
    // checksum at 50, and goes to the end.
    put_entry(0, 14 | 24 << 8 | 33 << 16 | 34ull << 32 | 50ull << 40, 0x20ull << 24);
    put_entry(1, BUFFER(0), 60 | 0x31ull << 20 | 0x20ull << 24 | 0x03ull << 40);
    intel_card_write(&card, 0x3818, 2);
    CHECK(sent_count, 1);
    CHECK(sent_size, 60);
    CHECK(network_checksum(sent + 14, 20), 0); // a good sum gives 0
    CHECK(network_checksum(sent + 34, 26), 0);
    CHECK(sent[24] || sent[25], true);

    // The next one uses the same places, but only wants the first sum.
    put_entry(2, BUFFER(0), 60 | 0x31ull << 20 | 0x20ull << 24 | 0x01ull << 40);
    intel_card_write(&card, 0x3818, 3);
    CHECK(network_checksum(sent + 14, 20), 0);
    CHECK(sent[50] || sent[51], false);

    // The old way: one sum, from byte 34 to the end.
    put_entry(3, BUFFER(0), 60 | 50 << 16 | 0x05ull << 24 | 34ull << 40);
    intel_card_write(&card, 0x3818, 4);
    CHECK(sent_count, 3);
    CHECK(network_checksum(sent + 34, 26), 0);
    CHECK(sent[24] || sent[25], false);
}

static void test_receiving(void)
{
    static uint8_t packet[1514];
    for (int i = 0; i < sizeof(packet); i++) packet[i] = (uint8_t)(i * 7 + 1);
    start_card();
    CHECK(intel_card_receive(&card, packet, 100), false); // no empty piece yet
    CHECK(intel_card_read(&card, 0xC0), 0x40);
    intel_card_write(&card, 0x2818, 3);
    CHECK(intel_card_receive(&card, packet, 1514), true);
    CHECK(memcmp(memory + BUFFER(0), packet, 1514), 0);
    CHECK(memory[RECEIVE_RING + 8] | memory[RECEIVE_RING + 9] << 8, 1518); // with the check bytes
    CHECK(memory[RECEIVE_RING + 12], 7); // done, the last piece, without a checksum
    CHECK(intel_card_read(&card, 0xC0), 0x80);

    // A short one gets longer, and with this setting the 4 check bytes are left out.
    memset(memory + BUFFER(1), 0xEE, 100);
    intel_card_write(&card, 0x100, 2 | 1u << 26);
    CHECK(intel_card_receive(&card, packet, 42), true);
    CHECK(memory[RECEIVE_RING + 16 + 8], 60);
    CHECK(memory[BUFFER(1) + 41], packet[41]);
    CHECK(memory[BUFFER(1) + 42], 0);
    CHECK(memory[BUFFER(1) + 60], 0xEE);

    // Pieces of 256 bytes: the packet needs 2 of them, but there is only 1.
    intel_card_write(&card, 0x100, 2 | 1u << 26 | 3 << 16);
    CHECK(intel_card_receive(&card, packet, 300), false);
    intel_card_write(&card, 0x2818, 4);
    CHECK(intel_card_receive(&card, packet, 300), true);
    CHECK(memcmp(memory + BUFFER(2), packet, 256), 0);
    CHECK(memcmp(memory + BUFFER(3), packet + 256, 44), 0);
    CHECK(memory[RECEIVE_RING + 2 * 16 + 12], 5); // more comes
    CHECK(memory[RECEIVE_RING + 3 * 16 + 12], 7);

    intel_card_write(&card, 0x2818, 2);
    intel_card_write(&card, 0x100, 0);
    CHECK(intel_card_receive(&card, packet, 100), false); // it's off
    // After a reset, the card has forgotten the rings, but not its MAC.
    intel_card_write(&card, 0, 1u << 26);
    CHECK(intel_card_read(&card, 0) >> 26 & 1, 0);
    CHECK(intel_card_read(&card, 0x2800), 0);
    CHECK(intel_card_read(&card, 0x5400), 0x05030102);
    CHECK(intel_card_read(&card, 0x1FFFC), 0); // a register that nobody has
    intel_card_write(&card, 0x1FFFC, 1);
    // Through the ports.
    intel_card_write_port(&card, 0, 0x5400);
    CHECK(intel_card_read_port(&card, 4), 0x05030102);
    intel_card_write_port(&card, 4, 0x11223344);
    CHECK(intel_card_read(&card, 0x5400), 0x11223344);
    CHECK(intel_card_read_port(&card, 0), 0x5400);
}

void test_intel_card(void)
{
    start_card();
    test_wires();
    test_sending();
    test_checksums();
    test_receiving();
}
