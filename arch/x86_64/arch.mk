CROSS   =
CFLAGS += -mno-red-zone -fcf-protection=none
OBJ    += $(OUT)/entry.o
OS      = chiralos-pc.img
CABLE  ?= listen
RUN     = qemu-system-x86_64 -m 128 -drive format=raw,file=$(OS) -rtc base=localtime -device virtio-rng-pci \
          -netdev socket,id=cable,$(CABLE)=127.0.0.1:7777 -device virtio-net-pci,netdev=cable,mac=52:54:00:00:00:01

$(OUT)/entry.o: arch/x86_64/entry.asm | $(OUT)
	nasm -f elf64 $< -o $@
$(OUT)/boot.bin: arch/x86_64/boot.asm $(OUT)/kernel.bin
	nasm -f bin -DKERNEL_SECTORS=$$(( ($$(stat -c %s $(OUT)/kernel.bin) + 511) / 512 )) $< -o $@

# A new image gets an empty file system (see kernel/fs.c). An existing one keeps
# its files: only the bootloader, the kernel and the .drv files are replaced.
$(OS): $(OUT)/boot.bin $(OUT)/kernel.bin $(DRV) $(wildcard build/*/*.drv) tools/mkfs.py
	@python3 tools/mkfs.py $@ $(DRV) $(filter-out $(DRV),$(wildcard build/*/*.drv))
	@dd if=$(OUT)/boot.bin of=$@ conv=notrunc status=none
	@dd if=$(OUT)/kernel.bin of=$@ bs=512 seek=5 conv=notrunc status=none
	@touch $@
