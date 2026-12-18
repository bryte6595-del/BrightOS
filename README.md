# BrightOS

BrightOS is an original operating-system project targeting legacy x86 PCs.

## Current milestone

BrightOS boots a 32-bit x86 kernel through legacy BIOS, installs its own GDT with Ring 3 code/data descriptors and a loaded TSS, plus an IDT with a DPL 3 syscall gate, parses the Multiboot memory map, manages 4 KiB physical frames, enables 4 KiB identity paging with supervisor-only mappings and read-only kernel text, handles CPU exceptions, remaps the PIC, runs a 100 Hz PIT timer, receives keyboard IRQs, translates basic PS/2 keyboard input, and provides an interactive VGA text shell.

The kernel includes an early bounded 64 KiB heap, a read-only primary-master ATA PIO driver, a FAT16 root-directory reader, and a timer-preemptive scheduler. It now supports separate address spaces, Ring 3 tasks, TSS kernel-stack switching, and a small syscall ABI (`GET_TICKS`, `YIELD`, `EXIT`, and bounded `WRITE`). User pointers passed to `WRITE` are checked page by page and copied into a kernel buffer. User-mode exceptions terminate the current user task rather than halting the kernel. The BRX bytecode loader and interpreter remain kernel-hosted, with a source assembler at `tools/brxasm.py`.

The shell supports `help`, `about`, `mem`, `heap`, `paging`, `tasks`, `disk`, `ls`, `cat NAME`, `run APP`, `uptime`, and `clear`. GitHub Actions boots the ISO with a FAT16 test disk, injects virtual keyboard commands, verifies storage and BRX execution, and runs a Ring 3 smoke task that tests rejection of a supervisor-only pointer, a valid user-buffer write, syscall return, process exit, and scheduler/TSS stack switching.

## Project principles

- Original BrightOS kernel code; no Linux kernel.
- Keep the early system small and suitable for older hardware.
- Build and test each kernel subsystem incrementally.
- Be explicit about what has and has not been tested.

## Current limitations

The scheduler is timer-preemptive at 100 Hz, with an additional cooperative yield path. QEMU tests include CPU-bound workers that never yield. It remains kernel-only, has a fixed four-task limit, and does not provide user-mode isolation. BRX applications run inside a bounded kernel interpreter, not in protected user mode. Ring 3 entry and isolated user processes are not enabled yet: the current page tables still do not provide separate per-process address spaces, and the syscall self-test exercises INT 0x80 from kernel privilege rather than Ring 3. ATA is primary-master LBA28 PIO and read-only. FAT16 is read-only and limited to the root directory and 8.3 filenames. Paging uses 4 KiB page tables, supervisor-only identity PTEs, a null-page guard, read-only kernel text/rodata with CR0.WP, and per-page mapping/query operations. The paging subsystem can create up to four separate page directories, share supervisor mappings, and allocate private upper-half user page tables on demand; QEMU self-tests verify that mappings do not leak between two address spaces. User-mode execution, per-process kernel stacks, syscall pointer validation, and process scheduling are not enabled yet. Networking and a graphical desktop are not implemented yet.

The QEMU test is not proof of compatibility with physical hardware. The Dell Latitude E6510 still requires a separate test.
