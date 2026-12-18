#ifndef BRIGHTOS_HEAP_H
#define BRIGHTOS_HEAP_H

typedef unsigned int heap_u32;

void kheap_init(void);
void *kmalloc(heap_u32 size);
int kfree(void *pointer);
heap_u32 kheap_free_bytes(void);
heap_u32 kheap_total_bytes(void);
int kheap_self_test(void);

#endif
