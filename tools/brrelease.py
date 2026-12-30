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
import subprocess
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


def reject_duplicate_keys(pairs: list[tuple[str, object]]) -> dict:
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate JSON key: {key}")
        result[key] = value
    return result


def verify_manifest(root: pathlib.Path, manifest_path: pathlib.Path) -> dict:
    root = root.resolve(strict=True)
    manifest_path = manifest_path.resolve(strict=True)
    if not manifest_path.is_file() or not manifest_path.is_relative_to(root):
        raise ValueError("release manifest must be a regular file inside the release root")
    try:
        document = json.loads(
            manifest_path.read_text(encoding="utf-8"),
            object_pairs_hook=reject_duplicate_keys,
        )
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        raise ValueError(f"cannot read release manifest: {exc}") from exc
    if not isinstance(document, dict):
        raise ValueError("release manifest must be a JSON object")
    if set(document) != {"format", "format_version", "version", "architecture", "files"}:
        raise ValueError("release manifest has missing or unknown top-level fields")
    if (document.get("format") != "BRIGHTOS-RELEASE" or
            type(document.get("format_version")) is not int or
            document.get("format_version") != 1):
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
        if not isinstance(entry, dict) or set(entry) != {"path", "size", "sha256"}:
            raise ValueError("release file record has missing or unknown fields")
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

    actual = set()
    for path in root.rglob("*"):
        if path.is_symlink():
            raise ValueError(f"release tree contains a symbolic link: {path}")
        if path.is_file() and path.resolve() != manifest_path:
            actual.add(path.relative_to(root).as_posix())
    if actual != seen:
        missing = sorted(actual - seen)
        extra = sorted(seen - actual)
        raise ValueError(f"release inventory mismatch (unlisted={missing}, missing={extra})")
    return document



def openssl(*arguments: str) -> None:
    try:
        result = subprocess.run(
            ["openssl", *arguments],
            check=False,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
    except FileNotFoundError as exc:
        raise ValueError("OpenSSL is required for Ed25519 release signatures") from exc
    if result.returncode != 0:
        detail = result.stderr.strip() or "OpenSSL command failed"
        raise ValueError(detail)


def sign_manifest(manifest_path: pathlib.Path, private_key: pathlib.Path,
                  signature_path: pathlib.Path) -> None:
    if not manifest_path.is_file() or not private_key.is_file():
        raise ValueError("manifest and private key must exist")
    openssl("pkeyutl", "-sign", "-inkey", str(private_key),
            "-rawin", "-in", str(manifest_path), "-out", str(signature_path))


def verify_signature(manifest_path: pathlib.Path, public_key: pathlib.Path,
                     signature_path: pathlib.Path) -> None:
    if not manifest_path.is_file() or not public_key.is_file() or not signature_path.is_file():
        raise ValueError("manifest, public key, and signature must exist")
    openssl("pkeyutl", "-verify", "-pubin", "-inkey", str(public_key),
            "-rawin", "-in", str(manifest_path), "-sigfile", str(signature_path))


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

        private_key = root / "test-ed25519-private.pem"
        public_key = root / "test-ed25519-public.pem"
        signature_path = root / "release.sig"
        openssl("genpkey", "-algorithm", "Ed25519", "-out", str(private_key))
        openssl("pkey", "-in", str(private_key), "-pubout", "-out", str(public_key))
        sign_manifest(manifest_path, private_key, signature_path)
        verify_signature(manifest_path, public_key, signature_path)

        original_manifest = manifest_path.read_bytes()
        manifest_path.write_bytes(original_manifest + b" ")
        try:
            verify_signature(manifest_path, public_key, signature_path)
        except ValueError:
            pass
        else:
            raise AssertionError("modified signed manifest was accepted")
        manifest_path.write_bytes(original_manifest)

        original_manifest = manifest_path.read_bytes()
        private_key.unlink()
        public_key.unlink()
        signature_path.unlink()
        incomplete = dict(document)
        incomplete["files"] = document["files"][:1]
        manifest_path.write_text(json.dumps(incomplete), encoding="utf-8")
        try:
            verify_manifest(root, manifest_path)
        except ValueError:
            pass
        else:
            raise AssertionError("release with an unlisted payload file was accepted")
        manifest_path.write_bytes(original_manifest)

        invalid_version_type = dict(document)
        invalid_version_type["format_version"] = True
        manifest_path.write_text(json.dumps(invalid_version_type), encoding="utf-8")
        try:
            verify_manifest(root, manifest_path)
        except ValueError:
            pass
        else:
            raise AssertionError("boolean manifest format version was accepted")
        manifest_path.write_bytes(original_manifest)

        manifest_path.write_text(
            '{"format":"BRIGHTOS-RELEASE","format":"BRIGHTOS-RELEASE"}',
            encoding="utf-8",
        )
        try:
            verify_manifest(root, manifest_path)
        except ValueError:
            pass
        else:
            raise AssertionError("manifest with duplicate JSON keys was accepted")
        manifest_path.write_bytes(original_manifest)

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
    sign = commands.add_parser("sign")
    sign.add_argument("manifest", type=pathlib.Path)
    sign.add_argument("private_key", type=pathlib.Path)
    sign.add_argument("signature", type=pathlib.Path)
    check_signature = commands.add_parser("verify-signature")
    check_signature.add_argument("manifest", type=pathlib.Path)
    check_signature.add_argument("public_key", type=pathlib.Path)
    check_signature.add_argument("signature", type=pathlib.Path)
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
        elif args.command == "sign":
            sign_manifest(args.manifest, args.private_key, args.signature)
            print(f"Created Ed25519 release signature: {args.signature}")
        elif args.command == "verify-signature":
            verify_signature(args.manifest, args.public_key, args.signature)
            print("BRIGHTOS-RELEASE Ed25519 signature OK.")
        else:
            self_test()
            print("BrightOS release manifest self-test passed.")
    except (OSError, ValueError, AssertionError) as exc:
        parser.exit(1, f"ERROR: {exc}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
