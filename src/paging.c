/*
 * BrightOS 4 KiB paging foundation.
 *
 * Every 4 MiB region has a real page table. Identity mappings are supervisor
 * only; PDEs permit user access only so individual PTEs can grant it later.
 * Kernel text/rodata are read-only, and CR0.WP enforces that for ring 0 too.
 */
#include "paging.h"
#include "pmm.h"

typedef unsigned int u32;
typedef unsigned char u8;

#define PAGE_DIRECTORY_ENTRIES 1024u
#define PAGE_TABLE_ENTRIES 1024u
#define PAGE_SIZE 4096u
#define PAGE_MASK 0xFFFFF000u
#define PAGE_PRESENT 0x001u
#define PAGE_WRITABLE 0x002u
#define PAGE_USER 0x004u
/* Reserve the upper 1 GiB for future per-process user mappings. */
#define USER_VIRTUAL_BASE 0xC0000000u
#define CR0_PAGING_BIT 0x80000000u
#define CR0_WRITE_PROTECT_BIT 0x00010000u

static u32 page_directory[PAGE_DIRECTORY_ENTRIES]
    __attribute__((aligned(4096)));
static u32 page_tables[PAGE_DIRECTORY_ENTRIES][PAGE_TABLE_ENTRIES]
    __attribute__((aligned(4096)));

extern u8 __kernel_start;
extern u8 __kernel_readonly_end;

static void invalidate_page(u32 address)
{
    __asm__ volatile ("invlpg (%0)" : : "r"(address) : "memory");
}

static u32 *page_entry(u32 virtual_address)
{
    u32 directory_index = virtual_address >> 22;
    u32 table_index = (virtual_address >> 12) & 0x3FFu;
    return &page_tables[directory_index][table_index];
}

int paging_init(void)
{
    u32 directory_index;
    u32 table_index;
    u32 readonly_start;
    u32 readonly_end;
    u32 address;
    u32 cr0;

    for (directory_index = 0u;
         directory_index < PAGE_DIRECTORY_ENTRIES;
         ++directory_index) {
        page_directory[directory_index] =
            ((u32)&page_tables[directory_index][0]) |
            PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER;

        for (table_index = 0u;
             table_index < PAGE_TABLE_ENTRIES;
             ++table_index) {
            address = (directory_index << 22) | (table_index << 12);
            page_tables[directory_index][table_index] =
                address | PAGE_PRESENT | PAGE_WRITABLE;
        }
    }

    /* A null-pointer dereference must not silently access physical page zero. */
    page_tables[0][0] = 0u;

    readonly_start = (u32)&__kernel_start & PAGE_MASK;
    readonly_end = ((u32)&__kernel_readonly_end + PAGE_SIZE - 1u) & PAGE_MASK;
    for (address = readonly_start; address < readonly_end; address += PAGE_SIZE) {
        *page_entry(address) &= ~PAGE_WRITABLE;
    }

    __asm__ volatile ("mov %0, %%cr3"
                      : : "r"((u32)&page_directory[0]) : "memory");
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= CR0_PAGING_BIT | CR0_WRITE_PROTECT_BIT;
    __asm__ volatile ("mov %0, %%cr0" : : "r"(cr0) : "memory");

    return paging_is_enabled();
}

int paging_is_enabled(void)
{
    u32 cr0;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    return (cr0 & CR0_PAGING_BIT) != 0u;
}

int paging_query(u32 virtual_address, u32 *physical_address, u32 *flags)
{
    u32 entry;

    if (!paging_is_enabled()) {
        return 0;
    }

    entry = *page_entry(virtual_address);
    if ((entry & PAGE_PRESENT) == 0u) {
        return 0;
    }

    if (physical_address != (u32 *)0) {
        *physical_address = (entry & PAGE_MASK) |
                            (virtual_address & (PAGE_SIZE - 1u));
    }
    if (flags != (u32 *)0) {
        *flags = entry & 0xFFFu;
    }
    return 1;
}

int paging_map_page(u32 virtual_address, u32 physical_address, u32 flags)
{
    u32 directory_index;
    u32 *entry;

    if ((virtual_address & (PAGE_SIZE - 1u)) != 0u ||
        (physical_address & (PAGE_SIZE - 1u)) != 0u) {
        return 0;
    }

    /*
     * Never allow a user PTE to expose the low identity-mapped kernel/physical
     * region. User mappings are restricted to the reserved upper 1 GiB.
     * This is a guardrail, not process isolation: the active page directory
     * is still global until address-space switching is implemented.
     */
    if ((flags & PAGE_USER) != 0u &&
        virtual_address < USER_VIRTUAL_BASE) {
        return 0;
    }

    directory_index = virtual_address >> 22;
    if ((page_directory[directory_index] & PAGE_PRESENT) == 0u) {
        return 0;
    }

    entry = page_entry(virtual_address);
    *entry = (physical_address & PAGE_MASK) | PAGE_PRESENT |
             (flags & (PAGE_WRITABLE | PAGE_USER));
    invalidate_page(virtual_address);
    return 1;
}

int paging_unmap_page(u32 virtual_address)
{
    u32 *entry;

    if ((virtual_address & (PAGE_SIZE - 1u)) != 0u) {
        return 0;
    }

    entry = page_entry(virtual_address);
    *entry = 0u;
    invalidate_page(virtual_address);
    return 1;
}

int paging_self_test(void)
{
    u32 code_physical;
    u32 code_flags;
    u32 data_physical;
    u32 data_flags;
    u32 frame;
    u32 mapped_physical;
    u32 mapped_flags;
    u32 cr0;
    volatile u32 *mapped_frame;
    const u32 probe_virtual = 0xFFFFF000u;
    int valid;

    if (!paging_is_enabled() ||
        paging_query(0u, (u32 *)0, (u32 *)0)) {
        return 0;
    }

    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    if ((cr0 & CR0_WRITE_PROTECT_BIT) == 0u ||
        !paging_query((u32)&paging_init, &code_physical, &code_flags) ||
        code_physical != (u32)&paging_init ||
        (code_flags & (PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER)) != PAGE_PRESENT) {
        return 0;
    }

    if (!paging_query((u32)&page_directory[0], &data_physical, &data_flags) ||
        data_physical != (u32)&page_directory[0] ||
        (data_flags & (PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER)) !=
            (PAGE_PRESENT | PAGE_WRITABLE)) {
        return 0;
    }

    frame = pmm_alloc_frame();
    if (frame == 0u ||
        !paging_query(frame, &mapped_physical, &mapped_flags) ||
        mapped_physical != frame ||
        (mapped_flags & (PAGE_PRESENT | PAGE_USER)) != PAGE_PRESENT) {
        if (frame != 0u) {
            (void)pmm_free_frame(frame);
        }
        return 0;
    }

    mapped_frame = (volatile u32 *)frame;
    *mapped_frame = 0x50414745u;
    valid = *mapped_frame == 0x50414745u;

    /*
     * Reject user access to the low identity map, where kernel and physical
     * memory currently live. Then exercise an upper-range user PTE without
     * entering Ring 3 yet.
     */
    if (paging_map_page((u32)&page_directory[0], frame, PAGE_USER)) {
        valid = 0;
    }

    if (!paging_map_page(probe_virtual, frame, PAGE_USER) ||
        !paging_query(probe_virtual, &mapped_physical, &mapped_flags) ||
        mapped_physical != frame ||
        (mapped_flags & (PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER)) !=
            (PAGE_PRESENT | PAGE_USER)) {
        valid = 0;
    }

    if (!paging_unmap_page(probe_virtual) ||
        paging_query(probe_virtual, (u32 *)0, (u32 *)0)) {
        valid = 0;
    }

    /* Restore the original supervisor identity mapping at the probe address. */
    if (!paging_map_page(probe_virtual, probe_virtual, PAGE_WRITABLE)) {
        valid = 0;
    }

    if (!pmm_free_frame(frame)) {
        valid = 0;
    }

    return valid;
}
