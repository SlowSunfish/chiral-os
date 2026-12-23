# make             build for PCs (chiralos-pc.img)
# make ARCH=arm64  build for ARM (chiralos-arm.elf)
# make run         build and start it in QEMU (add ARCH=arm64 for ARM)
# make both        build for both
# make test        build both, start both, and check everything (needs python3)
# make clean       delete the build, INCLUDING files you saved inside the OS
#
# Leave an app out by removing it from APPS. Nothing else has to change.
ARCH ?= x86_64
APPS ?= calc desktop edit primes snake spin
# Drivers that are separate files, loaded only on computers that need them.
LOADABLE ?= random
DRIVERS  = hardware loader net virtio virtio_input

# THE LIMIT. The build stops if the kernel and apps grow past this. The limits
# for memory and startup time are at the top of tests/test.py.
MAX_KERNEL_KB = 448

OUT    = build/$(ARCH)
CC     = $(CROSS)gcc
CFLAGS = -std=gnu11 -Os -g -Wall -Wextra -Werror -ffreestanding -fno-pic -fno-pie -mgeneral-regs-only \
         -fno-stack-protector -fno-asynchronous-unwind-tables -fno-omit-frame-pointer -fno-strict-aliasing \
         -fno-tree-loop-distribute-patterns
SRC    = $(wildcard kernel/*.c) $(DRIVERS:%=drivers/%.c) $(wildcard arch/$(ARCH)/*.c) $(patsubst %,apps/%.c,$(filter-out desktop,$(APPS))) \
         $(if $(filter desktop,$(APPS)),$(wildcard desktop/*.c) $(wildcard net/*.c))
OBJ    = $(patsubst %.c,$(OUT)/%.o,$(notdir $(SRC)))
vpath %.c kernel arch/$(ARCH) apps drivers desktop net

DRV    = $(LOADABLE:%=$(OUT)/%-$(ARCH).drv)

all: os
include arch/$(ARCH)/arch.mk
os: $(OS)

$(OUT):
	mkdir -p $@
$(OUT)/%.o: %.c $(wildcard kernel/*.h) $(wildcard drivers/*.h) $(wildcard desktop/*.h) $(wildcard net/*.h) arch/arch.h $(wildcard arch/$(ARCH)/*.h) | $(OUT)
	@echo "  $<"
	@$(CC) $(CFLAGS) $(if $(filter %/ui_draw.o %/gfx.o,$@),-O2) -c $< -o $@
# A loadable driver is a flat file that works at any address (drivers/loader.c).
$(OUT)/%-$(ARCH).drv: drivers/loadable/%.c drivers/driver.ld $(wildcard kernel/*.h) $(wildcard drivers/*.h) arch/arch.h | $(OUT)
	@echo "  $<"
	@$(CC) $(filter-out -fno-pic -fno-pie,$(CFLAGS)) -fPIC -fvisibility=hidden -c $< -o $(OUT)/drv-$*.o
	@$(CROSS)ld -pie --no-dynamic-linker --no-undefined -z norelro -z max-page-size=4096 --no-warn-rwx-segments -T drivers/driver.ld -o $(OUT)/drv-$*.elf $(OUT)/drv-$*.o
	@$(CROSS)objcopy -O binary $(OUT)/drv-$*.elf $@
# The kernel carries the fingerprint of every driver it will agree to load.
$(OUT)/trusted.h: $(DRV)
	@for d in $(DRV); do echo "{ \"$$(basename $$d)\", { $$(sha256sum $$d | cut -c1-64 | sed 's/../0x&,/g') } },"; done > $@
$(OUT)/loader.o: $(OUT)/trusted.h
$(OUT)/loader.o: CFLAGS += -I$(OUT)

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
	@$(MAKE) --no-print-directory both
	python3 tests/host_test.py
	python3 tests/secure_test.py
	python3 tests/test.py
	python3 tests/net_test.py
	python3 tests/browser_test.py
	python3 tests/program_test.py
	python3 tests/js_test.py
	python3 tests/link_test.py
web:                    # chiralos-web.html: runs in a browser. Needs clang, lld, and npm i -g binaryen
	sh arch/web/build.sh
both:                   # ARM first, so that the PC's disk can carry ARM drivers too
	@$(MAKE) --no-print-directory ARCH=arm64
	@$(MAKE) --no-print-directory ARCH=x86_64
clean:
	rm -rf build chiralos-web.html chiralos-pc.img chiralos-arm.elf chiralos-arm-disk.img
FORCE:
# (web is the same code; see arch/web/web.c)
.PHONY: all os web both run debug test clean FORCE
