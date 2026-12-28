#!/usr/bin/env bash
set -euo pipefail

KERNEL_PATH="${1:-build/brightos.elf}"
DISK_IMAGE="build/usb-storage.img"
SEED_FILE="build/usb-storage-seed.txt"
LOG_PATH="build/qemu-usb-storage.log"
MONITOR_LOG="build/qemu-usb-storage-monitor.log"

for tool in qemu-system-i386 timeout mkfs.fat mcopy dd; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "ERROR: missing USB storage test tool: $tool" >&2
        exit 1
    }
done
test -s "$KERNEL_PATH"

dd if=/dev/zero of="$DISK_IMAGE" bs=1M count=32 status=none
mkfs.fat -F 16 -n BRIGHTOS "$DISK_IMAGE" >/dev/null
printf 'USB storage content verified\n' > "$SEED_FILE"
mcopy -i "$DISK_IMAGE" "$SEED_FILE" ::USBTEST

send_text() {
    local value="$1"
    local index character key
    for ((index = 0; index < ${#value}; ++index)); do
        character="${value:index:1}"
        if [[ "$character" == " " ]]; then
            key="spc"
        else
            key="$character"
        fi
        printf 'sendkey %s\n' "$key"
        sleep 0.12
    done
    printf 'sendkey ret\n'
    sleep 0.5
}

set +e
{
    sleep 8
    send_text "cat usbtest"
    send_text "write usbwrite usb storage write verified"
    send_text "cat usbwrite"
    sleep 2
    printf 'quit\n'
} | timeout 40s qemu-system-i386 \
    -machine pc,usb=off -m 128M -display none \
    -device piix3-usb-uhci,id=uhci \
    -drive if=none,id=usbstick,file="$DISK_IMAGE",format=raw \
    -device usb-storage,bus=uhci.0,port=1,drive=usbstick \
    -kernel "$KERNEL_PATH" \
    -serial "file:$LOG_PATH" -monitor stdio \
    -no-reboot -no-shutdown >"$MONITOR_LOG" 2>&1
status=$?
set -e

cat "$LOG_PATH"
for marker in BRIGHTOS_USB_MASS_STORAGE_READY BRIGHTOS_USB_BLOCKDEV_REGISTERED \
              BRIGHTOS_USB_STORAGE_READ_OK BRIGHTOS_FAT16_OK \
              BRIGHTOS_USB_STORAGE_WRITE_OK BRIGHTOS_SHELL_CAT_OK; do
    grep -q "$marker" "$LOG_PATH" || {
        echo "ERROR: USB storage marker missing: $marker" >&2
        cat "$MONITOR_LOG" >&2
        exit 1
    }
done
grep -q "USB storage content verified" "$LOG_PATH" || {
    echo "ERROR: USB flash-drive file contents were not read correctly." >&2
    exit 1
}
grep -q "usb storage write verified" "$LOG_PATH" || {
    echo "ERROR: USB flash-drive write/readback did not succeed." >&2
    exit 1
}
if [[ "$status" -ne 0 && "$status" -ne 124 ]]; then
    echo "ERROR: USB storage QEMU test exited with status $status" >&2
    exit 1
fi
echo "QEMU USB flash-drive read, write and FAT16 file access passed."
