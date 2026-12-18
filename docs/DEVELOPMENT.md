# BrightOS development notes

## Current architecture

The current kernel is an original 32-bit x86 protected-mode kernel loaded by GRUB using the Multiboot v1 protocol. It installs a private flat GDT and a 256-entry IDT. CPU exceptions are reported to the serial console and halt the kernel. The legacy PIC is remapped, IRQ0 drives a 100 Hz PIT tick, and IRQ1 places keyboard scancodes into a small ring buffer.

## Physical memory manager

The physical memory manager reads the Multiboot memory map, tracks 4 KiB frames below 4 GiB, excludes low memory and the kernel/bootloader data, and provides single-frame allocation and release functions. A boot-time self-test allocates three distinct frames, releases them, and checks that the free-frame count returns to its starting value.

The allocator does not yet configure paging, virtual memory, a kernel heap, or protection between processes. Physical frame addresses are returned to kernel code and are not safe to dereference arbitrarily until paging and mapping policies exist.

## Interrupts and timer

The kernel installs exception and IRQ stubs, remaps the master/slave PIC to vectors 32-47, unmasks only timer and keyboard IRQs, and programs PIT channel 0 to approximately 100 Hz. The boot test waits for timer ticks and requires a timer success marker. Keyboard scancodes are queued in a 128-byte ring buffer; key translation, modifiers, and a line editor are future work.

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
2. NASM assembles the 32-bit entry and interrupt stubs.
3. GCC compiles freestanding 32-bit C with warnings treated as errors and no hosted runtime.
4. The linker emits an ELF32 i386 kernel with no unresolved symbols.
5. GRUB recognizes the Multiboot v1 header.
6. GRUB creates a non-empty bootable ISO.
7. QEMU boots the ISO and the serial test verifies PMM, IRQ/timer and kernel boot markers.

## Known limitations and next breakpoints

- No paging, virtual memory, kernel heap, or user mode.
- No keyboard scancode-to-character translation or shell.
- No disk, filesystem, network, or graphics driver beyond VGA text output.
- No scheduler or process model.
- The allocator currently tracks only the first 4 GiB of physical address space.
- QEMU is the first validation target. Real BIOS firmware, USB boot behavior, and E6510 hardware remain unverified.

## Engineering rule

Do not call the project a complete operating system or claim hardware support until the corresponding subsystem has code and repeatable tests.
