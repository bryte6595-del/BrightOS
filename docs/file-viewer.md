# Graphical file viewer

The desktop file manager can display text files stored in the FAT16 root directory.

## Controls

- Press `F` to open the file manager.
- Press a number from `1` to `9` to open the corresponding numbered root entry.
- Press `B` to return to the file list.
- Press `Q` to leave the desktop and return to the shell.

## Current limits

- The viewer is read-only.
- It reads root-directory files only. Directory navigation is not implemented yet.
- Files larger than 1 KiB are not opened.
- Non-printable bytes are shown as periods; this is a basic text viewer, not a binary editor.

The QEMU desktop smoke test waits for the desktop-ready serial marker, then sends keyboard input through the QEMU monitor and checks that a file-open marker is emitted. The test disk is the same FAT16 image populated by the headless storage test.

The automated graphical smoke test boots the ISO in QEMU, waits for the desktop-ready serial marker, then sends the file-manager and file-selection keys through QEMU's monitor socket. This keeps the test independent of terminal input timing.
