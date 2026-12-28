#!/usr/bin/env bash
set -euo pipefail

KERNEL_PATH="${1:-build/brightos.elf}"
DISK_IMAGE="build/ehci-usb-storage.img"
SEED_FILE="build/ehci-usb-storage-seed.txt"
LOG_PATH="build/qemu-ehci-usb-storage.log"
MONITOR_LOG="build/qemu-ehci-usb-storage-monitor.log"

for tool in qemu-system-i386 timeout mkfs.fat mcopy dd; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "ERROR: missing EHCI storage test tool: $tool" >&2
        exit 1
    }
done
test -s "$KERNEL_PATH"

dd if=/dev/zero of="$DISK_IMAGE" bs=1M count=32 status=none
mkfs.fat -F 16 -n BRIGHTOS "$DISK_IMAGE" >/dev/null
printf 'EHCI USB storage content verified\n' > "$SEED_FILE"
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
    send_text "write usbwrite ehci usb write verified"
    send_text "cat usbwrite"
    sleep 2
    printf 'quit\n'
} | timeout 40s qemu-system-i386 \
    -machine q35,usb=off -m 128M -display none \
    -device ich9-usb-ehci1,id=ehci \
    -drive if=none,id=usbstick,file="$DISK_IMAGE",format=raw \
    -device usb-storage,bus=ehci.0,port=1,drive=usbstick \
    -kernel "$KERNEL_PATH" \
    -serial "file:$LOG_PATH" -monitor stdio \
    -no-reboot -no-shutdown >"$MONITOR_LOG" 2>&1
status=$?
set -e

cat "$LOG_PATH"
for marker in BRIGHTOS_EHCI_READY BRIGHTOS_EHCI_HIGH_SPEED_PORT \
              BRIGHTOS_USB_MASS_STORAGE_READY BRIGHTOS_USB_BLOCKDEV_REGISTERED \
              BRIGHTOS_USB_STORAGE_READ_OK BRIGHTOS_FAT16_OK \
              BRIGHTOS_USB_STORAGE_WRITE_OK BRIGHTOS_SHELL_CAT_OK; do
    grep -q "$marker" "$LOG_PATH" || {
        echo "ERROR: EHCI USB storage marker missing: $marker" >&2
        cat "$MONITOR_LOG" >&2
        exit 1
    }
done
grep -q "EHCI USB storage content verified" "$LOG_PATH" || {
    echo "ERROR: EHCI USB flash-drive file contents were not read correctly." >&2
    exit 1
}
grep -q "ehci usb write verified" "$LOG_PATH" || {
    echo "ERROR: EHCI USB flash-drive write/readback did not succeed." >&2
    exit 1
}
if [[ "$status" -ne 0 && "$status" -ne 124 ]]; then
    echo "ERROR: EHCI USB storage QEMU test exited with status $status" >&2
    exit 1
fi
echo "QEMU EHCI high-speed USB flash-drive read, write and FAT16 file access passed."
