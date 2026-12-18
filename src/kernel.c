/*
 * BrightOS original kernel bootstrap.
 * No hosted C library, Linux kernel, or runtime is used.
 */

#include "pmm.h"
#include "gdt.h"
#include "interrupts.h"

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;

#define MULTIBOOT_BOOTLOADER_MAGIC 0x2BADB002u
#define VGA_MEMORY ((volatile u16 *)0xB8000u)
#define VGA_WIDTH 80u
#define VGA_HEIGHT 25u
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

static void serial_init(void)
{
    outb((u16)(COM1 + 1u), 0x00u);
    outb((u16)(COM1 + 3u), 0x80u);
    outb((u16)(COM1 + 0u), 0x01u);
    outb((u16)(COM1 + 1u), 0x00u);
    outb((u16)(COM1 + 3u), 0x03u);
    outb((u16)(COM1 + 2u), 0xC7u);
    outb((u16)(COM1 + 4u), 0x0Bu);
}

static void serial_putc(char character)
{
    u32 guard = 1000000u;

    while ((inb((u16)(COM1 + 5u)) & 0x20u) == 0u && guard > 0u) {
        --guard;
    }

    if (guard > 0u) {
        outb((u16)COM1, (u8)character);
    }
}

static void serial_write(const char *message)
{
    while (*message != '\0') {
        if (*message == '\n') {
            serial_putc('\r');
        }
        serial_putc(*message);
        ++message;
    }
}

static void serial_write_hex(const char *label, u32 value)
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

static void vga_clear(void)
{
    u32 index;
    const u16 blank = (u16)(0x0700u | (u16)' ');

    for (index = 0u; index < VGA_WIDTH * VGA_HEIGHT; ++index) {
        VGA_MEMORY[index] = blank;
    }
}

static void vga_write_at(u32 row, u32 column, const char *message, u8 color)
{
    u32 index = 0u;

    if (row >= VGA_HEIGHT || column >= VGA_WIDTH) {
        return;
    }

    while (message[index] != '\0' && column + index < VGA_WIDTH) {
        VGA_MEMORY[row * VGA_WIDTH + column + index] =
            (u16)(((u16)color << 8) | (u8)message[index]);
        ++index;
    }
}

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
    vga_clear();
    vga_write_at(1u, 3u, "BrightOS", 0x0Bu);
    vga_write_at(3u, 3u, "Kernel, memory manager and interrupt core", 0x07u);

    if (multiboot_magic != MULTIBOOT_BOOTLOADER_MAGIC) {
        vga_write_at(5u, 3u, "BOOT ERROR: invalid Multiboot signature", 0x4Fu);
        serial_write("BRIGHTOS_BOOT_ERROR: invalid Multiboot signature\n");
        halt_forever();
    }

    gdt_init();
    serial_write("GDT: kernel code/data segments installed.\n");

    pmm_result = pmm_init(multiboot_info);
    if (pmm_result != PMM_OK) {
        vga_write_at(5u, 3u, "BOOT ERROR: physical memory manager failed", 0x4Fu);
        serial_write_hex("BRIGHTOS_PMM_ERROR=", pmm_result);
        serial_write("BRIGHTOS_BOOT_ERROR\n");
        halt_forever();
    }

    serial_write_hex("PMM_TOTAL_FRAMES=", pmm_total_frames());
    serial_write_hex("PMM_FREE_FRAMES=", pmm_free_frames());

    if (!pmm_self_test()) {
        vga_write_at(5u, 3u, "BOOT ERROR: memory allocator self-test failed", 0x4Fu);
        serial_write("BRIGHTOS_PMM_SELFTEST_FAILED\n");
        serial_write("BRIGHTOS_BOOT_ERROR\n");
        halt_forever();
    }

    serial_write("BRIGHTOS_PMM_OK\n");
    interrupts_init();
    serial_write("IDT: exception and IRQ gates installed.\n");
    serial_write("PIC: remapped; PIT: 100 Hz; keyboard IRQ enabled.\n");

    timer_wait_ticks(5u);
    if (timer_ticks() < 5u) {
        serial_write("BRIGHTOS_TIMER_FAILED\n");
        serial_write("BRIGHTOS_BOOT_ERROR\n");
        halt_forever();
    }

    vga_write_at(5u, 3u, "Physical memory manager online.", 0x0Au);
    vga_write_at(7u, 3u, "Interrupts and 100 Hz system timer online.", 0x0Au);
    vga_write_at(9u, 3u, "Keyboard IRQ queue ready; storage and shell are next.", 0x07u);

    serial_write("BRIGHTOS_IRQ_OK\n");
    serial_write("BrightOS: timer interrupt self-test passed.\n");
    serial_write("BRIGHTOS_BOOT_OK\n");

    for (;;) {
        __asm__ volatile ("hlt");
    }
}
