# BRLIB library format v1 proposal

BRLIB is the planned BrightOS library container. The host-side builder and verifier are implemented in `tools/brmeta.py`. No kernel loader or linker for BRLIB exists yet.

## Header

BRLIB reuses the 40-byte little-endian container header layout documented by
BRPKG, with these values:

- Magic: `BRLIB1\0\0`
- Version: 1
- Header size: 40
- Manifest length, payload length, module count, manifest CRC-32, payload CRC-32
- Flags and reserved fields must be zero

The manifest is UTF-8 JSON. Proposed required fields are:

- `format`: `BRLIB`
- `version`: 1
- `name`: library identifier
- `abi`: BrightOS library ABI identifier
- `modules`: ordered array of module records

Each module record identifies a relative payload path, byte offset, byte size,
SHA-256 digest, and an array of exported symbol names with explicit ABI version
and calling convention. Symbol names are case-sensitive and unique within a
library.

## ABI rules

A BRLIB must declare the CPU architecture, bitness, calling convention, and
BrightOS ABI version. Kernel modules and user libraries are separate classes;
user libraries must never be loaded into kernel address space. Native code must
not be executed until relocation formats, import resolution, memory permissions,
and module lifetime rules are fully specified.

## Status

Host tooling:

```sh
python3 tools/brmeta.py lib-pack ROOT manifest.json output.brlib
python3 tools/brmeta.py lib-verify output.brlib
python3 tools/brmeta.py selftest
```

The builder validates paths, exports, ABI metadata, payload ranges, CRC-32, and
per-module SHA-256. Linking, dynamic loading, dependency resolution, and runtime
ABI compatibility checks remain unimplemented.
