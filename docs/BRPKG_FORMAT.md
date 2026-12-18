# BRPKG package format v1

BRPKG is the planned installable package container for BrightOS. The host-side
builder and verifier are implemented in `tools/brpkg.py`; the kernel package
installer is not implemented yet. The kernel FAT16 layer can create new 8.3 files in the root directory and create empty root subdirectories, but it cannot install packages into the running OS yet.

## Binary layout

All integers are unsigned little-endian. The fixed header is 40 bytes and uses
the structure `<8sHHIIIIIII`.

| Offset | Size | Field |
|---:|---:|---|
| 0 | 8 | Magic: `BRPKG1\0\0` |
| 8 | 2 | Format version, currently 1 |
| 10 | 2 | Header size, 40 |
| 12 | 4 | Manifest byte length |
| 16 | 4 | Payload byte length |
| 20 | 4 | File count |
| 24 | 4 | CRC-32 of manifest bytes |
| 28 | 4 | CRC-32 of payload bytes |
| 32 | 4 | Flags, must be zero in v1 |
| 36 | 4 | Reserved, must be zero |

The header is followed by a UTF-8 JSON manifest and then the concatenated file
payload. File offsets in the manifest are relative to the start of the payload.
Files are stored in canonical lexical path order.

## Manifest

Required fields:

- `format`: `BRPKG`
- `version`: integer 1
- `id`: lowercase package identifier using `a-z`, `0-9`, dot, underscore, or hyphen
- `package_version`: non-empty version string
- `files`: array of file records

Each file record contains `path`, `offset`, `size`, and lowercase hexadecimal
`sha256`. Paths must be relative POSIX paths. Absolute paths, backslashes,
parent traversal, duplicate paths, symbolic links, gaps, overlaps, and trailing
unreferenced payload bytes are rejected.

## Host tooling

```sh
python3 tools/brpkg.py pack ROOT manifest.json output.brpkg
python3 tools/brpkg.py verify output.brpkg
python3 tools/brpkg.py extract output.brpkg install-root
python3 tools/brpkg.py selftest
```

The extractor verifies the package before writing, rejects path traversal and
symbolic-link traversal, and refuses to overwrite existing files unless
`--force` is supplied. The self-test covers deterministic packing,
verification, CRC/SHA integrity, extraction, overwrite refusal, corruption
rejection, and path-traversal rejection.

## Security and current limitations

CRC-32 detects accidental corruption; SHA-256 verifies each file's content.
Neither authenticates the publisher. Package signatures, trust roots, dependency
resolution, install transactions, rollback, and kernel-side installation must
be designed before packages can be installed safely. BRPKG v1 is a container,
not a claim of a working package manager.
