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

message = b"BrightOS ELF user process OK" + bytes([10])
entry = 0xC0000054
code = (
    bytes.fromhex("b8 03 00 00 00 bb 00 00 00 00 b9") +
    struct.pack("<I", len(message)) +
    bytes.fromhex("cd 80 b8 02 00 00 00 cd 80 eb fe")
)
message_address = entry + len(code)
struct.pack_into("<I", bytearray(code), 0, 0) if False else None
code = code[:6] + struct.pack("<I", message_address) + code[10:]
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
mcopy -i "$DISK_PATH@@$IMAGE_OFFSET" build/brightos-files.elf ::fileself

send_text() {
    local text="$1"
    local index
    for ((index = 0; index < ${#text}; ++index)); do
        local key="${text:index:1}"
        if [[ "$key" == " " ]]; then
            key="spc"
        elif [[ "$key" == "." ]]; then
            key="dot"
        fi
        printf 'sendkey %s\n' "$key"
        sleep 0.12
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
    send_text "hardware"
    send_text "usb"
    send_text "net"
    send_text "disk"
    send_text "writetest"
    send_text "ls"
    send_text "cat hello"
    send_text "write newtxt brightos writable fat16 test"
    send_text "cat newtxt"
    send_text "write newtxt replacement content verified"
    send_text "cat newtxt"
    send_text "write rmtest disposable file data"
    send_text "rm rmtest"
    send_text "cat rmtest"
    send_text "rm bigtest.bin"
    send_text "cat bigtest.bin"
    send_text "writetest"
    send_text "mkdir docs"
    send_text "ls"
    send_text "ls docs"
    send_text "run hello"
    send_text "exec helloelf"
    send_text "exec fssmoke"
    send_text "exec fileself"
    send_text "uptime"
    printf 'quit\n'
} | timeout 120s qemu-system-i386 \
    -machine pc -m 128M -display none -boot order=d \
    -device piix3-usb-uhci,id=usb0 \
    -drive "file=$DISK_PATH,format=raw,if=ide,index=0" \
    -serial "file:$LOG_PATH" -monitor stdio \
    -no-reboot -no-shutdown -kernel "$KERNEL_PATH" >"$MONITOR_LOG" 2>&1
qemu_status=$?
set -e

cat "$LOG_PATH"

for marker in BRIGHTOS_EARLY_SERIAL_OK BRIGHTOS_GDT_TSS_OK BRIGHTOS_SYSCALL_OK BRIGHTOS_PMM_OK BRIGHTOS_DMA_OK BRIGHTOS_HEAP_OK BRIGHTOS_PAGING_OK BRIGHTOS_PAGING_4K_OK BRIGHTOS_ADDRESS_SPACE_OK BRIGHTOS_ELF32_LOADER_OK BRIGHTOS_ATA_OK BRIGHTOS_BLOCKDEV_OK BLOCKDEV_SELECTED=ATA_PIO ATA_DEVICE=PRIMARY_MASTER BRIGHTOS_ATA_WRITE_OK BRIGHTOS_FAT16_MULTI_CLUSTER_OK BRIGHTOS_FAT16_OK BRIGHTOS_FAT16_WRITE_OK BRIGHTOS_FAT16_DELETE_OK BRIGHTOS_FAT16_DELETE_MULTICLUSTER_OK BRIGHTOS_FAT16_MKDIR_OK BRIGHTOS_SHELL_LS_DIR_OK BRIGHTOS_TASKING_OK BRIGHTOS_PCI_OK BRIGHTOS_RING3_OK BRIGHTOS_RING3_MULTI_TASK_OK BRIGHTOS_USER_FAULT_RECOVERY_OK BRIGHTOS_TSS_STACK_SWITCH_OK BRIGHTOS_PREEMPT_OK BRIGHTOS_IRQ_OK BRIGHTOS_BOOT_OK \
              BRIGHTOS_SHELL_HELP_OK BRIGHTOS_SHELL_MEM_OK BRIGHTOS_SHELL_HEAP_OK BRIGHTOS_SHELL_PAGING_OK \
              BRIGHTOS_SHELL_TASKS_OK BRIGHTOS_SHELL_PCI_OK BRIGHTOS_SHELL_HARDWARE_OK BRIGHTOS_SHELL_USB_OK BRIGHTOS_SHELL_NET_OK BRIGHTOS_NET_PROTOCOL_OK BRIGHTOS_SHELL_NET_OK BRIGHTOS_NET_PROTOCOL_OK BRIGHTOS_USB_CONTROLLER_DETECTED BRIGHTOS_SHELL_LS_OK BRIGHTOS_SHELL_CAT_OK BRIGHTOS_BRX_APP_OK BRIGHTOS_SHELL_RUN_OK BRIGHTOS_ELF_USER_PROCESS_STARTED BRIGHTOS_ELF_USER_CLEANUP_OK BRIGHTOS_FILES_APP_OK; do
    if ! grep -q "$marker" "$LOG_PATH"; then
        echo "ERROR: required boot/storage/scheduler/application/shell marker missing: $marker" >&2
        exit 1
    fi
done
if ! grep -q "Storage controllers:" "$LOG_PATH" ||
   ! grep -q "Display controllers:" "$LOG_PATH" ||
   ! grep -q "USB host controllers:" "$LOG_PATH" ||
   ! grep -q "Display output:" "$LOG_PATH"; then
    echo "ERROR: hardware inventory omitted required controller or display fields." >&2
    exit 1
fi

if ! grep -q "ARP replies sent:" "$LOG_PATH" ||
   ! grep -q "ICMP echo replies sent:" "$LOG_PATH" ||
   ! grep -q "IPv4 address:" "$LOG_PATH" ||
   ! grep -q "Subnet mask:" "$LOG_PATH" ||
   ! grep -q "Gateway:" "$LOG_PATH" ||
   ! grep -q "DNS server:" "$LOG_PATH"; then
    echo "ERROR: network diagnostics omitted protocol or DHCP configuration fields." >&2
    exit 1
fi

if ! grep -q "BrightOS Files 1.0" "$LOG_PATH" ||
   ! grep -q "BRIGHTOS_FILES_APP_OK" "$LOG_PATH"; then
    echo "ERROR: bundled Ring 3 Files application did not list the root directory." >&2
    exit 1
fi

if ! grep -q "BRIGHTOS_RING3_FS_SYSCALLS_OK" "$LOG_PATH" ||
   ! grep -q "BrightOS Ring 3 filesystem syscalls OK" "$LOG_PATH"; then
    echo "ERROR: Ring 3 FAT16 list/write/read and invalid-pointer tests failed." >&2
    exit 1
fi

if ! grep -q "BrightOS ELF user process OK" "$LOG_PATH"; then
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
   ! grep -q "BrightOS ELF user process OK" "$LOG_PATH" ||\
   ! grep -q "BrightOS Ring 3 OK" "$LOG_PATH" ||\
   ! grep -q "brightos writable fat16 test" "$LOG_PATH" ||\
   ! grep -q "replacement content verified" "$LOG_PATH" ||\
   ! grep -q "File not found." "$LOG_PATH" ||\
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


# Probe additional legacy IDE positions. The driver must skip absent
# devices and discover disks attached as a primary slave or secondary master.
run_ata_position_test() {
    local index="$1"
    local expected="$2"
    local log="build/qemu-ata-position-$index.log"
    local monitor_log="build/qemu-ata-position-$index-monitor.log"
    set +e
    {
        sleep 5
        printf 'quit\n'
    } | timeout 12s qemu-system-i386 \
        -machine pc -m 128M -display none \
        -drive "file=$DISK_PATH,format=raw,if=ide,index=$index" \
        -serial "file:$log" -monitor stdio \
        -no-reboot -no-shutdown -kernel "$KERNEL_PATH" >"$monitor_log" 2>&1
    local status=$?
    set -e

    if ! grep -q "ATA_DEVICE=$expected" "$log" ||
       ! grep -q "BRIGHTOS_FAT16_OK" "$log"; then
        echo "ERROR: ATA position $index did not mount the test FAT16 disk." >&2
        cat "$log" >&2
        cat "$monitor_log" >&2
        exit 1
    fi
    if [[ "$status" -ne 0 && "$status" -ne 124 ]]; then
        echo "ERROR: ATA position QEMU exited unexpectedly (status: $status)." >&2
        exit 1
    fi
}

run_ata_position_test 1 PRIMARY_SLAVE
run_ata_position_test 2 SECONDARY_MASTER
echo "QEMU primary-slave and secondary-master ATA discovery tests passed."

# Q35 provides an Intel ICH9 AHCI controller. Verify class-code discovery
# without starting the controller or issuing disk commands.
# Q35 provides an Intel ICH9 AHCI controller. Attach the prepared
# FAT16 test disk to its first SATA port and verify IDENTIFY plus sector-zero I/O.
AHCI_LOG="build/qemu-ahci-discovery.log"
set +e
{
    sleep 5
    printf 'quit\n'
} | timeout 15s qemu-system-i386 \
    -machine q35 -m 128M -display none \
    -drive "if=none,id=ahcidisk,file=$DISK_PATH,format=raw" \
    -device ide-hd,drive=ahcidisk,bus=ide.0 \
    -serial "file:$AHCI_LOG" -monitor stdio \
    -no-reboot -no-shutdown -kernel "$KERNEL_PATH" >build/qemu-ahci-monitor.log 2>&1
ahci_status=$?
set -e
if ! grep -q "BRIGHTOS_AHCI_READY" "$AHCI_LOG" ||
   ! grep -q "BRIGHTOS_AHCI_DISK_OK" "$AHCI_LOG" ||
   ! grep -q "BRIGHTOS_AHCI_READ_OK" "$AHCI_LOG" ||
   ! grep -q "BRIGHTOS_BLOCKDEV_OK" "$AHCI_LOG" ||
   ! grep -q "BLOCKDEV_SELECTED=AHCI_READ_ONLY" "$AHCI_LOG" ||
   ! grep -q "BRIGHTOS_FAT16_OK" "$AHCI_LOG" ||
   ! grep -q "BRIGHTOS_BOOT_OK" "$AHCI_LOG"; then
    echo "ERROR: Q35 AHCI controller, SATA IDENTIFY, or sector read test failed." >&2
    cat "$AHCI_LOG" >&2
    cat build/qemu-ahci-monitor.log >&2
    exit 1
fi
if [[ "$ahci_status" -ne 0 && "$ahci_status" -ne 124 ]]; then
    echo "ERROR: AHCI QEMU exited unexpectedly ($ahci_status)." >&2
    exit 1
fi
echo "QEMU AHCI controller, SATA IDENTIFY, and sector read tests passed."

# A non-PCI ISA PC is a useful compatibility probe: optional PCI discovery
# must never prevent the generic x86 kernel from reaching its boot-ready state.
NO_PCI_LOG="build/qemu-no-pci.log"
set +e
{
    sleep 5
    printf 'quit\n'
} | timeout 12s qemu-system-i386 \
    -machine isapc -m 128M -display none \
    -serial "file:$NO_PCI_LOG" -monitor stdio \
    -no-reboot -no-shutdown -kernel "$KERNEL_PATH" >build/qemu-no-pci-monitor.log 2>&1
no_pci_status=$?
set -e

cat "$NO_PCI_LOG"
for marker in BRIGHTOS_PCI_UNAVAILABLE_CONTINUING BRIGHTOS_ATA_UNAVAILABLE_CONTINUING BRIGHTOS_BOOT_OK; do
    if ! grep -q "$marker" "$NO_PCI_LOG"; then
        echo "ERROR: non-PCI compatibility boot did not report $marker" >&2
        cat build/qemu-no-pci-monitor.log >&2
        exit 1
    fi
done
if grep -q "BRIGHTOS_BOOT_ERROR\\|BRIGHTOS_EXCEPTION" "$NO_PCI_LOG"; then
    echo "ERROR: non-PCI compatibility boot reported a fatal error." >&2
    exit 1
fi
if [[ "$no_pci_status" -ne 0 && "$no_pci_status" -ne 124 ]]; then
    echo "ERROR: non-PCI QEMU exited unexpectedly (status: $no_pci_status)." >&2
    exit 1
fi

echo "QEMU non-PCI ISA compatibility boot test passed."

echo "QEMU direct Multiboot kernel boot, storage, shell, scheduler, and BRX smoke tests passed."

# Boot with a QEMU RTL8139 NIC. This validates PCI binding, I/O BAR setup,
# DMA ring initialization and polling-mode device startup.
RTL8139_LOG="build/qemu-rtl8139.log"
set +e
{
    sleep 6
    printf 'quit\n'
} | timeout 14s qemu-system-i386 \
    -machine pc -m 128M -display none -nic user,model=rtl8139 \
    -serial "file:$RTL8139_LOG" -monitor stdio \
    -no-reboot -no-shutdown -kernel "$KERNEL_PATH" >build/qemu-rtl8139-monitor.log 2>&1
rtl8139_status=$?
set -e
if ! grep -q "BRIGHTOS_RTL8139_READY" "$RTL8139_LOG" ||
   ! grep -q "BRIGHTOS_NET_DRIVER_ACTIVE" "$RTL8139_LOG" ||
   ! grep -q "BRIGHTOS_DHCP_CONFIGURED" "$RTL8139_LOG"; then
    echo "ERROR: QEMU RTL8139 driver did not initialize." >&2
    cat "$RTL8139_LOG" >&2
    cat build/qemu-rtl8139-monitor.log >&2
    exit 1
fi
if [[ "$rtl8139_status" -ne 0 && "$rtl8139_status" -ne 124 ]]; then
    echo "ERROR: RTL8139 QEMU test exited unexpectedly ($rtl8139_status)." >&2
    exit 1
fi
echo "QEMU RTL8139 driver initialization test passed."


# Boot with QEMU's Intel 82540EM NIC to exercise the second DMA-backed driver.
E1000_LOG="build/qemu-e1000.log"
set +e
{
    sleep 6
    printf 'quit\n'
} | timeout 14s qemu-system-i386 \
    -machine pc -m 128M -display none -nic user,model=e1000 \
    -serial "file:$E1000_LOG" -monitor stdio \
    -no-reboot -no-shutdown -kernel "$KERNEL_PATH" >build/qemu-e1000-monitor.log 2>&1
e1000_status=$?
set -e
if ! grep -q "BRIGHTOS_E1000_READY" "$E1000_LOG" ||
   ! grep -q "BRIGHTOS_E1000_MMIO_UNCACHED_OK" "$E1000_LOG" ||
   ! grep -q "BRIGHTOS_NET_E1000_ACTIVE" "$E1000_LOG" ||
   ! grep -q "BRIGHTOS_DHCP_CONFIGURED" "$E1000_LOG"; then
    echo "ERROR: QEMU e1000 driver did not initialize." >&2
    cat "$E1000_LOG" >&2
    cat build/qemu-e1000-monitor.log >&2
    exit 1
fi
if [[ "$e1000_status" -ne 0 && "$e1000_status" -ne 124 ]]; then
    echo "ERROR: e1000 QEMU test exited unexpectedly ($e1000_status)." >&2
    exit 1
fi
echo "QEMU e1000 driver initialization test passed."

# Exercise outbound ARP, UDP DNS request construction and DNS A-record parsing
# through QEMU's user-mode network and DNS forwarder.
DNS_LOG="build/qemu-dns.log"
set +e
{
    sleep 6
    send_text "dns example.com"
    sleep 7
    printf 'quit\n'
} | timeout 25s qemu-system-i386 \
    -machine pc -m 128M -display none -nic user,model=rtl8139 \
    -serial "file:$DNS_LOG" -monitor stdio \
    -no-reboot -no-shutdown -kernel "$KERNEL_PATH" >build/qemu-dns-monitor.log 2>&1
dns_status=$?
set -e
if ! grep -q "BRIGHTOS_DHCP_CONFIGURED" "$DNS_LOG" ||
   ! grep -q "BRIGHTOS_DNS_RESOLVED" "$DNS_LOG" ||
   ! grep -q "DNS A record:" "$DNS_LOG"; then
    echo "ERROR: outbound ARP/UDP DNS lookup did not resolve example.com." >&2
    cat "$DNS_LOG" >&2
    cat build/qemu-dns-monitor.log >&2
    exit 1
fi
if [[ "$dns_status" -ne 0 && "$dns_status" -ne 124 ]]; then
    echo "ERROR: DNS QEMU test exited unexpectedly ($dns_status)." >&2
    exit 1
fi
echo "QEMU outbound ARP and UDP DNS A-record test passed."
