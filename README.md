# BrightOS

BrightOS is an original operating-system project targeting legacy x86 PCs.

## Current milestone

The kernel boots through legacy BIOS using GRUB/Multiboot v1. It now parses the Multiboot physical memory map and initializes an original 4 KiB physical frame allocator. The allocator is exercised by an automated allocation/free self-test during boot.

## Project principles

- Original BrightOS kernel code; no Linux kernel.
- Keep the early system small and suitable for older hardware.
- Build and test each kernel subsystem incrementally.
- Be explicit about what has and has not been tested.

## Current limitations

This remains an early kernel, not a complete operating system. Paging, a heap, interrupt handling, keyboard input, storage, filesystems, multitasking, user mode, applications, networking and a desktop are not implemented yet. The first allocator manages physical addresses below 4 GiB and does not yet enable paging.

The QEMU test is not proof of compatibility with physical hardware. The Dell Latitude E6510 still requires a separate test.
