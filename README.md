# Chiral OS 0.5

A small operating system with its own desktop, for two kinds of computers, built from the same code. With **Chiral Link**, those computers work together as one. No Linux inside, and no outside libraries. The borrowed part is the lettering: the free fonts [Inter](https://rsms.me/inter/) and [Spleen](https://github.com/fcambus/spleen).

![The Chiral OS desktop](docs/desktop.png)

Named after chirality: a molecule and its mirror image have the same parts, but no turning or sliding makes them match. The goal is one OS that runs on both sides of the mirror, PCs and Macs.

## Try it in a browser

`make web` builds `chiralos-web.html`: the same kernel, desktop, and apps as WebAssembly, in one file you open in a browser. Nothing to install. Files stay in that browser, and **Add a second computer** opens another one beside it and links the two. It needs `clang`, `lld`, and `npm i -g binaryen` to build.

What differs: the browser plays the part of the hardware, so there are no loadable drivers there, and pages can't use every key (Super and Alt+Tab usually belong to your own computer).

## Try Chiral Link on Windows

Save `chiralos-0.5.zip` to Downloads and paste this into PowerShell. It installs the QEMU emulator if you don't have it, then opens two Chiral computers joined by a virtual cable:

    $q="$env:ProgramFiles\qemu\qemu-system-x86_64.exe"; if(!(Test-Path $q)){winget install -e --id SoftwareFreedomConservancy.QEMU}; $d="$HOME\Downloads\chiralos-0.5"; if(!(Test-Path $d)){Expand-Archive "$d.zip" "$HOME\Downloads"}; if(!(Test-Path "$d\chiralos-pc2.img")){Copy-Item "$d\chiralos-pc.img" "$d\chiralos-pc2.img"}; $o="-m 128 -rtc base=localtime -device virtio-rng-pci -device virtio-net-pci,netdev=n,mac=52:54:00:00:00:0"; Start-Process $q "${o}1 -netdev socket,id=n,listen=127.0.0.1:7777 -drive `"format=raw,file=$d\chiralos-pc.img`""; Start-Sleep 2; Start-Process $q "${o}2 -netdev socket,id=n,connect=127.0.0.1:7777 -drive `"format=raw,file=$d\chiralos-pc2.img`""

1. In the first window: `link key`. It shows a secret code.
2. In the second window: type that same `link key XXXX-XXXX-XXXX-XXXX`.
3. In the first: `link name left`, then `link on`.
4. In the second: `link name right`, then `link on`.

They find each other in about a second. Link stays on after a restart until you say `link off`.

## The desktop

It works the way you expect: a taskbar with a start menu, your open windows, and the clock. Files and Trash are on the desktop. A short tour shows the rest.

- **Start menu** (click it, or press Super or Ctrl+Space): type to find apps, files, settings, and actions. It forgives typos, does math, and converts units like `5 km in miles`.
- **Windows:** drag one to an edge or corner to snap it. Rest on its full-size button for more layouts. Alt+Tab switches, F3 shows them all.
- **Three desktops:** Ctrl+Alt+arrow, or the little screens by the clock. Right-click a window's title to move it, keep it on top, or shrink it to a floating tile.
- **Taskbar:** rest on a button to see its window. Right-click it for recent files.
- **Copied before:** Super+V lists what you copied. Click the clock for a calendar.
- **Widgets:** right-click the desktop to add a clock, calendar, to-do list, or system meter.
- **Undo:** deleting and renaming can be undone with Ctrl+Z. Deleted files wait in the Trash.
- **Yours:** light or dark, five colors, and how much things move. Your open apps come back where you left them.

[Every planned desktop feature, and what is still missing](docs/DESKTOP.md)

QEMU grabs your mouse when you click in its window. Press **Ctrl+Alt+G** to get it back.

`desktop off` leaves only the text and frees the desktop's memory. `desktop on` brings it back.

## What Link does

| Type this | What happens |
|---|---|
| `link` | shows who is connected |
| `@right ls` | runs `ls` on the computer called right |
| `@all date` | runs it on every linked computer |
| `send notes.txt right` | gives it a file (add `!` to replace a different one) |
| `get notes.txt right` | takes a file from it |
| `copy TEXT`, `paste` | one clipboard for all of them (Ctrl+C and Ctrl+V in `edit`) |
| `primes 12000000` | splits the work across all of them; add `alone` to compare |
| `drivers get` | gets a missing driver from another computer |
| `hardware` | lists this computer's parts and their drivers |

## How Link stays safe

- **The code is a master key.** Anyone who has it can read, change, and delete files and run commands on your linked computers.
- Everything after the first hello is encrypted and sealed with standard methods: ChaCha20-Poly1305, HMAC-SHA256, PBKDF2.
- Recorded packets can't be replayed. Drivers are checked against fingerprints built into the kernel.
- **Not hidden:** that a computer is running Chiral, and how much it sends.
- **Not protected:** the disk isn't encrypted, so someone who takes it can get the key. Someone on your network could also flood Link to stop it working.
- **No outside expert has reviewed it.** Use it for learning, not for secrets.

## A PC and an ARM computer, on Arch Linux

    sudo pacman -S --needed base-devel nasm clang lld python qemu-desktop qemu-system-aarch64 aarch64-linux-gnu-gcc edk2-ovmf && make both

Then `make run` in one terminal and `make run ARCH=arm64` in another. The ARM one starts without its `random` driver. Link them, type `drivers get` on it, and it gets the driver from the PC. The tests also need `python-cryptography`. `make run UEFI=1` starts the PC version the way a modern PC does.

The ARM one opens in a window too. Add `TEXT=1` to run it inside the terminal instead.

## On a real computer

**Nobody has tried this yet.** `chiralos-pc.img` is made to start from a USB stick, on older PCs (BIOS) and modern ones (UEFI). It runs from the stick and installs nothing.

- Writing the image to a stick **erases that stick**. Use a tool that lets you pick it by name, such as balenaEtcher or Rufus, and check twice.
- On a modern PC, turn off Secure Boot first.
- There are no USB drivers yet, so a USB keyboard or mouse probably won't work. A laptop's own keyboard might.
- Files are kept in memory only, and Link won't work, because it has no driver for real network cards.
- Chiral writes only to a disk that already has its own header, so it should leave your computer's drive alone. It is still young: don't try it on a computer that holds the only copy of something.

## The four rules

1. **Load only what this computer needs.** Some drivers are separate files, loaded only if the hardware is there.
2. **Keep the core tiny.** `make APPS="edit calc"` builds without the desktop and the other apps.
3. **Nothing runs in the background** unless you turned it on or can see it. Link is off until `link on`.
4. **There are hard limits:** 320 KB for the kernel, 64 MB of memory, 3 seconds to start. The build or the tests fail if it goes over.

## Where things are

| Folder | What's in it |
|---|---|
| `kernel/` | the shared core. `link.c` is Chiral Link, and starts with how it works |
| `drivers/` | drivers both kinds of computer share. `loadable/` holds the separate ones |
| `apps/` | optional small programs |
| `desktop/` | the desktop: drawing, motion, windows, and its apps |
| `arch/` | **the mirror line** (`arch.h`), and the code for each kind of computer. `x86_64/uefi/` starts modern PCs, and `web/` runs in a browser |
| `tests/` | `make test` runs everything, including attacks on Link |

To add a command, create `apps/hello.c` and add `hello` to `APPS` in the Makefile:

    #include "../kernel/kernel.h"
    static void hello(char *a) { kprintf("Hello, %s!\n", *a ? a : "world"); }
    COMMAND(hello, "hello NAME", "say hello", hello);

`make clean` deletes the build **and the files you saved inside the OS**. A plain `make` keeps them.

## Limits right now

- **Tested only in QEMU.** The network driver is for emulated network cards, so Link does not work between real computers yet.
- The ARM version runs on QEMU's `virt` computer, not on a Mac.
- Link works on one cable or local network, not across the internet. Up to 8 other computers.
- Files are up to 32 KB, 64 of them, with no folders. **Files saved in version 0.2 don't carry over.**
- No sound or USB. One CPU core. 3D graphics are far away.
- Programs are part of the kernel, so a bug in one can crash everything.

## Roadmap

1. ~~Run on ARM~~, ~~loadable drivers~~, ~~Chiral Link~~, ~~UEFI and graphics~~
2. A first test on a real computer
3. USB, NVMe, and a real wired network card, so everything works there
4. Programs that can crash without taking the OS down
5. Apple silicon Macs, building on what the Asahi Linux project has documented
