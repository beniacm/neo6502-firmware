# devtools: building and checking the firmware

Scripts used for the fork's firmware work. They need the ARM toolchain (`arm-none-eabi-gcc`
and its binutils), `cmake`, `make`, `python3` and `64tass` on the PATH.

| Script | What it does |
|---|---|
| `build.sh DIR [-D...]` | a firmware build in a fresh `core/firmware/build/DIR`, then its RAM figures |
| `ramfig.py ELF` | RAM and flash figures of a build: `heap_left` minus 12,032 is the margin the firmware has |
| `stackrun.sh ELF ROOT...` | the worst stack depth from each root (`main`, an interrupt handler, ...), with the firmware's indirect calls (driver tables, callbacks) resolved; uses `stackan.py` and `taken.py` |
| `boardtest.py TEST...` | the recovery paths on the board, made to run by the fault injection (system function 15), over the WiFi remote: each test PASS or FAIL with what it read; `boardtest.py soak N` for N restarts counted by outcome (below) |
| `speed.fs` (Tali Forth 2, on the board: `fload speed.fs  speeds`) | the 6502's speed (system function 13 against the 100 Hz timer) and the sound interrupt's mean and longest time (sound function 16) in twelve states: four screens (console, 80 x 60 text in mode 8, mode 9 empty, mode 9 with 128 objects) times three sounds (off, a four voice song, eight held voices); a table at the end, one line a state, about 45 s |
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
    devtools/build.sh sd -DSTORAGE_TYPE=SDCARD                        # SD card storage; the store is 122 KB (the SD driver's RAM)
    devtools/build.sh flash -DNEO_HOST_IRQ_FLASH=ON -DNEO_UART_RX=2048 # host interrupt code in flash, 2 KB UART buffer

The image is `core/firmware/build/DIR/sources/firmware.uf2`. The build options (`NEO_*`) are
described at the top of `core/firmware/CMakeLists.txt`. `make firmware` at the top builds the
USB and SD card images with the defaults. The emulator: `make elinux` in `core/emulator` (the
result is `bin/neo`), then `core/emulator/tests/store/run.sh bin/neo`.

## Recovery paths on the board

`boardtest.py` drives the Neo6502 through Tali Forth 2's WiFi remote (`neowifi.py` from the
Forth repository's `examples/neo6502`, given with `--neowifi PATH` or `NEOWIFI`). The board runs
Tali Forth 2 with the remote listening and a USB stick mounted; a test writes `INJTEST.BIN`
(4 KB) to the stick. Each test sets start switch 29 (an armed injection may fire), arms one
injection (system function 15, Parameter:0 3, with the magic value), makes it fire, reads
system function 14 parts 3, 4, 8.., 24, 26..31 and prints PASS or FAIL with them; at the end
the switches go back to 0.

| Test | What it makes happen | PASS when | About |
|---|---|---|---|
| `fail` | the next stick transfer fails once | the transfer is made again after a recovery and the file is written | 15 s |
| `silent` | the next stick transfer and its repeats get no answer | 3 tries, the write fails, the stick is left out; after a restart the stick works | 1.5 min |
| `ladder1` | after a restart the stick seems silent once | the start ends "stick after host again" | 1 min |
| `ladder2` | ... twice | the same, with the hub's ports switched off and on; it says whether the devices went away while the ports were off (whether this hub switches port power) | 1 min |
| `ladder3` | ... three times | a board restart by the recovery, then "stick after board restarts" | 2 min |
| `seq` | a packet of the next stick transfer is lost as by a data sequence error | the error is counted and the transfer recovered | 15 s |
| `api` | the next API call never returns | the board restarts after 30 s, cause "hang" at stage 26 (API call) | 1.5 min |
| `fault`, `panic` | a hard fault or a panic at the start's stage `--stage` (default 13, the storage wait) | the start restarts by itself and records it (a fault with r0..r7 $494E4A30..37) | 1 min each |

`boardtest.py all` runs them in that order (about 12 minutes). An injection fires once, only with
switch 29 set, and is dropped if it has not fired within 2 starts; the power going clears it.
