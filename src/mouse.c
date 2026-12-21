#include "mouse.h"
#include "serial.h"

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

static int wait_output_full(void)
{
    u32 limit = 100000u;
    while (limit != 0u) {
        u8 status = inb(MOUSE_STATUS);
        if ((status & 1u) != 0u) {
            if ((status & 0x20u) == 0u) return 1;
            (void)inb(MOUSE_DATA);
        }
        --limit;
    }
    return 0;
}

static int wait_aux_output_full(void)
{
    u32 limit = 100000u;
    while (limit != 0u) {
        u8 status = inb(MOUSE_STATUS);
        if ((status & 1u) != 0u) {
            if ((status & 0x20u) != 0u) return 1;
            /* Drain a pending keyboard byte; it is not the mouse ACK. */
            (void)inb(MOUSE_DATA);
        }
        --limit;
    }
    return 0;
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
    serial_write("\\n");
    return 0;
}

int mouse_init(void)
{
    u8 config;
    head = tail = 0u;
    packet_index = 0u;
    initialized = 0;

    if (!controller_command(0xA8u)) return mouse_failure("enable auxiliary port");
    if (!controller_command(0x20u) || !wait_output_full())
        return mouse_failure("read controller configuration");
    config = inb(MOUSE_DATA);
    config = (u8)((config | 2u) & (u8)~0x20u);
    if (!controller_command(0x60u) || !controller_data(config))
        return mouse_failure("write controller configuration");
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

    {
        u32 next = (head + 1u) & (MOUSE_QUEUE_SIZE - 1u);
        if (next != tail) {
            queue[head].dx = (int)(signed char)packet[1];
            queue[head].dy = -(int)(signed char)packet[2];
            queue[head].buttons = (u8)(packet[0] & 7u);
            head = next;
        }
    }
}

int mouse_read_event(mouse_event_t *event)
{
    if (event == (mouse_event_t *)0 || tail == head) return 0;
    event->dx = queue[tail].dx;
    event->dy = queue[tail].dy;
    event->buttons = queue[tail].buttons;
    tail = (tail + 1u) & (MOUSE_QUEUE_SIZE - 1u);
    return 1;
}
