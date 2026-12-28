# BrightOS 50% Milestone: Acceptance Standard

**The BrightOS project is not certified as 50% complete until every category below scores strictly above 90%.** A category scoring exactly 90% fails. Scores are independent: strong performance in one category cannot compensate for a weak category elsewhere.

This is an intentionally demanding milestone. It represents a broadly usable, installable operating-system foundation, not a claim that the product is feature-complete.

## Certification rule

- Each category is scored independently from 0–100%.
- Every category must score **greater than 90%**.
- Credit requires implemented behavior and repeatable test evidence. Planned, stubbed, compile-only, or untested features receive no implementation credit.
- Automated emulator results are the required validation baseline. Physical-hardware results are supplementary and are not a release or milestone blocker unless a specific feature explicitly depends on hardware unavailable in the emulator.
- A failed required test blocks certification until fixed and rerun.
- The certification record must link to CI runs, test logs, and any hardware test reports.
- Do not publish a 50% completion claim until all seven category thresholds pass.

## Weighted categories and required evidence

The weights preserve the project scorecard, but do not permit averaging around a category failure.

| Category | Weight | Required score | Evidence expected |
|---|---:|---:|---|
| Kernel and system stability | 20% | **>90%** | Clean reproducible build; boot tests; memory/paging, interrupts, scheduling, process isolation and crash-path tests; no known critical regressions |
| Hardware support | 15% | **>90%** | Keyboard, mouse, supported USB input/storage, display, storage controllers and basic audio exercised in repeatable QEMU device profiles; record exact emulated controllers and unsupported devices. Physical testing is optional. |
| Filesystems | 10% | **>90%** | FAT16 and FAT32 read/write, directories, long filenames, bounds/error handling, persistence and recovery tests; supported partition layouts documented |
| Networking | 15% | **>90%** | Wired and Wi-Fi support, DHCP, ARP, DNS, usable TCP and UDP, reconnect/renewal/error tests and repeatable network integration tests |
| Desktop experience | 15% | **>90%** | Usable window management, input, file manager, settings, terminal, system status, accessibility/resolution behavior and desktop regression tests |
| Applications | 15% | **>90%** | Functional browser, code editor, archive manager/extractor and essential utilities, with end-to-end launch and workflow tests |
| Installation and maintenance | 10% | **>90%** | Installable USB/ISO, Legacy BIOS and UEFI boot where supported, safe installation, updates, configuration, recovery and image integrity tests |

## Current certification status

**Not certified.** This file defines the acceptance threshold; it does not assert that the current implementation meets it.

### Latest verified automated evidence

- [Full kernel, USB, storage, ISO and graphical desktop workflow #677](https://github.com/bryte6595-del/BrightOS/actions/runs/52202359085): **passed**. It includes QEMU UHCI USB boot-keyboard and boot-mouse input, USB mass-storage Bulk-Only Transport, SCSI capacity/read/write, FAT16 USB-volume mounting, file reading, file creation and write/readback, plus the existing kernel, storage, network, ISO and graphical desktop checks.

- [Latest hardware inventory, kernel regression and graphical desktop workflow #651](https://github.com/bryte6595-del/BrightOS/actions/runs/52078951592): **passed**. It exercises the PCI hardware inventory command in QEMU and preserves the existing kernel, storage, network and desktop regression coverage.
- [Earlier kernel, headless regression, ISO and graphical desktop workflow #608](https://github.com/bryte6595-del/BrightOS/actions/runs/52001705314): **passed**. This includes FAT16 multi-cluster write/read, FAT32 mount/list, VFAT long-filename lookup/read, 8 KiB multi-cluster FAT32 create/replace/readback, gateway ARP resolution, UDP DNS A-record lookup for `example.com`, storage, scheduler, shell, application, network, ISO packaging and graphical file-viewer QEMU checks.
- [Bootable USB image workflow #160](https://github.com/bryte6595-del/BrightOS/actions/runs/52001646334): **passed**, including the Legacy BIOS QEMU boot check. The ISO artifact is attached to that run.

These results verify the automated paths exercised by those workflows only. USB evidence is limited to emulated UHCI 1.1 direct-root-port devices; EHCI high-speed USB 2.0, xHCI, hubs and physical USB devices remain unverified. The results also do not demonstrate Wi-Fi, general UDP/TCP socket support, DHCP renewal, a general ARP cache, FAT32 long-filename creation, nested directories, UEFI boot, broad physical-hardware compatibility, a complete browser, a full code editor, or the other release requirements below.

The README's feature and limitation sections, source code, test scripts and CI runs are the evidence base. Any feature described as incomplete, placeholder, unsupported or untested prevents its category from receiving full credit.

## Certification record

Update this section only after reviewing the actual results:

- Kernel and system stability: **Not yet certified**
- Hardware support: **Not yet certified**
- Filesystems: **Not yet certified**
- Networking: **Not yet certified**
- Desktop experience: **Not yet certified**
- Applications: **Not yet certified**
- Installation and maintenance: **Not yet certified**
- Overall 50% milestone: **NOT ACHIEVED**

## Release discipline

Before declaring the milestone:
1. Run the full clean build and regression suite from a clean checkout.
2. Build the installable image and verify its boot catalog and image integrity.
3. Boot the image in QEMU for each supported machine profile.
4. Run subsystem integration tests, including real FAT16/FAT32 read/write and networking tests.
5. Record the exact QEMU machine and device profiles used. Physical hardware tests may add confidence but are not required for this milestone.
6. Re-run all affected checks after the final code change and link the successful workflow runs here.

A green build alone is not certification. A successful ISO build alone is not certification.