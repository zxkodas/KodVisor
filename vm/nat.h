// Carries the guest's data to the world, and the answers back. Nobody outside knows the
// address 10.0.2.15, so an answer to it would never arrive. So for each conversation of the
// guest we open one of our own, as any Windows program does, and remember which is which.
// That's called NAT, network address translation. A home router does the same.
#ifndef NAT_H
#define NAT_H

#include "network.h"

#include <stdbool.h>

#define NAT_MAX 64 // conversations at the same time

typedef struct {
    bool open;
    Conversation who;   // as the guest sees it
    uintptr_t socket;   // Windows's end of it. A socket is like a file, but for the network
    uint64_t last_used; // compared with "uses" below
} NatEntry; // only for UDP. The connections of TCP are in Tcp

typedef struct {
    void *context; // passed to the two functions
    void (*wake)(void *context);
    void (*to_guest)(void *context, const Conversation *who, const uint8_t *data, size_t size);
    Tcp *tcp;
    NatEntry entries[NAT_MAX];
    uint64_t uses;         // how many packets the guest sent in total
    volatile long arrived; // something came since the last nat_update. Two threads change it
    // These belong to Windows.
    bool started;
    void *event;
    void *wait;
} Nat;

// "wake" is called from another thread when something arrives. Then call nat_update from the
// main thread, which calls "to_guest" for each answer that came with UDP. What comes with TCP
// goes into the pipes of "tcp". The Nat must stay where it is in memory.
bool nat_create(Nat *nat, Tcp *tcp, void *context, void (*wake)(void *context),
                void (*to_guest)(void *context, const Conversation *who,
                                 const uint8_t *data, size_t size));
// Call tcp_destroy before this, because its sockets belong to the NAT.
void nat_destroy(Nat *nat);

// Sends data with UDP from the guest. If it isn't possible, the data is lost. That's normal in a
// network: whoever sent it tries again.
void nat_send(Nat *nat, const Conversation *who, const uint8_t *data, size_t size);

// It's quick if nothing arrived, so call it often.
void nat_update(Nat *nat);

// These are for nat.c and nat_tcp.c only.
uint32_t nat_real_ip(const Conversation *who); // or 0 if there is none
void nat_update_tcp(Nat *nat, bool arrived);
void nat_close_socket(uintptr_t socket, bool reset);

#endif
