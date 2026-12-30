#!/usr/bin/env python3
"""Create and verify BrightOS release file manifests.

The manifest provides SHA-256 integrity checks for staged release files. It is
not a digital signature and must not be treated as publisher authentication.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import pathlib
import re
import tempfile

VERSION_RE = re.compile(r"^[0-9]+\.[0-9]+\.[0-9]+(?:[-+][A-Za-z0-9.-]+)?$")
ARCHITECTURES = {"i386"}


def sha256_file(path: pathlib.Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def safe_relative(value: str) -> pathlib.PurePosixPath:
    if not isinstance(value, str) or not value or "\\" in value:
        raise ValueError("manifest paths must be non-empty POSIX relative paths")
    result = pathlib.PurePosixPath(value)
    if (result.is_absolute() or not result.parts or
            any(part in ("", ".", "..") or ":" in part for part in result.parts) or
            result.as_posix() != value):
        raise ValueError(f"unsafe or non-canonical release path: {value!r}")
    return result


def create_manifest(root: pathlib.Path, version: str, architecture: str) -> dict:
    if not VERSION_RE.fullmatch(version):
        raise ValueError("version must use MAJOR.MINOR.PATCH format")
    if architecture not in ARCHITECTURES:
        raise ValueError(f"unsupported release architecture: {architecture}")
    root = root.resolve(strict=True)
    files = []
    for path in sorted(root.rglob("*")):
        if path.is_symlink():
            raise ValueError(f"release tree contains a symbolic link: {path}")
        if not path.is_file():
            continue
        relative = path.relative_to(root).as_posix()
        if relative == "release.json":
            continue
        safe_relative(relative)
        files.append({
            "path": relative,
            "size": path.stat().st_size,
            "sha256": sha256_file(path),
        })
    if not files:
        raise ValueError("release tree contains no files")
    return {
        "format": "BRIGHTOS-RELEASE",
        "format_version": 1,
        "version": version,
        "architecture": architecture,
        "files": files,
    }


def verify_manifest(root: pathlib.Path, manifest_path: pathlib.Path) -> dict:
    root = root.resolve(strict=True)
    try:
        document = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        raise ValueError(f"cannot read release manifest: {exc}") from exc
    if not isinstance(document, dict):
        raise ValueError("release manifest must be a JSON object")
    if document.get("format") != "BRIGHTOS-RELEASE" or document.get("format_version") != 1:
        raise ValueError("unsupported release manifest format")
    version = document.get("version")
    architecture = document.get("architecture")
    if not isinstance(version, str) or not VERSION_RE.fullmatch(version):
        raise ValueError("invalid release version")
    if architecture not in ARCHITECTURES:
        raise ValueError("unsupported release architecture")
    entries = document.get("files")
    if not isinstance(entries, list) or not entries:
        raise ValueError("release manifest files must be a non-empty array")

    seen = set()
    for entry in entries:
        if not isinstance(entry, dict):
            raise ValueError("invalid release file record")
        relative = safe_relative(entry.get("path")).as_posix()
        if relative == manifest_path.resolve().relative_to(root).as_posix():
            raise ValueError("release manifest must not list itself")
        if relative in seen:
            raise ValueError(f"duplicate release path: {relative}")
        seen.add(relative)
        parts = safe_relative(relative).parts
        target = root
        for component in parts:
            target = target / component
            if target.is_symlink():
                raise ValueError(f"release path contains a symbolic link: {relative}")
        if not target.is_file() or not target.resolve().is_relative_to(root):
            raise ValueError(f"release file is missing or unsafe: {relative}")
        size = entry.get("size")
        digest = entry.get("sha256")
        if not isinstance(size, int) or isinstance(size, bool) or size < 0:
            raise ValueError(f"invalid size for {relative}")
        if target.stat().st_size != size:
            raise ValueError(f"size mismatch for {relative}")
        if not isinstance(digest, str) or not re.fullmatch(r"[0-9a-f]{64}", digest):
            raise ValueError(f"invalid SHA-256 for {relative}")
        if sha256_file(target) != digest:
            raise ValueError(f"SHA-256 mismatch for {relative}")
    return document


def self_test() -> None:
    with tempfile.TemporaryDirectory(prefix="brightos-release-") as temporary:
        root = pathlib.Path(temporary)
        (root / "boot").mkdir()
        (root / "apps").mkdir()
        (root / "boot" / "kernel.elf").write_bytes(b"kernel-test")
        (root / "apps" / "files.elf").write_bytes(b"application-test")
        manifest_path = root / "release.json"
        document = create_manifest(root, "0.1.0", "i386")
        manifest_path.write_text(
            json.dumps(document, sort_keys=True, separators=(",", ":")) + "\n",
            encoding="utf-8",
        )
        verified = verify_manifest(root, manifest_path)
        assert verified["version"] == "0.1.0"
        assert len(verified["files"]) == 2
        (root / "apps" / "files.elf").write_bytes(b"changed")
        try:
            verify_manifest(root, manifest_path)
        except ValueError:
            pass
        else:
            raise AssertionError("modified release file was accepted")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    create = commands.add_parser("create")
    create.add_argument("root", type=pathlib.Path)
    create.add_argument("output", type=pathlib.Path)
    create.add_argument("--version", required=True)
    create.add_argument("--architecture", default="i386")
    verify = commands.add_parser("verify")
    verify.add_argument("root", type=pathlib.Path)
    verify.add_argument("manifest", type=pathlib.Path)
    commands.add_parser("selftest")
    args = parser.parse_args()
    try:
        if args.command == "create":
            document = create_manifest(args.root, args.version, args.architecture)
            args.output.write_text(
                json.dumps(document, sort_keys=True, separators=(",", ":")) + "\n",
                encoding="utf-8",
            )
            print(f"Created release manifest: {args.output}")
        elif args.command == "verify":
            document = verify_manifest(args.root, args.manifest)
            print(f"BRIGHTOS-RELEASE OK: {document['version']} ({document['architecture']})")
        else:
            self_test()
            print("BrightOS release manifest self-test passed.")
    except (OSError, ValueError, AssertionError) as exc:
        parser.exit(1, f"ERROR: {exc}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
