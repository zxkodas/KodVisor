// The flash chip where a UEFI keeps its settings, such as the list of systems that it can start. It's
// next to the UEFI itself, and both look like one ROM. Flash keeps its bytes without power, and can
// be changed, but not like RAM. Writing can only turn bits from 1 to 0. To get the 1s back, the
// guest has to erase a whole block.
//
// The guest reads it like normal memory. To change it, it writes commands to it.
// It's plain C, so the tests can use it alone. For us, "without power" is a file: see battery.h.
#ifndef FLASH_H
#define FLASH_H

#include <stdbool.h>
#include <stdint.h>

#define FLASH_SIZE 0x84000 // 528 KiB. OVMF, our UEFI, expects exactly this
#define FLASH_BLOCK 0x1000

// The commands: how Intel's chips do it.
#define FLASH_WRITE 0x10 // or 0x40. The next write is the data
#define FLASH_WRITE_TOO 0x40
#define FLASH_ERASE 0x20 // the next write has to be FLASH_CONFIRM
#define FLASH_CONFIRM 0xD0
#define FLASH_CLEAR_STATUS 0x50
#define FLASH_READ_STATUS 0x70
#define FLASH_READ 0xFF // back to normal

typedef struct {
    uint8_t *bytes; // FLASH_SIZE of them. The guest reads them without us
    uint8_t command; // the one that is going on, or FLASH_READ
} Flash;

// Fills a new chip with an empty table of settings, as the factory does.
void flash_format(uint8_t *bytes);

// "bytes" stay as they are. This is also what happens when the PC restarts.
void flash_init(Flash *flash, uint8_t *bytes);

void flash_write(Flash *flash, uint32_t offset, uint8_t size, uint64_t value);

// Does the guest see the chip's status now, instead of its bytes? Then this is the status.
bool flash_shows_status(const Flash *flash);
uint64_t flash_read_status(const Flash *flash);

#endif
