# BrightOS development notes

## Current architecture

The current kernel is an original 32-bit x86 protected-mode kernel loaded by GRUB using the Multiboot v1 protocol. It installs a six-entry GDT containing kernel and user code/data descriptors plus a 32-bit TSS, and a 256-entry IDT. The TSS supplies a dedicated kernel stack for future privilege transitions. IDT vector 0x80 is a DPL 3 interrupt gate with a minimal register-only syscall ABI (`GET_TICKS`, `YIELD`); pointer-taking calls are deliberately absent until user-memory validation exists. The dispatcher currently has an in-kernel self-test only; no Ring 3 code is launched. CPU exceptions are reported to the serial console and halt the kernel. The legacy PIC is remapped, IRQ0 drives a 100 Hz PIT tick, and IRQ1 places keyboard scancodes into a ring buffer.

The linker creates separate executable/read-only and writable load segments. The build rejects unresolved symbols and writable/executable ELF load segments.

## Privilege-transition groundwork

The GDT now contains Ring 3 code/data descriptors and a loaded 32-bit TSS. `ss0:esp0` points to a dedicated transition stack and can be updated when a process is scheduled. The syscall entry is vector `0x80`, exposed at DPL 3, and returns values through EAX. Current calls are `GET_TICKS` and `YIELD`; unknown calls return `0xFFFFFFFF`. The syscall dispatcher self-test invokes the handler from kernel mode. This is scaffolding, not a completed user-mode security boundary.

Ring 3 execution is intentionally blocked until the paging subsystem uses 4 KiB page tables with supervisor-only kernel mappings and explicitly validated user pages. The current 4 MiB identity map does not provide safe per-process memory protection.

## Physical memory manager and paging

The physical memory manager reads the Multiboot memory map, tracks 4 KiB frames below 4 GiB, excludes low memory and the kernel/bootloader data, and provides single-frame allocation and release functions.

The paging bootstrap builds 1024 page tables containing 1,048,576 4 KiB identity PTEs. PDEs permit per-PTE user permissions, but every default PTE is supervisor-only. Page zero is unmapped. Kernel text and rodata are marked read-only, and CR0.WP makes that protection apply to supervisor writes. The API supports page query, map, and unmap operations with per-page writable/user flags. The self-test checks kernel text/data permissions, physical identity translation, mapping/unmapping, and a user-marked PTE without entering Ring 3. This is not yet a per-process address-space implementation.

## Kernel heap

An initial 64 KiB heap arena lives in kernel BSS. It uses 8-byte alignment, first-fit allocation, splitting, freeing, invalid/double-free rejection, and adjacent free-block coalescing. The boot-time self-test writes to three allocations, frees them in a non-FIFO order, checks double-free rejection, and confirms the original free-byte count is restored. It will be replaced by a page-backed heap after paging is developed further.

## Preemptive kernel task scheduler

The kernel has a round-robin scheduler with up to four kernel tasks and separate 4 KiB stacks. IRQ0 at 100 Hz saves the interrupted register frame and selects another runnable task; the ISR epilogue restores that task through IRET. `task_yield()` invokes software interrupt vector 48, which uses the same saved-frame scheduler path without acknowledging a PIC IRQ. Task exit, dead-slot reuse, and task counters are supported. The boot-time self-test first checks cooperative handoff, then runs two CPU-bound workers that deliberately never yield and verifies both complete. A background task increments a heartbeat; the shell exposes task count/current ID/heartbeat.

This is preemptive kernel-thread scheduling, not process scheduling. All tasks share one address space and privilege level. The fixed task table has four slots, stacks are statically allocated, and there is no user mode, process isolation, per-task address space, locking API, or priority scheduler. Kernel code must keep interrupt handlers short and must not block while holding scheduler-critical state.

## ATA and FAT16 storage

The primary-master ATA driver uses LBA28 PIO reads with bounded polling waits and checks the IDENTIFY sector count. It is read-only and does not issue disk write commands.

The FAT16 reader validates the BPB and volume signature, checks the FAT16 cluster-count range and FAT capacity, lists regular files in the root directory, resolves 8.3 filenames case-insensitively, follows FAT cluster chains, and reads file contents. It does not write, create, delete, or modify files, and does not support subdirectories, FAT12, FAT32, long filenames, or partition-table parsing.

## BRX application runtime

The first BRX format is a versioned 20-byte little-endian header followed by bytecode. The loader validates magic, version, header size, code length, entry offset and additive checksum. The interpreter has a bounded instruction budget and validates every operand. Version 1 supports PRINT, PRINT_U32, MEMORY, YIELD, CLEAR and HALT. It has no jumps or arbitrary memory access.

The source assembler `tools/brxasm.py` converts `.brs` source into `.brx` bytecode. The shell command `run APP` automatically searches for `APP.BRX`.

BRX programs currently run in the kernel interpreter. They are not native x86 binaries and do not have hardware-protected user-mode memory or a syscall boundary.

## Text console and shell

The VGA text console maintains a cursor, handles newlines, backspace, tabs, and scrolling. The PS/2 keyboard IRQ stores scancodes in a bounded ring buffer; the keyboard layer handles basic set-1 key translation, shift and caps lock. The shell supports:

- `help`
- `about`
- `mem`
- `heap`
- `paging`
- `tasks`
- `disk`
- `ls`
- `cat NAME`
- `run APP`
- `uptime`
- `clear`

## Build locally

On Debian or Ubuntu:

```sh
sudo apt-get update
sudo apt-get install build-essential gcc-multilib nasm binutils grub-pc-bin grub-common mtools dosfstools xorriso qemu-system-x86 python3
make clean check
```

The ISO is written to `build/brightos.iso`. To launch it interactively, run `make run`.

## Automated checks

1. Required toolchain programs are present.
2. NASM assembles the 32-bit entry, GDT/TSS, interrupt, syscall and software-yield stubs.
3. GCC compiles freestanding 32-bit C with warnings treated as errors and no hosted runtime.
4. The linker emits an ELF32 i386 kernel with no unresolved symbols and no writable/executable load segment.
5. GRUB recognizes the Multiboot v1 header.
6. GRUB creates a non-empty bootable ISO.
7. QEMU boots the ISO with a separate FAT16 test disk.
8. The serial log must contain PMM, heap, paging, ATA, FAT16, tasking, BRX app, timer, keyboard and shell success markers, including the contents of the test file and BRX application output.

## Known limitations and next breakpoints

- Ring 3 execution and process isolation are not enabled yet; the 4 MiB identity map is not suitable for safely running untrusted user code.
- BRX runs in a kernel interpreter, not a user-mode sandbox.
- No per-process virtual address spaces, actual Ring 3 execution, validated user buffers, or page-backed heap.
- ATA supports only the primary-master LBA28 PIO interface and reads only.
- FAT16 support is root-directory-only, read-only and 8.3-only.
- No network stack or graphics driver beyond VGA text output.
- The allocator currently tracks only the first 4 GiB of physical address space.
- Keyboard translation is basic and does not yet support a full international layout or all modifier combinations.
- QEMU is the first validation target. Real BIOS firmware, USB boot behavior, and E6510 hardware remain unverified.

## Engineering rule

Do not call the project a complete operating system or claim hardware support until the corresponding subsystem has code and repeatable tests.
