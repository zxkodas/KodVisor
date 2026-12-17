// Tests TCP through the real NAT. The server is in this same program, so nothing leaves the
// PC.
#include "nat.h"
#include "packet.h"
#include "tests.h"
#include "tests_guest.h"

#include <string.h>
#include <winsock2.h> // must come before windows.h
#include <windows.h>

static Nat nat;
static HANDLE woken;

static void wake(void *context)
{
    (void)context;
    SetEvent(woken);
}

static void update(void)
{
    nat_update(&nat);
    tcp_update(tcp, now);
}

// Repeats the updates until the condition is true, for up to 5 seconds.
#define WAIT_UNTIL(condition)                                                 \
    do {                                                                      \
        update();                                                             \
        while (!(condition) && WaitForSingleObject(woken, 5000) == WAIT_OBJECT_0) update(); \
        CHECK((condition), true);                                             \
    } while (0)

static SOCKET open_server(void)
{
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    struct sockaddr_in me = {.sin_family = AF_INET}; // port 0 means any free one
    me.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof(me);
    CHECK(bind(s, (struct sockaddr *)&me, sizeof(me)), 0);
    CHECK(listen(s, 5), 0);
    getsockname(s, (struct sockaddr *)&me, &size);
    who.ip = GATEWAY_IP;
    who.port = network.shared_port = ntohs(me.sin_port);
    return s;
}

// The guest connects, and the server accepts.
static SOCKET meet(SOCKET server)
{
    our_number = sent_count = 0;
    who.guest_port++;
    guest_sends(SYN, guest_number++, NULL, 0);
    WAIT_UNTIL(sent_count == 1);
    our_number = read32(sent + 38) + 1;
    expect_packet(1, SYN | ACK, our_number - 1, guest_number, 0);
    guest_sends(ACK, guest_number, NULL, 0);
    SOCKET s = accept(server, NULL, NULL);
    DWORD limit = 5000; // milliseconds. Then recv gives up
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&limit, sizeof(limit));
    return s;
}

static void test_real_server(void)
{
    start_network();
    woken = CreateEventW(NULL, FALSE, FALSE, NULL);
    CHECK(nat_create(&nat, tcp, NULL, wake, NULL), true);
    SOCKET server = open_server();
    SOCKET s = meet(server);
    char data[100];

    guest_sends(ACK, guest_number, "question", 8);
    guest_number += 8;
    update();
    expect_packet(1, ACK, our_number, guest_number, 0);
    CHECK(recv(s, data, sizeof(data), 0), 8);
    CHECK(memcmp(data, "question", 8), 0);
    send(s, "answer", 6, 0);
    WAIT_UNTIL(sent_count == 1);
    expect_packet(1, ACK, our_number, guest_number, 6);
    CHECK(memcmp(sent + 54, "answer", 6), 0);
    our_number += 6;

    // Both say goodbye, the guest first.
    guest_sends(ACK | FIN, guest_number++, NULL, 0);
    update();
    expect_packet(1, ACK, our_number, guest_number, 0);
    CHECK(recv(s, data, sizeof(data), 0), 0);
    send(s, "end", 3, 0);
    closesocket(s);
    WAIT_UNTIL(sent[47] & FIN);
    our_number += 4;
    guest_sends(ACK, guest_number, NULL, 0);
    update();
    CHECK(tcp->connections[0] == NULL, true);

    // Far more than fits in a pipe. The guest confirms each packet that it gets.
    s = meet(server);
    u_long no_waiting = 1;
    ioctlsocket(s, FIONBIO, &no_waiting);
    static uint8_t big[3000000];
    for (size_t i = 0; i < sizeof(big); i++) big[i] = (uint8_t)(i * 7 + i / 256);
    size_t given = 0, got = 0, wrong = 0;
    guest_room = 1460; // one packet at a time, so the test sees all of them
    guest_sends(ACK, guest_number, NULL, 0);
    for (ULONGLONG limit = GetTickCount64() + 20000; got < sizeof(big) && GetTickCount64() < limit;) {
        int count = send(s, (char *)big + given, (int)(sizeof(big) - given), 0);
        if (count > 0) given += count;
        sent_count = 0;
        update();
        if (!sent_count) continue;
        size_t size = sent_size - 54;
        if (memcmp(sent + 54, big + got, size) != 0) wrong++;
        got += size;
        our_number += (uint32_t)size;
        guest_sends(ACK, guest_number, NULL, 0);
    }
    CHECK(got, sizeof(big));
    CHECK(wrong, 0);

    // A connection that breaks, on each side.
    sent_count = 0;
    nat_close_socket(s, true);
    WAIT_UNTIL(sent_count == 1);
    expect_packet(1, RST | ACK, our_number, guest_number, 0);
    CHECK(tcp->connections[0] == NULL, true);
    s = meet(server);
    guest_sends(RST, guest_number, NULL, 0);
    CHECK(recv(s, data, sizeof(data), 0) < 0, true);
    CHECK(WSAGetLastError(), WSAECONNRESET);
    closesocket(s);

    // Nobody listens there anymore. Windows tries for 2 seconds.
    closesocket(server);
    sent_count = 0;
    guest_sends(SYN, guest_number, NULL, 0);
    WAIT_UNTIL(sent_count == 1);
    expect_packet(1, RST | ACK, read32(sent + 38), guest_number + 1, 0);

    network_destroy(&network);
    nat_destroy(&nat);
    CloseHandle(woken);
}

void test_nat_tcp(void)
{
    WSADATA facts;
    CHECK(WSAStartup(MAKEWORD(2, 2), &facts), 0); // the server needs it too
    test_real_server();
    WSACleanup();
}
