# neo6502-firmware
Firmware and emulators for the Neo6502 retro-computer

**This is a fork** of [paulscottrobson/neo6502-firmware](https://github.com/paulscottrobson/neo6502-firmware),
the Neo6502's firmware and emulators by Paul Robson and contributors. Everything in this section is added
by the fork; the rest of this page is upstream's. In the status column, "board" means it has run on a real
Neo6502 (a Neo6502kbd: its on-board USB hub with the keyboard, a USB stick, an ESP32 serial adapter and
a gamepad on the hub's ports), "emulator" that it is tested there only, "untested" that it is built in but
has not been made to happen yet.

### The machine

| What the fork adds | Where it is described | Status |
|---|---|---|
| **Unified 128 KB store** (122 KB in the SD card image): the video RAM, the graphics objects and 21,504 bytes after them in one block, outside the 6502's 64 KB, which stays whole: copy in, copy out, swap (blitter functions 7-9), its free ranges in each mode (10), and blitter pages $82/$83 for all of it | blitter functions 7-10 in `config/system/group12_blitter.inc` | board: the store test passes there (54 checks; `core/emulator/tests/store`) |
| **Flash store**: the 1.5 MB of flash the firmware does not use, kept through power-off and updates, read through the blitter (pages $A0 up), written in 4 KB blocks | blitter functions 5, 6 in `config/system/group12_blitter.inc` | board |
| **Screen modes 7, 8, 9**, built line by line on core 1: mode 7 80x60 text at 640x480 (the console can write to it: an **80-column console**), mode 8 two 80-column text windows with objects, mode 9 320x240x256 with four scrolling tile layers, 128 objects, a copper list and a raster interrupt | graphics function 68 in `config/display/group5_graphics.inc`, [documents/layer-modes](documents/layer-modes/DESIGN.md) | board |
| **Retro screens**: PET and C64 (VIC-II) text and bitmap modes from 6502 memory, also as the console | graphics function 68 | board (PET) |
| **Sound**: 8 stereo voices with instruments, samples and a song player that runs by itself (sound functions 12-16), **sound over HDMI** (function 10), the buzzer switch (11), a one-bit retro voice (9) | `config/miscellany/group8_sound.inc`, [documents/hdmi-sound.md](documents/hdmi-sound.md) | board (HDMI sound heard through a capture device; not yet re-checked by ear with the 128 KB store) |
| **USB serial adapters** on the USB host port (CDC ACM, CP210x, CH34x, FTDI, PL2303), API group 14; an ESP32 with ESP-AT is a **WiFi bridge**, UEXT stays free | `config/system/group14_usbserial.inc`, `api-listing.md` | board (a download over WiFi arrives intact) |
| **PC link**: the USB port plugged into a PC at power-on is a USB device: keys, an exact screen dump, a FAT image on the PC as the Neo's disk, reset and flashing without the BOOT button (`neolink.py`) | [pclink/README.md](pclink/README.md) | board |
| **autoexec.neo** runs at start-up (Esc held: skipped), no start-up beep | `core/kernel` | board |
| **Frame interrupt** (system function 12) and a **cycle counter** (13) | `config/system/group1_system.inc` | emulator (board use not recorded) |
| Gamepad 0079:0006 and a controller's raw report (controller function 4) | `config/miscellany/group7_controller.inc` | board |

### Room for it: a leaner firmware

| What | Where it is described | Status |
|---|---|---|
| Without the C++ library's exception code (file names and file copies need no heap), string to number without the heap, the heap used only by the display at start, code that need not be in RAM moved to flash, smaller buffers: the flash image went from 277,460 bytes (7c031e65) to 200,156, and the RAM freed is what holds the 128 KB store. The USB work below has taken some of it back (about 212,000 bytes now) | the commit messages of f7fe7dd8 and 1f80ad62 | board |
| **Build switches** (`NEO_*`): each RAM saving can be set back to find a fault, e.g. the store size, the PC link overlay, the heap, code to flash, HDMI sound, where TinyUSB's host interrupt code is | `core/firmware/CMakeLists.txt` | the defaults on the board |
| **Build information** (system function 14): the store size, the build switches, the heap left, the deepest each core's stack has been, buffer sizes; and, parts 3-31, why the board last restarted, the last 8 starts, the USB host's counts | `config/system/group1_system.inc` | board (352 bytes of heap left after start in the build before this one; core 0's stack at most 1,060 of 2,048 bytes in the build before) |

### A start that does not hang, USB that comes back

| What | Where it is described | Status |
|---|---|---|
| **Self-healing start** (`NEO_SELFHEAL`, on): the start is watched (watchdog and a timer alarm); one that dies (hard fault, panic) or hangs restarts the board, more slowly after 3 failed starts in a row, and the next start shows the cause, the stage and USB device reached, pc, lr and r0..r7 under its boot line; the last 8 starts are kept as a history (system function 14) | `core/firmware/sources/hardware/rescue.cpp` | board: it brought the board back from hard faults and a panic in USB start-ups by itself |
| **Fault injection** (system function 15, Parameter:0 3): makes each recovery path below run once on purpose (a stick transfer that fails, one that gets no answer, a stick that seems silent after a restart for 1-3 tries, a data sequence error, an API call that never returns, a hard fault or panic at a chosen stage of the start), only with a magic value and start switch 29, gone at power off; `devtools/boardtest.py` runs them over the WiFi remote | `config/system/group1_system.inc`, [devtools/README.md](devtools/README.md) | built; not yet run on the board |
| **Start switches** (system function 15): kept through restarts, cleared at power off, each turns one of the measures below off (or on) for the following starts, to find out which one matters | `config/system/group1_system.inc` | board |
| **API-call watch**: after the start, an API call that does not come back within 30 s without polling anything restarts the board (cause "hang", the call in the mark) | `rescue.cpp` | untested (it has never fired) |
| **USB stick transfers end**: a transfer that has no answer in 3 s is given up and the stick left out until it is plugged in again (before, the firmware waited for ever); a transfer is good only if every stage and the status block are | `sources/hardware/storage/usb_storage.cpp` | board (the time limit has not had to fire there) |
| **A reset closes the files and flushes the stick first** (system function 7, Ctrl+Alt+AltGr): what was written reaches the stick, which is also asked to write its cache before the port is reset | `sources/main.cpp`, `usb_storage.cpp` | board (restarts after file writes) |
| **The USB port is reset before the host starts** (TinyUSB's port reset does nothing on the RP2040, so a hub that was set up before a restart kept its address), and **held in reset through the firmware's own restarts**: the boot ROM resets the USB controller, so the port is driven to SE0 again from the firmware's first moment until the host starts; the on-board hub never sees its upstream port floating for long. After a restart that had USB devices, the PC link try is left out | `sources/hardware/pclink.cpp`, `rescue.cpp` | board |
| **TinyUSB's shared-endpoint switch kept from a SETUP**: the RP2040 host has one endpoint for all control and bulk transfers, and TinyUSB switches it between waiting transfers at a frame start. It can do so while a SETUP packet is going out; it then saves the endpoint from the previous transfer's buffer bits and resumes the SETUP as an OUT data transfer from a stale pointer: a hard fault, or a device that never gets its SETUP. The firmware's wrapper of the host interrupt keeps that frame start from TinyUSB while a SETUP goes out, when other events come in the same interrupt, and while the transfer is younger than a frame. TinyUSB itself is unchanged | `rescue.cpp` (host interrupt wrapper), system function 14 part 25 | board. The race is established by reading TinyUSB and by the 2 hard faults captured at that place in the build before (2 hard faults in 36 restarts, each healed by one more restart). The measurement did not show what removed them: with the guard, 36 of 36 restarts were clean and it held back a frame start for a SETUP in 6 of them, but with it turned off (start switch 28) also 36 of 36; that build differs from the one before in more than the guard (the port is held through restarts) |
| **A data sequence error fails the transfer** instead of TinyUSB's panic, and is counted | `rescue.cpp` | untested (none has happened since) |
| **Stick recovery**: a stick transfer that fails starts the USB host again, the stick goes back to its drive, still mounted (open files go on), and the transfer is made again (2 times a transfer, 4 times a stick) | `usb_storage.cpp` | untested |
| **Recovery ladder** when a stick or device that was there before a restart stays silent: the USB host again, the hub's ports switched off and on, up to 2 board restarts, then on without it; one line on the screen per step says what the port did | `rescue.cpp`, `usb_storage.cpp` | board for the host again, the restarts and giving up (in December 2026 they did not bring back USB that had stopped answering after a write and a reset; only power off did); the hub port step untested |
| **Serial adapter control** (line coding, control lines) waits 1 s at most (TinyUSB's own wait has no limit), and the settings come back when the adapter is found again | `sources/hardware/usbserial.cpp` | board (the WiFi bridge) |
| System function 0 (reset the interfaces) no longer starts USB and the PC link try again (the PC link's RAM overlay wiped the running USB host's state) | `pclink.cpp` | untested |
| USB sticks mounted outside TinyUSB's callbacks (a mount read the stick inside one and could overflow core 0's stack) | `usb_storage.cpp` | board: a stick at start; plugging in later and two sticks not yet checked |
| **NEO_RESCUE** (off): a bring-up image that goes back to the USB boot loader by itself when its start fails, and keeps the cause, the stage reached and the faulting address for picotool | `core/firmware/sources/hardware/rescue.cpp` | board (it found a start-up fault) |

### Emulator

| What | Where it is described | Status |
|---|---|---|
| Emulator: modes 7, 8 and 9 through the same reference renderer; mode 7 and mode 8 write their tables into the video RAM as the firmware does; IRQ and BRK push the break flag right; exact 60 Hz frames; `record:` writes picture and sound; `usbserial:<device>` uses a serial port of the PC | `core/emulator`, tests in `core/emulator/tests/store` | emulator |

### Builds, and what they cost

`devtools/build.sh` ([devtools/README.md](devtools/README.md) has the dependencies and their versions)
gives the configuration that ran on the board: the 128 KB store, TinyUSB's host
interrupt code in RAM as TinyUSB has it, and a 1,024 byte UART receive buffer. The host interrupt
code stays in RAM because that is how it ran there, and because from flash a host interrupt can take
longer, which would widen the window in which the endpoint switch above can meet a SETUP; the RAM it
takes is why the UART buffer is smaller. Other images:

| Build options | Image | Board |
|---|---|---|
| (none) | USB sticks, the default | this configuration ran there with `-DNEO_BOOT_TRACE=ON` (72 restarts, above) |
| `-DNEO_BOOT_TRACE=ON` | the same, with marks on the screen as USB starts; the image the board runs | board |
| `-DSTORAGE_TYPE=SDCARD` | SD card storage instead of USB sticks, with a 122 KB store (0x1E800, chosen by the build): the SD card driver takes RAM, and with 128 KB it is 5,660 bytes short (asking for more than 122 KB stops at configure time). Programs can ask for the size (blitter function 10, system function 14) | builds; not run on a board, and not maintained here: the fork is made for the Neo6502kbd, which has no SD card |
| `-DNEO_HOST_IRQ_FLASH=ON -DNEO_UART_RX=2048` | host interrupt code in flash, 2 KB UART buffer (the default before) | the board builds before the last two had the host interrupt code in flash; this version of it has not run on a board |

- `make firmware` and `make release` build both images (`firmware_usb.uf2`, 128 KB store, and
  `firmware_sd.uf2`, 122 KB store) with these defaults.
- The RAM is nearly all used: the linker leaves 392 bytes (default) or 904 bytes (flash variant) more
  than the 12,032 bytes the firmware needs for its heap. Before this version it left 56 bytes, and the
  board had 352 bytes of heap left after start (about 296 more than the link margin; the new figure
  has not been read on the board yet). What came back: the gamepad slots (192 bytes) and a 256 byte
  table of mode 8 now sit in the room below the two cores' stacks (the stacks keep their size; 20 and
  36 bytes are left below them), the keyboard's key state is a byte a key (101), and the string to
  number conversion works in the two file name buffers, which a name only needs for the call that
  gave it (364). The fault injection takes 65 of that, the UART buffer's step from 512 to 1,024 bytes
  512.
- The UART (UEXT) receive buffer is 1,024 bytes instead of 2,048 (as before the fork): about 89 ms of
  input at 115,200 baud before bytes are lost. The WiFi bridge is not on the UART (it is a USB serial
  adapter, whose buffer is still 2,048 bytes).
- Not proven yet: that the SETUP guard is what removed the faults (above), the hub port step, stick recovery, the
  sequence error path, the API-call watch, a stick plugged in after the start, two sticks, the SD card
  image on a board, the controller's own port reset (start switch 19). Why USB sometimes stopped
  answering until power off after a write and a reset (before the stick was flushed and the port
  held) is not known; it has not happened since.

Pre-built firmware with Tali Forth 2 and its WiFi words is in the releases of
[beniacm/TaliForth2](https://github.com/beniacm/TaliForth2/releases) (the releases so far predate the
unified store).

## The home page

The main documentation is at:

- http://www.neo6502.com

## Releases

The release zips contain pre-built firmware, emulators for Windows and *nixes,
scripts, utilities, the API reference (`api-listing.md`), the kernel include file for
assembly programs (`neo6502.inc`), and examples/demos of BASIC, C, and assembly programs.

- https://github.com/paulscottrobson/neo6502-firmware/releases

## Compilation

### Sources

Note that to build the firmware, additional third-party sources are required.
If not supplied, these will be downloaded automatically at build-time.
These are not needed to build the emulators however.
The automatic downloads, and the 'git' dependency may be avoided by collecting these sources manually.

* pico-sdk:   https://github.com/raspberrypi/pico-sdk/releases
* tinyusb:    https://github.com/hathach/tinyusb/releases
* PicoDVI:    https://github.com/Wren6991/PicoDVI/archive/master.tar.gz
* pico-fatfs: https://github.com/carlk3/no-OS-FatFS-SD-SPI-RPi-Pico/releases

Then explode the tarballs and set the following variables in the environment:

```
$ export PICO_SDK_FETCH_FROM_GIT=OFF
$ export PICO_SDK_PATH=/path/to/picosdk_sources
$ export PICO_TINYUSB_PATH=/path/to/tinyusb_sources
$ export PICO_DVI_PATH=/path/to/picodvi_sources
$ export PICO_FATFS_PATH=/path/to/picofatfs_sources
```

### Dependencies

- 'build-essential', 'base-devel', or equivalent (GCC for *nix binaries)
- 'x86_64-w64-mingw32-g++', or equivalent (GCC for windows binaries)
- 'gcc-arm-none-eabi' (GCC for ARM binaries)
- 'arm-none-eabi-newlib' (C stdlibs for bare-metal ARM target),
- '64tass' (6502 assembler)
- 'cmake'
- 'libsdl3-dev', 'sdl3', or equivalent (SDL3 development libraries, 3.2 or later)
- 'pkg-config' (only used by `make` to check that SDL3 is installed)
- 'python3' (needed for the firmware as well as the emulators)
    - 'pillow'
    - 'gitpython'
    - 'pyserial' (not needed at build-time - optional for uploading files via serial port)

All of the sources and dependencies are freely available.

Most distros have the dependencies packaged. Firmware has been successfully built on Arch, Fedora, Ubuntu, Debian and Solus. 

* Arch and derivative distributions:  
  The 64tass assembler is in the Arch AUR (or can be downloaded and compiled from the repository)  (https://aur.archlinux.org/packages/64tass).
  
  * Firmware only:
    ```
    $ sudo pacman -S arm-none-eabi-gcc arm-none-eabi-newlib cmake python-gitpython python-pillow
    ```
  * *nix emulator only:
    ```
    $ sudo pacman -S cmake python-gitpython python-pillow sdl3 zip
    ```
  * Windows emulator only:
    ```
    $ sudo pacman -S cmake mingw-w64-gcc python-gitpython python-pillow sdl3 zip
    ```
  * Everything (firmware, all emulators, documentation, examples, demos, etc):
    ```
    $ sudo pacman -S arm-none-eabi-gcc arm-none-eabi-newlib cmake git mingw-w64-gcc python-gitpython python-pillow sdl3 zip
    ```
  
* Debian/Ubuntu and other similar distributions (.deb):
  * Firmware only:
    ```
    $ sudo apt install 64tass build-essential cmake gcc-arm-none-eabi libnewlib-arm-none-eabi libstdc++-arm-none-eabi-newlib python3 python3-pip
    ```
  * *nix emulator only:
    ```
    $ sudo apt install 64tass build-essential cmake libsdl3-dev pkg-config python3 python3-pip zip
    ```
  * Windows emulator only:
    ```
    $ sudo apt install 64tass build-essential cmake g++-mingw-w64-x86-64 libsdl3-dev pkg-config mingw-w64 python3 python3-pip zip
    ```
  * Everything (firmware, all emulators, documentation, examples, demos, etc):
    ```
    $ sudo apt install 64tass build-essential cmake g++-mingw-w64-x86-64 gcc-arm-none-eabi git libnewlib-arm-none-eabi libsdl3-dev pkg-config libstdc++-arm-none-eabi-newlib mingw-w64 python3 python3-pip zip
    ```
  * Then, for any of these, the Python modules (at the tested versions):
    ```
    $ pip install -r requirements.txt
    ```

* macOS (Homebrew), emulator:
  ```
  $ brew install 64tass cmake pkg-config python sdl3
  $ pip3 install -r requirements.txt
  ```

* Windows (native build, without WSL): install MinGW-w64, CMake, 64tass and Python. SDL3 is used from
  `C:\SDL3` if the `x86_64-w64-mingw32` folder of the SDL3 MinGW development package is unpacked there;
  otherwise the build downloads that package itself. The paths are set in `core/environment/windows.make`
  (`SDLDIR`, and `PYTHON`, which defaults to `c:\Python312\python.exe`).

### Build

Build the firmware only:

```
$ make firmware
```

Build the windows emulator only:

```
$ make windows
```

Build the *nix emulator only:

```
$ make linux
```

Build the mac emulator only:

```
$ make macos
```

Build everything (firmware, all emulators, examples, demos, etc):

```
$ make
```

These only rebuild what has changed. For a clean build of everything (as for a release), use:

```
$ make release
```

The firmware's third-party sources (Pico SDK, TinyUSB, PicoDVI, FatFS) are fetched once, at pinned
versions, into `core/firmware/build/_deps`; set `NEO_DEPS_DIR` to keep them somewhere else.

The emulators are built with CMake (`core/emulator/CMakeLists.txt`); the `make` targets above call it.
Once the firmware headers have been generated (`make -C core/firmware prelim`) it can be used directly:

```
$ cmake -S core/emulator -B core/emulator/build/native && cmake --build core/emulator/build/native
$ cmake -S core/emulator -B core/emulator/build/windows -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake
$ cmake --build core/emulator/build/windows
```

The Windows cross build downloads the SDL3 MinGW development package the first time, and puts `SDL3.dll` next to `neo.exe`.

### Tests

After building the emulator, run the BASIC tests headless (no window is opened):

```
$ python3 core/tests/run_tests.py
```

Each test in `core/tests/basic/` is a BASIC program using `ASSERT`. A failing test reports
the last line that completed. CI runs these after every build.

### Documentation built with the firmware

- `bin/api-listing.md` : the API reference (every group and function), generated from the API
  definitions in `core/firmware/common/config/`.
- `bin/neo6502.inc` : the kernel entry points, for assembly programs.

`examples/assembly/neo6502.asm.inc` has named constants for the whole API;
`python3 core/tests/check_api_include.py` checks it still matches (CI runs this).

### Uploading Firmware

The build makes two firmware images in `bin/`: `firmware_usb.uf2` (storage on a USB stick) and
`firmware_sd.uf2` (storage on an SD card).

* **USB (no programmer needed):** hold the board's BOOT (BOOTSEL) button while connecting it by USB, so the
  RP2040 appears as a USB drive, then copy the `.uf2` file onto that drive. It restarts with the new firmware.
* **Debug probe:** `make -C core/firmware run` builds the firmware (USB storage unless `STORAGE=SDCARD` is
  given) and programs it with OpenOCD and a CMSIS-DAP probe (e.g. a Raspberry Pi Debug Probe);
  `make -C core/firmware upload` programs the last one built. At the time of writing, OpenOCD often has to
  be built from source for CMSIS-DAP v2 support, which usually needs libusb1.
