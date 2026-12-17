// TCP, the guest's side. UDP sends single messages and some may get lost. TCP is a
// connection: both sides send a stream of bytes, and all of them arrive, in order.
//
// The guest believes that it talks to a server far away, but its connection ends here, in our
// program. Windows makes a second connection, to the real server (see nat_tcp.c). Between the
// two there are only two pipes, one for each direction.
#ifndef TCP_H
#define TCP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Many programs share one IP, so each one also has a number, its port. (It has nothing to do
// with the ports of devices.) These three say which program in the guest talks to whom.
typedef struct {
    uint16_t guest_port;
    uint16_t port;
    uint32_t ip;
} Conversation;

#define TCP_MAX 64          // connections at the same time
#define TCP_MAX_DATA 1460   // what fits in one packet, without the three headers
#define TCP_PIPE_SIZE 65535 // the most room that a packet can announce
#define TCP_NEVER UINT64_MAX

// Bytes that wait to go on.
typedef struct {
    size_t size;
    uint8_t bytes[TCP_PIPE_SIZE];
} Pipe;

typedef enum {
    TCP_WANTED,    // the guest asked for it. The NAT has to open a socket
    TCP_OPENING,   // Windows is calling the server
    TCP_ANSWERING, // the server accepted, and the guest has to confirm that it knows
    TCP_OPEN
} TcpState;

typedef struct {
    TcpState state;
    Conversation who;
    uintptr_t socket; // it exists in every state except TCP_WANTED
    bool changed;     // a packet came from the guest, so the NAT has to look at this one

    Pipe to_world;
    uint32_t expected;     // the number of the next byte from the guest
    uint32_t told_end;     // the guest knows that it may send up to this number
    bool must_confirm;     // the guest doesn't know yet that we got its last bytes
    bool guest_finished;   // it won't send more
    bool world_knows;      // and the NAT has passed that on

    Pipe to_guest;         // bytes stay here until the guest confirms them
    uint32_t first;        // the number of the first byte in the pipe
    size_t next;           // the position in the pipe of the next byte to send
    size_t sent;           // how many we have sent at least once
    size_t guest_room;     // how many the guest can take, counted from "first"
    uint64_t send_again;   // when to stop waiting for a confirmation
    bool world_finished;   // the server won't send more
    bool guest_knows;      // and the guest has confirmed that
} TcpConnection;

typedef struct {
    void *context; // passed to send
    // Sends a TCP packet to the guest, without its checksum. Returns false if it was lost.
    bool (*send)(void *context, const Conversation *who, uint8_t *packet, size_t size);
    // The NAT sets this one. "reset" means that the connection broke, instead of ending well.
    void (*close_socket)(uintptr_t socket, bool reset);
    TcpConnection *connections[TCP_MAX]; // NULL where there is none
    bool changed;         // there may be something to do
    uint64_t next_time;   // when to call tcp_update even if nothing changed, or TCP_NEVER
    uint32_t next_number; // for the next connection
} Tcp;

void tcp_init(Tcp *tcp, void *context,
              bool (*send)(void *context, const Conversation *who, uint8_t *packet, size_t size));
void tcp_destroy(Tcp *tcp);

// The guest sent this packet, and its checksum is right. "allowed" says if the guest may talk
// to that computer. If not, it's told at once that nobody is there.
void tcp_handle(Tcp *tcp, const Conversation *who, const uint8_t *packet, size_t size,
                bool allowed);

// Sends what is due to the guest. "now" is in nanoseconds. It's quick if there is nothing to
// do, so call it often.
void tcp_update(Tcp *tcp, uint64_t now);

// For the NAT. The server accepted the connection.
void tcp_opened(Tcp *tcp, TcpConnection *connection);
// For the NAT. The connection failed. The guest is told, and the connection is deleted.
void tcp_break(Tcp *tcp, TcpConnection *connection);

void pipe_add(Pipe *pipe, const uint8_t *bytes, size_t size); // it must fit
void pipe_remove(Pipe *pipe, size_t size); // the oldest ones

#endif
