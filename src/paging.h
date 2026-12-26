#ifndef BRIGHTOS_PAGING_H
#define BRIGHTOS_PAGING_H

typedef unsigned int paging_u32;

#define PAGING_FLAG_PRESENT  0x001u
#define PAGING_FLAG_WRITABLE 0x002u
#define PAGING_FLAG_USER     0x004u
#define PAGING_FLAG_WRITE_THROUGH 0x008u
#define PAGING_FLAG_CACHE_DISABLE 0x010u

int paging_init(void);
int paging_is_enabled(void);
int paging_query(paging_u32 virtual_address,
                 paging_u32 *physical_address,
                 paging_u32 *flags);
int paging_map_page(paging_u32 virtual_address,
                    paging_u32 physical_address,
                    paging_u32 flags);
int paging_unmap_page(paging_u32 virtual_address);
int paging_map_mmio(paging_u32 physical_address, paging_u32 size);

/* Per-process address spaces. Mapped frames must be allocated and remain caller-owned. */
int paging_space_create(void);
int paging_space_retain(int space_id);
int paging_space_release(int space_id);
int paging_space_destroy(int space_id);
int paging_space_activate(int space_id);
void paging_space_activate_kernel(void);
int paging_space_map_page(int space_id, paging_u32 virtual_address,
                          paging_u32 physical_address, paging_u32 flags);
int paging_space_unmap_page(int space_id, paging_u32 virtual_address);
int paging_space_query(int space_id, paging_u32 virtual_address,
                       paging_u32 *physical_address, paging_u32 *flags);

int paging_self_test(void);

#endif
