// Tests the network card and the gateway alone. The test plays the part of the guest: it
// writes the lists in memory, as Linux's driver does.
#include "netcard.h"
#include "network.h"
#include "tests.h"

#include <string.h>

// --- Fake guest ---

// Where the lists and the buffers are in its memory.
#define QUEUE_SIZE 4
#define LISTS(queue) (0x1000 * ((queue) + 1))
#define AVAILABLE 0x400 // counted from LISTS
#define USED 0x800
#define BUFFER(number) (0x4000 + 0x800 * (number))
#define HEADER 12

static uint8_t memory[0x8000];
static NetCard card;
static Network network;
static uint8_t sent[1600]; // the last packet that came out of the card
static size_t sent_size;
static int sent_count;

static void write_number(size_t address, uint64_t value, size_t size)
{
    memcpy(memory + address, &value, size);
}

static uint64_t read_number(size_t address, size_t size)
{
    uint64_t value = 0;
    memcpy(&value, memory + address, size);
    return value;
}

static bool keep_packet(void *context, const uint8_t *packet, size_t size)
{
    (void)context;
    memcpy(sent, packet, size);
    sent_size = size;
    sent_count++;
    return true;
}

static void write_card(uint64_t offset, uint32_t value)
{
    netcard_write(&card, offset, 4, value);
}

// The setup that the standard asks for.
static void start_card(void)
{
    memset(memory, 0, sizeof(memory));
    sent_count = 0;
    netcard_init(&card, memory, sizeof(memory), NULL, keep_packet);
    write_card(0x70, 3); // "I see you, and I have a driver"
    write_card(0x24, 0);
    write_card(0x20, 1 << 5); // the card has a MAC
    write_card(0x24, 1);
    write_card(0x20, 1); // modern version
    write_card(0x70, 3 | 8);
    CHECK(netcard_read(&card, 0x70, 4), 3 | 8); // the card accepts
    for (int queue = 0; queue < 2; queue++) {
        write_card(0x30, queue);
        write_card(0x38, QUEUE_SIZE);
        write_card(0x80, LISTS(queue));
        write_card(0x90, LISTS(queue) + AVAILABLE);
        write_card(0xA0, LISTS(queue) + USED);
        write_card(0x44, 1);
        CHECK(netcard_read(&card, 0x44, 4), 1);
    }
    write_card(0x70, 3 | 8 | 4); // "I'm working"
}

static void set_buffer(int queue, int number, uint64_t address, uint32_t size,
                       uint16_t flags, uint16_t next)
{
    size_t entry = LISTS(queue) + number * 16;
    write_number(entry, address, 8);
    write_number(entry + 8, size, 4);
    write_number(entry + 12, flags, 2);
    write_number(entry + 14, next, 2);
}

// Puts a packet in "available" and tells the card.
static void offer(int queue, uint16_t first)
{
    size_t list = LISTS(queue) + AVAILABLE;
    uint16_t count = (uint16_t)read_number(list + 2, 2);
    write_number(list + 4 + count % QUEUE_SIZE * 2, first, 2);
    write_number(list + 2, (uint16_t)(count + 1), 2);
    write_card(0x50, queue);
}

static uint64_t used_count(int queue)
{
    return read_number(LISTS(queue) + USED + 2, 2);
}

// --- The card ---

static void test_identity(void)
{
    netcard_init(&card, memory, sizeof(memory), NULL, keep_packet);
    CHECK(netcard_read(&card, 0, 4), 0x74726976); // "virt"
    CHECK(netcard_read(&card, 4, 4), 2);
    CHECK(netcard_read(&card, 8, 4), 1); // a network card
    CHECK(netcard_read(&card, 0x100, 1), NETCARD_MAC[0]);
    CHECK(netcard_read(&card, 0x105, 1), NETCARD_MAC[5]);
    CHECK(netcard_read(&card, 0x104, 4), (uint32_t)NETCARD_MAC[5] << 8); // nothing after it
    write_card(0x30, 2); // there are only two queues
    CHECK(netcard_read(&card, 0x34, 4), 0);

    // A guest that wants more than we have is refused.
    write_card(0x24, 1);
    write_card(0x20, 3);
    write_card(0x70, 3 | 8);
    CHECK(netcard_read(&card, 0x70, 4), 3);

    // So is a queue with a size that isn't a power of 2, or 0.
    write_card(0x30, 0);
    write_card(0x44, 1);
    CHECK(netcard_read(&card, 0x44, 4), 0);
    write_card(0x38, 3);
    write_card(0x44, 1);
    CHECK(netcard_read(&card, 0x44, 4), 0);
}

static void test_sending(void)
{
    start_card();
    // One packet in two buffers: the header, and then "hello".
    set_buffer(1, 0, BUFFER(0), HEADER, 1, 3);
    set_buffer(1, 3, BUFFER(1), 5, 0, 0);
    memcpy(memory + BUFFER(1), "hello", 5);
    offer(1, 0);
    CHECK(sent_count, 1);
    CHECK(sent_size, 5);
    CHECK(memcmp(sent, "hello", 5), 0);
    CHECK(used_count(1), 1);
    CHECK(read_number(LISTS(1) + USED + 4, 4), 0); // the first buffer of that packet

    CHECK(netcard_take_call(&card), true);
    CHECK(netcard_take_call(&card), false); // only once
    CHECK(netcard_read(&card, 0x60, 4), 1);
    offer(1, 0); // the guest hasn't seen the first interrupt yet
    CHECK(netcard_take_call(&card), false);
    write_card(0x64, 1);
    CHECK(netcard_read(&card, 0x60, 4), 0);
    offer(1, 0);
    CHECK(netcard_take_call(&card), true);
    write_card(0x64, 1);
    write_number(LISTS(1) + AVAILABLE, 1, 2); // "don't interrupt me"
    offer(1, 0);
    CHECK(netcard_take_call(&card), false);

    // The counts have 2 bytes. After 65535 comes 0, and nothing is lost.
    for (int i = 0; i < 70000; i++) offer(1, 0);
    CHECK(sent_count, 70004);
    CHECK(used_count(1), 70004 - 65536);
}

static void test_receiving(void)
{
    start_card();
    CHECK(netcard_receive(&card, (const uint8_t *)"lost", 4), false); // no buffer yet
    set_buffer(0, 2, BUFFER(2), 100, 2, 0);
    memset(memory + BUFFER(2), 0xAA, 100);
    offer(0, 2);
    CHECK(netcard_receive(&card, (const uint8_t *)"hello", 5), true);
    CHECK(memcmp(memory + BUFFER(2) + HEADER, "hello", 5), 0);
    CHECK(read_number(BUFFER(2), 8), 0); // the header is all zeros
    CHECK(read_number(BUFFER(2) + 10, 2), 1); // except for the number of buffers
    CHECK(memory[BUFFER(2) + HEADER + 5], 0xAA); // nothing after the packet
    CHECK(read_number(LISTS(0) + USED + 4, 4), 2);
    CHECK(read_number(LISTS(0) + USED + 8, 4), HEADER + 5);
    CHECK(netcard_take_call(&card), true);
    CHECK(netcard_receive(&card, (const uint8_t *)"again", 5), false); // that buffer is used

    offer(0, 2);
    uint8_t big[NETCARD_MAX_PACKET] = {0};
    CHECK(netcard_receive(&card, big, 100), false); // longer than the buffer
    CHECK(used_count(0), 2);
}

// A guest with mistakes must not reach the memory of our program. AddressSanitizer watches.
static void test_broken_guest(void)
{
    start_card();
    set_buffer(1, 0, sizeof(memory) - 4, 100, 0, 0); // ends after the memory
    offer(1, 0);
    set_buffer(1, 0, UINT64_MAX - 4, 100, 0, 0);
    offer(1, 0);
    set_buffer(1, 0, BUFFER(0), 1, 1, 0); // a circle
    offer(1, 0);
    set_buffer(1, 0, BUFFER(0), 100, 1, 999); // the next buffer doesn't exist
    memset(memory + BUFFER(0), 0, 100);
    offer(1, 999);
    CHECK(sent_count, 0);
    set_buffer(1, 0, BUFFER(0), HEADER + NETCARD_MAX_PACKET + 1, 0, 0); // too long
    offer(1, 0);
    CHECK(sent_count, 0);
    CHECK(used_count(1), 5); // the guest gets all of them back
    set_buffer(1, 0, BUFFER(0), HEADER + NETCARD_MAX_PACKET, 0, 0); // the longest one
    offer(1, 0);
    CHECK(sent_count, 1);

    write_card(0x30, 1); // lists outside the memory
    write_card(0x90, sizeof(memory) - 2);
    write_card(0x50, 1);
    write_card(0x94, UINT32_MAX);
    write_card(0x50, 1);
    CHECK(sent_count, 1);

    write_card(0x70, 0); // start again
    CHECK(netcard_read(&card, 0x44, 4), 0);
    CHECK(netcard_receive(&card, (const uint8_t *)"hello", 5), false);
}

// --- The gateway ---

static const uint8_t ARP_QUESTION[42] = {
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 2, 0, 0, 0, 0, 0x15, 8, 6, // to everyone
    0, 1, 8, 0, 6, 4, 0, 1,
    2, 0, 0, 0, 0, 0x15, 10, 0, 2, 15,
    0, 0, 0, 0, 0, 0, 10, 0, 2, 2
};

static void test_arp(void)
{
    network_init(&network, NULL, keep_packet, NULL);
    sent_count = 0;
    network_handle(&network, ARP_QUESTION, sizeof(ARP_QUESTION));
    CHECK(sent_count, 1);
    const uint8_t expected[42] = {
        2, 0, 0, 0, 0, 0x15, 2, 0, 0, 0, 0, 2, 8, 6,
        0, 1, 8, 0, 6, 4, 0, 2,
        2, 0, 0, 0, 0, 2, 10, 0, 2, 2,
        2, 0, 0, 0, 0, 0x15, 10, 0, 2, 15
    };
    CHECK(sent_size, sizeof(expected));
    CHECK(memcmp(sent, expected, sizeof(expected)), 0);

    uint8_t other[42];
    memcpy(other, ARP_QUESTION, sizeof(other));
    other[41] = 99; // nobody has 10.0.2.99
    network_handle(&network, other, sizeof(other));
    for (size_t size = 0; size < 42; size++) network_handle(&network, ARP_QUESTION, size);
    CHECK(sent_count, 1);
}

static void write_checksum(uint8_t *to, const uint8_t *bytes, size_t size)
{
    to[0] = to[1] = 0;
    uint16_t sum = network_checksum(bytes, size);
    to[0] = (uint8_t)(sum >> 8);
    to[1] = (uint8_t)sum;
}

static void test_ping(void)
{
    // The example from RFC 1071, which defines the checksum.
    CHECK(network_checksum((const uint8_t[]){0, 1, 0xF2, 3, 0xF4, 0xF5, 0xF6, 0xF7}, 8), 0x220D);

    uint8_t ping[60] = { // 14 + 20 + 8 + 3 bytes of data, and zeros up to the minimum size
        2, 0, 0, 0, 0, 2, 2, 0, 0, 0, 0, 0x15, 8, 0,
        0x45, 0, 0, 31, 0, 0, 0x40, 0, 33, 1, 0, 0, 10, 0, 2, 15, 10, 0, 2, 2,
        8, 0, 0, 0, 0x12, 0x34, 0, 1, 'a', 'b', 'c'
    };
    write_checksum(ping + 24, ping + 14, 20);
    write_checksum(ping + 36, ping + 34, 11);
    sent_count = 0;
    network_handle(&network, ping, sizeof(ping));
    CHECK(sent_count, 1);
    CHECK(sent_size, 45);
    CHECK(memcmp(sent, ping + 6, 6), 0);       // back to who sent it
    CHECK(memcmp(sent + 26, ping + 30, 4), 0); // from 10.0.2.2
    CHECK(memcmp(sent + 30, ping + 26, 4), 0); // to 10.0.2.15
    CHECK(sent[34], 0);                        // an answer
    CHECK(memcmp(sent + 38, ping + 38, 7), 0); // with the same data
    CHECK(network_checksum(sent + 14, 20), 0);
    CHECK(network_checksum(sent + 34, 11), 0);

    ping[44] = 'x'; // damaged
    network_handle(&network, ping, sizeof(ping));
    ping[44] = 'c';
    for (size_t size = 0; size < 45; size++) network_handle(&network, ping, size); // cut off
    ping[17] = 60; // says that it's longer than it is
    write_checksum(ping + 24, ping + 14, 20);
    network_handle(&network, ping, sizeof(ping));
    CHECK(sent_count, 1);
}

void test_network(void)
{
    test_identity();
    test_sending();
    test_receiving();
    test_broken_guest();
    test_arp();
    test_ping();
}
