#ifndef BRIGHTOS_ELFLOAD_H
#define BRIGHTOS_ELFLOAD_H

typedef unsigned int elfload_u32;

#define ELFLOAD_MAX_PAGES 256u

typedef struct elfload_page {
    elfload_u32 virtual_address;
    elfload_u32 physical_address;
} elfload_page_t;

typedef struct elfload_image {
    elfload_u32 entry;
    elfload_u32 page_count;
    elfload_page_t pages[ELFLOAD_MAX_PAGES];
} elfload_image_t;

/* Maps a validated static ELF32 image into a caller-owned address space. */
int elfload_load(int space_id, const void *image, elfload_u32 size,
                 elfload_image_t *loaded);
int elfload_unload(int space_id, elfload_image_t *loaded);
int elfload_self_test(void);

#endif
