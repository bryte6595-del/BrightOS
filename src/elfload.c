#include "elfload.h"
#include "elf32.h"
#include "paging.h"
#include "pmm.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define ELF_HEADER_SIZE 52u
#define ELF_PROGRAM_HEADER_SIZE 32u
#define ELF_PROGRAM_HEADER_MAX 32u
#define ELF_PT_LOAD 1u
#define ELF_PF_WRITE 2u
#define PAGE_SIZE 4096u
#define PAGE_MASK 0xFFFFF000u
#define USER_BASE 0xC0000000u

static u16 read16(const u8 *p)
{
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}

static u32 read32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) |
           ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static void write16(u8 *p, u16 value)
{
    p[0] = (u8)value;
    p[1] = (u8)(value >> 8);
}

static void write32(u8 *p, u32 value)
{
    p[0] = (u8)value;
    p[1] = (u8)(value >> 8);
    p[2] = (u8)(value >> 16);
    p[3] = (u8)(value >> 24);
}

static int loaded_page_index(const elfload_image_t *loaded, u32 address)
{
    u32 i;
    for (i = 0u; i < loaded->page_count; ++i) {
        if (loaded->pages[i].virtual_address == address) {
            return (int)i;
        }
    }
    return -1;
}

int elfload_unload(int space_id, elfload_image_t *loaded)
{
    int success = 1;
    if (loaded == (elfload_image_t *)0) {
        return 0;
    }

    while (loaded->page_count != 0u) {
        elfload_page_t *page = &loaded->pages[loaded->page_count - 1u];
        if (!paging_space_unmap_page(space_id, page->virtual_address)) {
            success = 0;
            break;
        }
        if (!pmm_free_frame(page->physical_address)) {
            success = 0;
            break;
        }
        --loaded->page_count;
    }

    if (success) {
        loaded->entry = 0u;
    }
    return success;
}

int elfload_load(int space_id, const void *image, u32 size,
                 elfload_image_t *loaded)
{
    const u8 *bytes = (const u8 *)image;
    elf32_info_t info;
    u32 phoff;
    u32 phnum;
    u32 phindex;

    if (loaded == (elfload_image_t *)0 ||
        !elf32_validate(image, size, &info)) {
        return 0;
    }

    loaded->entry = 0u;
    loaded->page_count = 0u;
    phoff = read32(bytes + 28u);
    phnum = read16(bytes + 44u);

    for (phindex = 0u; phindex < phnum; ++phindex) {
        const u8 *ph = bytes + phoff + phindex * ELF_PROGRAM_HEADER_SIZE;
        u32 type = read32(ph);
        u32 offset = read32(ph + 4u);
        u32 virtual_address = read32(ph + 8u);
        u32 file_size = read32(ph + 16u);
        u32 memory_size = read32(ph + 20u);
        u32 flags = read32(ph + 24u);
        u32 segment_end;
        u32 page_address;
        u32 page_end;
        u32 copy_offset = 0u;

        if (type != ELF_PT_LOAD) {
            continue;
        }

        segment_end = virtual_address + memory_size;
        if (segment_end > 0xFFFFF000u + PAGE_SIZE) {
            (void)elfload_unload(space_id, loaded);
            return 0;
        }
        page_address = virtual_address & PAGE_MASK;
        page_end = (segment_end + PAGE_SIZE - 1u) & PAGE_MASK;

        while (page_address < page_end) {
            u32 frame;
            u32 map_flags = PAGING_FLAG_USER;
            u32 byte_index;

            if (loaded->page_count >= ELFLOAD_MAX_PAGES ||
                loaded_page_index(loaded, page_address) >= 0) {
                (void)elfload_unload(space_id, loaded);
                return 0;
            }

            frame = pmm_alloc_frame();
            if (frame == 0u) {
                (void)elfload_unload(space_id, loaded);
                return 0;
            }
            for (byte_index = 0u; byte_index < PAGE_SIZE; ++byte_index) {
                ((u8 *)frame)[byte_index] = 0u;
            }

            if ((flags & ELF_PF_WRITE) != 0u) {
                map_flags |= PAGING_FLAG_WRITABLE;
            }
            if (!paging_space_map_page(space_id, page_address, frame,
                                       map_flags)) {
                (void)pmm_free_frame(frame);
                (void)elfload_unload(space_id, loaded);
                return 0;
            }

            loaded->pages[loaded->page_count].virtual_address = page_address;
            loaded->pages[loaded->page_count].physical_address = frame;
            ++loaded->page_count;
            page_address += PAGE_SIZE;
        }

        while (copy_offset < file_size) {
            u32 target = virtual_address + copy_offset;
            u32 page = target & PAGE_MASK;
            u32 within_page = target & (PAGE_SIZE - 1u);
            u32 remaining = PAGE_SIZE - within_page;
            u32 chunk = file_size - copy_offset;
            int page_index = loaded_page_index(loaded, page);
            u32 physical;

            if (chunk > remaining) {
                chunk = remaining;
            }
            if (page_index < 0) {
                (void)elfload_unload(space_id, loaded);
                return 0;
            }
            physical = loaded->pages[(u32)page_index].physical_address;
            {
                u32 i;
                for (i = 0u; i < chunk; ++i) {
                    ((u8 *)(physical + within_page))[i] =
                        bytes[offset + copy_offset + i];
                }
            }
            copy_offset += chunk;
        }
    }

    loaded->entry = info.entry;
    return 1;
}

int elfload_self_test(void)
{
    u8 image[88];
    elfload_image_t loaded;
    u32 physical = 0u;
    u32 flags = 0u;
    u32 i;
    int space_id;
    int valid = 1;

    for (i = 0u; i < sizeof(image); ++i) {
        image[i] = 0u;
    }
    image[0] = 0x7Fu;
    image[1] = 'E';
    image[2] = 'L';
    image[3] = 'F';
    image[4] = 1u;
    image[5] = 1u;
    image[6] = 1u;
    write16(image + 16u, 2u);
    write16(image + 18u, 3u);
    write32(image + 20u, 1u);
    write32(image + 24u, USER_BASE);
    write32(image + 28u, ELF_HEADER_SIZE);
    write16(image + 40u, ELF_HEADER_SIZE);
    write16(image + 42u, ELF_PROGRAM_HEADER_SIZE);
    write16(image + 44u, 1u);
    write32(image + 52u, ELF_PT_LOAD);
    write32(image + 56u, 84u);
    write32(image + 60u, USER_BASE);
    write32(image + 68u, 4u);
    write32(image + 72u, 16u);
    write32(image + 76u, 5u);
    write32(image + 80u, 1u);
    image[84] = 0x90u;
    image[85] = 0x90u;
    image[86] = 0xC3u;
    image[87] = 0x90u;

    space_id = paging_space_create();
    if (space_id < 0) {
        return 0;
    }

    if (!elfload_load(space_id, image, sizeof(image), &loaded)) {
        (void)paging_space_destroy(space_id);
        return 0;
    }

    if (loaded.entry != USER_BASE || loaded.page_count != 1u ||
        !paging_space_query(space_id, USER_BASE, &physical, &flags) ||
        (flags & (PAGING_FLAG_PRESENT | PAGING_FLAG_USER |
                  PAGING_FLAG_WRITABLE)) !=
            (PAGING_FLAG_PRESENT | PAGING_FLAG_USER) ||
        ((u8 *)physical)[0] != 0x90u ||
        ((u8 *)physical)[1] != 0x90u ||
        ((u8 *)physical)[2] != 0xC3u ||
        ((u8 *)physical)[3] != 0x90u ||
        ((u8 *)physical)[4] != 0u ||
        ((u8 *)physical)[15] != 0u) {
        valid = 0;
    }

    if (!elfload_unload(space_id, &loaded) ||
        loaded.page_count != 0u ||
        paging_space_query(space_id, USER_BASE, (u32 *)0, (u32 *)0)) {
        valid = 0;
    }

    if (!paging_space_destroy(space_id)) {
        valid = 0;
    }
    return valid;
}
