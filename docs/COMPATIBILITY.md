# BrightOS hardware compatibility strategy

BrightOS is developed for a broad range of x86 PCs. No single laptop or desktop model is the project definition or the only supported target.

## Baseline and design rules

- Keep the kernel's baseline at 32-bit x86 / Intel 80486-compatible instructions until a separately planned architecture transition is justified.
- Keep the boot protocol standards-based (GRUB Multiboot v1) and retain a Legacy BIOS boot path.
- Treat optional hardware discovery as optional. Missing PCI discovery, ATA storage, a framebuffer, or a PS/2 mouse must not be confused with a fatal CPU or memory initialization failure.
- Prefer capability detection over assumptions about a particular vendor, model, display resolution, or peripheral.
- Keep a usable text/VGA fallback when a supported linear framebuffer is unavailable.
- Never write to detected disks during hardware discovery or first boot. Storage writes require an explicit user action.
- Keep physical hardware claims separate from QEMU results.

## Current hardware coverage

| Area | Current support | Compatibility boundary |
|---|---|---|
| CPU | 32-bit x86, i386 instruction baseline | No x86-64 kernel yet |
| Firmware boot | GRUB Multiboot v1, Legacy BIOS path | UEFI path not yet independently validated |
| Memory | Multiboot memory map, 4 KiB frame allocator | Physical frames above 4 GiB are not managed |
| Display | 32-bit RGB linear framebuffer | Other framebuffer formats fall back to text/VGA |
| Keyboard | PS/2 keyboard | USB HID not implemented |
| Pointer | PS/2 mouse | USB HID not implemented |
| PCI | Mechanism #1 enumeration | PCI is optional; non-PCI boot is tested separately |
| Storage | Legacy ATA PIO with FAT16; AHCI SATA IDENTIFY and read-only LBA48 sector reads | AHCI not integrated with FAT16 and has no writes; no NVMe, USB mass storage, FAT32 or NTFS |
| Network | Polling RTL8139 and Intel 82540EM/e1000; DHCP; ARP replies; ICMP echo replies | No ARP cache-based outbound resolution, DNS, general TCP/UDP sockets, Wi-Fi or browser |

## Test strategy

The automated matrix should grow from generic environments rather than a list of laptop-specific exceptions:

1. QEMU PC with PCI, IDE storage, framebuffer, PS/2 keyboard and mouse.
2. QEMU ISA PC without PCI, proving that PCI absence is not fatal.
3. QEMU with no usable framebuffer, proving text fallback.
4. QEMU storage variants, including absent disk and unsupported media, proving boot continues safely.
5. Physical machines from more than one vendor and generation, recording firmware mode, CPU family, memory map, framebuffer format, PCI inventory, input devices and storage controller.
6. UEFI boot and x86-64 support only after explicit implementation and independent test coverage.

A passing emulator test is not a physical hardware certification. A machine should be marked compatible only for the features that were actually tested on it.

## Near-term priorities

- Finish a non-PCI boot test and add explicit framebuffer fallback coverage.
- Add safe PCI class-based controller inventory without enabling device bus mastering prematurely.
- Integrate the verified AHCI read path and legacy ATA behind one block-device interface before adding AHCI writes, NVMe or USB mass storage.
- Add FAT32 on top of that block-device interface.
- Add USB host-controller and HID support as separate stages.
- Add network-device abstraction before individual Ethernet drivers and the network stack.
