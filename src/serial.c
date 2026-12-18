#include "serial.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define COM1 0x3F8u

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

void serial_init(void)
{
    outb((u16)(COM1 + 1u), 0x00u);
    outb((u16)(COM1 + 3u), 0x80u);
    outb((u16)(COM1 + 0u), 0x01u);
    outb((u16)(COM1 + 1u), 0x00u);
    outb((u16)(COM1 + 3u), 0x03u);
    outb((u16)(COM1 + 2u), 0xC7u);
    outb((u16)(COM1 + 4u), 0x0Bu);
}

void serial_putc(char character)
{
    u32 guard = 1000000u;

    while ((inb((u16)(COM1 + 5u)) & 0x20u) == 0u && guard > 0u) {
        --guard;
    }

    if (guard > 0u) {
        outb((u16)COM1, (u8)character);
    }
}

void serial_write(const char *message)
{
    while (*message != '\0') {
        if (*message == '\n') {
            serial_putc('\r');
        }
        serial_putc(*message);
        ++message;
    }
}

void serial_write_hex(const char *label, serial_u32 value)
{
    static const char digits[] = "0123456789ABCDEF";
    int shift;

    serial_write(label);
    serial_write("0x");
    for (shift = 28; shift >= 0; shift -= 4) {
        serial_putc(digits[(value >> (u32)shift) & 0x0Fu]);
    }
    serial_write("\n");
}

void serial_write_dec(const char *label, serial_u32 value)
{
    char digits[11];
    u32 count = 0u;

    serial_write(label);
    if (value == 0u) {
        serial_putc('0');
    } else {
        while (value != 0u && count < sizeof(digits)) {
            digits[count++] = (char)('0' + (value % 10u));
            value /= 10u;
        }
        while (count > 0u) {
            serial_putc(digits[--count]);
        }
    }
    serial_write("\n");
}
