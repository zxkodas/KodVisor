// DHCP: how a computer that was just connected gets its address. It doesn't know anybody
// yet, so it asks everyone, and the gateway answers.
#ifndef DHCP_H
#define DHCP_H

#include <stddef.h>
#include <stdint.h>

#define DHCP_SERVER_PORT 67
#define DHCP_CLIENT_PORT 68
#define DHCP_ANSWER_SIZE 300 // old systems ignore shorter ones

// Reads a question from the guest and writes the answer, which always has DHCP_ANSWER_SIZE
// bytes. Returns that size, or 0 if the question needs no answer.
size_t dhcp_answer(const uint8_t *question, size_t size, uint8_t answer[DHCP_ANSWER_SIZE]);

#endif
