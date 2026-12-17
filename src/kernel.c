/*
 * BrightOS original kernel bootstrap.
 * No hosted C library, Linux kernel, or runtime is used.
 */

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
    (void)multiboot_info;
    serial_init();
    vga_clear();

    vga_write_at(2u, 3u, "BrightOS", 0x0Bu);
    vga_write_at(4u, 3u, "Original kernel bootstrap", 0x07u);

    if (multiboot_magic != MULTIBOOT_BOOTLOADER_MAGIC) {
        vga_write_at(6u, 3u, "BOOT ERROR: invalid Multiboot signature", 0x4Fu);
        serial_write("BRIGHTOS_BOOT_ERROR: invalid Multiboot signature\n");
        halt_forever();
    }

    vga_write_at(6u, 3u, "Kernel entered successfully.", 0x0Au);
    vga_write_at(8u, 3u, "This is an early boot test, not a complete operating system.", 0x07u);

    serial_write("BrightOS: kernel entry reached.\n");
    serial_write("BRIGHTOS_BOOT_OK\n");

    halt_forever();
}
