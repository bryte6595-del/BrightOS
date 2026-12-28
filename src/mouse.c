#include "mouse.h"
#include "serial.h"
#include "interrupts.h"
#include "usb.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define MOUSE_DATA 0x60u
#define MOUSE_STATUS 0x64u
#define MOUSE_COMMAND 0x64u
#define MOUSE_QUEUE_SIZE 32u

static volatile mouse_event_t queue[MOUSE_QUEUE_SIZE];
static volatile u32 head;
static volatile u32 tail;
static u8 packet[3];
static u8 packet_index;
static int initialized;
static u8 last_controller_status;

static void enqueue_event(int dx, int dy, u8 buttons)
{
    u32 next = (head + 1u) & (MOUSE_QUEUE_SIZE - 1u);
    if (next != tail) {
        queue[head].dx = dx;
        queue[head].dy = dy;
        queue[head].buttons = buttons;
        head = next;
    }
}

static void outb(u16 port, u8 value)
{
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static u8 inb(u16 port)
{
    u8 value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static int wait_input_clear(void)
{
    u32 limit = 100000u;
    while ((inb(MOUSE_STATUS) & 2u) != 0u) {
        if (limit == 0u) return 0;
        --limit;
    }
    return 1;
}

static int wait_output_channel(int auxiliary)
{
    u32 limit = 50000000u;
    u32 start_ticks = timer_ticks();

    while (limit != 0u) {
        last_controller_status = inb(MOUSE_STATUS);
        if ((last_controller_status & 1u) != 0u) {
            int is_auxiliary = (last_controller_status & 0x20u) != 0u;
            if (is_auxiliary == auxiliary) return 1;
            /* Drain bytes from the other PS/2 channel while waiting. */
            (void)inb(MOUSE_DATA);
        }
        if ((u32)(timer_ticks() - start_ticks) >= 20u) return 0;
        --limit;
    }
    return 0;
}

static int wait_output_full(void)
{
    return wait_output_channel(0);
}

static int wait_aux_output_full(void)
{
    return wait_output_channel(1);
}

static int controller_command(u8 command)
{
    if (!wait_input_clear()) return 0;
    outb(MOUSE_COMMAND, command);
    return 1;
}

static int controller_data(u8 value)
{
    if (!wait_input_clear()) return 0;
    outb(MOUSE_DATA, value);
    return 1;
}

static int mouse_command(u8 value)
{
    if (!controller_command(0xD4u) || !controller_data(value) ||
        !wait_aux_output_full()) return 0;
    return inb(MOUSE_DATA) == 0xFAu;
}

static int mouse_failure(const char *stage)
{
    serial_write("BRIGHTOS_MOUSE_INIT_FAILED: ");
    serial_write(stage);
    serial_write("\n");
    serial_write_hex("BRIGHTOS_MOUSE_STATUS=", last_controller_status);
    if (usb_mouse_count() != 0u) {
        (void)controller_command(0xAEu);
        initialized = 1;
        serial_write("BRIGHTOS_USB_MOUSE_INPUT_READY\n");
        return 1;
    }
    return 0;
}

int mouse_init(void)
{
    u8 config;
    head = tail = 0u;
    packet_index = 0u;
    initialized = 0;

    /*
     * Quiesce both PS/2 ports before touching the controller configuration.
     * This is the ordering expected by real i8042 controllers and QEMU's PC
     * machine: drain stale output, read the command byte, then enable AUX.
     */
    if (!controller_command(0xADu) || !controller_command(0xA7u))
        return mouse_failure("disable PS/2 ports");
    while ((inb(MOUSE_STATUS) & 1u) != 0u) (void)inb(MOUSE_DATA);

    if (!controller_command(0x20u) || !wait_output_full())
        return mouse_failure("read controller configuration");
    config = inb(MOUSE_DATA);
    config = (u8)((config | 2u) & (u8)~0x20u);
    if (!controller_command(0x60u) || !controller_data(config))
        return mouse_failure("write controller configuration");
    if (!controller_command(0xA8u))
        return mouse_failure("enable auxiliary port");
    /*
     * The keyboard port was disabled above while the controller was being
     * reconfigured. Re-enable it before returning, otherwise the desktop's
     * keyboard IRQ queue stays silent even though mouse input works.
     */
    if (!controller_command(0xAEu))
        return mouse_failure("re-enable keyboard port");
    if (!mouse_command(0xF6u)) return mouse_failure("mouse defaults command not acknowledged");
    if (!mouse_command(0xF4u)) return mouse_failure("mouse enable command not acknowledged");

    /* Enable the cascade line and slave IRQ4 (the PS/2 mouse IRQ12). */
    {
        u8 master_mask;
        u8 slave_mask;
        __asm__ volatile ("inb %1, %0" : "=a"(master_mask) : "Nd"((u16)0x21u));
        __asm__ volatile ("inb %1, %0" : "=a"(slave_mask) : "Nd"((u16)0xA1u));
        master_mask = (u8)(master_mask & (u8)~4u);
        slave_mask = (u8)(slave_mask & (u8)~0x10u);
        outb(0x21u, master_mask);
        outb(0xA1u, slave_mask);
    }
    initialized = 1;
    return 1;
}

void mouse_irq_byte(u8 value)
{
    if (!initialized) return;

    if (packet_index == 0u && (value & 8u) == 0u) return;
    packet[packet_index++] = value;
    if (packet_index < 3u) return;
    packet_index = 0u;

    /* Discard overflowed packets rather than moving the pointer unpredictably. */
    if ((packet[0] & 0xC0u) != 0u) return;

    enqueue_event((int)(signed char)packet[1],
                  -(int)(signed char)packet[2],
                  (u8)(packet[0] & 7u));
}

void mouse_inject_event(int dx, int dy, u8 buttons)
{
    enqueue_event(dx, dy, buttons);
}

int mouse_read_event(mouse_event_t *event)
{
    usb_poll();
    if (event == (mouse_event_t *)0 || tail == head) return 0;
    event->dx = queue[tail].dx;
    event->dy = queue[tail].dy;
    event->buttons = queue[tail].buttons;
    tail = (tail + 1u) & (MOUSE_QUEUE_SIZE - 1u);
    return 1;
}
