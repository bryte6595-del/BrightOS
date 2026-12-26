/*
 * BrightOS physical frame allocator.
 *
 * Uses the Multiboot v1 memory map and two bitmaps to track usable and
 * allocated 4 KiB physical frames. This stage does not enable paging.
 */

#include "pmm.h"

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;

#define PMM_FRAME_SHIFT 12u
#define PMM_FRAME_SIZE  (1u << PMM_FRAME_SHIFT)
#define PMM_MAX_FRAMES  1048576u /* Addressable 4 GiB physical range. */
#define PMM_WORD_BITS   32u
#define PMM_WORD_COUNT  (PMM_MAX_FRAMES / PMM_WORD_BITS)
#define PMM_FIRST_FRAME 256u    /* Keep the first MiB unavailable. */

#define MULTIBOOT_INFO_MEMORY_MAP (1u << 6)
#define MULTIBOOT_INFO_FRAMEBUFFER (1u << 12)

struct multiboot_info {
    u32 flags;
    u32 mem_lower;
    u32 mem_upper;
    u32 boot_device;
    u32 cmdline;
    u32 mods_count;
    u32 mods_addr;
    u32 symbols[4];
    u32 mmap_length;
    u32 mmap_addr;
    u32 drives_length;
    u32 drives_addr;
    u32 config_table;
    u32 boot_loader_name;
    u32 apm_table;
    u32 vbe_control_info;
    u32 vbe_mode_info;
    unsigned short vbe_mode;
    unsigned short vbe_interface_seg;
    unsigned short vbe_interface_off;
    unsigned short vbe_interface_len;
    u32 framebuffer_addr_low;
    u32 framebuffer_addr_high;
    u32 framebuffer_pitch;
    u32 framebuffer_width;
    u32 framebuffer_height;
    u8 framebuffer_bpp;
    u8 framebuffer_type;
    u8 framebuffer_color_info[6];
} __attribute__((packed));

struct multiboot_module {
    u32 start;
    u32 end;
    u32 string;
    u32 reserved;
} __attribute__((packed));

struct multiboot_mmap_entry {
    u32 size;
    u32 base_low;
    u32 base_high;
    u32 length_low;
    u32 length_high;
    u32 type;
} __attribute__((packed));

static u32 used_bitmap[PMM_WORD_COUNT];
static u32 managed_bitmap[PMM_WORD_COUNT];
static u32 total_frames;
static u32 free_frames;
static u32 allocation_hint = PMM_FIRST_FRAME;
static u32 last_error;

extern u8 __kernel_start;
extern u8 __kernel_end;

static int bit_is_set(const u32 *bitmap, u32 frame)
{
    return (bitmap[frame / PMM_WORD_BITS] &
            (1u << (frame % PMM_WORD_BITS))) != 0u;
}

static void bit_set(u32 *bitmap, u32 frame)
{
    bitmap[frame / PMM_WORD_BITS] |= 1u << (frame % PMM_WORD_BITS);
}

static void bit_clear(u32 *bitmap, u32 frame)
{
    bitmap[frame / PMM_WORD_BITS] &= ~(1u << (frame % PMM_WORD_BITS));
}

static void reserve_range(u32 start_address, u32 end_address)
{
    u32 first;
    u32 limit;
    u32 frame;

    if (end_address <= start_address) {
        return;
    }

    first = start_address >> PMM_FRAME_SHIFT;
    limit = end_address >> PMM_FRAME_SHIFT;
    if ((end_address & (PMM_FRAME_SIZE - 1u)) != 0u) {
        ++limit;
    }

    if (limit > PMM_MAX_FRAMES) {
        limit = PMM_MAX_FRAMES;
    }

    for (frame = first; frame < limit; ++frame) {
        if (bit_is_set(managed_bitmap, frame)) {
            bit_clear(managed_bitmap, frame);
            --total_frames;

            if (!bit_is_set(used_bitmap, frame)) {
                bit_set(used_bitmap, frame);
                --free_frames;
            }
        }
    }
}


/* Reserve bootloader-owned physical data before it can be reused as RAM. */
static void reserve_pointer_range(u32 address, u32 length)
{
    if (address == 0u || length == 0u ||
        address > 0xFFFFFFFFu - length) {
        return;
    }
    reserve_range(address, address + length);
}

static void reserve_boot_string(u32 address)
{
    u32 length;
    const u8 *string;

    if (address == 0u) {
        return;
    }

    string = (const u8 *)address;
    for (length = 0u; length < 4096u; ++length) {
        if (address > 0xFFFFFFFFu - length) {
            return;
        }
        if (string[length] == 0u) {
            reserve_pointer_range(address, length + 1u);
            return;
        }
    }

    /* A malformed or unterminated boot string must not cause a huge reserve. */
    reserve_pointer_range(address, 4096u);
}

static void reserve_multiboot_modules(const struct multiboot_info *info)
{
    const struct multiboot_module *modules;
    u32 index;

    if (info->mods_count == 0u || info->mods_addr == 0u ||
        info->mods_count > 1024u ||
        info->mods_count > 0xFFFFFFFFu /
                           (u32)sizeof(struct multiboot_module)) {
        return;
    }

    reserve_pointer_range(info->mods_addr,
        info->mods_count * (u32)sizeof(struct multiboot_module));
    modules = (const struct multiboot_module *)info->mods_addr;

    for (index = 0u; index < info->mods_count; ++index) {
        if (modules[index].end >= modules[index].start) {
            reserve_pointer_range(modules[index].start,
                modules[index].end - modules[index].start);
        }
        reserve_boot_string(modules[index].string);
    }
}

static void add_usable_region(u32 base_low, u32 base_high,
                              u32 length_low, u32 length_high)
{
    u32 first;
    u32 limit;
    u32 end_address;

    if (length_low == 0u && length_high == 0u) {
        return;
    }

    /* This first allocator intentionally manages only the first 4 GiB. */
    if (base_high != 0u || base_low >= 0xFFFFF000u) {
        return;
    }

    first = base_low >> PMM_FRAME_SHIFT;
    if ((base_low & (PMM_FRAME_SIZE - 1u)) != 0u) {
        ++first;
    }

    if (length_high != 0u ||
        length_low > (0xFFFFFFFFu - base_low)) {
        limit = PMM_MAX_FRAMES;
    } else {
        end_address = base_low + length_low;
        limit = end_address >> PMM_FRAME_SHIFT;
    }

    if (first < PMM_FIRST_FRAME) {
        first = PMM_FIRST_FRAME;
    }
    if (limit > PMM_MAX_FRAMES) {
        limit = PMM_MAX_FRAMES;
    }

    while (first < limit) {
        if (!bit_is_set(managed_bitmap, first)) {
            bit_set(managed_bitmap, first);
            bit_clear(used_bitmap, first);
            ++total_frames;
            ++free_frames;
        }
        ++first;
    }
}

pmm_u32 pmm_init(pmm_u32 multiboot_info_address)
{
    const struct multiboot_info *info;
    const u8 *map;
    u32 index;
    u32 offset;

    for (index = 0u; index < PMM_WORD_COUNT; ++index) {
        used_bitmap[index] = 0xFFFFFFFFu;
        managed_bitmap[index] = 0u;
    }

    total_frames = 0u;
    free_frames = 0u;
    allocation_hint = PMM_FIRST_FRAME;
    last_error = PMM_OK;

    if (multiboot_info_address == 0u) {
        last_error = PMM_ERR_BAD_INFO;
        return last_error;
    }

    info = (const struct multiboot_info *)multiboot_info_address;
    if ((info->flags & MULTIBOOT_INFO_MEMORY_MAP) == 0u) {
        last_error = PMM_ERR_NO_MMAP;
        return last_error;
    }

    if (info->mmap_length < 4u || info->mmap_addr == 0u ||
        info->mmap_addr > (0xFFFFFFFFu - info->mmap_length)) {
        last_error = PMM_ERR_BAD_MMAP;
        return last_error;
    }

    map = (const u8 *)info->mmap_addr;
    offset = 0u;

    while (offset < info->mmap_length) {
        const struct multiboot_mmap_entry *entry;
        u32 entry_size;

        if ((info->mmap_length - offset) < 4u) {
            last_error = PMM_ERR_BAD_MMAP;
            return last_error;
        }

        entry_size = *(const u32 *)(map + offset);
        if (entry_size < 20u ||
            entry_size > (info->mmap_length - offset - 4u)) {
            last_error = PMM_ERR_BAD_MMAP;
            return last_error;
        }

        entry = (const struct multiboot_mmap_entry *)(map + offset);
        if (entry->type == 1u) {
            add_usable_region(entry->base_low, entry->base_high,
                              entry->length_low, entry->length_high);
        }

        offset += entry_size + 4u;
    }

    if (total_frames == 0u) {
        last_error = PMM_ERR_NO_USABLE_RAM;
        return last_error;
    }

    /* Reserve low memory, the kernel image, and bootloader-owned data. */
    reserve_range(0u, 0x00100000u);
    reserve_range((u32)&__kernel_start, (u32)&__kernel_end);
    reserve_pointer_range(multiboot_info_address,
                          (u32)sizeof(struct multiboot_info));
    reserve_pointer_range(info->mmap_addr, info->mmap_length);
    reserve_boot_string(info->cmdline);
    reserve_boot_string(info->boot_loader_name);
    reserve_multiboot_modules(info);
    reserve_pointer_range(info->drives_addr, info->drives_length);
    reserve_pointer_range(info->vbe_control_info, 512u);
    reserve_pointer_range(info->vbe_mode_info, 256u);
    reserve_pointer_range(info->apm_table, 20u);
    reserve_range(0x000A0000u, 0x00100000u);

    /* Keep a Multiboot-provided linear framebuffer out of the frame pool. */
    if ((info->flags & MULTIBOOT_INFO_FRAMEBUFFER) != 0u &&
        info->framebuffer_addr_high == 0u &&
        info->framebuffer_pitch != 0u &&
        info->framebuffer_height != 0u &&
        info->framebuffer_pitch <=
            0xFFFFFFFFu / info->framebuffer_height) {
        u32 framebuffer_size =
            info->framebuffer_pitch * info->framebuffer_height;
        if (framebuffer_size != 0u &&
            info->framebuffer_addr_low <=
                0xFFFFFFFFu - framebuffer_size) {
            reserve_range(info->framebuffer_addr_low,
                          info->framebuffer_addr_low + framebuffer_size);
        }
    }

    free_frames = 0u;
    for (index = PMM_FIRST_FRAME; index < PMM_MAX_FRAMES; ++index) {
        if (bit_is_set(managed_bitmap, index) &&
            !bit_is_set(used_bitmap, index)) {
            ++free_frames;
        }
    }

    if (free_frames == 0u) {
        last_error = PMM_ERR_NO_FREE_RAM;
        return last_error;
    }

    return PMM_OK;
}

pmm_u32 pmm_last_error(void)
{
    return last_error;
}

pmm_u32 pmm_total_frames(void)
{
    return total_frames;
}

pmm_u32 pmm_free_frames(void)
{
    return free_frames;
}

pmm_u32 pmm_alloc_frame(void)
{
    u32 scanned;

    for (scanned = 0u; scanned < (PMM_MAX_FRAMES - PMM_FIRST_FRAME); ++scanned) {
        u32 frame = allocation_hint + scanned;

        if (frame >= PMM_MAX_FRAMES) {
            frame = PMM_FIRST_FRAME +
                    (frame - PMM_MAX_FRAMES);
        }

        if (bit_is_set(managed_bitmap, frame) &&
            !bit_is_set(used_bitmap, frame)) {
            bit_set(used_bitmap, frame);
            --free_frames;
            allocation_hint = frame + 1u;
            if (allocation_hint >= PMM_MAX_FRAMES) {
                allocation_hint = PMM_FIRST_FRAME;
            }
            return frame << PMM_FRAME_SHIFT;
        }
    }

    return 0u;
}

/*
 * Allocate a physically contiguous run below max_frame_exclusive.
 * alignment_frames must be a power of two. The allocator is single-CPU
 * today; callers must not invoke it concurrently from interrupt context.
 */
pmm_u32 pmm_alloc_contiguous(pmm_u32 frame_count,
                             pmm_u32 alignment_frames,
                             pmm_u32 max_frame_exclusive)
{
    u32 first;
    u32 limit;
    u32 candidate;
    u32 pass;

    if (frame_count == 0u) return 0u;
    if (alignment_frames == 0u) alignment_frames = 1u;
    if ((alignment_frames & (alignment_frames - 1u)) != 0u) return 0u;

    limit = max_frame_exclusive;
    if (limit == 0u || limit > PMM_MAX_FRAMES) limit = PMM_MAX_FRAMES;
    if (limit <= PMM_FIRST_FRAME || frame_count > limit - PMM_FIRST_FRAME) {
        return 0u;
    }

    first = allocation_hint;
    if (first < PMM_FIRST_FRAME || first >= limit) first = PMM_FIRST_FRAME;

    for (pass = 0u; pass < 2u; ++pass) {
        u32 range_start = pass == 0u ? first : PMM_FIRST_FRAME;
        u32 range_end = pass == 0u ? limit : first;
        candidate = (range_start + alignment_frames - 1u) &
                    ~(alignment_frames - 1u);

        while (candidate <= range_end &&
               frame_count <= range_end - candidate) {
            u32 index;
            for (index = 0u; index < frame_count; ++index) {
                u32 frame = candidate + index;
                if (!bit_is_set(managed_bitmap, frame) ||
                    bit_is_set(used_bitmap, frame)) break;
            }

            if (index == frame_count) {
                for (index = 0u; index < frame_count; ++index) {
                    bit_set(used_bitmap, candidate + index);
                }
                free_frames -= frame_count;
                allocation_hint = candidate + frame_count;
                if (allocation_hint >= PMM_MAX_FRAMES) {
                    allocation_hint = PMM_FIRST_FRAME;
                }
                return candidate << PMM_FRAME_SHIFT;
            }

            candidate += alignment_frames;
        }
    }

    return 0u;
}


int pmm_frame_is_allocated(pmm_u32 physical_address)
{
    u32 frame;

    if ((physical_address & (PMM_FRAME_SIZE - 1u)) != 0u) {
        return 0;
    }

    frame = physical_address >> PMM_FRAME_SHIFT;
    if (frame < PMM_FIRST_FRAME || frame >= PMM_MAX_FRAMES) {
        return 0;
    }

    return bit_is_set(managed_bitmap, frame) &&
           bit_is_set(used_bitmap, frame);
}

int pmm_free_frame(pmm_u32 physical_address)
{
    u32 frame;

    if ((physical_address & (PMM_FRAME_SIZE - 1u)) != 0u) {
        return 0;
    }

    frame = physical_address >> PMM_FRAME_SHIFT;
    if (frame < PMM_FIRST_FRAME || frame >= PMM_MAX_FRAMES) {
        return 0;
    }

    if (!bit_is_set(managed_bitmap, frame) ||
        !bit_is_set(used_bitmap, frame)) {
        return 0;
    }

    bit_clear(used_bitmap, frame);
    ++free_frames;
    if (frame < allocation_hint) {
        allocation_hint = frame;
    }
    return 1;
}

int pmm_self_test(void)
{
    u32 before = free_frames;
    u32 first = pmm_alloc_frame();
    u32 second = pmm_alloc_frame();
    u32 third = pmm_alloc_frame();
    u32 contiguous = pmm_alloc_contiguous(3u, 2u, PMM_MAX_FRAMES);
    int valid = first != 0u && second != 0u && third != 0u &&
                first != second && first != third && second != third;

    if (first != 0u) {
        valid = pmm_free_frame(first) && valid;
    }
    if (second != 0u) {
        valid = pmm_free_frame(second) && valid;
    }
    if (third != 0u) {
        valid = pmm_free_frame(third) && valid;
    }
    if (contiguous != 0u) {
        u32 index;
        valid = ((contiguous >> PMM_FRAME_SHIFT) & 1u) == 0u && valid;
        for (index = 0u; index < 3u; ++index) {
            valid = pmm_free_frame(contiguous +
                     (index << PMM_FRAME_SHIFT)) && valid;
        }
    }

    return valid && contiguous != 0u && free_frames == before;
}
