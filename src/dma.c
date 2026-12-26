/*
 * BrightOS early DMA allocator.
 * Current x86 paging is identity mapped and the PMM tracks physical frames
 * below 4 GiB. This layer makes those constraints explicit for bus drivers.
 */
#include "dma.h"
#include "pmm.h"

typedef unsigned char u8;

#define DMA_PAGE_SIZE 4096u

static int is_power_of_two(dma_u32 value)
{
    return value != 0u && (value & (value - 1u)) == 0u;
}

int dma_alloc(dma_buffer_t *buffer, dma_u32 size,
              dma_u32 alignment, dma_u32 address_bits)
{
    dma_u32 frames;
    dma_u32 alignment_frames;
    dma_u32 max_frame_exclusive;
    dma_u32 physical;
    dma_u32 i;
    u8 *memory;

    if (buffer == (dma_buffer_t *)0 || size == 0u ||
        address_bits < 12u || address_bits > 32u) return 0;
    if (alignment < DMA_PAGE_SIZE) alignment = DMA_PAGE_SIZE;
    if (!is_power_of_two(alignment)) return 0;
    if (size > 0xFFFFFFFFu - (DMA_PAGE_SIZE - 1u)) return 0;

    frames = (size + DMA_PAGE_SIZE - 1u) / DMA_PAGE_SIZE;
    alignment_frames = alignment / DMA_PAGE_SIZE;
    if (alignment_frames == 0u) alignment_frames = 1u;
    max_frame_exclusive = 1u << (address_bits - 12u);

    physical = pmm_alloc_contiguous(frames, alignment_frames,
                                    max_frame_exclusive);
    if (physical == 0u) return 0;

    buffer->virtual_address = (void *)physical;
    buffer->physical_address = physical;
    buffer->size = frames * DMA_PAGE_SIZE;
    buffer->frame_count = frames;
    memory = (u8 *)buffer->virtual_address;
    for (i = 0u; i < buffer->size; ++i) memory[i] = 0u;
    __asm__ volatile ("" : : : "memory");
    return 1;
}

void dma_free(dma_buffer_t *buffer)
{
    dma_u32 index;
    if (buffer == (dma_buffer_t *)0 ||
        buffer->physical_address == 0u ||
        buffer->frame_count == 0u) return;
    __asm__ volatile ("" : : : "memory");
    for (index = 0u; index < buffer->frame_count; ++index) {
        (void)pmm_free_frame(buffer->physical_address +
                             index * DMA_PAGE_SIZE);
    }
    buffer->virtual_address = (void *)0;
    buffer->physical_address = 0u;
    buffer->size = 0u;
    buffer->frame_count = 0u;
}

int dma_self_test(void)
{
    dma_buffer_t buffer;
    dma_u32 i;
    u8 *bytes;
    buffer.virtual_address = (void *)0;
    buffer.physical_address = 0u;
    buffer.size = 0u;
    buffer.frame_count = 0u;
    if (!dma_alloc(&buffer, 5000u, 8192u, 32u)) return 0;
    if ((buffer.physical_address & 8191u) != 0u ||
        buffer.size < 5000u || buffer.frame_count != 2u) {
        dma_free(&buffer);
        return 0;
    }
    bytes = (u8 *)buffer.virtual_address;
    for (i = 0u; i < 5000u; ++i) {
        if (bytes[i] != 0u) {
            dma_free(&buffer);
            return 0;
        }
    }
    dma_free(&buffer);
    return buffer.physical_address == 0u &&
           buffer.frame_count == 0u;
}
