#!/usr/bin/env python3
"""Build and verify BrightOS BRLIB and BRTHEME v1 containers."""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import pathlib
import re
import struct
import tempfile
import zlib

VERSION = 1
HEADER = struct.Struct("<8sHHIIIIIII")
HEADER_SIZE = HEADER.size
MAX_U32 = 0xFFFFFFFF
MAGIC = {"lib": b"BRLIB1\0\0", "theme": b"BRTHEME1"}
FORMAT = {"lib": "BRLIB", "theme": "BRTHEME"}
ID_RE = re.compile(r"^[a-z0-9][a-z0-9._-]{0,63}$")
SHA_RE = re.compile(r"^[0-9a-f]{64}$")


def safe_path(value: str) -> pathlib.PurePosixPath:
    if not isinstance(value, str) or not value or "\\" in value:
        raise ValueError("paths must be non-empty POSIX relative paths")
    path = pathlib.PurePosixPath(value)
    if (path.is_absolute() or not path.parts or
            any(part in ("", ".", "..") or ":" in part for part in path.parts) or
            path.as_posix() != value):
        raise ValueError(f"unsafe or non-canonical path: {value!r}")
    return path


def require_text(value: object, field: str, maximum: int = 128) -> str:
    if not isinstance(value, str) or not value.strip() or len(value) > maximum:
        raise ValueError(f"{field} must be a non-empty string (max {maximum})")
    return value


def validate_library(metadata: dict) -> list[dict]:
    name = require_text(metadata.get("name"), "library name", 64)
    abi = require_text(metadata.get("abi"), "library ABI", 64)
    architecture = metadata.get("architecture", "i386")
    bitness = metadata.get("bitness", 32)
    calling_convention = require_text(
        metadata.get("calling_convention", "cdecl"), "calling convention", 32
    )
    if architecture != "i386" or bitness != 32:
        raise ValueError("BRLIB v1 currently supports only 32-bit i386 modules")
    modules = metadata.get("modules")
    if not isinstance(modules, list) or not modules:
        raise ValueError("BRLIB modules must be a non-empty array")

    seen_paths = set()
    normalized = []
    for module in modules:
        if not isinstance(module, dict):
            raise ValueError("each BRLIB module must be an object")
        path = safe_path(module.get("path")).as_posix()
        if path in seen_paths:
            raise ValueError(f"duplicate module path: {path}")
        seen_paths.add(path)
        exports = module.get("exports", [])
        if not isinstance(exports, list):
            raise ValueError(f"exports for {path} must be an array")
        seen_symbols = set()
        clean_exports = []
        for export in exports:
            if not isinstance(export, dict):
                raise ValueError(f"invalid export record in {path}")
            symbol = require_text(export.get("name"), "export name", 128)
            abi_version = export.get("abi_version", 1)
            convention = require_text(
                export.get("calling_convention", calling_convention),
                "export calling convention", 32
            )
            if (not isinstance(abi_version, int) or isinstance(abi_version, bool)
                    or abi_version < 1 or abi_version > 65535):
                raise ValueError(f"invalid ABI version for export {symbol}")
            if symbol in seen_symbols:
                raise ValueError(f"duplicate export symbol: {symbol}")
            seen_symbols.add(symbol)
            clean_exports.append({
                "name": symbol,
                "abi_version": abi_version,
                "calling_convention": convention,
            })
        normalized.append({"path": path, "exports": clean_exports})

    return [{
        "name": name,
        "abi": abi,
        "architecture": architecture,
        "bitness": bitness,
        "calling_convention": calling_convention,
        "modules": normalized,
    }]


def validate_theme(metadata: dict) -> list[dict]:
    name = require_text(metadata.get("name"), "theme name", 128)
    author = metadata.get("author", "")
    if not isinstance(author, str) or len(author) > 128:
        raise ValueError("theme author must be a string (max 128)")
    colors = metadata.get("colors")
    metrics = metadata.get("metrics")
    assets = metadata.get("assets")
    if not isinstance(colors, dict) or not colors:
        raise ValueError("theme colors must be a non-empty object")
    if not isinstance(metrics, dict):
        raise ValueError("theme metrics must be an object")
    if not isinstance(assets, list) or not assets:
        raise ValueError("theme assets must be a non-empty array")

    clean_colors = {}
    for key, value in colors.items():
        color_name = require_text(key, "color name", 64)
        if isinstance(value, str) and re.fullmatch(r"#[0-9A-Fa-f]{6}", value):
            clean_colors[color_name] = value.upper()
        elif isinstance(value, int) and not isinstance(value, bool) and 0 <= value <= 0xFFFFFF:
            clean_colors[color_name] = value
        else:
            raise ValueError(f"invalid 24-bit RGB color: {color_name}")

    clean_metrics = {}
    for key, value in metrics.items():
        metric_name = require_text(key, "metric name", 64)
        if (not isinstance(value, int) or isinstance(value, bool) or
                value < 1 or value > 8192):
            raise ValueError(f"theme metric {metric_name} must be 1..8192")
        clean_metrics[metric_name] = value

    seen_paths = set()
    clean_assets = []
    for asset in assets:
        if not isinstance(asset, dict):
            raise ValueError("each BRTHEME asset must be an object")
        path = safe_path(asset.get("path")).as_posix()
        if path in seen_paths:
            raise ValueError(f"duplicate theme asset path: {path}")
        seen_paths.add(path)
        media_type = require_text(asset.get("media_type"), "asset media type", 64)
        width = asset.get("width")
        height = asset.get("height")
        scale = asset.get("scale", 1)
        if (not isinstance(width, int) or isinstance(width, bool) or
                not isinstance(height, int) or isinstance(height, bool) or
                width < 1 or height < 1 or width > 16384 or height > 16384):
            raise ValueError(f"invalid dimensions for theme asset {path}")
        if (not isinstance(scale, (int, float)) or isinstance(scale, bool) or
                not math.isfinite(scale) or scale <= 0 or scale > 8):
            raise ValueError(f"invalid scale factor for theme asset {path}")
        clean_assets.append({
            "path": path,
            "media_type": media_type,
            "width": width,
            "height": height,
            "scale": scale,
        })

    return [{
        "name": name,
        "author": author,
        "colors": clean_colors,
        "metrics": clean_metrics,
        "assets": clean_assets,
    }]


def load_manifest(path: pathlib.Path) -> dict:
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        raise ValueError(f"cannot read manifest: {exc}") from exc
    if not isinstance(value, dict):
        raise ValueError("manifest root must be a JSON object")
    return value


def build(kind: str, root: pathlib.Path, manifest_path: pathlib.Path,
          output: pathlib.Path) -> None:
    if kind not in MAGIC:
        raise ValueError("unknown container kind")
    metadata = load_manifest(manifest_path)
    normalized = validate_library(metadata)[0] if kind == "lib" else validate_theme(metadata)[0]
    list_key = "modules" if kind == "lib" else "assets"
    payload = bytearray()
    entries = []

    for item in normalized[list_key]:
        relative = safe_path(item["path"])
        source = root.joinpath(*relative.parts)
        if source.is_symlink() or not source.is_file():
            raise ValueError(f"missing or symbolic-link input: {item['path']}")
        if not source.resolve().is_relative_to(root.resolve()):
            raise ValueError(f"input escapes root directory: {item['path']}")
        data = source.read_bytes()
        if len(payload) + len(data) > MAX_U32:
            raise ValueError("container payload exceeds the v1 4 GiB limit")
        entry = dict(item)
        entry.update({
            "offset": len(payload),
            "size": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
        })
        entries.append(entry)
        payload.extend(data)

    document = {
        "format": FORMAT[kind],
        "version": VERSION,
        **{key: value for key, value in normalized.items() if key != list_key},
        list_key: entries,
    }
    manifest_bytes = json.dumps(
        document, sort_keys=True, separators=(",", ":"), ensure_ascii=False
    ).encode("utf-8")
    if len(manifest_bytes) > MAX_U32:
        raise ValueError("container manifest exceeds the v1 4 GiB limit")

    header = HEADER.pack(
        MAGIC[kind], VERSION, HEADER_SIZE,
        len(manifest_bytes), len(payload), len(entries),
        zlib.crc32(manifest_bytes) & MAX_U32,
        zlib.crc32(payload) & MAX_U32,
        0, 0,
    )
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(header + manifest_bytes + payload)


def verify(kind: str, path: pathlib.Path) -> dict:
    raw = path.read_bytes()
    if len(raw) < HEADER_SIZE:
        raise ValueError("container is shorter than its header")
    (magic, version, header_size, manifest_size, payload_size, count,
     manifest_crc, payload_crc, flags, reserved) = HEADER.unpack_from(raw)
    if magic != MAGIC[kind] or version != VERSION or header_size != HEADER_SIZE:
        raise ValueError("invalid container magic, version, or header size")
    if flags != 0 or reserved != 0:
        raise ValueError("unsupported container flags or reserved fields")
    expected_size = HEADER_SIZE + manifest_size + payload_size
    if expected_size != len(raw):
        raise ValueError("container lengths do not match the header")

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
        raise ValueError(f"invalid container manifest: {exc}") from exc

    list_key = "modules" if kind == "lib" else "assets"
    if (not isinstance(document, dict) or document.get("format") != FORMAT[kind]
            or document.get("version") != VERSION):
        raise ValueError("invalid container manifest identity")
    entries = document.get(list_key)
    if not isinstance(entries, list) or len(entries) != count:
        raise ValueError("entry count does not match manifest")

    expected_offset = 0
    seen = set()
    for entry in entries:
        if not isinstance(entry, dict):
            raise ValueError("invalid entry record")
        name = safe_path(entry.get("path")).as_posix()
        if name in seen:
            raise ValueError(f"duplicate path: {name}")
        seen.add(name)
        offset = entry.get("offset")
        size = entry.get("size")
        digest = entry.get("sha256")
        if (not isinstance(offset, int) or isinstance(offset, bool) or
                not isinstance(size, int) or isinstance(size, bool) or
                offset != expected_offset or size < 0 or
                offset + size > len(payload)):
            raise ValueError(f"invalid payload range for {name}")
        data = payload[offset:offset + size]
        if not isinstance(digest, str) or not SHA_RE.fullmatch(digest):
            raise ValueError(f"invalid SHA-256 field for {name}")
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f"SHA-256 mismatch for {name}")
        expected_offset += size
    if expected_offset != len(payload):
        raise ValueError("unreferenced trailing payload data")

    if kind == "lib":
        validate_library({
            "name": document.get("name"),
            "abi": document.get("abi"),
            "architecture": document.get("architecture"),
            "bitness": document.get("bitness"),
            "calling_convention": document.get("calling_convention"),
            "modules": [
                {"path": item["path"], "exports": item.get("exports", [])}
                for item in entries
            ],
        })
    else:
        validate_theme({
            "name": document.get("name"),
            "author": document.get("author", ""),
            "colors": document.get("colors"),
            "metrics": document.get("metrics"),
            "assets": [
                {key: item[key] for key in ("path", "media_type", "width", "height", "scale")}
                for item in entries
            ],
        })
    return document


def expect_reject(function, label: str) -> None:
    try:
        function()
    except (OSError, ValueError):
        return
    raise AssertionError(f"{label} was accepted")


def self_test() -> None:
    with tempfile.TemporaryDirectory(prefix="brightos-brmeta-") as temporary:
        root = pathlib.Path(temporary)
        (root / "modules").mkdir()
        (root / "assets").mkdir()
        (root / "modules" / "core.bin").write_bytes(b"BrightOS BRLIB test module")
        (root / "assets" / "font.bin").write_bytes(b"BrightOS BRTHEME test asset")

        lib_manifest = root / "lib.json"
        lib_manifest.write_text(json.dumps({
            "name": "brightos.core",
            "abi": "brightos-i386-v1",
            "architecture": "i386",
            "bitness": 32,
            "calling_convention": "cdecl",
            "modules": [{
                "path": "modules/core.bin",
                "exports": [{
                    "name": "brightos_core_init",
                    "abi_version": 1,
                    "calling_convention": "cdecl",
                }],
            }],
        }), encoding="utf-8")
        lib_file = root / "core.brlib"
        build("lib", root, lib_manifest, lib_file)
        assert verify("lib", lib_file)["name"] == "brightos.core"

        theme_manifest = root / "theme.json"
        theme_manifest.write_text(json.dumps({
            "name": "BrightOS Default",
            "author": "BrightOS",
            "colors": {"background": "#0C121E", "accent": 0x3791FF},
            "metrics": {"title_bar_height": 32, "border_width": 1},
            "assets": [{
                "path": "assets/font.bin",
                "media_type": "application/octet-stream",
                "width": 8,
                "height": 16,
                "scale": 1,
            }],
        }), encoding="utf-8")
        theme_file = root / "default.brtheme"
        build("theme", root, theme_manifest, theme_file)
        assert verify("theme", theme_file)["name"] == "BrightOS Default"

        corrupt = bytearray(lib_file.read_bytes())
        corrupt[-1] ^= 0xFF
        corrupt_file = root / "bad.brlib"
        corrupt_file.write_bytes(corrupt)
        expect_reject(lambda: verify("lib", corrupt_file), "corrupt BRLIB")

        lib_manifest.write_text(json.dumps({
            "name": "brightos.bad",
            "abi": "brightos-i386-v1",
            "modules": [{"path": "../escape"}],
        }), encoding="utf-8")
        expect_reject(lambda: build("lib", root, lib_manifest, root / "bad.brlib"),
                      "BRLIB path traversal")

        theme_manifest.write_text(json.dumps({
            "name": "bad",
            "colors": {"background": "#000000"},
            "metrics": {},
            "assets": [{"path": "assets/font.bin", "media_type": "font/bitmap",
                        "width": 0, "height": 16}],
        }), encoding="utf-8")
        expect_reject(lambda: build("theme", root, theme_manifest, root / "bad.brtheme"),
                      "invalid BRTHEME dimensions")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    for command, kind in (("lib-pack", "lib"), ("theme-pack", "theme")):
        item = sub.add_parser(command)
        item.add_argument("root", type=pathlib.Path)
        item.add_argument("manifest", type=pathlib.Path)
        item.add_argument("output", type=pathlib.Path)
        item.set_defaults(kind=kind)
    for command, kind in (("lib-verify", "lib"), ("theme-verify", "theme")):
        item = sub.add_parser(command)
        item.add_argument("container", type=pathlib.Path)
        item.set_defaults(kind=kind)
    sub.add_parser("selftest")

    args = parser.parse_args()
    try:
        if args.command == "selftest":
            self_test()
            print("BRLIB/BRTHEME builder/verifier self-test passed.")
        elif args.command.endswith("-pack"):
            build(args.kind, args.root, args.manifest, args.output)
            print(f"Created {args.output}")
        else:
            document = verify(args.kind, args.container)
            print(f"{FORMAT[args.kind]} OK: {document['name']}")
    except (OSError, ValueError, AssertionError) as exc:
        parser.exit(1, f"ERROR: {exc}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
