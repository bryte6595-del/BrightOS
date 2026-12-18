#!/usr/bin/env python3
"""BrightOS BRPKG v1 deterministic package builder and verifier."""

from __future__ import annotations

import argparse
import hashlib
import json
import pathlib
import re
import struct
import tempfile
import zlib

MAGIC = b"BRPKG1\0\0"
VERSION = 1
HEADER = struct.Struct("<8sHHIIIIIII")
HEADER_SIZE = HEADER.size
MAX_U32 = 0xFFFFFFFF
PACKAGE_ID = re.compile(r"^[a-z0-9][a-z0-9._-]{0,63}$")


def safe_package_path(value: str) -> pathlib.PurePosixPath:
    if not isinstance(value, str) or not value or "\\" in value:
        raise ValueError("package paths must be non-empty POSIX relative paths")
    path = pathlib.PurePosixPath(value)
    if (path.is_absolute() or not path.parts or
            any(part in ("", ".", "..") or ":" in part for part in path.parts)):
        raise ValueError(f"unsafe package path: {value!r}")
    if path.as_posix() != value:
        raise ValueError(f"package path is not canonical: {value!r}")
    return path


def load_manifest(path: pathlib.Path) -> dict:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        raise ValueError(f"cannot read package manifest: {exc}") from exc
    if not isinstance(data, dict):
        raise ValueError("manifest root must be a JSON object")
    package_id = data.get("id")
    version = data.get("version")
    files = data.get("files")
    if not isinstance(package_id, str) or not PACKAGE_ID.fullmatch(package_id):
        raise ValueError("manifest id must be lowercase [a-z0-9._-], max 64 chars")
    if not isinstance(version, str) or not version or len(version) > 64:
        raise ValueError("manifest version must be a non-empty string (max 64 chars)")
    if not isinstance(files, list) or not files:
        raise ValueError("manifest files must be a non-empty array")
    seen = set()
    for item in files:
        path = safe_package_path(item)
        if path.as_posix() in seen:
            raise ValueError(f"duplicate package path: {item}")
        seen.add(path.as_posix())
    return data


def build_package(root: pathlib.Path, manifest_path: pathlib.Path,
                  output_path: pathlib.Path) -> None:
    metadata = load_manifest(manifest_path)
    payload = bytearray()
    entries = []

    for name in sorted(metadata["files"]):
        relative = safe_package_path(name)
        source = root.joinpath(*relative.parts)
        if source.is_symlink() or not source.is_file():
            raise ValueError(f"package input is missing or is a symlink: {name}")
        resolved = source.resolve()
        if not resolved.is_relative_to(root.resolve()):
            raise ValueError(f"package input escapes root directory: {name}")
        data = source.read_bytes()
        if len(payload) + len(data) > MAX_U32:
            raise ValueError("package payload exceeds the v1 4 GiB limit")
        entries.append({
            "path": relative.as_posix(),
            "offset": len(payload),
            "size": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
        })
        payload.extend(data)

    document = {
        "format": "BRPKG",
        "version": VERSION,
        "id": metadata["id"],
        "package_version": metadata["version"],
        "description": str(metadata.get("description", "")),
        "files": entries,
    }
    manifest_bytes = json.dumps(
        document, sort_keys=True, separators=(",", ":"), ensure_ascii=False
    ).encode("utf-8")

    if len(manifest_bytes) > MAX_U32:
        raise ValueError("package manifest exceeds the v1 4 GiB limit")

    header = HEADER.pack(
        MAGIC, VERSION, HEADER_SIZE,
        len(manifest_bytes), len(payload), len(entries),
        zlib.crc32(manifest_bytes) & MAX_U32,
        zlib.crc32(payload) & MAX_U32,
        0, 0,
    )
    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_path.write_bytes(header + manifest_bytes + payload)


def verify_package(path: pathlib.Path) -> dict:
    raw = path.read_bytes()
    if len(raw) < HEADER_SIZE:
        raise ValueError("package is shorter than its header")

    (magic, version, header_size, manifest_size, payload_size, file_count,
     manifest_crc, payload_crc, flags, reserved) = HEADER.unpack_from(raw)

    if magic != MAGIC or version != VERSION or header_size != HEADER_SIZE:
        raise ValueError("invalid BRPKG magic, version, or header size")
    if flags != 0 or reserved != 0:
        raise ValueError("unsupported BRPKG flags or reserved bits")
    expected_size = HEADER_SIZE + manifest_size + payload_size
    if expected_size != len(raw):
        raise ValueError("package lengths do not match the header")

    manifest_start = HEADER_SIZE
    payload_start = manifest_start + manifest_size
    manifest_bytes = raw[manifest_start:payload_start]
    payload = raw[payload_start:]

    if (zlib.crc32(manifest_bytes) & MAX_U32) != manifest_crc:
        raise ValueError("manifest CRC mismatch")
    if (zlib.crc32(payload) & MAX_U32) != payload_crc:
        raise ValueError("payload CRC mismatch")

    try:
        document = json.loads(manifest_bytes.decode("utf-8"))
    except (UnicodeError, json.JSONDecodeError) as exc:
        raise ValueError(f"invalid package manifest: {exc}") from exc

    if not isinstance(document, dict) or document.get("format") != "BRPKG":
        raise ValueError("invalid BRPKG manifest")
    if document.get("version") != VERSION:
        raise ValueError("manifest version does not match package version")
    entries = document.get("files")
    if not isinstance(entries, list) or len(entries) != file_count:
        raise ValueError("file count does not match manifest")

    expected_offset = 0
    seen = set()
    for entry in entries:
        if not isinstance(entry, dict):
            raise ValueError("invalid file entry")
        name = entry.get("path")
        safe = safe_package_path(name).as_posix()
        if safe in seen:
            raise ValueError(f"duplicate package path: {safe}")
        seen.add(safe)
        offset = entry.get("offset")
        size = entry.get("size")
        digest = entry.get("sha256")
        if (not isinstance(offset, int) or isinstance(offset, bool) or
                not isinstance(size, int) or isinstance(size, bool) or
                offset != expected_offset or size < 0 or
                offset + size > len(payload)):
            raise ValueError(f"invalid payload range for {safe}")
        data = payload[offset:offset + size]
        if not isinstance(digest, str) or hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f"SHA-256 mismatch for {safe}")
        expected_offset += size

    if expected_offset != len(payload):
        raise ValueError("unreferenced trailing payload data")
    return document


def extract_package(package_path: pathlib.Path, destination: pathlib.Path,
                    overwrite: bool = False) -> None:
    document = verify_package(package_path)
    raw = package_path.read_bytes()
    (_, _, _, manifest_size, _, _, _, _, _, _) = HEADER.unpack_from(raw)
    payload_start = HEADER_SIZE + manifest_size
    payload = raw[payload_start:]

    if destination.exists() and destination.is_symlink():
        raise ValueError("destination must not be a symbolic link")
    destination.mkdir(parents=True, exist_ok=True)
    root = destination.resolve()

    for entry in document["files"]:
        relative = safe_package_path(entry["path"])
        parent = root
        for component in relative.parts[:-1]:
            parent = parent / component
            if parent.is_symlink():
                raise ValueError(f"refusing to traverse symbolic link: {entry['path']}")
            if parent.exists() and not parent.is_dir():
                raise ValueError(f"package parent is not a directory: {entry['path']}")
            parent.mkdir(exist_ok=True)
            if not parent.resolve().is_relative_to(root):
                raise ValueError(f"extraction path escapes destination: {entry['path']}")

        target = parent / relative.parts[-1]
        if target.is_symlink():
            raise ValueError(f"refusing to replace symbolic link: {entry['path']}")
        if target.exists() and not overwrite:
            raise ValueError(f"refusing to overwrite existing file: {entry['path']}")
        if target.exists() and not target.is_file():
            raise ValueError(f"package target is not a regular file: {entry['path']}")
        offset = entry["offset"]
        size = entry["size"]
        target.write_bytes(payload[offset:offset + size])


def self_test() -> None:
    with tempfile.TemporaryDirectory(prefix="brightos-brpkg-") as temporary:
        root = pathlib.Path(temporary)
        (root / "apps").mkdir()
        (root / "apps" / "hello.brx").write_bytes(b"BRX1-test-payload")
        (root / "README.txt").write_text("BrightOS package test\n", encoding="utf-8")
        manifest = {
            "id": "brightos.smoke",
            "version": "1.0.0",
            "description": "BRPKG self-test",
            "files": ["apps/hello.brx", "README.txt"],
        }
        manifest_path = root / "manifest.json"
        manifest_path.write_text(json.dumps(manifest), encoding="utf-8")
        package = root / "smoke.brpkg"
        build_package(root, manifest_path, package)
        verified = verify_package(package)
        assert verified["id"] == "brightos.smoke"
        assert len(verified["files"]) == 2

        installed = root / "installed"
        extract_package(package, installed)
        assert (installed / "apps" / "hello.brx").read_bytes() == b"BRX1-test-payload"
        assert (installed / "README.txt").read_text(encoding="utf-8") == "BrightOS package test\n"
        try:
            extract_package(package, installed)
        except ValueError:
            pass
        else:
            raise AssertionError("extractor overwrote existing files without permission")

        outside = root / "outside"
        outside.mkdir()
        (installed / "escape").symlink_to(outside, target_is_directory=True)
        source = root / "symlink-source"
        (source / "escape").mkdir(parents=True)
        (source / "escape" / "payload.bin").write_bytes(b"must-not-escape")
        symlink_manifest = {
            "id": "brightos.symlink-test",
            "version": "1.0.0",
            "files": ["escape/payload.bin"],
        }
        symlink_manifest_path = source / "manifest.json"
        symlink_manifest_path.write_text(json.dumps(symlink_manifest), encoding="utf-8")
        symlink_package = root / "symlink.brpkg"
        build_package(source, symlink_manifest_path, symlink_package)
        try:
            extract_package(symlink_package, installed)
        except ValueError:
            pass
        else:
            raise AssertionError("extractor followed a destination symlink")
        assert not (outside / "payload.bin").exists()

        corrupted = bytearray(package.read_bytes())
        corrupted[-1] ^= 0xFF
        bad_package = root / "corrupt.brpkg"
        bad_package.write_bytes(corrupted)
        try:
            verify_package(bad_package)
        except ValueError:
            pass
        else:
            raise AssertionError("corrupted package was accepted")

        manifest["files"] = ["../escape"]
        manifest_path.write_text(json.dumps(manifest), encoding="utf-8")
        try:
            build_package(root, manifest_path, root / "bad.brpkg")
        except ValueError:
            pass
        else:
            raise AssertionError("path traversal was accepted")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)

    pack_parser = subparsers.add_parser("pack", help="build a .brpkg package")
    pack_parser.add_argument("root", type=pathlib.Path)
    pack_parser.add_argument("manifest", type=pathlib.Path)
    pack_parser.add_argument("output", type=pathlib.Path)

    verify_parser = subparsers.add_parser("verify", help="verify a .brpkg package")
    verify_parser.add_argument("package", type=pathlib.Path)

    extract_parser = subparsers.add_parser("extract", help="safely extract a verified package")
    extract_parser.add_argument("package", type=pathlib.Path)
    extract_parser.add_argument("destination", type=pathlib.Path)
    extract_parser.add_argument("--force", action="store_true",
                                help="allow replacing existing regular files")

    subparsers.add_parser("selftest", help="run builder/verifier security tests")
    args = parser.parse_args()

    try:
        if args.command == "pack":
            build_package(args.root, args.manifest, args.output)
            print(f"Created {args.output}")
        elif args.command == "verify":
            document = verify_package(args.package)
            print(f"BRPKG OK: {document['id']} {document['package_version']}")
        elif args.command == "extract":
            extract_package(args.package, args.destination, args.force)
            print(f"Extracted {args.package} to {args.destination}")
        else:
            self_test()
            print("BRPKG builder/verifier self-test passed.")
    except (OSError, ValueError, AssertionError) as exc:
        parser.exit(1, f"ERROR: {exc}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
