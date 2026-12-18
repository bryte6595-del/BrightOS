#!/usr/bin/env bash
set -euo pipefail

ISO_PATH="${1:-build/brightos.iso}"
LOG_PATH="build/qemu-smoke.log"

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

set +e
timeout 15s qemu-system-i386 \
    -machine pc -m 128M -display none -serial stdio -monitor none \
    -no-reboot -no-shutdown -cdrom "$ISO_PATH" >"$LOG_PATH" 2>&1
qemu_status=$?
set -e

cat "$LOG_PATH"

for marker in BRIGHTOS_PMM_OK BRIGHTOS_IRQ_OK BRIGHTOS_BOOT_OK; do
    if ! grep -q "$marker" "$LOG_PATH"; then
        echo "ERROR: required boot marker missing: $marker" >&2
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

echo "QEMU kernel, PMM and interrupt/timer tests passed."
