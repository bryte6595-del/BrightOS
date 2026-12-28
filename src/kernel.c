/*
 * BrightOS original kernel bootstrap.
 * No hosted C library, Linux kernel, or runtime is used.
 */

#include "pmm.h"
#include "dma.h"
#include "elf32.h"
#include "elfload.h"
#include "gdt.h"
#include "syscall.h"
#include "interrupts.h"
#include "console.h"
#include "serial.h"
#include "shell.h"
#include "heap.h"
#include "paging.h"
#include "ata.h"
#include "blockdev.h"
#include "fat16.h"
#include "fat32.h"
#include "tasking.h"
#include "brx.h"
#include "graphics.h"
#include "pci.h"
#include "ahci.h"
#include "desktop.h"
#include "net.h"
#include "usb.h"

typedef unsigned int u32;

#define MULTIBOOT_BOOTLOADER_MAGIC 0x2BADB002u

static void halt_forever(void) __attribute__((noreturn));

static void halt_forever(void)
{
    for (;;) {
        __asm__ volatile ("cli; hlt");
    }
}

void kernel_main(u32 multiboot_magic, u32 multiboot_info)
    __attribute__((noreturn));

void kernel_main(u32 multiboot_magic, u32 multiboot_info)
{
    u32 pmm_result;

    serial_init();
    serial_write("BRIGHTOS_EARLY_SERIAL_OK\n");

    /* Validate the boot protocol before dereferencing bootloader memory. */
    if (multiboot_magic != MULTIBOOT_BOOTLOADER_MAGIC ||
        multiboot_info == 0u) {
        console_init();
        console_write("BOOT ERROR: invalid Multiboot information\n");
        serial_write("BRIGHTOS_BOOT_ERROR: invalid Multiboot information\n");
        halt_forever();
    }

    if (graphics_init(multiboot_info) && graphics_self_test()) {
        serial_write("BRIGHTOS_FRAMEBUFFER_OK\n");
    } else {
        serial_write("BRIGHTOS_FRAMEBUFFER_FALLBACK\n");
    }
    console_init();
    console_write("BrightOS\n");
    console_write("Original x86 operating-system kernel\n");

    gdt_init();
    if (!gdt_self_test()) {
        serial_write_hex("BRIGHTOS_GDT_TSS_FAILURE_MASK=", gdt_self_test_status());
        serial_write("BRIGHTOS_GDT_TSS_FAILED\n");
        serial_write("BRIGHTOS_BOOT_ERROR\n");
        halt_forever();
    }
    serial_write("BRIGHTOS_GDT_TSS_OK\n");

    pmm_result = pmm_init(multiboot_info);
    if (pmm_result != PMM_OK) {
        console_write("BOOT ERROR: physical memory manager failed\n");
        serial_write_hex("BRIGHTOS_PMM_ERROR=", pmm_result);
        serial_write("BRIGHTOS_BOOT_ERROR\n");
        halt_forever();
    }

    serial_write_hex("PMM_TOTAL_FRAMES=", pmm_total_frames());
    serial_write_hex("PMM_FREE_FRAMES=", pmm_free_frames());

    if (!pmm_self_test()) {
        console_write("BOOT ERROR: memory allocator self-test failed\n");
        serial_write("BRIGHTOS_PMM_SELFTEST_FAILED\n");
        serial_write("BRIGHTOS_BOOT_ERROR\n");
        halt_forever();
    }

    serial_write("BRIGHTOS_PMM_OK\n");

    if (!dma_self_test()) {
        serial_write("BRIGHTOS_DMA_SELFTEST_FAILED\n");
        serial_write("BRIGHTOS_BOOT_ERROR\n");
        halt_forever();
    }
    serial_write("BRIGHTOS_DMA_OK\n");

    kheap_init();
    if (!kheap_self_test()) {
        console_write("BOOT ERROR: kernel heap self-test failed\n");
        serial_write("BRIGHTOS_HEAP_SELFTEST_FAILED\n");
        serial_write("BRIGHTOS_BOOT_ERROR\n");
        halt_forever();
    }
    serial_write_dec("KHEAP_TOTAL_BYTES=", kheap_total_bytes());
    serial_write_dec("KHEAP_FREE_BYTES=", kheap_free_bytes());
    serial_write("BRIGHTOS_HEAP_OK\n");

    if (!paging_init() || !paging_self_test()) {
        console_write("BOOT ERROR: paging initialization/self-test failed\n");
        serial_write("BRIGHTOS_PAGING_FAILED\n");
        serial_write("BRIGHTOS_BOOT_ERROR\n");
        halt_forever();
    }
    serial_write("PAGING: 4 KiB identity page tables enabled; kernel text is read-only.\n");
    serial_write("BRIGHTOS_PAGING_OK\n");
    serial_write("BRIGHTOS_PAGING_4K_OK\n");
    serial_write("BRIGHTOS_ADDRESS_SPACE_OK\n");

    if (!elf32_self_test()) {
        serial_write("BRIGHTOS_ELF32_VALIDATOR_FAILED\n");
        serial_write("BRIGHTOS_BOOT_ERROR\n");
        halt_forever();
    }
    serial_write("BRIGHTOS_ELF32_VALIDATOR_OK\n");

    if (!elfload_self_test()) {
        serial_write("BRIGHTOS_ELF32_LOADER_FAILED\n");
        serial_write("BRIGHTOS_BOOT_ERROR\n");
        halt_forever();
    }
    serial_write("BRIGHTOS_ELF32_LOADER_OK\n");

    /*
     * PCI is an optional discovery bus, not a boot prerequisite. BrightOS
     * must still start on legacy systems without a usable PCI mechanism.
     */
    if (pci_init()) {
        if (pci_self_test()) {
            serial_write("BRIGHTOS_PCI_OK\n");
        } else {
            serial_write("BRIGHTOS_PCI_SELFTEST_UNAVAILABLE\n");
        }
    } else {
        serial_write("BRIGHTOS_PCI_UNAVAILABLE_CONTINUING\n");
    }

    blockdev_init();

    if (ahci_init()) {
        serial_write("BRIGHTOS_AHCI_CONTROLLER_READY\n");
        if (ahci_disk_present()) {
            (void)blockdev_register_ahci(ahci_sector_count());
            serial_write_hex("AHCI_PORT_INDEX=", ahci_port_index());
            if (ahci_self_test()) {
                serial_write("BRIGHTOS_AHCI_READ_OK\n");
            } else {
                serial_write("BRIGHTOS_AHCI_READ_SELFTEST_FAILED\n");
            }
        } else {
            serial_write("BRIGHTOS_AHCI_NO_SATA_DISK\n");
        }
    } else {
        serial_write("BRIGHTOS_AHCI_UNAVAILABLE_CONTINUING\n");
    }

    if (net_init()) {
        serial_write("BRIGHTOS_NET_OK\n");
    } else {
        serial_write("BRIGHTOS_NET_UNAVAILABLE_CONTINUING\n");
    }

    if (ata_init()) {
        (void)blockdev_register_ata(ata_sector_count());
        serial_write_hex("ATA_PRIMARY_MASTER_SECTORS=", ata_sector_count());
        serial_write("BRIGHTOS_ATA_OK\n");
    } else {
        serial_write("ATA: no supported legacy ATA disk detected; continuing without storage.\n");
        serial_write("BRIGHTOS_ATA_UNAVAILABLE_CONTINUING\n");
    }

    interrupts_init();
    serial_write("IDT: exception and IRQ gates installed.\n");
    if (usb_init()) {
        serial_write("BRIGHTOS_USB_HOST_READY\n");
    } else {
        serial_write("BRIGHTOS_USB_HOST_UNAVAILABLE_CONTINUING\n");
    }
    if (blockdev_is_present()) {
        if (fat16_mount()) {
            serial_write("FAT16: volume mounted through block-device interface.\n");
            serial_write("BRIGHTOS_FAT16_OK\n");
        } else if (fat32_mount()) {
            serial_write("FAT32: volume mounted through block-device interface.\n");
            serial_write("BRIGHTOS_FAT32_OK\n");
        } else {
            serial_write("FAT: no supported FAT16 or FAT32 volume found.\n");
        }
    }

    if (!blockdev_self_test()) {
        serial_write("BRIGHTOS_BLOCKDEV_SELFTEST_FAILED\n");
        serial_write("BRIGHTOS_BOOT_ERROR\n");
        halt_forever();
    }
    serial_write("BRIGHTOS_BLOCKDEV_OK\n");

    serial_write("PIC: remapped; PIT: 100 Hz; keyboard IRQ enabled.\n");

    if (!interrupts_self_test() || !syscall_self_test()) {
        serial_write("BRIGHTOS_SYSCALL_FAILED\n");
        serial_write("BRIGHTOS_BOOT_ERROR\n");
        halt_forever();
    }
    serial_write("BRIGHTOS_SYSCALL_OK\n");

    timer_wait_ticks(5u);

    tasking_init();
    if (!tasking_self_test() || !tasking_start_background()) {
        serial_write("BRIGHTOS_TASKING_FAILED\n");
        serial_write("BRIGHTOS_BOOT_ERROR\n");
        halt_forever();
    }

    serial_write("BRIGHTOS_TASKING_OK\n");
    serial_write("BRIGHTOS_RING3_OK\n");
    serial_write("BRIGHTOS_TSS_STACK_SWITCH_OK\n");
    serial_write("BRIGHTOS_PREEMPT_OK\n");
    serial_write("BRIGHTOS_IRQ_OK\n");
    serial_write("BrightOS: interrupt and timer self-test passed.\n");
    serial_write("BRIGHTOS_BOOT_OK\n");

    if (graphics_is_active()) {
        serial_write("BRIGHTOS_DESKTOP_STARTING\n");
        desktop_run();
        serial_write("BRIGHTOS_DESKTOP_EXITED\n");
        console_init();
        serial_write("BRIGHTOS_SHELL_AFTER_DESKTOP_READY\n");
    }

    shell_run();
}
