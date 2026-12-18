# BrightOS

BrightOS is an original operating-system project targeting legacy x86 PCs.

## Current milestone

BrightOS boots a 32-bit x86 kernel through legacy BIOS, installs its own GDT and IDT, parses the Multiboot memory map, manages 4 KiB physical frames, enables 4 MiB PSE identity paging, handles CPU exceptions, remaps the PIC, runs a 100 Hz PIT timer, receives keyboard IRQs, translates basic PS/2 keyboard input, and provides an interactive VGA text shell.

The kernel includes an early bounded 64 KiB heap with aligned first-fit allocation and coalescing. It has a read-only primary-master ATA PIO driver and a FAT16 root-directory reader for 8.3 files. The shell supports `help`, `about`, `mem`, `heap`, `paging`, `disk`, `ls`, `cat NAME`, `uptime`, and `clear`.

GitHub Actions creates a FAT16 test disk, builds the ISO, boots both in QEMU, sends keyboard commands, and verifies that a file can be listed and read.

## Project principles

- Original BrightOS kernel code; no Linux kernel.
- Keep the early system small and suitable for older hardware.
- Build and test each kernel subsystem incrementally.
- Be explicit about what has and has not been tested.

## Current limitations

The ATA driver is primary-master, LBA28, polling-mode and read-only. FAT16 support is read-only and limited to the root directory and 8.3 filenames. Paging uses 4 MiB identity mappings and does not yet provide process isolation, fine-grained page permissions, or a page-backed heap. There is no multitasking, user mode, application loader, networking, or graphical desktop yet.

The QEMU test is not proof of compatibility with physical hardware. The Dell Latitude E6510 still requires a separate test.
