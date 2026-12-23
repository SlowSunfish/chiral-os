CROSS   = aarch64-linux-gnu-
CFLAGS += -mstrict-align -mcpu=cortex-a53 -mno-outline-atomics
OBJ    += $(OUT)/entry.o
OS      = chiralos-arm.elf
RUN     = qemu-system-aarch64 -M virt,gic-version=2 -cpu cortex-a72 -m 128 -kernel $(OS) -rtc base=localtime -nographic

$(OUT)/entry.o: arch/arm64/entry.S | $(OUT)
	$(CC) -c $< -o $@
$(OS): $(OUT)/kernel.elf $(OUT)/kernel.bin
	$(CROSS)objcopy --strip-debug $< $@
