<div align="center">

<img src="assets/icon.png" width="112" alt="Logo">

# W810i

**A Sony Ericsson W810i from 2006, running its original firmware on your computer.**

Not a simulator and not a set of pictures: the real R4EA031 firmware boots, draws its own menus,<br>
plays music and video, runs Java games and saves its settings.

C · QEMU · Meson · Windows and Linux

<br>

<img src="docs/images/menu.png" width="180" alt="Main menu">
<img src="docs/images/walkman.png" width="180" alt="Walkman player">
<img src="docs/images/video.png" width="180" alt="Built-in demo video playing">
<img src="docs/images/files.png" width="180" alt="File manager">
<img src="docs/images/settings.png" width="180" alt="Sound settings">
<img src="docs/images/standby.png" width="180" alt="Standby screen">
<img src="docs/images/shortcuts.png" width="180" alt="Activity menu with shortcuts">
<img src="docs/images/game.png" width="180" alt="Java game running">

[What works](#what-works) · [How it works](#how-it-works) · [The road here](#the-road-here) · [Build](#build) · [Run](#run)

</div>

## What works

| | |
| --- | --- |
| **Phone** | Start-up menu, setup wizard, standby screen, main menu, settings, file manager, Java games |
| **Sound** | Walkman, ringtones, MP3, AAC from 16 to 48 kHz, AMR voice recordings |
| **Video** | Built-in and your own clips, silent or with AAC or AMR sound |
| **FM radio** | Search and volume; the stations are internet streams placed on FM frequencies |
| **Memory card** | Memory Stick PRO, 16 MB to 2 GB |
| **USB file transfer** | The phone's own firmware serves both disks, phone memory and card; they open as folders on your computer |
| **Controls** | Click the keys on the phone, click items on its screen, or use the keyboard |
| **Saving** | Phone memory is written when you close the window or shut the phone down |

Not there yet:

- **No network.** The phone runs without a SIM card, so there are no calls, messages or internet.
- **USB is always plugged in**, so the phone asks for the USB mode at every start. Choose *Phone mode*.

## How it works

```mermaid
flowchart LR
    F["Firmware files"] --> B["w810fw<br>builds a 64 MB flash image"]
    B --> Q
    subgraph Q["QEMU with a DB2010 machine"]
        A["ARM CPU<br>runs the original code"] <--> H["Phone hardware in C<br>flash, display, keys, clock,<br>power, DSP, memory card"]
    end
    Q -- "screen, sound" --> W["w810phone<br>window"]
    W -- "keys" --> Q
```

1. **The firmware is the original machine code.** `w810fw` unpacks the Sony Ericsson files into the
   same 64 MB flash layout the phone had. The only changes are two small patches that let it start
   without a SIM card.
2. **QEMU plays the hardware.** The code runs on an emulated ARM processor and talks to registers.
   Every chip it expects has to answer the way the real one would, or the boot stops.
3. **The sound processor is replaced.** The W810 decodes audio on a separate DSP whose code is not
   run here. The emulator understands the commands sent to it and decodes the music itself.
   Video frames are decoded by the firmware.
   The FM tuner is a small chip on the I²C bus. The emulator answers for it and plays the stream
   that belongs to the tuned frequency.
4. **The window is a thin shell.** It shows the frames inside a photo of the phone, plays the sound
   and sends key presses. It is written in C on top of [lh](https://github.com/darwin128k/lh).

**Clicking the screen.** The W810 never had a touchscreen. When you click a list item, the program
finds the highlight bar in the picture, moves it with the arrow keys one row at a time, checks where
it landed after each step and then presses Select. The icons of the main menu open with the number keys.
The radio has no list, so it gets its own map: hold ‹ or › to tune, click the digits to search, click or drag
the scale to go to a frequency. The program watches the tuner and stops at the station next to your click.

When the firmware asks for something the model does not know, it stops and names the reason instead
of guessing. That is how most of the hardware was worked out: one stop at a time.

## The road here

The starting point was [qemu-db2010](https://github.com/danylokos/qemu-db2010), a model of the same
chip platform made for a sibling phone, the W800. Getting from there to a working W810 took these steps:

| Obstacle | What it turned out to be |
| --- | --- |
| File system "not in flash" | The model described a 32 MB chip, the W810 has 64 MB. The driver believed the chip's own table |
| Boot stopped at 16.8 s | One unknown register in the clock block |
| Radio start-up waited forever | A second DSP had to report that it was loaded. Its start protocol was recovered from the firmware |
| Crash without a SIM card | The well-known no-SIM patch left two pointers uninitialised; a second small patch clears them |
| Ran at 0.15–0.4 of real speed | One flash command put the whole chip into slow mode, and screen transfers woke the model every 64 ns |
| Walkman stopped the phone | The DSP playback command was known only from four samples. Now it is parsed field by field |
| No memory card | The controller was rebuilt from the firmware's own driver |
| No USB disks | The controller turned out to be the one in TI OMAP; the model connects it to Linux as a real USB device |
| Music stuttered | Each sound packet was timed from a late wake-up, so the delays added up |
| Video stopped the phone | Video sets up sound a little differently, and one filter length was read as 32 bits instead of 16 |
| Radio froze the phone for seconds when leaving a station | The download inherited blocked signals from QEMU and ignored the request to stop. Stations that are only passed no longer start one either |
| Radio found a station and ignored it | The firmware flips the interrupt line to catch both edges and reports every other one, so the release of the line matters too |
| Java games lagged behind the keys | Screen transfers were almost instant, so a game drew about 200 frames a second and the PC fell further and further behind |

Some answers are still assumptions rather than measurements of a real phone, such as the replies of
the security block and the exact processor speed.

## Build

You need your own firmware files. They are not included: put the three files listed in
[firmware/README.md](firmware/README.md) into `firmware/`.

The project needs Meson 1.3+, CMake, Ninja and gcc. The emulator runs on Linux; on Windows it is built
and started inside WSL (Ubuntu-24.04, user root), while the window is a normal Windows program.
To build the emulator, install these packages on Linux or in WSL:

```sh
apt install git build-essential cmake ninja-build python3 python3-venv pkg-config flex bison libglib2.0-dev zlib1g-dev libopencore-amrnb-dev curl
```

Python is needed only by QEMU's own build system.

```sh
git clone --recurse-submodules https://github.com/darwin128k/w810i.git
cd w810i
meson setup build
meson compile -C build          # the window (w810phone) and the phone builder (w810fw)
meson compile -C build qemu     # the emulator
meson compile -C build phone    # a phone named "desk" that starts without a SIM card
meson test -C build phone       # checks, no emulator needed
```

Another work folder or WSL distribution: `meson setup build -Dwork=/path -Ddistro=Name`.

### DB2010 ROM model

The default is self-contained; no Boot ROM dump is needed. Native-ROM comparisons
confirmed that KGEN and SHA Init set only the 28-byte header of their 92-byte
context, leaving the pending buffer unchanged. Sub-block Update appends bytes
and updates the 64-bit bit count without zeroing the unused buffer. Both Init
entries also reproduce the observed register and condition flag effects.
Full-block processing and Final access a hardware peripheral and still use
the previous synthetic SHA-1 approximation; its correctness is not established
against the physical chip.

The QEMU patch includes independent regression tests, runnable from the QEMU
build directory via `ninja tests/unit/test-db2010-kgen` and
`tests/unit/test-db2010-kgen`.

### Optional native Boot ROM (experimental)

If you have the independently obtained 16 KiB DB2010 Boot ROM, keep it outside
the repository and pass its absolute path inside
Linux/WSL, e.g. `build/w810phone desk --bootrom /home/me/bootrom2010.raw`. The tested dump is
identified by SHA-256 `0e7576685c4e08e3d0904b67f2ceec32c7fa5acc191f417ba40fd317bdf39b7b`.
The launcher rejects other dumps rather than silently using a guessed ROM. This maps the ROM as
read-only at `0xffff0000` and removes the synthetic KGEN API hooks for that run. It does **not** make
the hardware security engine accurate: its MMIO model is still an assumption. Do not use this mode
with an important existing phone save until you have tested a separate phone. No ROM is distributed.

## Run

```sh
build/w810phone
```

At the first start choose *Start phone*, then *Phone mode* and a language.

| Input | Action |
| --- | --- |
| Left button | Press a key, a menu item or a label on the screen; drag the body to move the window |
| Wheel | Scroll up and down; tune the radio |
| Right button | Program menu: save, files on the phone and card, play/pause, power, always on top, minimize, close |
| Arrows, Enter | Navigation key |
| F1, F2 | Left and right selection keys |
| Esc, Backspace | Back, C |
| 0–9 `*` `#` | Keypad |
| W, A, P | Walkman, activity menu, play/pause |
| `+` `−`, End | Volume, power |

On Windows the numeric keypad types digits when NumLock is on. The program's own menu and messages
follow the language chosen in the phone (English, German, French, Turkish, Russian; English for the others). On Linux the window needs X11 or XWayland, and the sound needs ALSA (with PulseAudio
or PipeWire install `libasound2-plugins`).

<details>
<summary><b>Command line options</b></summary>

| Option | Meaning |
| --- | --- |
| `NAME` | Which phone to start, `desk` by default |
| `--scale N` | Size of a screen pixel, 1–4; chosen by the monitor if omitted |
| `--shift 2..6` | Phone processor speed, 3 by default; lower is faster |
| `--card MB` | Size of a new memory card, 16–2048, 512 by default; `0` for no card |
| `--mute` | No sound |
| `--bootrom FILE` | Experimental original DB2010 Boot ROM (16 KiB, absolute Linux/WSL path) |
| `--work DIR` | Work folder (or the `W810_WORK` variable), also for `w810fw` |
| `--distro`, `--qemu`, `--log` | WSL distribution, emulator program name, emulator log |
| `--do "STEPS"` | Test script: `wait:ms tap:key click:key touch:x,y menu:number shot:file stats` |

</details>

<details>
<summary><b>Phones and patches</b></summary>

```sh
build/w810fw list                      # phones and their patches
build/w810fw new test desk             # copy of the phone desk
build/w810fw add test my.vkp           # install a patch
build/w810fw remove test my.vkp        # remove it
build/w810fw flash test -              # back to factory memory
```

The phone is rebuilt from the firmware at every change, so a removed patch leaves no trace.
`w810fw help` shows all commands.

</details>

<details>
<summary><b>Files, saves and the memory card</b></summary>

Everything lives in the work folder, `/root/w810/work` by default (inside WSL on Windows):
`firmware/` holds built phones, `saves/` phone memory, `cards/` memory cards.

Phone memory is saved when the window closes or the phone is shut down with its own power key, unless you choose *Close
without saving*. The card is written at once. The previous save stays in `saves/NAME.old.bin`.
To bring it back while the phone is closed:

```sh
build/w810fw flash desk /root/w810/work/saves/desk.old.bin
```

To copy files, choose *File transfer* in the phone's USB menu or *Files on the phone and card* in the program
menu. The phone restarts in its file transfer mode, like the real one, and a folder with both disks opens:
`Phone memory` and `Memory Stick`. On the card, music goes to `MP3` and clips to `MSSEMC/Media files/video`; the
phone memory has its own `audio`, `image` and `video`. Then click the phone's screen: the files are written, the
virtual cable is pulled out and the phone starts again. Copying runs at about 400 KB/s, as with the phone itself.
This needs the `vhci-hcd` and `usb-storage` modules of Linux, which WSL has, and on Linux it needs root.

Clips of 176×144 with H.263 or MPEG-4 video and AAC sound have been tested:

```sh
ffmpeg -i input.mp4 -vf scale=176:144 -r 15 -c:v mpeg4 -b:v 150k -c:a aac -ar 44100 -b:a 64k clip.mp4
```

</details>

<details>
<summary><b>Radio stations</b></summary>

The list is `radio.txt` in the work folder, one station per line: `frequency | name | address`.
The address is an MP3 stream or an MP3 file. The file is read again each time the radio is switched on.
The first list comes from [profiles/radio.txt](profiles/radio.txt). Listening needs an internet connection.

</details>

<details>
<summary><b>Source layout</b></summary>

```
src/main.c       window, mouse, keyboard, menu
src/w810fw.c     phone builder
src/w810i/       emulator.c        starting QEMU, frames, sound, saving
                 firmware.c mbn.c  building a phone from firmware, patches
                 touch.c           clicks on the phone's screen
                 keys.c keyboard.c phone keys, computer keys
                 canvas.c text.c   drawing
                 disks.c           phone memory and card as folders
                 host.c proc.c     WSL commands, child processes
                 message.c         texts in the languages of the phone
                 json.c            shortcuts for the JSON of lh
qemu/            changes to QEMU in one patch
profiles/        W810 hardware description for the emulator, radio stations
patches/         firmware patches (.vkp)
assets/ res/     phone body, font, icons
scripts/         QEMU build
subprojects/     lh (git submodule)
test/            checks
```

</details>

## Credits

- [qemu-db2010](https://github.com/danylokos/qemu-db2010) by danylokos, the machine this work grew from
- Phone photo by Rich Niewiroski Jr., [CC BY 2.5](https://creativecommons.org/licenses/by/2.5), edited
- The no-SIM patch by IronMaster
- Thanks to Vadim Yanitskiy for providing the DB2010 Boot ROM dump used to validate the emulator model. The dump is not distributed with this project.

Details and terms are in [licenses/README.md](licenses/README.md).

Sony Ericsson and Walkman are trademarks of their owners. This is an independent
project, not connected with them, and it contains no firmware.

## CNOR native-MMU model (separate experiment)

The optional `cnor` build profile applies `qemu/db2010-cnor.patch` **after**
the existing W810i patch. It creates a separate QEMU program and source
directory. The default firmware build and prepared-state format still use
the original fixed section-table checks, without the overlay.

```sh
W810_QEMU_PROFILE=cnor W810_WORK="$PWD/cnor-model" \
    W810_QEMU_SRC="$PWD/qemu-cnor" bash scripts/build-qemu.sh
bash scripts/check-cnor-mmu.sh "$PWD/cnor-model/qemu-cnor"
```

This branch pins the independently developed CNOR kernel as a Git submodule
under `subprojects/cnor`. Clone only that submodule to build the new system;
the LH submodule and the original firmware launcher are not needed for this
experiment.

```sh
git clone --branch cnor --no-recurse-submodules https://github.com/darwin128k/w810i.git
cd w810i
git submodule update --init subprojects/cnor
W810_QEMU_PROFILE=cnor W810_WORK="$PWD/cnor-model" \
    W810_QEMU_SRC="$PWD/qemu-cnor" bash scripts/build-qemu.sh
cmake -S subprojects/cnor -B build-cnor \
    -DCMAKE_TOOLCHAIN_FILE="$PWD/subprojects/cnor/cmake/toolchains/arm926.cmake" \
    -DCNOR_BUILD_ARM_DB2010=ON -DBUILD_TESTING=OFF \
    -DCNOR_DB2010_QEMU_EXECUTABLE="$PWD/cnor-model/qemu-cnor"
cmake --build build-cnor --target cnor_db2010_smoke
```

The Git link records the tested kernel revision, rather than automatically
following its main branch. Update it explicitly when validating a new kernel.

The overlay enables native ARM926 page-table walks only when a firmware-free
prepared state explicitly selects `"mmu_profile": "native-arm926"`,
`research-guards=off`, and exactly one writable 16 MiB external RAM region
at 0x4c000000. The first-level TTBR must be 16 KiB aligned within that RAM.
The ordinary firmware section-table generator/checks remain unchanged.
QEMU's ARM CPU performs translations, permission faults and exception
delivery. The new mode keeps DB2010 MMIO validation and the constraints on
little-endian operation and FCSE; device access is identity-mapped by CNOR.
The native-MMU profile rejects firmware-specific section tables, ROM service
substitutions, NOR/NAND model inputs and saved-phone checkpoint state.

The boundary checks use only their own tiny assembly payloads: default mode
still rejects a non-firmware MMU, the native mode rejects a root outside RAM,
and invalid/incompatible profile states must fail explicitly. The positive
integration test is the [CNOR DB2010 smoke target](https://github.com/darwin128k/cnor),
which boots protected processes, handles faults and performs real timer-driven
user preemption. The existing synthetic KGEN regression tests also pass.
No original firmware or Boot ROM is included or required for these checks.

### Optional firmware-free LCD profile

The separate CNOR emulator build now also applies `qemu/db2010-cnor-lcd.patch`.
A prepared state can explicitly select `"pdi": {"profile": "w810-r61500-native-pio"}`
only with the native ARM926 MMU profile and without PL080 DMA configuration.
It reuses the already modeled W810i PIO packet and window/GRAM behavior,
without coupling panel selection to a NOR firmware image. Default firmware
mode and the older native-MMU headless profile remain unchanged.
The optional LCD experiment uses the independent CNOR main repository's
LCD driver and QMP panel verification; the existing submodule pin remains
the previously validated headless/protected-process baseline.
