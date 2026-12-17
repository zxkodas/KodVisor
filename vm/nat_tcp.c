// The world's side of TCP: moves bytes between the pipes of each connection and a socket of
// Windows, which does the hard work with the real server.
#include "nat.h"

#include <winsock2.h> // must come before windows.h
#include <windows.h>

void nat_close_socket(uintptr_t socket, bool reset)
{
    if (reset) {
        // Normally Windows says goodbye politely. This makes it send a RST, so the server
        // knows that something is missing.
        struct linger now = {.l_onoff = 1, .l_linger = 0};
        setsockopt(socket, SOL_SOCKET, SO_LINGER, (const char *)&now, sizeof(now));
    }
    closesocket(socket);
}

// Starts to call the server. Returns false if it isn't possible.
static bool open_socket(Nat *nat, TcpConnection *c)
{
    uint32_t ip = nat_real_ip(&c->who);
    if (!ip) return false;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP); // "STREAM" means TCP
    if (s == INVALID_SOCKET) return false;
    c->socket = s;
    c->state = TCP_OPENING; // from now on, the socket is closed together with the connection

    // Windows likes to wait for more data before it sends a little. The guest has already
    // decided when to send, and waiting twice would make ssh feel slow.
    BOOL yes = TRUE;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&yes, sizeof(yes));
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(c->who.port)};
    to.sin_addr.s_addr = htonl(ip);
    // From WSAEventSelect on, no function waits. connect only starts, and the event tells us
    // when it's done.
    return WSAEventSelect(s, nat->event, FD_CONNECT | FD_READ | FD_WRITE | FD_CLOSE) == 0
        && (connect(s, (struct sockaddr *)&to, sizeof(to)) == 0
            || WSAGetLastError() == WSAEWOULDBLOCK);
}

// Looks if the server answered. Returns false if it doesn't want to talk, or isn't there.
static bool check_opening(Tcp *tcp, TcpConnection *c)
{
    WSANETWORKEVENTS events;
    if (WSAEnumNetworkEvents(c->socket, NULL, &events) != 0) return false;
    if (!(events.lNetworkEvents & FD_CONNECT)) return true; // not yet
    if (events.iErrorCode[FD_CONNECT_BIT] != 0) return false;
    tcp_opened(tcp, c);
    return true;
}

// These two return false if the connection broke. If a pipe is full, or Windows can't take
// more, the rest waits. That way a fast side doesn't drown a slow one.
static bool send_to_world(TcpConnection *c)
{
    while (c->to_world.size) {
        int count = send(c->socket, (const char *)c->to_world.bytes, (int)c->to_world.size, 0);
        if (count < 0) return WSAGetLastError() == WSAEWOULDBLOCK;
        pipe_remove(&c->to_world, (size_t)count);
    }
    if (c->guest_finished && !c->world_knows) {
        shutdown(c->socket, SD_SEND); // this sends our FIN. We can still receive
        c->world_knows = true;
    }
    return true;
}

static bool receive_from_world(TcpConnection *c)
{
    Pipe *pipe = &c->to_guest;
    while (!c->world_finished && pipe->size < TCP_PIPE_SIZE) {
        int count = recv(c->socket, (char *)pipe->bytes + pipe->size,
                         (int)(TCP_PIPE_SIZE - pipe->size), 0);
        if (count < 0) return WSAGetLastError() == WSAEWOULDBLOCK;
        if (count == 0) c->world_finished = true;
        pipe->size += (size_t)count;
    }
    return true;
}

static bool update_connection(Nat *nat, TcpConnection *c)
{
    if (c->state == TCP_WANTED) return open_socket(nat, c);
    if (c->state == TCP_OPENING && !check_opening(nat->tcp, c)) return false;
    if (c->state == TCP_OPENING) return true;
    return send_to_world(c) && receive_from_world(c);
}

void nat_update_tcp(Nat *nat, bool arrived)
{
    Tcp *tcp = nat->tcp;
    if (!arrived && !tcp->changed) return;
    tcp->changed = true; // we may put something in a pipe, so tcp_update has to look
    for (int i = 0; i < TCP_MAX; i++) {
        TcpConnection *c = tcp->connections[i];
        // All the sockets share one event, so we don't know which one it was.
        if (c && (arrived || c->changed) && !update_connection(nat, c)) tcp_break(tcp, c);
    }
}
