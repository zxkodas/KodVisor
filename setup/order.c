#include "order.h"

// Where SeaBIOS looks for the order, in the memory with the battery. It has three places, each
// with half a byte, and the numbers of "Drive" are SeaBIOS's. It reads them before it starts our
// program, so a new order only works after a restart.
#define FIRST_TWO 0x3D // the first one is in the lower half
#define THIRD 0x38     // in the upper half. The lower one is for something else

// And these are ours. SeaBIOS and the guests that we know don't use them.
enum {
    WAIT = 0x40,
    ONCE = 0x41, // ONCE_MARK if the order is only for this start
    OLD_FIRST_TWO = 0x42,
    OLD_THIRD = 0x43
};
#define ONCE_MARK 0xA5

#define NORMAL_WAIT 2
#define LONGEST_WAIT 10

void order_list(Drive first, Drive *order)
{
    int count = 0;
    order[count++] = first;
    for (Drive drive = FLOPPY; drive <= CD; drive++) {
        if (drive != first) order[count++] = drive;
    }
}

Drive order_first(const Drives *drives)
{
    Drive first = pc_load(FIRST_TWO) & 15;
    if (first >= FLOPPY && first <= CD) return first;
    // Nobody has chosen yet. Then SeaBIOS starts them in this order.
    if (drives->has[FLOPPY]) return FLOPPY;
    return drives->has[HARD_DISK] || !drives->has[CD] ? HARD_DISK : CD;
}

void order_save_first(Drive first)
{
    Drive order[DRIVE_KINDS];
    order_list(first, order);
    pc_save(FIRST_TWO, (uint8_t)(order[0] | order[1] << 4));
    pc_save(THIRD, (uint8_t)((pc_load(THIRD) & 15) | order[2] << 4));
}

void order_start_once(Drive first, const Drives *drives)
{
    Drive order[DRIVE_KINDS];
    order_list(order_first(drives), order);
    for (int i = 0; i < DRIVE_KINDS; i++) {
        if (!drives->has[order[i]]) continue;
        if (order[i] == first) return;
        break;
    }
    pc_save(OLD_FIRST_TWO, pc_load(FIRST_TWO));
    pc_save(OLD_THIRD, pc_load(THIRD));
    order_save_first(first);
    pc_save(ONCE, ONCE_MARK);
    pc_restart();
}

bool order_end_once(void)
{
    if (pc_load(ONCE) != ONCE_MARK) return false;
    pc_save(ONCE, 0);
    pc_save(FIRST_TWO, pc_load(OLD_FIRST_TWO));
    pc_save(THIRD, pc_load(OLD_THIRD));
    return true;
}

int order_wait(void)
{
    int seconds = pc_load(WAIT);
    return seconds >= 1 && seconds <= LONGEST_WAIT ? seconds : NORMAL_WAIT; // 0 in a new PC
}

void order_save_wait(int seconds)
{
    pc_save(WAIT, (uint8_t)seconds);
}
