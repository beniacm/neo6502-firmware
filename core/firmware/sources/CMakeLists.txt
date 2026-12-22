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
    hardware/hdmi/hdmi_sound.c hardware/hdmi/hda_lists.c hardware/hdmi/hda.c hardware/hdmi/hda_kernel.S
    hardware/usbdriver.cpp  hardware/timer.cpp  hardware/sound.cpp
    hardware/fileimplementation.cpp hardware/flashstore.cpp hardware/tick.cpp hardware/serial.cpp hardware/ports.cpp hardware/usbserial.cpp hardware/pclink.cpp
    hardware/GamepadController.cpp ${PADSOURCES} hardware/cxxruntime.cpp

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
target_compile_definitions(firmware PRIVATE PICO_CORE1_STACK_SIZE=0x3C0)   # (in scratch X, with the text kernel)
if(HIRES_STATS)                         # cmake -DHIRES_STATS=1: line timing in the picture (mode 9: registers +24)
    target_compile_definitions(firmware PRIVATE HIRES_STATS=1)
endif()

# PicoDVI's vertical repeat as a variable (320x240 or 640x480 while running):
# include/system/dvi_repeat.h is forced into its dvi.c, which stays unchanged.
set_source_files_properties(${picodvi_SOURCE_DIR}/software/libdvi/dvi.c PROPERTIES
    COMPILE_OPTIONS "-include;${CMAKE_CURRENT_LIST_DIR}/../include/system/dvi_repeat.h")

# The C++ unwinder in flash, not in RAM (3 KB): our default_text_excludes.incl before the SDK's.
set_property(TARGET firmware APPEND PROPERTY PICO_TARGET_LINKER_SCRIPT_OVERRIDE_PATHS ${CMAKE_CURRENT_LIST_DIR}/linker)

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
