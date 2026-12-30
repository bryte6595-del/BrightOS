# BrightOS update system design

## Goal

BrightOS should be installed once and receive normal application and system
improvements without requiring a new ISO for every change. The ISO remains the
fresh-install and recovery image. An update is a separately verified release
that the installed system can stage and activate.

This document describes the intended design. It is not a claim that an updater
or an installer exists today.

## What exists now

- The build produces a bootable Legacy BIOS ISO for the current i386 target.
- The ISO contains the kernel and the Ring 3 Files application.
- Host-side BRPKG tooling can build, verify, and safely extract package files.
- FAT16 and FAT32 code can write to supported ATA-backed volumes, but the
  current filesystem interfaces and boot layout are not a safe system-upgrade
  mechanism.
- Network support can obtain DHCP configuration and perform bounded DNS A
  lookups. There is no general TCP socket API or HTTPS client.
- The ISO build now includes `release.json`, a SHA-256 inventory of the staged
  release files. The host tool can create and verify this inventory.

The release manifest detects missing or modified files. The host-side tool now
supports detached Ed25519 signatures using OpenSSL: a release operator can
sign the exact manifest bytes with a private key, and a verifier can check the
signature using the corresponding public key. The self-test creates a temporary
key pair and confirms that a changed manifest is rejected.

This is not yet enabled as an automatic CI release-signing step, and the BrightOS
kernel does not yet contain an Ed25519 verifier or a trusted public key. Never
put a production private signing key in the repository. The host-side signature
commands are a development and release-tooling step, not an in-OS updater.

## Update design

### 1. Release description

Each published release has a version, target architecture, minimum compatible
system version, and a list of payload files or packages. Each item has a
canonical relative destination, exact byte length, and SHA-256 digest.

The release description must eventually be digitally signed. BrightOS must
ship with a trusted public verification key. The private signing key stays
outside the repository and CI logs. A checksum alone is not a signature.

### 2. Download and verification

The update client first obtains the release description, verifies its signature,
checks the architecture and compatibility requirements, and rejects older
versions unless an explicit recovery operation authorizes them.

It then downloads each required package to a temporary staging area. Every
package is checked against the signed size and SHA-256 before it can be used.
The first transport can be plain HTTP only if signed metadata and payload hashes
are verified before installation; HTTPS should follow when TCP and TLS exist.
Signatures protect authenticity, not privacy.

### 3. Staging and activation

Updates are never written directly over the currently running system files.
The updater writes into a separate staging area, checks available space, checks
every destination path, and verifies the complete staged set before activation.

Application packages should be activated as a unit using an install journal or
a versioned application directory plus one small active-version record. A power
loss must leave either the previous working version or the complete new version,
not a mixture.

Kernel and bootloader updates need a stronger method: keep a known-good boot
entry, install the candidate alongside it, and change the default only after
the candidate is complete. On the next boot, a failed candidate must fall back
to the previous entry. Do not overwrite the only working kernel in place.

### 4. Recovery and rollback

Keep the previous known-good application and kernel versions until the new
version has passed its first-boot health checks. A failed update must be
reversible without a network connection. The recovery ISO remains available
for cases where the disk or boot configuration itself is damaged.

The current FAT implementations do not provide journaling or power-loss
atomicity. The updater must not claim transactional safety until the storage
layer has a tested journal or the system uses independently selectable
versioned slots with a recoverable activation record.

## Implementation stages

1. **Release inventory (started):** generate a deterministic release manifest
   containing version, architecture, paths, sizes, and SHA-256 digests; verify
   it during the ISO build and CI.
2. **Trust (partly started):** host tooling can sign and verify exact release
   manifest bytes with Ed25519; next define production key storage, trusted-key
   provisioning, key rotation/revocation, in-OS signature verification, and
   anti-rollback rules.
3. **Storage safety:** provide a persistent writable system layout, safe
   staging, an install journal or versioned slots, and power-loss tests.
4. **Network transport:** add general TCP sockets and a bounded download client;
   add TLS after the trust and certificate model is defined.
5. **Application updates:** install and roll back a non-system package first.
6. **System updates:** add boot-entry switching, first-boot health checks,
   automatic fallback, and recovery tests.
7. **User interface:** expose update availability, download progress, install
   confirmation, restart requirements, and recovery status in Settings.

## Release and safety rules

- Never install an unsigned or incorrectly signed update.
- Never trust a filename or destination path supplied by an unverified package.
- Never overwrite the only known-good kernel or boot entry.
- Never report an update as installed until verification and activation succeed.
- Preserve user files; updates must target explicit system/application paths.
- Test update interruption at every write/activation boundary in QEMU using
  disposable disk images before enabling updates on real disks.
- Keep ISO creation in CI for fresh installs and recovery, not as the normal
  delivery method for every application change.

## Current status

The host-side release inventory and Ed25519 signing/verification commands are
implemented and covered by a self-test. Production key provisioning, automatic
release signing, in-OS signature verification, downloading, staging, installing,
activation, and rollback are not implemented.
