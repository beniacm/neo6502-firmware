# neo6502-firmware
Firmware and emulators for the Neo6502 retro-computer

**This is a fork** of [paulscottrobson/neo6502-firmware](https://github.com/paulscottrobson/neo6502-firmware),
the Neo6502's firmware and emulators by Paul Robson and contributors. Everything below is added by the fork;
the rest is upstream's. "Board" means it has run on a real Neo6502; "emulator" means it is tested there only.

| What the fork adds | Where it is described | Run on |
|---|---|---|
| **USB serial adapters** on the USB host port (CDC ACM, CP210x, CH34x, FTDI, PL2303), API group 14; an ESP32 with ESP-AT is a **WiFi bridge**, UEXT stays free | `config/system/group14_usbserial.inc`, `api-listing.md` | board (a download over WiFi arrives intact) |
| **autoexec.neo** runs at start-up (Esc held: skipped), no start-up beep | `core/kernel` | board |
| **PC link**: the USB port plugged into a PC at power-on is a USB device: keys, an exact screen dump, a FAT image on the PC as the Neo's disk, reset and flashing without the BOOT button (`neolink.py`) | [pclink/README.md](pclink/README.md) | board |
| **Screen modes 7, 8, 9**, built line by line on core 1: mode 7 80x60 text at 640x480 (the console can write to it: an **80-column console**), mode 8 two 80-column text windows with objects, mode 9 320x240x256 with four scrolling tile layers, 128 objects, a copper list and a raster interrupt | graphics function 68 in `config/display/group5_graphics.inc`, [documents/layer-modes](documents/layer-modes/DESIGN.md) | board |
| **Retro screens**: PET and C64 (VIC-II) text and bitmap modes from 6502 memory, also as the console | graphics function 68 | board (PET) |
| **Sound**: 8 stereo voices with instruments, samples and a song player that runs by itself (sound functions 12-16), **sound over HDMI** (function 10), the buzzer switch (11), a one-bit retro voice (9) | `config/miscellany/group8_sound.inc`, [documents/hdmi-sound.md](documents/hdmi-sound.md) | board (HDMI sound heard through a capture device; not yet re-checked by ear with the 128 KB store) |
| **Flash store**: the 1.5 MB of flash the firmware does not use, kept through power-off and updates, read through the blitter (pages $A0 up), written in 4 KB blocks | blitter functions 5, 6 in `config/system/group12_blitter.inc` | board |
| **Unified 128 KB store**: the video RAM, the graphics objects and 21,504 bytes after them in one block, outside the 6502's 64 KB, which stays whole: copy in, copy out, swap (blitter functions 7-9), its free ranges in each mode (10), and blitter pages $82/$83 for all of it | blitter functions 7-10 in `config/system/group12_blitter.inc` | board: its store test passes there (54 checks) |
| **Build information** (system function 14): store size, build switches, heap left, the deepest each core's stack has been, buffer sizes | `config/system/group1_system.inc` | board (heap left 728 bytes, core 0 stack 1,076 of 2,048 bytes, core 1 732 of 960) |
| **Frame interrupt** (system function 12) and a **cycle counter** (13) | `config/system/group1_system.inc` | emulator (board use not recorded) |
| Gamepad 0079:0006 and a controller's raw report (controller function 4) | `config/miscellany/group7_controller.inc` | board |
| A leaner firmware: without the C++ library's exception code (file names and file copies need no heap), string to number without the heap, the heap used only by the display at start, code that need not be in RAM moved to flash: flash image 277,460 bytes before (7c031e65), 200,156 now; this is what makes room for the 128 KB store | the commit messages of f7fe7dd8 and 1f80ad62 | board |
| USB sticks mounted outside TinyUSB's callbacks (a mount read the stick inside one and could overflow core 0's stack) | `sources/hardware/storage/usb_storage.cpp` | board: a stick at start; plugging in later, hubs and two sticks not yet checked |
| **Build switches** (`NEO_*`): each RAM saving can be set back to find a fault, e.g. the store size, the PC link overlay, the heap, code to flash, HDMI sound | `core/firmware/CMakeLists.txt` | the defaults on the board |
| **Self-healing start** (`NEO_SELFHEAL`, on): a start that dies (hard fault, panic) or hangs (core 0 kept from its main poll for 7 s, or the watchdog) restarts the board, more slowly after 3 failed starts in a row; the next start shows the cause, the stage and USB device reached, pc and lr under its boot line, and system function 14 parts 3-5 give them | `core/firmware/sources/hardware/rescue.cpp`, `config/system/group1_system.inc` | board (A4: restarts not counted as failures, record read back) |
| **USB after a restart**: the host port is reset before the host starts (TinyUSB's port reset does nothing on the RP2040); if a stick or device that was there before a restart stays silent, the USB host starts again, then the board restarts (twice at most), then it goes on without it; the last 8 starts are kept (system function 14 parts 6-23) and start switches (function 15) turn each suspect off for the next starts | `core/firmware/sources/hardware/pclink.cpp`, `storage/usb_storage.cpp`, `rescue.cpp` | emulator only builds it (not yet on the board) |
| **USB stick and port, more stubborn**: a restart of the firmware's own holds the USB port in reset until the host starts again (the on-board hub is never left with a floating upstream port), the PC link try is left out after a restart that had USB devices, a system reset asks the sticks to write their caches first, the ladder switches the hub's ports off and on before it restarts the board, and prints one line of what the port did per step; TinyUSB's switching of its one shared endpoint no longer interrupts a set-up packet (it was sent again as data, from a pointer that could be anywhere: a hard fault seen on the board) nor a transfer younger than a frame, a USB data sequence error fails the transfer instead of a panic, a fault or hang keeps r0..r7, a stick transfer is good only if every stage and the status are, and a failed one starts USB again and puts the stick back on its drive, still mounted (twice a transfer at most); API calls that hang restart the board; serial adapter settings wait 1 s at most and come back after USB starts again; system function 14 part 24 counts it all | `rescue.cpp`, `pclink.cpp`, `storage/usb_storage.cpp`, `usbserial.cpp` | emulator only builds it (not yet on the board) |
| **NEO_RESCUE** (off): a bring-up image that goes back to the USB boot loader by itself when its start fails, and keeps the cause, the stage reached and the faulting address for picotool | `core/firmware/sources/hardware/rescue.cpp` | board (it found a start-up fault) |
| Emulator: modes 7, 8 and 9 through the same reference renderer; mode 7 and mode 8 write their tables into the video RAM as the firmware does; IRQ and BRK push the break flag right; exact 60 Hz frames; `record:` writes picture and sound; `usbserial:<device>` uses a serial port of the PC | `core/emulator`, tests in `core/emulator/tests/store` | emulator |

The 128 KB store is the default build (`NEO_STORE_SIZE`, 0x20000). Pre-built firmware with Tali Forth 2 and
its WiFi words is in the releases of [beniacm/TaliForth2](https://github.com/beniacm/TaliForth2/releases)
(the releases so far predate the unified store).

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
