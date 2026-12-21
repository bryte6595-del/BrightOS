# BrightOS desktop foundation

## Implemented in this milestone

BrightOS now has a first interactive framebuffer desktop path:

- A 32-bit RGB drawing API for filled rectangles, lines, and bitmap-font text.
- A dark navy desktop surface with a layered horizon, status strip, desktop shortcuts, and bottom dock.
- A PS/2 mouse packet driver using IRQ12 and a bounded event queue.
- A pointer, clickable shortcuts, one movable application window, and a close control.
- A file-manager window that lists the mounted FAT16 root directory.
- A terminal handoff window and keyboard shortcuts: F opens Files, T opens Terminal, S opens Settings, X closes the current window, and Q exits to the full text shell.
- The existing text shell remains the fallback when no supported framebuffer is available.

The settings window is informational only. The terminal window is a handoff to the existing shell, not a separate terminal emulator. The file manager is read-only and limited to the FAT16 root listing.

## Visual direction and assets

- Dark navy surfaces with electric-blue highlights.
- BrightOS crystalline bird mark.
- Calm horizon artwork, with strong contrast behind desktop icons.
- Compact controls and readable text at 800x600.
- Keep a text-only fallback for machines without a supported framebuffer.

Branding assets:
- `assets/branding/brightos-mark.svg`
- `assets/branding/brightos-wallpaper.svg`
- `assets/branding/brightos-wallpaper-3d.png`
- `assets/branding/brightos-wallpaper-scene.blend`

The rendered 3D wallpaper is an asset at this stage. It is not decoded or displayed by the kernel desktop yet; the desktop currently draws a lightweight native horizon background.

## Known limits

- One application window is supported at a time. There is no overlapping-window compositor, resize control, or multi-window focus model.
- Mouse initialization and pointer input need to pass the new QEMU boot test and then physical Legacy BIOS testing before claiming broad hardware compatibility.
- The current keyboard input path is polled by the desktop and then by the shell after exit. There is no general-purpose desktop event framework yet.
- The current FAT16 implementation has limited root-directory support. The file manager must match those limits and clearly report unsupported operations.
- Networking, Wi-Fi, USB storage, audio, UEFI, browser, archive extraction, and a graphical code editor are not implemented.
- Do not claim physical-hardware support until each relevant device has been tested on real hardware.

## Next implementation steps

1. Pass QEMU graphical framebuffer boot and PS/2 mouse tests while preserving the existing headless text-shell tests.
2. Add a real text editor and file open/read flow on the supported FAT16 filesystem.
3. Add window redraw/clipping and keyboard focus improvements.
4. Investigate a practical network driver and network stack only after the desktop and storage basics are stable.
5. Test the ISO in QEMU, then on physical Legacy BIOS hardware.
