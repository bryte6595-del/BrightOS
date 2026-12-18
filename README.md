# BrightOS

BrightOS is an original operating-system project targeting legacy x86 PCs.

## Current milestone

The 32-bit legacy-BIOS kernel now installs its own flat GDT, parses the Multiboot physical memory map, initializes a 4 KiB physical frame allocator, installs an IDT with CPU exception handlers, remaps the PIC, starts a 100 Hz PIT timer, and queues keyboard IRQ scancodes.

GitHub Actions builds the ISO and boots it in QEMU. The serial-console smoke test requires the PMM, timer/IRQ, and kernel boot self-test markers.

## Project principles

- Original BrightOS kernel code; no Linux kernel.
- Keep the early system small and suitable for older hardware.
- Build and test each kernel subsystem incrementally.
- Be explicit about what has and has not been tested.

## Current limitations

This is still an early kernel, not a complete operating system. Paging, virtual memory, a kernel heap, disk drivers, filesystems, multitasking, user mode, application loading, networking and a graphical desktop are not implemented yet. Keyboard IRQ scancodes are queued but not yet translated into characters or exposed through a shell.

The QEMU test is not proof of compatibility with physical hardware. The Dell Latitude E6510 still requires a separate test.
