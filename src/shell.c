#include "shell.h"
#include "console.h"
#include "keyboard.h"
#include "serial.h"
#include "pmm.h"
#include "interrupts.h"
#include "heap.h"
#include "paging.h"
#include "ata.h"
#include "fat16.h"
#include "tasking.h"
#include "brx.h"

typedef unsigned int u32;
typedef unsigned char u8;

#define COMMAND_CAPACITY 80u
#define FILE_BUFFER_SIZE 4096u

static char file_buffer[FILE_BUFFER_SIZE];
static char directory_buffer[1024];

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

static int string_starts_with(const char *text, const char *prefix)
{
    while (*prefix != '\0') {
        if (*text++ != *prefix++) {
            return 0;
        }
    }
    return 1;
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

static void shell_print_file(const u8 *buffer, u32 length)
{
    u32 index;

    for (index = 0u; index < length; ++index) {
        console_putc((char)buffer[index]);
        if (buffer[index] == '\n') {
            serial_write("\n");
        } else {
            serial_putc((char)buffer[index]);
        }
    }
}

static void shell_execute(const char *command)
{
    if (string_equal(command, "help")) {
        shell_write("Commands: help, about, mem, heap, paging, tasks, disk, ls, cat NAME, run APP, uptime, clear\n");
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
                    "Paging: 4 KiB page tables; kernel text/rodata read-only; user pages are opt-in.\n" :
                    "Paging: disabled.\n");
        serial_write("BRIGHTOS_SHELL_PAGING_OK\n");
    } else if (string_equal(command, "tasks")) {
        shell_write_dec("Kernel tasks: ", tasking_count());
        shell_write_dec("Current task ID: ", tasking_current_id());
        shell_write_dec("Background heartbeat: ", tasking_heartbeat());
        serial_write("BRIGHTOS_SHELL_TASKS_OK\n");
    } else if (string_equal(command, "disk")) {
        if (ata_is_present()) {
            shell_write("Primary ATA disk detected.\n");
            shell_write_dec("Sectors: ", ata_sector_count());
            shell_write(fat16_is_mounted() ?
                        "FAT16 root filesystem mounted read-only.\n" :
                        "No supported FAT16 volume mounted.\n");
        } else {
            shell_write("No primary ATA disk detected.\n");
        }
    } else if (string_equal(command, "ls")) {
        int count = fat16_list_root(directory_buffer, sizeof(directory_buffer));
        if (count < 0) {
            shell_write("No mounted FAT16 root directory or read error.\n");
        } else {
            shell_write(directory_buffer);
            serial_write("BRIGHTOS_SHELL_LS_OK\n");
        }
    } else if (string_starts_with(command, "cat ") && command[4] != '\0') {
        fat16_file_t file;
        u32 bytes_read;
        int find_result = fat16_find_root(command + 4, &file);

        if (find_result == 0) {
            shell_write("File not found.\n");
        } else if (find_result < 0) {
            shell_write("Directory read failed.\n");
        } else if (!fat16_read_file(&file, (u8 *)file_buffer,
                                    sizeof(file_buffer) - 1u, &bytes_read)) {
            shell_write("File read failed or file exceeds 4095 bytes.\n");
        } else {
            file_buffer[bytes_read] = '\0';
            shell_print_file((const u8 *)file_buffer, bytes_read);
            if (bytes_read == 0u || file_buffer[bytes_read - 1u] != '\n') {
                shell_write("\n");
            }
            serial_write("BRIGHTOS_SHELL_CAT_OK\n");
        }
    } else if (string_starts_with(command, "run ") && command[4] != '\0') {
        if (brx_run_file(command + 4)) {
            serial_write("BRIGHTOS_SHELL_RUN_OK\n");
        } else {
            shell_write("Application failed to load or execute.\n");
        }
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
            task_yield();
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

        task_yield();
    }
}
