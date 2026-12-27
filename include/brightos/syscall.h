#ifndef BRIGHTOS_USER_SYSCALL_H
#define BRIGHTOS_USER_SYSCALL_H

#include <brightos/abi.h>

typedef unsigned int brightos_u32;

/* Raw syscall helpers for the BrightOS i386 ABI. */
static inline brightos_u32 brightos_syscall0(brightos_u32 number)
{
    brightos_u32 result;
    __asm__ volatile ("int $0x80"
                      : "=a"(result)
                      : "0"(number)
                      : "memory", "cc");
    return result;
}

static inline brightos_u32 brightos_syscall1(brightos_u32 number,
                                             brightos_u32 arg1)
{
    brightos_u32 result;
    __asm__ volatile ("int $0x80"
                      : "=a"(result)
                      : "0"(number), "b"(arg1)
                      : "memory", "cc");
    return result;
}

static inline brightos_u32 brightos_syscall2(brightos_u32 number,
                                             brightos_u32 arg1,
                                             brightos_u32 arg2)
{
    brightos_u32 result;
    __asm__ volatile ("int $0x80"
                      : "=a"(result)
                      : "0"(number), "b"(arg1), "c"(arg2)
                      : "memory", "cc");
    return result;
}

static inline brightos_u32 brightos_syscall3(brightos_u32 number,
                                             brightos_u32 arg1,
                                             brightos_u32 arg2,
                                             brightos_u32 arg3)
{
    brightos_u32 result;
    __asm__ volatile ("int $0x80"
                      : "=a"(result)
                      : "0"(number), "b"(arg1), "c"(arg2), "d"(arg3)
                      : "memory", "cc");
    return result;
}

static inline brightos_u32 brightos_get_abi_version(void)
{
    return brightos_syscall0(BRIGHTOS_SYS_GET_ABI);
}

static inline brightos_u32 brightos_get_ticks(void)
{
    return brightos_syscall0(BRIGHTOS_SYS_GET_TICKS);
}

static inline brightos_u32 brightos_yield(void)
{
    return brightos_syscall0(BRIGHTOS_SYS_YIELD);
}

static inline brightos_u32 brightos_write(const char *buffer,
                                          brightos_u32 length)
{
    return brightos_syscall2(BRIGHTOS_SYS_WRITE,
                             (brightos_u32)(unsigned long)buffer, length);
}

static inline brightos_u32 brightos_fs_list_root(char *buffer,
                                                 brightos_u32 capacity)
{
    return brightos_syscall2(BRIGHTOS_SYS_FS_LIST_ROOT,
                             (brightos_u32)(unsigned long)buffer, capacity);
}

static inline brightos_u32 brightos_fs_read_root(const char *name,
                                                 void *buffer,
                                                 brightos_u32 capacity)
{
    return brightos_syscall3(BRIGHTOS_SYS_FS_READ_ROOT,
                             (brightos_u32)(unsigned long)name,
                             (brightos_u32)(unsigned long)buffer, capacity);
}

static inline brightos_u32 brightos_fs_write_root(const char *name,
                                                  const void *buffer,
                                                  brightos_u32 length)
{
    return brightos_syscall3(BRIGHTOS_SYS_FS_WRITE_ROOT,
                             (brightos_u32)(unsigned long)name,
                             (brightos_u32)(unsigned long)buffer, length);
}

static inline void brightos_exit(void) __attribute__((noreturn));
static inline void brightos_exit(void)
{
    (void)brightos_syscall0(BRIGHTOS_SYS_EXIT);
    for (;;) {
        __asm__ volatile ("pause");
    }
}

#endif
