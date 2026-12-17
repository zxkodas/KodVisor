// The network card. It isn't a copy of a real one. It follows "virtio", a standard made for
// VMs: the guest knows that the card is a program, so both sides can keep it simple.
// https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html
// Like the other devices, it's plain C and the tests can use it alone.
#ifndef NETCARD_H
#define NETCARD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The card has no ports. The guest reads and writes these memory addresses, where there is
// no RAM. The name for that is MMIO, memory-mapped I/O.
#define NETCARD_ADDRESS 0xD0000000
#define NETCARD_SIZE 0x200

#define NETCARD_MAX_PACKET 1514 // the longest one on a normal network, in bytes
#define NETCARD_QUEUE_MAX 256

// A queue is how packets travel. It's made of three lists in the guest's memory:
// buffers    pieces of memory, with their address and size
// available  the guest writes here: "you can use this buffer"
// used       we write here: "I'm done with this buffer"
typedef struct {
    uint64_t buffers, available, used; // where each list is
    uint32_t size;                     // how many entries each list has
    bool ready;
    uint16_t next;                     // the next entry of "available" to look at
} NetQueue;

#define NETCARD_RECEIVE 0 // empty buffers, for packets that go to the guest
#define NETCARD_SEND 1    // full buffers, with packets from the guest
#define NETCARD_QUEUE_COUNT 2

typedef struct {
    uint8_t *memory; // the guest's RAM
    size_t memory_size;
    void *context; // passed to send
    void (*send)(void *context, const uint8_t *packet, size_t size);
    NetQueue queues[NETCARD_QUEUE_COUNT];
    uint32_t chosen_queue;    // the one that the guest is setting up
    uint32_t chosen_features; // which half of the features the guest reads or writes
    uint64_t features;        // what the guest wants to use
    uint32_t status;          // how far the guest is with its setup
    uint32_t reasons;         // why we called, until the guest says that it knows
    bool must_call;           // and the CPU hasn't been told yet
} NetCard;

extern const uint8_t NETCARD_MAC[6]; // the card's own address. See network.h

// "send" receives each packet that the guest sends. It may call netcard_receive.
void netcard_init(NetCard *card, uint8_t *memory, size_t memory_size, void *context,
                  void (*send)(void *context, const uint8_t *packet, size_t size));

// "offset" is the address minus NETCARD_ADDRESS.
uint32_t netcard_read(const NetCard *card, uint64_t offset, uint8_t size);
void netcard_write(NetCard *card, uint64_t offset, uint8_t size, uint32_t value);

// A packet arrives. If the guest has no room for it, it's lost and this returns false. That's
// normal in a network: whoever sent it tries again.
bool netcard_receive(NetCard *card, const uint8_t *packet, size_t size);

// Returns true once for each interrupt that is due.
bool netcard_take_call(NetCard *card);

#endif
