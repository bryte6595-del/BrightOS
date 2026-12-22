# BrightOS userspace ABI v1

Target: 32-bit x86. Calls use INT 0x80, with the syscall number in EAX,
arguments in EBX, ECX and EDX, and the result in EAX. 0xFFFFFFFF means failure.

| Number | Name | Arguments | Result |
|---:|---|---|---|
| 0 | GET_TICKS | none | timer tick count |
| 1 | YIELD | none | 0 |
| 2 | EXIT | none | terminates the current Ring 3 task |
| 3 | WRITE | EBX=buffer, ECX=length | bytes written; maximum 128 |
| 4 | GET_ABI | none | 0x00010000 |
| 5 | FS_LIST_ROOT | EBX=output buffer, ECX=capacity | output bytes, excluding NUL |
| 6 | FS_READ_ROOT | EBX=NUL-terminated 8.3 filename, ECX=output buffer, EDX=capacity | file bytes |
| 7 | FS_WRITE_ROOT | EBX=NUL-terminated 8.3 filename, ECX=input buffer, EDX=length | bytes written |

Filesystem calls are Ring 3 only. They operate on the FAT16 root directory,
not arbitrary paths or nested directories. Names are limited to 12 visible
characters plus NUL and must be accepted by the existing FAT16 8.3 name
validator. File reads and writes are capped at 4096 bytes per call. Root
listing fails if the caller's buffer cannot hold the complete listing plus
its NUL terminator. User input is copied into kernel-owned buffers before
storage operations; output mappings must be present, user-accessible and
writable.

These are deliberately narrow first filesystem calls. There is no directory
creation syscall, delete/rename, long filename support, file handles, offsets,
concurrent filesystem locking or general VFS. Applications should treat
0xFFFFFFFF as failure and check GET_ABI before using the interface.
