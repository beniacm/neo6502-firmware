add_executable(firmware)

set(STORAGE_TYPE "USB" CACHE STRING "Sets your storage type. Can be USB or SDCARD.")

if (DEFINED ENV{PICO_FATFS_PATH})
    set(no-os-fatfs-sd-spi-rpi-pico_SOURCE_DIR $ENV{PICO_FATFS_PATH})
else()
    FetchContent_Declare(
        no-OS-FatFS-SD-SPI-RPi-Pico
        GIT_REPOSITORY https://github.com/carlk3/no-OS-FatFS-SD-SPI-RPi-Pico.git
        GIT_TAG        bbccc5d2deea09e128e2576ef35f72b473c5ba5f # just the latest on 30/01/2024
    )
    FetchContent_MakeAvailable(no-OS-FatFS-SD-SPI-RPi-Pico)
endif()

pico_generate_pio_header(firmware ${CMAKE_CURRENT_LIST_DIR}/system/sm0_memory_emulation_with_clock.pio)

add_definitions(-Wno-error=unused-variable)

set(COMMONSRC "../common/sources/interface")

file(GLOB PADSOURCES "hardware/gamepads/*.cpp")
file(GLOB COMMONSOURCES "${COMMONSRC}/*.cpp")

target_sources(firmware PRIVATE main.cpp
    #
    #       Common ${COMMONSRC} routines
    #
    ${COMMONSOURCES}
    #
    #       Hardware sources
    #
    hardware/dvi_320x240x256.cpp hardware/text/text_kernel.S hardware/text/text_setup.c hardware/tmds_line_lut.S
    hardware/layers/layers.c hardware/layers/lay_kernel.S hardware/layers/lay_copper.S hardware/layers/tmds_pairs.c
    hardware/layers/lay8.c hardware/layers/lay8_kernel.S
    hardware/usbdriver.cpp  hardware/timer.cpp  hardware/sound.cpp
    hardware/fileimplementation.cpp hardware/flashstore.cpp hardware/tick.cpp hardware/serial.cpp hardware/ports.cpp hardware/usbserial.cpp hardware/pclink.cpp
    hardware/GamepadController.cpp ${PADSOURCES} hardware/cxxruntime.cpp hardware/buildinfo.cpp hardware/rescue.cpp
    ${COMMONSRC}/strtod.c hardware/heap.c

    #
    #       CPU type (pretty much permanently PIO now)
    #
    system/processor_pio.cpp
    #system/processor_bitbang.cpp
)

if(STORAGE_TYPE STREQUAL "USB")
    message("Building for USB Storage")
    add_definitions(-DUSBKEY_STORAGE=1)
    target_sources(firmware PRIVATE hardware/storage/usb_storage.cpp )
    target_link_libraries(firmware fatfs)
    target_link_options(firmware PRIVATE "LINKER:--wrap=msch_xfer_cb")   # a stick transfer's stages (usb_storage.cpp)
elseif(STORAGE_TYPE STREQUAL "SDCARD")
    message("Building for SDCARD Storage")
    target_sources(firmware PRIVATE hardware/storage/sdcard_storage.cpp )
    target_link_libraries(firmware FatFs_SPI)
    add_subdirectory(${no-os-fatfs-sd-spi-rpi-pico_SOURCE_DIR}/FatFs_SPI ${CMAKE_BINARY_DIR}/_deps/fatfs-build) # this build's own directory
else()
    message(FATAL_ERROR "You need to set STORAGE_TYPE!")
endif()

target_compile_definitions(firmware
    PRIVATE PICO
    PRIVATE PICO_FLASH_SPI_CLKDIV=4
    PRIVATE PICO_DIVIDER_IN_RAM=1           # the DVI interrupt divides, also while flash is written
)

# boot2_generic_03h.S moved from rp2_common to rp2040 in Pico SDK 2.x
if(EXISTS ${PICO_SDK_PATH}/src/rp2040/boot_stage2/boot2_generic_03h.S)
    set(BOOT2_SOURCE ${PICO_SDK_PATH}/src/rp2040/boot_stage2/boot2_generic_03h.S)
else()
    set(BOOT2_SOURCE ${PICO_SDK_PATH}/src/rp2_common/boot_stage2/boot2_generic_03h.S)
endif()
pico_define_boot_stage2(firmware_boot2 ${BOOT2_SOURCE})

target_compile_definitions(firmware_boot2 PRIVATE
	PICO_FLASH_SPI_CLKDIV=4
	PICO_FLASH_SIZE_BYTES=2097152
)

pico_set_boot_stage2(firmware firmware_boot2)

target_link_libraries(firmware
    hardware_pio
    hardware_flash
    pico_stdlib
    pico_multicore
    pico_unique_id
    pico_util
    pico_mem_ops
    hardware_i2c
    hardware_adc
    hardware_spi
    libdvi
    tinyusb_host
    tinyusb_device
)

target_link_options(firmware PRIVATE
    "LINKER:--wrap=interp_save"
    "LINKER:--wrap=interp_restore"
)

target_compile_definitions(firmware PRIVATE HDA_STEREO=1)             # sound over HDMI: left and right
target_compile_definitions(firmware PRIVATE PICO_CORE1_STACK_SIZE=0x3C0)
if(NEO_HDMI_SOUND)
    target_sources(firmware PRIVATE hardware/hdmi/hdmi_sound.c hardware/hdmi/hda_lists.c hardware/hdmi/hda.c hardware/hdmi/hda_kernel.S)
endif()

# The heap: what the linker must leave after .bss, so a firmware without it does not link.
# Its only user is dvi_init at start: 3 line buffers of 3840 and 4 queues of 36 bytes, with
# 8 bytes of each block's header (heap.c) 11,736 bytes; 12,032 leaves 296 over. Without
# NEO_OWN_STRTOD the library's strtod keeps up to some 6.9 KB more on the heap (measured).
# (NEO_TMDS_BUFFERS line buffers of 3848 with the header.)
math(EXPR NEO_HEAP "${NEO_TMDS_BUFFERS} * 3848 + 4 * 48 + 296")
if(NOT NEO_OWN_STRTOD)
    math(EXPR NEO_HEAP "${NEO_HEAP} + 7168")
endif()
target_compile_definitions(firmware PRIVATE PICO_HEAP_SIZE=${NEO_HEAP})   # (in scratch X, with the text kernel)
if(HIRES_STATS)                         # cmake -DHIRES_STATS=1: line timing in the picture (mode 9: registers +24)
    target_compile_definitions(firmware PRIVATE HIRES_STATS=1)
endif()

# PicoDVI's vertical repeat as a variable (320x240 or 640x480 while running):
# include/system/dvi_repeat.h is forced into its dvi.c, which stays unchanged.
set_source_files_properties(${picodvi_SOURCE_DIR}/software/libdvi/dvi.c PROPERTIES
    COMPILE_OPTIONS "-include;${CMAKE_CURRENT_LIST_DIR}/../include/system/dvi_repeat.h")

# The C++ unwinder in flash, not in RAM (3 KB): our default_text_excludes.incl before the SDK's.
# NEO_CODE_TO_FLASH: code marked for RAM that only flash code calls goes to flash (linker/);
# off, as before (linker_ram/).
if(NEO_CODE_TO_FLASH AND NEO_HOST_IRQ_FLASH)
    set_property(TARGET firmware APPEND PROPERTY PICO_TARGET_LINKER_SCRIPT_OVERRIDE_PATHS ${CMAKE_CURRENT_LIST_DIR}/linker)
elseif(NEO_CODE_TO_FLASH)                # the same, with TinyUSB's host interrupt code in RAM
    set_property(TARGET firmware APPEND PROPERTY PICO_TARGET_LINKER_SCRIPT_OVERRIDE_PATHS ${CMAKE_CURRENT_LIST_DIR}/linker_hostram)
else()
    set_property(TARGET firmware APPEND PROPERTY PICO_TARGET_LINKER_SCRIPT_OVERRIDE_PATHS ${CMAKE_CURRENT_LIST_DIR}/linker_ram)
endif()
# NEO_PCL_OVERLAY: the USB device side's RAM code and data at the same addresses as the USB
# host side's data (linker_pcl/section_default_data.incl, pclink.cpp).
if(NEO_PCL_OVERLAY)
    pico_add_linker_script_override_path(firmware ${CMAKE_CURRENT_LIST_DIR}/linker_pcl FILES section_default_data.incl)
endif()

target_include_directories(firmware PUBLIC ${CMAKE_CURRENT_LIST_DIR} ${CMAKE_CURRENT_LIST_DIR}/hardware)
pico_add_extra_outputs(firmware)

add_custom_target(upload
    COMMAND openocd -f interface/cmsis-dap.cfg -f target/rp2040.cfg -c "adapter speed 5000" -c "program firmware.elf verify reset exit"
    WORKING_DIRECTORY ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}
    COMMENT "Upload via picoprobe..."
)

add_custom_target(reset
    COMMAND openocd -f interface/cmsis-dap.cfg -f target/rp2040.cfg -c "adapter speed 5000" -c "init" -c "reset run" -c "exit"
    WORKING_DIRECTORY ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}
    COMMENT "Reset via picoprobe..."
)

add_dependencies(upload firmware)

# NEO_SELFHEAL, NEO_RESCUE (rescue.cpp): the firmware's own watchdog resets, reboots and boot
# loader calls first switch off the watch; panics are caught; TinyUSB's class drivers and
# control requests leave marks of how far the USB start got
if(NEO_SELFHEAL OR NEO_RESCUE)
    target_link_options(firmware PRIVATE "LINKER:--wrap=rom_reset_usb_boot" "LINKER:--wrap=watchdog_enable"
        "LINKER:--wrap=watchdog_reboot" "LINKER:--wrap=panic" "LINKER:--wrap=hcd_setup_send"
        "LINKER:--wrap=hub_open" "LINKER:--wrap=hidh_open" "LINKER:--wrap=cdch_open" "LINKER:--wrap=msch_open"
        "LINKER:--wrap=hub_set_config" "LINKER:--wrap=hidh_set_config" "LINKER:--wrap=cdch_set_config"
        "LINKER:--wrap=msch_set_config" "LINKER:--wrap=hcd_port_reset" "LINKER:--wrap=irq_add_shared_handler"
        "LINKER:--wrap=irq_remove_handler")
endif()
