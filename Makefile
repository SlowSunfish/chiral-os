# make             build for PCs (chiralos-pc.img)
# make ARCH=arm64  build for ARM (chiralos-arm.elf)
# make run         build and start it in QEMU (add ARCH=arm64 for ARM)
# make test        build both, start both, and check everything (needs python3)
# make clean       delete the build, INCLUDING files you saved inside the OS
#
# Leave an app out by removing it from APPS. Nothing else has to change.
ARCH ?= x86_64
APPS ?= calc edit snake spin

# THE LIMIT. The build stops if the kernel and apps grow past this. The limits
# for memory and startup time are at the top of tests/test.py.
MAX_KERNEL_KB = 128

OUT    = build/$(ARCH)
CC     = $(CROSS)gcc
CFLAGS = -std=gnu11 -Os -g -Wall -Wextra -Werror -ffreestanding -fno-pic -fno-pie -mgeneral-regs-only \
         -fno-stack-protector -fno-asynchronous-unwind-tables -fno-omit-frame-pointer -fno-strict-aliasing \
         -fno-tree-loop-distribute-patterns
SRC    = $(wildcard kernel/*.c) $(wildcard arch/$(ARCH)/*.c) $(APPS:%=apps/%.c)
OBJ    = $(patsubst %.c,$(OUT)/%.o,$(notdir $(SRC)))
vpath %.c kernel arch/$(ARCH) apps

all: os
include arch/$(ARCH)/arch.mk
os: $(OS)

$(OUT):
	mkdir -p $@
$(OUT)/%.o: %.c kernel/kernel.h arch/arch.h $(wildcard arch/$(ARCH)/*.h) | $(OUT)
	@echo "  $<"
	@$(CC) $(CFLAGS) -c $< -o $@
# Relink when the list of apps changes, too.
$(OUT)/apps.txt: FORCE | $(OUT)
	@echo "$(APPS)" | cmp -s - $@ || echo "$(APPS)" > $@
$(OUT)/kernel.elf: $(OBJ) $(OUT)/apps.txt arch/$(ARCH)/linker.ld
	@$(CROSS)ld -nostdlib -z max-page-size=4096 --no-warn-rwx-segments -T arch/$(ARCH)/linker.ld -o $@ $(OBJ)
$(OUT)/kernel.bin: $(OUT)/kernel.elf
	@$(CROSS)objcopy -O binary $< $@
	@size=$$(stat -c %s $@); echo "$(ARCH) kernel: $$((size / 1024)) KB (limit $(MAX_KERNEL_KB) KB)"; \
	 test $$size -le $$(($(MAX_KERNEL_KB) * 1024)) || { echo "TOO HEAVY. Make something smaller, or leave an app out."; rm $@; exit 1; }

run: os
	$(RUN)
debug: os
	@echo "In another terminal: gdb $(OUT)/kernel.elf -ex 'target remote :1234' -ex 'break kmain' -ex c"
	$(RUN) -s -S
test:
	@$(MAKE) --no-print-directory ARCH=x86_64
	@$(MAKE) --no-print-directory ARCH=arm64
	python3 tests/test.py
clean:
	rm -rf build chiralos-pc.img chiralos-arm.elf
FORCE:
.PHONY: all os run debug test clean FORCE
