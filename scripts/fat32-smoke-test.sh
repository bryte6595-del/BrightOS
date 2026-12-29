#!/usr/bin/env bash
set -euo pipefail
KERNEL_PATH="${1:-build/brightos.elf}"
DISK_PATH="build/test-fat32-disk.img"
LOG_PATH="build/qemu-fat32.log"
MONITOR_LOG="build/qemu-fat32-monitor.log"
for tool in qemu-system-i386 timeout mkfs.fat mcopy dd python3; do
    command -v "$tool" >/dev/null 2>&1 || { echo "ERROR: missing FAT32 test tool: $tool" >&2; exit 1; }
done
test -s "$KERNEL_PATH"
dd if=/dev/zero of="$DISK_PATH" bs=1M count=128 status=none
mkfs.fat -F 32 -n BRIGHT32 --offset=2048 "$DISK_PATH" >/dev/null
python3 - "$DISK_PATH" <<'PY'
import pathlib, sys
p=pathlib.Path(sys.argv[1]); sectors=p.stat().st_size//512
start=2048; count=sectors-start
m=bytearray(512); e=bytearray(16)
e[4]=0x0c; e[8:12]=start.to_bytes(4,"little"); e[12:16]=count.to_bytes(4,"little")
m[446:462]=e; m[510:512]=b"\x55\xaa"
with p.open("r+b") as f: f.write(m)
PY
printf 'BrightOS FAT32 read test passed.\n' > build/fat32-hello.txt
printf 'Long filename read test passed.\n' > build/fat32-long-source.txt
mcopy -i "$DISK_PATH@@$((2048 * 512))" build/fat32-hello.txt ::hello
mcopy -i "$DISK_PATH@@$((2048 * 512))" build/fat32-long-source.txt '::long filename'
set +e
{
    sleep 6
    for key in l s ret; do printf 'sendkey %s\n' "$key"; sleep 0.2; done
    sleep 1
    for key in m k d i r spc t e s t d i r ret; do printf 'sendkey %s\n' "$key"; sleep 0.15; done
    sleep 1
    for key in l s spc t e s t d i r ret; do printf 'sendkey %s\n' "$key"; sleep 0.15; done
    sleep 1
    for key in m k d i r spc t e s t d i r slash s u b d i r ret; do printf 'sendkey %s\n' "$key"; sleep 0.15; done
    sleep 1
    for key in l s spc t e s t d i r slash s u b d i r ret; do printf 'sendkey %s\n' "$key"; sleep 0.15; done
    sleep 1
    for key in w r i t e spc t e s t d i r slash s u b d i r slash i n n e r dot t x t spc n e s t e d h e l l o ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in c a t spc t e s t d i r slash s u b d i r slash i n n e r dot t x t ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in l s spc t e s t d i r slash s u b d i r ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in m k d i r spc t e s t d i r slash e m p t y ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in r m d i r spc t e s t d i r slash e m p t y ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in m k d i r spc t e s t d i r slash o t h e r ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in m v spc t e s t d i r slash r e n a m e d spc t e s t d i r slash o t h e r slash r e n a m e d ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in c a t spc t e s t d i r slash o t h e r slash r e n a m e d slash dot dot slash r e n a m e d slash i n n e r dot t x t ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in l s spc t e s t d i r slash o t h e r ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in r m d i r spc t e s t d i r slash o t h e r slash r e n a m e d ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in r m d i r spc t e s t d i r slash o t h e r slash r e n a m e d ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in m v spc t e s t d i r slash o t h e r slash r e n a m e d slash i n n e r dot t x t spc t e s t d i r slash o t h e r slash m o v e d dot t x t ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in c a t spc t e s t d i r slash o t h e r slash m o v e d dot t x t ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in m v spc t e s t d i r slash o t h e r spc t e s t d i r slash o t h e r slash c h i l d ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in r m spc t e s t d i r slash o t h e r slash m o v e d dot t x t ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in r m d i r spc t e s t d i r slash o t h e r slash r e n a m e d ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in r m d i r spc t e s t d i r slash o t h e r ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in l s spc t e s t d i r ret; do printf 'sendkey %s\n' "$key"; sleep 0.12; done
    sleep 1
    for key in c a t spc l o n g spc f i l e n a m e ret; do printf 'sendkey %s\n' "$key"; sleep 0.15; done
    sleep 1
    for key in w r i t e spc n e w f i l e spc h e l l o w o r l d ret; do printf 'sendkey %s\n' "$key"; sleep 0.15; done
    sleep 1
    for key in c a t spc n e w f i l e ret; do printf 'sendkey %s\n' "$key"; sleep 0.15; done
    sleep 1
    for key in w r i t e spc b r i g h t o s l o n g spc l o n g w r i t e p a s s e d ret; do printf 'sendkey %s\n' "$key"; sleep 0.15; done
    sleep 1
    # Duplicate VFAT names must be rejected without replacing the original contents.
    for key in w r i t e spc b r i g h t o s l o n g spc s h o u l d n o t r e p l a c e ret; do printf 'sendkey %s\n' "$key"; sleep 0.15; done
    sleep 1
    for key in c a t spc b r i g h t o s l o n g ret; do printf 'sendkey %s\n' "$key"; sleep 0.15; done
    sleep 1
    for key in f a t 3 2 t e s t ret; do printf 'sendkey %s\n' "$key"; sleep 0.2; done
    sleep 5
    for key in c a t spc h e l l o ret; do printf 'sendkey %s\n' "$key"; sleep 0.15; done
    sleep 2
    printf 'quit\n'
} | timeout 130s qemu-system-i386 -machine pc -m 128M -display none \
    -drive "file=$DISK_PATH,format=raw,if=ide,index=0" \
    -serial "file:$LOG_PATH" -monitor stdio -no-reboot -no-shutdown \
    -kernel "$KERNEL_PATH" >"$MONITOR_LOG" 2>&1
status=$?
set -e
cat "$LOG_PATH"
for marker in BRIGHTOS_FAT32_OK BRIGHTOS_SHELL_LS_OK BRIGHTOS_FAT32_WRITE_OK BRIGHTOS_FAT32_LFN_WRITE_OK BRIGHTOS_FAT32_MULTICLUSTER_REPLACE_OK BRIGHTOS_SHELL_CAT_OK BRIGHTOS_FAT32_MKDIR_OK BRIGHTOS_FAT32_DIR_LIST_OK BRIGHTOS_FAT32_NESTED_MKDIR_OK BRIGHTOS_FAT32_NESTED_LIST_OK BRIGHTOS_FAT32_NESTED_WRITE_OK BRIGHTOS_FAT32_NESTED_READ_OK BRIGHTOS_FAT32_RMDIR_OK BRIGHTOS_FAT32_RENAME_OK BRIGHTOS_FAT32_MOVE_OK BRIGHTOS_FAT32_DELETE_OK; do
    grep -q "$marker" "$LOG_PATH" || { echo "ERROR: missing FAT32 test marker $marker" >&2; exit 1; }
done
grep -q "long filename" "$LOG_PATH" || {
    echo "ERROR: FAT32 root listing did not display the VFAT long filename." >&2; exit 1;
}
grep -q "Long filename read test passed." "$LOG_PATH" || {
    echo "ERROR: FAT32 long-filename lookup/read failed." >&2; exit 1;
}
tr -d '\r' < "$LOG_PATH" | grep -qx "File creation failed (invalid name, no space, or write error)." || {
    echo "ERROR: duplicate FAT32 long-name creation was not rejected." >&2; exit 1;
}
tr -d '\r' < "$LOG_PATH" | grep -qx "longwritepassed" || {
    echo "ERROR: FAT32 long-name creation/readback did not preserve contents." >&2; exit 1;
}
tr -d '\r' < "$LOG_PATH" | grep -qx "nestedhello" || {
    echo "ERROR: nested FAT32 file write/read did not preserve contents." >&2; exit 1;
}
tr -d '\r' < "$LOG_PATH" | grep -qx "INNER.TXT" || {
    echo "ERROR: nested FAT32 directory listing did not show the new file." >&2; exit 1;
}
tr -d '\r' < "$LOG_PATH" | grep -qx "RENAMED/" || {
    echo "ERROR: moved FAT32 directory was not visible in its destination parent." >&2; exit 1;
}
tr -d '\r' < "$LOG_PATH" | grep -qx "Directory removal failed (directory must be empty and accessible)." || {
    echo "ERROR: non-empty FAT32 directory removal was not rejected." >&2; exit 1;
}
tr -d '\r' < "$LOG_PATH" | grep -qx "Move failed (check both paths and avoid moving a directory into itself)." || {
    echo "ERROR: FAT32 rejected-move safety check did not trigger." >&2; exit 1;
}
tr -d '\r' < "$LOG_PATH" | grep -qx "helloworld" || {
    echo "ERROR: FAT32 shell write/read did not preserve file contents." >&2; exit 1;
}
grep -q "BrightOS FAT32 read test passed." "$LOG_PATH" || {
    echo "ERROR: FAT32 file contents were not read correctly." >&2; exit 1;
}
if [[ "$status" -ne 0 && "$status" -ne 124 ]]; then
    echo "ERROR: FAT32 QEMU test exited with status $status" >&2; exit 1
fi
echo "QEMU FAT32 mount, root and nested directory creation/listing, nested file operations, empty-directory removal, cross-directory file/directory moves, and non-empty/cycle protection passed."
