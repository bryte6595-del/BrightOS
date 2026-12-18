#!/usr/bin/env bash
set -euo pipefail

ISO_PATH="${1:-build/brightos.iso}"
DISK_PATH="build/test-disk.img"
LOG_PATH="build/qemu-smoke.log"
MONITOR_LOG="build/qemu-monitor.log"

for tool in qemu-system-i386 qemu-system-x86_64 timeout mkfs.fat mcopy dd python3 xorriso; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "ERROR: missing smoke-test tool: $tool" >&2
        exit 1
    }
done

test -s "$ISO_PATH" || {
    echo "ERROR: ISO missing or empty: $ISO_PATH" >&2
    exit 1
}

# A dual-mode ISO must contain both El Torito BIOS and UEFI boot entries.
xorriso -indev "$ISO_PATH" -report_el_torito plain > build/eltorito-report.txt 2>&1
if ! grep -qi 'UEFI' build/eltorito-report.txt; then
    cat build/eltorito-report.txt
    echo "ERROR: ISO has no UEFI El Torito boot entry." >&2
    exit 1
fi
if ! grep -qi 'BIOS' build/eltorito-report.txt; then
    cat build/eltorito-report.txt
    echo "ERROR: ISO has no legacy BIOS El Torito boot entry." >&2
    exit 1
fi

dd if=/dev/zero of="$DISK_PATH" bs=1M count=32 status=none
mkfs.fat -F 16 -n BRIGHTOS --offset=2048 "$DISK_PATH" >/dev/null
python3 - "$DISK_PATH" <<'PY'
import pathlib
import sys

image = pathlib.Path(sys.argv[1])
sectors = image.stat().st_size // 512
start = 2048
count = sectors - start
mbr = bytearray(512)
entry = bytearray(16)
entry[4] = 0x06
entry[8:12] = start.to_bytes(4, "little")
entry[12:16] = count.to_bytes(4, "little")
mbr[446:462] = entry
mbr[510:512] = b"\x55\xaa"
with image.open("r+b") as disk:
    disk.seek(0)
    disk.write(mbr)
PY
IMAGE_OFFSET=$((2048 * 512))
printf 'BrightOS FAT16 partition test passed.\n' > build/hello
mcopy -i "$DISK_PATH@@$IMAGE_OFFSET" build/hello ::hello
python3 tools/brxasm.py apps/hello.brs build/hello.brx
mcopy -i "$DISK_PATH@@$IMAGE_OFFSET" build/hello.brx ::hello.brx

send_text() {
    local text="$1"
    local index
    for ((index = 0; index < ${#text}; ++index)); do
        local key="${text:index:1}"
        if [[ "$key" == " " ]]; then
            key="spc"
        fi
        printf 'sendkey %s\n' "$key"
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
    send_text "tasks"
    send_text "pci"
    send_text "disk"
    send_text "writetest"
    send_text "ls"
    send_text "cat hello"
    send_text "write newtxt brightos writable fat16 test"
    send_text "cat newtxt"
    send_text "mkdir docs"
    send_text "ls"
    send_text "ls docs"
    send_text "run hello"
    send_text "uptime"
    printf 'quit\n'
} | timeout 75s qemu-system-i386 \
    -machine pc -m 128M -display none -boot order=d \
    -drive "file=$DISK_PATH,format=raw,if=ide,index=0" \
    -serial "file:$LOG_PATH" -monitor stdio \
    -no-reboot -no-shutdown -cdrom "$ISO_PATH" >"$MONITOR_LOG" 2>&1
qemu_status=$?
set -e

cat "$LOG_PATH"

for marker in BRIGHTOS_EARLY_SERIAL_OK BRIGHTOS_GDT_TSS_OK BRIGHTOS_SYSCALL_OK BRIGHTOS_PMM_OK BRIGHTOS_FRAMEBUFFER_OK BRIGHTOS_HEAP_OK BRIGHTOS_PAGING_OK BRIGHTOS_PAGING_4K_OK BRIGHTOS_ADDRESS_SPACE_OK BRIGHTOS_ATA_OK BRIGHTOS_ATA_WRITE_OK BRIGHTOS_FAT16_MULTI_CLUSTER_OK BRIGHTOS_FAT16_OK BRIGHTOS_FAT16_WRITE_OK BRIGHTOS_FAT16_MKDIR_OK BRIGHTOS_SHELL_LS_DIR_OK BRIGHTOS_TASKING_OK BRIGHTOS_PCI_OK BRIGHTOS_RING3_OK BRIGHTOS_RING3_MULTI_TASK_OK BRIGHTOS_USER_FAULT_RECOVERY_OK BRIGHTOS_TSS_STACK_SWITCH_OK BRIGHTOS_PREEMPT_OK BRIGHTOS_IRQ_OK BRIGHTOS_BOOT_OK \
              BRIGHTOS_SHELL_HELP_OK BRIGHTOS_SHELL_MEM_OK BRIGHTOS_SHELL_HEAP_OK BRIGHTOS_SHELL_PAGING_OK \
              BRIGHTOS_SHELL_TASKS_OK BRIGHTOS_SHELL_PCI_OK BRIGHTOS_SHELL_LS_OK BRIGHTOS_SHELL_CAT_OK BRIGHTOS_BRX_APP_OK BRIGHTOS_SHELL_RUN_OK; do
    if ! grep -q "$marker" "$LOG_PATH"; then
        echo "ERROR: required boot/storage/scheduler/application/shell marker missing: $marker" >&2
        exit 1
    fi
done

if ! grep -q "Paging: private upper-half address spaces; Ring 3 syscalls active." "$LOG_PATH" ||
   ! grep -q "BrightOS FAT16 partition test passed." "$LOG_PATH" ||
   ! grep -q "Hello from a BrightOS BRX application!" "$LOG_PATH" ||\
   ! grep -q "BrightOS Ring 3 OK" "$LOG_PATH" ||\
   ! grep -q "brightos writable fat16 test" "$LOG_PATH" ||\
   ! grep -qi "docs/" "$LOG_PATH"; then
    echo "ERROR: FAT16 text file or BRX application output was not read correctly." >&2
    exit 1
fi

if grep -q "BRIGHTOS_.*FAILED\|BRIGHTOS_BOOT_ERROR\|BRIGHTOS_EXCEPTION" "$LOG_PATH"; then
    echo "ERROR: kernel reported a boot, storage, scheduler, application, interrupt, or self-test failure." >&2
    exit 1
fi

if [[ "$qemu_status" -ne 0 && "$qemu_status" -ne 124 ]]; then
    echo "ERROR: QEMU exited unexpectedly (status: $qemu_status)." >&2
    exit 1
fi

# Boot the same ISO through x86_64 UEFI firmware (OVMF), without a disk image.
OVMF_CODE=""
# OVMF package layouts differ between Ubuntu releases. Prefer known paths,
# then resolve package symlinks and search the installed firmware directories.
for candidate in \
    /usr/share/OVMF/OVMF_CODE.fd \
    /usr/share/OVMF/OVMF_CODE_4M.fd \
    /usr/share/ovmf/OVMF_CODE.fd \
    /usr/share/ovmf/OVMF_CODE_4M.fd \
    /usr/share/edk2/x64/OVMF_CODE.fd \
    /usr/share/edk2/x64/OVMF_CODE_4M.fd \
    /usr/share/qemu/OVMF_CODE.fd; do
    if [[ -s "$candidate" && -r "$candidate" ]]; then
        OVMF_CODE="$(readlink -f "$candidate")"
        break
    fi
done
if [[ -z "$OVMF_CODE" ]]; then
    OVMF_CODE="$(find -L /usr/share -type f -name 'OVMF_CODE*.fd' -print -quit 2>/dev/null || true)"
fi
if [[ -z "$OVMF_CODE" || ! -s "$OVMF_CODE" || ! -r "$OVMF_CODE" ]]; then
    echo "ERROR: readable OVMF_CODE firmware image not found under /usr/share." >&2
    find -L /usr/share -type f -iname '*ovmf*' -print 2>/dev/null | head -40 >&2 || true
    exit 1
fi
echo "Using UEFI firmware: $OVMF_CODE"
UEFI_LOG="build/qemu-uefi-smoke.log"
set +e
timeout 25s qemu-system-x86_64 \
    -machine q35 -m 128M -display none -boot order=d \
    -bios "$OVMF_CODE" -serial "file:$UEFI_LOG" \
    -no-reboot -no-shutdown -cdrom "$ISO_PATH" \
    > build/qemu-uefi-monitor.log 2>&1
uefi_status=$?
set -e
if [[ "$uefi_status" -ne 0 && "$uefi_status" -ne 124 ]]; then
    cat build/qemu-uefi-monitor.log
    echo "ERROR: UEFI QEMU exited unexpectedly (status: $uefi_status)." >&2
    exit 1
fi
for marker in BRIGHTOS_EARLY_SERIAL_OK BRIGHTOS_BOOT_OK; do
    if ! grep -q "$marker" "$UEFI_LOG"; then
        cat "$UEFI_LOG" 2>/dev/null || true
        cat build/qemu-uefi-monitor.log
        echo "ERROR: UEFI boot did not reach marker: $marker" >&2
        exit 1
    fi
done
echo "UEFI OVMF boot passed; BIOS storage and kernel smoke tests passed."

