# Graphical file viewer

The desktop file manager can open folders in the FAT16 root directory and display text files stored there or directly inside one of those folders.

## Controls

- Press `F` to open the file manager.
- Press a number from `1` to `9` to open the corresponding numbered entry.
- Select a folder to view its contents.
- Press `B` while viewing a file to return to its folder, or while inside a folder to return to the root directory.
- Press `Q` to leave the desktop and return to the shell.

## Current limits

- The viewer is read-only.
- Folder navigation supports one level of folders directly under the root. Nested folders are not supported yet.
- Files larger than 1 KiB are not opened.
- Non-printable bytes are shown as periods; this is a basic text viewer, not a binary editor.

The QEMU desktop smoke test waits for the desktop-ready serial marker, then sends keyboard input through the QEMU monitor and checks that a file-open marker is emitted. The test disk is the same FAT16 image populated by the headless storage test.

The automated graphical smoke test boots the ISO in QEMU, waits for the desktop-ready serial marker, then sends the file-manager and file-selection keys through QEMU's monitor socket. This keeps the test independent of terminal input timing.
