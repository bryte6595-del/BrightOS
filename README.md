# BrightOS

[![Build and kernel checks](https://github.com/bryte6595-del/BrightOS/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/bryte6595-del/BrightOS/actions/workflows/build.yml) [![Bootable USB image](https://github.com/bryte6595-del/BrightOS/actions/workflows/usb-image.yml/badge.svg?branch=main)](https://github.com/bryte6595-del/BrightOS/actions/workflows/usb-image.yml)

BrightOS is an original, lightweight 32-bit x86 operating-system project. It boots through GRUB and the Multiboot v1 interface. The project targets a broad range of x86 PCs, not one particular laptop or vendor, and keeps the kernel and first-release feature set deliberately small. Hardware support is capability-driven, with fallbacks where practical.

> **50% milestone rule: BrightOS is considered 50% complete only when every one of the seven acceptance categories scores strictly above 90%.** Scores cannot be averaged across categories. See [the official 50% acceptance standard](docs/50-PERCENT-ACCEPTANCE.md) and [the certification tracking issue](https://github.com/bryte6595-del/BrightOS/issues/11). The milestone is not currently certified.

## Current working milestone

The kernel builds as a freestanding ELF32 image for Intel 80486-compatible CPUs. The latest full GitHub Actions run passed the clean kernel build, headless regression suite, UHCI USB keyboard/mouse input tests, USB flash-drive FAT16 read/write tests, ISO packaging, and graphical desktop/file-viewer QEMU tests. See [full kernel, USB, storage, ISO and graphical desktop workflow run #677](https://github.com/bryte6595-del/BrightOS/actions/runs/52202359085) and [USB image workflow run #160](https://github.com/bryte6595-del/BrightOS/actions/runs/52001646334), also recorded in the [50% acceptance evidence](docs/50-PERCENT-ACCEPTANCE.md). These results are emulator evidence, not physical-hardware certification. Physical hardware boot and separate UEFI boot tests remain release gates.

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
- PS/2 keyboard and mouse input, plus UHCI USB boot-keyboard and boot-mouse input.
- Settings window reports actual mouse, ATA/FAT16 and PCI network discovery state.
- File Manager window with FAT16 root-directory listing, text-file viewing, root-level text-file creation, a bounded text editor, and two-step-confirmed root-file deletion. F2 saves changes and verifies the written bytes by reading the file back from disk. File deletion validates the FAT16 cluster chain and verifies the directory entry is gone.
- Terminal and Settings windows remain informational launch surfaces rather than full interactive applications. Pressing Q returns to the full text shell.
- Pointer-only movement uses a saved-under cursor update instead of repainting the entire desktop. Full redraws are reserved for actual window or application changes.

Desktop keyboard shortcuts:
- `F`: open File Manager.
- `1` through `9`: open a listed root file while File Manager is active.
- `C`: create `NEWFILE.TXT` and enter the text editor (fails safely if the name already exists).
- `E`: edit the currently viewed root file.
- `D` twice: delete the currently viewed root file after confirmation.
- `F2`: save edits to FAT16 and verify the data by reading it back.
- `B`: close the editor, then return from the file viewer to the file list.
- `T`: open the Terminal information window.
- `S`: open the live System Settings window.
- `N`: open Network Status.
- `X`: close the active window.
- `Q`: leave the graphical desktop and enter the text shell.

### Network foundation

- PCI network-class discovery and polling-mode RTL8139 10/100 Ethernet and Intel 82540EM/e1000 drivers, including DMA receive/transmit paths.
- Ethernet II, ARP and IPv4 frame validation, IPv4 header checksums, DHCP address acquisition, replies to ARP requests for the local address, gateway ARP resolution for outbound DNS, ICMP echo replies, and a UDP DNS A-record client.
- Shell `net` diagnostics, `dns HOST` A-record lookup, and a desktop Network Status window.
- DNS currently supports bounded IPv4 A-record lookups over UDP through the DHCP-provided DNS server. There is no general UDP/TCP socket API, Wi-Fi support, DHCP renewal, broad ARP cache, or web browser yet.

### Storage and shell

- Legacy ATA PIO discovery across primary/secondary channels and master/slave positions; bounded polling, LBA28 sector reads/writes and flush support.
- UHCI USB 1.1 device support: boot-protocol HID keyboard/mouse input and USB mass-storage Bulk-Only Transport with SCSI READ10/WRITE10, registered through the shared block-device layer. QEMU tests mount a FAT16 USB disk, read an existing file, create a file, and read it back.
- AHCI SATA discovery, IDENTIFY DEVICE and bounded read-only LBA48 sector reads through the shared block-device interface.
- FAT16 support for superfloppy volumes and primary MBR FAT16 partitions, including root-file listing, reading, creation/replacement, deletion, and basic directory operations.
- FAT32 support for superfloppy and primary MBR volumes, including VFAT long-filename listing/lookup, file reads, and 8.3 root-file creation/replacement. Writes are bounded to 128 clusters per file. QEMU tests cover long-name reads and multi-cluster create/replace/readback. Long-filename creation/writes, nested directories, GPT partition discovery and FSInfo/free-space updates are not implemented; non-ASCII UTF-16 names display as `?`.
- A text shell with commands including `help`, `about`, `mem`, `heap`, `paging`, `tasks`, `disk`, `pci`, `usb`, `ls`, `cat`, `write`, `mkdir`, `rm`, `run`, `exec`, `uptime`, `clear`, and `fat32test` (QEMU-only destructive FAT32 regression) and `dns HOST`.
- Host-side BRPKG and BRLIB container tools, BRPKG extraction with path and symlink checks, and BRTHEME metadata validation.

## Build and test

- `make`: build and verify the kernel.
- `make check`: run package metadata self-tests and QEMU kernel/storage/scheduler/application regression tests.
- `make iso`: create `build/brightos.iso`.
- `make clean`: remove generated build files.

The debug-capable kernel ELF remains in `build/brightos.elf`. ISO packaging strips debug sections from the staged kernel copy, preserving the original build artifact while reducing release-image size. The staged kernel is checked again for a valid Multiboot v1 header before GRUB packages it.

## Known limitations and release gates

BrightOS is an early operating-system project, not yet a daily-use desktop replacement.

- Network support has no Wi-Fi, general TCP/UDP socket API, DHCP renewal or general ARP cache. UDP is currently used for DNS A-record lookups only. A DHCP lease and local ICMP handling are not general internet connectivity.
- USB support currently targets UHCI 1.1 direct-root-port devices. USB HID keyboard/mouse input and USB mass-storage FAT16 read/write are implemented and QEMU-tested. EHCI high-speed USB 2.0, xHCI USB 3.x, hubs, hotplug recovery and physical-device validation remain incomplete.
- AHCI is read-only; NVMe, USB storage, FAT32 nested directories, long-filename creation/writes, NTFS and power-loss recovery are not implemented. FAT32 root-file writes are limited to 128 clusters and do not update FSInfo free-space metadata.
- The graphical File Manager is limited to root listing and a small text-file viewer. Terminal and Settings windows are placeholders.
- The process runtime is intentionally small: no dynamic linking, TLS, process arguments or production userspace ABI. BRX still runs in the kernel-hosted interpreter.
- The scheduler uses a fixed four-task table. The current syscall write operation is bounded to 128 bytes.
- Legacy BIOS boot and selected QEMU paths have been exercised. UEFI boot and physical-machine compatibility across vendors and generations still need separate tests.

Passing QEMU tests is useful evidence, not proof that every physical machine will boot. Hardware compatibility must be recorded separately from emulator results.

## Hardware compatibility

BrightOS uses a broad x86 compatibility strategy. PCI discovery is optional, missing ATA storage is non-fatal, and unsupported framebuffer formats fall back to text/VGA where available. The automated test suite includes a non-PCI ISA PC boot check and QEMU UHCI USB keyboard, mouse and mass-storage profiles. See [the hardware compatibility and test strategy](docs/COMPATIBILITY.md) and [the device-driver architecture](docs/DRIVERS.md).

## Project principles

- Original BrightOS kernel code; no Linux kernel.
- Keep the early system small and suitable for older hardware.
- Prefer tested, incremental subsystem work over broad unverified claims.
- Preserve useful debug artifacts while keeping release media lean.
- State clearly what has and has not been implemented or tested.
