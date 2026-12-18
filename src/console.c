#include "console.h"
#include "graphics.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define VGA_WIDTH 80u
#define VGA_HEIGHT 25u
#define VGA_MEMORY ((volatile u16 *)0xB8000u)
#define VGA_COLOR 0x07u
#define VGA_COMMAND 0x3D4u
#define VGA_DATA 0x3D5u

static u32 cursor_x;
static u32 cursor_y;

static void outb(u16 port, u8 value)
{
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static void update_cursor(void)
{
    u16 position = (u16)(cursor_y * VGA_WIDTH + cursor_x);
    outb(VGA_COMMAND, 0x0Fu);
    outb(VGA_DATA, (u8)(position & 0xFFu));
    outb(VGA_COMMAND, 0x0Eu);
    outb(VGA_DATA, (u8)((position >> 8) & 0xFFu));
}

static void scroll_if_needed(void)
{
    u32 index;

    if (cursor_y < VGA_HEIGHT) {
        return;
    }

    for (index = 0u; index < (VGA_HEIGHT - 1u) * VGA_WIDTH; ++index) {
        VGA_MEMORY[index] = VGA_MEMORY[index + VGA_WIDTH];
    }

    for (index = (VGA_HEIGHT - 1u) * VGA_WIDTH;
         index < VGA_HEIGHT * VGA_WIDTH; ++index) {
        VGA_MEMORY[index] = (u16)(((u16)VGA_COLOR << 8) | (u16)' ');
    }

    cursor_y = VGA_HEIGHT - 1u;
    graphics_console_scroll();
}

void console_clear(void)
{
    u32 index;
    const u16 blank = (u16)(((u16)VGA_COLOR << 8) | (u16)' ');

    for (index = 0u; index < VGA_WIDTH * VGA_HEIGHT; ++index) {
        VGA_MEMORY[index] = blank;
    }

    cursor_x = 0u;
    cursor_y = 0u;
    graphics_console_clear();
    update_cursor();
}

void console_init(void)
{
    console_clear();
    graphics_console_init();
}

void console_putc(char character)
{
    if (character == '\n') {
        cursor_x = 0u;
        ++cursor_y;
    } else if (character == '\r') {
        cursor_x = 0u;
    } else if (character == '\b') {
        if (cursor_x > 0u) {
            --cursor_x;
        } else if (cursor_y > 0u) {
            --cursor_y;
            cursor_x = VGA_WIDTH - 1u;
        }
        VGA_MEMORY[cursor_y * VGA_WIDTH + cursor_x] =
            (u16)(((u16)VGA_COLOR << 8) | (u16)' ');
        graphics_console_putc(cursor_x, cursor_y, ' ');
    } else if (character == '\t') {
        u32 spaces = 4u - (cursor_x & 3u);
        while (spaces-- > 0u) {
            console_putc(' ');
        }
        return;
    } else if ((u8)character >= 0x20u) {
        VGA_MEMORY[cursor_y * VGA_WIDTH + cursor_x] =
            (u16)(((u16)VGA_COLOR << 8) | (u8)character);
        graphics_console_putc(cursor_x, cursor_y, character);
        ++cursor_x;
        if (cursor_x >= VGA_WIDTH) {
            cursor_x = 0u;
            ++cursor_y;
        }
    }

    scroll_if_needed();
    update_cursor();
}

void console_write(const char *message)
{
    while (*message != '\0') {
        console_putc(*message);
        ++message;
    }
}
