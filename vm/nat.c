// The NAT itself, and UDP. The part for TCP is in nat_tcp.c.
#include "nat.h"

#include <winsock2.h> // must come before windows.h
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <stdlib.h>

// Tell the linker where the functions for the network are.
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")

#define MAX_DATA 1472       // what fits in one packet, without the three headers
#define PACKETS_PER_TURN 64

// Runs in a thread of Windows. The main thread may be stuck inside the guest, so this only
// leaves a note and wakes it.
static void CALLBACK something_arrived(void *context, BOOLEAN timed_out)
{
    (void)timed_out;
    Nat *nat = context;
    InterlockedExchange(&nat->arrived, 1);
    nat->wake(nat->context);
}

bool nat_create(Nat *nat, Tcp *tcp, void *context, void (*wake)(void *context),
                void (*to_guest)(void *context, const Conversation *who,
                                 const uint8_t *data, size_t size))
{
    *nat = (Nat){.tcp = tcp, .context = context, .wake = wake, .to_guest = to_guest};
    tcp->close_socket = nat_close_socket;
    WSADATA facts;
    nat->started = WSAStartup(MAKEWORD(2, 2), &facts) == 0;
    if (!nat->started) return false;
    // All the sockets share one event.
    nat->event = CreateEventW(NULL, FALSE, FALSE, NULL);
    return nat->event && RegisterWaitForSingleObject(&nat->wait, nat->event, something_arrived,
                                                     nat, INFINITE, WT_EXECUTEINWAITTHREAD);
}

void nat_destroy(Nat *nat)
{
    // This also waits until something_arrived isn't running, because it uses what we delete.
    if (nat->wait) UnregisterWaitEx(nat->wait, INVALID_HANDLE_VALUE);
    for (int i = 0; i < NAT_MAX; i++) {
        if (nat->entries[i].open) closesocket(nat->entries[i].socket);
    }
    if (nat->event) CloseHandle(nat->event);
    if (nat->started) WSACleanup();
    *nat = (Nat){0};
}

// The DNS server that Windows uses. It knows the IP of each name. Returns 0 if there is
// none. We ask each time, because it changes when the PC moves to another network.
static uint32_t dns_server(void)
{
    ULONG size = 0;
    if (GetNetworkParams(NULL, &size) != ERROR_BUFFER_OVERFLOW) return 0; // "it needs this size"
    FIXED_INFO *info = malloc(size);
    if (!info) return 0;
    IN_ADDR address = {0};
    if (GetNetworkParams(info, &size) == NO_ERROR) {
        inet_pton(AF_INET, info->DnsServerList.IpAddress.String, &address);
    }
    free(info);
    return ntohl(address.s_addr);
}

// The gateway is our program, so its address means nothing to Windows.
uint32_t nat_real_ip(const Conversation *who)
{
    if (who->ip != GATEWAY_IP) return who->ip;
    return who->port == DNS_PORT ? dns_server() : INADDR_LOOPBACK; // 127.0.0.1, this PC
}

static bool open_socket(Nat *nat, const Conversation *who, SOCKET *result)
{
    uint32_t ip = nat_real_ip(who);
    if (!ip) return false;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); // "DGRAM" means UDP
    if (s == INVALID_SOCKET) return false;

    // UDP has no real connections. Here, connect means "only talk to this one", so Windows
    // throws away what others send to us.
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(who->port)};
    to.sin_addr.s_addr = htonl(ip);
    // From WSAEventSelect on, recv doesn't wait if there's nothing to read.
    if (connect(s, (struct sockaddr *)&to, sizeof(to)) != 0
        || WSAEventSelect(s, nat->event, FD_READ) != 0) {
        closesocket(s);
        return false;
    }
    *result = s;
    return true;
}

// Finds the conversation, or starts it. Returns NULL if it isn't possible.
static NatEntry *find_entry(Nat *nat, const Conversation *who)
{
    NatEntry *best = &nat->entries[0];
    for (int i = 0; i < NAT_MAX; i++) {
        NatEntry *entry = &nat->entries[i];
        if (entry->open && entry->who.guest_port == who->guest_port
            && entry->who.ip == who->ip && entry->who.port == who->port) return entry;
        // A closed one has 0 here, so it goes before all the open ones.
        if (entry->last_used < best->last_used) best = entry;
    }
    // UDP never says that a conversation is over. So we keep them all, and when we need
    // room, we forget the one that has been quiet for the longest time.
    if (best->open) closesocket(best->socket);
    *best = (NatEntry){0};

    SOCKET s;
    if (!open_socket(nat, who, &s)) return NULL;
    *best = (NatEntry){.open = true, .who = *who, .socket = s};
    return best;
}

void nat_send(Nat *nat, const Conversation *who, const uint8_t *data, size_t size)
{
    NatEntry *entry = find_entry(nat, who);
    if (!entry) return;
    entry->last_used = ++nat->uses;
    send(entry->socket, (const char *)data, (int)size, 0);
}

static void receive(Nat *nat, const NatEntry *entry)
{
    // If more than this arrives at once, Windows sets the event again for the rest. So a
    // flood of packets can't keep us here while the guest waits.
    for (int i = 0; i < PACKETS_PER_TURN; i++) {
        uint8_t data[MAX_DATA];
        int size = recv(entry->socket, (char *)data, sizeof(data), 0);
        if (size >= 0) {
            nat->to_guest(nat->context, &entry->who, data, (size_t)size);
            continue;
        }
        // These two are about one packet, and there may be more after it: one that we sent
        // was refused, or one that came was too long.
        int error = WSAGetLastError();
        if (error != WSAECONNRESET && error != WSAEMSGSIZE) return;
    }
}

void nat_update(Nat *nat)
{
    // Erase the note before reading. If something arrives in the middle, it's noted again.
    bool arrived = nat->arrived && InterlockedExchange(&nat->arrived, 0);
    for (int i = 0; arrived && i < NAT_MAX; i++) {
        if (nat->entries[i].open) receive(nat, &nat->entries[i]);
    }
    nat_update_tcp(nat, arrived);
}
