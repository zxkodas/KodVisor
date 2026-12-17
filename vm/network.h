// What is at the other end of the network card's cable. For the guest it's a small network
// with one other computer: the "gateway", the door to the rest of the world. Our program
// plays that part.
//
// Each computer has two addresses. The MAC belongs to the card, and only works inside one
// network. The IP works across the world, and is written like 10.0.2.2.
#ifndef NETWORK_H
#define NETWORK_H

#include "tcp.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// 10.0.2.2 and 10.0.2.15. Addresses that start with 10 are for private networks, so nobody
// on the internet has them. VirtualBox uses these two as well.
#define GATEWAY_IP 0x0A000202
#define GUEST_IP 0x0A00020F
// 255.255.255.0. The part of an IP that is the same for the whole network: here, 10.0.2.
#define NETWORK_MASK 0xFFFFFF00

#define DNS_PORT 53

typedef struct {
    void *context; // passed to the two functions
    // A packet for the guest's card. Returns false if the card has no room for it.
    bool (*to_guest)(void *context, const uint8_t *packet, size_t size);
    // Data that has to leave the PC with UDP. If the IP is GATEWAY_IP, it's a question
    // about a name, for the DNS server.
    void (*to_world)(void *context, const Conversation *who, const uint8_t *data, size_t size);
    uint8_t guest_mac[6]; // learned from what the guest sends
    // A server of this PC that the guest may use, at this port of GATEWAY_IP. 0 means none.
    uint16_t shared_port;
    Tcp tcp;
} Network;

// The Network must stay where it is in memory.
void network_init(Network *network, void *context,
                  bool (*to_guest)(void *context, const uint8_t *packet, size_t size),
                  void (*to_world)(void *context, const Conversation *who,
                                   const uint8_t *data, size_t size));
void network_destroy(Network *network);

// The guest sent this packet. If the gateway itself answers, to_guest is called before this
// returns.
void network_handle(Network *network, const uint8_t *packet, size_t size);

// An answer from the world with UDP, for the guest. If it doesn't fit in one packet, it's lost.
void network_receive(Network *network, const Conversation *who, const uint8_t *data, size_t size);

// Adds up the bytes in a special way. Packets carry the result, to notice damage on the way.
// For a good packet that includes it, this returns 0.
uint16_t network_checksum(const uint8_t *bytes, size_t size);

#endif
