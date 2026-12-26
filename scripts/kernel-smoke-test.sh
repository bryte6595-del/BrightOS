#!/usr/bin/env bash
set -euo pipefail

KERNEL_PATH="${1:-build/brightos.elf}"
DISK_PATH="build/test-disk.img"
LOG_PATH="build/qemu-smoke.log"
MONITOR_LOG="build/qemu-monitor.log"

for tool in qemu-system-i386 timeout mkfs.fat mcopy dd python3; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "ERROR: missing smoke-test tool: $tool" >&2
        exit 1
    }
done

test -s "$KERNEL_PATH" || {
    echo "ERROR: kernel missing or empty: $KERNEL_PATH" >&2
    exit 1
}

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
python3 - <<'PY'
import pathlib
import struct

message = b"BrightOS ABI v1 user syscall OK" + bytes([10])
entry = 0xC0000054
code = bytearray()
code += b"\xb8" + struct.pack("<I", 4)       # GET_ABI
code += b"\xcd\x80"
code += b"\x3d" + struct.pack("<I", 0x00010000)  # Require ABI v1
code += b"\x75\xfe"                       # Stop if the ABI does not match
code += b"\xb8" + struct.pack("<I", 3)       # WRITE
code += b"\xbb" + struct.pack("<I", 0)       # patched message pointer
message_pointer_offset = len(code) - 4
code += b"\xb9" + struct.pack("<I", len(message))
code += b"\xcd\x80"
code += b"\xb8" + struct.pack("<I", 2)       # EXIT
code += b"\xcd\x80\xeb\xfe"
message_address = entry + len(code)
struct.pack_into("<I", code, message_pointer_offset, message_address)

payload = bytearray(84 + len(code) + len(message))
payload[:16] = bytes.fromhex("7f 45 4c 46 01 01 01 00 00 00 00 00 00 00 00 00")
struct.pack_into("<HHIIIIIHHHHHH", payload, 16,
                 2, 3, 1, entry, 52, 0, 0,
                 52, 32, 1, 0, 0, 0)
struct.pack_into("<IIIIIIII", payload, 52,
                 1, 0, 0xC0000000, 0, len(payload), len(payload), 5, 4096)
payload[84:84 + len(code)] = code
payload[84 + len(code):] = message
pathlib.Path("build/hello.elf").write_bytes(payload)
PY
mcopy -i "$DISK_PATH@@$IMAGE_OFFSET" build/hello.elf ::helloelf

# Assemble and stage a real Ring 3 filesystem syscall regression program.
nasm -f bin tests/abi/fs-smoke.asm -o build/fs-smoke.bin
python3 - <<'PY'
import pathlib
import struct

code = pathlib.Path("build/fs-smoke.bin").read_bytes()
entry = 0xC0000054
payload = bytearray(84 + len(code))
payload[:16] = bytes.fromhex("7f 45 4c 46 01 01 01 00 00 00 00 00 00 00 00 00")
struct.pack_into("<HHIIIIIHHHHHH", payload, 16,
                 2, 3, 1, entry, 52, 0, 0,
                 52, 32, 1, 0, 0, 0)
struct.pack_into("<IIIIIIII", payload, 52,
                 1, 0, 0xC0000000, 0, len(payload), len(payload), 5, 4096)
payload[84:] = code
pathlib.Path("build/fs-smoke.elf").write_bytes(payload)
PY
mcopy -i "$DISK_PATH@@$IMAGE_OFFSET" build/fs-smoke.elf ::fssmoke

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
    send_text "write newtxt replacement content verified"
    send_text "cat newtxt"
    send_text "mkdir docs"
    send_text "ls"
    send_text "ls docs"
    send_text "run hello"
    send_text "exec helloelf"
    send_text "exec fssmoke"
    send_text "uptime"
    printf 'quit\n'
} | timeout 75s qemu-system-i386 \
    -machine pc -m 128M -display none -boot order=d \
    -drive "file=$DISK_PATH,format=raw,if=ide,index=0" \
    -serial "file:$LOG_PATH" -monitor stdio \
    -no-reboot -no-shutdown -kernel "$KERNEL_PATH" >"$MONITOR_LOG" 2>&1
qemu_status=$?
set -e

cat "$LOG_PATH"

for marker in BRIGHTOS_EARLY_SERIAL_OK BRIGHTOS_GDT_TSS_OK BRIGHTOS_SYSCALL_OK BRIGHTOS_PMM_OK BRIGHTOS_HEAP_OK BRIGHTOS_PAGING_OK BRIGHTOS_PAGING_4K_OK BRIGHTOS_ADDRESS_SPACE_OK BRIGHTOS_ELF32_LOADER_OK BRIGHTOS_ATA_OK BRIGHTOS_ATA_WRITE_OK BRIGHTOS_FAT16_MULTI_CLUSTER_OK BRIGHTOS_FAT16_OK BRIGHTOS_FAT16_WRITE_OK BRIGHTOS_FAT16_MKDIR_OK BRIGHTOS_SHELL_LS_DIR_OK BRIGHTOS_TASKING_OK BRIGHTOS_PCI_OK BRIGHTOS_RING3_OK BRIGHTOS_RING3_MULTI_TASK_OK BRIGHTOS_USER_FAULT_RECOVERY_OK BRIGHTOS_TSS_STACK_SWITCH_OK BRIGHTOS_PREEMPT_OK BRIGHTOS_IRQ_OK BRIGHTOS_BOOT_OK \
              BRIGHTOS_SHELL_HELP_OK BRIGHTOS_SHELL_MEM_OK BRIGHTOS_SHELL_HEAP_OK BRIGHTOS_SHELL_PAGING_OK \
              BRIGHTOS_SHELL_TASKS_OK BRIGHTOS_SHELL_PCI_OK BRIGHTOS_SHELL_LS_OK BRIGHTOS_SHELL_CAT_OK BRIGHTOS_BRX_APP_OK BRIGHTOS_SHELL_RUN_OK BRIGHTOS_ELF_USER_PROCESS_STARTED BRIGHTOS_ELF_USER_CLEANUP_OK; do
    if ! grep -q "$marker" "$LOG_PATH"; then
        echo "ERROR: required boot/storage/scheduler/application/shell marker missing: $marker" >&2
        exit 1
    fi
done
if ! grep -q "BRIGHTOS_RING3_FS_SYSCALLS_OK" "$LOG_PATH" ||
   ! grep -q "BrightOS Ring 3 filesystem syscalls OK" "$LOG_PATH"; then
    echo "ERROR: Ring 3 FAT16 list/write/read syscall regression failed." >&2
    exit 1
fi

if ! grep -q "BrightOS ABI v1 user syscall OK" "$LOG_PATH"; then
    echo "ERROR: ELF user process did not print its success message" >&2
    exit 1
fi

# Headless direct-kernel QEMU has no emulated display surface. The kernel must
# report either a framebuffer or its documented VGA/text fallback.
if ! grep -q "BRIGHTOS_FRAMEBUFFER_OK\|BRIGHTOS_FRAMEBUFFER_FALLBACK" "$LOG_PATH"; then
    echo "ERROR: neither framebuffer initialization nor console fallback was reported." >&2
    exit 1
fi

if ! grep -q "Paging: private upper-half address spaces; Ring 3 syscalls active." "$LOG_PATH" ||
   ! grep -q "BrightOS FAT16 partition test passed." "$LOG_PATH" ||
   ! grep -q "Hello from a BrightOS BRX application!" "$LOG_PATH" ||\
   ! grep -q "BrightOS ABI v1 user syscall OK" "$LOG_PATH" ||\
   ! grep -q "BrightOS Ring 3 OK" "$LOG_PATH" ||\
   ! grep -q "brightos writable fat16 test" "$LOG_PATH" ||\
   ! grep -q "replacement content verified" "$LOG_PATH" ||\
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

echo "QEMU direct Multiboot kernel boot, storage, shell, scheduler, and BRX smoke tests passed."
