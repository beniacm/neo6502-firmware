# devtools: building and checking the firmware

Scripts used for the fork's firmware work. They need the ARM toolchain (`arm-none-eabi-gcc`
and its binutils), `cmake`, `make`, `python3` and `64tass` on the PATH.

| Script | What it does |
|---|---|
| `build.sh DIR [-D...]` | a firmware build in a fresh `core/firmware/build/DIR`, then its RAM figures |
| `ramfig.py ELF` | RAM and flash figures of a build: `heap_left` minus 12,032 is the margin the firmware has |
| `stackrun.sh ELF ROOT...` | the worst stack depth from each root (`main`, an interrupt handler, ...), with the firmware's indirect calls (driver tables, callbacks) resolved; uses `stackan.py` and `taken.py` |
| `readrec.py FILE` | decodes the record a `NEO_RESCUE` image leaves when its start fails (saved with `picotool save -r 0x2003ff00 0x2003ff40 FILE`) |
| `../core/emulator/tests/store/run.sh` | the store tests on the emulator |
| `../core/emulator/tests/store/board.sh` | the store test for the board (`STORETEST.NEO`; its result file is checked with `check.py`) |

## Dependencies

The firmware build needs pico-sdk, TinyUSB and PicoDVI (and FatFS for the SD card image). Without
them CMake downloads them at the commits pinned in `core/firmware/pico_sdk_import.cmake`,
`core/firmware/CMakeLists.txt` and `core/firmware/sources/CMakeLists.txt`, into
`core/firmware/build/_deps` (or `NEO_DEPS_DIR`). To use copies you already have, put them in
`devtools/deps` (ignored by git), or anywhere and give that directory as `NEO_LOCAL_DEPS`:

| Directory | Source | Version used |
|---|---|---|
| `pico-sdk` | https://github.com/raspberrypi/pico-sdk | 2.3.1, commit 079c6f39 (its submodules are not needed: TinyUSB comes from the next line) |
| `tinyusb` | https://github.com/hathach/tinyusb | 0.21.0, commit dae3f9a3 |
| `PicoDVI` | https://github.com/Wren6991/PicoDVI | commit dccd738b |

These are the pinned commits. For example:

    git clone https://github.com/raspberrypi/pico-sdk devtools/deps/pico-sdk
    git -C devtools/deps/pico-sdk checkout 079c6f39
    git clone https://github.com/hathach/tinyusb devtools/deps/tinyusb
    git -C devtools/deps/tinyusb checkout dae3f9a3
    git clone https://github.com/Wren6991/PicoDVI devtools/deps/PicoDVI
    git -C devtools/deps/PicoDVI checkout dccd738b

TinyUSB is used as it is: the fork's changes to how it runs on the RP2040 are in the
firmware's own sources (`core/firmware/sources/hardware/rescue.cpp`, through linker `--wrap`).
Used here: Arm GNU Toolchain 14.2.Rel1 (gcc 14.2.1), 64tass 1.60.3243.

## Builds

    devtools/build.sh usb                                              # the default: the configuration that runs on the board
    devtools/build.sh trace -DNEO_BOOT_TRACE=ON                       # with marks on the screen as USB starts
    devtools/build.sh sd -DSTORAGE_TYPE=SDCARD -DNEO_STORE_SIZE=0x1E800 # SD card storage (with the 128 KB store it does not fit)
    devtools/build.sh flash -DNEO_HOST_IRQ_FLASH=ON -DNEO_UART_RX=2048 # host interrupt code in flash, 2 KB UART buffer

The image is `core/firmware/build/DIR/sources/firmware.uf2`. The build options (`NEO_*`) are
described at the top of `core/firmware/CMakeLists.txt`. `make firmware` at the top builds the
SD card image first, with the 128 KB store, so it stops there for now. The emulator: `make elinux` in `core/emulator` (the
result is `bin/neo`), then `core/emulator/tests/store/run.sh bin/neo`.
