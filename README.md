# BrightOS

BrightOS is an original, lightweight 32-bit x86 operating-system project. It boots through GRUB and the Multiboot v1 interface. The project targets a broad range of x86 PCs, not one particular laptop or vendor, and keeps the kernel and first-release feature set deliberately small. Hardware support is capability-driven, with fallbacks where practical.

## Current working milestone

The kernel builds as a freestanding ELF32 image for Intel 80486-compatible CPUs. The bootable ISO is packaged with GRUB. The automated workflow builds the kernel, runs the regression suite, creates the ISO, boots the graphical desktop in QEMU, and exercises the file viewer. Legacy BIOS boot is tested in QEMU. Physical hardware boot and a separate UEFI boot test remain release gates.

### Kernel and memory

- Multiboot v1 startup, GDT, Ring 3 descriptors, TSS, IDT, CPU exception handling, PIC remapping, and a 100 Hz PIT timer.
- Multiboot memory-map parsing and a 4 KiB physical-frame allocator.
- 4 KiB identity paging, supervisor-only kernel mappings, read-only kernel text, and CR0 write protection.
- A bounded early kernel heap, separate user address spaces, Ring 3 tasks, kernel-stack switching, and timer-preemptive scheduling.
- A small syscall ABI for ticks, yielding, task exit, and bounded user-to-kernel writes. User pointers are checked before data is copied.
- Static ELF32 executable loading from FAT16 into an isolated user address space, with cleanup when the process exits.
- A small BRX bytecode interpreter and assembler for simple test applications.

### Desktop and input

- 32-bit RGB linear-framebuffer graphics at supported resolutions, with a VGA/text fallback.
- BrightOS-branded desktop, top bar, dock, desktop icons, movable application window, and PS/2 mouse pointer.
- PS/2 keyboard and mouse input.
- Settings window reports actual mouse, ATA/FAT16 and PCI network discovery state.
- File Manager window with FAT16 root-directory listing and a basic text-file viewer.
- Terminal and Settings windows are currently informational launch surfaces, not complete applications. Pressing Q returns to the full text shell.
- Pointer-only movement now uses a saved-under cursor update instead of repainting the entire desktop. Full redraws are reserved for actual window or application changes.

Desktop keyboard shortcuts:
- `F`: open File Manager.
- `1` through `9`: open a listed root file while File Manager is active.
- `B`: return from the file viewer to the file list.
- `T`: open the Terminal information window.
- `S`: open the live System Settings window.
- `N`: open Network Status.
- `X`: close the active window.
- `Q`: leave the graphical desktop and enter the text shell.

### Network foundation

- PCI network-class discovery and a polling-mode RTL8139 10/100 Ethernet driver with PCI I/O BAR setup, bus mastering, DMA receive ring, transmit buffers and frame polling. A polling Intel 82540EM/e1000 driver is also included, using 32-bit MMIO and DMA descriptor rings. A minimal DHCP client can request and display an IPv4 lease.
- Ethernet II, ARP and IPv4 frame validation, including IPv4 header checksums and boot-time protocol self-tests. After DHCP configuration, BrightOS answers ARP requests for its own address and responds to valid, unfragmented ICMP echo requests (ping).
- Shell `net` diagnostics and a desktop Network Status window. DHCP discovery and lease acquisition are implemented; ARP cache-based outbound resolution, lease renewal, DNS resolution, general TCP/UDP sockets, Wi-Fi and a web browser are not implemented yet.

### Storage and shell

- Legacy ATA PIO discovery across primary/secondary channels and master/slave positions, using the first LBA-capable disk found; bounded polling, LBA28 sector reads and writes, and flush support.
- Partition-aware FAT16 support for superfloppy volumes and primary MBR FAT16 partitions.
- Root-file listing, reading, creation and replacement, plus empty root-directory creation and directory listing.
- A text shell with commands including `help`, `about`, `mem`, `heap`, `paging`, `tasks`, `disk`, `pci`, `usb`, `ls`, `cat`, `write`, `mkdir`, `run`, `exec`, `uptime`, and `clear`.
- Host-side BRPKG and BRLIB container tools, BRPKG extraction with path and symlink checks, and BRTHEME metadata validation.

## Build and test

The default `make` target builds and verifies the kernel without packaging an ISO.

- `make`: build and verify the kernel.
- `make check`: run package metadata self-tests and QEMU kernel/storage/scheduler/application regression tests.
- `make iso`: create `build/brightos.iso`.
- `make clean`: remove generated build files.

The debug-capable kernel ELF remains in `build/brightos.elf`. ISO packaging strips debug sections from the staged kernel copy, preserving the original build artifact while reducing release-image size. The staged kernel is checked again for a valid Multiboot v1 header before GRUB packages it.

## Known limitations and release gates

BrightOS is an early operating-system project, not yet a daily-use desktop replacement.

- Network support includes polling RTL8139 and Intel 82540EM/e1000 drivers, DHCP address acquisition, ARP replies for the assigned address, and ICMP echo replies. ARP cache-based outbound resolution, DHCP renewal, DNS, general TCP/UDP sockets, Wi-Fi, and browser support are not implemented.
- USB support currently discovers PCI USB host controllers only. USB device communication, HID input, and mass storage are not implemented.
- Storage currently supports legacy IDE ATA PIO with FAT16 and AHCI SATA read-only sector I/O. FAT16 now uses a shared block-device interface that selects writable ATA or read-only AHCI. AHCI writes, NVMe, USB storage, FAT32, NTFS, long filenames, nested file creation, and power-loss recovery are not implemented.
- The graphical File Manager is limited to the FAT16 root listing and a small text-file viewer. Terminal and Settings windows are placeholders.
- The process runtime is intentionally small: no dynamic linking, TLS, process arguments, or production userspace ABI. BRX still runs in the kernel-hosted interpreter.
- The scheduler uses a fixed four-task table. The current syscall write operation is bounded to 128 bytes.
- Legacy BIOS boot, the headless kernel regression suite, and the graphical desktop/file-viewer path have been exercised in QEMU. UEFI boot and physical-machine compatibility across vendors and generations still need separate tests.

Passing QEMU tests is useful evidence, not proof that every physical machine will boot. Hardware compatibility must be recorded separately from emulator results.

## Hardware compatibility

BrightOS uses a broad x86 compatibility strategy. PCI discovery is optional, missing ATA storage is non-fatal, and unsupported framebuffer formats fall back to text/VGA where available. The automated test suite now includes a non-PCI ISA PC boot check. See [the hardware compatibility and test strategy](docs/COMPATIBILITY.md) for the supported baseline and current limitations. See [the device-driver architecture](docs/DRIVERS.md) for current driver coverage and the next hardware milestones.

## Project principles

- Original BrightOS kernel code; no Linux kernel.
- Keep the early system small and suitable for older hardware.
- Prefer tested, incremental subsystem work over broad unverified claims.
- Preserve useful debug artifacts while keeping release media lean.
- State clearly what has and has not been implemented or tested.
