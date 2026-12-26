# BrightOS 50% Milestone: Acceptance Standard

**The BrightOS project is not certified as 50% complete until every category below scores strictly above 90%.** A category scoring exactly 90% fails. Scores are independent: strong performance in one category cannot compensate for a weak category elsewhere.

This is an intentionally demanding milestone. It represents a broadly usable, installable operating-system foundation, not a claim that the product is feature-complete.

## Certification rule

- Each category is scored independently from 0–100%.
- Every category must score **greater than 90%**.
- Credit requires implemented behavior and repeatable test evidence. Planned, stubbed, compile-only, or untested features receive no implementation credit.
- Emulator results and physical-hardware results must be reported separately.
- A failed required test blocks certification until fixed and rerun.
- The certification record must link to CI runs, test logs, and any hardware test reports.
- Do not publish a 50% completion claim until all seven category thresholds pass.

## Weighted categories and required evidence

The weights preserve the project scorecard, but do not permit averaging around a category failure.

| Category | Weight | Required score | Evidence expected |
|---|---:|---:|---|
| Kernel and system stability | 20% | **>90%** | Clean reproducible build; boot tests; memory/paging, interrupts, scheduling, process isolation and crash-path tests; no known critical regressions |
| Hardware support | 15% | **>90%** | Keyboard, mouse, USB input/storage, display, storage controllers and basic audio tested on representative hardware; compatibility matrix across vendors/generations |
| Filesystems | 10% | **>90%** | FAT16 and FAT32 read/write, directories, long filenames, bounds/error handling, persistence and recovery tests; supported partition layouts documented |
| Networking | 15% | **>90%** | Wired and Wi-Fi support, DHCP, ARP, DNS, usable TCP and UDP, reconnect/renewal/error tests and repeatable network integration tests |
| Desktop experience | 15% | **>90%** | Usable window management, input, file manager, settings, terminal, system status, accessibility/resolution behavior and desktop regression tests |
| Applications | 15% | **>90%** | Functional browser, code editor, archive manager/extractor and essential utilities, with end-to-end launch and workflow tests |
| Installation and maintenance | 10% | **>90%** | Installable USB/ISO, Legacy BIOS and UEFI boot where supported, safe installation, updates, configuration, recovery and image integrity tests |

## Current certification status

**Not certified.** This file defines the acceptance threshold; it does not assert that the current implementation meets it.

The README's feature and limitation sections, source code, test scripts and latest CI runs are the evidence base. Any feature described as incomplete, placeholder, unsupported or untested prevents its category from receiving full credit.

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
5. Record physical hardware tests separately from emulator tests.
6. Re-run all affected checks after the final code change and link the successful workflow runs here.

A green build alone is not certification. A successful ISO build alone is not certification.