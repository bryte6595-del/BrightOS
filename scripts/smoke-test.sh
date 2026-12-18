#!/usr/bin/env bash
set -euo pipefail

ISO_PATH="${1:-build/brightos.iso}"
LOG_PATH="build/qemu-smoke.log"
MONITOR_LOG="build/qemu-monitor.log"

for tool in qemu-system-i386 timeout; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "ERROR: missing smoke-test tool: $tool" >&2
        exit 1
    }
done

test -s "$ISO_PATH" || {
    echo "ERROR: ISO missing or empty: $ISO_PATH" >&2
    exit 1
}

send_text() {
    local text="$1"
    local index
    for ((index = 0; index < ${#text}; ++index)); do
        printf 'sendkey %s\n' "${text:index:1}"
        sleep 0.20
    done
    printf 'sendkey ret\n'
    sleep 1
}

set +e
{
    sleep 4
    send_text "help"
    send_text "mem"
    send_text "heap"
    send_text "paging"
    send_text "uptime"
    printf 'quit\n'
} | timeout 22s qemu-system-i386 \
    -machine pc -m 128M -display none \
    -serial "file:$LOG_PATH" -monitor stdio \
    -no-reboot -no-shutdown -cdrom "$ISO_PATH" >"$MONITOR_LOG" 2>&1
qemu_status=$?
set -e

cat "$LOG_PATH"

for marker in BRIGHTOS_PMM_OK BRIGHTOS_HEAP_OK BRIGHTOS_PAGING_OK BRIGHTOS_IRQ_OK BRIGHTOS_BOOT_OK \
              BRIGHTOS_SHELL_HELP_OK BRIGHTOS_SHELL_MEM_OK BRIGHTOS_SHELL_HEAP_OK BRIGHTOS_SHELL_PAGING_OK; do
    if ! grep -q "$marker" "$LOG_PATH"; then
        echo "ERROR: required boot/shell marker missing: $marker" >&2
        exit 1
    fi
done

if grep -q "BRIGHTOS_.*FAILED\|BRIGHTOS_BOOT_ERROR\|BRIGHTOS_EXCEPTION" "$LOG_PATH"; then
    echo "ERROR: kernel reported a boot, interrupt, or self-test failure." >&2
    exit 1
fi

if [[ "$qemu_status" -ne 0 && "$qemu_status" -ne 124 ]]; then
    echo "ERROR: QEMU exited unexpectedly (status: $qemu_status)." >&2
    exit 1
fi

echo "QEMU kernel, PMM, heap, paging, timer, keyboard input and shell tests passed."
