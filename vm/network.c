// Reads the guest's packets and answers them. A packet is like an envelope in an envelope:
//
//   Ethernet (14 bytes)  which card it goes to, and what is inside
//     ARP                "who has this IP?"
//     IP (20 bytes)      which computer it goes to, and what is inside
//       ICMP             "are you there?", what ping sends
//
// Numbers in packets have their big end first, unlike in a PC: 0x0800 is the bytes 08 00.
#include "network.h"

#include <stdbool.h>
#include <string.h>

static const uint8_t GATEWAY_MAC[6] = {0x02, 0, 0, 0, 0, 0x02};

#define MAX_PACKET 1514

// Ethernet
#define TO_MAC 0
#define FROM_MAC 6
#define CONTENT_KIND 12
#define CONTENT 14
#define KIND_IP 0x0800
#define KIND_ARP 0x0806

// ARP, counted from CONTENT
#define ARP_KINDS 0      // which kinds of addresses: 6 bytes that are always the same for us
#define ARP_OPERATION 6
#define ARP_FROM_MAC 8
#define ARP_FROM_IP 14
#define ARP_TO_MAC 18
#define ARP_TO_IP 24
#define ARP_SIZE 28
#define ARP_QUESTION 1
#define ARP_ANSWER 2

// IP, counted from CONTENT
#define IP_VERSION 0     // and the size of this header
#define IP_SIZE 2        // with everything inside
#define IP_PIECE 6       // not zero if this is only a piece of a longer packet
#define IP_TIME_LEFT 8   // how many more computers it may go through
#define IP_PROTOCOL 9
#define IP_CHECKSUM 10
#define IP_FROM 12
#define IP_TO 16
#define IP_HEADER 20
#define PROTOCOL_ICMP 1

// ICMP, counted from the end of the IP header
#define ICMP_KIND 0
#define ICMP_CHECKSUM 2
#define ICMP_HEADER 8
#define ICMP_PING 8
#define ICMP_PONG 0

void network_init(Network *network, void *context,
                  void (*to_guest)(void *context, const uint8_t *packet, size_t size))
{
    *network = (Network){.context = context, .to_guest = to_guest};
}

static uint16_t read16(const uint8_t *from)
{
    return (uint16_t)(from[0] << 8 | from[1]);
}

static uint32_t read32(const uint8_t *from)
{
    return (uint32_t)read16(from) << 16 | read16(from + 2);
}

static void write16(uint8_t *to, uint16_t value)
{
    to[0] = (uint8_t)(value >> 8);
    to[1] = (uint8_t)value;
}

static void write32(uint8_t *to, uint32_t value)
{
    write16(to, (uint16_t)(value >> 16));
    write16(to + 2, (uint16_t)value);
}

uint16_t network_checksum(const uint8_t *bytes, size_t size)
{
    uint32_t sum = 0;
    for (size_t i = 0; i + 1 < size; i += 2) sum += read16(bytes + i);
    if (size % 2) sum += bytes[size - 1] << 8; // as if a zero came after it
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)~sum;
}

// Sends an answer. It only needs the content: the envelope is the same for all of them.
static void answer(Network *network, const uint8_t *question, uint8_t *packet, size_t size)
{
    memcpy(packet + TO_MAC, question + FROM_MAC, 6);
    memcpy(packet + FROM_MAC, GATEWAY_MAC, 6);
    memcpy(packet + CONTENT_KIND, question + CONTENT_KIND, 2);
    network->to_guest(network->context, packet, size);
}

// Before the guest can send anything to an IP, it has to know the MAC. So it asks everyone,
// and only the owner of the IP answers.
static void handle_arp(Network *network, const uint8_t *packet, size_t size)
{
    static const uint8_t kinds[6] = {0, 1, 8, 0, 6, 4}; // Ethernet and IP, and their sizes
    const uint8_t *arp = packet + CONTENT;
    if (size < CONTENT + ARP_SIZE || memcmp(arp + ARP_KINDS, kinds, sizeof(kinds)) != 0) return;
    if (read16(arp + ARP_OPERATION) != ARP_QUESTION || read32(arp + ARP_TO_IP) != GATEWAY_IP) return;

    uint8_t reply[CONTENT + ARP_SIZE];
    uint8_t *to = reply + CONTENT;
    memcpy(to + ARP_KINDS, kinds, sizeof(kinds));
    write16(to + ARP_OPERATION, ARP_ANSWER);
    memcpy(to + ARP_FROM_MAC, GATEWAY_MAC, 6);
    write32(to + ARP_FROM_IP, GATEWAY_IP);
    memcpy(to + ARP_TO_MAC, arp + ARP_FROM_MAC, 10); // the MAC and the IP of who asked
    answer(network, packet, reply, sizeof(reply));
}

// ping sends any bytes it likes, and expects the same ones back.
static void handle_ping(Network *network, const uint8_t *packet, size_t ip_size)
{
    const uint8_t *ip = packet + CONTENT;
    const uint8_t *icmp = ip + IP_HEADER;
    size_t icmp_size = ip_size - IP_HEADER;
    if (icmp_size < ICMP_HEADER || icmp[ICMP_KIND] != ICMP_PING) return;
    if (network_checksum(icmp, icmp_size) != 0) return; // damaged

    uint8_t reply[MAX_PACKET];
    uint8_t *to = reply + CONTENT;
    memcpy(to, ip, ip_size);
    to[IP_TIME_LEFT] = 64;
    memcpy(to + IP_FROM, ip + IP_TO, 4);
    memcpy(to + IP_TO, ip + IP_FROM, 4);
    write16(to + IP_CHECKSUM, 0); // it doesn't count itself
    write16(to + IP_CHECKSUM, network_checksum(to, IP_HEADER));

    to += IP_HEADER;
    to[ICMP_KIND] = ICMP_PONG;
    write16(to + ICMP_CHECKSUM, 0);
    write16(to + ICMP_CHECKSUM, network_checksum(to, icmp_size));
    answer(network, packet, reply, CONTENT + ip_size);
}

static void handle_ip(Network *network, const uint8_t *packet, size_t size)
{
    const uint8_t *ip = packet + CONTENT;
    if (size < CONTENT + IP_HEADER || ip[IP_VERSION] != 0x45) return; // no extra options
    // Short packets have zeros at the end, so trust the size that is written inside.
    size_t ip_size = read16(ip + IP_SIZE);
    if (ip_size < IP_HEADER || ip_size > size - CONTENT) return;
    if (network_checksum(ip, IP_HEADER) != 0) return; // damaged
    bool is_piece = (read16(ip + IP_PIECE) & 0x3FFF) != 0;
    if (is_piece || read32(ip + IP_TO) != GATEWAY_IP) return;

    if (ip[IP_PROTOCOL] == PROTOCOL_ICMP) handle_ping(network, packet, ip_size);
}

void network_handle(Network *network, const uint8_t *packet, size_t size)
{
    if (size < CONTENT || size > MAX_PACKET) return;
    switch (read16(packet + CONTENT_KIND)) {
    case KIND_ARP: handle_arp(network, packet, size); break;
    case KIND_IP: handle_ip(network, packet, size); break;
    default: break; // Linux also tries IPv6, the newer kind of IP. Nobody answers it here
    }
}
