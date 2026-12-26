# BrightOS device-driver architecture

BrightOS keeps bus discovery separate from device drivers. Filesystems consume a common 512-byte block-device facade rather than calling controller drivers directly. The PCI layer enumerates
functions and exposes bounded configuration-space lookup by vendor/device or
class code, PCI BAR sizing for I/O, 32-bit and 64-bit MMIO resources, and
command-register enable operations. A driver must match a device explicitly, validate its BARs,
enable only the resources it needs, and leave unsupported hardware untouched.

## Current driver coverage

| Device class | Current implementation | Important limits |
|---|---|---|
| Legacy IDE storage | ATA PIO across primary/secondary channels and master/slave positions | One selected drive, LBA28 |
| AHCI storage | PCI class-code discovery, uncached ABAR mapping, SATA IDENTIFY and bounded read-only LBA48 sector reads; exposed through the common block-device facade | No AHCI writes, NCQ, interrupts or multi-disk selection |
| Ethernet | RTL8139 10/100 and Intel 82540EM/e1000 PCI drivers | Polling only, 32-bit DMA, no interrupt path; e1000 support currently targets 8086:100E |
| Keyboard | PS/2 set-1 input | No USB HID |
| Pointer | PS/2 mouse | No USB HID |
| Display | Multiboot linear RGB framebuffer and VGA/text fallback | No UEFI GOP or accelerated GPU driver |

## RTL8139 driver model

The RTL8139 driver:

1. Locates vendor/device 10EC:8139 through PCI configuration space.
2. Requires an I/O BAR and enables PCI I/O decoding plus bus mastering.
3. Resets the adapter and reads its station MAC address.
4. Sets up an aligned 8 KiB receive ring and four aligned transmit buffers.
5. Enables receive/transmit and uses bounded polling rather than requiring a NIC IRQ.
6. Exposes frame send/receive operations to the network layer.

The driver is intentionally optional. Missing hardware, an unsupported BAR mapping,
or a failed reset must not prevent BrightOS from booting. DMA uses the current
32-bit identity-mapped kernel address space, so this is not yet a general DMA
mapping API and must be replaced before broader bus-mastering devices are added.

## DMA memory

The PMM now allocates aligned contiguous frame runs. `dma_alloc` wraps this with
size, alignment and DMA address-width constraints, returning both an identity-
mapped virtual address and the physical address consumed by bus-mastering hardware.
The current implementation is limited to 32-bit physical addresses and identity
mapping; it is not yet an IOMMU-aware or general cache-coherency abstraction.
PCI MMIO regions can now be remapped with page-level write-through/cache-disable
attributes before device register access; the e1000 path verifies this mapping.

## Intel e1000 driver

The e1000 driver targets the Intel 82540EM PCI ID 8086:100E, including QEMU's
widely used emulated adapter. It uses a 32-bit MMIO BAR, DMA descriptor rings,
separate receive/transmit buffers and bounded polling. It is not a universal
e1000/e1000e driver and does not yet support interrupt moderation or 64-bit DMA.

## Network layer

The network layer validates Ethernet II frames, ARP headers and IPv4 headers,
including IPv4 header checksums. It polls either supported NIC from desktop and
shell loops. A minimal DHCP client now sends DISCOVER/REQUEST and accepts OFFER/
ACK responses, exposing the assigned IPv4 address, subnet, gateway and DNS values
internally. BrightOS now answers ARP requests for its leased IPv4 address and
responds to valid, unfragmented ICMP echo requests addressed to that address.
ARP cache-based outbound resolution, DHCP lease renewal, general UDP/TCP sockets,
DNS resolution, Wi-Fi and user-facing network configuration remain future work.
A DHCP lease plus these local handlers is not yet general internet connectivity.

## FAT32 filesystem\n\nA read-only FAT32 implementation now mounts superfloppy or primary-MBR FAT32 volumes through the shared block-device interface. It validates volume geometry and cluster-count bounds, traverses the FAT32 root directory cluster chain, lists 8.3 entries and reads regular files. FAT32 writes, long-filename display, nested directories, GPT partition discovery and FSInfo/free-space updates are not implemented. A QEMU regression script formats a FAT32 test disk, copies a test file onto it, and exercises mount/list/read through the shell.\n\n## Compatibility priorities

The PCI layer now sizes I/O, 32-bit MMIO and 64-bit MMIO BARs while temporarily disabling decode and restoring the original BAR and command register. The RTL8139 and e1000 drivers use the reported BAR type and size before touching device registers. AHCI controllers are identified by class/subclass/programming-interface. The driver enables AHCI mode, maps the ABAR uncached, discovers an attached SATA device, issues IDENTIFY DEVICE and exposes bounded read-only LBA48 sector reads. The QEMU Q35 regression attaches a test disk and verifies sector-zero reads. AHCI writes, NCQ, interrupt handling and multi-disk selection remain disabled.

The next engineering milestones are:

1. A PCI driver registry with explicit BAR sizing, resource ownership and safe
   device enable/disable operations.
2. Extend the shared block-device facade to multiple disks and route FAT16 reads/writes through it. ATA is writable; AHCI is deliberately read-only.
3. FAT32 support above the shared block-device interface.
4. USB xHCI host-controller initialization, then USB mass storage and USB HID keyboard/mouse support.
5. ARP cache-based outbound resolution, DNS and a general UDP/TCP socket layer.
6. UEFI boot/GOP support, followed by broader physical-machine validation.

QEMU regression tests prove behavior in the tested emulated devices only. They do
not certify all RTL8139 revisions or physical machines.
