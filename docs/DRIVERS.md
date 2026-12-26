# BrightOS device-driver architecture

BrightOS keeps bus discovery separate from device drivers. The PCI layer enumerates
functions and exposes bounded configuration-space lookup and command-register
enable operations. A driver must match a device explicitly, validate its BARs,
enable only the resources it needs, and leave unsupported hardware untouched.

## Current driver coverage

| Device class | Current implementation | Important limits |
|---|---|---|
| Legacy IDE storage | ATA PIO across primary/secondary channels and master/slave positions | One selected drive, LBA28, no AHCI/NVMe |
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
mapping; it is not yet an IOMMU-aware or cache-coherency abstraction.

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

## Compatibility priorities

Next driver milestones should be:

1. A common DMA allocation/mapping API with explicit address-width constraints.
2. A PCI driver registry and device-resource ownership.
3. Intel e1000 support as a second widely emulated Ethernet family.
4. AHCI storage and USB xHCI plus USB HID.
5. UEFI GOP and UEFI boot support.
6. Physical-machine tests across multiple vendors and generations.

QEMU regression tests prove behavior in the tested emulated devices only. They do
not certify all RTL8139 revisions or physical machines.
