#include "interrupts.h"
#include "tasking.h"
#include "syscall.h"
#include "gdt.h"
#include "serial.h"
#include "mouse.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define IDT_ENTRIES 256u
#define PIC1_COMMAND 0x20u
#define PIC1_DATA    0x21u
#define PIC2_COMMAND 0xA0u
#define PIC2_DATA    0xA1u
#define PIT_COMMAND  0x43u
#define PIT_CHANNEL0 0x40u
#define KEYBOARD_DATA 0x60u
#define COM1 0x3F8u
#define KEYBOARD_QUEUE_SIZE 128u

struct idt_entry {
    u16 base_low;
    u16 selector;
    u8 zero;
    u8 flags;
    u16 base_high;
} __attribute__((packed));

struct idt_pointer {
    u16 limit;
    u32 base;
} __attribute__((packed));

struct interrupt_registers {
    u32 ds;
    u32 edi;
    u32 esi;
    u32 ebp;
    u32 saved_esp;
    u32 ebx;
    u32 edx;
    u32 ecx;
    u32 eax;
    u32 interrupt_number;
    u32 error_code;
    u32 eip;
    u32 cs;
    u32 eflags;
};

_Static_assert(sizeof(struct interrupt_registers) == 56u,
               "interrupt frame must match the assembly ISR layout");

static struct idt_entry idt[IDT_ENTRIES];
static struct idt_pointer idt_ptr;
static volatile u32 ticks;
static volatile u8 keyboard_queue[KEYBOARD_QUEUE_SIZE];
static volatile u32 keyboard_head;
static volatile u32 keyboard_tail;

extern u32 isr_stub_table[];
extern u32 irq_stub_table[];
extern u32 isr_default;
extern void idt_load(u32 pointer_address);
extern void yield_stub(void);
extern void syscall_stub(void);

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

static void io_wait(void)
{
    outb(0x80u, 0u);
}

static void panic_hex(u32 value)
{
    static const char digits[] = "0123456789ABCDEF";
    int shift;

    for (shift = 28; shift >= 0; shift -= 4) {
        u8 character = (u8)digits[(value >> (u32)shift) & 0x0Fu];
        u32 guard = 100000u;
        while ((inb((u16)(COM1 + 5u)) & 0x20u) == 0u && guard > 0u) {
            --guard;
        }
        if (guard > 0u) {
            outb((u16)COM1, character);
        }
    }
}

static void panic_exception(const struct interrupt_registers *registers)
    __attribute__((noreturn));

static void panic_exception(const struct interrupt_registers *registers)
{
    static const char prefix[] = "BRIGHTOS_EXCEPTION vector=0x";
    u32 index;

    for (index = 0u; prefix[index] != '\0'; ++index) {
        u32 guard = 100000u;
        while ((inb((u16)(COM1 + 5u)) & 0x20u) == 0u && guard > 0u) {
            --guard;
        }
        if (guard > 0u) {
            outb((u16)COM1, (u8)prefix[index]);
        }
    }
    panic_hex(registers->interrupt_number);
    {
        static const char error_text[] = " error=0x";
        for (index = 0u; error_text[index] != '\0'; ++index) {
            u32 guard = 100000u;
            while ((inb((u16)(COM1 + 5u)) & 0x20u) == 0u && guard > 0u) {
                --guard;
            }
            if (guard > 0u) {
                outb((u16)COM1, (u8)error_text[index]);
            }
        }
    }
    panic_hex(registers->error_code);
    {
        static const char eip_text[] = " eip=0x";
        for (index = 0u; eip_text[index] != '\0'; ++index) {
            u32 guard = 100000u;
            while ((inb((u16)(COM1 + 5u)) & 0x20u) == 0u && guard > 0u) {
                --guard;
            }
            if (guard > 0u) {
                outb((u16)COM1, (u8)eip_text[index]);
            }
        }
    }
    panic_hex(registers->eip);
    outb((u16)COM1, (u8)'\r');
    outb((u16)COM1, (u8)'\n');

    for (;;) {
        __asm__ volatile ("cli; hlt");
    }
}

static void idt_set_gate(u32 number, u32 address, u16 selector, u8 flags)
{
    idt[number].base_low = (u16)(address & 0xFFFFu);
    idt[number].base_high = (u16)((address >> 16) & 0xFFFFu);
    idt[number].selector = selector;
    idt[number].zero = 0u;
    idt[number].flags = flags;
}

static void pic_remap(void)
{
    outb(PIC1_COMMAND, 0x11u);
    io_wait();
    outb(PIC2_COMMAND, 0x11u);
    io_wait();
    outb(PIC1_DATA, 0x20u);
    io_wait();
    outb(PIC2_DATA, 0x28u);
    io_wait();
    outb(PIC1_DATA, 0x04u);
    io_wait();
    outb(PIC2_DATA, 0x02u);
    io_wait();
    outb(PIC1_DATA, 0x01u);
    io_wait();
    outb(PIC2_DATA, 0x01u);
    io_wait();

    /* Only timer IRQ0 and keyboard IRQ1 are unmasked initially. */
    outb(PIC1_DATA, 0xFCu);
    outb(PIC2_DATA, 0xFFu);
}

static void pit_init(u32 frequency)
{
    u32 divisor = 1193180u / frequency;

    outb(PIT_COMMAND, 0x36u);
    outb(PIT_CHANNEL0, (u8)(divisor & 0xFFu));
    outb(PIT_CHANNEL0, (u8)((divisor >> 8) & 0xFFu));
}

static void keyboard_queue_push(u8 scancode)
{
    u32 next = (keyboard_head + 1u) & (KEYBOARD_QUEUE_SIZE - 1u);

    if (next != keyboard_tail) {
        keyboard_queue[keyboard_head] = scancode;
        keyboard_head = next;
    }
}

int keyboard_read_scancode(void)
{
    u8 value;

    if (keyboard_tail == keyboard_head) {
        return -1;
    }

    value = keyboard_queue[keyboard_tail];
    keyboard_tail = (keyboard_tail + 1u) & (KEYBOARD_QUEUE_SIZE - 1u);
    return (int)value;
}

struct interrupt_registers *interrupt_dispatch(struct interrupt_registers *registers)
{
    u32 number = registers->interrupt_number;

    if (number < 32u) {
        if ((registers->cs & 3u) == 3u) {
            serial_write("BRIGHTOS_USER_EXCEPTION\n");
            tasking_user_fault_current();
            return (struct interrupt_registers *)tasking_preempt(registers);
        }
        panic_exception(registers);
    }

    if (number == BRIGHTOS_SYSCALL_VECTOR) {
        return syscall_dispatch(registers);
    }

    if (number == 32u) {
        ++ticks;
    }

    if (number == 32u || number == 48u) {
        registers = (struct interrupt_registers *)tasking_preempt(registers);
    } else if (number == 33u) {
        keyboard_queue_push(inb(KEYBOARD_DATA));
    } else if (number == 44u) {
        mouse_irq_byte(inb(KEYBOARD_DATA));
    }

    if (number >= 32u && number <= 47u) {
        if (number >= 40u) {
            outb(PIC2_COMMAND, 0x20u);
        }
        outb(PIC1_COMMAND, 0x20u);
    }
    return registers;
}

void interrupts_init(void)
{
    u32 index;

    __asm__ volatile ("cli");

    idt_ptr.limit = (u16)(sizeof(idt) - 1u);
    idt_ptr.base = (u32)&idt[0];

    for (index = 0u; index < IDT_ENTRIES; ++index) {
        idt_set_gate(index, (u32)&isr_default, 0x08u, 0x8Eu);
    }

    for (index = 0u; index < 32u; ++index) {
        idt_set_gate(index, isr_stub_table[index], 0x08u, 0x8Eu);
    }

    for (index = 0u; index < 16u; ++index) {
        idt_set_gate(index + 32u, irq_stub_table[index], 0x08u, 0x8Eu);
    }
    idt_set_gate(48u, (u32)&yield_stub, 0x08u, 0x8Eu);
    /* DPL 3 permits a future Ring 3 caller to enter through INT 0x80. */
    idt_set_gate(BRIGHTOS_SYSCALL_VECTOR, (u32)&syscall_stub,
                 GDT_KERNEL_CODE_SELECTOR, 0xEEu);

    idt_load((u32)&idt_ptr);
    pic_remap();
    pit_init(100u);
    ticks = 0u;
    keyboard_head = 0u;
    keyboard_tail = 0u;

    __asm__ volatile ("sti");
}

int interrupts_self_test(void)
{
    return idt_ptr.limit == (u16)(sizeof(idt) - 1u) &&
           idt[BRIGHTOS_SYSCALL_VECTOR].selector == GDT_KERNEL_CODE_SELECTOR &&
           idt[BRIGHTOS_SYSCALL_VECTOR].flags == 0xEEu &&
           idt[BRIGHTOS_SYSCALL_VECTOR].zero == 0u;
}

irq_u32 timer_ticks(void)
{
    return ticks;
}

void timer_wait_ticks(irq_u32 count)
{
    irq_u32 target = ticks + count;

    while (ticks < target) {
        __asm__ volatile ("hlt");
    }
}
