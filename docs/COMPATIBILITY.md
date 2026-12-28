# BrightOS hardware compatibility strategy

BrightOS is developed for a broad range of x86 PCs. No single laptop or desktop model is the project definition or the only supported target.

## Baseline and design rules

- Keep the kernel's baseline at 32-bit x86 / Intel 80486-compatible instructions until a separately planned architecture transition is justified.
- Keep the boot protocol standards-based (GRUB Multiboot v1) and retain a Legacy BIOS boot path.
- Treat optional hardware discovery as optional. Missing PCI discovery, ATA storage, a framebuffer, or a PS/2 mouse must not be confused with a fatal CPU or memory initialization failure.
- Prefer capability detection over assumptions about a particular vendor, model, display resolution, or peripheral.
- Keep a usable text/VGA fallback when a supported linear framebuffer is unavailable.
- Never write to detected disks during hardware discovery or first boot. Storage writes require an explicit user action.
- Keep physical hardware claims separate from QEMU results; QEMU is the required development and regression environment, while physical testing is supplementary.

## Current hardware coverage

| Area | Current support | Compatibility boundary |
|---|---|---|
| CPU | 32-bit x86, i486-compatible compiler target | No x86-64 kernel yet |
| Firmware boot | GRUB Multiboot v1, Legacy BIOS hybrid ISO | UEFI path not yet independently validated |
| Memory | Multiboot memory map, 4 KiB frame allocator, paging and bounded kernel heap | Physical frames above 4 GiB are not managed |
| Display | 32-bit RGB linear framebuffer and VGA/text fallback | No UEFI GOP or accelerated GPU driver |
| Keyboard | PS/2 keyboard; UHCI USB boot-keyboard descriptor enumeration | USB HID reports are not yet delivered as keystrokes |
| Pointer | PS/2 mouse; UHCI USB boot-mouse descriptor enumeration | USB HID reports are not yet delivered as pointer events |
| PCI | Mechanism #1 enumeration, class totals for storage/display/audio/network/USB/bridges, class-based discovery and BAR sizing; `hardware` runtime inventory | PCI is optional; non-PCI boot is tested separately; inventory is detection, not proof of driver support |
| Storage | Legacy ATA PIO with FAT16 read/write; FAT32 read-only; AHCI SATA IDENTIFY and read-only LBA48 sector reads through the shared block-device interface | One selected disk; no AHCI writes, NVMe, USB mass storage, NTFS, FAT32 long-name writes, nested directories or GPT partition discovery |
| Network | Polling RTL8139 and Intel 82540EM/e1000; DHCP address acquisition; gateway ARP resolution; UDP DNS A-record lookups; ARP replies and ICMP echo replies | No Wi-Fi, general TCP/UDP sockets, DHCP renewal or full internet application stack |

## Test strategy

The automated QEMU matrix currently covers:

1. QEMU PC with PCI, IDE storage, framebuffer, PS/2 keyboard and mouse.
2. QEMU ISA PC without PCI, proving that PCI absence is not fatal.
3. ATA disk positions including primary master, primary slave and secondary master.
4. QEMU Q35 with an AHCI SATA disk, including IDENTIFY and bounded sector reads.
5. QEMU RTL8139 and Intel e1000 network-device initialization and DHCP lease acquisition.
6. FAT16 root-file creation/replacement, directory creation, multi-cluster write/read, and FAT32 mount/root-list/file-read paths.
7. Legacy BIOS boot from the generated hybrid ISO and the graphical desktop/file-viewer path.

The current automated checks do not yet cover physical USB devices, USB HID input, USB mass-storage data transfers, Wi-Fi, DNS, general TCP/UDP, FAT32 writes, UEFI boot, or a broad physical-hardware compatibility matrix.

Run the `hardware` shell command in each supported QEMU profile and record its output together with the machine type, CPU model, memory size, framebuffer, PCI inventory, input devices and storage controller. This makes unsupported devices visible instead of silently treating all unknown hardware as equivalent. A passing emulator test certifies only the emulated profile and is not a claim about every physical machine. Physical testing is supplementary, not a blocker for the automated development milestone.

## Near-term priorities

- Complete USB UHCI HID input and mass-storage transfers, then add EHCI/xHCI coverage for USB 2/3 controllers.
- Complete the network stack with outbound ARP resolution, DNS, general UDP/TCP sockets and Wi-Fi support.
- Extend FAT32 to safe writes, long filenames, nested directories and GPT partition discovery.
- Add UEFI boot/GOP support and independently validate it.
- Build a physical test matrix across multiple vendors and hardware generations, recording only verified capabilities.
