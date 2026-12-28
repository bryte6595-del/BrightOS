# BrightOS device-driver architecture

BrightOS keeps bus discovery separate from device drivers. Filesystems consume a common 512-byte block-device facade rather than calling controller drivers directly. The PCI layer enumerates functions and exposes class totals for storage, display, audio, network, USB and PCI bridges, bounded configuration-space lookup by vendor/device or class code, PCI BAR sizing for I/O, 32-bit and 64-bit MMIO resources, and command-register enable operations. The shell `hardware` command reports the detected controller classes alongside active display, ATA/AHCI and network paths. A driver must match a device explicitly, validate its BARs, enable only the resources it needs, and leave unsupported hardware untouched.

## Current driver coverage

| Device class | Current implementation | Important limits |
|---|---|---|
| Legacy IDE storage | ATA PIO across primary/secondary channels and master/slave positions | One selected drive, LBA28 |
| AHCI storage | PCI class-code discovery, uncached ABAR mapping, SATA IDENTIFY and bounded read-only LBA48 sector reads; exposed through the common block-device facade | No AHCI writes, NCQ, interrupts or multi-disk selection |
| Ethernet | RTL8139 10/100 and Intel 82540EM/e1000 PCI drivers | Polling only, 32-bit DMA, no interrupt path; e1000 support currently targets 8086:100E |
| Keyboard | PS/2 set-1 and UHCI USB boot-keyboard HID reports translated into set-1 input | USB 1.1 UHCI only; no EHCI/xHCI or hubs |
| Pointer | PS/2 mouse and UHCI USB boot-mouse HID reports translated into pointer events | USB 1.1 UHCI only; no EHCI/xHCI or hubs |
| Display | Multiboot linear RGB framebuffer and VGA/text fallback | No UEFI GOP or accelerated GPU driver |

## USB UHCI host-controller and device support

The UHCI driver discovers class 0C:03:00 controllers, validates the I/O BAR, enables PCI I/O and bus mastering, allocates a 4 KiB-aligned frame list and transfer schedule below 4 GiB, resets root ports, assigns USB device addresses, and reads device/configuration descriptors. Control transfers support device/configuration requests and HID class setup. Interrupt transfers poll boot-protocol HID keyboards and mice; keyboard reports are translated into the existing set-1 input path, while mouse reports enter the existing pointer-event queue. The mass-storage driver implements USB Bulk-Only Transport with SCSI INQUIRY, READ CAPACITY(10), READ(10) and WRITE(10), registers a 512-byte USB disk through the shared block-device facade, and mounts FAT16 from that device. QEMU regression tests exercise direct-root-port USB keyboard and mouse input, plus USB flash-drive FAT16 file read, create, write and readback.

This implementation currently targets UHCI 1.1 full/low-speed devices. EHCI high-speed USB 2.0, xHCI USB 3.x, USB hubs, hotplug/removal recovery, multiple simultaneous mass-storage devices, and physical-device validation remain future work.

## RTL8139 driver model

The RTL8139 driver locates vendor/device 10EC:8139 through PCI configuration space, requires an I/O BAR, enables PCI I/O decoding plus bus mastering, resets the adapter, reads its MAC address, sets up an aligned receive ring and transmit buffers, and uses bounded polling. Missing hardware, an unsupported BAR mapping or a failed reset must not prevent BrightOS from booting.

DMA currently uses the 32-bit identity-mapped kernel address space. This is not yet a general DMA mapping API and must be replaced before broader bus-mastering devices are added.

## DMA memory

The PMM allocates aligned contiguous frame runs. `dma_alloc` wraps this with size, alignment and DMA address-width constraints, returning both an identity-mapped virtual address and the physical address consumed by bus-mastering hardware. The current implementation is limited to 32-bit physical addresses and identity mapping; it is not yet an IOMMU-aware or general cache-coherency abstraction.

PCI MMIO regions can be remapped with page-level write-through/cache-disable attributes before device register access; the e1000 path verifies this mapping.

## Intel e1000 driver

The e1000 driver targets Intel 82540EM PCI ID 8086:100E, including QEMU's emulated adapter. It uses a 32-bit MMIO BAR, DMA descriptor rings, separate receive/transmit buffers and bounded polling. It is not a universal e1000/e1000e driver and does not yet support interrupt moderation or 64-bit DMA.

## Network layer

The network layer validates Ethernet II frames, ARP headers and IPv4 headers, including IPv4 header checksums. It polls either supported NIC from desktop and shell loops. A minimal DHCP client sends DISCOVER/REQUEST and accepts OFFER/ACK responses, exposing the assigned IPv4 address, subnet, gateway and DNS values internally. BrightOS answers ARP requests for its leased IPv4 address, resolves the default gateway MAC with an ARP request/reply exchange, responds to valid unfragmented ICMP echo requests, and issues bounded UDP DNS A-record queries to the DHCP-provided DNS server. The shell exposes this lookup as `dns HOST`.

DNS packet construction includes a bounded QNAME encoder, transaction ID matching, IPv4/UDP length checks, compressed-name skipping and A/IN answer extraction. The QEMU integration test boots with user-mode networking, acquires DHCP configuration, resolves `example.com`, and checks the returned A record path.

This is not a general socket API: general UDP/TCP sockets, Wi-Fi, DHCP renewal, a general ARP cache, IPv6, TLS and user-facing network configuration remain future work. A DHCP lease and DNS lookup do not by themselves provide a complete browser or general internet application stack.

## FAT32 filesystem

FAT32 mounts superfloppy or primary-MBR FAT32 volumes through the shared block-device interface. It validates volume geometry and cluster-count bounds, traverses the FAT32 root-directory cluster chain, lists VFAT long filenames and 8.3 aliases, looks up and reads regular files, and creates/replaces root files using 8.3 names with bounded cluster allocation. File data is written before FAT links and the directory entry are published; FAT copies are updated, and replaced chains are reclaimed after commit. Writes are limited to 128 clusters per file. Long-filename creation/writes, nested directories, GPT partition discovery and FSInfo/free-space updates are not implemented. Non-ASCII UTF-16 long-name characters currently display as `?`. The QEMU regression formats a FAT32 test disk, copies a seed file, then checks shell mount/list/read, root-file creation, and an 8 KiB multi-cluster create/replace/readback cycle. The destructive `fat32test` shell command refuses to run unless the attached ATA disk is exactly the disposable 128 MiB QEMU test image.

## Compatibility priorities

The PCI layer sizes I/O, 32-bit MMIO and 64-bit MMIO BARs while temporarily disabling decode and restoring the original BAR and command register. The RTL8139 and e1000 drivers use the reported BAR type and size before touching device registers. AHCI controllers are identified by class/subclass/programming-interface. The driver enables AHCI mode, maps the ABAR uncached, discovers an attached SATA device, issues IDENTIFY DEVICE and exposes bounded read-only LBA48 sector reads. AHCI writes, NCQ, interrupt handling and multi-disk selection remain disabled.

Next driver milestones:

1. EHCI high-speed USB 2.0 support, USB hub topology, then xHCI USB 3.x support.
2. ARP cache-based outbound resolution, DNS and a general UDP/TCP socket layer.
3. Wi-Fi device support and a usable network configuration path.
4. UEFI boot/GOP support, followed by broader physical-machine validation.

Use `hardware` for a compact runtime inventory and `pci` for PCI class totals. The boot serial log retains per-function BDF, vendor/device and class identifiers for deeper reports. Detection is not driver support: a listed USB controller does not imply USB device I/O, and a listed audio controller does not imply audio playback. QEMU regression tests prove behavior in the tested emulated devices only. They do not certify all controller revisions or physical machines.
