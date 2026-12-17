#include "tests_guest.h"
#include "packet.h"
#include "tests.h"

#include <string.h>

Network network;
Tcp *const tcp = &network.tcp;
uint8_t sent[1600];
size_t sent_size;
int sent_count;
bool card_is_full;
uint64_t now;
Conversation who;
uint32_t guest_number, our_number;
uint16_t guest_room;

// The checksum of TCP, as the standard describes it: first a "pseudo header", then the rest.
uint16_t tcp_sum(const uint8_t *packet, size_t tcp_size)
{
    static uint8_t all[12 + 1500];
    memcpy(all, packet + 26, 8); // the two IPs
    all[8] = 0;
    all[9] = 6;
    write16(all + 10, (uint16_t)tcp_size);
    memcpy(all + 12, packet + 34, tcp_size);
    return network_checksum(all, 12 + tcp_size);
}

static bool keep_packet(void *context, const uint8_t *packet, size_t size)
{
    (void)context;
    if (card_is_full) return false;
    memcpy(sent, packet, size);
    sent_size = size;
    sent_count++;
    CHECK(network_checksum(sent + 14, 20), 0);
    CHECK(tcp_sum(sent, size - 34), 0);
    CHECK(read32(sent + 26), who.ip);
    CHECK(read32(sent + 30), GUEST_IP);
    CHECK(read16(sent + 34), who.port);
    CHECK(read16(sent + 36), who.guest_port);
    return true;
}

size_t make_tcp(uint8_t *packet, uint8_t flags, uint32_t number, const void *data, size_t size)
{
    static const uint8_t start[24] = {
        2, 0, 0, 0, 0, 2, 2, 0, 0, 0, 0, 0x15, 8, 0, // Ethernet
        0x45, 0, 0, 0, 0x12, 0x34, 0x40, 0, 64, 6    // IP, up to the checksum
    };
    memset(packet, 0, 54);
    memcpy(packet, start, sizeof(start));
    write16(packet + 16, (uint16_t)(40 + size));
    write32(packet + 26, GUEST_IP);
    write32(packet + 30, who.ip);
    write16(packet + 24, network_checksum(packet + 14, 20));
    write16(packet + 34, who.guest_port);
    write16(packet + 36, who.port);
    write32(packet + 38, number);
    write32(packet + 42, our_number);
    packet[46] = 5 << 4;
    packet[47] = flags;
    write16(packet + 48, guest_room);
    if (size) memcpy(packet + 54, data, size);
    write16(packet + 50, tcp_sum(packet, 20 + size));
    return 54 + size;
}

void guest_sends(uint8_t flags, uint32_t number, const void *data, size_t size)
{
    uint8_t packet[1514];
    network_handle(&network, packet, make_tcp(packet, flags, number, data, size));
}

void expect_packet(int count, uint8_t flags, uint32_t number, uint32_t confirms, size_t size)
{
    CHECK(sent_count, count);
    CHECK(sent[47] & ~PSH, flags);
    CHECK(read32(sent + 38), number);
    CHECK(read32(sent + 42), confirms);
    CHECK(sent_size - 34 - (sent[46] >> 4) * 4, size);
    sent_count = 0;
}

void start_network(void)
{
    network_destroy(&network);
    network_init(&network, NULL, keep_packet, NULL);
    sent_count = 0;
    card_is_full = false;
    who = (Conversation){.guest_port = 4000, .ip = SERVER, .port = 80};
    guest_number = 0xFFFFFFF0; // so the numbers pass through 0 soon
    our_number = 0;
    guest_room = ROOM;
    now = SECOND;
}
