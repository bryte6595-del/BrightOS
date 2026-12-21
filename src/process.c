#include "process.h"
#include "fat16.h"
#include "elfload.h"
#include "paging.h"
#include "pmm.h"
#include "tasking.h"
#include "serial.h"

typedef unsigned int u32;
typedef unsigned char u8;

#define PROCESS_MAX_COUNT 3u
#define PROCESS_IMAGE_MAX (1024u * 1024u)
#define PROCESS_STACK_PAGE 0xFFFFE000u
#define PROCESS_STACK_TOP  0xFFFFF000u

struct process {
    u32 busy;
    int owner_reference;
    u32 stack_frame;
    u32 stack_mapped;
    elfload_image_t image;
};

static struct process processes[PROCESS_MAX_COUNT];
static u8 image_buffer[PROCESS_IMAGE_MAX];

static int process_release_resources(int space_id, struct process *process,
                                     int announce)
{
    u32 index;

    if (process == (struct process *)0 || process->busy == 0u) {
        return 0;
    }

    if (process->image.page_count != 0u &&
        !elfload_unload(space_id, &process->image)) {
        return 0;
    }

    if (process->stack_mapped != 0u) {
        if (!paging_space_unmap_page(space_id, PROCESS_STACK_PAGE)) {
            return 0;
        }
        process->stack_mapped = 0u;
    }

    if (process->stack_frame != 0u) {
        if (!pmm_free_frame(process->stack_frame)) {
            return 0;
        }
        process->stack_frame = 0u;
    }

    if (process->owner_reference != 0) {
        if (!paging_space_release(space_id)) {
            return 0;
        }
        process->owner_reference = 0;
    }

    process->busy = 0u;
    if (announce != 0) {
        serial_write("BRIGHTOS_ELF_USER_CLEANUP_OK\n");
    }
    for (index = 0u; index < 1u; ++index) {
        (void)index;
    }
    return 1;
}

static int process_task_cleanup(int space_id, void *context)
{
    return process_release_resources(space_id, (struct process *)context, 1);
}

int process_exec(const char *name)
{
    fat16_file_t file;
    u32 bytes_read = 0u;
    u32 index;
    int slot = -1;
    int space_id = -1;
    int task_id;
    struct process *process;

    if (name == (const char *)0 || !fat16_is_mounted()) {
        return -1;
    }

    for (index = 0u; index < PROCESS_MAX_COUNT; ++index) {
        if (processes[index].busy == 0u) {
            slot = (int)index;
            break;
        }
    }
    if (slot < 0) {
        return -1;
    }

    if (fat16_find_root(name, &file) != 1 ||
        file.size == 0u || file.size > PROCESS_IMAGE_MAX ||
        !fat16_read_file(&file, image_buffer, PROCESS_IMAGE_MAX,
                         &bytes_read) || bytes_read != file.size) {
        return -1;
    }

    process = &processes[(u32)slot];
    process->busy = 1u;
    process->owner_reference = 0;
    process->stack_frame = 0u;
    process->stack_mapped = 0u;
    process->image.entry = 0u;
    process->image.page_count = 0u;

    space_id = paging_space_create();
    if (space_id < 0 || !paging_space_retain(space_id)) {
        if (space_id >= 0) {
            (void)paging_space_destroy(space_id);
        }
        process->busy = 0u;
        return -1;
    }
    process->owner_reference = 1;

    if (!elfload_load(space_id, image_buffer, bytes_read, &process->image)) {
        (void)process_release_resources(space_id, process, 0);
        (void)paging_space_destroy(space_id);
        return -1;
    }

    process->stack_frame = pmm_alloc_frame();
    if (process->stack_frame == 0u) {
        (void)process_release_resources(space_id, process, 0);
        (void)paging_space_destroy(space_id);
        return -1;
    }
    for (index = 0u; index < 4096u; ++index) {
        ((u8 *)process->stack_frame)[index] = 0u;
    }
    if (!paging_space_map_page(space_id, PROCESS_STACK_PAGE,
                               process->stack_frame,
                               PAGING_FLAG_USER | PAGING_FLAG_WRITABLE)) {
        (void)process_release_resources(space_id, process, 0);
        (void)paging_space_destroy(space_id);
        return -1;
    }
    process->stack_mapped = 1u;

    task_id = task_create_user_owned(process->image.entry, PROCESS_STACK_TOP,
                                     space_id, process_task_cleanup, process);
    if (task_id < 0) {
        (void)process_release_resources(space_id, process, 0);
        (void)paging_space_destroy(space_id);
        return -1;
    }

    serial_write("BRIGHTOS_ELF_USER_PROCESS_STARTED\n");
    return task_id;
}
