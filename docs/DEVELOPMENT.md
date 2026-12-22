# BrightOS development notes

## Current architecture

The current kernel is an original 32-bit x86 protected-mode kernel loaded by GRUB using the Multiboot v1 protocol. It installs a six-entry GDT containing kernel and user code/data descriptors plus a 32-bit TSS, and a 256-entry IDT. Ring 3 tasks can enter through the DPL 3 syscall gate at vector 0x80. The initial versioned i386 ABI v1 provides GET_ABI, GET_TICKS, YIELD, EXIT,
bounded WRITE, and FAT16 root-list/read/write calls. User buffers are checked
against the active address space; writes copy at most 128 bytes and filesystem
transfers at most 4096 bytes through kernel-owned buffers. Shared definitions and freestanding inline wrappers live
in `include/brightos/abi.h` and `include/brightos/syscall.h`. The scheduler switches address spaces and TSS esp0 with the selected task. User-mode exceptions terminate the offending user task; kernel exceptions still halt the kernel. The legacy PIC is remapped, IRQ0 drives a 100 Hz PIT tick, and IRQ1 places keyboard scancodes into a ring buffer.

The linker creates separate executable/read-only and writable load segments. The build rejects unresolved symbols and writable/executable ELF load segments.

## Privilege-transition groundwork

The GDT contains Ring 3 code/data descriptors and a loaded 32-bit TSS. `ss0:esp0` is updated on task switches: user tasks receive their own kernel-stack top, while the kernel task restores the dedicated privilege stack. Vector `0x80` is a DPL 3 interrupt gate. The ABI returns values through EAX and supports `GET_ABI`, `GET_TICKS`,
`YIELD`, `EXIT`, `WRITE`, `FS_LIST_ROOT`, `FS_READ_ROOT` and
`FS_WRITE_ROOT`. The `GET_ABI` call returns `0x00010000` for ABI v1. User programs should check this value before relying on syscall semantics. The QEMU Ring 3 tests run two user tasks concurrently in one address space, reject writable executable entry pages and misaligned user stacks, validate rejected supervisor-only and cross-page buffers, verify a valid syscall write, and deliberately trigger a user write-protection fault. Filesystem syscall wrappers are compile-checked; dedicated Ring 3 runtime coverage for the new filesystem calls is still pending. The faulting task is terminated, its address-space reference is released, and the kernel continues. This is an early user-mode milestone, not a general process runtime.

## Physical memory manager and paging

The physical memory manager reads the Multiboot memory map, tracks 4 KiB frames below 4 GiB, excludes low memory and the kernel/bootloader data, and provides single-frame allocation and release functions.

The kernel template uses 1024 page tables containing 1,048,576 4 KiB identity PTEs. PDEs permit per-PTE user permissions, but default PTEs are supervisor-only. Page zero is unmapped. Kernel text and rodata are read-only, and CR0.WP enforces that for supervisor writes. Up to four process page directories can be created; supervisor identity mappings are shared and upper-half user page tables are copied privately on demand. The upper 1 GiB is reserved for user mappings. QEMU tests verify cross-address-space isolation and a real Ring 3 entry/exit. The static kernel template still costs about 4 MiB of page-table memory; sparse kernel page tables are a future optimization.

## Kernel heap

An initial 64 KiB heap arena lives in kernel BSS. It uses 8-byte alignment, first-fit allocation, splitting, freeing, invalid/double-free rejection, and adjacent free-block coalescing. The boot-time self-test writes to three allocations, frees them in a non-FIFO order, checks double-free rejection, and confirms the original free-byte count is restored. It will be replaced by a page-backed heap after paging is developed further.

## Preemptive kernel task scheduler

The kernel has a round-robin scheduler with up to four kernel tasks and separate 4 KiB stacks. IRQ0 at 100 Hz saves the interrupted register frame and selects another runnable task; the ISR epilogue restores that task through IRET. `task_yield()` invokes software interrupt vector 48, which uses the same saved-frame scheduler path without acknowledging a PIC IRQ. Task exit, dead-slot reuse, and task counters are supported. The boot-time self-test first checks cooperative handoff, then runs two CPU-bound workers that deliberately never yield and verifies both complete. A background task increments a heartbeat; the shell exposes task count/current ID/heartbeat.

The fixed task table has four slots and statically allocated 4 KiB kernel stacks. Kernel tasks share the kernel page directory; user tasks select a private address space and TSS kernel stack on every context switch. A built-in QEMU test enters Ring 3, checks ABI v1 through `GET_ABI`, writes a
message using the public userspace wrapper contract, and exits back to the
kernel task. The build also compile-checks the public header. This is not yet a general process loader, resource manager, or priority scheduler. There is no locking API. Kernel code must keep interrupt handlers short and must not block while holding scheduler-critical state.

## ATA and FAT16 storage

The primary-master ATA driver uses LBA28 PIO reads and single-sector writes with bounded polling waits, IDENTIFY capacity checks, and cache flush after writes. The QEMU smoke test writes and reads back a scratch sector in the unallocated MBR gap. The interactive `writetest` command refuses to run unless the disk reports exactly 65,536 sectors, restricting it to the synthetic 32 MiB test disk.

The FAT16 layer validates the BPB and volume signature, discovers primary FAT16 partitions in an MBR (types 0x04, 0x06, and 0x0E), and also accepts a superfloppy volume. It lists, finds, and reads root-directory files, creates new 8.3 root files by writing data clusters and updating each FAT copy, and creates empty root subdirectories with valid dot entries. It can list a subdirectory's entries. It does not yet create files inside subdirectories, overwrite/delete files, support FAT12/FAT32/long filenames or extended/logical partitions, or provide journaling and power-loss atomicity.

## BRX application runtime

The first BRX format is a versioned 20-byte little-endian header followed by bytecode. The loader validates magic, version, header size, code length, entry offset and additive checksum. The interpreter has a bounded instruction budget and validates every operand. Version 1 supports PRINT, PRINT_U32, MEMORY, YIELD, CLEAR and HALT. It has no jumps or arbitrary memory access.

The source assembler `tools/brxasm.py` converts `.brs` source into `.brx` bytecode. The shell command `run APP` automatically searches for `APP.BRX`.

BRX programs currently run in the kernel interpreter. They are not native x86 binaries and do not have hardware-protected user-mode memory or a syscall boundary.

## Text console and shell

The console uses a Multiboot 800x600x32 RGB framebuffer when GRUB provides one, with a built-in 5x7 bitmap font, dark header strip, text rendering, clearing, and scrolling. The VBE mode-info block supplies RGB masks when the Multiboot RGB union is incomplete; a common xRGB layout is the fallback. VGA text output remains available as a fallback. The PS/2 keyboard IRQ stores scancodes in a bounded ring buffer; the keyboard layer handles basic set-1 key translation, shift and caps lock. The shell supports:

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
8. The serial log must contain framebuffer, PMM, heap, paging, address-space, syscall, Ring 3, TSS stack-switch, ATA read/write, MBR/FAT16 file and directory operations, tasking, BRX app, timer, keyboard and shell success markers, including the contents of the created file and BRX application output.

## Known limitations and next breakpoints

- Ring 3 is only smoke-tested with a tiny built-in task; there is no general native executable loader or production process lifecycle.
- BRX runs in a kernel interpreter, not a user-mode sandbox.
- The fixed four-task limit remains; arbitrary user mapping ownership and automatic resource reclamation are incomplete.
- The initial syscall ABI v1 is deliberately small; WRITE is limited to 128 bytes. Filesystem calls cover only FAT16 root listing and 8.3 file reads/writes, capped at 4096 bytes per call. There are no file handles, nested path operations, process-spawn, memory-allocation, or device-control syscalls.
- The 4 MiB static identity page-table template is memory-heavy.
- ATA supports only the primary-master LBA28 PIO interface and single-sector operations; no DMA, interrupts, or secondary channel.
- FAT16 supports root 8.3 files, basic file creation, empty root subdirectories and directory listing only; no nested file creation, overwrite/delete, FAT32, long names, journaling, or extended partitions.
- Graphics support is a framebuffer text console only; no compositor, window manager, mouse pointer, accelerated drawing, or desktop applications yet. No network stack. BRPKG host tooling exists, but the kernel package installer is not implemented; BRLIB/BRTHEME are specifications only.
- The allocator currently tracks only the first 4 GiB of physical address space.
- Keyboard translation is basic and does not yet support a full international layout or all modifier combinations.
- QEMU is the first validation target. Real BIOS firmware, USB boot behavior, and E6510 hardware remain unverified.

## Engineering rule

Do not call the project a complete operating system or claim hardware support until the corresponding subsystem has code and repeatable tests.
