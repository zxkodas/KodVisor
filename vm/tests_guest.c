#include "tests_guest.h"
#include "packet.h"
#include "tests.h"

#include <string.h>
#include <winsock2.h> // must come before windows.h
#include <windows.h>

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
void *woken;

// As the standards describe it: first a "pseudo header", then the rest.
uint16_t content_sum(const uint8_t *packet, size_t size)
{
    static uint8_t all[12 + 1500];
    memcpy(all, packet + 26, 8); // the two IPs
    all[8] = 0;
    all[9] = packet[23]; // the protocol
    write16(all + 10, (uint16_t)size);
    memcpy(all + 12, packet + 34, size);
    return network_checksum(all, 12 + size);
}

void write_start(uint8_t *packet, uint8_t protocol, uint32_t from, uint32_t to, size_t size)
{
    static const uint8_t start[23] = {
        2, 0, 0, 0, 0, 2, 2, 0, 0, 0, 0, 0x15, 8, 0, // Ethernet
        0x45, 0, 0, 0, 0x12, 0x34, 0x40, 0, 64       // IP, up to the protocol
    };
    memcpy(packet, start, sizeof(start));
    packet[23] = protocol;
    write16(packet + 16, (uint16_t)(20 + size));
    write16(packet + 24, 0);
    write32(packet + 26, from);
    write32(packet + 30, to);
    write16(packet + 24, network_checksum(packet + 14, 20));
}

void wake(void *context)
{
    (void)context;
    SetEvent(woken);
}

uintptr_t open_server(bool is_tcp, uint16_t port, uint16_t *real_port)
{
    SOCKET s = is_tcp ? socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)
                      : socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    struct sockaddr_in me = {.sin_family = AF_INET, .sin_port = htons(port)};
    me.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // 127.0.0.1
    int size = sizeof(me);
    CHECK(bind(s, (struct sockaddr *)&me, sizeof(me)), 0);
    if (is_tcp) CHECK(listen(s, 5), 0);
    getsockname(s, (struct sockaddr *)&me, &size);
    *real_port = ntohs(me.sin_port);
    return s;
}

static bool keep_packet(void *context, const uint8_t *packet, size_t size)
{
    (void)context;
    if (card_is_full) return false;
    memcpy(sent, packet, size);
    sent_size = size;
    sent_count++;
    CHECK(network_checksum(sent + 14, 20), 0);
    CHECK(content_sum(sent, size - 34), 0);
    CHECK(read32(sent + 26), who.ip);
    CHECK(read32(sent + 30), GUEST_IP);
    CHECK(read16(sent + 34), who.port);
    CHECK(read16(sent + 36), who.guest_port);
    return true;
}

size_t make_tcp(uint8_t *packet, uint8_t flags, uint32_t number, const void *data, size_t size)
{
    memset(packet, 0, 54);
    write_start(packet, 6, GUEST_IP, who.ip, 20 + size);
    write16(packet + 34, who.guest_port);
    write16(packet + 36, who.port);
    write32(packet + 38, number);
    write32(packet + 42, our_number);
    packet[46] = 5 << 4;
    packet[47] = flags;
    write16(packet + 48, guest_room);
    if (size) memcpy(packet + 54, data, size);
    write16(packet + 50, content_sum(packet, 20 + size));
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
