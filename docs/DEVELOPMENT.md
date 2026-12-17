# BrightOS development notes

## Scope of this milestone

This repository currently targets a small x86 kernel prototype booted by GRUB using the Multiboot v1 handoff. The kernel is original BrightOS code. GRUB, NASM, GCC/binutils, QEMU, and ISO tooling are external development tools, not components copied from another operating-system kernel.

The initial entry point is 32-bit protected mode. This is a deliberate compatibility-first step and is supported by the 64-bit-capable Intel Core i5 M 540 in the target Dell Latitude E6510. It does not yet provide long mode, paging, a heap, interrupts, drivers, a filesystem, networking, or a desktop.

## Build locally

On Debian or Ubuntu:

```sh
sudo apt-get update
sudo apt-get install build-essential gcc-multilib nasm binutils grub-pc-bin grub-common xorriso qemu-system-x86
make clean check
```

The ISO is written to `build/brightos.iso`. To launch it interactively, run `make run`.

## Checks performed by the build

1. Required tools are present.
2. NASM assembles the 32-bit entry point with warnings treated as errors.
3. GCC compiles freestanding 32-bit C with warnings treated as errors and no hosted runtime.
4. The linker emits an ELF32 i386 kernel.
5. `grub-file` recognizes the Multiboot v1 header.
6. `grub-mkrescue` creates a non-empty ISO.
7. QEMU boots the ISO and the smoke test looks for `BRIGHTOS_BOOT_OK` on the serial console.

A passing emulator test is not proof of physical-hardware compatibility. The E6510 still needs a separate real-machine test.

## Known limitations and next breakpoints

- No 64-bit kernel mode yet; the current kernel is a 32-bit bootstrap.
- No memory map parsing or memory manager; the Multiboot info pointer is intentionally not consumed yet.
- No IDT, interrupt controller setup, timer, scheduler, or user mode.
- VGA text and COM1 serial output are assumed to be available in the initial PC-compatible environment.
- No disk writes are performed. The first milestone is read-only and safe to test from an ISO.
- QEMU is the first validation target. Real BIOS firmware, USB boot behavior, and the E6510 graphics path remain unverified.

## Engineering rule

Do not call the project a complete operating system or claim hardware support until the corresponding subsystem has code and repeatable tests.
