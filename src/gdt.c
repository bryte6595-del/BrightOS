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

static struct gdt_entry gdt[3];
static struct gdt_pointer gdt_ptr;

extern void gdt_flush(u32 pointer_address);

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
    gdt_ptr.limit = (u16)(sizeof(gdt) - 1u);
    gdt_ptr.base = (u32)&gdt[0];

    gdt_set_gate(0u, 0u, 0u, 0u, 0u);
    gdt_set_gate(1u, 0u, 0xFFFFFFFFu, 0x9Au, 0xCFu);
    gdt_set_gate(2u, 0u, 0xFFFFFFFFu, 0x92u, 0xCFu);

    gdt_flush((u32)&gdt_ptr);
}
