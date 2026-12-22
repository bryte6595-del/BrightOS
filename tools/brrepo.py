#!/usr/bin/env python3
"""Build and verify deterministic BrightOS BRPKG repository indexes."""
from __future__ import annotations
import argparse
import hashlib
import json
import pathlib
import re
import tempfile
import brpkg

INDEX_FORMAT = "BRREPO"
INDEX_VERSION = 1
ARCHITECTURES = {"i386"}
PACKAGE_ID = re.compile(r"^[a-z0-9][a-z0-9._-]{0,63}$")

def canonical_package_file(value: str) -> pathlib.PurePosixPath:
    if not isinstance(value, str) or not value or "\\" in value:
        raise ValueError("package file must be a non-empty relative POSIX path")
    path = pathlib.PurePosixPath(value)
    if (path.is_absolute() or not path.parts or
            any(part in ("", ".", "..") or ":" in part for part in path.parts) or
            path.as_posix() != value):
        raise ValueError(f"unsafe or non-canonical package file: {value!r}")
    return path

def sha256_file(path: pathlib.Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()

def build_index(package_root: pathlib.Path, output: pathlib.Path,
                architecture: str = "i386") -> dict:
    if architecture not in ARCHITECTURES:
        raise ValueError(f"unsupported repository architecture: {architecture}")
    root = package_root.resolve(strict=True)
    if not root.is_dir():
        raise ValueError("package root must be a directory")
    records = []
    seen = set()
    for package_path in sorted(root.glob("*.brpkg"), key=lambda item: item.name):
        if package_path.is_symlink() or not package_path.is_file():
            raise ValueError(f"package must be a regular non-symlink file: {package_path.name}")
        document = brpkg.verify_package(package_path)
        package_id, version = document.get("id"), document.get("package_version")
        if not isinstance(package_id, str) or not PACKAGE_ID.fullmatch(package_id):
            raise ValueError(f"invalid package identifier in {package_path.name}")
        if not isinstance(version, str) or not version:
            raise ValueError(f"invalid package version in {package_path.name}")
        key = (package_id, version)
        if key in seen:
            raise ValueError(f"duplicate package id/version: {package_id} {version}")
        seen.add(key)
        records.append({
            "id": package_id, "version": version,
            "description": str(document.get("description", "")),
            "file": package_path.name, "size": package_path.stat().st_size,
            "sha256": sha256_file(package_path),
        })
    index = {"format": INDEX_FORMAT, "version": INDEX_VERSION,
             "architecture": architecture, "packages": records}
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps(index, sort_keys=True, indent=2, ensure_ascii=False) + "\n",
                      encoding="utf-8")
    return index

def verify_index(index_path: pathlib.Path, package_root: pathlib.Path) -> dict:
    try:
        index = json.loads(index_path.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        raise ValueError(f"cannot read repository index: {exc}") from exc
    if not isinstance(index, dict) or index.get("format") != INDEX_FORMAT:
        raise ValueError("not a BRREPO repository index")
    if index.get("version") != INDEX_VERSION:
        raise ValueError("unsupported repository index version")
    architecture, packages = index.get("architecture"), index.get("packages")
    if architecture not in ARCHITECTURES:
        raise ValueError(f"unsupported repository architecture: {architecture}")
    if not isinstance(packages, list):
        raise ValueError("repository packages must be an array")
    root = package_root.resolve(strict=True)
    if not root.is_dir():
        raise ValueError("package root must be a directory")
    seen_ids, seen_files = set(), set()
    for record in packages:
        if not isinstance(record, dict):
            raise ValueError("invalid package record")
        package_id, version = record.get("id"), record.get("version")
        filename, digest, size = record.get("file"), record.get("sha256"), record.get("size")
        if not isinstance(package_id, str) or not PACKAGE_ID.fullmatch(package_id):
            raise ValueError("invalid package id in repository index")
        if not isinstance(version, str) or not version:
            raise ValueError(f"invalid version for {package_id}")
        key = (package_id, version)
        if key in seen_ids:
            raise ValueError(f"duplicate package id/version: {package_id} {version}")
        seen_ids.add(key)
        relative = canonical_package_file(filename)
        if len(relative.parts) != 1 or not filename.endswith(".brpkg"):
            raise ValueError(f"repository package must be a root-level .brpkg file: {filename}")
        if filename in seen_files:
            raise ValueError(f"duplicate package filename: {filename}")
        seen_files.add(filename)
        package_path = root / relative.name
        if package_path.is_symlink() or not package_path.is_file():
            raise ValueError(f"package is missing or not a regular file: {filename}")
        if not isinstance(size, int) or isinstance(size, bool) or size < 0:
            raise ValueError(f"invalid size for {filename}")
        if package_path.stat().st_size != size:
            raise ValueError(f"size mismatch for {filename}")
        if not isinstance(digest, str) or not re.fullmatch(r"[0-9a-f]{64}", digest):
            raise ValueError(f"invalid SHA-256 for {filename}")
        if sha256_file(package_path) != digest:
            raise ValueError(f"SHA-256 mismatch for {filename}")
        document = brpkg.verify_package(package_path)
        if document.get("id") != package_id or document.get("package_version") != version:
            raise ValueError(f"index metadata does not match package: {filename}")
    return index

def self_test() -> None:
    with tempfile.TemporaryDirectory(prefix="brightos-brrepo-") as temporary:
        root = pathlib.Path(temporary)
        packages, source = root / "packages", root / "source"
        packages.mkdir()
        source.mkdir()
        (source / "README.txt").write_text("BrightStore smoke test\n", encoding="utf-8")
        manifest = root / "manifest.json"
        manifest.write_text(json.dumps({
            "id": "brightos.store-smoke", "version": "1.2.3",
            "description": "Repository index self-test", "files": ["README.txt"]
        }), encoding="utf-8")
        package = packages / "brightos-store-smoke-1.2.3.brpkg"
        brpkg.build_package(source, manifest, package)
        index_path = root / "index.json"
        index = build_index(packages, index_path)
        assert index["architecture"] == "i386" and len(index["packages"]) == 1
        checked = verify_index(index_path, packages)
        assert checked["packages"][0]["id"] == "brightos.store-smoke"
        package.write_bytes(package.read_bytes() + b"tamper")
        try:
            verify_index(index_path, packages)
        except ValueError:
            pass
        else:
            raise AssertionError("repository accepted a modified package")

def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    build_parser = commands.add_parser("build", help="index verified .brpkg files")
    build_parser.add_argument("package_root", type=pathlib.Path)
    build_parser.add_argument("output", type=pathlib.Path)
    build_parser.add_argument("--architecture", choices=sorted(ARCHITECTURES), default="i386")
    verify_parser = commands.add_parser("verify", help="verify index and referenced packages")
    verify_parser.add_argument("index", type=pathlib.Path)
    verify_parser.add_argument("package_root", type=pathlib.Path)
    commands.add_parser("selftest", help="run repository-index tests")
    args = parser.parse_args()
    try:
        if args.command == "build":
            index = build_index(args.package_root, args.output, args.architecture)
            print(f"BRREPO OK: indexed {len(index['packages'])} package(s) for {index['architecture']}")
        elif args.command == "verify":
            index = verify_index(args.index, args.package_root)
            print(f"BRREPO OK: verified {len(index['packages'])} package(s) for {index['architecture']}")
        else:
            self_test()
            print("BRREPO repository-index self-test passed.")
    except (OSError, ValueError, AssertionError) as exc:
        parser.exit(1, f"ERROR: {exc}\n")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
