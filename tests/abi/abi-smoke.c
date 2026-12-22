#include <brightos/syscall.h>

static void abi_header_compile_test(const char *message)
{
    (void)brightos_get_abi_version();
    (void)brightos_get_ticks();
    (void)brightos_yield();
    (void)brightos_write(message, 1u);
    brightos_exit();
}

int main(void)
{
    abi_header_compile_test("BrightOS ABI");
    return 0;
}
