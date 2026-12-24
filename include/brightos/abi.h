#ifndef BRIGHTOS_ABI_H
#define BRIGHTOS_ABI_H

/*
 * BrightOS userspace ABI v1.
 * Target: 32-bit x86, cdecl-compatible C, INT 0x80 system calls.
 * System call number is passed in EAX; arguments use EBX, ECX, EDX;
 * the return value is EAX. 0xFFFFFFFF indicates a failed call.
 */
#define BRIGHTOS_ABI_VERSION 0x00010000u
#define BRIGHTOS_SYSCALL_VECTOR 0x80u
#define BRIGHTOS_SYSCALL_ERROR  0xFFFFFFFFu

#define BRIGHTOS_SYS_GET_TICKS    0u
#define BRIGHTOS_SYS_YIELD        1u
#define BRIGHTOS_SYS_EXIT         2u
#define BRIGHTOS_SYS_WRITE        3u
#define BRIGHTOS_SYS_GET_ABI      4u
#define BRIGHTOS_SYS_FS_LIST_ROOT 5u
#define BRIGHTOS_SYS_FS_READ_ROOT 6u
#define BRIGHTOS_SYS_FS_WRITE_ROOT 7u

#endif
