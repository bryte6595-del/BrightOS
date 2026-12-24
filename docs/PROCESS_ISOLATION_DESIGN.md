# Process isolation design

Status: address-space isolation and a QEMU-tested Ring 3 syscall smoke task are implemented. A general process loader/runtime and production-grade resource lifecycle remain future work.

## Current memory model

The kernel uses a global supervisor page-directory template with 4 KiB identity mappings.
The paging subsystem can create up to four additional page directories. Each new
directory initially shares the supervisor identity page tables, then receives
private page tables on demand for upper-half user mappings.
Kernel text and read-only data are supervisor-only and protected by CR0.WP.
The page-directory entries permit user access so that individual PTEs can be
made user-accessible later, but almost all current PTEs remain supervisor-only.

The paging API now rejects user mappings below 0xC0000000. The lower 3 GiB
therefore remains reserved for the kernel, its identity map, and direct access
to physical memory. The upper 1 GiB is reserved for future process mappings.
The page-space self-test creates two independent directories and verifies that a user mapping in one does not become user-accessible in the other. QEMU tests enter CPL3 with two concurrent tasks, reject writable executable entry pages and misaligned stacks, test rejected supervisor-only and cross-page buffers, write a valid user buffer through INT 0x80, and verify that a deliberate read-only page write kills only the faulting user task. TSS esp0 follows the scheduled task's kernel stack. User tasks retain their address space from publication until exit or fault; destruction is rejected while any task holds a reference or while the space is active. User mappings accept only page-aligned physical frames currently allocated by the physical memory manager, preventing callers from exposing reserved firmware or kernel frames. Mapped data frames remain caller-owned; address-space teardown frees private page tables and the page-directory frame.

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

## Remaining address-space and process requirements

1. Never share a user PTE between processes unless the mapping is explicitly
   immutable and reference-counted.
2. Add explicit ownership/reference tracking for user data frames, page tables,
   and executable images. The current API leaves mapped data frames caller-owned.
3. Add a process object and lifecycle API that automatically releases all user
   data mappings, stacks, and address-space resources on exit. Address-space
   references now prevent premature destruction while a task is queued or running.
4. Add user stack guard pages and validate all mapping ranges for overflow,
   alignment, and permission combinations. User mapping now rejects physical
   frames that are not currently allocated by the physical memory manager.
5. Keep CR3 changes and process-table updates atomic with respect to scheduling.
6. Expand the syscall ABI with bounded argument validation, safe copy-in/copy-out,
   and tests for cross-page buffers and malicious lengths.
7. Add tests for read-only writes, stack guard faults, repeated create/destroy
   cycles, multiple simultaneous user tasks, and user fault recovery.
8. Build a native BrightOS executable loader. Do not run arbitrary native code
   until image bounds, relocation rules, entry points, and memory permissions
   are validated.

## ABI and loader policy

The first native user-mode milestone now uses validated static ELF32 images
and the versioned i386 syscall ABI v1. Public syscall definitions and wrappers
are in `include/brightos/`. This remains a constrained execution environment:
there is no dynamic linker, filesystem syscall layer, process-spawn API,
per-process heap service, or general device API. The existing BRX interpreter
remains kernel-hosted until a separate user-mode interpreter or validated
bytecode service ABI exists. Do not treat the current ELF loader as a complete
or production-hardened application runtime.

No Linux kernel code or other operating-system kernel source is to be imported.
The implementation remains original BrightOS code. Public architectural
specifications and standard boot protocols may be used as references.
