#!/usr/bin/env bash
set -euo pipefail

KERNEL_PATH="${1:-build/brightos.elf}"
LOG_PATH="build/qemu-usb-enumeration.log"
MONITOR_LOG="build/qemu-usb-enumeration-monitor.log"

for tool in qemu-system-i386 timeout; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "ERROR: missing USB test tool: $tool" >&2
        exit 1
    }
done
test -s "$KERNEL_PATH"

set +e
{
    sleep 10
    printf 'quit\n'
} | timeout 25s qemu-system-i386 \
    -machine pc -m 128M -display none -usb \
    -device usb-kbd -device usb-mouse \
    -kernel "$KERNEL_PATH" \
    -serial "file:$LOG_PATH" -monitor stdio \
    -no-reboot -no-shutdown >"$MONITOR_LOG" 2>&1
status=$?
set -e

cat "$LOG_PATH"
for marker in BRIGHTOS_UHCI_READY BRIGHTOS_USB_HID_KEYBOARD_DETECTED \
              BRIGHTOS_USB_HID_MOUSE_DETECTED BRIGHTOS_USB_ENUM_OK; do
    grep -q "$marker" "$LOG_PATH" || {
        echo "ERROR: USB enumeration marker missing: $marker" >&2
        cat "$MONITOR_LOG" >&2
        exit 1
    }
done
if [[ "$status" -ne 0 && "$status" -ne 124 ]]; then
    echo "ERROR: USB QEMU test exited with status $status" >&2
    exit 1
fi
echo "QEMU UHCI controller, USB keyboard and USB mouse enumeration passed."
