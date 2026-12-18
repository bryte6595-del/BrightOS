# Process isolation design

Status: design and guardrail stage. This document is not a claim that user-mode
processes are already implemented.

## Current memory model

The current kernel uses one global page directory with 4 KiB identity mappings.
Kernel text and read-only data are supervisor-only and protected by CR0.WP.
The page-directory entries permit user access so that individual PTEs can be
made user-accessible later, but almost all current PTEs remain supervisor-only.

The paging API now rejects user mappings below 0xC0000000. The lower 3 GiB
therefore remains reserved for the kernel, its identity map, and direct access
to physical memory. The upper 1 GiB is reserved for future process mappings.
This check is a safety boundary in the current API, not address-space isolation:
there is still one active page directory, and no Ring 3 program is launched.

## Intended virtual layout

- 0x00000000-0xBFFFFFFF: supervisor-only kernel identity/direct map.
- 0xC0000000-0xFFFFFFFF: per-process user virtual range.
- Null page: permanently unmapped.
- User code: present, user, read-only pages unless explicitly required otherwise.
- User stack: present, user, writable pages with unmapped guard pages.
- Kernel stacks: supervisor-only and selected through TSS esp0 on privilege entry.

The kernel must not assume that a physical address above the supported direct-map
limit can be dereferenced as a pointer. Such memory must be accessed through a
temporary mapping or a later dedicated physical-memory window.

## Address-space implementation requirements

1. Keep a kernel page-directory template containing only supervisor mappings.
2. Create a page directory per process. Share supervisor kernel page tables and
   allocate private user page tables only for the upper user range.
3. Never share a user PTE between processes unless the mapping is explicitly
   immutable and reference-counted.
4. Track every user frame and page-table frame owned by an address space.
5. Destroy user mappings and return owned frames before releasing page tables.
6. Validate all virtual ranges for overflow, alignment, user-range membership,
   and permission combinations.
7. Update CR3 only while interrupts are controlled and the destination address
   space is fully constructed.
8. Set TSS esp0 to the selected process's kernel-stack top before returning to
   user mode.
9. Build a ring-transition frame with user CS/SS selectors and a sanitized
   EFLAGS value. Never let a user process choose IOPL, IF policy, or privileged
   control flags.
10. Validate syscall pointers page by page. Copy user strings and buffers into
    kernel-owned memory before using them; never trust a user pointer merely
    because it is numerically below 4 GiB.
11. A fault in user mode must terminate the offending process, not panic the
    whole kernel. A fault while executing kernel code remains a kernel fault.
12. Add tests for cross-process isolation, unmapped pages, read-only writes,
    kernel-page access, invalid syscall pointers, stack guard pages, process
    exit cleanup, and repeated create/destroy cycles.

## ABI and loader policy

The first user-mode milestone should use a small, versioned BrightOS-native
executable format. The existing BRX interpreter remains kernel-hosted until a
separate user-mode interpreter or a validated bytecode service ABI exists.
Do not jump directly from the current in-kernel BRX interpreter to arbitrary
native binaries.

No Linux kernel code or other operating-system kernel source is to be imported.
The implementation remains original BrightOS code. Public architectural
specifications and standard boot protocols may be used as references.
