# BrightOS

BrightOS is an original 32-bit x86 operating-system project. The kernel enters through the Multiboot v1 interface. During development, CI boots and tests the kernel ELF directly with QEMU; GRUB integration, hybrid BIOS/UEFI ISO packaging, and firmware boot validation are reserved for the final release stage.

## Current milestone

BrightOS boots a 32-bit x86 kernel through GRUB's Multiboot v1 interface. The ISO is built with legacy BIOS and x86_64 UEFI boot entries, and CI checks both boot paths under QEMU/OVMF. The kernel currently uses the same 32-bit protected-mode runtime after either firmware path. It installs its own GDT with Ring 3 code/data descriptors and a loaded TSS, plus an IDT with a DPL 3 syscall gate, parses the Multiboot memory map, manages 4 KiB physical frames, enables 4 KiB identity paging with supervisor-only mappings and read-only kernel text, handles CPU exceptions, remaps the PIC, runs a 100 Hz PIT timer, receives keyboard IRQs, enumerates PCI functions through configuration mechanism #1, translates basic PS/2 keyboard input, and provides an interactive console rendered through an 800x600x32 Multiboot RGB framebuffer when available, with a VGA text fallback.

The kernel includes a 32-bit framebuffer console with a built-in bitmap font, a dark header bar, and VGA fallback; an early bounded 64 KiB heap, a primary-master ATA PIO read/write driver, a partition-aware FAT16 root-directory reader with basic root-file creation, and a timer-preemptive scheduler. It now supports separate address spaces, Ring 3 tasks, TSS kernel-stack switching, and a small syscall ABI (`GET_TICKS`, `YIELD`, `EXIT`, and bounded `WRITE`). User pointers passed to `WRITE` are checked page by page and copied into a kernel buffer. User-mode exceptions terminate the current user task rather than halting the kernel. The BRX bytecode loader and interpreter remain kernel-hosted, with a source assembler at `tools/brxasm.py`.

The Ring 3 regression tests now exercise concurrent user tasks, read-only executable pages, aligned user stacks, rejected invalid and cross-page syscall buffers, and recovery from a user-mode page fault without halting the kernel.

The shell supports `help`, `about`, `mem`, `heap`, `paging`, `tasks`, `disk`, `ls [DIR]`, `cat NAME`, `write NAME TEXT`, `mkdir NAME`, `run APP`, `uptime`, `clear`, and `writetest` (restricted to the 32 MiB QEMU test disk). GitHub Actions boots the ISO in VBE graphics mode with a partitioned FAT16 test disk, verifies framebuffer initialization, ATA writes, FAT16 multi-cluster file creation and readback, directory creation/listing, and BRX execution, and runs a Ring 3 smoke task that tests rejection of a supervisor-only pointer and a cross-page buffer ending in an unmapped page, a valid user-buffer write, syscall return, process exit, and scheduler/TSS stack switching.

## Project principles

- Original BrightOS kernel code; no Linux kernel.
- Keep the early system small and suitable for older hardware.
- Build and test each kernel subsystem incrementally.
- Be explicit about what has and has not been tested.

## Current limitations

The scheduler is timer-preemptive at 100 Hz with a fixed four-task table. A built-in Ring 3 smoke task is executed in QEMU; this is not yet a general executable loader or production process runtime. The initial syscall ABI is small, and `WRITE` validates and copies buffers up to 128 bytes. BRX applications still run in the bounded kernel interpreter. ATA supports primary-master LBA28 PIO reads and writes. FAT16 accepts superfloppy volumes and primary MBR FAT16 partitions; it can list/read root files, create new 8.3 root files, create empty root directories, and list those directories. Nested file operations, overwrite/delete, FAT32, long names, and power-loss recovery are not implemented. Host tools can build and verify BRPKG, BRLIB, and BRTHEME containers; BRPKG extraction is also supported with path and symlink checks. Kernel-side package installation, library loading, and theme loading are not implemented. Networking and a graphical desktop/window manager are not implemented yet; the current graphics layer is a framebuffer text console only.

The current automated regression suite boots the kernel directly with QEMU and exercises memory, task isolation, storage, shell, and BRX behavior. It does not validate GRUB, physical BIOS boot, or UEFI firmware. Those checks are release-stage gates after the final ISO is packaged. Passing emulator tests is not proof of compatibility with physical hardware. The Dell Latitude E6510 still requires a separate Legacy BIOS test.
