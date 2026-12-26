#ifndef BRIGHTOS_PMM_H
#define BRIGHTOS_PMM_H

typedef unsigned int pmm_u32;

/* Error codes returned by pmm_init(). */
#define PMM_OK                 0u
#define PMM_ERR_BAD_INFO       1u
#define PMM_ERR_NO_MMAP        2u
#define PMM_ERR_BAD_MMAP       3u
#define PMM_ERR_NO_USABLE_RAM  4u
#define PMM_ERR_NO_FREE_RAM    5u

pmm_u32 pmm_init(pmm_u32 multiboot_info_address);
pmm_u32 pmm_last_error(void);
pmm_u32 pmm_total_frames(void);
pmm_u32 pmm_free_frames(void);
pmm_u32 pmm_alloc_frame(void);
pmm_u32 pmm_alloc_contiguous(pmm_u32 frame_count,
                             pmm_u32 alignment_frames,
                             pmm_u32 max_frame_exclusive);
int pmm_frame_is_allocated(pmm_u32 physical_address);
int pmm_free_frame(pmm_u32 physical_address);
int pmm_self_test(void);

#endif
