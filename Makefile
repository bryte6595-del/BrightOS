SHELL := /bin/bash

CC = gcc
LD = ld
NASM = nasm
GRUB_FILE = grub-file
GRUB_MKRESCUE = grub-mkrescue
OBJCOPY = objcopy

BUILD := build
ISO_ROOT := $(BUILD)/iso
KERNEL := $(BUILD)/brightos.elf
ISO := $(BUILD)/brightos.iso

CFLAGS := -m32 -march=i486 -std=gnu11 -O2 -g \
          -ffreestanding -fno-stack-protector -fno-pic -fno-pie \
          -fno-builtin -fno-asynchronous-unwind-tables \
          -mno-mmx -mno-sse -mno-sse2 \
          -Wall -Wextra -Werror -Wshadow -Wstrict-prototypes -Iinclude
LDFLAGS := -m elf_i386 -T linker.ld -nostdlib -z max-page-size=0x1000

.PHONY: all tools smoke-tools iso-tools kernel apps verify iso check run clean

# The default development build deliberately stops before ISO packaging.
all: kernel verify

tools:
	@set -eu; for tool in gcc ld nasm grub-file readelf nm objcopy python3; do \
		command -v "$$tool" >/dev/null 2>&1 || { echo "ERROR: missing kernel build tool: $$tool" >&2; exit 1; }; \
	done
	@echo "Kernel toolchain check passed."

smoke-tools:
	@set -eu; for tool in qemu-system-i386 timeout mkfs.fat mcopy dd python3; do \
		command -v "$$tool" >/dev/null 2>&1 || { echo "ERROR: missing smoke-test tool: $$tool" >&2; exit 1; }; \
	done
	@echo "Kernel smoke-test tools check passed."

iso-tools:
	@set -eu; for tool in grub-mkrescue xorriso; do \
		command -v "$$tool" >/dev/null 2>&1 || { echo "ERROR: missing ISO packaging tool: $$tool" >&2; exit 1; }; \
	done
	@echo "ISO packaging tools check passed."

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/boot.o: src/boot.asm | $(BUILD)
	$(NASM) -f elf32 -Wall -Werror -w-reloc-abs-dword -w-reloc-rel-dword $< -o $@

$(BUILD)/gdt.o: src/gdt.asm | $(BUILD)
	$(NASM) -f elf32 -Wall -Werror -w-reloc-abs-dword -w-reloc-rel-dword $< -o $@

$(BUILD)/interrupts_asm.o: src/interrupts.asm | $(BUILD)
	$(NASM) -f elf32 -Wall -Werror -w-reloc-abs-dword -w-reloc-rel-dword $< -o $@

$(BUILD)/kernel.o: src/kernel.c src/elf32.h src/elfload.h src/pmm.h src/dma.h src/gdt.h src/syscall.h src/interrupts.h src/console.h src/serial.h src/shell.h src/heap.h src/paging.h src/ata.h src/blockdev.h src/fat16.h src/fat32.h src/tasking.h src/brx.h src/graphics.h src/pci.h src/process.h src/desktop.h src/mouse.h src/net.h src/usb.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/elf32.o: src/elf32.c src/elf32.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/elfload.o: src/elfload.c src/elfload.h src/elf32.h src/paging.h src/pmm.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/pmm.o: src/pmm.c src/pmm.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/dma.o: src/dma.c src/dma.h src/pmm.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/gdt_c.o: src/gdt.c src/gdt.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/interrupts_c.o: src/interrupts.c src/interrupts.h src/tasking.h src/syscall.h src/gdt.h src/mouse.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/syscall.o: src/syscall.c src/syscall.h include/brightos/abi.h src/interrupts.h src/tasking.h src/paging.h src/console.h src/serial.h src/fat16.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/console.o: src/console.c src/console.h src/graphics.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/graphics.o: src/graphics.c src/graphics.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/mouse.o: src/mouse.c src/mouse.h src/usb.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/desktop.o: src/desktop.c src/desktop.h src/graphics.h src/mouse.h src/keyboard.h src/fat16.h src/serial.h src/net.h src/ata.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/serial.o: src/serial.c src/serial.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/usb.o: src/usb.c src/usb.h src/pci.h src/dma.h src/serial.h src/interrupts.h src/keyboard.h src/mouse.h src/blockdev.h src/ehci.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/ehci.o: src/ehci.c src/ehci.h src/pci.h src/paging.h src/dma.h src/interrupts.h src/serial.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/pci.o: src/pci.c src/pci.h src/serial.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/ahci.o: src/ahci.c src/ahci.h src/pci.h src/paging.h src/dma.h src/serial.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/rtl8139.o: src/rtl8139.c src/rtl8139.h src/pci.h src/serial.h src/dma.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/e1000.o: src/e1000.c src/e1000.h src/pci.h src/serial.h src/dma.h src/paging.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/net.o: src/net.c src/net.h src/pci.h src/serial.h src/rtl8139.h src/e1000.h src/interrupts.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/keyboard.o: src/keyboard.c src/keyboard.h src/interrupts.h src/usb.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/shell.o: src/shell.c src/shell.h src/console.h src/keyboard.h src/serial.h src/pmm.h src/interrupts.h src/heap.h src/paging.h src/ata.h src/fat16.h src/fat32.h src/tasking.h src/brx.h src/pci.h src/process.h src/net.h src/ahci.h src/usb.h src/graphics.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/heap.o: src/heap.c src/heap.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/paging.o: src/paging.c src/paging.h src/pmm.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/ata.o: src/ata.c src/ata.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/blockdev.o: src/blockdev.c src/blockdev.h src/ata.h src/ahci.h src/usb.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/fat16.o: src/fat16.c src/fat16.h src/blockdev.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/fat32.o: src/fat32.c src/fat32.h src/blockdev.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/tasking.o: src/tasking.c src/tasking.h src/gdt.h src/paging.h src/pmm.h src/serial.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/process.o: src/process.c src/process.h src/fat16.h src/elfload.h src/paging.h src/pmm.h src/tasking.h src/serial.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/brx.o: src/brx.c src/brx.h src/fat16.h src/console.h src/serial.h src/pmm.h src/tasking.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(KERNEL): $(BUILD)/boot.o $(BUILD)/kernel.o $(BUILD)/elf32.o $(BUILD)/elfload.o $(BUILD)/pmm.o $(BUILD)/dma.o $(BUILD)/graphics.o $(BUILD)/mouse.o $(BUILD)/desktop.o $(BUILD)/gdt.o $(BUILD)/gdt_c.o $(BUILD)/interrupts_asm.o $(BUILD)/interrupts_c.o $(BUILD)/console.o $(BUILD)/serial.o $(BUILD)/keyboard.o $(BUILD)/shell.o $(BUILD)/heap.o $(BUILD)/paging.o $(BUILD)/ahci.o $(BUILD)/ata.o $(BUILD)/blockdev.o $(BUILD)/fat16.o $(BUILD)/fat32.o $(BUILD)/tasking.o $(BUILD)/syscall.o $(BUILD)/brx.o $(BUILD)/process.o $(BUILD)/pci.o $(BUILD)/rtl8139.o $(BUILD)/e1000.o $(BUILD)/net.o $(BUILD)/ehci.o $(BUILD)/usb.o linker.ld
	$(LD) $(LDFLAGS) -o $@ $(BUILD)/boot.o $(BUILD)/kernel.o $(BUILD)/elf32.o $(BUILD)/elfload.o $(BUILD)/pmm.o $(BUILD)/dma.o $(BUILD)/graphics.o $(BUILD)/mouse.o $(BUILD)/desktop.o $(BUILD)/gdt.o $(BUILD)/gdt_c.o $(BUILD)/interrupts_asm.o $(BUILD)/interrupts_c.o $(BUILD)/console.o $(BUILD)/serial.o $(BUILD)/keyboard.o $(BUILD)/shell.o $(BUILD)/heap.o $(BUILD)/paging.o $(BUILD)/ahci.o $(BUILD)/ata.o $(BUILD)/blockdev.o $(BUILD)/fat16.o $(BUILD)/fat32.o $(BUILD)/tasking.o $(BUILD)/syscall.o $(BUILD)/brx.o $(BUILD)/process.o $(BUILD)/pci.o $(BUILD)/rtl8139.o $(BUILD)/e1000.o $(BUILD)/net.o $(BUILD)/ehci.o $(BUILD)/usb.o
	@echo "Linked $(KERNEL)"

kernel: tools $(KERNEL)

$(BUILD)/brightos-files.o: apps/files.c include/brightos/syscall.h include/brightos/abi.h | $(BUILD)
	$(CC) -m32 -march=i486 -std=gnu11 -Os -ffreestanding -fno-stack-protector -fno-pic -fno-pie -fno-builtin -fno-asynchronous-unwind-tables -mno-mmx -mno-sse -mno-sse2 -Wall -Wextra -Werror -Wshadow -Wstrict-prototypes -Iinclude -c $< -o $@

$(BUILD)/brightos-files.elf: $(BUILD)/brightos-files.o apps/user.ld
	$(LD) -m elf_i386 -T apps/user.ld -nostdlib -z max-page-size=0x1000 -o $@ $(BUILD)/brightos-files.o
	@readelf -h $@ | grep -q 'Class:.*ELF32'
	@readelf -lW $@ | grep -q 'LOAD'
	@echo "Built Ring 3 Files application: $@"

apps: $(BUILD)/brightos-files.elf

$(BUILD)/abi-smoke.o: tests/abi/abi-smoke.c include/brightos/syscall.h include/brightos/abi.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

verify: $(KERNEL) $(BUILD)/abi-smoke.o $(BUILD)/brightos-files.elf
	@$(GRUB_FILE) --is-x86-multiboot $(KERNEL) || { echo "ERROR: kernel is not a valid Multiboot v1 image." >&2; exit 1; }
	@readelf -h $(KERNEL) | grep -q 'Class:.*ELF32' || { echo "ERROR: expected a 32-bit ELF kernel." >&2; exit 1; }
	@readelf -h $(KERNEL) | grep -q 'Machine:.*Intel 80386' || { echo "ERROR: unexpected ELF machine type." >&2; exit 1; }
	@test -z "$$(nm -u $(KERNEL))" || { echo "ERROR: kernel contains unresolved symbols."; nm -u $(KERNEL); exit 1; }
	@readelf -lW $(KERNEL) | awk '$$1 == "LOAD" && $$7 ~ /W/ && $$7 ~ /E/ { bad=1 } END { exit bad }' || { echo "ERROR: kernel contains a writable/executable load segment." >&2; exit 1; }
	@echo "Kernel format, symbols, and segment-permission checks passed."
	@readelf -h $(BUILD)/brightos-files.elf | grep -q 'Machine:.*Intel 80386'
	@echo "Ring 3 Files application ELF verification passed."

$(ISO): verify $(BUILD)/brightos-files.elf grub/grub.cfg
	rm -rf $(ISO_ROOT)
	mkdir -p $(ISO_ROOT)/boot/grub $(ISO_ROOT)/apps
	cp $(BUILD)/brightos-files.elf $(ISO_ROOT)/apps/brightos-files.elf
	cp include/brightos/abi.h include/brightos/syscall.h $(ISO_ROOT)/apps/
	printf 'BrightOS release payload\nVersion: 0.1.0\nArchitecture: i386\nBoot: Legacy BIOS / GRUB Multiboot\nBundled app: apps/brightos-files.elf\n' > $(ISO_ROOT)/apps/README.txt
	cp $(KERNEL) $(ISO_ROOT)/boot/brightos.elf
	$(OBJCOPY) --strip-debug $(ISO_ROOT)/boot/brightos.elf
	@$(GRUB_FILE) --is-x86-multiboot $(ISO_ROOT)/boot/brightos.elf || { echo "ERROR: staged release kernel lost its Multiboot header." >&2; exit 1; }
	cp grub/grub.cfg $(ISO_ROOT)/boot/grub/grub.cfg
	$(GRUB_MKRESCUE) -o $(ISO) $(ISO_ROOT)
	@test -s $(ISO) || { echo "ERROR: ISO was not created or is empty." >&2; exit 1; }
	@echo "Created $(ISO)"

iso: tools iso-tools $(ISO)

check: kernel verify smoke-tools
	@python3 tools/brpkg.py selftest
	@python3 tools/brmeta.py selftest
	@bash scripts/kernel-smoke-test.sh $(KERNEL)
	@bash scripts/fat32-smoke-test.sh $(KERNEL)
	@bash scripts/usb-enumeration-test.sh $(KERNEL)
	@bash scripts/usb-storage-test.sh $(KERNEL)
	@bash scripts/ehci-storage-test.sh $(KERNEL)

run: kernel
	qemu-system-i386 -machine pc -m 128M -kernel $(KERNEL)

clean:
	rm -rf $(BUILD)
