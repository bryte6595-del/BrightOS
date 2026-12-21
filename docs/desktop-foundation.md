# BrightOS desktop foundation

## What exists today

The kernel already has a 32-bit RGB framebuffer console, a small bitmap font, keyboard input, a timer, task switching, and a FAT16 root-directory reader. The screen is still a text console. There is no mouse driver, window manager, desktop event loop, or graphical application launcher yet.

## Visual direction

- Dark navy surfaces with electric-blue highlights.
- BrightOS crystalline bird mark.
- Calm horizon artwork, with strong contrast behind desktop icons.
- Compact controls and readable text at 800x600.
- Keep a text-only fallback for machines without a supported framebuffer.

The first branding assets are:
- `assets/branding/brightos-mark.svg`
- `assets/branding/brightos-wallpaper.svg`

These are source artwork. The wallpaper is vector illustration, not a photographic image. Neither asset is wired into the kernel or ISO yet.

## Desktop implementation order

1. **Drawing layer:** safe filled rectangles, lines, text, clipped blits, and a small fixed palette. No heap allocation in the first pass.
2. **Input layer:** PS/2 mouse packet handling, pointer bounds, button state, and keyboard focus. Keep IRQ handlers short; process events in the main loop.
3. **Desktop surface:** background, top status strip, bottom launcher/task strip, desktop icons, and a simple menu.
4. **Windows:** one window at a time first, then focus, close, move, and redraw. Avoid overlapping-window complexity until clipping and damage redraw are tested.
5. **Apps:** file browser for FAT16 root files, text viewer/editor, settings, and terminal. Network/browser support comes much later.
6. **Release checks:** QEMU framebuffer test, VGA fallback test, ISO boot test, then physical Legacy BIOS testing.

## Important limits

- The current graphics API is a text-console API. A desktop must not be bolted on by drawing over shell output.
- The current keyboard input is polled by the shell. A desktop needs a shared event queue before it can safely own keyboard and mouse input.
- The existing scheduler has a fixed four-task table. Do not create one task per widget or desktop control.
- The current FAT16 implementation has limited root-directory support. The first file manager must match those limits and clearly report unsupported operations.
- Do not claim mouse, networking, USB, audio, UEFI, or physical-hardware support until each has a real driver and a test.

## Definition of a working first desktop

A release candidate counts as a desktop only when it boots to a usable graphical screen, accepts mouse and keyboard input, opens and closes at least one real application window, and retains the existing text fallback. A static mockup does not count.
