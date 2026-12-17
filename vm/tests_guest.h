// A fake guest that speaks TCP, for tests_tcp.c and tests_nat_tcp.c.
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
uint16_t tcp_sum(const uint8_t *packet, size_t tcp_size);
void guest_sends(uint8_t flags, uint32_t number, const void *data, size_t size);

// Checks the last packet for the guest, and how many there were since the last check.
void expect_packet(int count, uint8_t flags, uint32_t number, uint32_t confirms, size_t size);

#endif
