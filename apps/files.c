#include <brightos/syscall.h>

static char root_listing[2048];

static unsigned int text_length(const char *text)
{
    unsigned int length = 0u;
    while (text[length] != '\0') {
        ++length;
    }
    return length;
}

static void print_text(const char *text)
{
    (void)brightos_write(text, text_length(text));
}

void _start(void)
{
    unsigned int result;

    if (brightos_get_abi_version() != BRIGHTOS_ABI_VERSION) {
        print_text("BrightOS Files: incompatible system-call ABI.\n");
        brightos_exit();
    }

    print_text("\nBrightOS Files 1.0\n");
    print_text("------------------\n");

    result = brightos_fs_list_root(root_listing, sizeof(root_listing));
    if (result == BRIGHTOS_SYSCALL_ERROR) {
        print_text("Unable to read the FAT16 root directory.\n");
        brightos_exit();
    }

    if (result == 0u) {
        print_text("This directory is empty.\n");
    } else {
        print_text(root_listing);
        if (root_listing[result - 1u] != '\n') {
            print_text("\n");
        }
    }

    print_text("\nBRIGHTOS_FILES_APP_OK\n");
    brightos_exit();
}
