CROSS   =
CFLAGS += -mno-red-zone -fcf-protection=none
OBJ    += $(OUT)/entry.o
OS      = chiralos-pc.img
CABLE  ?= listen
# make run UEFI=1 starts it the way a modern PC does.
FIRMWARE = $(firstword $(wildcard /usr/share/edk2/x64/OVMF_CODE.4m.fd /usr/share/OVMF/OVMF_CODE_4M.fd))
RUN     = qemu-system-x86_64 -m 128 -drive format=raw,file=$(OS) -rtc base=localtime -device virtio-rng-pci \
          -netdev socket,id=cable,$(CABLE)=127.0.0.1:7777 -device virtio-net-pci,netdev=cable,mac=52:54:00:00:00:01 \
          $(if $(UEFI),-drive if=pflash$(comma)format=raw$(comma)readonly=on$(comma)file=$(FIRMWARE) -drive if=pflash$(comma)format=raw$(comma)file=$(OUT)/firmware-settings.fd)
comma   = ,

ifdef UEFI
run debug: $(OUT)/firmware-settings.fd
endif
$(OUT)/firmware-settings.fd: | $(OUT)
	@cp $(subst CODE,VARS,$(FIRMWARE)) $@

$(OUT)/entry.o: arch/x86_64/entry.asm | $(OUT)
	nasm -f elf64 $< -o $@
$(OUT)/boot.bin: arch/x86_64/boot.asm $(OUT)/kernel.bin
	nasm -f bin -DKERNEL_SECTORS=$$(( ($$(stat -c %s $(OUT)/kernel.bin) + 511) / 512 )) $< -o $@

# The same kernel again, inside a program that modern PCs start by themselves.
FORCE_FALLBACK ?= 0
$(OUT)/BOOTX64.EFI: arch/x86_64/uefi/uefi.c arch/x86_64/boot.h $(OUT)/kernel.bin
	@echo "  $<"
	@clang --target=x86_64-unknown-windows -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-deprecated-non-prototype -Wno-strict-prototypes \
	   -ffreestanding -fshort-wchar -mno-red-zone -mgeneral-regs-only -fno-stack-protector -DFORCE_FALLBACK=$(FORCE_FALLBACK) \
	   -DKERNEL_FILE='"$(OUT)/kernel.bin"' -DKERNEL_MEMORY=$$(( 0x$$(nm $(OUT)/kernel.elf | sed -n 's/ . __kernel_end$$//p') - 0x100000 ))ULL \
	   -nostdlib -fuse-ld=lld -Wl,-entry:efi_main -Wl,-subsystem:efi_application -o $@ $<

# One image that starts on both kinds of PC. An existing one keeps its files.
$(OS): $(OUT)/boot.bin $(OUT)/kernel.bin $(OUT)/BOOTX64.EFI $(DRV) $(wildcard build/*/*.drv) tools/mkfs.py
	@python3 tools/mkfs.py $@ --boot $(OUT)/boot.bin --kernel $(OUT)/kernel.bin --efi $(OUT)/BOOTX64.EFI \
	   $(DRV) $(filter-out $(DRV),$(wildcard build/*/*.drv))
	@touch $@
