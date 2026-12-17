# BrightOS

BrightOS is an original operating-system project targeting legacy x86 PCs.

## First milestone

The first milestone is a minimal bootable kernel that identifies itself as BrightOS. The initial prototype targets legacy BIOS boot through GRUB/Multiboot and will be tested in an emulator before any attempt is made on physical hardware.

## Project principles

- Original BrightOS kernel code; no Linux kernel.
- Keep the early system small and suitable for older hardware.
- Start with a minimal bootable prototype, then add memory management, drivers, storage, scheduling, and graphics incrementally.
- Be explicit about what has and has not been tested.

## Status

Early development. The first 32-bit legacy-BIOS kernel prototype now builds into a bootable ISO and passes the automated QEMU serial-console smoke test. This is not yet a complete operating system and has not been tested on the Dell Latitude E6510 hardware.
