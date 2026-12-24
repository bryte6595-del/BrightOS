# BrightOS application and BrightStore model

## Goal

BrightOS applications are separately packaged, versioned components. The operating
system image supplies the kernel, core runtime, essential services and a small
set of first-party applications. BrightStore discovers optional packages from a
repository index and installs only packages built for the declared BrightOS ABI
and machine architecture.

This document defines the initial repository and application layout. It does not
claim that the kernel can install packages or that a graphical store exists yet.

## Layer boundaries

1. Kernel: memory protection, scheduling, device interfaces, filesystem and syscall boundary.
2. System services: storage, networking, time, input and future package installation service.
3. Application runtime: stable userspace ABI, process startup, syscall wrappers and library policy.
4. Desktop shell: launcher, taskbar, window manager, notifications and settings integration.
5. Applications: independently versioned user-facing programs.
6. BrightStore: a normal application using repository and package-manager services.

BrightStore must not be a privileged kernel component. Networking, storage and
input are base-system services, not optional applications.

## Source tree conventions

Each application gets its own directory under apps/:

- brightfiles/: file manager
- brightedit/: text and code editor
- brightarchive/: archive utility
- brightsettings/: system settings
- brightstore/: package catalogue and installer UI

An application project should contain README.md, app.json, src/, optional
assets/, tests/, package/manifest.json and package/root/. Generated .brpkg
files belong in a repository package directory, never in the source directory.

## Application manifest

The source-level app.json is descriptive metadata, not an installer instruction.
Required keys:

- format: BRAPP
- version: integer 1
- id: lowercase stable identifier, such as brightos.brightfiles
- name: human-readable display name
- app_version: application release version
- architecture: i386 for the current 32-bit x86 target
- abi: explicit BrightOS userspace ABI identifier
- kind: native or brx
- entry: relative path to the executable within the installed app directory
- category: one short store category
- description: concise plain-text summary

The initial BrightOS i386 syscall ABI v1 is now published in
`include/brightos/abi.h` and `include/brightos/syscall.h`. It provides ABI version discovery, ticks, yield, exit, bounded console write,
and bounded FAT16 root-list/read/write calls through INT 0x80. Filesystem
calls are Ring 3-only, use 8.3 root filenames and cap each transfer at 4096
bytes. This is a deliberately small ABI, not a complete POSIX environment.
Applications must check the ABI version before using it. Native applications
remain experimental until process, memory and device APIs are stable. BRX is currently interpreted in the kernel and is not a secure
userspace sandbox.

## Repository index: BRREPO v1

A repository is a static directory containing .brpkg files and index.json.
Generate and verify it with:

    python3 tools/brrepo.py build repo/packages repo/index.json
    python3 tools/brrepo.py verify repo/index.json repo/packages

The index has this shape:

    {
      "format": "BRREPO",
      "version": 1,
      "architecture": "i386",
      "packages": [
        {
          "id": "brightos.brightfiles",
          "version": "0.1.0",
          "description": "BrightOS file manager",
          "file": "brightfiles-0.1.0.brpkg",
          "size": 12345,
          "sha256": "64 lowercase hexadecimal characters"
        }
      ]
    }

Package records are sorted by filename. A package identity is the pair of id
and version. Duplicate identities and filenames are rejected. Paths must be
canonical, relative, root-level .brpkg filenames. Verification checks size,
SHA-256, BRPKG integrity and agreement between index metadata and package data.

The index is metadata, not publisher authentication. SHA-256 detects content
mismatch but does not prove who published a package. A production store still
needs signed repository metadata, trust roots, expiry/replay protection and a
key-revocation process.

## Install lifecycle requirements

The future package service must implement these operations transactionally:

1. Resolve package ID, version, architecture and ABI compatibility.
2. Download to a temporary location without touching installed files.
3. Verify repository metadata, package digest, BRPKG header, manifest, file
   hashes and all paths.
4. Resolve dependencies and conflicts before changing the filesystem.
5. Stage extraction under a temporary install directory.
6. Check ownership conflicts and available disk space.
7. Atomically publish the new version and update the installed-package database.
8. Preserve the previous version until the new one passes validation.
9. Uninstall only files owned by that package, never user data or another app's files.
10. Record enough state to recover from interruption or rollback.

No package may run install-time scripts as root in the first release. The first
native package format should remain static ELF32, with no dynamic linker or
untrusted kernel modules.

## First-party app order

- BrightFiles: after nested filesystem operations and safe file APIs exist.
- BrightEdit: after reliable write and rename support.
- BrightArchive: userspace archive creation and extraction.
- BrightSettings: expose settings only when corresponding service APIs exist.
- BrightStore: browse, verify and install after network transport and transactional package service exist.

Keep the first system image lean. A browser is a later milestone because it
depends on networking, TLS, fonts, image decoding and a substantial renderer.

## Current implementation status

Already present: BRPKG host builder, verifier and safe extractor; BRLIB and
BRTHEME host-side container tooling; static ELF32 process loading from FAT16
with documented limitations.

Added in this foundation: BRREPO v1 deterministic repository index builder and
verifier, with host-side integrity tests; initial i386 syscall ABI v1 headers, GET_ABI version negotiation, bounded
Ring 3 FAT16 root filesystem calls, public syscall wrappers and a compile-only
header test. The filesystem calls are not yet covered by a dedicated Ring 3
runtime test.

Not implemented: kernel/userspace package installation service, complete
userspace runtime, nested/VFS filesystem API, filesystem syscall runtime tests,
dependency resolution, signed metadata,
rollback, network stack,
TLS client, graphical window manager or BrightStore UI.

A package being buildable, indexable or extractable on a development host does
not mean BrightOS can install or run it. Release notes must distinguish host
tooling, QEMU-tested kernel features and physical-hardware-tested features.
