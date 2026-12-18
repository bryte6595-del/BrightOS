# BrightOS development notes

## Current architecture

The current kernel is an original 32-bit x86 protected-mode kernel loaded by GRUB using the Multiboot v1 protocol. The processor in the target Dell Latitude E6510 supports this mode. A later milestone can add x86-64 long mode.

## Physical memory manager

The physical memory manager reads the Multiboot memory map, tracks 4 KiB frames below 4 GiB, excludes low memory and the kernel/bootloader data, and provides single-frame allocation and release functions. A boot-time self-test allocates three distinct frames, releases them, and checks that the free-frame count returns to its starting value.

The allocator does not yet configure paging, virtual memory, a kernel heap, or protection between processes. Physical frame addresses are returned to kernel code and are not safe to dereference arbitrarily until paging and mapping policies exist.

## Build locally

On Debian or Ubuntu:

```sh
sudo apt-get update
sudo apt-get install build-essential gcc-multilib nasm binutils grub-pc-bin grub-common mtools xorriso qemu-system-x86
make clean check
```

The ISO is written to `build/brightos.iso`. To launch it interactively, run `make run`.

## Automated checks

1. Required toolchain programs are present.
2. NASM assembles the 32-bit entry point with warnings treated as errors.
3. GCC compiles freestanding 32-bit C with warnings treated as errors and no hosted runtime.
4. The linker emits an ELF32 i386 kernel with no unresolved symbols.
5. GRUB recognizes the Multiboot v1 header.
6. GRUB creates a non-empty bootable ISO.
7. QEMU boots the ISO and the serial test verifies both the PMM self-test marker and kernel boot marker.

## Known limitations and next breakpoints

- No IDT, exception handlers, interrupt controller setup, or timer.
- No paging, virtual memory, kernel heap, or user mode.
- No keyboard, disk, filesystem, network, or graphics driver beyond VGA text output.
- No scheduler or process model.
- The allocator currently tracks only the first 4 GiB of physical address space.
- QEMU is the first validation target. Real BIOS firmware, USB boot behavior, and E6510 hardware remain unverified.

## Engineering rule

Do not call the project a complete operating system or claim hardware support until the corresponding subsystem has code and repeatable tests.
