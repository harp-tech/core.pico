cmake_minimum_required(VERSION 3.13)
#uncomment to print incoming and outgoing harp message stats.
#add_definitions(-DDEBUG_HARP_MSG_IN)
#add_definitions(-DDEBUG_HARP_MSG_OUT)

# Target platform: PICO (RP2040/RP2350 via the pico-sdk, default) or
# CH32H417 (WCH CH32H417 via the WCH EVT library, USB3 SuperSpeed CDC).
set(HARP_PLATFORM PICO CACHE STRING "Target platform: PICO or CH32H417")
set_property(CACHE HARP_PLATFORM PROPERTY STRINGS PICO CH32H417)

if(HARP_PLATFORM STREQUAL "CH32H417")
    include(${CMAKE_CURRENT_LIST_DIR}/cmake/ch32h417.cmake)
    project(harp_core_ch32h417 C CXX ASM)
    set(CMAKE_CXX_STANDARD 23)

    add_library(harp_platform_ch32h417
        src/ch32h417/harp_ch32h417.c
        src/ch32h417/harp_ch32h417_usb_cdc.c
    )
    add_library(harp_core
        src/harp_core.cpp
    )
    add_library(harp_sync
        src/harp_synchronizer.cpp
    )
    add_library(harp_c_app
        src/harp_c_app.cpp
    )
    target_include_directories(harp_platform_ch32h417 PUBLIC inc)
    target_include_directories(harp_sync PUBLIC inc)
    target_include_directories(harp_core PUBLIC inc)
    target_link_libraries(harp_platform_ch32h417 PUBLIC ch32h417_evt)
    target_link_libraries(harp_sync PUBLIC harp_platform_ch32h417)
    target_link_libraries(harp_core PUBLIC harp_platform_ch32h417)
    target_link_libraries(harp_c_app PUBLIC harp_core)
    return()
elseif(NOT HARP_PLATFORM STREQUAL "PICO")
    message(FATAL_ERROR "Unknown HARP_PLATFORM \"${HARP_PLATFORM}\".")
endif()

if(NOT DEFINED PICO_SDK_PATH)
    message(FATAL_ERROR
            "PICO_SDK_PATH was not specified.
             pico_sdk_init() must first be invoked.")
endif()

# commented out for now. Unclear how to use this with the GUI.
#option(DEBUG "If true, compile with added debug statements output to
#              uart at 921600 baud" OFF)

project(harp_core_rp2040)

# Use modern conventions like `using enum <enum_name>` (20) and `std::to_underlying` (23)
set(CMAKE_CXX_STANDARD 23)

add_library(usb_desc
    src/usb_descriptors.c
)

add_library(harp_core
    src/harp_core.cpp
)

add_library(harp_sync
    src/harp_synchronizer.cpp
)

add_library(harp_c_app
    src/harp_c_app.cpp
)

# Header file locations exposed with target scope for external projects.
target_include_directories(usb_desc PUBLIC inc)
target_include_directories(harp_sync PUBLIC inc)
target_include_directories(harp_core PUBLIC inc)


target_link_libraries(usb_desc tinyusb_device pico_unique_id pico_stdlib)
target_link_libraries(harp_sync pico_stdlib)
target_link_libraries(harp_core pico_stdlib tinyusb_device usb_desc)
target_link_libraries(harp_c_app harp_core)

if(DEBUG)
    message(WARNING "Debug printf() messages from harp core to UART with baud \
            rate 921600.")
    # UART stdio for printf.
    # Additional libraries need to have stdio init also.
    pico_enable_stdio_uart(harp_core 1)
    pico_enable_stdio_uart(harp_sync 1)
endif()
