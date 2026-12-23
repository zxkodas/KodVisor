// What atapi.c and atapi_answers.c share. Nobody else needs it.
#ifndef ATAPI_PARTS_H
#define ATAPI_PARTS_H

#include "atapi.h"

// Why a command failed: "sense" keys, and a code that says more.
#define SENSE_NOT_READY 2
#define SENSE_MEDIUM_ERROR 3
#define SENSE_ILLEGAL_REQUEST 5
#define SENSE_ATTENTION 6 // something happened that the guest didn't do
#define CODE_UNREADABLE 0x11
#define CODE_BAD_COMMAND 0x20
#define CODE_BAD_ADDRESS 0x21
#define CODE_BAD_FIELD 0x24
#define CODE_CHANGED 0x28
#define CODE_NO_DISC 0x3A
#define CODE_NOT_SAVED 0x39 // the guest asked for settings that the drive kept. Ours keeps none
#define CODE_LOCKED 0x53

// What happened to the disc, for a guest that asks for news with GET EVENT STATUS.
enum { EVENT_NONE = 0, EVENT_NEW_DISC = 2, EVENT_NO_DISC = 3 };

// In atapi.c: the ends of a command, and "size" bytes of cd.data as an answer, or fewer if the
// guest has only room for "most".
void atapi_finish(Disk *disk);
void atapi_fail(Disk *disk, uint8_t key, uint8_t code);
void atapi_send(Disk *disk, uint32_t size, uint32_t most);
// Before a command that needs a disc. Returns false if it can't go on, and tells the guest why.
bool atapi_has_disc(Disk *disk);

// In atapi_answers.c. The first one answers the packet, and returns false if it isn't a question
// that it knows.
bool atapi_answer(Disk *disk);
void atapi_identify(Disk *disk);
uint32_t atapi_block_count(const Disk *disk);
uint32_t atapi_get_big(const uint8_t *from, int size); // a number with its biggest byte first

#endif
