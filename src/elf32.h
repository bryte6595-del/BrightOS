#ifndef BRIGHTOS_ELF32_H
#define BRIGHTOS_ELF32_H
typedef unsigned int elf32_u32;
typedef struct elf32_info {
    elf32_u32 entry;
    elf32_u32 program_header_count;
    elf32_u32 load_segment_count;
} elf32_info_t;
/* Static little-endian i386 ET_EXEC validator; no allocation or execution. */
int elf32_validate(const void *image, elf32_u32 size, elf32_info_t *info);
int elf32_self_test(void);
#endif
