// The virtio network card. The guest sets it up by writing numbers at fixed addresses, the
// "registers". After that, the packets go through its memory, and the registers are only
// for "look at this queue" and "I've seen your interrupt".
#include "netcard.h"

#include <string.h>

const uint8_t NETCARD_MAC[6] = {0x02, 0, 0, 0, 0, 0x15};

// The registers. Each one has 4 bytes.
enum {
    MAGIC = 0x00, // the text "virt", so the guest knows that there's a card here
    VERSION = 0x04,
    KIND = 0x08,
    VENDOR = 0x0C,
    OUR_FEATURES = 0x10,
    OUR_FEATURES_HALF = 0x14,
    GUEST_FEATURES = 0x20,
    GUEST_FEATURES_HALF = 0x24,
    QUEUE = 0x30, // the ones below are about this queue
    QUEUE_SIZE_MAX = 0x34,
    QUEUE_SIZE = 0x38,
    QUEUE_READY = 0x44,
    QUEUE_LOOK = 0x50, // the guest put something in this queue
    CALL_REASONS = 0x60,
    CALL_SEEN = 0x64,
    STATUS = 0x70,
    QUEUE_BUFFERS = 0x80, // addresses have 8 bytes, so each one fills two registers
    QUEUE_AVAILABLE = 0x90,
    QUEUE_USED = 0xA0,
    SETTINGS = 0x100 // the card's MAC. The guest can read it byte by byte
};

#define KIND_NETWORK 1

// Features are abilities that both sides have to agree on. We have only two.
#define FEATURE_MAC (1ull << 5)       // the card has an address of its own
#define FEATURE_VERSION_1 (1ull << 32) // the modern version of virtio. We need it
#define FEATURES (FEATURE_MAC | FEATURE_VERSION_1)

#define STATUS_WORKING 4     // the guest finished the setup
#define STATUS_FEATURES_OK 8 // the guest asks if we accept its features

#define REASON_USED 1 // "I'm done with some buffers"

// A buffer in the list: its address (8 bytes), size (4), flags (2) and next one (2).
#define BUFFER_ENTRY 16
#define BUFFER_HAS_NEXT 1 // the packet continues in another buffer
#define BUFFER_EMPTY 2    // for us to write. Otherwise, it's for us to read

// "available" and "used" start with flags (2 bytes) and a count of entries so far (2).
// The count never goes back. Entry 0 comes again after the last one.
#define LIST_START 4
#define AVAILABLE_ENTRY 2
#define USED_ENTRY 8
#define DONT_CALL 1 // in the flags of "available": the guest doesn't want interrupts now

// Each packet comes after a header for faster ways to send, which we don't have. So it's all
// zeros, except for the number of buffers that we used, at the end.
#define HEADER_SIZE 12
#define HEADER_BUFFER_COUNT 10

void netcard_init(NetCard *card, uint8_t *memory, size_t memory_size, void *context,
                  void (*send)(void *context, const uint8_t *packet, size_t size))
{
    *card = (NetCard){
        .memory = memory, .memory_size = memory_size, .context = context, .send = send
    };
}

// Finds a piece of the guest's memory. The guest chose the address, so it may be wrong.
// Then this returns NULL, instead of letting the guest touch the memory of our program.
static uint8_t *guest_memory(const NetCard *card, uint64_t address, size_t size)
{
    if (address > card->memory_size || size > card->memory_size - address) return NULL;
    return card->memory + address;
}

static uint64_t read_number(const uint8_t *from, size_t size)
{
    uint64_t value = 0;
    memcpy(&value, from, size);
    return value;
}

// Gets the next packet that the guest left in a queue, as the number of its first buffer.
// It stays in the queue until finish_packet.
static bool next_packet(const NetCard *card, const NetQueue *queue, uint16_t *first)
{
    if (!queue->ready || !(card->status & STATUS_WORKING)) return false;
    const uint8_t *list = guest_memory(card, queue->available,
                                       LIST_START + queue->size * AVAILABLE_ENTRY);
    if (!list || read_number(list + 2, 2) == queue->next) return false;
    size_t entry = queue->next % queue->size;
    *first = (uint16_t)read_number(list + LIST_START + entry * AVAILABLE_ENTRY, 2);
    return true;
}

// Copies bytes between our memory and the buffers of one packet. Returns how many: fewer
// than "size" if the buffers end before.
static size_t copy_packet(const NetCard *card, const NetQueue *queue, uint16_t first,
                          uint8_t *bytes, size_t size, bool to_guest)
{
    size_t done = 0;
    uint64_t number = first;
    // A broken guest could make a circle of buffers, so don't follow more than there are.
    for (uint32_t i = 0; i < queue->size && number < queue->size; i++) {
        const uint8_t *entry = guest_memory(card, queue->buffers + number * BUFFER_ENTRY,
                                            BUFFER_ENTRY);
        if (!entry) break;
        size_t length = (size_t)read_number(entry + 8, 4);
        uint64_t flags = read_number(entry + 12, 2);
        number = read_number(entry + 14, 2);
        if (length > size - done) length = size - done;
        uint8_t *buffer = guest_memory(card, read_number(entry, 8), length);
        if (!buffer || ((flags & BUFFER_EMPTY) != 0) != to_guest) break;
        if (to_guest) memcpy(buffer, bytes + done, length);
        else memcpy(bytes + done, buffer, length);
        done += length;
        if (!(flags & BUFFER_HAS_NEXT)) break;
    }
    return done;
}

// Gives the buffers back to the guest. "written" is how many bytes we put in them.
// The guest isn't running now, so it can't see this half done.
static void finish_packet(NetCard *card, NetQueue *queue, uint16_t first, size_t written)
{
    queue->next++;
    uint8_t *list = guest_memory(card, queue->used, LIST_START + queue->size * USED_ENTRY);
    if (!list) return;
    uint16_t count = (uint16_t)read_number(list + 2, 2);
    const uint32_t entry[2] = {first, (uint32_t)written};
    memcpy(list + LIST_START + count % queue->size * USED_ENTRY, entry, sizeof(entry));
    count++;
    memcpy(list + 2, &count, sizeof(count));

    const uint8_t *flags = guest_memory(card, queue->available, 2);
    if (flags && read_number(flags, 2) & DONT_CALL) return;
    // One interrupt is enough until the guest sees it: then it looks at the whole list.
    if (!card->reasons) card->must_call = true;
    card->reasons |= REASON_USED;
}

static void send_packets(NetCard *card)
{
    NetQueue *queue = &card->queues[NETCARD_SEND];
    uint16_t first;
    while (next_packet(card, queue, &first)) {
        uint8_t bytes[HEADER_SIZE + NETCARD_MAX_PACKET + 1]; // 1 more, to notice longer ones
        size_t size = copy_packet(card, queue, first, bytes, sizeof(bytes), false);
        finish_packet(card, queue, first, 0);
        if (size > HEADER_SIZE && size < sizeof(bytes)) {
            card->send(card->context, bytes + HEADER_SIZE, size - HEADER_SIZE);
        }
    }
}

bool netcard_receive(NetCard *card, const uint8_t *packet, size_t size)
{
    NetQueue *queue = &card->queues[NETCARD_RECEIVE];
    uint8_t bytes[HEADER_SIZE + NETCARD_MAX_PACKET] = {0};
    uint16_t first;
    if (size > NETCARD_MAX_PACKET || !next_packet(card, queue, &first)) return false;
    bytes[HEADER_BUFFER_COUNT] = 1;
    memcpy(bytes + HEADER_SIZE, packet, size);
    size += HEADER_SIZE;
    bool fits = copy_packet(card, queue, first, bytes, size, true) == size;
    finish_packet(card, queue, first, fits ? size : 0);
    return fits;
}

bool netcard_take_call(NetCard *card)
{
    bool call = card->must_call;
    card->must_call = false;
    return call;
}

uint32_t netcard_read(const NetCard *card, uint64_t offset, uint8_t size)
{
    if (offset >= SETTINGS) {
        uint32_t value = 0;
        offset -= SETTINGS;
        for (uint8_t i = 0; i < size && i < 4 && offset + i < sizeof(NETCARD_MAC); i++) {
            value |= (uint32_t)NETCARD_MAC[offset + i] << (i * 8);
        }
        return value;
    }

    bool queue_exists = card->chosen_queue < NETCARD_QUEUE_COUNT;
    switch (offset) {
    case MAGIC: return 0x74726976;
    case VERSION: return 2;
    case KIND: return KIND_NETWORK;
    case VENDOR: return 0x4D56; // "VM". Any number is fine
    case OUR_FEATURES:
        return card->chosen_features < 2 ? (uint32_t)(FEATURES >> (card->chosen_features * 32)) : 0;
    case QUEUE_SIZE_MAX: return queue_exists ? NETCARD_QUEUE_MAX : 0;
    case QUEUE_READY: return queue_exists && card->queues[card->chosen_queue].ready;
    case CALL_REASONS: return card->reasons;
    case STATUS: return card->status;
    default: return 0;
    }
}

// Replaces one half of an 8-byte number.
static void write_half(uint64_t *number, uint64_t half, uint32_t value)
{
    if (half == 0) *number = (*number & ~0xFFFFFFFFull) | value;
    if (half == 1) *number = (*number & 0xFFFFFFFFull) | (uint64_t)value << 32;
}

static void write_status(NetCard *card, uint32_t value)
{
    if (value == 0) { // "forget everything"
        netcard_init(card, card->memory, card->memory_size, card->context, card->send);
        return;
    }
    // The guest reads this back. If the bit isn't there, we didn't accept.
    bool accept = !(card->features & ~FEATURES) && (card->features & FEATURE_VERSION_1);
    card->status = accept ? value : value & ~STATUS_FEATURES_OK;
}

static void write_queue(NetQueue *queue, uint64_t offset, uint32_t value)
{
    bool good_size = queue->size && queue->size <= NETCARD_QUEUE_MAX
                  && !(queue->size & (queue->size - 1)); // only 1, 2, 4, 8 and so on
    switch (offset) {
    case QUEUE_READY:
        queue->ready = (value & 1) && good_size;
        queue->next = 0;
        break;
    case QUEUE_SIZE:
        if (!queue->ready) queue->size = value;
        break;
    case QUEUE_BUFFERS: case QUEUE_BUFFERS + 4:
        write_half(&queue->buffers, (offset - QUEUE_BUFFERS) / 4, value);
        break;
    case QUEUE_AVAILABLE: case QUEUE_AVAILABLE + 4:
        write_half(&queue->available, (offset - QUEUE_AVAILABLE) / 4, value);
        break;
    case QUEUE_USED: case QUEUE_USED + 4:
        write_half(&queue->used, (offset - QUEUE_USED) / 4, value);
        break;
    }
}

void netcard_write(NetCard *card, uint64_t offset, uint8_t size, uint32_t value)
{
    if (size != 4) return; // the standard doesn't allow it
    switch (offset) {
    case OUR_FEATURES_HALF: case GUEST_FEATURES_HALF:
        card->chosen_features = value; // Linux never mixes the two, so one is enough
        break;
    case GUEST_FEATURES:
        write_half(&card->features, card->chosen_features, value);
        break;
    case QUEUE:
        card->chosen_queue = value;
        break;
    case QUEUE_LOOK:
        // For the other queue there's nothing to do: we use the empty buffers later.
        if (value == NETCARD_SEND) send_packets(card);
        break;
    case CALL_SEEN:
        card->reasons &= ~value;
        break;
    case STATUS:
        write_status(card, value);
        break;
    default:
        if (card->chosen_queue < NETCARD_QUEUE_COUNT) {
            write_queue(&card->queues[card->chosen_queue], offset, value);
        }
        break;
    }
}
