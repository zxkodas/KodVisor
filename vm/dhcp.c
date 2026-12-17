// The conversation has four messages:
//   guest  DISCOVER  "is there anyone who gives addresses?"
//   we     OFFER     "you can have 10.0.2.15"
//   guest  REQUEST   "I'd like 10.0.2.15, please"
//   we     ACK       "it's yours"
// It looks too long, but a network can have more than one server, and the guest has to
// choose. There's only one guest, so here the address is always the same.
#include "dhcp.h"
#include "network.h"
#include "packet.h"

#include <stdbool.h>
#include <string.h>

// Where each thing is in a message. The names in the standard are in brackets.
#define DIRECTION 0    // [op]
#define QUESTION 1
#define ANSWER 2
#define CURRENT_IP 12  // [ciaddr] the one that the guest already uses, or 0
#define YOUR_IP 16     // [yiaddr]
#define COPIED 44      // up to here, the answer repeats the question. It includes a number
                       // that the guest chose, to recognize the answer
#define MARK 236       // says that options follow
#define MARK_VALUE 0x63825363
#define OPTIONS 240

// Options. Each one is its number, its size and its content.
#define OPTION_NOTHING 0 // this one and the last one are only a number
#define OPTION_MASK 1
#define OPTION_GATEWAY 3
#define OPTION_DNS 6
#define OPTION_WANTED_IP 50
#define OPTION_DURATION 51
#define OPTION_MESSAGE 53
#define OPTION_SERVER 54
#define OPTION_END 255

#define DISCOVER 1
#define OFFER 2
#define REQUEST 3
#define ACK 5
#define NAK 6 // "no, you can't have that one"

// Returns the content of an option, or NULL if it isn't there with this size.
static const uint8_t *find_option(const uint8_t *message, size_t size, uint8_t number,
                                  uint8_t option_size)
{
    size_t at = OPTIONS;
    while (at < size && message[at] != OPTION_END) {
        if (message[at] == OPTION_NOTHING) {
            at++;
            continue;
        }
        if (at + 2 > size || at + 2 + message[at + 1] > size) return NULL; // cut off
        if (message[at] == number) {
            return message[at + 1] == option_size ? message + at + 2 : NULL;
        }
        at += 2 + (size_t)message[at + 1];
    }
    return NULL;
}

// Writes an option that is one number of 4 bytes. Returns where the next one goes.
static uint8_t *add_option(uint8_t *to, uint8_t number, uint32_t value)
{
    to[0] = number;
    to[1] = 4;
    write32(to + 2, value);
    return to + 6;
}

size_t dhcp_answer(const uint8_t *question, size_t size, uint8_t answer[DHCP_ANSWER_SIZE])
{
    if (size < OPTIONS || question[DIRECTION] != QUESTION) return 0;
    if (read32(question + MARK) != MARK_VALUE) return 0;
    const uint8_t *message = find_option(question, size, OPTION_MESSAGE, 1);
    if (!message || (*message != DISCOVER && *message != REQUEST)) return 0;

    uint8_t kind = OFFER;
    if (*message == REQUEST) {
        const uint8_t *server = find_option(question, size, OPTION_SERVER, 4);
        if (server && read32(server) != GATEWAY_IP) return 0; // it chose someone else
        const uint8_t *wanted = find_option(question, size, OPTION_WANTED_IP, 4);
        // A guest may remember an address from another network.
        kind = read32(wanted ? wanted : question + CURRENT_IP) == GUEST_IP ? ACK : NAK;
    }

    memset(answer, 0, DHCP_ANSWER_SIZE);
    memcpy(answer, question, COPIED);
    answer[DIRECTION] = ANSWER;
    write32(answer + YOUR_IP, kind == NAK ? 0 : GUEST_IP);
    write32(answer + MARK, MARK_VALUE);
    uint8_t *to = answer + OPTIONS;
    *to++ = OPTION_MESSAGE;
    *to++ = 1;
    *to++ = kind;
    to = add_option(to, OPTION_SERVER, GATEWAY_IP);
    if (kind != NAK) {
        to = add_option(to, OPTION_DURATION, UINT32_MAX); // in seconds. This means forever
        to = add_option(to, OPTION_MASK, NETWORK_MASK);
        to = add_option(to, OPTION_GATEWAY, GATEWAY_IP);
        to = add_option(to, OPTION_DNS, GATEWAY_IP);
    }
    *to = OPTION_END;
    return DHCP_ANSWER_SIZE;
}
