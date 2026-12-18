#include "gdt.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

struct gdt_entry {
    u16 limit_low;
    u16 base_low;
    u8 base_middle;
    u8 access;
    u8 granularity;
    u8 base_high;
} __attribute__((packed));

struct gdt_pointer {
    u16 limit;
    u32 base;
} __attribute__((packed));

struct tss_entry {
    u16 previous_task, reserved0;
    u32 esp0;
    u16 ss0, reserved1;
    u32 esp1;
    u16 ss1, reserved2;
    u32 esp2;
    u16 ss2, reserved3;
    u32 cr3, eip, eflags;
    u32 eax, ecx, edx, ebx, esp, ebp, esi, edi;
    u16 es, reserved4;
    u16 cs, reserved5;
    u16 ss, reserved6;
    u16 ds, reserved7;
    u16 fs, reserved8;
    u16 gs, reserved9;
    u16 ldt, reserved10;
    u16 trap;
    u16 iomap_base;
} __attribute__((packed));

_Static_assert(sizeof(struct tss_entry) == 104u,
               "32-bit TSS must be exactly 104 bytes");

static struct gdt_entry gdt[6];
static struct gdt_pointer gdt_ptr;
static struct tss_entry tss;
static u8 privilege_stack[8192] __attribute__((aligned(16)));

extern void gdt_flush(u32 pointer_address);
extern void gdt_load_task_register(u16 selector);

static void gdt_set_gate(u32 index, u32 base, u32 limit,
                         u8 access, u8 granularity)
{
    gdt[index].base_low = (u16)(base & 0xFFFFu);
    gdt[index].base_middle = (u8)((base >> 16) & 0xFFu);
    gdt[index].base_high = (u8)((base >> 24) & 0xFFu);
    gdt[index].limit_low = (u16)(limit & 0xFFFFu);
    gdt[index].granularity = (u8)((limit >> 16) & 0x0Fu);
    gdt[index].granularity |= (u8)(granularity & 0xF0u);
    gdt[index].access = access;
}

void gdt_init(void)
{
    u32 index;

    for (index = 0u; index < (u32)sizeof(tss); ++index) {
        ((u8 *)&tss)[index] = 0u;
    }

    tss.ss0 = GDT_KERNEL_DATA_SELECTOR;
    tss.esp0 = ((u32)&privilege_stack[sizeof(privilege_stack)]) & 0xFFFFFFF0u;
    /* No I/O bitmap: the offset lies just beyond the TSS descriptor limit. */
    tss.iomap_base = (u16)sizeof(tss);

    gdt_ptr.limit = (u16)(sizeof(gdt) - 1u);
    gdt_ptr.base = (u32)&gdt[0];

    gdt_set_gate(0u, 0u, 0u, 0u, 0u);
    gdt_set_gate(1u, 0u, 0xFFFFFFFFu, 0x9Au, 0xCFu);
    gdt_set_gate(2u, 0u, 0xFFFFFFFFu, 0x92u, 0xCFu);
    gdt_set_gate(3u, 0u, 0xFFFFFFFFu, 0xFAu, 0xCFu);
    gdt_set_gate(4u, 0u, 0xFFFFFFFFu, 0xF2u, 0xCFu);
    gdt_set_gate(5u, (u32)&tss, (u32)sizeof(tss) - 1u, 0x89u, 0x00u);

    gdt_flush((u32)&gdt_ptr);
    gdt_load_task_register(GDT_TSS_SELECTOR);
}

void gdt_set_kernel_stack(u32 stack_top)
{
    if (stack_top != 0u) {
        tss.esp0 = stack_top;
    }
}

void gdt_reset_kernel_stack(void)
{
    tss.esp0 = ((u32)&privilege_stack[sizeof(privilege_stack)]) &
               0xFFFFFFF0u;
}

u32 gdt_get_kernel_stack(void)
{
    return tss.esp0;
}

unsigned int gdt_self_test_status(void)
{
    u16 task_register;
    unsigned int failures = 0u;
    __asm__ volatile ("str %0" : "=r"(task_register));

    if (task_register != GDT_TSS_SELECTOR) failures |= 1u;
    if (gdt_ptr.limit != (u16)(sizeof(gdt) - 1u)) failures |= 2u;
    /* The CPU sets the accessed bit when a segment selector is loaded. */
    if ((gdt[1].access & 0xFEu) != 0x9Au) failures |= 4u;
    if ((gdt[2].access & 0xFEu) != 0x92u) failures |= 8u;
    if (gdt[3].access != 0xFAu) failures |= 16u;
    if (gdt[4].access != 0xF2u) failures |= 32u;
    /* LTR changes an available TSS descriptor (0x89) to busy (0x8B). */
    if (gdt[5].access != 0x8Bu) failures |= 64u;
    if (tss.ss0 != GDT_KERNEL_DATA_SELECTOR) failures |= 128u;
    if (tss.esp0 == 0u) failures |= 256u;
    if (tss.iomap_base != (u16)sizeof(tss)) failures |= 512u;

    return failures;
}

int gdt_self_test(void)
{
    return gdt_self_test_status() == 0u;
}
