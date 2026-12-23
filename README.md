# Chiral OS 0.2

A small operating system for two kinds of computers, built from the same code. No Linux inside, and no outside libraries.

Named after chirality: a molecule and its mirror image have the same parts, but no turning or sliding makes them match. The goal is one OS that runs on both sides of the mirror, PCs and Macs.

## Run it

**PC version on Windows (PowerShell),** with `chiralos.zip` in Downloads. Installs the QEMU emulator if you don't have it, and keeps the files you saved inside the OS:

    $q="$env:ProgramFiles\qemu\qemu-system-x86_64.exe"; if(!(Test-Path $q)){winget install -e --id SoftwareFreedomConservancy.QEMU}; $d="$HOME\Downloads"; if(!(Test-Path "$d\chiralos\chiralos-pc.img")){Expand-Archive "$d\chiralos.zip" $d -Force}; & $q -m 128 -drive "format=raw,file=$d\chiralos\chiralos-pc.img" -rtc base=localtime

**ARM version on Arch Linux,** from this folder. It runs inside the terminal; type `shutdown` to leave:

    sudo pacman -S --needed base-devel nasm python qemu-desktop qemu-system-aarch64 aarch64-linux-gnu-gcc && make run ARCH=arm64

On Arch, `make run` starts the PC version.

## The four rules

1. **Load only what this computer needs.** Each version contains only its own hardware code.
2. **Keep the core tiny.** Apps are optional: `make APPS="edit calc"` builds without snake and spin.
3. **Nothing runs in the background** unless you can see it. The status bar is the only one, and `bar off` stops it. The ARM version also has a small task that draws the terminal.
4. **There is a hard limit.** `make` fails if the kernel passes 128 KB. `make test` fails if Chiral uses over 64 MB of memory or takes over 3 seconds to start.

## Where things are

| Folder | What's in it |
|---|---|
| `kernel/` | the shared core: screen, memory, tasks, files, shell |
| `apps/` | optional programs, also shared |
| `arch/arch.h` | **the mirror line:** the list of things each kind of computer must provide |
| `arch/x86_64/` | PC hardware |
| `arch/arm64/` | ARM hardware |
| `tests/` | runs the same checks on both |

Start with `kernel/main.c`, then `arch/arch.h`. Then compare `arch/x86_64/cpu.c` with `arch/arm64/cpu.c`: the same jobs on entirely different hardware.

## Your first change

Create `apps/hello.c`:

    #include "../kernel/kernel.h"
    static void hello(char *a) { kprintf("Hello, %s!\n", *a ? a : "world"); }
    COMMAND(hello, "hello NAME", "say hello", hello);

Add `hello` to `APPS` in the Makefile and run `make run`. The command now works on both kinds of computer.

`make clean` deletes the build **and the files you saved inside the OS**. A plain `make` keeps them.

## Limits right now

- Tested only in QEMU. The ARM version runs on QEMU's `virt` computer, **not on a Mac**.
- The ARM version has no disk driver yet, so its files are gone after a restart.
- Text only: no graphics, mouse, sound, USB, or network.
- Programs are part of the kernel, so a bug in one can crash everything.
- One CPU core. 64 files of up to 4 KB, with no folders.

## Roadmap

1. ~~Split shared code from hardware code~~ and ~~run on ARM~~
2. Virtio disk and network drivers, which work on both versions in QEMU
3. **Chiral Link:** a PC and an ARM computer sharing files and jobs
4. UEFI startup and graphics
5. USB, NVMe, and the other standard drivers, for real computers
6. Apple silicon Macs, building on what the Asahi Linux project has documented
