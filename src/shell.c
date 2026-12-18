#include "shell.h"
#include "console.h"
#include "keyboard.h"
#include "serial.h"
#include "pmm.h"
#include "interrupts.h"
#include "heap.h"
#include "paging.h"

typedef unsigned int u32;

#define COMMAND_CAPACITY 80u

static int string_equal(const char *left, const char *right)
{
    while (*left != '\0' && *right != '\0') {
        if (*left != *right) {
            return 0;
        }
        ++left;
        ++right;
    }
    return *left == '\0' && *right == '\0';
}

static void shell_write(const char *message)
{
    console_write(message);
    serial_write(message);
}

static void shell_write_dec(const char *label, u32 value)
{
    char digits[11];
    u32 count = 0u;

    shell_write(label);
    if (value == 0u) {
        shell_write("0");
    } else {
        while (value != 0u && count < sizeof(digits)) {
            digits[count++] = (char)('0' + (value % 10u));
            value /= 10u;
        }
        while (count > 0u) {
            char character[2];
            character[0] = digits[--count];
            character[1] = '\0';
            shell_write(character);
        }
    }
    shell_write("\n");
}

static void shell_execute(const char *command)
{
    if (string_equal(command, "help")) {
        shell_write("Commands: help, about, mem, heap, paging, uptime, clear\n");
        serial_write("BRIGHTOS_SHELL_HELP_OK\n");
    } else if (string_equal(command, "about")) {
        shell_write("BrightOS: original x86 operating-system kernel.\n");
        shell_write("Current mode: 32-bit protected mode.\n");
    } else if (string_equal(command, "mem")) {
        shell_write_dec("Managed physical frames: ", pmm_total_frames());
        shell_write_dec("Free physical frames: ", pmm_free_frames());
        serial_write("BRIGHTOS_SHELL_MEM_OK\n");
    } else if (string_equal(command, "heap")) {
        shell_write_dec("Kernel heap capacity: ", kheap_total_bytes());
        shell_write_dec("Kernel heap free bytes: ", kheap_free_bytes());
        serial_write("BRIGHTOS_SHELL_HEAP_OK\n");
    } else if (string_equal(command, "paging")) {
        shell_write(paging_is_enabled() ?
                    "Paging: enabled, 4 MiB identity map; no process isolation yet.\n" :
                    "Paging: disabled.\n");
        serial_write("BRIGHTOS_SHELL_PAGING_OK\n");
    } else if (string_equal(command, "uptime")) {
        shell_write_dec("Timer ticks: ", timer_ticks());
        shell_write_dec("Uptime seconds: ", timer_ticks() / 100u);
    } else if (string_equal(command, "clear")) {
        console_clear();
        serial_write("BRIGHTOS_SHELL_CLEAR_OK\n");
    } else if (command[0] != '\0') {
        shell_write("Unknown command. Type help.\n");
    }
}

void shell_run(void)
{
    char command[COMMAND_CAPACITY];
    u32 length = 0u;

    keyboard_init();
    shell_write("\nBrightOS interactive shell\n");
    shell_write("Type help to list available commands.\n");
    shell_write("brightos> ");

    for (;;) {
        int character = keyboard_getchar();

        if (character < 0) {
            __asm__ volatile ("hlt");
            continue;
        }

        if (character == '\n') {
            command[length] = '\0';
            console_putc('\n');
            serial_write("\n");
            shell_execute(command);
            length = 0u;
            shell_write("brightos> ");
        } else if (character == '\b') {
            if (length > 0u) {
                --length;
                console_putc('\b');
                serial_putc('\b');
                serial_putc(' ');
                serial_putc('\b');
            }
        } else if (character >= 32 && character <= 126) {
            if (length < COMMAND_CAPACITY - 1u) {
                command[length++] = (char)character;
                console_putc((char)character);
                serial_putc((char)character);
            }
        }
    }
}
