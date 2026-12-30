# BrightOS implementation roadmap

This roadmap tracks the work required to turn the current kernel prototype into a usable operating system. A subsystem is not complete merely because a header, format document, stub, or host-side tool exists.

## Current baseline

- 32-bit x86 Multiboot v1 kernel with GRUB Legacy BIOS boot and a bootable ISO.
- Physical frame allocator, paging, kernel heap, GDT/TSS, IDT, exceptions, PIC/PIT, and keyboard input.
- Timer-preemptive fixed-table task scheduler, separate address spaces, Ring 3 tasks, a small syscall ABI, and bounded static ELF32 process loading.
- ATA PIO with writes, AHCI read-only access, FAT16, and FAT32 with nested 8.3 file/directory operations.
- Framebuffer graphics, a basic desktop, PS/2 mouse/keyboard input, and a limited FAT16 file viewer/editor.
- Polling RTL8139/e1000 Ethernet drivers, DHCP, ARP, ICMP echo replies, and DNS A-record lookup over UDP; no general TCP/UDP sockets or browser.
- Ring 3 static ELF32 process loading, a small syscall ABI, BRX interpreter, and host-side BRPKG/BRLIB/BRTHEME tools.
- QEMU regression coverage for boot, memory, task isolation, storage, shell, networking primitives, desktop/file viewer, and ISO packaging. See README for exact current limits.

## Work stages

### 1. Boot and platform foundation
- [x] Preserve the existing Multiboot v1 kernel entry path and GRUB configuration.
- [x] Build the bootable ISO and validate its Legacy BIOS boot path under QEMU.
- [ ] Validate the UEFI boot path under OVMF.
- [ ] Test the image from USB on physical Legacy BIOS hardware without writing to internal disks.
- [ ] Add boot diagnostics and a documented recovery path.

Development CI boots the ELF kernel directly with QEMU and does not package an ISO.

### 2. Kernel runtime and executable model
- [ ] Replace the fixed four-task table with dynamic task allocation and safe reclamation.
- [ ] Define a stable userspace ABI and syscall error model.
- [x] Add strict ELF32 validation and a bounded static-image mapper with page allocation, segment permissions, BSS zeroing, rollback, and unload tests.
- [x] Launch static ELF32 images from FAT16 as Ring 3 processes with a private user stack and exit/reclamation lifecycle.
- [ ] Add user-space startup/runtime support and process arguments/environment.
- [ ] Add wait/exit, parent-child relationships, and robust scheduler tests.
- [ ] Add user/kernel boundary fuzz and malformed executable tests.

### 3. Storage and filesystems
- [ ] Add a block-device abstraction and device enumeration.
- [x] Add read-only PCI configuration-space enumeration; storage-controller identification and driver binding remain pending.
- [ ] Add filesystem support beyond the current FAT16 subset.
- [ ] Add nested paths, create/read/write/rename/delete, long filenames, and metadata.
- [ ] Add caching, error handling, and crash-consistency tests.
- [ ] Keep destructive tests confined to disposable emulator disks.

### 4. Hardware and input
- [x] Add PCI bus enumeration (read-only discovery only).
- [ ] Add PCI driver registration and safe device initialization.
- [ ] Add PS/2 mouse input and pointer events.
- [ ] Add USB host-controller support and USB keyboard/storage drivers.
- [ ] Add ACPI discovery, power management, and reboot/shutdown.
- [ ] Add audio and broader hardware support only after stable driver interfaces exist.

### 5. Graphics and desktop
- [x] Add a framebuffer-backed text console with VGA fallback.
- [ ] Move from framebuffer text output to a pixel-oriented graphics API.
- [ ] Add rectangle, bitmap, font, clipping, and double-buffer primitives.
- [ ] Add an input event queue and mouse cursor.
- [ ] Add a window manager, focus, z-order, decorations, and compositing.
- [ ] Add desktop shell, taskbar/panel, launcher, settings, and file manager.
- [ ] Add theme loading only after the graphics and windowing APIs stabilize.

### 6. Networking and applications
- [x] Add PCI network discovery and polling RTL8139/e1000 Ethernet drivers.
- [x] Add bounded DHCP, ARP, IPv4 validation, ICMP echo replies, and DNS A-record lookup over UDP.
- [ ] Add a general UDP/TCP socket API and protocol regression tests.
- [ ] Add a bounded network download client and userspace network tools.
- [ ] Move BRX execution out of the kernel and define a stable application ABI.
- [ ] Add core applications after process, filesystem, graphics, and network APIs stabilize.

### 7. Update system and release delivery
- [x] Generate a release manifest for ISO contents with file paths, sizes, and SHA-256 hashes.
- [x] Verify the release manifest as part of ISO creation and run its host-side self-test in CI.
- [x] Add host-side Ed25519 signing and signature-verification commands for release manifests, with tamper-detection tests.\n- [ ] Provision trusted public keys, define key rotation/revocation, implement in-OS signature verification, and enforce anti-rollback checks.
- [ ] Define a persistent installed-system layout separate from read-only installation media.
- [ ] Add safe update staging, path validation, disk-space checks, and interruption tests.
- [ ] Add an install journal or versioned application slots with recoverable activation.
- [ ] Install and roll back an application package before attempting kernel updates.
- [ ] Add versioned kernel slots, boot-entry switching, first-boot health checks, and automatic fallback.
- [ ] Add update status and restart/recovery controls to Settings.
- [ ] Keep the bootable ISO as the fresh-install and recovery image; do not require it for routine app updates.

### 8. Installation, security, and compatibility
- [ ] Create a non-destructive live environment and installer.
- [ ] Require explicit target-disk selection and show destructive operations before execution.
- [ ] Add user accounts, permissions, authentication, and secure defaults.
- [ ] Add reproducible builds, signed artifacts, and release verification.
- [ ] Validate Legacy BIOS and UEFI boot paths on QEMU, then test physical systems across vendors.
- [ ] Publish a feature matrix that distinguishes implemented, QEMU-tested, and hardware-tested features.

## Release rule

Do not label BrightOS a daily-use desktop OS until the general executable loader, stable userspace ABI, reliable filesystem, input stack, graphical desktop, networking, installer, and security model are implemented and tested. Keep the current bootable developer ISO separate from any installer image.


## Update-first development direction

BrightOS is being developed toward an installed system that receives verified
updates in place. The release ISO remains for fresh installation and recovery.
The update design, security requirements, and current implementation boundary
are documented in [UPDATE_SYSTEM.md](UPDATE_SYSTEM.md). A release manifest is
now the first implementation step; it is an integrity inventory, not yet a
signed update feed or an updater.
