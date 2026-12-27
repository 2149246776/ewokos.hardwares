# Apple M4 (Mac mini) UEFI loader / initramfs / build.
#
# Toolchain: aarch64-none-elf-gcc in PATH (same as the 8gen3 EFI bundle).
# loader target -> BOOTAA64.EFI (reads \EFI\EWOKOS\KERNEL.BIN + INITRAMFS.IMG)
# bundle target -> BOOTAA64.EFI + KERNEL.BIN + INITRAMFS.IMG (ESP payload)
# target  ->.fd     (boot-harness safety; offline only)

CC = aarch64-none-elf-gcc
LD = aarch64-none-elf-ld

LOADER_CFLAGS = -ffreestanding -fno-stack-protector -fno-stack-check \
	-fno-asynchronous-unwind-tables -fno-unwind-tables -fshort-wchar \
	-fPIE -fvisibility=hidden -mgeneral-regs-only -mstrict-align \
	-O2 -Wall -Wextra -I. -I../include

LOADER_LDFLAGS = -T linker.ld -e efi_main

KERNEL_INPUT ?= ../kernel/kernel.bin
SYSTEM_ROOT = ../system/build_aarch64
RAMFS_STAGING = build/initramfs
INITRAMFS_MB ?= 64
INITRAMFS_IMAGE = INITRAMFS.IMG
PROFILE ?= default
ifeq ($(PROFILE),desktop)
UI_PROFILE = 1
else
UI_PROFILE = 0
endif
ifeq ($(PROFILE),qemu)
INIT_RAMFS_SOURCE = $(SYSTEM_ROOT)/etc/init.qemu.rd
else ifeq ($(PROFILE),wifi)
INIT_RAMFS_SOURCE = $(SYSTEM_ROOT)/etc/init.wifi.rd
else ifeq ($(PROFILE),net)
INIT_RAMFS_SOURCE = $(SYSTEM_ROOT)/etc/init.net.rd
else
INIT_RAMFS_SOURCE = $(SYSTEM_ROOT)/etc/init.ramfs.rd
endif

SYSTEM_FILES = \
	$(SYSTEM_ROOT)/etc/kernel/kernel.conf \
	$(SYSTEM_ROOT)/etc/passwd $(SYSTEM_ROOT)/etc/group \
	$(SYSTEM_ROOT)/etc/init.ramfs.rd $(SYSTEM_ROOT)/etc/init.qemu.rd \
	$(SYSTEM_ROOT)/etc/init.net.rd $(SYSTEM_ROOT)/etc/init.wifi.rd \
	$(SYSTEM_ROOT)/etc/m4-nfs.rd \
	$(SYSTEM_ROOT)/sbin/init $(SYSTEM_ROOT)/sbin/core \
	$(SYSTEM_ROOT)/sbin/vfsd $(SYSTEM_ROOT)/sbin/sdfsd \
	$(SYSTEM_ROOT)/sbin/switchroot $(SYSTEM_ROOT)/sbin/sessiond \
	$(SYSTEM_ROOT)/sbin/sshd $(SYSTEM_ROOT)/sbin/sftp-server \
	$(SYSTEM_ROOT)/bin/ipcserv $(SYSTEM_ROOT)/bin/shell \
	$(SYSTEM_ROOT)/bin/login $(SYSTEM_ROOT)/bin/session \
	$(SYSTEM_ROOT)/bin/bgrun $(SYSTEM_ROOT)/bin/sleep \
	$(SYSTEM_ROOT)/bin/wdping \
	$(SYSTEM_ROOT)/bin/m4bootarm \
	$(SYSTEM_ROOT)/bin/m4avtest $(SYSTEM_ROOT)/bin/mp3player \
	$(SYSTEM_ROOT)/bin/oggplayer \
	$(SYSTEM_ROOT)/bin/cat $(SYSTEM_ROOT)/bin/ls $(SYSTEM_ROOT)/bin/ps \
	$(SYSTEM_ROOT)/bin/devcmd $(SYSTEM_ROOT)/bin/md5sum $(SYSTEM_ROOT)/bin/df \
	$(SYSTEM_ROOT)/bin/uname $(SYSTEM_ROOT)/bin/date \
	$(SYSTEM_ROOT)/bin/mount $(SYSTEM_ROOT)/bin/umount \
	$(SYSTEM_ROOT)/bin/find $(SYSTEM_ROOT)/bin/top \
	$(SYSTEM_ROOT)/bin/kill $(SYSTEM_ROOT)/bin/rm $(SYSTEM_ROOT)/bin/mkdir \
	$(SYSTEM_ROOT)/bin/reboot $(SYSTEM_ROOT)/bin/echo \
	$(SYSTEM_ROOT)/etc/ssh_host_rsa_key.der \
	$(SYSTEM_ROOT)/drivers/timerd $(SYSTEM_ROOT)/drivers/piped \
	$(SYSTEM_ROOT)/drivers/ramfsd $(SYSTEM_ROOT)/drivers/nulld \
	$(SYSTEM_ROOT)/drivers/netd $(SYSTEM_ROOT)/drivers/logd \
	$(SYSTEM_ROOT)/drivers/nfsfsd \
	$(SYSTEM_ROOT)/drivers/displaymand \
	$(SYSTEM_ROOT)/bin/ipconfig \
	$(SYSTEM_ROOT)/drivers/m4/ttyd $(SYSTEM_ROOT)/drivers/m4/net \
	$(SYSTEM_ROOT)/drivers/m4/powerd \
	$(SYSTEM_ROOT)/drivers/m4/displayd \
	$(SYSTEM_ROOT)/drivers/m4/avdd \
	$(SYSTEM_ROOT)/drivers/m4/g2dd \
	$(SYSTEM_ROOT)/drivers/m4/usbhostd \
	$(SYSTEM_ROOT)/drivers/m4/usbfat32fsd \
	$(SYSTEM_ROOT)/drivers/m4/hid_keybd \
	$(SYSTEM_ROOT)/drivers/m4/hid_moused \
	$(SYSTEM_ROOT)/drivers/m4/btd \
	$(SYSTEM_ROOT)/drivers/m4/wland \
	$(SYSTEM_ROOT)/etc/wlan/network.json

ifeq ($(UI_PROFILE),1)
SYSTEM_FILES += \
	$(SYSTEM_ROOT)/etc/init.rd $(SYSTEM_ROOT)/etc/display.json \
	$(SYSTEM_ROOT)/etc/x/x.json $(SYSTEM_ROOT)/etc/x/xinit.rd \
	$(SYSTEM_ROOT)/drivers/fontd $(SYSTEM_ROOT)/drivers/xserverd \
	$(SYSTEM_ROOT)/bin/x/xsession $(SYSTEM_ROOT)/bin/x/xlauncher \
	$(SYSTEM_ROOT)/bin/x/statusbar \
	$(SYSTEM_ROOT)/sbin/x/xmouse $(SYSTEM_ROOT)/sbin/x/xim_none \
	$(SYSTEM_ROOT)/sbin/x/xwm/misa \
	$(SYSTEM_ROOT)/usr/system/fonts/system.ttf \
	$(SYSTEM_ROOT)/usr/x/xwm/misa/theme.json \
	$(SYSTEM_ROOT)/apps/opengl/ocean/ocean \
	$(SYSTEM_ROOT)/apps/opengl/teapot/teapot
endif

.PHONY: all loader bundle kernel initramfs qemu qemu-run qemu-test qemu-usb-run qemu-usb-test qemu-usb-hub-test qemu-grub-fallback qemu-guard-test qemu-net-run qemu-net-test clean FORCE

all: bundle

loader: BOOTAA64.EFI

bundle: BOOTAA64.EFI KERNEL.BIN $(INITRAMFS_IMAGE)

kernel: KERNEL.BIN

initramfs: $(INITRAMFS_IMAGE)

BOOTAA64.EFI: loader.elf mkpefi.py
	python3 mkpefi.py loader.elf BOOTAA64.EFI 10

loader.elf: main.o linker.ld
	$(LD) main.o $(LOADER_LDFLAGS) -o $@

main.o: main.c efi.h ../include/apple_m4_platform.h
	$(CC) $(LOADER_CFLAGS) -c $< -o $@

KERNEL.BIN: FORCE
	@if [ ! -f "$(KERNEL_INPUT)" ]; then \
		echo "ERROR: missing $(KERNEL_INPUT) (build kernel first)"; exit 1; \
	fi
	cp -p "$(KERNEL_INPUT)" "$@"

$(INITRAMFS_IMAGE): FORCE
	@missing=0; for f in $(SYSTEM_FILES); do \
		if [ ! -f "$$f" ]; then echo "ERROR: missing system output $$f"; missing=1; fi; \
	done; if [ $$missing -ne 0 ]; then \
		echo "       build the system first: make -C hardwares/apple/m4/system"; \
		exit 1; \
	fi
	@rm -rf "$(RAMFS_STAGING)"
	@mkdir -p "$(RAMFS_STAGING)/etc/kernel" "$(RAMFS_STAGING)/sbin" \
		"$(RAMFS_STAGING)/bin" "$(RAMFS_STAGING)/drivers/m4"
	@cp -p "$(SYSTEM_ROOT)/etc/kernel/kernel.conf" "$(RAMFS_STAGING)/etc/kernel/"
	@cp -p "$(SYSTEM_ROOT)/etc/passwd" "$(SYSTEM_ROOT)/etc/group" "$(RAMFS_STAGING)/etc/"
	@cp -p "$(SYSTEM_ROOT)/etc/ssh_host_rsa_key.der" "$(RAMFS_STAGING)/etc/"
	@cp -p "$(SYSTEM_ROOT)/etc/m4-nfs.rd" "$(RAMFS_STAGING)/etc/"
	@cp -p "$(INIT_RAMFS_SOURCE)" "$(RAMFS_STAGING)/etc/init.ramfs.rd"
	@cp -p "$(SYSTEM_ROOT)/sbin/init" "$(SYSTEM_ROOT)/sbin/core" \
		"$(SYSTEM_ROOT)/sbin/vfsd" "$(SYSTEM_ROOT)/sbin/sdfsd" \
		"$(SYSTEM_ROOT)/sbin/switchroot" "$(SYSTEM_ROOT)/sbin/sessiond" \
		"$(SYSTEM_ROOT)/sbin/sshd" "$(SYSTEM_ROOT)/sbin/sftp-server" \
		"$(RAMFS_STAGING)/sbin/"
	@cp -p "$(SYSTEM_ROOT)/bin/ipcserv" "$(SYSTEM_ROOT)/bin/shell" \
		"$(SYSTEM_ROOT)/bin/login" "$(SYSTEM_ROOT)/bin/session" \
		"$(SYSTEM_ROOT)/bin/bgrun" "$(SYSTEM_ROOT)/bin/sleep" \
		"$(SYSTEM_ROOT)/bin/wdping" \
		"$(SYSTEM_ROOT)/bin/m4bootarm" \
		"$(SYSTEM_ROOT)/bin/m4anetest" \
		"$(SYSTEM_ROOT)/bin/m4avtest" "$(SYSTEM_ROOT)/bin/wavplayer" \
		"$(SYSTEM_ROOT)/bin/mp3player" "$(SYSTEM_ROOT)/bin/oggplayer" \
		"$(SYSTEM_ROOT)/bin/cat" "$(SYSTEM_ROOT)/bin/ls" "$(SYSTEM_ROOT)/bin/ps" \
		"$(SYSTEM_ROOT)/bin/devcmd" "$(SYSTEM_ROOT)/bin/md5sum" "$(SYSTEM_ROOT)/bin/df" \
		"$(SYSTEM_ROOT)/bin/uname" "$(SYSTEM_ROOT)/bin/date" \
		"$(SYSTEM_ROOT)/bin/mount" "$(SYSTEM_ROOT)/bin/umount" \
		"$(SYSTEM_ROOT)/bin/find" "$(SYSTEM_ROOT)/bin/top" \
		"$(SYSTEM_ROOT)/bin/kill" "$(SYSTEM_ROOT)/bin/rm" "$(SYSTEM_ROOT)/bin/mkdir" \
		"$(SYSTEM_ROOT)/bin/reboot" "$(SYSTEM_ROOT)/bin/echo" \
		"$(RAMFS_STAGING)/bin/"
	@cp -p "$(SYSTEM_ROOT)/drivers/timerd" "$(SYSTEM_ROOT)/drivers/piped" \
		"$(SYSTEM_ROOT)/drivers/ramfsd" "$(SYSTEM_ROOT)/drivers/nulld" \
		"$(SYSTEM_ROOT)/drivers/netd" "$(SYSTEM_ROOT)/drivers/logd" \
		"$(SYSTEM_ROOT)/drivers/nfsfsd" \
		"$(SYSTEM_ROOT)/drivers/displaymand" \
		"$(RAMFS_STAGING)/drivers/"
	@mkdir -p "$(RAMFS_STAGING)/mnt/nfs"
	@cp -p "$(SYSTEM_ROOT)/drivers/m4/ttyd" "$(SYSTEM_ROOT)/drivers/m4/net" \
		"$(SYSTEM_ROOT)/drivers/m4/powerd" "$(SYSTEM_ROOT)/drivers/m4/displayd" \
		"$(SYSTEM_ROOT)/drivers/m4/g2dd" \
		"$(SYSTEM_ROOT)/drivers/m4/usbhostd" "$(SYSTEM_ROOT)/drivers/m4/usbfat32fsd" \
		"$(SYSTEM_ROOT)/drivers/m4/hid_keybd" "$(SYSTEM_ROOT)/drivers/m4/hid_moused" \
		"$(SYSTEM_ROOT)/drivers/m4/btd" \
		"$(SYSTEM_ROOT)/drivers/m4/wland" "$(SYSTEM_ROOT)/drivers/m4/m4soundd" \
		"$(SYSTEM_ROOT)/drivers/m4/avdd" \
		"$(RAMFS_STAGING)/drivers/m4/"
	@mkdir -p "$(RAMFS_STAGING)/etc/wlan"
	@cp -p "$(SYSTEM_ROOT)/etc/wlan/network.json" "$(RAMFS_STAGING)/etc/wlan/"
	@cp -p "$(SYSTEM_ROOT)/bin/ipconfig" "$(RAMFS_STAGING)/bin/"
	@mkdir -p "$(RAMFS_STAGING)/etc/firmware/brcm"
	@cp -p ../firmware/brcm/brcmfmac4388c2-pcie.apple,sakhalin.bin \
		../firmware/brcm/brcmfmac4388c2-pcie.apple,sakhalin.clm_blob \
		../firmware/brcm/brcmfmac4388c2-pcie.apple,sakhalin.txcap_blob \
		../firmware/brcm/brcmfmac4388c2-pcie.apple,sakhalin.sig \
		../firmware/brcm/brcmfmac4388c2-pcie.txt \
		../firmware/brcm/brcmbt4388c2-apple,sakhalin-a.bin \
		../firmware/brcm/brcmbt4388c2-apple,sakhalin-a.ptb \
		../firmware/brcm/brcmbt4388c2-btbf-cal.bin \
		"$(RAMFS_STAGING)/etc/firmware/brcm/"
	@mkdir -p "$(RAMFS_STAGING)/usr/lib/firmware/apple"
	@cp -p ../firmware/apple/avd-fw-v5-t1.bin \
		"$(RAMFS_STAGING)/usr/lib/firmware/apple/"
ifeq ($(UI_PROFILE),1)
	@mkdir -p "$(RAMFS_STAGING)/bin/x" "$(RAMFS_STAGING)/sbin/x" \
		"$(RAMFS_STAGING)/usr" "$(RAMFS_STAGING)/etc/x"
	@cp -p "$(SYSTEM_ROOT)/drivers/fontd" "$(SYSTEM_ROOT)/drivers/xserverd" \
		"$(RAMFS_STAGING)/drivers/"
	@cp -p "$(SYSTEM_ROOT)/bin/x/"* "$(RAMFS_STAGING)/bin/x/"
	@cp -p "$(SYSTEM_ROOT)/bin/fbshot" "$(RAMFS_STAGING)/bin/fbshot"
	@cp -Rp "$(SYSTEM_ROOT)/sbin/x/." "$(RAMFS_STAGING)/sbin/x/"
	@cp -Rp "$(SYSTEM_ROOT)/usr/." "$(RAMFS_STAGING)/usr/"
	@cp -p "$(SYSTEM_ROOT)/etc/init.rd" "$(SYSTEM_ROOT)/etc/display.json" \
		"$(RAMFS_STAGING)/etc/"
	@cp -p "$(SYSTEM_ROOT)/etc/x/x.json" "$(SYSTEM_ROOT)/etc/x/xinit.rd" \
		"$(RAMFS_STAGING)/etc/x/"
	@mkdir -p "$(RAMFS_STAGING)/home/root"
	@touch "$(RAMFS_STAGING)/home/root/pgl_direct"
	@mkdir -p "$(RAMFS_STAGING)/apps/utils" "$(RAMFS_STAGING)/apps/opengl/ocean" "$(RAMFS_STAGING)/apps/opengl/teapot"
	@cp -Rp "$(SYSTEM_ROOT)/apps/VideoPlayer/." "$(RAMFS_STAGING)/apps/VideoPlayer/"
	@cp -Rp "$(SYSTEM_ROOT)/apps/xterm/." "$(RAMFS_STAGING)/apps/xterm/"
	@cp -Rp "$(SYSTEM_ROOT)/apps/xapps/." "$(RAMFS_STAGING)/apps/xapps/"
	@cp -Rp "$(SYSTEM_ROOT)/apps/xfinder/." "$(RAMFS_STAGING)/apps/xfinder/"
	@cp -Rp "$(SYSTEM_ROOT)/apps/setup/." "$(RAMFS_STAGING)/apps/setup/"
	@cp -Rp "$(SYSTEM_ROOT)/apps/opengl/ocean/." "$(RAMFS_STAGING)/apps/opengl/ocean/"
	@cp -Rp "$(SYSTEM_ROOT)/apps/opengl/teapot/." "$(RAMFS_STAGING)/apps/opengl/teapot/"
	@cp -Rp "$(SYSTEM_ROOT)/apps/utils/xcores/." "$(RAMFS_STAGING)/apps/utils/xcores/"
endif
	@mkdir -p "$(RAMFS_STAGING)/data/media"
	@cp -Rp ../../../../projects/data/media/textures "$(RAMFS_STAGING)/data/media/"
	@dd if=/dev/zero of="$@" bs=1k count=$$(expr $(INITRAMFS_MB) \* 1024) 2>/dev/null
	@mke2fs -t ext3 -b 4096 -I 128 -J size=4 "$@" >/dev/null
	@cd "$(RAMFS_STAGING)" && find . -type f | e2cp -ap -G0 -O0 -d "$(abspath $@):$(empty)/"
	@echo "==== $(INITRAMFS_IMAGE) created from prebuilt kernel/system outputs ===="

# ---- QEMU virt offline validation --------------------------------------
QEMU_EFI_FIRMWARE ?= /opt/homebrew/share/qemu/edk2-aarch64-code.fd
QEMU_EXTRA_ARGS ?=
QEMU_KERNEL_INPUT ?= ../kernel/kernel_qemu.bin

qemu: qemu/BOOTAA64.EFI qemu/KERNEL.BIN qemu/INITRAMFS.IMG

qemu/main_qemu.o: main.c efi.h ../include/apple_m4_platform.h
	@mkdir -p qemu
	$(CC) $(LOADER_CFLAGS) -DAPPLE_M4_QEMU_TEST -c $< -o $@

qemu/loader_qemu.elf: qemu/main_qemu.o linker.ld
	$(LD) qemu/main_qemu.o $(LOADER_LDFLAGS) -o $@

qemu/BOOTAA64.EFI: qemu/loader_qemu.elf mkpefi.py
	python3 mkpefi.py qemu/loader_qemu.elf $@ 10

qemu/KERNEL.BIN: FORCE
	@mkdir -p qemu
	@if [ ! -f "$(QEMU_KERNEL_INPUT)" ]; then \
		echo "ERROR: missing $(QEMU_KERNEL_INPUT) (make -C ../kernel TEST_QEMU=1 first)"; exit 1; \
	fi
	cp -p "$(QEMU_KERNEL_INPUT)" "$@"

qemu/INITRAMFS.IMG: $(INITRAMFS_IMAGE) FORCE
	@mkdir -p qemu
	cp -p "$(INITRAMFS_IMAGE)" "$@"

qemu-run: qemu
	@if [ ! -f "$(QEMU_EFI_FIRMWARE)" ]; then \
		echo "ERROR: EDK2 firmware not found: $(QEMU_EFI_FIRMWARE)"; exit 1; \
	fi
	@mkdir -p qemu/esp/EFI/BOOT qemu/esp/EFI/EWOKOS
	cp qemu/BOOTAA64.EFI qemu/esp/EFI/BOOT/BOOTAA64.EFI
	cp qemu/KERNEL.BIN qemu/esp/EFI/EWOKOS/KERNEL.BIN
	cp qemu/INITRAMFS.IMG qemu/esp/EFI/EWOKOS/INITRAMFS.IMG
	@printf 'ewokos\n' > qemu/esp/EFI/EWOKOS/request
	# -cpu max: cortex-a72 lacks the 16KB translation granule EwokOS uses.
	qemu-system-aarch64 -M virt,gic-version=2 -cpu max -m 1024 \
		-nographic -monitor none -bios "$(QEMU_EFI_FIRMWARE)" \
		-drive if=none,file=fat:rw:$(abspath qemu/esp),format=raw,id=hd0 \
		-device virtio-blk-pci,drive=hd0 $(QEMU_EXTRA_ARGS)

QEMU_USB_EXTRA_ARGS = -device qemu-xhci,id=xhci -device usb-kbd,id=kbd,bus=xhci.0
qemu-usb-run: qemu
	@$(MAKE) --no-print-directory qemu-run QEMU_EXTRA_ARGS="$(QEMU_USB_EXTRA_ARGS)"
qemu-usb-test: qemu
	@mkdir -p qemu/esp/EFI/BOOT qemu/esp/EFI/EWOKOS
	cp qemu/BOOTAA64.EFI qemu/esp/EFI/BOOT/BOOTAA64.EFI
	cp qemu/KERNEL.BIN qemu/esp/EFI/EWOKOS/KERNEL.BIN
	cp qemu/INITRAMFS.IMG qemu/esp/EFI/EWOKOS/INITRAMFS.IMG
	@printf 'ewokos\n' > qemu/esp/EFI/EWOKOS/request
	@QEMU_EFI_FIRMWARE="$(QEMU_EFI_FIRMWARE)" python3 qemu_usb_test.py

# Same USB path but keyboard is a full-speed child behind an external hub,
# matching the M4 Apple USB2 Hub -> Keychron topology (hub/TT/route string).
qemu-usb-hub-test: qemu
	@mkdir -p qemu/esp/EFI/BOOT qemu/esp/EFI/EWOKOS
	cp qemu/BOOTAA64.EFI qemu/esp/EFI/BOOT/BOOTAA64.EFI
	cp qemu/KERNEL.BIN qemu/esp/EFI/EWOKOS/KERNEL.BIN
	cp qemu/INITRAMFS.IMG qemu/esp/EFI/EWOKOS/INITRAMFS.IMG
	@printf 'ewokos\n' > qemu/esp/EFI/EWOKOS/request
	@M4_USB_BEHIND_HUB=1 QEMU_EFI_FIRMWARE="$(QEMU_EFI_FIRMWARE)" python3 qemu_usb_test.py

QEMU_TEST_TIMEOUT ?= 10
qemu-test: qemu
	@(timeout $(QEMU_TEST_TIMEOUT) $(MAKE) --no-print-directory qemu-run > qemu/test.log 2>&1 || true)
	@grep -q "kernel: loading init \.\.\. \[ok\]" qemu/test.log && \
	 grep -q "sdfsd: mount published" qemu/test.log && \
	 grep -q "init: rootfs=self" qemu/test.log && \
	 echo "QEMU_TEST_PASS" || (echo "QEMU_TEST_FAIL"; tail -60 qemu/test.log; exit 1)

# Dispatcher fallback: no request marker -> hand off to real GRUB binary.
# Supply GRUB_EFI (e.g. extracted from a device ESP backup).
GRUB_EFI ?=
qemu-grub-fallback: qemu
	@if [ ! -f "$(GRUB_EFI)" ]; then \
		echo "ERROR: set GRUB_EFI=/path/to/grubaa64.efi"; exit 1; \
	fi
	@rm -rf qemu/esp_grub && mkdir -p qemu/esp_grub/EFI/BOOT
	cp qemu/BOOTAA64.EFI qemu/esp_grub/EFI/BOOT/BOOTAA64.EFI
	cp "$(GRUB_EFI)" qemu/esp_grub/EFI/BOOT/grubaa64.efi
	@printf "set timeout=5\nmenuentry 'am4-grub-fallback-sentinel' {\n\techo GRUB_FALLBACK_OK\n\tsleep 60\n}\n" > qemu/esp_grub/EFI/BOOT/grub.cfg
	@(timeout 12 qemu-system-aarch64 -M virt,gic-version=2 -cpu max -m 1024 \
		-nographic -monitor none -bios "$(QEMU_EFI_FIRMWARE)" \
		-drive if=none,file=fat:rw:$(abspath qemu/esp_grub),format=raw,id=hd0 \
		-device virtio-blk-pci,drive=hd0 > qemu/grub_fallback.log 2>&1 || true)
	@grep -q "no one-shot request -> starting GRUB" qemu/grub_fallback.log && \
	 grep -q "am4-grub-fallback-sentinel\|GRUB_FALLBACK_OK\|GNU GRUB" qemu/grub_fallback.log && \
	 echo "QEMU_GRUB_FALLBACK_PASS" || (echo "QEMU_GRUB_FALLBACK_FAIL"; tail -60 qemu/grub_fallback.log; exit 1)

# Malformed request markers must fall back to GRUB, never arm the watchdog.
qemu-guard-test: qemu
	@if [ ! -f "$(GRUB_EFI)" ]; then \
		echo "ERROR: set GRUB_EFI=/path/to/grubaa64.efi"; exit 1; \
	fi
	@rm -rf qemu/esp_guard && mkdir -p qemu/esp_guard/EFI/BOOT qemu/esp_guard/EFI/EWOKOS
	cp qemu/BOOTAA64.EFI qemu/esp_guard/EFI/BOOT/BOOTAA64.EFI
	cp "$(GRUB_EFI)" qemu/esp_guard/EFI/BOOT/grubaa64.efi
	@printf "set timeout=5\nmenuentry 'am4-grub-fallback-sentinel' {\n\techo GRUB_FALLBACK_OK\n\tsleep 60\n}\n" > qemu/esp_guard/EFI/BOOT/grub.cfg
	@for bad in "ewokos" "ewokos\nextra" "EWOKOS\n"; do \
		printf "$$bad" > qemu/esp_guard/EFI/EWOKOS/request; \
		(timeout 10 qemu-system-aarch64 -M virt,gic-version=2 -cpu max -m 1024 \
			-nographic -monitor none -bios "$(QEMU_EFI_FIRMWARE)" \
			-drive if=none,file=fat:rw:$(abspath qemu/esp_guard),format=raw,id=hd0 \
			-device virtio-blk-pci,drive=hd0 > qemu/guard.log 2>&1 || true); \
		grep -q "no one-shot request -> starting GRUB" qemu/guard.log && \
		! grep -q "one-shot request consumed" qemu/guard.log || \
			(echo "QEMU_GUARD_FAIL for $bad"; tail -40 qemu/guard.log; exit 1); \
	done
	@echo "QEMU_GUARD_TEST_PASS"

# QEMU virtio-net network-stack regression (use PROFILE=net).
qemu-net-run: qemu
	@mkdir -p qemu/esp/EFI/BOOT qemu/esp/EFI/EWOKOS
	cp qemu/BOOTAA64.EFI qemu/esp/EFI/BOOT/BOOTAA64.EFI
	cp qemu/KERNEL.BIN qemu/esp/EFI/EWOKOS/KERNEL.BIN
	cp qemu/INITRAMFS.IMG qemu/esp/EFI/EWOKOS/INITRAMFS.IMG
	@printf 'ewokos\n' > qemu/esp/EFI/EWOKOS/request
	qemu-system-aarch64 -M virt,gic-version=2 -cpu max -m 1024 \
		-nographic -monitor none -bios "$(QEMU_EFI_FIRMWARE)" \
		-drive if=none,file=fat:rw:$(abspath qemu/esp),format=raw,id=hd0 \
		-device virtio-blk-pci,drive=hd0 \
		-device virtio-net-pci,disable-legacy=on,netdev=n0 \
		-netdev user,id=n0

qemu-net-test: qemu
	@(timeout 20 $(MAKE) --no-print-directory PROFILE=net qemu-net-run > qemu/net.log 2>&1 || true)
	@grep -q "virtio-net: ready" qemu/net.log && \
	 grep -q "DHCP IP:" qemu/net.log && \
	 grep -q "DHCP GATEWAY:" qemu/net.log && \
	 echo "QEMU_NET_TEST_PASS" || (echo "QEMU_NET_TEST_FAIL"; tail -100 qemu/net.log; exit 1)

clean:
	rm -f *.o *.elf.fd BOOTAA64.EFI KERNEL.BIN $(INITRAMFS_IMAGE)
	rm -rf build/initramfs qemu

FORCE:
