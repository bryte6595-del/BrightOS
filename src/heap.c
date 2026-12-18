/*
 * BrightOS early kernel heap.
 *
 * This first heap is a bounded 64 KiB arena in kernel BSS. It provides
 * aligned first-fit allocation and adjacent-block coalescing. A later
 * paging milestone will replace the fixed arena with page-backed growth.
 */

#include "heap.h"

typedef unsigned char u8;
typedef unsigned int u32;

#define KHEAP_BYTES 65536u
#define KHEAP_MAGIC 0xB17E0B10u
#define KHEAP_ALIGNMENT 8u

struct heap_block {
    u32 size;
    u32 magic;
    u32 is_free;
    struct heap_block *next;
};

static u8 heap_storage[KHEAP_BYTES] __attribute__((aligned(16)));
static struct heap_block *heap_first;
static int heap_ready;

static u32 align_size(u32 size)
{
    if (size > 0xFFFFFFF8u) {
        return 0u;
    }
    return (size + (KHEAP_ALIGNMENT - 1u)) &
           ~(KHEAP_ALIGNMENT - 1u);
}

void kheap_init(void)
{
    heap_first = (struct heap_block *)heap_storage;
    heap_first->size = KHEAP_BYTES - (u32)sizeof(struct heap_block);
    heap_first->magic = KHEAP_MAGIC;
    heap_first->is_free = 1u;
    heap_first->next = (struct heap_block *)0;
    heap_ready = 1;
}

void *kmalloc(heap_u32 requested_size)
{
    struct heap_block *block;
    u32 size = align_size(requested_size);

    if (!heap_ready || size == 0u) {
        return (void *)0;
    }

    block = heap_first;
    while (block != (struct heap_block *)0) {
        if (block->magic != KHEAP_MAGIC) {
            return (void *)0;
        }

        if (block->is_free != 0u && block->size >= size) {
            u32 remainder = block->size - size;

            if (remainder >=
                ((u32)sizeof(struct heap_block) + KHEAP_ALIGNMENT)) {
                struct heap_block *split =
                    (struct heap_block *)((u8 *)(block + 1) + size);

                split->size = remainder - (u32)sizeof(struct heap_block);
                split->magic = KHEAP_MAGIC;
                split->is_free = 1u;
                split->next = block->next;

                block->size = size;
                block->next = split;
            }

            block->is_free = 0u;
            return (void *)(block + 1);
        }

        block = block->next;
    }

    return (void *)0;
}

int kfree(void *pointer)
{
    struct heap_block *block;
    struct heap_block *previous = (struct heap_block *)0;
    u32 address = (u32)pointer;
    u32 start = (u32)&heap_storage[0];
    u32 end = start + KHEAP_BYTES;

    if (!heap_ready || pointer == (void *)0 ||
        address < start + (u32)sizeof(struct heap_block) ||
        address >= end ||
        (address & (KHEAP_ALIGNMENT - 1u)) != 0u) {
        return 0;
    }

    block = heap_first;
    while (block != (struct heap_block *)0) {
        if (block->magic != KHEAP_MAGIC) {
            return 0;
        }

        if ((void *)(block + 1) == pointer) {
            if (block->is_free != 0u) {
                return 0;
            }

            block->is_free = 1u;

            if (block->next != (struct heap_block *)0 &&
                block->next->magic == KHEAP_MAGIC &&
                block->next->is_free != 0u) {
                block->size += (u32)sizeof(struct heap_block) +
                               block->next->size;
                block->next = block->next->next;
            }

            if (previous != (struct heap_block *)0 &&
                previous->is_free != 0u) {
                previous->size += (u32)sizeof(struct heap_block) +
                                  block->size;
                previous->next = block->next;
            }

            return 1;
        }

        previous = block;
        block = block->next;
    }

    return 0;
}

heap_u32 kheap_free_bytes(void)
{
    struct heap_block *block = heap_first;
    u32 total = 0u;

    if (!heap_ready) {
        return 0u;
    }

    while (block != (struct heap_block *)0) {
        if (block->magic != KHEAP_MAGIC) {
            return 0u;
        }
        if (block->is_free != 0u) {
            total += block->size;
        }
        block = block->next;
    }

    return total;
}

heap_u32 kheap_total_bytes(void)
{
    return KHEAP_BYTES - (u32)sizeof(struct heap_block);
}

int kheap_self_test(void)
{
    u32 before;
    u8 *first;
    u8 *second;
    u8 *third;
    int valid;

    if (!heap_ready) {
        return 0;
    }

    before = kheap_free_bytes();
    first = (u8 *)kmalloc(37u);
    second = (u8 *)kmalloc(129u);
    third = (u8 *)kmalloc(511u);

    valid = first != (u8 *)0 && second != (u8 *)0 &&
            third != (u8 *)0;

    if (valid) {
        first[0] = 0xA5u;
        second[128] = 0x5Au;
        third[510] = 0x3Cu;
        valid = first[0] == 0xA5u &&
                second[128] == 0x5Au &&
                third[510] == 0x3Cu;
    }

    if (second != (u8 *)0) {
        valid = kfree(second) && valid;
    }
    if (first != (u8 *)0) {
        valid = kfree(first) && valid;
    }
    if (third != (u8 *)0) {
        valid = kfree(third) && valid;
        valid = !kfree(third) && valid;
    }

    valid = !kfree((void *)0x1234u) && valid;
    return valid && kheap_free_bytes() == before;
}
