# BrightOS userspace ABI v1

Target: 32-bit x86. System calls use `INT 0x80`.

- EAX: system call number on entry, return value on exit.
- EBX, ECX, EDX: arguments, in that order.
- `0xFFFFFFFF`: failure.
- `GET_ABI` returns `0x00010000` for ABI v1. Applications must check this before using filesystem calls.

| Number | Name | Arguments | Result |
|---:|---|---|---|
| 0 | GET_TICKS | none | timer tick count |
| 1 | YIELD | none | 0 |
| 2 | EXIT | none | terminates the current Ring 3 task |
| 3 | WRITE | EBX=buffer, ECX=length | bytes written; maximum 128 |
| 4 | GET_ABI | none | ABI version, currently 0x00010000 |
| 5 | FS_LIST_ROOT | EBX=output buffer, ECX=capacity | output bytes, excluding NUL |
| 6 | FS_READ_ROOT | EBX=NUL-terminated filename, ECX=output buffer, EDX=capacity | file bytes |
| 7 | FS_WRITE_ROOT | EBX=NUL-terminated filename, ECX=input buffer, EDX=length | bytes written |

## Filesystem limits

Filesystem calls are Ring 3 only and currently operate on the FAT16 root directory. They do not accept paths or nested directories. Names must pass the existing FAT16 8.3 validator and are limited to 12 visible characters plus NUL.

Each filesystem transfer is capped at 4096 bytes. Root listing fails if the complete listing and its NUL terminator do not fit. File reads fail when the destination capacity is smaller than the file. File writes use the existing bounded FAT16 root-file replacement path.

User pointers are checked against the active address space before access. Input data is copied into kernel-owned memory before storage writes; output is copied only to present, user-accessible, writable mappings. Invalid pointers and out-of-range lengths return the failure sentinel rather than being dereferenced.

## Explicit omissions

There is no directory creation syscall, delete/rename, long-filename support, file handles, offsets, concurrent filesystem locking, general VFS, dynamic linking, process arguments, memory allocation API or POSIX compatibility. This is a small first userspace ABI, not a production application platform.

See `include/brightos/abi.h` for stable syscall numbers and `include/brightos/syscall.h` for freestanding C wrappers.

## Integration status

The kernel ABI smoke test exercises the FAT16 root-file syscall path independently of the FAT32 volume smoke test. The FAT32 implementation is validated by the separate QEMU FAT32 regression suite. Both suites must pass in the same clean workflow before this ABI change is eligible to merge. Emulator results do not replace physical-device validation.
