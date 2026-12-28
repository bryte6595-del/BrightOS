#include "keyboard.h"
#include "interrupts.h"
#include "usb.h"

typedef unsigned char u8;
typedef unsigned int u32;

static u32 shift_down;
static u32 caps_lock;
static u32 extended_code;
#define KEYBOARD_INJECT_QUEUE_SIZE 64u
static volatile u8 injected_scancodes[KEYBOARD_INJECT_QUEUE_SIZE];
static volatile u32 injected_head;
static volatile u32 injected_tail;

static const char normal_map[128] = {
    [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4',
    [0x06] = '5', [0x07] = '6', [0x08] = '7', [0x09] = '8',
    [0x0A] = '9', [0x0B] = '0', [0x0C] = '-', [0x0D] = '=',
    [0x0E] = '\b', [0x0F] = '\t',
    [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r',
    [0x14] = 't', [0x15] = 'y', [0x16] = 'u', [0x17] = 'i',
    [0x18] = 'o', [0x19] = 'p', [0x1A] = '[', [0x1B] = ']',
    [0x1C] = '\n',
    [0x1E] = 'a', [0x1F] = 's', [0x20] = 'd', [0x21] = 'f',
    [0x22] = 'g', [0x23] = 'h', [0x24] = 'j', [0x25] = 'k',
    [0x26] = 'l', [0x27] = ';', [0x28] = '\'', [0x29] = '`',
    [0x2B] = '\\',
    [0x2C] = 'z', [0x2D] = 'x', [0x2E] = 'c', [0x2F] = 'v',
    [0x30] = 'b', [0x31] = 'n', [0x32] = 'm', [0x33] = ',',
    [0x34] = '.', [0x35] = '/', [0x39] = ' '
};

static const char shifted_map[128] = {
    [0x02] = '!', [0x03] = '@', [0x04] = '#', [0x05] = '$',
    [0x06] = '%', [0x07] = '^', [0x08] = '&', [0x09] = '*',
    [0x0A] = '(', [0x0B] = ')', [0x0C] = '_', [0x0D] = '+',
    [0x0E] = '\b', [0x0F] = '\t',
    [0x10] = 'Q', [0x11] = 'W', [0x12] = 'E', [0x13] = 'R',
    [0x14] = 'T', [0x15] = 'Y', [0x16] = 'U', [0x17] = 'I',
    [0x18] = 'O', [0x19] = 'P', [0x1A] = '{', [0x1B] = '}',
    [0x1C] = '\n',
    [0x1E] = 'A', [0x1F] = 'S', [0x20] = 'D', [0x21] = 'F',
    [0x22] = 'G', [0x23] = 'H', [0x24] = 'J', [0x25] = 'K',
    [0x26] = 'L', [0x27] = ':', [0x28] = '"', [0x29] = '~',
    [0x2B] = '|',
    [0x2C] = 'Z', [0x2D] = 'X', [0x2E] = 'C', [0x2F] = 'V',
    [0x30] = 'B', [0x31] = 'N', [0x32] = 'M', [0x33] = '<',
    [0x34] = '>', [0x35] = '?', [0x39] = ' '
};

void keyboard_init(void)
{
    shift_down = 0u;
    caps_lock = 0u;
    extended_code = 0u;
    injected_head = 0u;
    injected_tail = 0u;
}

void keyboard_inject_scancode(u8 scancode)
{
    u32 next = (injected_head + 1u) & (KEYBOARD_INJECT_QUEUE_SIZE - 1u);
    if (next == injected_tail) return;
    injected_scancodes[injected_head] = scancode;
    injected_head = next;
}

static int keyboard_read_injected(void)
{
    u8 value;
    if (injected_tail == injected_head) return -1;
    value = injected_scancodes[injected_tail];
    injected_tail = (injected_tail + 1u) & (KEYBOARD_INJECT_QUEUE_SIZE - 1u);
    return (int)value;
}

int keyboard_getchar(void)
{
    int raw;

    for (;;) {
        raw = keyboard_read_scancode();
        if (raw < 0) {
            usb_poll();
            raw = keyboard_read_scancode();
            if (raw < 0) raw = keyboard_read_injected();
        }
        if (raw < 0) break;
        u8 scancode = (u8)raw;
        u8 code;

        if (scancode == 0xE0u) {
            extended_code = 1u;
            continue;
        }

        if ((scancode & 0x80u) != 0u) {
            code = (u8)(scancode & 0x7Fu);
            if (code == 0x2Au || code == 0x36u) {
                shift_down = 0u;
            }
            extended_code = 0u;
            continue;
        }

        if (scancode == 0x2Au || scancode == 0x36u) {
            shift_down = 1u;
            continue;
        }

        if (scancode == 0x3Au) {
            caps_lock ^= 1u;
            continue;
        }

        if (scancode == 0x3Cu) {
            return 0xF2;
        }

        if (extended_code != 0u) {
            extended_code = 0u;
            continue;
        }

        if (scancode >= 128u) {
            continue;
        }

        {
            char character = (shift_down != 0u ? shifted_map[scancode] :
                              normal_map[scancode]);
            int is_letter = character >= 'a' && character <= 'z';

            if (character == '\0') {
                continue;
            }

            if (is_letter && ((caps_lock != 0u) != (shift_down != 0u))) {
                character = (char)(character - 'a' + 'A');
            }
            return (int)character;
        }
    }

    return -1;
}
