cmake_minimum_required(VERSION 3.14)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 23)


if(NOT DEFINED ENV{PICO_SDK_FETCH_FROM_GIT})
    set(PICO_SDK_FETCH_FROM_GIT on)
    message("Defaulting PICO_SDK_FETCH_FROM_GIT")
endif()
#
#   Third-party sources (Pico SDK, TinyUSB, PicoDVI, FatFS) are fetched at pinned commits
#   into one directory shared by the SD card and USB builds, so each is downloaded once.
#   Set NEO_DEPS_DIR in the environment to keep them somewhere else (CI caches it).
#   (A cache entry, not a plain variable : including FetchContent would replace that.)
#
if(DEFINED ENV{NEO_DEPS_DIR})
    set(FETCHCONTENT_BASE_DIR "$ENV{NEO_DEPS_DIR}" CACHE PATH "Third-party sources" FORCE)
else()
    set(FETCHCONTENT_BASE_DIR "${CMAKE_CURRENT_LIST_DIR}/build/_deps" CACHE PATH "Third-party sources" FORCE)
endif()
include(pico_sdk_import.cmake)

project(firmware C CXX ASM)

include(FetchContent)

# if((NOT DEFINED ENV{PICO_TINYUSB_FETCH_FROM_GIT}) OR ENV{PICO_TINYUSB_FETCH_FROM_GIT})
if(DEFINED ENV{PICO_TINYUSB_PATH})
    set(tinyusb_SOURCE_DIR $ENV{PICO_TINYUSB_PATH})
else()
    FetchContent_Declare(
        tinyusb
        GIT_REPOSITORY https://github.com/hathach/tinyusb.git
        GIT_TAG        dae3f9a366bfcddbf9dcf1b48d7500286a849539 # 0.21.0
    )
    FetchContent_MakeAvailable(tinyusb)
endif()
set(PICO_TINYUSB_PATH ${tinyusb_SOURCE_DIR})

pico_sdk_init()

add_compile_options(-Wall -Werror -O2)

# The unified store's size (interface/memory.h). Empty (the default): 128k (0x20000) with USB
# stick storage, which fits with the defaults below (56 bytes over the heap guard) thanks to
# NEO_PCL_OVERLAY; 122k (0x1E800) with SD card storage, whose driver (FatFS SD SPI) takes
# about 5.5 KB more RAM: 128k does not fit there. Programs ask for the size (API 12,10, 1,14).
# Smaller for a build with switches set back, e.g.
#   cmake -DNEO_STORE_SIZE=0x1E800 -DNEO_PCL_OVERLAY=OFF
# The linker refuses a build that leaves too little heap (sources/CMakeLists.txt).
set(NEO_STORE_SIZE "" CACHE STRING "Unified store bytes (empty: 0x20000, 0x1E800 with SD card storage)")
set(NEO_STORE_SD_MAX 0x1E800)
if(STORAGE_TYPE STREQUAL "SDCARD")
    if(NEO_STORE_SIZE STREQUAL "")
        set(NEO_STORE_SIZE_USED ${NEO_STORE_SD_MAX})
        message(STATUS "SD card storage: the unified store is 122k (${NEO_STORE_SD_MAX}); 128k does not fit with the SD card driver")
    else()
        math(EXPR _neo_store "${NEO_STORE_SIZE}")
        math(EXPR _neo_store_max "${NEO_STORE_SD_MAX}")
        if(_neo_store GREATER _neo_store_max)
            message(FATAL_ERROR "NEO_STORE_SIZE=${NEO_STORE_SIZE} does not fit with SD card storage: "
                "at most ${NEO_STORE_SD_MAX} (122k). Leave NEO_STORE_SIZE out (or empty) for that "
                "size; in a build directory configured before, give -DNEO_STORE_SIZE= or delete it.")
        endif()
        set(NEO_STORE_SIZE_USED ${NEO_STORE_SIZE})
    endif()
elseif(NEO_STORE_SIZE STREQUAL "")
    set(NEO_STORE_SIZE_USED 0x20000)
else()
    set(NEO_STORE_SIZE_USED ${NEO_STORE_SIZE})
endif()
add_compile_definitions(STORE_SIZE=${NEO_STORE_SIZE_USED})

# RAM for the 128k store. Each of these can be set back (e.g. -DNEO_FS_TINY=0) to find a fault
# on the board; the defaults are what the 128k build needs.
#   NEO_OWN_STRTOD      string to number (API maths) without the heap: strtod.c
#   NEO_FS_TINY         FatFs files share their drive's sector buffer (512 bytes a file)
#   NEO_FS_VOLUMES      FatFs drives (USB sticks at once)
#   NEO_CDC_BUFSIZE     USB serial (device) receive and send FIFOs, bytes each
#   NEO_CDCH_BUFSIZE    USB serial adapter (host) receive and send FIFOs, bytes each
#   NEO_SOUND_IN_FLASH  the sound interrupt's code runs from flash, not RAM
#   NEO_CODE_TO_FLASH   code marked for RAM that only code in flash calls goes to flash
#                       (sources/linker/default_text_excludes.incl)
#   NEO_HOST_IRQ_FLASH  with it, TinyUSB's host interrupt code is in flash too. Off by default:
#                       in RAM, as TinyUSB has it, the configuration that ran on the board
#                       (flash reads add time to each host interrupt, so to the window in
#                       which TinyUSB's endpoint switch can meet a SETUP; rescue.cpp). In RAM
#                       it takes about 1 KB more, which is why NEO_UART_RX is 512 by default.
#                       -DNEO_HOST_IRQ_FLASH=ON -DNEO_UART_RX=2048: the flash variant, 2 KB
#                       UART buffer (heap margin 24 bytes; not run on the board)
#   NEO_SIMPLE_HEAP     the heap only gives (the DVI buffers at start): heap.c
#   NEO_PCL_OVERLAY     the USB device side (PC link) and the USB host side share RAM: only
#                       one of them runs after start (sources/linker_pcl, pclink.cpp)
#   NEO_MSC_MAXLUN      logical units TinyUSB keeps a size for, per stick (it sets up, and the
#                       firmware mounts, LUN 0 only; TinyUSB's default is 4)
#   NEO_DEFER_MOUNT     a USB stick is mounted from the main loop's USB poll, not inside
#                       TinyUSB's callback (a mount polls USB again: core 0's stack)
#   NEO_ALARMS          SDK timer pool entries (a 50 Hz tick and one sleep at a time; a
#                       sleep with the pool full waits without it)
# These change what a program or the screen can do; they are off (as before) by default:
#   NEO_HDMI_SOUND      sound over HDMI (0: the API says it cannot be on)
#   NEO_TMDS_BUFFERS    DVI line buffers, 3 (2: the video core can work one line ahead less)
#   NEO_UART_RX         UART (UEXT) receive buffer bytes (a power of 2; the API reads from
#                       it): 512 by default (2048 before, and with NEO_HOST_IRQ_FLASH on)
#   NEO_USBS_RX         USB serial adapter receive buffer bytes (a power of 2; the API
#                       documents up to 2047 bytes buffered)
# When the start goes wrong (sources/hardware/rescue.cpp):
#   NEO_SELFHEAL        a start that dies (hard fault, panic) or hangs (core 0 kept from its
#                       main poll for 7 s, or the watchdog) restarts the board, more slowly
#                       after 3 failed starts in a row; the next start shows why under its
#                       boot line, and API 1,14 parts 3..5 give it. The watch ends once the
#                       6502 program runs; faults and panics restart the board after that too
#   NEO_RESCUE          the same for bring-up images, but to the USB boot loader
option(NEO_OWN_STRTOD "String to number without the heap" ON)
option(NEO_FS_TINY "FatFs files share the drive's sector buffer" ON)
set(NEO_FS_VOLUMES 2 CACHE STRING "FatFs drives")
set(NEO_CDC_BUFSIZE 256 CACHE STRING "USB serial device FIFO bytes")
set(NEO_CDCH_BUFSIZE 128 CACHE STRING "USB serial adapter FIFO bytes")
option(NEO_SOUND_IN_FLASH "Sound interrupt code in flash" ON)
option(NEO_CODE_TO_FLASH "RAM code called only from flash goes to flash" ON)
option(NEO_SIMPLE_HEAP "Heap that only gives" ON)
option(NEO_HDMI_SOUND "Sound over HDMI" ON)
option(NEO_PCL_OVERLAY "USB device and host share RAM" ON)
option(NEO_DEFER_MOUNT "Mount USB sticks outside TinyUSB's callbacks" ON)
option(NEO_STACK_PAINT "Fill the stacks at start, for API 1,14's stack depth" ON)
option(NEO_BOOT_TRACE "Marks on the screen as USB starts (to find a stop)" OFF)
option(NEO_HOST_IRQ_FLASH "With NEO_CODE_TO_FLASH: TinyUSB's host interrupt code in flash too" OFF)
option(NEO_SELFHEAL "A start that dies or hangs restarts the board and says why" ON)
option(NEO_RESCUE "Bring-up image: a start that fails goes back to the USB boot loader" OFF)
option(NEO_RESET_CLOSE "A reset (system function 7, Ctrl+Alt+AltGr) closes the open files first" ON)
set(NEO_STICK_TIMEOUT 3000 CACHE STRING "ms a USB stick transfer may take before the stick is left out (0: for ever)")
set(NEO_ALARMS 4 CACHE STRING "SDK timer pool entries")
set(NEO_MSC_MAXLUN 1 CACHE STRING "USB stick logical units kept")
set(NEO_TMDS_BUFFERS 3 CACHE STRING "DVI line buffers")
set(NEO_UART_RX 512 CACHE STRING "UART receive buffer bytes")
set(NEO_USBS_RX 2048 CACHE STRING "USB serial adapter receive buffer bytes")
foreach(v NEO_OWN_STRTOD NEO_FS_TINY NEO_SOUND_IN_FLASH NEO_SIMPLE_HEAP NEO_HDMI_SOUND NEO_PCL_OVERLAY NEO_DEFER_MOUNT NEO_CODE_TO_FLASH NEO_STACK_PAINT NEO_BOOT_TRACE NEO_RESCUE NEO_RESET_CLOSE NEO_SELFHEAL NEO_HOST_IRQ_FLASH)
    if(${v})
        add_compile_definitions(${v}=1)
    else()
        add_compile_definitions(${v}=0)
    endif()
endforeach()
add_compile_definitions(NEO_FS_VOLUMES=${NEO_FS_VOLUMES} NEO_CDC_BUFSIZE=${NEO_CDC_BUFSIZE} NEO_CDCH_BUFSIZE=${NEO_CDCH_BUFSIZE}
    DVI_N_TMDS_BUFFERS=${NEO_TMDS_BUFFERS} NEO_UART_RX=${NEO_UART_RX} NEO_USBS_RX=${NEO_USBS_RX}
    PICO_TIME_DEFAULT_ALARM_POOL_MAX_TIMERS=${NEO_ALARMS} NEO_MSC_MAXLUN=${NEO_MSC_MAXLUN}
    NEO_STICK_TIMEOUT=${NEO_STICK_TIMEOUT})

# To change the default serial config for all apps, pass e.g.
#   cmake -DDVI_DEFAULT_SERIAL_CONFIG=pimoroni_demo_hdmi_cfg ..
# then rebuild. This is applied via target_compile_definitions on each app
# individually.
set(DVI_DEFAULT_SERIAL_CONFIG "pico_sock_cfg" CACHE STRING
    "Select a default pin configuration from common_dvi_pin_configs.h")

include_directories(
    include
    common/include
)

if(DEFINED ENV{PICO_DVI_PATH})
    set(picodvi_SOURCE_DIR $ENV{PICO_DVI_PATH})
else()
    FetchContent_Declare(
        PicoDVI
        GIT_REPOSITORY https://github.com/Wren6991/PicoDVI
        GIT_TAG        dccd738bfa9af75badcb32acde3e41bd6a3fa30a # master on 01/08/2026, the version builds were using
    )
    FetchContent_MakeAvailable(PicoDVI)
endif()
# Built in this build's own directory : only the sources are shared by the SD card and USB builds.
add_subdirectory(${picodvi_SOURCE_DIR}/software/libdvi ${CMAKE_BINARY_DIR}/_deps/picodvi-build)

add_library(fatfs INTERFACE)
# Keep the existing FatFs R0.15 sources/configuration: TinyUSB 0.21 no longer
# bundles FatFs. This isolates the USB host upgrade from filesystem changes.
target_sources(fatfs INTERFACE
    ${CMAKE_CURRENT_LIST_DIR}/lib/fatfs/source/ff.c
    ${CMAKE_CURRENT_LIST_DIR}/lib/fatfs/source/ffsystem.c
    ${CMAKE_CURRENT_LIST_DIR}/lib/fatfs/source/ffunicode.c
)
target_include_directories(fatfs INTERFACE ${CMAKE_CURRENT_LIST_DIR}/lib/fatfs/source/)

add_subdirectory(sources)

pico_enable_stdio_usb(firmware 0)
pico_enable_stdio_uart(firmware 0)
