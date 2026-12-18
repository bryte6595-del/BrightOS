# BrightOS development notes

## Current architecture

The current kernel is an original 32-bit x86 protected-mode kernel loaded by GRUB using the Multiboot v1 protocol. It installs a private flat GDT and a 256-entry IDT. CPU exceptions are reported to the serial console and halt the kernel. The legacy PIC is remapped, IRQ0 drives a 100 Hz PIT tick, and IRQ1 places keyboard scancodes into a ring buffer.

The linker creates separate executable/read-only and writable load segments. The build rejects unresolved symbols and writable/executable ELF load segments.

## Physical memory manager

The physical memory manager reads the Multiboot memory map, tracks 4 KiB frames below 4 GiB, excludes low memory and the kernel/bootloader data, and provides single-frame allocation and release functions. A boot-time self-test allocates three distinct frames, releases them, and checks that the free-frame count returns to its starting value.

The allocator does not yet configure paging, virtual memory, or protection between processes. Physical frame addresses are returned to kernel code and are not safe to dereference arbitrarily until paging and mapping policies exist.

## Kernel heap

An initial 64 KiB heap arena lives in kernel BSS. It uses 8-byte alignment, first-fit allocation, splitting, freeing, invalid/double-free rejection, and adjacent free-block coalescing. The boot-time self-test writes to three allocations, frees them in a non-FIFO order, checks double-free rejection, and confirms the original free-byte count is restored.

This heap is deliberately bounded. It will be replaced by a page-backed heap after paging is implemented.

## Text console and shell

The VGA text console maintains a cursor, handles newlines, backspace, tabs, and scrolling. The PS/2 keyboard IRQ stores scancodes in a bounded ring buffer; the keyboard layer handles basic set-1 key translation, shift and caps lock. The shell supports:

- `help`
- `about`
- `mem`
- `heap`
- `uptime`
- `clear`

The automated QEMU test uses the virtual keyboard to enter `help`, `mem`, `heap`, and `uptime`, then checks serial markers proving the commands were processed.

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
2. NASM assembles the 32-bit entry, GDT, and interrupt stubs.
3. GCC compiles freestanding 32-bit C with warnings treated as errors and no hosted runtime.
4. The linker emits an ELF32 i386 kernel with no unresolved symbols and no writable/executable load segment.
5. GRUB recognizes the Multiboot v1 header.
6. GRUB creates a non-empty bootable ISO.
7. QEMU boots the ISO, waits for PIT ticks, and sends virtual keyboard input to the shell.
8. The serial log must contain PMM, heap, IRQ, boot, help-command, memory-command, and heap-command success markers.

## Known limitations and next breakpoints

- No paging, virtual memory, or page-backed heap.
- No disk, filesystem, network, or graphics driver beyond VGA text output.
- No scheduler or process model.
- The allocator currently tracks only the first 4 GiB of physical address space.
- Keyboard translation is basic and does not yet support a full international layout or all modifier combinations.
- QEMU is the first validation target. Real BIOS firmware, USB boot behavior, and E6510 hardware remain unverified.

## Engineering rule

Do not call the project a complete operating system or claim hardware support until the corresponding subsystem has code and repeatable tests.
