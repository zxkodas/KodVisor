// The packets go through two rings in the guest's memory, one for each direction. A ring is a list
// of small entries, and each one says where a piece of memory is. After the last entry comes the
// first one again. The guest moves the "tail" when it adds entries, and the card moves the "head"
// when it's done with one. Head and tail at the same place means that nothing is left to do.
#include "intel_card.h"
#include "network.h" // network_checksum

#include <string.h>

// The registers that do something here. The card also keeps the others, so the guest can read them.
enum {
    CONTROL = 0x0000,
    STATUS = 0x0008,
    WIRES = 0x0010, // to the EEPROM. The wires to the PHY are in CONTROL
    READ_EEPROM = 0x0014,
    USE_PHY = 0x0020,
    REASONS = 0x00C0,
    ADD_REASONS = 0x00C8,
    WANT = 0x00D0,
    DONT_WANT = 0x00D8,
    RECEIVE_CONTROL = 0x0100,
    SEND_CONTROL = 0x0400,
    RECEIVE_RING = 0x2800,
    SEND_RING = 0x3800,
    COUNTERS = 0x4000, // how many packets and so on. Ours always say 0
    COUNTERS_END = 0x4100,
    MAC = 0x5400
};

// In each ring, from its first register.
enum { RING_ADDRESS = 0, RING_ADDRESS_HIGH = 4, RING_SIZE = 8, RING_HEAD = 0x10, RING_TAIL = 0x18 };

#define RESET (1u << 26) // in CONTROL
#define PHY_CLOCK (1u << 21)
#define PHY_DATA (1u << 20)
#define PHY_DATA_TO_PHY (1u << 24)

#define WIRE_CLOCK 0x1 // in WIRES
#define WIRE_CHOSEN 0x2
#define WIRE_TO_EEPROM 0x4
#define WIRE_FROM_EEPROM 0x8
#define EEPROM_IS_THERE 0x100

// Newer cards of this family do the work with the wires themselves: the guest writes what it wants to
// READ_EEPROM or USE_PHY, and reads the answer there. The real 82543GC doesn't have these two, but
// ReactOS's driver uses them for all cards.
#define EEPROM_START 0x01
#define EEPROM_DONE 0x10
#define PHY_WRITES (1u << 26)
#define PHY_READS (1u << 27)
#define PHY_DONE (1u << 28)
#define PHY_FAILED (1u << 30)

#define CABLE_IS_IN 0x83 // in STATUS: with 1000 Mbit per second, in both directions
#define IS_ON 0x2 // in RECEIVE_CONTROL and SEND_CONTROL
#define BIGGER_BUFFERS (1u << 25) // in RECEIVE_CONTROL: 16 times as big
#define WITHOUT_CHECK (1u << 26)  // leaves out the 4 check bytes at the end of each packet
#define MAC_IS_VALID (1u << 31)

#define REASON_SENT 0x01
#define REASON_ALL_SENT 0x02
#define REASON_CABLE 0x04
#define REASON_NO_ROOM 0x40
#define REASON_RECEIVED 0x80

#define ENTRY_SIZE 16
#define SMALLEST_PACKET 60 // a real network fills shorter ones with zeros
#define CHECK_SIZE 4

static uint32_t *at(IntelCard *card, uint32_t offset)
{
    return &card->registers[offset / 4];
}

static void restart(IntelCard *card)
{
    memset(card->registers, 0, sizeof(card->registers));
    *at(card, STATUS) = CABLE_IS_IN;
    const uint16_t *words = card->eeprom.words;
    *at(card, MAC) = words[0] | (uint32_t)words[1] << 16;
    *at(card, MAC + 4) = words[2] | MAC_IS_VALID;
    card->wanted = 0;
    card->reasons = REASON_CABLE; // it was plugged in
    card->packet_size = 0;
    card->sums_wanted = 0;
}

void intel_card_init(IntelCard *card, uint8_t *memory, size_t memory_size, const uint8_t *mac,
                     void *context, void (*send)(void *context, const uint8_t *packet, size_t size))
{
    card->memory = memory;
    card->memory_size = memory_size;
    card->context = context;
    card->send = send;
    eeprom_init(&card->eeprom, mac, INTEL_CARD_VENDOR, INTEL_CARD_DEVICE);
    phy_init(&card->phy);
    restart(card);
}

// Finds a piece of the guest's memory. The guest chose the address, so it may be wrong. Then this
// returns NULL.
static uint8_t *guest_memory(const IntelCard *card, uint64_t address, size_t size)
{
    if (address > card->memory_size || size > card->memory_size - address) return NULL;
    return card->memory + address;
}

static uint64_t read_number(const uint8_t *from, size_t size)
{
    uint64_t value = 0;
    memcpy(&value, from, size);
    return value;
}

// The entry at the head of a ring, or NULL if there is none.
static uint8_t *next_entry(IntelCard *card, uint32_t ring)
{
    uint32_t head = *at(card, ring + RING_HEAD), count = *at(card, ring + RING_SIZE) / ENTRY_SIZE;
    if (head == *at(card, ring + RING_TAIL) || head >= count) return NULL;
    uint64_t start = *at(card, ring + RING_ADDRESS) | (uint64_t)*at(card, ring + RING_ADDRESS_HIGH) << 32;
    return guest_memory(card, start + (uint64_t)head * ENTRY_SIZE, ENTRY_SIZE);
}

static void move_head(IntelCard *card, uint32_t ring)
{
    uint32_t count = *at(card, ring + RING_SIZE) / ENTRY_SIZE;
    uint32_t *head = at(card, ring + RING_HEAD);
    *head = *head + 1 < count ? *head + 1 : 0;
}

// --- Sending ---

// An entry of the send ring:
// 0   the address of the piece (8 bytes)
// 8   its size (2 bytes, or 20 bits in a newer entry)
// 10  only in an old one: where a checksum goes, counted from the start of the packet
// 11  orders, see below
// 12  "done", which the card writes
// 13  old: where the checksum starts. New: which checksums to add
#define PACKET_ENDS 0x01
#define ADD_CHECKSUM 0x04  // only in an old entry
#define SAY_DONE 0x08
#define IS_NEW 0x20
#define DONE 0x01
#define IS_DATA 0x10 // in byte 10 of a new entry. Otherwise it says where the checksums are

#define SUM_IP 0x01 // in byte 13 of a new entry
#define SUM_CONTENT 0x02

// Adds up a part of the packet and writes the result into it. An end of 0 means the end of the
// packet. The guest has already put the part of the sum there that isn't in these bytes.
static void add_checksum(IntelCard *card, size_t start, size_t place, size_t end)
{
    size_t size = card->packet_size;
    if (end && end + 1 < size) size = end + 1;
    if (start >= size || place + 2 > card->packet_size) return;
    uint16_t sum = network_checksum(card->packet + start, size - start);
    card->packet[place] = (uint8_t)(sum >> 8);
    card->packet[place + 1] = (uint8_t)sum;
}

// "sums" is a whole entry of the ring: for the IP header, the start, place and end of its checksum
// (1, 1 and 2 bytes), and the same for what is inside.
static void fill_checksums(IntelCard *card)
{
    const uint8_t *sums = card->sums;
    if (card->sums_wanted & SUM_IP) add_checksum(card, sums[0], sums[1], read_number(sums + 2, 2));
    if (card->sums_wanted & SUM_CONTENT) add_checksum(card, sums[4], sums[5], read_number(sums + 6, 2));
}

static void add_piece(IntelCard *card, uint64_t address, size_t size)
{
    size_t room = sizeof(card->packet) - card->packet_size;
    if (size > room) size = room; // too long. It won't be sent
    const uint8_t *piece = guest_memory(card, address, size);
    if (piece) memcpy(card->packet + card->packet_size, piece, size);
    else size = room;
    card->packet_size += size;
}

static void end_packet(IntelCard *card, const uint8_t *entry)
{
    if (entry[11] & IS_NEW) fill_checksums(card);
    else if (entry[11] & ADD_CHECKSUM) add_checksum(card, entry[13], entry[10], 0);
    if (card->packet_size && card->packet_size <= INTEL_CARD_MAX_PACKET) {
        card->send(card->context, card->packet, card->packet_size);
    }
    card->packet_size = 0;
    card->sums_wanted = 0;
}

static void send_packets(IntelCard *card)
{
    if (!(*at(card, SEND_CONTROL) & IS_ON)) return;
    uint8_t *entry;
    bool has_sent = false;
    while ((entry = next_entry(card, SEND_RING)) != NULL) {
        uint8_t orders = entry[11];
        if ((orders & IS_NEW) && !(entry[10] & IS_DATA)) {
            memcpy(card->sums, entry, sizeof(card->sums)); // for the packets after it
        } else {
            uint32_t size = (uint32_t)read_number(entry + 8, 4) & (orders & IS_NEW ? 0xFFFFF : 0xFFFF);
            if ((orders & IS_NEW) && !card->packet_size) card->sums_wanted = entry[13];
            add_piece(card, read_number(entry, 8), size);
            if (orders & PACKET_ENDS) end_packet(card, entry);
        }
        if (orders & SAY_DONE) {
            entry[12] |= DONE;
            card->reasons |= REASON_SENT;
        }
        move_head(card, SEND_RING);
        has_sent = true;
    }
    if (has_sent) card->reasons |= REASON_ALL_SENT;
}

// --- Receiving ---

// An entry of the receive ring: the address of an empty piece (8 bytes), and then the card writes
// how many bytes it used (2), a checksum (2), and what happened (1).
#define LAST_PIECE 0x02
#define NO_CHECKSUM 0x04 // "check the packet yourself"

static size_t buffer_size(IntelCard *card)
{
    uint32_t control = *at(card, RECEIVE_CONTROL);
    size_t size = (size_t)2048 >> (control >> 16 & 3);
    return control & BIGGER_BUFFERS ? size * 16 : size;
}

bool intel_card_receive(IntelCard *card, const uint8_t *packet, size_t size)
{
    uint8_t bytes[INTEL_CARD_MAX_PACKET + CHECK_SIZE] = {0};
    uint32_t control = *at(card, RECEIVE_CONTROL);
    if (!(control & IS_ON) || size > INTEL_CARD_MAX_PACKET) return false;
    memcpy(bytes, packet, size);
    if (size < SMALLEST_PACKET) size = SMALLEST_PACKET;
    if (!(control & WITHOUT_CHECK)) size += CHECK_SIZE; // zeros. Guests only cut them off

    // Is there room for all of it? Half a packet would be useless.
    size_t room = buffer_size(card);
    uint32_t count = *at(card, RECEIVE_RING + RING_SIZE) / ENTRY_SIZE;
    uint32_t head = *at(card, RECEIVE_RING + RING_HEAD), tail = *at(card, RECEIVE_RING + RING_TAIL);
    uint32_t free = !count || head >= count || tail >= count ? 0 : (tail + count - head) % count;
    if (free * room < size) {
        card->reasons |= REASON_NO_ROOM;
        return false;
    }
    for (size_t done = 0; done < size;) {
        uint8_t *entry = next_entry(card, RECEIVE_RING);
        if (!entry) return false; // the ring is outside the memory
        size_t part = size - done < room ? size - done : room;
        uint8_t *buffer = guest_memory(card, read_number(entry, 8), part);
        if (buffer) memcpy(buffer, bytes + done, part);
        done += part;
        memset(entry + 8, 0, ENTRY_SIZE - 8);
        memcpy(entry + 8, &(uint16_t){(uint16_t)part}, 2);
        entry[12] = DONE | NO_CHECKSUM | (done == size ? LAST_PIECE : 0);
        move_head(card, RECEIVE_RING);
    }
    card->reasons |= REASON_RECEIVED;
    return true;
}

// --- The registers ---

bool intel_card_is_calling(const IntelCard *card)
{
    return (card->reasons & card->wanted) != 0;
}

uint32_t intel_card_read(IntelCard *card, uint32_t offset)
{
    offset &= ~3u;
    if (offset >= sizeof(card->registers) || (offset >= COUNTERS && offset < COUNTERS_END)) return 0;
    uint32_t value = *at(card, offset);
    switch (offset) {
    case CONTROL:
        if (value & PHY_DATA_TO_PHY) return value;
        return (value & ~PHY_DATA) | (card->phy.output ? PHY_DATA : 0);
    case WIRES:
        return (value & ~WIRE_FROM_EEPROM) | EEPROM_IS_THERE | (card->eeprom.output ? WIRE_FROM_EEPROM : 0);
    case REASONS:
        value = card->reasons;
        card->reasons = 0; // reading them means "I've seen them"
        return value;
    case WANT: return card->wanted;
    default: return value;
    }
}

// The value is in the lower half. Then come 5 bits for the register, and 5 for which PHY.
static uint32_t use_phy(IntelCard *card, uint32_t order)
{
    int number = order >> 16 & 31;
    if ((order >> 21 & 31) != PHY_NUMBER) return order | PHY_DONE | PHY_FAILED;
    if (order & PHY_WRITES) phy_write(&card->phy, number, (uint16_t)order);
    if (order & PHY_READS) order = (order & 0xFFFF0000) | card->phy.registers[number];
    return order | PHY_DONE;
}

void intel_card_write(IntelCard *card, uint32_t offset, uint32_t value)
{
    offset &= ~3u;
    if (offset >= sizeof(card->registers)) return;
    switch (offset) {
    case CONTROL:
        if (value & RESET) {
            restart(card);
            value &= ~RESET; // it's done at once
        }
        phy_use(&card->phy, value & PHY_CLOCK, value & PHY_DATA_TO_PHY, value & PHY_DATA);
        break;
    case STATUS: return; // the guest can't change it
    case WIRES:
        eeprom_use(&card->eeprom, value & WIRE_CHOSEN, value & WIRE_CLOCK, value & WIRE_TO_EEPROM);
        break;
    case READ_EEPROM: // the word is in the second byte, and the answer goes to the upper half
        if (value & EEPROM_START) {
            value = (value & 0xFF00) | EEPROM_DONE
                  | (uint32_t)card->eeprom.words[(value >> 8) % EEPROM_WORDS] << 16;
        }
        break;
    case USE_PHY: value = use_phy(card, value); break;
    case REASONS: card->reasons &= ~value; return;
    case ADD_REASONS: card->reasons |= value; return;
    case WANT: card->wanted |= value; return;
    case DONT_WANT: card->wanted &= ~value; return;
    }
    *at(card, offset) = value;
    if (offset == SEND_RING + RING_TAIL || offset == SEND_CONTROL) send_packets(card);
}

uint32_t intel_card_read_port(IntelCard *card, uint16_t port)
{
    return port < 4 ? card->port_offset : intel_card_read(card, card->port_offset);
}

void intel_card_write_port(IntelCard *card, uint16_t port, uint32_t value)
{
    if (port < 4) card->port_offset = value;
    else intel_card_write(card, card->port_offset, value);
}
