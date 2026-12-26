#ifndef BRIGHTOS_DMA_H
#define BRIGHTOS_DMA_H

typedef unsigned int dma_u32;

typedef struct dma_buffer {
    void *virtual_address;
    dma_u32 physical_address;
    dma_u32 size;
    dma_u32 frame_count;
} dma_buffer_t;

/* Identity-mapped, physically contiguous DMA memory below 2^address_bits. */
int dma_alloc(dma_buffer_t *buffer, dma_u32 size,
              dma_u32 alignment, dma_u32 address_bits);
void dma_free(dma_buffer_t *buffer);
int dma_self_test(void);

#endif
