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

#define PAGING_SPACE_MAX 4u
#define USER_DIRECTORY_FIRST (USER_VIRTUAL_BASE >> 22)

struct paging_space {
    u32 directory_frame;
    u32 private_tables[PAGE_DIRECTORY_ENTRIES - USER_DIRECTORY_FIRST];
    u32 references;
    u32 used;
};

static u32 paging_irq_save(void)
{
    u32 flags;
    __asm__ volatile ("pushfl; popl %0; cli"
                      : "=r"(flags) : : "memory");
    return flags;
}

static void paging_irq_restore(u32 flags)
{
    if ((flags & 0x200u) != 0u) {
        __asm__ volatile ("sti" : : : "memory");
    }
}

static struct paging_space spaces[PAGING_SPACE_MAX];
static u32 active_space = 0xFFFFFFFFu;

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

static void copy_page_table(u32 *destination, const u32 *source)
{
    u32 index;
    for (index = 0u; index < PAGE_TABLE_ENTRIES; ++index) {
        destination[index] = source[index];
    }
}

int paging_space_create(void)
{
    u32 slot;
    u32 index;

    if (!paging_is_enabled() || active_space != 0xFFFFFFFFu) {
        return -1;
    }

    for (slot = 0u; slot < PAGING_SPACE_MAX; ++slot) {
        if (spaces[slot].used == 0u) {
            u32 frame = pmm_alloc_frame();
            u32 *directory;
            if (frame == 0u) {
                return -1;
            }

            directory = (u32 *)frame;
            for (index = 0u; index < PAGE_DIRECTORY_ENTRIES; ++index) {
                directory[index] = page_directory[index];
            }
            spaces[slot].directory_frame = frame;
            spaces[slot].references = 0u;
            for (index = 0u;
                 index < PAGE_DIRECTORY_ENTRIES - USER_DIRECTORY_FIRST;
                 ++index) {
                spaces[slot].private_tables[index] = 0u;
            }
            spaces[slot].used = 1u;
            return (int)slot;
        }
    }

    return -1;
}

int paging_space_retain(int space_id)
{
    u32 interrupt_flags = paging_irq_save();

    if (space_id < 0 || (u32)space_id >= PAGING_SPACE_MAX ||
        spaces[(u32)space_id].used == 0u ||
        spaces[(u32)space_id].references == 0xFFFFFFFFu) {
        paging_irq_restore(interrupt_flags);
        return 0;
    }

    ++spaces[(u32)space_id].references;
    paging_irq_restore(interrupt_flags);
    return 1;
}

int paging_space_release(int space_id)
{
    u32 interrupt_flags = paging_irq_save();

    if (space_id < 0 || (u32)space_id >= PAGING_SPACE_MAX ||
        spaces[(u32)space_id].used == 0u ||
        spaces[(u32)space_id].references == 0u) {
        paging_irq_restore(interrupt_flags);
        return 0;
    }

    --spaces[(u32)space_id].references;
    paging_irq_restore(interrupt_flags);
    return 1;
}

int paging_space_destroy(int space_id)
{
    u32 index;
    u32 interrupt_flags = paging_irq_save();
    struct paging_space *space;

    if (space_id < 0 || (u32)space_id >= PAGING_SPACE_MAX ||
        active_space == (u32)space_id || spaces[(u32)space_id].used == 0u ||
        spaces[(u32)space_id].references != 0u) {
        paging_irq_restore(interrupt_flags);
        return 0;
    }

    space = &spaces[(u32)space_id];
    for (index = 0u;
         index < PAGE_DIRECTORY_ENTRIES - USER_DIRECTORY_FIRST;
         ++index) {
        if (space->private_tables[index] != 0u) {
            if (!pmm_free_frame(space->private_tables[index])) {
                paging_irq_restore(interrupt_flags);
                return 0;
            }
            space->private_tables[index] = 0u;
        }
    }

    if (!pmm_free_frame(space->directory_frame)) {
        paging_irq_restore(interrupt_flags);
        return 0;
    }
    space->directory_frame = 0u;
    space->references = 0u;
    space->used = 0u;
    paging_irq_restore(interrupt_flags);
    return 1;
}

int paging_space_activate(int space_id)
{
    u32 cr3;
    if (space_id < 0 || (u32)space_id >= PAGING_SPACE_MAX ||
        spaces[(u32)space_id].used == 0u) {
        return 0;
    }

    cr3 = spaces[(u32)space_id].directory_frame;
    __asm__ volatile ("mov %0, %%cr3" : : "r"(cr3) : "memory");
    active_space = (u32)space_id;
    return 1;
}

void paging_space_activate_kernel(void)
{
    u32 cr3 = (u32)&page_directory[0];
    __asm__ volatile ("mov %0, %%cr3" : : "r"(cr3) : "memory");
    active_space = 0xFFFFFFFFu;
}

int paging_space_map_page(int space_id, u32 virtual_address,
                          u32 physical_address, u32 flags)
{
    struct paging_space *space;
    u32 *directory;
    u32 directory_index;
    u32 table_slot;
    u32 table_frame;
    u32 *table;

    if (space_id < 0 || (u32)space_id >= PAGING_SPACE_MAX ||
        spaces[(u32)space_id].used == 0u ||
        virtual_address < USER_VIRTUAL_BASE ||
        (virtual_address & (PAGE_SIZE - 1u)) != 0u ||
        (physical_address & (PAGE_SIZE - 1u)) != 0u ||
        !pmm_frame_is_allocated(physical_address) ||
        (flags & PAGE_USER) == 0u) {
        return 0;
    }

    space = &spaces[(u32)space_id];
    directory = (u32 *)space->directory_frame;
    directory_index = virtual_address >> 22;
    table_slot = directory_index - USER_DIRECTORY_FIRST;
    table_frame = space->private_tables[table_slot];

    if (table_frame == 0u) {
        u32 source_frame = directory[directory_index] & PAGE_MASK;
        table_frame = pmm_alloc_frame();
        if (table_frame == 0u) {
            return 0;
        }
        table = (u32 *)table_frame;
        copy_page_table(table, (const u32 *)source_frame);
        space->private_tables[table_slot] = table_frame;
        directory[directory_index] = table_frame |
                                     PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER;
    }

    table = (u32 *)table_frame;
    /*
     * Mapping an occupied virtual page must be explicit. Silently replacing
     * its frame can orphan caller-owned memory and hide loader mistakes.
     */
    if ((table[(virtual_address >> 12) & 0x3FFu] &
         (PAGE_PRESENT | PAGE_USER)) == (PAGE_PRESENT | PAGE_USER)) {
        return 0;
    }

    table[(virtual_address >> 12) & 0x3FFu] =
        (physical_address & PAGE_MASK) | PAGE_PRESENT |
        (flags & (PAGE_WRITABLE | PAGE_USER));

    if (active_space == (u32)space_id) {
        invalidate_page(virtual_address);
    }
    return 1;
}

int paging_space_unmap_page(int space_id, u32 virtual_address)
{
    struct paging_space *space;
    u32 directory_index;
    u32 table_slot;
    u32 table_frame;
    u32 *table;

    if (space_id < 0 || (u32)space_id >= PAGING_SPACE_MAX ||
        spaces[(u32)space_id].used == 0u ||
        virtual_address < USER_VIRTUAL_BASE ||
        (virtual_address & (PAGE_SIZE - 1u)) != 0u) {
        return 0;
    }

    space = &spaces[(u32)space_id];
    directory_index = virtual_address >> 22;
    table_slot = directory_index - USER_DIRECTORY_FIRST;
    table_frame = space->private_tables[table_slot];
    if (table_frame == 0u) {
        return 0;
    }

    table = (u32 *)table_frame;
    if ((table[(virtual_address >> 12) & 0x3FFu] &
         (PAGE_PRESENT | PAGE_USER)) != (PAGE_PRESENT | PAGE_USER)) {
        return 0;
    }
    table[(virtual_address >> 12) & 0x3FFu] = 0u;
    if (active_space == (u32)space_id) {
        invalidate_page(virtual_address);
    }
    return 1;
}

int paging_space_query(int space_id, u32 virtual_address,
                       u32 *physical_address, u32 *flags)
{
    u32 *directory;
    u32 directory_index;
    u32 table_frame;
    u32 entry;

    if (space_id < 0 || (u32)space_id >= PAGING_SPACE_MAX ||
        spaces[(u32)space_id].used == 0u) {
        return 0;
    }

    directory = (u32 *)spaces[(u32)space_id].directory_frame;
    directory_index = virtual_address >> 22;
    if ((directory[directory_index] & PAGE_PRESENT) == 0u) {
        return 0;
    }

    table_frame = directory[directory_index] & PAGE_MASK;
    entry = ((u32 *)table_frame)[(virtual_address >> 12) & 0x3FFu];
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

int paging_map_mmio(u32 physical_address, u32 size)
{
    u32 start;
    u32 end;
    u32 address;

    if (!paging_is_enabled() || size == 0u ||
        physical_address < 0x10000000u ||
        size > 0xFFFFFFFFu - physical_address) return 0;

    start = physical_address & PAGE_MASK;
    end = (physical_address + size + PAGE_SIZE - 1u) & PAGE_MASK;
    if (end <= start) return 0;

    __asm__ volatile ("wbinvd" : : : "memory");
    for (address = start; address < end; address += PAGE_SIZE) {
        u32 *entry = page_entry(address);
        *entry = address | PAGE_PRESENT | PAGE_WRITABLE | 0x008u | 0x010u;
        invalidate_page(address);
    }
    __asm__ volatile ("wbinvd" : : : "memory");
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

    /*
     * Create two independent upper-half address spaces. Their supervisor
     * identity mappings are shared, but the user page table is private.
     */
    {
        int first_space = paging_space_create();
        int second_space = paging_space_create();
        u32 first_physical = 0u;
        u32 first_flags = 0u;
        u32 second_physical = 0u;
        u32 second_flags = 0u;
        volatile u32 *user_probe = (volatile u32 *)USER_VIRTUAL_BASE;

        if (first_space < 0 || second_space < 0) {
            valid = 0;
        } else {
            if (paging_space_map_page(first_space, USER_VIRTUAL_BASE + 4096u,
                                      0u, PAGE_USER) ||
                !paging_space_map_page(first_space, USER_VIRTUAL_BASE,
                                       frame, PAGE_USER | PAGE_WRITABLE) ||
                paging_space_map_page(first_space, USER_VIRTUAL_BASE,
                                      frame, PAGE_USER) ||
                !paging_space_query(first_space, USER_VIRTUAL_BASE,
                                    &first_physical, &first_flags) ||
                first_physical != frame ||
                (first_flags & (PAGE_PRESENT | PAGE_USER | PAGE_WRITABLE)) !=
                    (PAGE_PRESENT | PAGE_USER | PAGE_WRITABLE)) {
                valid = 0;
            }

            if (!paging_space_query(second_space, USER_VIRTUAL_BASE,
                                    &second_physical, &second_flags) ||
                second_physical != USER_VIRTUAL_BASE ||
                (second_flags & PAGE_USER) != 0u) {
                valid = 0;
            }

            if (!paging_space_query(first_space, (u32)&page_directory[0],
                                    (u32 *)0, &first_flags) ||
                (first_flags & PAGE_USER) != 0u) {
                valid = 0;
            }

            if (!paging_space_activate(first_space)) {
                valid = 0;
            } else {
                *user_probe = 0x42524947u;
                if (*user_probe != 0x42524947u) {
                    valid = 0;
                }
            }

            if (!paging_space_unmap_page(first_space, USER_VIRTUAL_BASE) ||
                paging_space_unmap_page(first_space, USER_VIRTUAL_BASE) ||
                paging_space_query(first_space, USER_VIRTUAL_BASE,
                                   (u32 *)0, (u32 *)0)) {
                valid = 0;
            }

            paging_space_activate_kernel();
            if (!paging_space_destroy(first_space) ||
                !paging_space_destroy(second_space)) {
                valid = 0;
            }
        }
    }

    if (!pmm_free_frame(frame)) {
        valid = 0;
    }

    return valid;
}
