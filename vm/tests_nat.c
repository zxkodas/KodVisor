// Tests UDP, DHCP and the NAT. The NAT uses real sockets, but talks only to a server in this
// same program, so nothing leaves the PC.
#include "dhcp.h"
#include "nat.h"
#include "packet.h"
#include "tests.h"

#include <string.h>
#include <winsock2.h> // must come before windows.h
#include <windows.h>

static Network network;
static uint8_t sent[1600]; // the last packet for the guest
static size_t sent_size;
static int sent_count;
static Conversation world_who; // the last data for the world
static uint8_t world[1600];
static size_t world_size;
static int world_count;

static bool keep_packet(void *context, const uint8_t *packet, size_t size)
{
    (void)context;
    memcpy(sent, packet, size);
    sent_size = size;
    sent_count++;
    return true;
}

static void keep_data(void *context, const Conversation *who, const uint8_t *data, size_t size)
{
    (void)context;
    world_who = *who;
    memcpy(world, data, size);
    world_size = size;
    world_count++;
}

static void start_network(void)
{
    network_init(&network, NULL, keep_packet, keep_data);
    sent_count = world_count = 0;
}

// --- UDP ---

// The checksum of UDP, as the standard describes it: first a "pseudo header", then the rest.
static uint16_t udp_sum(const uint8_t *packet, size_t udp_size)
{
    static uint8_t all[12 + 1500];
    memcpy(all, packet + 26, 8); // the two IPs
    all[8] = 0;
    all[9] = 17;
    write16(all + 10, (uint16_t)udp_size);
    memcpy(all + 12, packet + 34, udp_size);
    return network_checksum(all, 12 + udp_size);
}

// Writes a packet from the guest. Returns its size.
static size_t make_udp(uint8_t *packet, uint32_t from, uint16_t from_port,
                       uint32_t to, uint16_t to_port, const void *data, size_t size)
{
    static const uint8_t start[24] = {
        2, 0, 0, 0, 0, 2, 2, 0, 0, 0, 0, 0x15, 8, 0, // Ethernet
        0x45, 0, 0, 0, 0x12, 0x34, 0x40, 0, 64, 17   // IP, up to the checksum
    };
    memcpy(packet, start, sizeof(start));
    write16(packet + 16, (uint16_t)(28 + size));
    write16(packet + 24, 0);
    write32(packet + 26, from);
    write32(packet + 30, to);
    write16(packet + 24, network_checksum(packet + 14, 20));
    write16(packet + 34, from_port);
    write16(packet + 36, to_port);
    write16(packet + 38, (uint16_t)(8 + size));
    write16(packet + 40, 0);
    memcpy(packet + 42, data, size);
    write16(packet + 40, udp_sum(packet, 8 + size));
    return 42 + size;
}

static void test_udp(void)
{
    uint8_t packet[1514];
    start_network();
    size_t size = make_udp(packet, GUEST_IP, 5000, 0x08080808, 123, "time?", 5);
    network_handle(&network, packet, size);
    CHECK(world_count, 1);
    CHECK(world_who.guest_port, 5000);
    CHECK(world_who.ip, 0x08080808);
    CHECK(world_who.port, 123);
    CHECK(world_size, 5);
    CHECK(memcmp(world, "time?", 5), 0);
    CHECK(sent_count, 0);

    network_receive(&network, &world_who, (const uint8_t *)"noon", 4);
    CHECK(sent_count, 1);
    CHECK(sent_size, 46);
    CHECK(memcmp(sent, packet + 6, 6), 0); // the guest's MAC
    CHECK(read16(sent + 12), 0x0800);
    CHECK(network_checksum(sent + 14, 20), 0);
    CHECK(read16(sent + 16), 32);
    CHECK(read32(sent + 26), 0x08080808);
    CHECK(read32(sent + 30), GUEST_IP);
    CHECK(read16(sent + 34), 123);
    CHECK(read16(sent + 36), 5000);
    CHECK(read16(sent + 38), 12);
    CHECK(udp_sum(sent, 12), 0);
    CHECK(memcmp(sent + 42, "noon", 4), 0);

    static uint8_t big[1473];
    network_receive(&network, &world_who, big, 1472); // the longest one
    CHECK(sent_count, 2);
    CHECK(udp_sum(sent, 1480), 0);
    network_receive(&network, &world_who, big, 1473);
    CHECK(sent_count, 2);

    packet[42] = 'T'; // damaged
    network_handle(&network, packet, size);
    CHECK(world_count, 1);
    write16(packet + 40, 0); // "I didn't calculate the checksum"
    network_handle(&network, packet, size);
    CHECK(world_count, 2);
    for (size_t cut = 0; cut < size; cut++) network_handle(&network, packet, cut);
    write16(packet + 38, 14); // says that it's longer than it is
    network_handle(&network, packet, size);
    write16(packet + 38, 7); // shorter than its own header
    network_handle(&network, packet, size);
    CHECK(world_count, 2);
}

static void test_who_leaves(void)
{
    static const struct { uint32_t to; uint16_t port; bool leaves; } cases[] = {
        {GATEWAY_IP, 53, true},   // a question about a name
        {GATEWAY_IP, 54, false},
        {0x7F000001, 53, false},  // 127.0.0.1, what is private to Windows
        {0x00000000, 53, false},
        {0x0A0002FF, 53, false},  // the guest's own network
        {0xE00000FB, 5353, false},// a group
        {0xFFFFFFFF, 53, false},
        {0xC0A80001, 53, true},   // 192.168.0.1, typical for a router at home
        {0x0A000301, 53, true},   // almost the guest's own network
    };
    uint8_t packet[100];
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        start_network();
        size_t size = make_udp(packet, GUEST_IP, 5000, cases[i].to, cases[i].port, "x", 1);
        network_handle(&network, packet, size);
        CHECK(world_count, cases[i].leaves);
        CHECK(sent_count, 0);
    }
    start_network();
    size_t size = make_udp(packet, GUEST_IP + 1, 5000, 0x08080808, 53, "x", 1);
    network_handle(&network, packet, size); // we couldn't send the answer back
    CHECK(world_count, 0);
}

// --- DHCP ---

// Writes a question with these options, and returns its size.
static size_t make_dhcp(uint8_t *question, const uint8_t *options, size_t size)
{
    memset(question, 0, 240);
    memcpy(question, "\1\1\6\0\x12\x34\x56\x78", 8); // the last 4 recognize the answer
    memcpy(question + 28, "\2\0\0\0\0\x15", 6);
    memcpy(question + 236, "\x63\x82\x53\x63", 4);
    memcpy(question + 240, options, size);
    return 240 + size;
}

static void test_dhcp(void)
{
    uint8_t question[400], answer[DHCP_ANSWER_SIZE], packet[600];
    const uint8_t discover[] = {0, 53, 1, 1, 255};
    size_t size = make_dhcp(question, discover, sizeof(discover));
    size_t packet_size = make_udp(packet, 0, 68, 0xFFFFFFFF, 67, question, size);
    start_network();
    network_handle(&network, packet, packet_size);
    CHECK(sent_count, 1);
    CHECK(sent_size, 42 + DHCP_ANSWER_SIZE);
    CHECK(read32(sent + 26), GATEWAY_IP);
    CHECK(read32(sent + 30), 0xFFFFFFFF); // the guest doesn't have an address yet
    CHECK(read16(sent + 34), 67);
    CHECK(read16(sent + 36), 68);
    const uint8_t *data = sent + 42;
    CHECK(data[0], 2);
    CHECK(read32(data + 4), 0x12345678);
    CHECK(read32(data + 16), GUEST_IP);
    CHECK(memcmp(data + 28, question + 28, 6), 0);
    const uint8_t offer[] = {
        53, 1, 2, 54, 4, 10, 0, 2, 2, 51, 4, 255, 255, 255, 255,
        1, 4, 255, 255, 255, 0, 3, 4, 10, 0, 2, 2, 6, 4, 10, 0, 2, 2, 255
    };
    CHECK(memcmp(data + 240, offer, sizeof(offer)), 0);

    uint8_t request[] = {53, 1, 3, 50, 4, 10, 0, 2, 15, 54, 4, 10, 0, 2, 2, 255};
    size = make_dhcp(question, request, sizeof(request));
    CHECK(dhcp_answer(question, size, answer), DHCP_ANSWER_SIZE);
    CHECK(answer[242], 5); // yes
    for (size_t cut = 0; cut < 243; cut++) CHECK(dhcp_answer(question, cut, answer), 0);
    request[8] = 16; // another address
    size = make_dhcp(question, request, sizeof(request));
    CHECK(dhcp_answer(question, size, answer), DHCP_ANSWER_SIZE);
    CHECK(answer[242], 6); // no
    CHECK(read32(answer + 16), 0);
    request[14] = 3; // it chose another server
    size = make_dhcp(question, request, sizeof(request));
    CHECK(dhcp_answer(question, size, answer), 0);

    // A guest that wants to keep its address writes it in another place.
    const uint8_t renew[] = {53, 1, 3, 255};
    size = make_dhcp(question, renew, sizeof(renew));
    write32(question + 12, GUEST_IP);
    packet_size = make_udp(packet, GUEST_IP, 68, GATEWAY_IP, 67, question, size);
    network_handle(&network, packet, packet_size);
    CHECK(sent_count, 2);
    CHECK(read32(sent + 30), GUEST_IP);
    CHECK(sent[42 + 242], 5);

    const uint8_t cut_off[] = {50, 200, 53, 1, 1}; // says that it has 200 bytes
    size = make_dhcp(question, cut_off, sizeof(cut_off));
    CHECK(dhcp_answer(question, size, answer), 0);
}

// --- NAT ---

static Nat nat;
static HANDLE woken;

static void wake(void *context)
{
    (void)context;
    SetEvent(woken);
}

// Waits up to 2 seconds until this many answers came.
static void wait_for(int count)
{
    while (world_count < count && WaitForSingleObject(woken, 2000) == WAIT_OBJECT_0) {
        nat_update(&nat);
    }
    CHECK(world_count, count);
}

static SOCKET open_server(uint16_t port, uint16_t *real_port)
{
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    struct sockaddr_in me = {.sin_family = AF_INET, .sin_port = htons(port)};
    me.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // 127.0.0.1
    int size = sizeof(me);
    DWORD limit = 2000; // milliseconds. Then recvfrom gives up
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&limit, sizeof(limit));
    CHECK(bind(s, (struct sockaddr *)&me, sizeof(me)), 0); // port 0 means any free one
    getsockname(s, (struct sockaddr *)&me, &size);
    *real_port = ntohs(me.sin_port);
    return s;
}

// The server waits for this text and remembers who sent it.
static void expect(SOCKET server, const char *text, struct sockaddr_in *from)
{
    char data[100] = {0};
    int size = sizeof(*from);
    CHECK(recvfrom(server, data, sizeof(data) - 1, 0, (struct sockaddr *)from, &size), strlen(text));
    CHECK(strcmp(data, text), 0);
}

static void reply(SOCKET server, const char *text, const struct sockaddr_in *to)
{
    sendto(server, text, (int)strlen(text), 0, (const struct sockaddr *)to, sizeof(*to));
}

static void test_nat(void)
{
    start_network();
    woken = CreateEventW(NULL, FALSE, FALSE, NULL);
    CHECK(nat_create(&nat, &network.tcp, NULL, wake, keep_data), true);
    uint16_t port, other_port;
    SOCKET server = open_server(0, &port);
    SOCKET stranger = open_server(0, &other_port);
    Conversation first = {.guest_port = 1000, .ip = INADDR_LOOPBACK, .port = port};
    Conversation second = {.guest_port = 1001, .ip = INADDR_LOOPBACK, .port = port};
    struct sockaddr_in from_a, from_b, again;

    nat_send(&nat, &first, (const uint8_t *)"from a", 6);
    expect(server, "from a", &from_a);
    nat_send(&nat, &second, (const uint8_t *)"from b", 6);
    expect(server, "from b", &from_b);
    CHECK(from_a.sin_port != from_b.sin_port, true);
    nat_send(&nat, &first, (const uint8_t *)"more", 4);
    expect(server, "more", &again);
    CHECK(again.sin_port, from_a.sin_port); // the same conversation goes on

    // Each answer goes back to the right one. Someone else can't join.
    reply(stranger, "let me in", &from_a);
    reply(server, "for b", &from_b);
    wait_for(1);
    CHECK(world_who.guest_port, 1001);
    CHECK(world_who.ip, INADDR_LOOPBACK);
    CHECK(world_who.port, port);
    CHECK(world_size, 5);
    CHECK(memcmp(world, "for b", 5), 0);
    reply(server, "for a", &from_a);
    wait_for(2);
    CHECK(world_who.guest_port, 1000);

    // More than we read at once. None may be left behind.
    for (int i = 0; i < 200; i++) reply(server, "many", &from_a);
    wait_for(202);

    // One that is too long is lost, and the next one isn't.
    static char big[1474];
    memset(big, 'x', 1473);
    reply(server, big, &from_a);
    reply(server, "short", &from_a);
    wait_for(203);
    CHECK(world_size, 5);

    // If nobody listens, Windows reports an error. The conversation must survive it.
    closesocket(server);
    nat_send(&nat, &first, (const uint8_t *)"hello?", 6);
    Sleep(100);
    nat_update(&nat);
    server = open_server(port, &port);
    nat_send(&nat, &first, (const uint8_t *)"back", 4);
    expect(server, "back", &again);
    CHECK(again.sin_port, from_a.sin_port);
    reply(server, "yes", &from_a);
    wait_for(204);

    // With too many, the quietest one is forgotten. That's "b", because "a" is used again.
    for (uint16_t i = 0; i < NAT_MAX - 1; i++) {
        Conversation other = {.guest_port = (uint16_t)(2000 + i), .ip = INADDR_LOOPBACK, .port = port};
        nat_send(&nat, &other, (const uint8_t *)"x", 1);
        expect(server, "x", &again);
    }
    reply(server, "b is gone", &from_b);
    reply(server, "a is not", &from_a);
    wait_for(205);
    CHECK(world_who.guest_port, 1000);

    nat_destroy(&nat);
    closesocket(server);
    closesocket(stranger);
    CloseHandle(woken);
}

void test_internet(void)
{
    test_udp();
    test_who_leaves();
    test_dhcp();
    WSADATA facts;
    CHECK(WSAStartup(MAKEWORD(2, 2), &facts), 0); // the server needs it too
    test_nat();
    WSACleanup();
}
