// Tests TCP alone. The test plays the part of the guest, and also the NAT's.
#include "packet.h"
#include "tests.h"
#include "tests_guest.h"

#include <stdlib.h>
#include <string.h>

// The three packets of the start.
static TcpConnection *open_connection(void)
{
    start_network();
    tcp->next_number = 0xFFFFFFF8; // and ours too
    guest_sends(SYN, guest_number++, NULL, 0);
    TcpConnection *c = tcp->connections[0];
    CHECK(c != NULL, true);
    if (!c) exit(1); // the rest would only crash
    CHECK(c->state, TCP_WANTED);
    tcp_update(tcp, now);
    CHECK(sent_count, 0); // the guest waits until the server accepts
    c->state = TCP_OPENING;
    tcp_opened(tcp, c);
    tcp_update(tcp, now);
    our_number = read32(sent + 38) + 1;
    CHECK(our_number, 0xFFFFFFF9);
    expect_packet(1, SYN | ACK, our_number - 1, guest_number, 0);
    CHECK(read32(sent + 54), 0x020405B4); // at most 1460 bytes in a packet
    guest_sends(ACK, guest_number, NULL, 0);
    tcp_update(tcp, now);
    CHECK(sent_count, 0);
    CHECK(c->state, TCP_OPEN);
    CHECK(tcp->next_time, TCP_NEVER);
    return c;
}

static void test_start(void)
{
    open_connection();

    // If our answer is lost, it's sent again.
    start_network();
    guest_sends(SYN, 100, NULL, 0);
    guest_sends(SYN, 100, NULL, 0); // the guest gets impatient. It's still the same one
    CHECK(tcp->connections[1] == NULL, true);
    tcp->connections[0]->state = TCP_OPENING;
    card_is_full = true;
    tcp_opened(tcp, tcp->connections[0]);
    tcp_update(tcp, now);
    card_is_full = false;
    now = tcp->next_time;
    CHECK(now > SECOND && now <= 2 * SECOND, true);
    tcp_update(tcp, now - 1);
    CHECK(sent_count, 0);
    tcp_update(tcp, now);
    expect_packet(1, SYN | ACK, 0, 101, 0);
    guest_sends(SYN, 100, NULL, 0);
    tcp_update(tcp, now);
    expect_packet(1, SYN | ACK, 0, 101, 0);

    // A server that doesn't accept.
    start_network();
    guest_sends(SYN, 100, NULL, 0);
    tcp_break(tcp, tcp->connections[0]);
    expect_packet(1, RST | ACK, 0, 101, 0);
    CHECK(tcp->connections[0] == NULL, true);

    // A packet for a connection that doesn't exist.
    our_number = 777;
    guest_sends(ACK, 100, "x", 1);
    expect_packet(1, RST, 777, 0, 0);
    guest_sends(FIN, 100, "x", 1);
    expect_packet(1, RST | ACK, 0, 102, 0);
    guest_sends(RST, 100, NULL, 0);
    CHECK(sent_count, 0);

    // Too many.
    for (int i = 0; i < TCP_MAX; i++, who.guest_port++) guest_sends(SYN, 100, NULL, 0);
    CHECK(sent_count, 0);
    guest_sends(SYN, 100, NULL, 0);
    expect_packet(1, RST | ACK, 0, 101, 0);
}

static void test_allowed(void)
{
    static const struct { uint32_t ip; uint16_t port; bool allowed; } cases[] = {
        {SERVER, 22, true},
        {GATEWAY_IP, 53, true},    // long answers about names
        {GATEWAY_IP, 8000, true},  // shared
        {GATEWAY_IP, 8001, false},
        {GATEWAY_IP, 0, false},
        {0x7F000001, 8000, false}, // 127.0.0.1
        {0x0A000263, 80, false},   // nobody in the guest's own network
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        start_network();
        network.shared_port = cases[i].port == 0 ? 0 : 8000;
        who.ip = cases[i].ip;
        who.port = cases[i].port;
        guest_sends(SYN, 100, NULL, 0);
        CHECK(tcp->connections[0] != NULL, cases[i].allowed);
        CHECK(sent_count, !cases[i].allowed); // the guest knows at once
    }
}

static void test_from_guest(void)
{
    TcpConnection *c = open_connection();
    guest_sends(ACK | PSH, guest_number, "hello", 5);
    tcp_update(tcp, now);
    expect_packet(1, ACK, our_number, guest_number + 5, 0);
    CHECK(c->to_world.size, 5);
    guest_sends(ACK, guest_number, "hello", 5); // again, because it didn't see our answer
    tcp_update(tcp, now);
    expect_packet(1, ACK, our_number, guest_number + 5, 0);
    guest_sends(ACK, guest_number + 3, "lo, you", 7); // only a part is new
    guest_sends(ACK, guest_number + 20, "later", 5);  // something is missing before it
    tcp_update(tcp, now);
    guest_number += 10;
    expect_packet(1, ACK, our_number, guest_number, 0);
    CHECK(c->to_world.size, 10);
    CHECK(memcmp(c->to_world.bytes, "hello, you", 10), 0);
    guest_sends(ACK, guest_number - 1, NULL, 0); // "are you still there?"
    tcp_update(tcp, now);
    expect_packet(1, ACK, our_number, guest_number, 0);

    // A server that reads slowly. The guest has to stop when the pipe is full.
    static uint8_t big[1460];
    while (c->to_world.size < TCP_PIPE_SIZE) {
        size_t before = c->to_world.size;
        guest_sends(ACK, guest_number, big, sizeof(big));
        guest_number += (uint32_t)(c->to_world.size - before);
    }
    tcp_update(tcp, now);
    expect_packet(1, ACK, our_number, guest_number, 0);
    CHECK(read16(sent + 48), 0); // no room
    guest_sends(ACK | FIN, guest_number, "x", 1);
    CHECK(c->guest_finished, false); // the x didn't fit, so this isn't the end yet
    tcp_update(tcp, now);
    sent_count = 0;
    pipe_remove(&c->to_world, 100);
    tcp->changed = true;
    tcp_update(tcp, now);
    CHECK(sent_count, 0); // too little to talk about it
    pipe_remove(&c->to_world, 5000);
    tcp->changed = true;
    tcp_update(tcp, now);
    expect_packet(1, ACK, our_number, guest_number, 0);
    CHECK(read16(sent + 48), 5100);

    guest_sends(RST, guest_number + 70000, NULL, 0); // a wrong number
    CHECK(tcp->connections[0] == c, true);
    guest_sends(RST, guest_number, NULL, 0);
    CHECK(tcp->connections[0] == NULL, true);
}

static void world_sends(TcpConnection *c, const void *data, size_t size)
{
    pipe_add(&c->to_guest, data, size);
    tcp->changed = true;
    tcp_update(tcp, now);
}

static void test_to_guest(void)
{
    TcpConnection *c = open_connection();
    static uint8_t data[4000];
    for (size_t i = 0; i < sizeof(data); i++) data[i] = (uint8_t)(i * 7 + i / 256);
    world_sends(c, data, 4000);
    expect_packet(3, ACK, our_number + 2920, guest_number, 1080);
    CHECK(memcmp(sent + 54, data + 2920, 1080), 0);
    tcp_update(tcp, now);
    CHECK(sent_count, 0);

    // The guest got only the first packet, and says nothing about the others.
    our_number += 1460;
    guest_sends(ACK, guest_number, NULL, 0);
    tcp_update(tcp, now);
    CHECK(c->to_guest.size, 2540);
    CHECK(sent_count, 0);
    now = tcp->next_time;
    tcp_update(tcp, now);
    expect_packet(2, ACK, our_number + 1460, guest_number, 1080);
    CHECK(memcmp(sent + 54, data + 2920, 1080), 0);
    our_number -= 1000; // an old packet
    guest_sends(ACK, guest_number, NULL, 0);
    our_number += 10999; // and nonsense
    guest_sends(ACK, guest_number, NULL, 0);
    CHECK(c->to_guest.size, 2540);
    our_number = our_number - 9999 + 2540;
    guest_sends(ACK, guest_number, NULL, 0);
    tcp_update(tcp, now);
    CHECK(c->to_guest.size, 0);
    CHECK(tcp->next_time, TCP_NEVER);

    // A guest with little room.
    guest_room = 2000;
    guest_sends(ACK, guest_number, NULL, 0);
    world_sends(c, data, 4000);
    expect_packet(2, ACK, our_number + 1460, guest_number, 540);
    our_number += 2000;
    guest_room = 0;
    guest_sends(ACK, guest_number, NULL, 0);
    tcp_update(tcp, now);
    CHECK(sent_count, 0);
    guest_room = ROOM;
    guest_sends(ACK, guest_number, NULL, 0);
    tcp_update(tcp, now);
    expect_packet(2, ACK, our_number + 1460, guest_number, 540);
    our_number += 2000;
    guest_sends(ACK, guest_number, NULL, 0);

    // A card without room. As soon as the guest says something, we try again.
    card_is_full = true;
    world_sends(c, data, 10);
    CHECK(tcp->next_time != TCP_NEVER, true);
    card_is_full = false;
    guest_sends(ACK, guest_number, "x", 1);
    tcp_update(tcp, now);
    expect_packet(1, ACK, our_number, guest_number + 1, 10);
}

static void test_end(void)
{
    // The guest finishes first.
    TcpConnection *c = open_connection();
    guest_sends(ACK | FIN, guest_number, "bye", 3);
    guest_number += 4;
    tcp_update(tcp, now);
    expect_packet(1, ACK, our_number, guest_number, 0);
    CHECK(c->guest_finished, true);
    c->world_knows = true; // the NAT passed it on
    c->world_finished = true;
    world_sends(c, "bye!", 4); // the server can still send
    expect_packet(1, ACK | FIN, our_number, guest_number, 4);
    now = tcp->next_time; // lost. The FIN is sent again too
    tcp_update(tcp, now);
    expect_packet(1, ACK | FIN, our_number, guest_number, 4);
    our_number += 5;
    guest_sends(ACK, guest_number, NULL, 0);
    tcp_update(tcp, now);
    CHECK(tcp->connections[0] == NULL, true);
    CHECK(tcp->next_time, TCP_NEVER);

    // The server finishes first.
    c = open_connection();
    c->world_finished = true;
    tcp->changed = true;
    tcp_update(tcp, now);
    expect_packet(1, ACK | FIN, our_number, guest_number, 0);
    our_number++;
    guest_sends(ACK | FIN, guest_number, NULL, 0);
    guest_number++;
    c->world_knows = true;
    tcp_update(tcp, now);
    expect_packet(1, ACK, our_number, guest_number, 0); // even the last one is confirmed
    CHECK(tcp->connections[0] == NULL, true);
}

// Packets with mistakes. AddressSanitizer watches.
static void test_broken_packets(void)
{
    uint8_t packet[1514];
    TcpConnection *c = open_connection();
    size_t size = make_tcp(packet, ACK, guest_number, "hello", 5);
    for (size_t cut = 0; cut < size; cut++) network_handle(&network, packet, cut);
    packet[58] ^= 1; // damaged
    network_handle(&network, packet, size);
    CHECK(c->to_world.size, 0);
    for (uint8_t length = 0; length < 16; length++) { // wrong sizes of the header
        make_tcp(packet, ACK, guest_number, "hello", 5);
        packet[46] = (uint8_t)(length << 4);
        write16(packet + 50, 0);
        write16(packet + 50, content_sum(packet, 25));
        network_handle(&network, packet, size);
        CHECK(c->to_world.size, length < 5 ? 0 : 5);
    }
}

void test_tcp(void)
{
    test_start();
    test_allowed();
    test_from_guest();
    test_to_guest();
    test_end();
    test_broken_packets();
}
