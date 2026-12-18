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

if grep -q "BRIGHTOS_BOOT_ERROR" "$LOG_PATH"; then
    echo "ERROR: kernel reported a boot error." >&2
    exit 1
fi

if ! grep -q "BRIGHTOS_PMM_OK" "$LOG_PATH"; then
    echo "ERROR: physical memory manager did not pass its self-test." >&2
    exit 1
fi

if grep -q "BRIGHTOS_PMM_SELFTEST_FAILED" "$LOG_PATH"; then
    echo "ERROR: PMM allocator self-test failed." >&2
    exit 1
fi

if grep -q "BRIGHTOS_BOOT_OK" "$LOG_PATH"; then
    if [[ "$qemu_status" -ne 0 && "$qemu_status" -ne 124 ]]; then
        echo "ERROR: QEMU exited unexpectedly after the boot marker (status: $qemu_status)." >&2
        exit 1
    fi
    echo "QEMU kernel and PMM boot test passed (QEMU exit status: $qemu_status)."
    exit 0
fi

echo "ERROR: BrightOS boot marker was not observed (QEMU exit status: $qemu_status)." >&2
exit 1
