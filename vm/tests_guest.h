// A fake guest that speaks TCP, for tests_tcp.c and tests_nat_tcp.c. tests_nat.c uses the part
// that is the same with UDP.
#ifndef TESTS_GUEST_H
#define TESTS_GUEST_H

#include "network.h"

#define FIN 1
#define SYN 2
#define RST 4
#define PSH 8
#define ACK 16

#define SECOND 1000000000ull
#define SERVER 0x08080808
#define ROOM 60000 // what the guest says that it can take

extern Network network;
extern Tcp *const tcp;
extern uint8_t sent[1600]; // the last packet for the guest
extern size_t sent_size;
extern int sent_count;
extern bool card_is_full;
extern uint64_t now;

// What the guest knows.
extern Conversation who;
extern uint32_t guest_number; // of its next byte
extern uint32_t our_number;   // what it expects from us
extern uint16_t guest_room;

void start_network(void);

// Writes a packet from the guest. Returns its size.
size_t make_tcp(uint8_t *packet, uint8_t flags, uint32_t number, const void *data, size_t size);
void guest_sends(uint8_t flags, uint32_t number, const void *data, size_t size);

// Checks the last packet for the guest, and how many there were since the last check.
void expect_packet(int count, uint8_t flags, uint32_t number, uint32_t confirms, size_t size);

// --- The same with TCP and UDP ---

// Writes the Ethernet and IP headers of a packet. "protocol" is 6 for TCP and
// 17 for UDP. "size" is what comes after them.
void write_start(uint8_t *packet, uint8_t protocol, uint32_t from, uint32_t to, size_t size);

// The checksum of what comes after these headers. It is 0 if the packet has the right one.
uint16_t content_sum(const uint8_t *packet, size_t size);

// For the NAT: it calls "wake", which signals the event "woken".
extern void *woken;
void wake(void *context);

// Opens a server on this PC, and returns its socket. Port 0 means any free one.
uintptr_t open_server(bool is_tcp, uint16_t port, uint16_t *real_port);

#endif
