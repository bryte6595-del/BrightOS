# BrightOS BRX bytecode format, version 1

BRX is the first BrightOS application format. Version 1 is a compact bytecode format interpreted by the kernel's BRX virtual machine. It is not native x86 machine code and does not yet run in a hardware-protected user process.

## File header

All multi-byte integers are little-endian. The header is exactly 20 bytes.

| Offset | Size | Meaning |
|---:|---:|---|
| 0 | 4 | ASCII magic `BRX1` |
| 4 | 2 | Version, currently 1 |
| 6 | 2 | Header size, currently 20 |
| 8 | 4 | Bytecode size |
| 12 | 4 | Entry offset relative to bytecode start |
| 16 | 4 | Additive bytecode checksum modulo 2^32 |

The loader rejects mismatched sizes, out-of-range entry offsets, unsupported versions, bad magic, and checksum failures. The current loader limits an application file to 4096 bytes.

## Instruction set

| Opcode | Instruction | Operand |
|---:|---|---|
| `0x01` | `PRINT` | One-byte length followed by that many ASCII bytes |
| `0x02` | `PRINT_U32` | Four-byte unsigned integer |
| `0x03` | `MEMORY` | None; prints available physical frames |
| `0x04` | `YIELD` | None; yields to the cooperative kernel scheduler |
| `0x05` | `CLEAR` | None; clears the text console |
| `0xFF` | `HALT` | None; exits the application |

The interpreter checks every operand against the code boundary and enforces a 4096-instruction budget. Version 1 has no jumps, loops, file writes, arbitrary memory access, or system-call interface.

## Assembler

The source assembler is `tools/brxasm.py`. Example:

```sh
python3 tools/brxasm.py apps/hello.brs build/hello.brx
```

The FAT16 shell command `run hello` automatically looks for `HELLO.BRX`.

## Security and limitations

The interpreter validates file structure and instruction bounds, but it runs in kernel mode and shares kernel memory. It is not a security boundary. There is no user-mode CPU privilege separation, independent application address space, signed package format, dynamic linking, or access-control model yet.
