cmake_minimum_required(VERSION 3.13)

set(BOARD "FRUGAL" CACHE STRING "Select the board type (FRUGAL, DELUXE)")
set_property(CACHE BOARD PROPERTY STRINGS FRUGAL DELUXE)
set(FLASH_SIZE "2M" CACHE STRING "Flash size (use 2M or 16M)")
set_property(CACHE FLASH_SIZE PROPERTY STRINGS 2M 16M)
option(USE_PICO_W "Enable Pico W WiFi cloud file support" OFF)


set(SRC_ROOT ${CMAKE_SOURCE_DIR}/src)
set(EXTERNAL_ROOT ${CMAKE_SOURCE_DIR}/external)
set(SCRIPTS_ROOT ${CMAKE_SOURCE_DIR}/scripts)

set(PICO_BOARD_HEADER_DIRS ${SRC_ROOT})
if(USE_PICO_W)
    set(PICO_BOARD pico_w)
else()
    set(PICO_BOARD board)
endif()
set(PICO_SDK_PATH "${EXTERNAL_ROOT}/pico-sdk")
include(${PICO_SDK_PATH}/external/pico_sdk_import.cmake)
project(mzpico C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)
set(PICO_BOARD_HEADER_DIRS ${CMAKE_SOURCE_DIR})
set(GEN_MZF_SCRIPT ${SCRIPTS_ROOT}/gen_mzf_array.py)

if(FLASH_SIZE STREQUAL "2M")
    set(FLASH_SIZE_BYTES 2097152)
    # 896 KB firmware / 1152 KB flash:/ (a 1 MB RAM disk image plus room).
    # Was 1 MB / 1 MB until v0.6.0: a 2M volume from an older release does
    # not mount and needs mzpico_format_2m once.
    set(MZPICO_FS_BASE 0xE0000)
elseif(FLASH_SIZE STREQUAL "16M")
    set(FLASH_SIZE_BYTES 16777216)
    set(MZPICO_FS_BASE 0x100000)   # the original boundary; 15 MB of flash:/
    # A 16 MB module is by definition a third-party board (genuine Pico
    # boards ship 2 MB Winbond flash): assume clone-grade crystal and flash
    # and derate accordingly (see board.h). Global, not per-target: the
    # SDK's boot_stage2 and hardware_xosc objects must see it too.
    add_compile_definitions(MZPICO_THIRD_PARTY_16M=1)
else()
    message(FATAL_ERROR "Invalid FLASH_SIZE value. Use one of: 2M, 16M")
endif()

message(STATUS "Board type: ${BOARD}")
message(STATUS "Flash size selected: ${FLASH_SIZE}")
# Flash offset of the flash_fs storage region = the firmware size limit.
# Global: the firmware, the formatter and the link guard must agree.
add_compile_definitions(MZPICO_FS_BASE=${MZPICO_FS_BASE})
message(STATUS "Firmware region / flash:/ starts at: ${MZPICO_FS_BASE}")
message(STATUS "Pico W WiFi support: ${USE_PICO_W}")

if(USE_PICO_W AND FLASH_SIZE STREQUAL "16M")
    message(WARNING
        "16M + Pico W leaves only ~70KB of heap (the 16M flash map costs "
        "60KB of RAM, WiFi another ~60KB): the default device set does not "
        "fit. Trim mzpico.ini (e.g. file-backed pico_rd, no ramdisk) - see "
        "docs/configuration.md#ram-budget. Devices whose buffers do not "
        "fit are skipped at boot.")
endif()

add_subdirectory(${EXTERNAL_ROOT}/manager)

# Generate embedded-MZF headers into the build tree, not src/: a shared
# source-dir location let one build directory's artifacts (built with
# whatever z88dk happened to be installed) leak into every other build.
set(GENERATED_MZF_DIR ${CMAKE_BINARY_DIR}/generated_mzf)
file(MAKE_DIRECTORY ${GENERATED_MZF_DIR})

set(GENERATED_HEADERS "")
# Setup and BASIC are kept packed in flash and unpacked while served (#73,
# src/inflate.c). Menu and explorer stay plain: they can be the SRAM card's
# image, which is read where it lies in flash (the menu at every power-up).
# BASIC is not built here: src/mzf_basic.hpp.
foreach(MZF_FILE ${MZF_FILES} ${SRC_ROOT}/mzf_basic.hpp)
    get_filename_component(MZF_NAME ${MZF_FILE} NAME_WE)   # e.g. explorer.mzf -> explorer
    string(REGEX REPLACE "^mzf_" "" MZF_NAME ${MZF_NAME})
    set(HEADER_FILE ${GENERATED_MZF_DIR}/emb_${MZF_NAME}.hpp)
    list(APPEND GENERATED_HEADERS ${HEADER_FILE})
    set(MZF_PACK "")
    if(MZF_NAME STREQUAL "setup" OR MZF_NAME STREQUAL "basic")
        set(MZF_PACK --pack)
    endif()

    add_custom_command(
        OUTPUT ${HEADER_FILE}
        COMMAND ${CMAKE_COMMAND} -E echo "Generating header from ${MZF_FILE}"
        COMMAND ${GEN_MZF_SCRIPT}
                ${MZF_FILE} ${HEADER_FILE} ${MZF_PACK}
        # The script too: a generator change (v0.6.0's inline constexpr)
        # must regenerate the headers in existing build directories
        DEPENDS ${MZF_FILE} ${GEN_MZF_SCRIPT}
        VERBATIM
    )
endforeach()

add_custom_target(generate_mzf_headers ALL DEPENDS ${GENERATED_HEADERS})
add_dependencies(generate_mzf_headers build_explorer build_menu build_setup)

# Initialize the Raspberry Pi Pico SDK
pico_sdk_init()

add_subdirectory(${EXTERNAL_ROOT}/fatfs-sdk/src build)
add_subdirectory(${SRC_ROOT}/byte_source)
add_executable(mzpico)

# ---- Version tagging (passed via -DVERSION=tag) ----
if(DEFINED VERSION)
    set(VERSION_TAG "${VERSION}")
    message(STATUS "Firmware version: ${VERSION_TAG}")
else()
    set(VERSION_TAG "")
    message(STATUS "Firmware version: (none)")
endif()

add_dependencies(mzpico generate_mzf_headers)
target_compile_definitions(mzpico PRIVATE MZPICO_VERSION="${VERSION_TAG}")
# Development (#95): the web interface's calls under /api/v1 while they have
# no login yet (#89). They tell anyone on the network what is on the card.
option(WEB_DEV "Development: /api/v1 without a login (Pico W)" OFF)
if(WEB_DEV)
    target_compile_definitions(mzpico PRIVATE WEB_DEV=1)
endif()
option(UNICARD_TRACE "Diagnostic: trace the unicard protocol to sd:/unicard.log" OFF)
if(UNICARD_TRACE)
    target_compile_definitions(mzpico PRIVATE UNICARD_TRACE=1)
endif()

string(TOLOWER ${BOARD} BOARD_L)
string(TOLOWER ${FLASH_SIZE} FLASH_L)

set(_MZPICO_OUT "mzpico_${BOARD_L}_${FLASH_L}")
if(USE_PICO_W)
    set(_MZPICO_OUT "${_MZPICO_OUT}_w")
endif()
if(VERSION_TAG)
    set(_MZPICO_OUT "${_MZPICO_OUT}_${VERSION_TAG}")
endif()
set_target_properties(mzpico PROPERTIES OUTPUT_NAME "${_MZPICO_OUT}")

target_compile_definitions(mzpico PRIVATE BOARD_${BOARD})
if(DEFINED VERSION)
    target_compile_definitions(mzpico PRIVATE FW_VERSION=\"${VERSION}\")
endif()

target_compile_definitions(mzpico PRIVATE
    PICO_FLASH_SIZE_BYTES=${FLASH_SIZE_BYTES}
    # A failed malloc must return NULL, not panic: the SDK default
    # (PICO_MALLOC_PANIC=1) dies INSIDE malloc, before the out-of-RAM
    # checks in the device configs (which skip the device and keep
    # booting) can ever run. A panic is invisible here anyway - device
    # mode has no console.
    PICO_MALLOC_PANIC=0
    # The core stacks. Each core owns a whole 4 KB scratch bank (core 1
    # SCRATCH_X, core 0 SCRATCH_Y): the SDK starts both stacks at the top of
    # their bank whatever the size says, so 4 KB is what they always had -
    # the SDK default of 0x800 only RESERVED half of each. Declared in
    # full, the link fails if anything else is ever placed in a scratch
    # bank, and __StackBottom/__StackOneBottom (src/core_stack.c) are the
    # real low ends.
    PICO_STACK_SIZE=0x1000
    PICO_CORE1_STACK_SIZE=0x1000
)

# Generate PIO header from PIO source
pico_generate_pio_header(mzpico ${SRC_ROOT}/bus_io.pio)
pico_generate_pio_header(mzpico ${SRC_ROOT}/i2s_audio.pio)

# The signature of a firmware file (src/fw_sign.cpp): the few files of the SDK's
# mbedtls that needs, with a configuration of their own
set(MBEDTLS_ROOT ${PICO_SDK_PATH}/lib/mbedtls)
set(MBEDTLS_SOURCES "")
foreach(F sha256 ecdsa ecp ecp_curves bignum bignum_core platform_util constant_time asn1parse asn1write)
    list(APPEND MBEDTLS_SOURCES ${MBEDTLS_ROOT}/library/${F}.c)
endforeach()
target_include_directories(mzpico PRIVATE ${MBEDTLS_ROOT}/include)
target_compile_definitions(mzpico PRIVATE MBEDTLS_CONFIG_FILE="fw_mbedtls.h")

# For test builds only: other public keys than src/fw_keys.inc, another server
# than api.mzpico.com (docs/design/firmware-update.md, "Trying it out")
set(FW_KEYS "" CACHE FILEPATH "Test builds: file with the public keys for firmware signatures")
set(FW_SERVER "" CACHE STRING "Test builds: HOST:PORT of the firmware update server")
if(FW_KEYS)
    message(WARNING "Firmware signatures are checked with the keys in ${FW_KEYS}: a test build")
    target_compile_definitions(mzpico PRIVATE FW_KEYS_FILE="${FW_KEYS}")
endif()
if(FW_SERVER)
    message(WARNING "Firmware updates come from ${FW_SERVER}: a test build")
    string(REPLACE ":" ";" _FW_SERVER "${FW_SERVER}")
    list(GET _FW_SERVER 0 _FW_HOST)
    list(GET _FW_SERVER 1 _FW_PORT)
    target_compile_definitions(mzpico PRIVATE FW_HOST="${_FW_HOST}" FW_PORT=${_FW_PORT})
endif()

target_sources(mzpico PUBLIC
    ${SRC_ROOT}/main.cpp
    ${SRC_ROOT}/device.cpp
    ${SRC_ROOT}/file.cpp
    ${SRC_ROOT}/cloud_fs.cpp
    ${SRC_ROOT}/rest_api.cpp
    ${SRC_ROOT}/net_relay.cpp
    ${SRC_ROOT}/heap_diag.c
    ${SRC_ROOT}/core_stack.c
    ${SRC_ROOT}/card_info.cpp
    ${SRC_ROOT}/fw_mark.cpp
    ${SRC_ROOT}/fw_image.cpp
    ${SRC_ROOT}/fw_session.cpp
    ${SRC_ROOT}/fw_lba.cpp
    ${SRC_ROOT}/fw_sign.cpp
    ${SRC_ROOT}/fw_fetch.cpp
    ${SRC_ROOT}/piece_file.cpp
    ${SRC_ROOT}/receive.cpp
    ${SRC_ROOT}/receive_env.cpp
    ${SRC_ROOT}/setup_page_receive.cpp
    ${SRC_ROOT}/mz_devices/unicard_receive.cpp
    ${MBEDTLS_SOURCES}
    ${SRC_ROOT}/fw_install.c
    ${SRC_ROOT}/fw_update.cpp
    ${SRC_ROOT}/setup_page_update.cpp
    ${SRC_ROOT}/mz_devices/unicard_update.cpp
    ${SRC_ROOT}/clock.cpp
    ${SRC_ROOT}/tz.c
    ${SRC_ROOT}/ini_catalog.cpp
    ${SRC_ROOT}/setup_form.cpp
    ${SRC_ROOT}/setup_changes.cpp
    ${SRC_ROOT}/setup_page_config.cpp
    ${SRC_ROOT}/setup_picker.cpp
    ${SRC_ROOT}/setup_page_drives.cpp
    ${SRC_ROOT}/setup_page_ramdisks.cpp
    ${SRC_ROOT}/setup_page_ramdisks_env.cpp
    ${SRC_ROOT}/setup_page_menu.cpp
    ${SRC_ROOT}/ini_edit.cpp
    ${SRC_ROOT}/ini_move.cpp
    ${SRC_ROOT}/setup_page_sram.cpp
    ${SRC_ROOT}/setup_page_sram_env.cpp
    ${SRC_ROOT}/dev_ports.cpp
    ${SRC_ROOT}/dev_ports_check.cpp
    ${SRC_ROOT}/mz_devices/setup_drives_live.cpp
    ${SRC_ROOT}/ini_check.cpp
    ${SRC_ROOT}/ini_check_run.cpp
    ${SRC_ROOT}/ini_check_env.cpp
    ${SRC_ROOT}/http_utils.c
    ${SRC_ROOT}/config.cpp
    ${SRC_ROOT}/i2s_audio.cpp
    ${SRC_ROOT}/mz_devices.cpp
    ${SRC_ROOT}/mz_devices/qd.cpp
    ${SRC_ROOT}/mz_devices/unicard.cpp
    ${SRC_ROOT}/mz_devices/unicard_net.cpp
    ${SRC_ROOT}/mz_devices/unicard_draft.cpp
    ${SRC_ROOT}/mz_devices/unicard_wifi.cpp
    ${SRC_ROOT}/mz_devices/unicard_web.cpp
    ${SRC_ROOT}/wifi_secret.cpp
    ${SRC_ROOT}/mz_devices/fdc.cpp
    ${SRC_ROOT}/mz_devices/sramdisk.cpp
    ${SRC_ROOT}/mz_devices/ramdisk.cpp
    ${SRC_ROOT}/mz_devices/cow_store.cpp
    ${SRC_ROOT}/mz_devices/cow_resolve.cpp
    ${SRC_ROOT}/mz_devices/cow_image.cpp
    ${SRC_ROOT}/mz_devices/cow_disk.cpp
    ${SRC_ROOT}/mz_devices/pico_rd.cpp
    ${SRC_ROOT}/mz_devices/sn76489.cpp
    ${SRC_ROOT}/mz_devices/ctc.cpp
    ${SRC_ROOT}/mem_snoop.cpp
    ${EXTERNAL_ROOT}/iniparser/src/iniparser.c
    ${EXTERNAL_ROOT}/iniparser/src/dictionary.c
    ${SRC_ROOT}/bus_io.pio
    ${SRC_ROOT}/i2s_audio.pio
    ${SRC_ROOT}/msc_disk.c
    ${SRC_ROOT}/usb_descriptors.c
    ${SRC_ROOT}/hw_config.c
    ${SRC_ROOT}/fatfs_disk.c
    ${SRC_ROOT}/flash_fs.c
    ${SRC_ROOT}/fatfs_glue.c
    ${SRC_ROOT}/inflate.c
    ${BYTE_SOURCE_SOURCES}
)

# The INICHECK test-parse runs once per "Restart the card": size, not speed
set_source_files_properties(${SRC_ROOT}/ini_check.cpp ${SRC_ROOT}/ini_check_run.cpp
    PROPERTIES COMPILE_OPTIONS "-Os")

target_include_directories(mzpico PUBLIC
    ${GENERATED_MZF_DIR}
    ${SRC_ROOT}
    ${SRC_ROOT}/byte_source
    ${SRC_ROOT}/mz_devices
    ${EXTERNAL_ROOT}/iniparser/src
    ${EXTERNAL_ROOT}/fatfs-sdk/src/ff15/source/
)

# Link with required libraries
target_link_libraries(mzpico
    pico_stdlib
    hardware_rtc
    hardware_pio
    hardware_irq
    hardware_flash
    pico_multicore
    tinyusb_device
    no-OS-FatFS-SD-SDIO-SPI-RPi-Pico
)


if(USE_PICO_W)
    # Polling architecture (we will poll on core1)
    # The network library for size: 14 KB of the Pico W image, which is nearly full
    file(GLOB_RECURSE LWIP_SOURCES ${PICO_SDK_PATH}/lib/lwip/src/*.c)
    set_source_files_properties(${LWIP_SOURCES} PROPERTIES COMPILE_OPTIONS "-Os")
    target_link_libraries(mzpico pico_cyw43_arch_lwip_poll pico_lwip_http pico_lwip_sntp pico_lwip_mdns)
    target_compile_definitions(mzpico PRIVATE USE_PICO_W PICO_CYW43_ARCH_POLL)
    # The WiFi chip's firmware packed (#72): 82 KB of flash. The SDK's
    # cyw43_ll.c is replaced by a generated copy that unpacks each block of
    # the upload (scripts/gen_cyw43_fw.py, src/wifi_fw.c)
    set(CYW43_LL_SDK ${PICO_SDK_PATH}/lib/cyw43-driver/src/cyw43_ll.c)
    set(CYW43_FW_SDK ${PICO_SDK_PATH}/lib/cyw43-driver/firmware/w43439A0_7_95_49_00_combined.h)
    set(CYW43_GEN_DIR ${CMAKE_BINARY_DIR}/generated_cyw43)
    add_custom_command(
        OUTPUT ${CYW43_GEN_DIR}/cyw43_ll_packed.c ${CYW43_GEN_DIR}/mzpico_cyw43_fw.h
        COMMAND ${SCRIPTS_ROOT}/gen_cyw43_fw.py ${CYW43_FW_SDK} ${CYW43_LL_SDK} ${CYW43_GEN_DIR}
        DEPENDS ${CYW43_FW_SDK} ${CYW43_LL_SDK} ${SCRIPTS_ROOT}/gen_cyw43_fw.py
        VERBATIM
    )
    set_source_files_properties(${CYW43_LL_SDK} PROPERTIES HEADER_FILE_ONLY TRUE)
    target_sources(mzpico PRIVATE ${CYW43_GEN_DIR}/cyw43_ll_packed.c ${SRC_ROOT}/wifi_fw.c)
    # The web interface's page: web/index.html minified and gzipped into an
    # array (the build stops over 30 KB packed)
    set(WEB_GEN_DIR ${CMAKE_BINARY_DIR}/generated_web)
    add_custom_command(
        OUTPUT ${WEB_GEN_DIR}/web_page.hpp
        COMMAND ${CMAKE_COMMAND} -E make_directory ${WEB_GEN_DIR}
        COMMAND ${SCRIPTS_ROOT}/gen_web_page.py ${CMAKE_SOURCE_DIR}/web/index.html ${WEB_GEN_DIR}/web_page.hpp
        DEPENDS ${CMAKE_SOURCE_DIR}/web/index.html ${SCRIPTS_ROOT}/gen_web_page.py
        VERBATIM
    )
    add_custom_target(mzpico_web_page DEPENDS ${WEB_GEN_DIR}/web_page.hpp)
    add_dependencies(mzpico mzpico_web_page)
    target_include_directories(mzpico PRIVATE ${WEB_GEN_DIR})
    # jobs for core 1 and the snapshot (the web interface): Pico W only
    target_sources(mzpico PRIVATE ${SRC_ROOT}/web_job.cpp ${SRC_ROOT}/web_snap.cpp ${SRC_ROOT}/web_auth.cpp)
    set_source_files_properties(${SRC_ROOT}/web_job.cpp ${SRC_ROOT}/web_snap.cpp ${SRC_ROOT}/web_auth.cpp PROPERTIES COMPILE_OPTIONS "-Os")
    target_include_directories(mzpico PRIVATE ${CYW43_GEN_DIR})
    # Built for size like the rest of the WiFi driver (#71): the generated
    # file takes the place of the SDK's cyw43_ll.c, which the driver glob
    # further down names but which is no longer compiled
    set_source_files_properties(${CYW43_GEN_DIR}/cyw43_ll_packed.c ${SRC_ROOT}/wifi_fw.c
        PROPERTIES COMPILE_OPTIONS "-Os")
    # the scrambled WiFi password (src/wifi_secret.cpp): board ID, nonce
    target_link_libraries(mzpico pico_unique_id pico_rand)
endif()

set_source_files_properties(
    ${EXTERNAL_ROOT}/fatfs-sdk/src/src/glue.c
    PROPERTIES HEADER_FILE_ONLY TRUE
)

# The Settings forms run once per key press on the Z80: size matters, speed
# does not (std::string/vector code is twice as big at the Release -O3)
set_source_files_properties(
    ${SRC_ROOT}/inflate.c
    ${SRC_ROOT}/setup_form.cpp
    ${SRC_ROOT}/setup_changes.cpp
    ${SRC_ROOT}/setup_page_config.cpp
    ${SRC_ROOT}/setup_page_update.cpp
    ${SRC_ROOT}/mz_devices/unicard_update.cpp
    ${SRC_ROOT}/fw_session.cpp
    ${SRC_ROOT}/fw_image.cpp
    ${SRC_ROOT}/fw_sign.cpp
    ${SRC_ROOT}/fw_fetch.cpp
    ${SRC_ROOT}/piece_file.cpp
    ${SRC_ROOT}/receive.cpp
    ${SRC_ROOT}/rest_api.cpp
    ${SRC_ROOT}/setup_page_receive.cpp
    ${SRC_ROOT}/mz_devices/unicard_receive.cpp
    ${MBEDTLS_SOURCES}
    ${SRC_ROOT}/setup_picker.cpp
    ${SRC_ROOT}/setup_page_drives.cpp
    ${SRC_ROOT}/mz_devices/setup_drives_live.cpp
    ${SRC_ROOT}/setup_page_ramdisks.cpp
    ${SRC_ROOT}/setup_page_menu.cpp
    ${SRC_ROOT}/ini_edit.cpp
    ${SRC_ROOT}/ini_move.cpp
    ${SRC_ROOT}/setup_page_sram.cpp
    ${SRC_ROOT}/wifi_secret.cpp
    ${SRC_ROOT}/mz_devices/unicard_draft.cpp
    ${SRC_ROOT}/mz_devices/unicard_wifi.cpp
    ${SRC_ROOT}/mz_devices/unicard_web.cpp
    PROPERTIES COMPILE_OPTIONS "-Os"
)

# Flash space (#71): code that is not on the Z80 bus path is built for size.
# The Release default -O3 roughly doubles filesystem, driver and mount code
# (a whole-image -Os build is 134 KB smaller). NOT in this list, on purpose:
# device.cpp (listen_loop), mz_devices.cpp, the device files with port
# handlers, the RAM byte sources, mem_snoop, i2s_audio, the flash installer,
# and the SD card's inner loops (crc.c, my_spi.c).
# The handlers CALL into this list, always with the Z80 held by EXWAIT:
# FatFS (one f_read per byte on the Unicard data port), the folder mounts
# (QDDirSource::wrDataEvent per written byte, the commit engines). Slower
# there means a longer wait state, never a missed bus cycle.
set(FATFS_SD_ROOT ${EXTERNAL_ROOT}/fatfs-sdk/src)
file(GLOB CYW43_DRIVER_SOURCES
    ${PICO_SDK_PATH}/lib/cyw43-driver/src/*.c
    ${PICO_SDK_PATH}/src/rp2_common/pico_cyw43_driver/*.c
    ${PICO_SDK_PATH}/src/rp2_common/pico_cyw43_arch/*.c)
file(GLOB_RECURSE TINYUSB_SOURCES ${PICO_SDK_PATH}/lib/tinyusb/src/*.c)
set_source_files_properties(
    ${FATFS_SD_ROOT}/ff15/source/ff.c
    ${FATFS_SD_ROOT}/ff15/source/ffunicode.c
    ${FATFS_SD_ROOT}/sd_driver/sd_card.c
    ${FATFS_SD_ROOT}/sd_driver/SDIO/rp2040_sdio.c
    ${FATFS_SD_ROOT}/sd_driver/SDIO/sd_card_sdio.c
    ${FATFS_SD_ROOT}/sd_driver/SPI/sd_card_spi.c
    ${FATFS_SD_ROOT}/sd_driver/SPI/sd_spi.c
    ${FATFS_SD_ROOT}/src/crash.c
    ${FATFS_SD_ROOT}/src/f_util.c
    ${FATFS_SD_ROOT}/src/my_debug.c
    ${FATFS_SD_ROOT}/src/my_rtc.c
    ${FATFS_SD_ROOT}/src/util.c
    ${CYW43_DRIVER_SOURCES}
    ${TINYUSB_SOURCES}
    ${PICO_SDK_PATH}/src/rp2_common/pico_printf/printf.c
    ${PICO_SDK_PATH}/src/rp2_common/pico_stdio_usb/stdio_usb.c
    ${EXTERNAL_ROOT}/iniparser/src/iniparser.c
    ${EXTERNAL_ROOT}/iniparser/src/dictionary.c
    ${SRC_ROOT}/byte_source/fdc_dir_source.cpp
    ${SRC_ROOT}/byte_source/qd_dir_source.cpp
    ${SRC_ROOT}/byte_source/mzf_sram_file_source.cpp
    ${SRC_ROOT}/byte_source/sharpmz_ascii.c
    ${SRC_ROOT}/mz_devices/cow_image.cpp
    ${SRC_ROOT}/mz_devices/cow_resolve.cpp
    ${SRC_ROOT}/mz_devices/unicard_net.cpp
    ${SRC_ROOT}/net_relay.cpp
    ${SRC_ROOT}/cloud_fs.cpp
    ${SRC_ROOT}/http_utils.c
    ${SRC_ROOT}/clock.cpp
    ${SRC_ROOT}/tz.c
    ${SRC_ROOT}/config.cpp
    ${SRC_ROOT}/card_info.cpp
    ${SRC_ROOT}/dev_ports.cpp
    ${SRC_ROOT}/dev_ports_check.cpp
    ${SRC_ROOT}/ini_catalog.cpp
    ${SRC_ROOT}/ini_check_env.cpp
    ${SRC_ROOT}/heap_diag.c
    ${SRC_ROOT}/flash_fs.c
    ${SRC_ROOT}/fatfs_disk.c
    ${SRC_ROOT}/fatfs_glue.c
    ${SRC_ROOT}/msc_disk.c
    ${SRC_ROOT}/usb_descriptors.c
    PROPERTIES COMPILE_OPTIONS "-Os"
)

# Enable USB stdio
pico_enable_stdio_usb(mzpico 1)
pico_enable_stdio_uart(mzpico 0)

# Fail the link if the image would run into the flash filesystem
# (src/flash_limit.ld; v0.5.0 W releases shipped 11-22 KB over it)
function(mzpico_flash_limit target)
    target_link_options(${target} PRIVATE
        "LINKER:--defsym=MZPICO_FS_BASE=${MZPICO_FS_BASE}"
        "LINKER:${SRC_ROOT}/flash_limit.ld")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS ${SRC_ROOT}/flash_limit.ld)
endfunction()
mzpico_flash_limit(mzpico)
# FatFS file dates: clock.cpp brings in a pending NTP result before the
# fatfs-sdk get_fattime (my_rtc.c) reads the RTC
target_link_options(mzpico PRIVATE "LINKER:--wrap=get_fattime")

# The firmware update (src/fw_install.c) runs while the flash is erased: fail
# the build if anything it reaches is in flash
add_custom_command(TARGET mzpico POST_BUILD
    COMMAND python3 ${SCRIPTS_ROOT}/fw_install_check.py $<TARGET_FILE:mzpico> ${CMAKE_OBJDUMP}
    VERBATIM)

# Create UF2, bin, and hex files
pico_add_extra_outputs(mzpico)

add_executable(mzpico_format)

set(_MZPICO_FORMAT_OUT "mzpico_format_${FLASH_L}")
if(VERSION_TAG)
    set(_MZPICO_FORMAT_OUT "${_MZPICO_FORMAT_OUT}_${VERSION_TAG}")
endif()
set_target_properties(mzpico_format PROPERTIES OUTPUT_NAME "${_MZPICO_FORMAT_OUT}")

target_sources(mzpico_format PUBLIC
    ${SRC_ROOT}/format_flash.cpp
    ${SRC_ROOT}/msc_disk.c
    ${SRC_ROOT}/usb_descriptors.c
    ${SRC_ROOT}/hw_config.c
    ${SRC_ROOT}/fatfs_disk.c
    ${SRC_ROOT}/flash_fs.c
    ${SRC_ROOT}/fatfs_glue.c
)

target_include_directories(mzpico_format PUBLIC
    ${SRC_ROOT}
    ${EXTERNAL_ROOT}/fatfs-sdk/src/ff15/source/
)


# inherit same compile definitions as mzpico
target_compile_definitions(mzpico_format PRIVATE
    PICO_FLASH_SIZE_BYTES=${FLASH_SIZE_BYTES}
    PICO_MALLOC_PANIC=0
)
if(DEFINED VERSION)
    target_compile_definitions(mzpico_format PRIVATE FW_VERSION=\"${VERSION}\")
endif()

target_link_libraries(mzpico_format
    pico_stdlib
    hardware_flash
    pico_multicore
    tinyusb_device
    no-OS-FatFS-SD-SDIO-SPI-RPi-Pico
)

# You need this so you get the UF2/bin/hex files
mzpico_flash_limit(mzpico_format)
pico_add_extra_outputs(mzpico_format)
