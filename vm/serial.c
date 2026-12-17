// A serial port like the 16550A chip of old PCs. The real one has buffers for 16
// characters. Ours sends instantly and receives one at a time, so it has none, but it
// says that it does. Then Linux sends 16 characters per interrupt instead of one.
#include "devices.h"

// What each of the 8 ports is for.
enum {
    DATA = 0,             // write: a character to send. Read: the one that arrived
    INTERRUPT_ENABLE = 1, // when to call the CPU
    INTERRUPT_REASON = 2, // read: why it called the CPU
    BUFFER_CONTROL = 2,   // write: the settings of the buffers
    LINE_CONTROL = 3,
    MODEM_CONTROL = 4,    // signals to the other side
    LINE_STATUS = 5,
    MODEM_STATUS = 6,     // signals from the other side
    SCRATCH = 7
};

#define CALL_ON_INPUT 0x01   // in INTERRUPT_ENABLE: when a character arrives
#define CALL_WHEN_SENT 0x02  // in INTERRUPT_ENABLE: when it can send another one
#define ALL_INTERRUPTS 0x0F  // the other two are for errors, which we never have
#define NO_REASON 0x01       // in INTERRUPT_REASON
#define REASON_SENT 0x02
#define REASON_INPUT 0x04
#define BUFFERS_ON 0xC0      // in INTERRUPT_REASON. This is how a guest knows a 16550A
#define USE_BUFFERS 0x01     // in BUFFER_CONTROL
#define CLEAR_INPUT 0x02     // in BUFFER_CONTROL
#define SPEED_MODE 0x80      // in LINE_CONTROL: port 0 and 1 now set the speed
#define LOOP 0x10            // in MODEM_CONTROL: a test. It receives what it sends
#define OTHER_SIDE_READY 0xB0 // in MODEM_STATUS: somebody is connected and listening
#define HAS_INPUT 0x01       // in LINE_STATUS: a character arrived, and nobody read it yet
#define READY_TO_SEND 0x60   // in LINE_STATUS: the last character has left

void serial_init(Serial *serial, void *context, void (*write_char)(void *context, char c))
{
    *serial = (Serial){.context = context, .write_char = write_char, .sent = true};
}

// The most important reason to interrupt that the guest wants to hear about.
static uint8_t find_reason(const Serial *serial)
{
    if (serial->has_input && (serial->interrupts & CALL_ON_INPUT)) return REASON_INPUT;
    if (serial->sent && (serial->interrupts & CALL_WHEN_SENT)) return REASON_SENT;
    return NO_REASON;
}

// Call this after every change. The PIC only notices when the line goes from quiet to
// calling, so a reason that was already there doesn't call again.
static void update_call(Serial *serial)
{
    bool calling = find_reason(serial) != NO_REASON;
    if (calling != serial->is_calling) serial->must_call = calling;
    serial->is_calling = calling;
}

static void send(Serial *serial, uint8_t value)
{
    serial->sent = false;
    update_call(serial);
    if (serial->modem_control & LOOP) serial_receive(serial, (char)value);
    else serial->write_char(serial->context, (char)value);
    serial->sent = true; // ours is instant
    update_call(serial);
}

void serial_write(Serial *serial, uint16_t offset, uint8_t value)
{
    // Guests set a speed before they use the port. It changes nothing for us, but we must
    // not mistake it for a character or for another setting.
    if ((serial->line_control & SPEED_MODE) && offset <= INTERRUPT_ENABLE) {
        serial->speed[offset] = value;
        return;
    }
    switch (offset) {
    case DATA:
        send(serial, value);
        break;
    case INTERRUPT_ENABLE:
        // Asking for CALL_WHEN_SENT calls immediately if it's ready. Linux counts on it.
        if (!(serial->interrupts & CALL_WHEN_SENT)) serial->sent = true;
        serial->interrupts = value & ALL_INTERRUPTS;
        break;
    case BUFFER_CONTROL:
        serial->uses_buffers = (value & USE_BUFFERS) != 0;
        if (value & CLEAR_INPUT) serial->has_input = false;
        break;
    case LINE_CONTROL: serial->line_control = value; break;
    case MODEM_CONTROL: serial->modem_control = value & 0x1F; break; // the rest doesn't exist
    case SCRATCH: serial->scratch = value; break;
    default: break; // the status can't be written
    }
    update_call(serial);
}

static uint8_t read_modem_status(const Serial *serial)
{
    uint8_t control = serial->modem_control;
    if (!(control & LOOP)) return OTHER_SIDE_READY;
    // In the test, its own 4 signals come back, but the first two in the other order.
    return (uint8_t)((control & 0x0C) << 4 | (control & 1) << 5 | (control & 2) << 3);
}

uint8_t serial_read(Serial *serial, uint16_t offset)
{
    if ((serial->line_control & SPEED_MODE) && offset <= INTERRUPT_ENABLE) {
        return serial->speed[offset];
    }
    switch (offset) {
    case DATA:
        serial->has_input = false; // now there's room for the next one
        update_call(serial);
        return serial->input;
    case INTERRUPT_ENABLE: return serial->interrupts;
    case INTERRUPT_REASON: {
        uint8_t reason = find_reason(serial);
        if (reason == REASON_SENT) serial->sent = false; // now the guest knows it
        update_call(serial);
        return reason | (serial->uses_buffers ? BUFFERS_ON : 0);
    }
    case LINE_CONTROL: return serial->line_control;
    case MODEM_CONTROL: return serial->modem_control;
    case LINE_STATUS: return READY_TO_SEND | (serial->has_input ? HAS_INPUT : 0);
    case MODEM_STATUS: return read_modem_status(serial);
    case SCRATCH: return serial->scratch;
    default: return 0;
    }
}

bool serial_can_receive(const Serial *serial)
{
    return !serial->has_input;
}

void serial_receive(Serial *serial, char c)
{
    serial->input = (uint8_t)c;
    serial->has_input = true;
    update_call(serial);
}

bool serial_take_call(Serial *serial)
{
    bool call = serial->must_call;
    serial->must_call = false;
    return call;
}
