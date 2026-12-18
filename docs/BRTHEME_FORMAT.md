# BRTHEME theme format v1 proposal

BRTHEME is the planned visual-theme container for the BrightOS desktop. The host-side builder and verifier are implemented in `tools/brmeta.py`. The desktop compositor and theme loader do not exist yet.

## Header

BRTHEME uses the common 40-byte little-endian container header:

- Magic: `BRTHEME1` (8 bytes)
- Version: 1
- Header size: 40
- Manifest length, asset payload length, asset count, manifest CRC-32,
  payload CRC-32
- Flags and reserved fields must be zero

The header is followed by UTF-8 JSON and concatenated asset bytes. Asset offsets
are relative to the payload start. Paths must be canonical relative POSIX paths.

## Manifest

Proposed required fields:

- `format`: `BRTHEME`
- `version`: 1
- `name`: display name
- `author`: optional author string
- `colors`: named 24-bit RGB values
- `metrics`: dimensions in logical pixels, such as title-bar height and border width
- `assets`: array of image/font records with path, offset, size, SHA-256,
  media type, width, height, and optional scale factor

The format must support a built-in fallback theme. Missing or invalid optional
assets must not prevent the kernel from booting. Theme data is untrusted input
and must be bounds-checked before decoding.

## Status

Host tooling:

```sh
python3 tools/brmeta.py theme-pack ROOT manifest.json output.brtheme
python3 tools/brmeta.py theme-verify output.brtheme
python3 tools/brmeta.py selftest
```

The host verifier checks paths, manifest values, dimensions, payload ranges,
CRC-32, and per-asset SHA-256. It does not decode image or font data. No GUI,
compositor, font renderer, image decoder, or kernel theme loader is implemented;
BRTHEME is a validated asset container, not a working desktop theme system.
