#!/usr/bin/env python3
"""Assembler for the first BrightOS BRX bytecode format."""

import argparse
import ast
import pathlib
import struct
import sys

OPCODES = {
    "PRINT": 0x01,
    "PRINT_U32": 0x02,
    "MEMORY": 0x03,
    "YIELD": 0x04,
    "CLEAR": 0x05,
    "HALT": 0xFF,
}
HEADER = struct.Struct("<4sHHIII")


def assemble(source: pathlib.Path) -> bytes:
    code = bytearray()
    saw_halt = False

    for line_number, raw_line in enumerate(
        source.read_text(encoding="utf-8").splitlines(), start=1
    ):
        line = raw_line.strip()
        if not line or line.startswith("#"):
            continue

        command, _, argument = line.partition(" ")
        command = command.upper()
        argument = argument.strip()

        if command == "PRINT":
            try:
                value = ast.literal_eval(argument)
            except (SyntaxError, ValueError) as exc:
                raise ValueError(f"line {line_number}: invalid PRINT string") from exc
            if not isinstance(value, str):
                raise ValueError(f"line {line_number}: PRINT expects a quoted string")
            encoded = value.encode("ascii")
            if len(encoded) > 255:
                raise ValueError(f"line {line_number}: PRINT string exceeds 255 bytes")
            code.extend((OPCODES[command], len(encoded)))
            code.extend(encoded)
        elif command == "PRINT_U32":
            try:
                value = int(argument, 0)
            except ValueError as exc:
                raise ValueError(f"line {line_number}: invalid integer") from exc
            if not 0 <= value <= 0xFFFFFFFF:
                raise ValueError(f"line {line_number}: integer outside u32 range")
            code.append(OPCODES[command])
            code.extend(struct.pack("<I", value))
        elif command in ("MEMORY", "YIELD", "CLEAR", "HALT"):
            if argument:
                raise ValueError(f"line {line_number}: {command} takes no arguments")
            code.append(OPCODES[command])
            saw_halt = saw_halt or command == "HALT"
        else:
            raise ValueError(f"line {line_number}: unknown instruction {command!r}")

    if not saw_halt:
        raise ValueError("program must contain HALT")

    checksum = sum(code) & 0xFFFFFFFF
    header = HEADER.pack(b"BRX1", 1, HEADER.size, len(code), 0, checksum)
    return header + code


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=pathlib.Path)
    parser.add_argument("output", type=pathlib.Path)
    args = parser.parse_args()

    try:
        binary = assemble(args.source)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_bytes(binary)
    except (OSError, ValueError) as exc:
        print(f"brxasm: error: {exc}", file=sys.stderr)
        return 1

    print(f"Built {args.output} ({len(binary)} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
