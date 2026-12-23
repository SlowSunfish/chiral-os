CROSS   = aarch64-linux-gnu-
CFLAGS += -mstrict-align -mcpu=cortex-a53 -mno-outline-atomics
OBJ    += $(OUT)/entry.o
OS      = chiralos-arm.elf
DRIVERS += virtio_disk
CABLE  ?= connect
# make run ARCH=arm64 TEXT=1 runs it in the terminal instead of a window.
DISK    = chiralos-arm-disk.img
RUN     = qemu-system-aarch64 -M virt,gic-version=2 -cpu cortex-a72 -m 128 -kernel $(OS) -rtc base=localtime \
          $(if $(TEXT),-nographic,-serial mon:stdio -device ramfb -device virtio-keyboard-device -device virtio-tablet-device) \
          -drive if=none,id=disk,format=raw,file=$(DISK) -device virtio-blk-device,drive=disk -device virtio-rng-device \
          -netdev socket,id=cable,$(CABLE)=127.0.0.1:7777 -device virtio-net-device,netdev=cable,mac=52:54:00:00:00:02

$(OUT)/entry.o: arch/arm64/entry.S | $(OUT)
	$(CC) -c $< -o $@
os: $(DISK)
$(DISK): tools/mkfs.py
	@python3 tools/mkfs.py $@
$(OS): $(OUT)/kernel.elf $(OUT)/kernel.bin
	$(CROSS)objcopy --strip-debug $< $@
