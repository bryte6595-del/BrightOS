# BrightOS device-driver architecture

BrightOS keeps bus discovery separate from device drivers. The PCI layer enumerates
functions and exposes bounded configuration-space lookup and command-register
enable operations. A driver must match a device explicitly, validate its BARs,
enable only the resources it needs, and leave unsupported hardware untouched.

## Current driver coverage

| Device class | Current implementation | Important limits |
|---|---|---|
| Legacy IDE storage | ATA PIO across primary/secondary channels and master/slave positions | One selected drive, LBA28, no AHCI/NVMe |
| Ethernet | RTL8139 10/100 PCI driver | Polling only, 32-bit DMA, no interrupt path |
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

## Network layer

The network layer validates Ethernet II frames, ARP headers and IPv4 headers,
including IPv4 header checksums. It polls the RTL8139 receive queue from the
desktop and shell loops. DHCP, ARP address resolution/replies, IP configuration,
ICMP, UDP/TCP sockets, DNS, Wi-Fi and user-facing network configuration remain
future work. A detected NIC is not equivalent to an internet connection.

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
