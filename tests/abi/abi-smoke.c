#include <brightos/syscall.h>

_Static_assert(BRIGHTOS_ABI_VERSION == 0x00010000u,
               "userspace ABI v1 number must remain stable");
_Static_assert(BRIGHTOS_SYS_GET_TICKS == 0u &&
               BRIGHTOS_SYS_YIELD == 1u &&
               BRIGHTOS_SYS_EXIT == 2u &&
               BRIGHTOS_SYS_WRITE == 3u &&
               BRIGHTOS_SYS_GET_ABI == 4u &&
               BRIGHTOS_SYS_FS_LIST_ROOT == 5u &&
               BRIGHTOS_SYS_FS_READ_ROOT == 6u &&
               BRIGHTOS_SYS_FS_WRITE_ROOT == 7u,
               "userspace syscall numbers must remain stable");

static void abi_header_compile_test(const char *message, const char *name,
                                    char *listing, void *file_buffer)
{
    (void)brightos_get_abi_version();
    (void)brightos_get_ticks();
    (void)brightos_yield();
    (void)brightos_write(message, 1u);
    (void)brightos_fs_list_root(listing, 256u);
    (void)brightos_fs_read_root(name, file_buffer, 1024u);
    (void)brightos_fs_write_root(name, message, 1u);
    brightos_exit();
}

int main(void)
{
    char listing[256];
    char file_buffer[1024];
    abi_header_compile_test("BrightOS ABI", "HELLO.TXT",
                            listing, file_buffer);
    return 0;
}
