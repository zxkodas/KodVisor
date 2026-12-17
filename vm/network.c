// Reads the guest's packets and answers them. A packet is like an envelope in an envelope:
//
//   Ethernet (14 bytes)  which card it goes to, and what is inside
//     ARP                "who has this IP?"
//     IP (20 bytes)      which computer it goes to, and what is inside
//       ICMP             "are you there?", what ping sends
//       UDP (8 bytes)    which program it goes to, and its data
//       TCP (20 bytes)   the same for a connection. tcp.c takes care of it
#include "network.h"
#include "dhcp.h"
#include "packet.h"

#include <stdbool.h>
#include <string.h>

static const uint8_t GATEWAY_MAC[6] = {0x02, 0, 0, 0, 0, 0x02};

#define MAX_PACKET 1514
#define EVERYONE 0xFFFFFFFF // the IP 255.255.255.255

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
#define PROTOCOL_TCP 6
#define PROTOCOL_UDP 17

// ICMP, counted from the end of the IP header
#define ICMP_KIND 0
#define ICMP_CHECKSUM 2
#define ICMP_HEADER 8
#define ICMP_PING 8
#define ICMP_PONG 0

// UDP, also counted from the end of the IP header
#define UDP_FROM 0 // ports
#define UDP_TO 2
#define UDP_SIZE 4
#define UDP_CHECKSUM 6
#define UDP_HEADER 8

// TCP. We only need to know where its checksum is
#define TCP_CHECKSUM 16
#define TCP_HEADER 20

static bool send_tcp(void *context, const Conversation *who, uint8_t *segment, size_t size);

void network_init(Network *network, void *context,
                  bool (*to_guest)(void *context, const uint8_t *packet, size_t size),
                  void (*to_world)(void *context, const Conversation *who,
                                   const uint8_t *data, size_t size))
{
    *network = (Network){.context = context, .to_guest = to_guest, .to_world = to_world};
    tcp_init(&network->tcp, network, send_tcp);
}

void network_destroy(Network *network)
{
    tcp_destroy(&network->tcp);
}

static uint16_t checksum_from(uint32_t sum, const uint8_t *bytes, size_t size)
{
    for (size_t i = 0; i + 1 < size; i += 2) sum += read16(bytes + i);
    if (size % 2) sum += bytes[size - 1] << 8; // as if a zero came after it
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)~sum;
}

uint16_t network_checksum(const uint8_t *bytes, size_t size)
{
    return checksum_from(0, bytes, size);
}

// UDP and TCP also count some of the IP header: the two IPs, which are right before them, and
// the protocol and the size.
static uint16_t content_checksum(const uint8_t *ip, uint8_t protocol, size_t size)
{
    return checksum_from((uint32_t)(protocol + size), ip + IP_FROM, 8 + size);
}

// Writes the outer envelope and sends the packet. Returns false if it was lost.
static bool send_packet(Network *network, uint8_t *packet, uint16_t kind, size_t content_size)
{
    memcpy(packet + TO_MAC, network->guest_mac, 6);
    memcpy(packet + FROM_MAC, GATEWAY_MAC, 6);
    write16(packet + CONTENT_KIND, kind);
    return network->to_guest(network->context, packet, CONTENT + content_size);
}

static void write_ip_header(uint8_t *ip, uint8_t protocol, uint32_t from, uint32_t to,
                            size_t ip_size)
{
    memset(ip, 0, IP_HEADER);
    ip[IP_VERSION] = 0x45; // version 4, and a header of 5 x 4 bytes
    write16(ip + IP_SIZE, (uint16_t)ip_size);
    ip[IP_TIME_LEFT] = 64;
    ip[IP_PROTOCOL] = protocol;
    write32(ip + IP_FROM, from);
    write32(ip + IP_TO, to);
    write16(ip + IP_CHECKSUM, network_checksum(ip, IP_HEADER));
}

static void send_udp(Network *network, uint32_t from, uint16_t from_port,
                     uint32_t to, uint16_t to_port, const uint8_t *data, size_t size)
{
    uint8_t packet[MAX_PACKET];
    size_t udp_size = UDP_HEADER + size;
    if (CONTENT + IP_HEADER + udp_size > MAX_PACKET) return;

    uint8_t *ip = packet + CONTENT;
    uint8_t *udp = ip + IP_HEADER;
    write_ip_header(ip, PROTOCOL_UDP, from, to, IP_HEADER + udp_size);
    write16(udp + UDP_FROM, from_port);
    write16(udp + UDP_TO, to_port);
    write16(udp + UDP_SIZE, (uint16_t)udp_size);
    write16(udp + UDP_CHECKSUM, 0); // it doesn't count itself
    if (size) memcpy(udp + UDP_HEADER, data, size);
    uint16_t sum = content_checksum(ip, PROTOCOL_UDP, udp_size);
    write16(udp + UDP_CHECKSUM, sum ? sum : 0xFFFF); // 0 would mean "I didn't calculate it"
    send_packet(network, packet, KIND_IP, IP_HEADER + udp_size);
}

// tcp.c calls this for each packet that it sends to the guest.
static bool send_tcp(void *context, const Conversation *who, uint8_t *segment, size_t size)
{
    uint8_t packet[MAX_PACKET];
    if (CONTENT + IP_HEADER + size > MAX_PACKET) return false;
    uint8_t *ip = packet + CONTENT;
    uint8_t *tcp = ip + IP_HEADER;
    write_ip_header(ip, PROTOCOL_TCP, who->ip, GUEST_IP, IP_HEADER + size);
    memcpy(tcp, segment, size);
    write16(tcp + TCP_CHECKSUM, 0); // it doesn't count itself
    write16(tcp + TCP_CHECKSUM, content_checksum(ip, PROTOCOL_TCP, size));
    return send_packet(context, packet, KIND_IP, IP_HEADER + size);
}

void network_receive(Network *network, const Conversation *who, const uint8_t *data, size_t size)
{
    send_udp(network, who->ip, who->port, GUEST_IP, who->guest_port, data, size);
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
    send_packet(network, reply, KIND_ARP, ARP_SIZE);
}

// ping sends any bytes it likes, and expects the same ones back.
static void handle_ping(Network *network, const uint8_t *ip, size_t ip_size)
{
    const uint8_t *icmp = ip + IP_HEADER;
    size_t icmp_size = ip_size - IP_HEADER;
    if (icmp_size < ICMP_HEADER || icmp[ICMP_KIND] != ICMP_PING) return;
    if (network_checksum(icmp, icmp_size) != 0) return; // damaged

    uint8_t reply[MAX_PACKET];
    uint8_t *to = reply + CONTENT;
    write_ip_header(to, PROTOCOL_ICMP, GATEWAY_IP, read32(ip + IP_FROM), ip_size);
    to += IP_HEADER;
    memcpy(to, icmp, icmp_size);
    to[ICMP_KIND] = ICMP_PONG;
    write16(to + ICMP_CHECKSUM, 0);
    write16(to + ICMP_CHECKSUM, network_checksum(to, icmp_size));
    send_packet(network, reply, KIND_IP, ip_size);
}

// Is this the address of one computer outside? Some have a special meaning, and Windows
// would understand them in its own way. 127.0.0.1 is the most important one: it means "this
// same computer", and the guest must not reach what is private to Windows.
static bool is_outside(uint32_t ip)
{
    uint8_t first = ip >> 24;
    return first != 0 && first != 127 && first < 224 // from 224 on, they are for groups
        && (ip & NETWORK_MASK) != (GATEWAY_IP & NETWORK_MASK);
}

static void handle_udp(Network *network, const uint8_t *ip, size_t ip_size)
{
    const uint8_t *udp = ip + IP_HEADER;
    if (ip_size < IP_HEADER + UDP_HEADER) return;
    size_t udp_size = read16(udp + UDP_SIZE);
    if (udp_size < UDP_HEADER || udp_size > ip_size - IP_HEADER) return;
    if (read16(udp + UDP_CHECKSUM) != 0
        && content_checksum(ip, PROTOCOL_UDP, udp_size) != 0) return; // damaged

    const uint8_t *data = udp + UDP_HEADER;
    size_t size = udp_size - UDP_HEADER;
    uint32_t from = read32(ip + IP_FROM);
    Conversation who = {.guest_port = read16(udp + UDP_FROM), .port = read16(udp + UDP_TO),
                        .ip = read32(ip + IP_TO)};
    bool for_gateway = who.ip == GATEWAY_IP;

    if (who.port == DHCP_SERVER_PORT && (for_gateway || who.ip == EVERYONE)) {
        uint8_t answer[DHCP_ANSWER_SIZE];
        size_t answer_size = dhcp_answer(data, size, answer);
        // A guest without an address can only hear what is for everyone.
        uint32_t to = from == GUEST_IP ? GUEST_IP : EVERYONE;
        if (answer_size) {
            send_udp(network, GATEWAY_IP, DHCP_SERVER_PORT, to, DHCP_CLIENT_PORT,
                     answer, answer_size);
        }
    } else if (from == GUEST_IP && (is_outside(who.ip) || (for_gateway && who.port == DNS_PORT))) {
        network->to_world(network->context, &who, data, size);
    }
}

static void handle_tcp(Network *network, const uint8_t *ip, size_t ip_size)
{
    const uint8_t *tcp = ip + IP_HEADER;
    size_t size = ip_size - IP_HEADER;
    if (size < TCP_HEADER || content_checksum(ip, PROTOCOL_TCP, size) != 0) return; // damaged
    if (read32(ip + IP_FROM) != GUEST_IP) return;
    // The ports are in the same place as in UDP.
    Conversation who = {.guest_port = read16(tcp + UDP_FROM), .port = read16(tcp + UDP_TO),
                        .ip = read32(ip + IP_TO)};
    // Long answers about names don't fit in UDP, so the guest asks again with TCP.
    bool is_ours = who.ip == GATEWAY_IP
                && (who.port == DNS_PORT || (who.port && who.port == network->shared_port));
    tcp_handle(&network->tcp, &who, tcp, size, is_ours || is_outside(who.ip));
}

static void handle_ip(Network *network, const uint8_t *packet, size_t size)
{
    const uint8_t *ip = packet + CONTENT;
    if (size < CONTENT + IP_HEADER || ip[IP_VERSION] != 0x45) return; // no extra options
    // Short packets have zeros at the end, so trust the size that is written inside.
    size_t ip_size = read16(ip + IP_SIZE);
    if (ip_size < IP_HEADER || ip_size > size - CONTENT) return;
    if (network_checksum(ip, IP_HEADER) != 0) return; // damaged
    if (read16(ip + IP_PIECE) & 0x3FFF) return;       // only a piece

    if (ip[IP_PROTOCOL] == PROTOCOL_UDP) handle_udp(network, ip, ip_size);
    if (ip[IP_PROTOCOL] == PROTOCOL_TCP) handle_tcp(network, ip, ip_size);
    if (ip[IP_PROTOCOL] == PROTOCOL_ICMP && read32(ip + IP_TO) == GATEWAY_IP) {
        handle_ping(network, ip, ip_size);
    }
}

void network_handle(Network *network, const uint8_t *packet, size_t size)
{
    if (size < CONTENT || size > MAX_PACKET) return;
    memcpy(network->guest_mac, packet + FROM_MAC, 6);
    switch (read16(packet + CONTENT_KIND)) {
    case KIND_ARP: handle_arp(network, packet, size); break;
    case KIND_IP: handle_ip(network, packet, size); break;
    default: break; // Linux also tries IPv6, the newer kind of IP. Nobody answers it here
    }
}
