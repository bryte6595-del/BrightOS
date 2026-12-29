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
#include "fat32.h"
#include "tasking.h"
#include "brx.h"
#include "pci.h"
#include "process.h"
#include "net.h"
#include "ahci.h"
#include "graphics.h"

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

static void shell_write_ipv4(const char *label, const u8 address[4])
{
    char text[16];
    u32 i;
    u32 pos = 0u;
    shell_write(label);
    for (i = 0u; i < 4u; ++i) {
        u32 value = address[i];
        u32 divisor = 100u;
        int started = 0;
        while (divisor != 0u) {
            u32 digit = value / divisor;
            if (digit != 0u || started || divisor == 1u) {
                text[pos++] = (char)('0' + digit);
                started = 1;
            }
            value %= divisor;
            divisor /= 10u;
        }
        if (i != 3u) text[pos++] = '.';
    }
    text[pos] = '\0';
    shell_write(text);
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
        shell_write("Commands: help, about, mem, heap, paging, tasks, pci, hardware, usb, net, dns HOST, disk, ls [DIR], cat NAME, write NAME TEXT, mkdir NAME, rm NAME, run APP, exec ELF, uptime, clear, writetest, fat32test (QEMU only)\n");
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
                    "Paging: private upper-half address spaces; Ring 3 syscalls active.\n" :
                    "Paging: disabled.\n");
        serial_write("BRIGHTOS_SHELL_PAGING_OK\n");
    } else if (string_equal(command, "tasks")) {
        shell_write_dec("Kernel tasks: ", tasking_count());
        shell_write_dec("Current task ID: ", tasking_current_id());
        shell_write_dec("Background heartbeat: ", tasking_heartbeat());
        serial_write("BRIGHTOS_SHELL_TASKS_OK\n");
    } else if (string_equal(command, "hardware")) {
        shell_write("BrightOS hardware inventory (detected devices, not driver certification)\n");
        if (pci_is_available()) {
            shell_write_dec("PCI functions: ", pci_device_count());
            shell_write_dec("Storage controllers: ", pci_storage_controller_count());
            shell_write_dec("Display controllers: ", pci_display_controller_count());
            shell_write_dec("Audio controllers: ", pci_audio_controller_count());
            shell_write_dec("Network controllers: ", pci_network_controller_count());
            shell_write_dec("USB host controllers: ", pci_usb_controller_count());
            shell_write_dec("PCI bridges: ", pci_bridge_count());
        } else {
            shell_write("PCI: unavailable\n");
        }
        shell_write(graphics_is_active() ?
                    "Display output: linear framebuffer active\n" :
                    "Display output: VGA/text fallback\n");
        shell_write_dec("AHCI controllers: ", pci_ahci_controller_count());
        shell_write(ahci_disk_present() ?
                    "AHCI SATA disk: detected (read-only block path)\n" :
                    "AHCI SATA disk: not detected\n");
        if (ata_is_present()) {
            shell_write("Legacy ATA disk: detected\n");
            shell_write_dec("ATA sectors: ", ata_sector_count());
        } else {
            shell_write("Legacy ATA disk: not detected\n");
        }
        shell_write(net_hardware_status());
        shell_write("\n");
        shell_write("Input: PS/2 keyboard path; PS/2 mouse initialization is reported during desktop startup. USB HID is not implemented.\n");
        shell_write("USB host-controller detection does not mean USB devices can be used.\n");
        serial_write("BRIGHTOS_SHELL_HARDWARE_OK\n");
    } else if (string_equal(command, "pci")) {
        if (pci_is_available()) {
            shell_write_dec("Enumerated PCI functions: ", pci_device_count());
            shell_write_dec("Storage controllers: ", pci_storage_controller_count());
            shell_write_dec("Display controllers: ", pci_display_controller_count());
            shell_write_dec("Audio controllers: ", pci_audio_controller_count());
            shell_write_dec("Network controllers: ", pci_network_controller_count());
            shell_write_dec("USB host controllers: ", pci_usb_controller_count());
            shell_write_dec("AHCI controllers detected: ", pci_ahci_controller_count());
            shell_write_dec("PCI bridges: ", pci_bridge_count());
        } else {
            shell_write("PCI discovery is unavailable; continuing without PCI.\n");
        }
        serial_write("BRIGHTOS_SHELL_PCI_OK\n");
    } else if (string_equal(command, "usb")) {
        shell_write_dec("USB host controllers detected: ",
                        pci_usb_controller_count());
        shell_write("USB device communication is not enabled yet.\n");
        serial_write("BRIGHTOS_SHELL_USB_OK\n");
    } else if (string_starts_with(command, "dns ") && command[4] != '\0') {
        u8 resolved[4];
        if (net_dns_resolve(command + 4, resolved)) {
            shell_write_ipv4("DNS A record: ", resolved);
            serial_write("BRIGHTOS_DNS_RESOLVED\n");
        } else {
            shell_write("DNS lookup failed or timed out.\n");
            serial_write("BRIGHTOS_DNS_LOOKUP_FAILED\n");
        }
    } else if (string_equal(command, "net")) {
        shell_write_dec("PCI network controllers: ", net_controller_count());
        shell_write_dec("RTL8139 candidates: ", net_rtl8139_count());
        shell_write_dec("Intel e1000 candidates: ", net_e1000_count());
        shell_write(net_hardware_status());
        shell_write("\n");
        shell_write(net_stack_status());
        shell_write("IPv4 address: ");
        shell_write(net_ipv4_address());
        shell_write("\nSubnet mask: ");
        shell_write(net_subnet_mask());
        shell_write("\nGateway: ");
        shell_write(net_gateway_address());
        shell_write("\nDNS server: ");
        shell_write(net_dns_address());
        shell_write("\n");

        shell_write_dec("Valid Ethernet frames received: ", net_received_frames());
        shell_write_dec("ARP replies sent: ", net_arp_replies());
        shell_write_dec("ICMP echo replies sent: ", net_icmp_echo_replies());
        serial_write("BRIGHTOS_SHELL_NET_OK\n");
    } else if (string_equal(command, "writetest")) {
        u8 write_buffer[512];
        u8 read_buffer[512];
        u32 index;
        int matches = 1;

        /* This destructive test is restricted to the 32 MiB QEMU test disk. */
        if (!ata_is_present() || ata_sector_count() != 65536u) {
            shell_write("writetest is restricted to the 32 MiB QEMU test disk.\n");
            return;
        }

        for (index = 0u; index < 512u; ++index) {
            write_buffer[index] = (u8)((index * 37u) ^ 0xA5u);
        }

        if (!ata_write_sector(1u, write_buffer) ||
            !ata_read_sector(1u, read_buffer)) {
            shell_write("ATA sector write/read test failed.\n");
            return;
        }

        for (index = 0u; index < 512u; ++index) {
            if (write_buffer[index] != read_buffer[index]) {
                matches = 0;
                break;
            }
        }

        if (matches) {
            shell_write("ATA sector write/read verification passed.\n");
            serial_write("BRIGHTOS_ATA_WRITE_OK\n");
        } else {
            shell_write("ATA sector verification mismatch.\n");
            return;
        }

        /*
         * Exercise multi-sector FAT16 allocation only on the disposable
         * 32 MiB QEMU disk. 8193 bytes forces a multi-cluster chain.
         */
        if (fat16_is_mounted()) {
            static u8 fs_write_buffer[8193];
            static u8 fs_read_buffer[8193];
            fat16_file_t test_file;
            u32 bytes_read = 0u;

            for (index = 0u; index < 8193u; ++index) {
                fs_write_buffer[index] = (u8)((index * 29u) ^ (index >> 3));
                fs_read_buffer[index] = 0u;
            }

            serial_write("FAT16_TEST_STAGE=write\n");
            if (!fat16_write_root_file("BIGTEST.BIN", fs_write_buffer,
                                       8193u)) {
                serial_write("FAT16_TEST_FAIL=write\n");
                shell_write("FAT16 multi-cluster write/read test failed.\n");
                return;
            }

            serial_write("FAT16_TEST_STAGE=find\n");
            if (fat16_find_root("BIGTEST.BIN", &test_file) != 1) {
                serial_write("FAT16_TEST_FAIL=find\n");
                shell_write("FAT16 multi-cluster write/read test failed.\n");
                return;
            }

            serial_write("FAT16_TEST_STAGE=size\n");
            if (test_file.size != 8193u) {
                serial_write("FAT16_TEST_FAIL=size\n");
                serial_write_dec("FAT16_TEST_FILE_SIZE=", test_file.size);
                serial_write("\n");
                shell_write("FAT16 multi-cluster write/read test failed.\n");
                return;
            }

            serial_write("FAT16_TEST_STAGE=read\n");
            if (!fat16_read_file(&test_file, fs_read_buffer,
                                 sizeof(fs_read_buffer), &bytes_read)) {
                serial_write("FAT16_TEST_FAIL=read\n");
                shell_write("FAT16 multi-cluster write/read test failed.\n");
                return;
            }

            serial_write("FAT16_TEST_STAGE=bytes-read\n");
            if (bytes_read != 8193u) {
                serial_write("FAT16_TEST_FAIL=bytes-read\n");
                serial_write_dec("FAT16_TEST_BYTES_READ=", bytes_read);
                serial_write("\n");
                shell_write("FAT16 multi-cluster write/read test failed.\n");
                return;
            }

            for (index = 0u; index < 8193u; ++index) {
                if (fs_write_buffer[index] != fs_read_buffer[index]) {
                    shell_write("FAT16 multi-cluster data mismatch.\n");
                    return;
                }
            }

            shell_write("FAT16 multi-cluster write/read verification passed.\n");
            serial_write("BRIGHTOS_FAT16_MULTI_CLUSTER_OK\n");
        }
    } else if (string_equal(command, "disk")) {
        if (ata_is_present()) {
            shell_write("Primary ATA disk detected.\n");
            shell_write_dec("Sectors: ", ata_sector_count());
            shell_write(fat16_is_mounted() ?
                        "FAT16 root filesystem mounted (root-file creation enabled).\n" :
                        "No supported FAT16 volume mounted.\n");
        } else {
            shell_write("No primary ATA disk detected.\n");
        }
    } else if (string_equal(command, "ls")) {
        int count = fat16_is_mounted() ? fat16_list_root(directory_buffer, sizeof(directory_buffer)) : fat32_list_root(directory_buffer, sizeof(directory_buffer));
        if (count < 0) {
            shell_write("No mounted FAT16/FAT32 root directory or read error.\n");
        } else {
            shell_write(directory_buffer);
            serial_write("BRIGHTOS_SHELL_LS_OK\n");
        }
    } else if (string_starts_with(command, "ls ") && command[3] != '\0') {
        int count = fat16_is_mounted() ?
                    fat16_list_directory(command + 3, directory_buffer,
                                         sizeof(directory_buffer)) :
                    fat32_list_path(command + 3, directory_buffer,
                                    sizeof(directory_buffer));
        if (count < 0) {
            shell_write("Directory not found or read error.\n");
        } else {
            shell_write(directory_buffer);
            serial_write("BRIGHTOS_SHELL_LS_DIR_OK\n");
            if (fat32_is_mounted()) {
                u32 path_index;
                serial_write("BRIGHTOS_FAT32_DIR_LIST_OK\n");
                for (path_index = 0u; command[3u + path_index]; ++path_index) {
                    if (command[3u + path_index] == '/') {
                        serial_write("BRIGHTOS_FAT32_NESTED_LIST_OK\n");
                        break;
                    }
                }
            }
        }
    } else if (string_starts_with(command, "rmdir ") && command[6] != '\0') {
        if (!fat16_is_mounted() && fat32_remove_directory(command + 6)) {
            shell_write("Directory removed.\n");
            serial_write("BRIGHTOS_FAT32_RMDIR_OK\n");
        } else {
            shell_write("Directory removal failed (directory must be empty and accessible).\n");
        }
    } else if (string_starts_with(command, "mv ") && command[3] != '\0') {
        char old_path[64], new_path[64];
        u32 old_length = 0u, new_length = 0u, position = 3u;
        while (command[position] && command[position] != ' ' &&
               old_length < sizeof(old_path) - 1u)
            old_path[old_length++] = command[position++];
        if (!fat16_is_mounted() && old_length && command[position] == ' ') {
            ++position;
            while (command[position] && command[position] != ' ' &&
                   new_length < sizeof(new_path) - 1u)
                new_path[new_length++] = command[position++];
            old_path[old_length] = '\0';
            new_path[new_length] = '\0';
            if (new_length && command[position] == '\0' &&
                fat32_move_path(old_path, new_path)) {
                shell_write("Moved or renamed.\n");
                serial_write("BRIGHTOS_FAT32_RENAME_OK\n");
                serial_write("BRIGHTOS_FAT32_MOVE_OK\n");
            } else {
                shell_write("Move failed (check both paths and avoid moving a directory into itself).\n");
            }
        } else {
            shell_write("Usage: mv OLD_PATH NEW_PATH.\n");
        }
    } else if (string_starts_with(command, "rm ") && command[3] != '\0') {
        if (fat16_is_mounted() && fat16_delete_root_file(command + 3)) {
            fat16_file_t deleted_file;
            if (fat16_find_root(command + 3, &deleted_file) == 0) {
                shell_write("File deleted.\n");
                serial_write("BRIGHTOS_FAT16_DELETE_OK\n");
            } else {
                shell_write("File deletion verification failed.\n");
            }
        } else if (!fat16_is_mounted() &&
                   fat32_delete_path_file(command + 3)) {
            shell_write("File deleted.\n");
            serial_write("BRIGHTOS_FAT32_DELETE_OK\n");
        } else {
            shell_write("File deletion failed (file missing, invalid chain, or disk error).\n");
        }
    } else if (string_starts_with(command, "mkdir ") && command[6] != '\0') {
        if ((fat16_is_mounted() && fat16_create_root_directory(command + 6)) ||
            (!fat16_is_mounted() && fat32_create_directory(command + 6))) {
            shell_write("Directory created.\n");
            serial_write(fat16_is_mounted() ?
                         "BRIGHTOS_FAT16_MKDIR_OK\n" :
                         "BRIGHTOS_FAT32_MKDIR_OK\n");
            if (!fat16_is_mounted()) {
                u32 path_index;
                for (path_index = 0u; command[6u + path_index]; ++path_index) {
                    if (command[6u + path_index] == '/') {
                        serial_write("BRIGHTOS_FAT32_NESTED_MKDIR_OK\n");
                        break;
                    }
                }
            }
        } else {
            shell_write("Directory creation failed (invalid name, duplicate, or no space).\n");
        }
    } else if (string_equal(command, "fat32test")) {
        static u8 write_buffer[8193];
        static u8 read_buffer[8193];
        fat32_file_t test_file;
        u32 index;
        u32 bytes_read = 0u;
        int matches = 1;

        /* Destructive regression is restricted to the disposable 128 MiB QEMU disk. */
        if (!fat32_is_mounted() || !ata_is_present() ||
            ata_sector_count() != 262144u) {
            shell_write("fat32test is restricted to the 128 MiB QEMU FAT32 test disk.\n");
            return;
        }
        for (index = 0u; index < 8193u; ++index)
            write_buffer[index] = (u8)((index * 29u) ^ (index >> 3));
        if (!fat32_write_root_file("F32TEST.BIN", write_buffer, 8193u)) {
            shell_write("FAT32 multi-cluster write failed.\n");
            return;
        }
        for (index = 0u; index < 8193u; ++index)
            write_buffer[index] ^= 0x5Au;
        if (!fat32_write_root_file("F32TEST.BIN", write_buffer, 8193u) ||
            !fat32_find_root("F32TEST.BIN", &test_file) ||
            !fat32_read_file(&test_file, read_buffer, sizeof(read_buffer), &bytes_read) ||
            bytes_read != 8193u) {
            shell_write("FAT32 file replacement or readback failed.\n");
            return;
        }
        for (index = 0u; index < 8193u; ++index) {
            if (read_buffer[index] != write_buffer[index]) {
                matches = 0;
                break;
            }
        }
        if (!matches) {
            shell_write("FAT32 replacement data mismatch.\n");
            return;
        }
        shell_write("FAT32 multi-cluster create, replace and readback passed.\n");
        serial_write("BRIGHTOS_FAT32_MULTICLUSTER_REPLACE_OK\n");
    } else if (string_starts_with(command, "write ") && command[6] != '\0') {
        char filename[64];
        const char *data;
        u32 name_length = 0u;
        u32 data_length = 0u;

        while (command[6u + name_length] != '\0' &&
               command[6u + name_length] != ' ' && name_length < sizeof(filename) - 1u) {
            filename[name_length] = command[6u + name_length];
            ++name_length;
        }

        if (name_length == 0u ||
            command[6u + name_length] != ' ') {
            shell_write("Usage: write PATH TEXT (FAT32 paths use 8.3 file names).\n");
            return;
        }

        filename[name_length] = '\0';
        data = command + 7u + name_length;
        while (data[data_length] != '\0') {
            ++data_length;
        }

        if (!(fat16_is_mounted() ?
              fat16_write_root_file(filename, (const u8 *)data, data_length) :
              fat32_write_root_file(filename, (const u8 *)data, data_length))) {
            shell_write("File creation failed (invalid name, no space, or write error).\n");
        } else {
            shell_write("File created.\n");
            if (fat16_is_mounted()) {
                serial_write("BRIGHTOS_FAT16_WRITE_OK\n");
            } else {
                u32 path_index, base_start = 0u;
                for (path_index = 0u; filename[path_index]; ++path_index)
                    if (filename[path_index] == '/') base_start = path_index + 1u;
                if (base_start == 0u && name_length > 8u)
                    serial_write("BRIGHTOS_FAT32_LFN_WRITE_OK\n");
                serial_write("BRIGHTOS_FAT32_WRITE_OK\n");
                for (path_index = 0u; filename[path_index]; ++path_index) {
                    if (filename[path_index] == '/') {
                        serial_write("BRIGHTOS_FAT32_NESTED_WRITE_OK\n");
                        break;
                    }
                }
            }
        }
    } else if (string_starts_with(command, "cat ") && command[4] != '\0') {
        fat16_file_t file;
        u32 bytes_read;
        int find_result = fat16_is_mounted() ? fat16_find_root(command + 4, &file) : 0;
        fat32_file_t fat32_file;
        int use_fat32 = 0;
        if (!fat16_is_mounted()) {
            find_result = fat32_find_root(command + 4, &fat32_file);
            if (find_result == 0)
                find_result = fat32_find_path(command + 4, &fat32_file);
            use_fat32 = find_result > 0;
        }

        if (find_result == 0) {
            shell_write("File not found.\n");
        } else if (find_result < 0) {
            shell_write("Directory read failed.\n");
        } else if (!(use_fat32 ? fat32_read_file(&fat32_file, (u8 *)file_buffer, sizeof(file_buffer) - 1u, &bytes_read) : fat16_read_file(&file, (u8 *)file_buffer, sizeof(file_buffer) - 1u, &bytes_read))) {
            shell_write("File read failed or file exceeds 4095 bytes.\n");
        } else {
            file_buffer[bytes_read] = '\0';
            shell_print_file((const u8 *)file_buffer, bytes_read);
            if (bytes_read == 0u || file_buffer[bytes_read - 1u] != '\n') {
                shell_write("\n");
            }
            serial_write("BRIGHTOS_SHELL_CAT_OK\n");
            if (use_fat32) {
                u32 path_index;
                for (path_index = 0u; command[4u + path_index]; ++path_index) {
                    if (command[4u + path_index] == '/') {
                        serial_write("BRIGHTOS_FAT32_NESTED_READ_OK\n");
                        break;
                    }
                }
            }
        }
    } else if (string_starts_with(command, "run ") && command[4] != '\0') {
        if (brx_run_file(command + 4)) {
            serial_write("BRIGHTOS_SHELL_RUN_OK\n");
        } else {
            shell_write("Application failed to load or execute.\n");
        }
    } else if (string_starts_with(command, "exec ") && command[5] != '\0') {
        int process_id = process_exec(command + 5);
        if (process_id >= 0) {
            shell_write_dec("Started ELF process ID: ", (u32)process_id);
        } else {
            shell_write("ELF executable could not be loaded or started.\n");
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
        net_poll();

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
