# PC link

When the Neo6502's USB port is plugged into a PC at power-on, this firmware is a
USB serial device ("Neo6502 PC link", 2E8A:000A, with the Pico SDK reset
interface) instead of a USB host. Without a PC it is the usual host for keyboard,
stick and serial adapters (start-up is up to a second longer).

`neolink.py` (Python 3, pyserial, Pillow; picotool for flashing) runs on the PC:

    neolink.py serve --disk neodisk.img &   # the daemon; the image is the Neo's stick
    neolink.py type 'fload life.fs'         # keys (Enter added; -n: none)
    neolink.py key Esc down                 # a key by name, held (tap/down/up)
    neolink.py shot screen.png              # exact 320x240 screenshot
    neolink.py reset | bootsel | status
    neolink.py flash firmware.uf2           # BOOTSEL over the link, load, run

The disk image is a FAT image: `mkfs.fat -C neodisk.img 65536`, files with
`mcopy -i neodisk.img file ::` (best while the Neo is reset or idle).

If a PC answers but the device cannot be set up within 3 s, the firmware reboots
itself into BOOTSEL, so a bad build can still be flashed without the button.
The protocol is described at the top of core/firmware/sources/hardware/pclink.cpp.
