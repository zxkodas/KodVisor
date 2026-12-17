// How TCP keeps its promise: every byte has a number. Who receives bytes confirms them, by
// answering with the number that it expects next. Who sends them keeps a copy until then, and
// sends it again if the confirmation doesn't come.
//
// A connection starts with three packets:
//   guest  SYN        "let's talk. My first number is this one"
//   we     SYN + ACK  "fine, and mine is this one"
//   guest  ACK        "I got it"
// At the end, each side sends FIN, "I won't send more", and the other one confirms it. SYN and
// FIN use up one number each, as if they were a byte. RST means "there's no such connection".
//
// Nothing that the guest sends is lost on the way to us. In the other direction, the card may
// have no room for a packet.
#include "tcp.h"
#include "packet.h"

#include <stdlib.h>
#include <string.h>

// Where each thing is in a packet
#define FROM_PORT 0
#define TO_PORT 2
#define NUMBER 4     // of the first byte of data
#define CONFIRMS 8   // the number that the sender expects next
#define HEADER_LENGTH 12 // in its upper half, and counted in pieces of 4 bytes
#define FLAGS 13
#define ROOM 14      // how many more bytes the sender can take. It's called the window
#define HEADER 20

#define FIN 0x01
#define SYN 0x02
#define RST 0x04
#define PSH 0x08 // "don't wait for more, give this to the program now"
#define ACK 0x10 // CONFIRMS is valid

#define SIZE_OPTION 4 // bytes. It goes after the header of a SYN
#define PATIENCE 500000000ull // half a second, in nanoseconds
// Tell the guest about more room only when it's worth a packet.
#define ROOM_STEP (2 * TCP_MAX_DATA)

void pipe_add(Pipe *pipe, const uint8_t *bytes, size_t size)
{
    memcpy(pipe->bytes + pipe->size, bytes, size);
    pipe->size += size;
}

void pipe_remove(Pipe *pipe, size_t size)
{
    pipe->size -= size;
    memmove(pipe->bytes, pipe->bytes + size, pipe->size);
}

static size_t smaller(size_t a, size_t b)
{
    return a < b ? a : b;
}

void tcp_init(Tcp *tcp, void *context,
              bool (*send)(void *context, const Conversation *who, uint8_t *packet, size_t size))
{
    *tcp = (Tcp){.context = context, .send = send, .next_time = TCP_NEVER};
}

static void delete_connection(Tcp *tcp, TcpConnection *c, bool reset)
{
    for (int i = 0; i < TCP_MAX; i++) {
        if (tcp->connections[i] == c) tcp->connections[i] = NULL;
    }
    if (c->state != TCP_WANTED && tcp->close_socket) tcp->close_socket(c->socket, reset);
    free(c);
}

void tcp_destroy(Tcp *tcp)
{
    for (int i = 0; i < TCP_MAX; i++) {
        if (tcp->connections[i]) delete_connection(tcp, tcp->connections[i], false);
    }
}

// --- To the guest ---

static void write_header(uint8_t *packet, const Conversation *who, uint8_t flags,
                         uint32_t number, uint32_t confirms, uint16_t room)
{
    memset(packet, 0, HEADER);
    write16(packet + FROM_PORT, who->port);
    write16(packet + TO_PORT, who->guest_port);
    write32(packet + NUMBER, number);
    write32(packet + CONFIRMS, confirms);
    packet[HEADER_LENGTH] = (HEADER / 4) << 4;
    packet[FLAGS] = flags;
    write16(packet + ROOM, room);
}

// Every packet also confirms what we got. Returns false if it was lost.
static bool send_packet(Tcp *tcp, TcpConnection *c, uint8_t flags, size_t position, size_t size)
{
    uint8_t packet[HEADER + TCP_MAX_DATA];
    size_t room = TCP_PIPE_SIZE - c->to_world.size;
    write_header(packet, &c->who, flags | ACK, c->first + (uint32_t)position, c->expected,
                 (uint16_t)room);
    if (flags & SYN) {
        // Option 2: the longest data that we take in one packet.
        packet[HEADER] = 2;
        packet[HEADER + 1] = SIZE_OPTION;
        write16(packet + HEADER + 2, TCP_MAX_DATA);
        packet[HEADER_LENGTH] = ((HEADER + SIZE_OPTION) / 4) << 4;
        size = SIZE_OPTION;
    } else if (size) {
        memcpy(packet + HEADER, c->to_guest.bytes + position, size);
    }
    if (!tcp->send(tcp->context, &c->who, packet, HEADER + size)) return false;
    c->must_confirm = false;
    c->told_end = c->expected + (uint32_t)room;
    return true;
}

// Answers a packet that doesn't belong to any connection.
static void refuse(Tcp *tcp, const Conversation *who, const uint8_t *packet, size_t data_size)
{
    uint8_t reply[HEADER];
    uint8_t flags = packet[FLAGS];
    if (flags & RST) return; // never answer one with another one, or it would never end
    if (flags & ACK) {
        write_header(reply, who, RST, read32(packet + CONFIRMS), 0, 0);
    } else {
        uint32_t end = read32(packet + NUMBER) + (uint32_t)data_size
                     + ((flags & SYN) != 0) + ((flags & FIN) != 0);
        write_header(reply, who, RST | ACK, 0, end, 0);
    }
    tcp->send(tcp->context, who, reply, sizeof(reply));
}

// Sends the second packet of the three. Until the guest confirms it, we repeat it.
static void send_answer(Tcp *tcp, TcpConnection *c, uint64_t now)
{
    if (c->send_again != TCP_NEVER && now < c->send_again) return;
    send_packet(tcp, c, SYN, 0, 0);
    c->send_again = now + PATIENCE;
}

static void send_data(Tcp *tcp, TcpConnection *c, uint64_t now)
{
    if (now >= c->send_again) { // something was lost, so go back to the start of the pipe
        c->next = 0;
        c->send_again = TCP_NEVER;
    }
    bool lost = false;
    // The FIN goes after the last byte, and counts as one more.
    size_t end = c->guest_knows ? 0 : c->to_guest.size + c->world_finished;
    while (c->next < end) {
        size_t room = c->guest_room > c->next ? c->guest_room - c->next : 0;
        size_t size = smaller(smaller(c->to_guest.size - c->next, TCP_MAX_DATA), room);
        bool is_last = c->world_finished && c->next + size == c->to_guest.size;
        // If the guest has no room, it tells us when it has. We don't have to ask.
        if (!size && !is_last) break;
        if (!send_packet(tcp, c, is_last ? PSH | FIN : PSH, c->next, size)) {
            lost = true; // the next ones would be lost too
            break;
        }
        c->next += size + is_last;
        if (c->next > c->sent) c->sent = c->next;
    }

    uint32_t room_end = c->expected + (uint32_t)(TCP_PIPE_SIZE - c->to_world.size);
    if (c->must_confirm || room_end - c->told_end >= ROOM_STEP) {
        if (!send_packet(tcp, c, 0, c->sent, 0)) lost = true;
    }

    if (!c->sent && !lost) c->send_again = TCP_NEVER;
    else if (c->send_again == TCP_NEVER) c->send_again = now + PATIENCE;
}

void tcp_update(Tcp *tcp, uint64_t now)
{
    if (!tcp->changed && now < tcp->next_time) return;
    tcp->changed = false;
    tcp->next_time = TCP_NEVER;
    for (int i = 0; i < TCP_MAX; i++) {
        TcpConnection *c = tcp->connections[i];
        if (!c) continue;
        c->changed = false;
        if (c->state == TCP_ANSWERING) send_answer(tcp, c, now);
        if (c->state == TCP_OPEN) send_data(tcp, c, now);
        if (c->guest_knows && c->world_knows && !c->must_confirm) {
            delete_connection(tcp, c, false); // both sides finished
        } else if (c->send_again < tcp->next_time) {
            tcp->next_time = c->send_again;
        }
    }
}

void tcp_opened(Tcp *tcp, TcpConnection *c)
{
    c->state = TCP_ANSWERING;
    tcp->changed = true;
}

void tcp_break(Tcp *tcp, TcpConnection *c)
{
    uint8_t packet[HEADER];
    // Before TCP_OPEN, the guest doesn't know our numbers. It only looks at what we confirm.
    write_header(packet, &c->who, RST | ACK, c->first + (uint32_t)c->sent, c->expected, 0);
    tcp->send(tcp->context, &c->who, packet, sizeof(packet));
    delete_connection(tcp, c, true);
}

// --- From the guest ---

static TcpConnection *find_connection(Tcp *tcp, const Conversation *who)
{
    for (int i = 0; i < TCP_MAX; i++) {
        TcpConnection *c = tcp->connections[i];
        if (c && c->who.guest_port == who->guest_port && c->who.ip == who->ip
            && c->who.port == who->port) return c;
    }
    return NULL;
}

// Returns false if there are too many.
static bool start_connection(Tcp *tcp, const Conversation *who, uint32_t number)
{
    for (int i = 0; i < TCP_MAX; i++) {
        if (tcp->connections[i]) continue;
        TcpConnection *c = calloc(1, sizeof(TcpConnection));
        if (!c) return false;
        c->state = TCP_WANTED;
        c->who = *who;
        c->expected = number + 1; // after the SYN
        c->first = tcp->next_number;
        tcp->next_number += 0x100000; // far away, so nobody mixes up two connections
        c->send_again = TCP_NEVER;
        c->changed = tcp->changed = true;
        tcp->connections[i] = c;
        return true;
    }
    return false;
}

// The guest says which bytes it has, so we don't need our copy of them.
static void handle_confirmation(TcpConnection *c, const uint8_t *packet)
{
    size_t count = read32(packet + CONFIRMS) - c->first;
    if (count > c->sent) return; // an old packet, or nonsense
    c->guest_room = read16(packet + ROOM);
    if (count == 0) return;
    c->first += (uint32_t)count;
    c->sent -= count;
    c->next = c->next > count ? c->next - count : 0;
    c->send_again = TCP_NEVER; // it works, so start to wait from zero
    if (count > c->to_guest.size) { // the FIN too
        c->guest_knows = true;
        count = c->to_guest.size;
    }
    pipe_remove(&c->to_guest, count);
}

static void handle_data(TcpConnection *c, const uint8_t *packet, const uint8_t *data, size_t size)
{
    bool is_last = (packet[FLAGS] & FIN) != 0;
    // How much of this we already have, if the guest sends it again.
    uint32_t known = c->expected - read32(packet + NUMBER);
    if (known > size || c->guest_finished) {
        // All of it, or something before it is missing. The guest learns where we are. This
        // is also how it asks if we're still here.
        if (known || size || is_last) c->must_confirm = true;
        return;
    }
    if (!size && !is_last) return; // it only wanted to confirm something
    c->must_confirm = true;
    size_t fresh = size - known;
    size_t taken = smaller(fresh, TCP_PIPE_SIZE - c->to_world.size);
    pipe_add(&c->to_world, data + known, taken);
    c->expected += (uint32_t)taken;
    if (is_last && taken == fresh) {
        c->expected++;
        c->guest_finished = true;
    }
}

void tcp_handle(Tcp *tcp, const Conversation *who, const uint8_t *packet, size_t size,
                bool allowed)
{
    if (size < HEADER) return;
    size_t header = (size_t)(packet[HEADER_LENGTH] >> 4) * 4;
    if (header < HEADER || header > size) return;
    const uint8_t *data = packet + header;
    size_t data_size = size - header;
    uint8_t flags = packet[FLAGS];
    uint32_t number = read32(packet + NUMBER);

    TcpConnection *c = find_connection(tcp, who);
    if (!c) {
        bool is_new = allowed && (flags & (SYN | ACK | RST)) == SYN;
        if (!is_new || !start_connection(tcp, who, number)) refuse(tcp, who, packet, data_size);
        return;
    }
    c->changed = tcp->changed = true;

    if (flags & RST) {
        // Only believe it if its number makes sense.
        if (number - c->expected <= TCP_PIPE_SIZE) delete_connection(tcp, c, true);
        return;
    }
    if (flags & SYN) {
        // The guest didn't get our answer, so send it now. If it's open, the guest forgot
        // this connection and wants a new one. Our confirmation makes it send a RST.
        if (c->state == TCP_ANSWERING) c->send_again = TCP_NEVER;
        if (c->state == TCP_OPEN) c->must_confirm = true;
        return;
    }
    if (!(flags & ACK) || c->state == TCP_WANTED || c->state == TCP_OPENING) return;
    if (c->state == TCP_ANSWERING) {
        if (read32(packet + CONFIRMS) != c->first + 1) {
            refuse(tcp, who, packet, data_size);
            return;
        }
        c->first++; // after our SYN
        c->state = TCP_OPEN;
        c->send_again = TCP_NEVER;
    }
    handle_confirmation(c, packet);
    handle_data(c, packet, data, data_size);
}
