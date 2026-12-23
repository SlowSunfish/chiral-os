CROSS   =
CFLAGS += -mno-red-zone -fcf-protection=none
OBJ    += $(OUT)/entry.o
OS      = chiralos-pc.img
RUN     = qemu-system-x86_64 -m 128 -drive format=raw,file=$(OS) -rtc base=localtime

$(OUT)/entry.o: arch/x86_64/entry.asm | $(OUT)
	nasm -f elf64 $< -o $@
$(OUT)/boot.bin: arch/x86_64/boot.asm $(OUT)/kernel.bin
	nasm -f bin -DKERNEL_SECTORS=$$(( ($$(stat -c %s $(OUT)/kernel.bin) + 511) / 512 )) $< -o $@

# A new image gets an empty file system (see kernel/fs.c). An existing one keeps
# its files, and only the bootloader and the kernel are replaced.
$(OS): $(OUT)/boot.bin $(OUT)/kernel.bin
	@test -f $@ || { truncate -s 4M $@ && printf OSFILES1 | dd of=$@ bs=512 seek=2048 conv=notrunc status=none; }
	@dd if=$(OUT)/boot.bin of=$@ conv=notrunc status=none
	@dd if=$(OUT)/kernel.bin of=$@ bs=512 seek=5 conv=notrunc status=none
	@touch $@
