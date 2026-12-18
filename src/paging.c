/*
 * BrightOS early paging setup.
 *
 * Uses 4 MiB supervisor-only identity mappings (PSE) for the 4 GiB
 * physical address space. This enables address translation but does not
 * yet provide per-process isolation, user pages, or fine-grained access
 * permissions. Later milestones will replace this with 4 KiB page tables.
 */

#include "paging.h"
#include "pmm.h"

typedef unsigned int u32;

#define PAGE_DIRECTORY_ENTRIES 1024u
#define CR0_PAGING_BIT 0x80000000u
#define CR4_PSE_BIT 0x00000010u
#define CPUID_ID_BIT 0x00200000u
#define CPUID_FEATURE_PSE 0x00000008u
#define PAGE_PRESENT 0x001u
#define PAGE_WRITABLE 0x002u
#define PAGE_SIZE_4M 0x080u

static u32 page_directory[PAGE_DIRECTORY_ENTRIES]
    __attribute__((aligned(4096)));

static int cpu_has_pse(void)
{
    u32 original_flags;
    u32 modified_flags;
    u32 observed_flags;
    u32 eax = 1u;
    u32 ebx;
    u32 ecx;
    u32 edx;

    __asm__ volatile ("pushfl; popl %0" : "=r"(original_flags));
    modified_flags = original_flags ^ CPUID_ID_BIT;
    __asm__ volatile ("pushl %0; popfl" : : "r"(modified_flags) : "cc");
    __asm__ volatile ("pushfl; popl %0" : "=r"(observed_flags));
    __asm__ volatile ("pushl %0; popfl" : : "r"(original_flags) : "cc");

    if (((observed_flags ^ original_flags) & CPUID_ID_BIT) == 0u) {
        return 0;
    }

    __asm__ volatile ("cpuid"
                      : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    (void)ebx;
    (void)ecx;
    return (edx & CPUID_FEATURE_PSE) != 0u;
}

int paging_init(void)
{
    u32 index;
    u32 cr0;

    if (!cpu_has_pse()) {
        return 0;
    }

    for (index = 0u; index < PAGE_DIRECTORY_ENTRIES; ++index) {
        page_directory[index] =
            (index << 22) | PAGE_PRESENT | PAGE_WRITABLE | PAGE_SIZE_4M;
    }

    __asm__ volatile ("mov %0, %%cr3" : : "r"((u32)&page_directory[0]) : "memory");
    __asm__ volatile ("mov %%cr4, %%eax; or %0, %%eax; mov %%eax, %%cr4"
                      : : "i"(CR4_PSE_BIT) : "eax", "memory");
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= CR0_PAGING_BIT;
    __asm__ volatile ("mov %0, %%cr0" : : "r"(cr0) : "memory");

    return paging_is_enabled();
}

int paging_is_enabled(void)
{
    u32 cr0;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    return (cr0 & CR0_PAGING_BIT) != 0u;
}

int paging_self_test(void)
{
    volatile u32 identity_marker = 0xB17E2026u;
    u32 physical_frame;
    volatile u32 *mapped_frame;
    int valid;

    if (!paging_is_enabled() || identity_marker != 0xB17E2026u) {
        return 0;
    }

    physical_frame = pmm_alloc_frame();
    if (physical_frame == 0u) {
        return 0;
    }

    mapped_frame = (volatile u32 *)physical_frame;
    *mapped_frame = 0x50414745u;
    valid = *mapped_frame == 0x50414745u;

    if (!pmm_free_frame(physical_frame)) {
        valid = 0;
    }

    return valid;
}
