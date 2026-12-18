# BrightOS

BrightOS is an original operating-system project targeting legacy x86 PCs.

## Current milestone

BrightOS now boots a 32-bit x86 kernel through legacy BIOS, installs its own GDT and IDT, parses the Multiboot memory map, manages 4 KiB physical frames, handles CPU exceptions, remaps the PIC, runs a 100 Hz PIT timer, receives keyboard IRQs, translates basic PS/2 keyboard input, and provides an interactive VGA text shell.

The kernel includes an early bounded 64 KiB heap with aligned first-fit allocation, freeing, adjacent-block coalescing, and a boot-time allocation/free self-test. The shell supports `help`, `about`, `mem`, `heap`, `uptime`, and `clear`.

GitHub Actions builds the ISO and uses QEMU's virtual keyboard to test shell commands as well as kernel boot. The ELF linker layout separates executable code from writable data and the build rejects writable/executable load segments.

## Project principles

- Original BrightOS kernel code; no Linux kernel.
- Keep the early system small and suitable for older hardware.
- Build and test each kernel subsystem incrementally.
- Be explicit about what has and has not been tested.

## Current limitations

This is an early interactive kernel, not yet a general-purpose operating system. Paging, virtual memory, a page-backed heap, disk drivers, filesystems, multitasking, user mode, application loading, networking, and a graphical desktop are not implemented yet.

The QEMU test is not proof of compatibility with physical hardware. The Dell Latitude E6510 still requires a separate test.
