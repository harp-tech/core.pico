# CH32H417 platform support for harp.core.
# Builds the WCH EVT peripheral library (not distributed with this repo) and
# provides harp_ch32h417_add_executable_outputs() for application targets.
#
# Cache variables:
#   CH32H417_EVT_PATH        Path to the EVT "EXAM/SRC" directory (required).
#   CH32H417_CORE            QingKe core to build for. Only V3F is supported.
#   CH32H417_USER_CONFIG_DIR Directory with ch32h417_conf.h, system_ch32h417.c
#                            and system_ch32h417.h (defaults to the EVT
#                            USBSS CH372Device example's User directory).
#   CH32H417_LINKER_SCRIPT   Linker script (defaults to the EVT script).

set(CH32H417_EVT_PATH "$ENV{CH32H417_EVT_PATH}" CACHE PATH
    "Path to the WCH CH32H417 EVT EXAM/SRC directory.")
set(CH32H417_CORE V3F CACHE STRING "CH32H417 core (V3F).")
set_property(CACHE CH32H417_CORE PROPERTY STRINGS V3F)

if(NOT EXISTS "${CH32H417_EVT_PATH}/Peripheral/inc/ch32h417.h")
    message(FATAL_ERROR
            "CH32H417_EVT_PATH (\"${CH32H417_EVT_PATH}\") must point to the "
            "EXAM/SRC directory of the WCH CH32H417 EVT "
            "(https://github.com/openwch/ch32h417).")
endif()
if(NOT CH32H417_CORE STREQUAL "V3F")
    message(FATAL_ERROR "Only the V3F core is currently supported.")
endif()

set(CH32H417_USER_CONFIG_DIR
    "${CH32H417_EVT_PATH}/../USBSS/DEVICE/CH372Device/${CH32H417_CORE}/User"
    CACHE PATH "Directory containing ch32h417_conf.h and system_ch32h417.c/h.")
set(CH32H417_LINKER_SCRIPT
    "${CH32H417_EVT_PATH}/Ld/${CH32H417_CORE}/Link_v3f.ld"
    CACHE FILEPATH "CH32H417 linker script.")
get_filename_component(CH32H417_USER_CONFIG_DIR "${CH32H417_USER_CONFIG_DIR}"
                       ABSOLUTE)
foreach(f ch32h417_conf.h system_ch32h417.c system_ch32h417.h)
    if(NOT EXISTS "${CH32H417_USER_CONFIG_DIR}/${f}")
        message(FATAL_ERROR "${f} not found in CH32H417_USER_CONFIG_DIR "
                "(\"${CH32H417_USER_CONFIG_DIR}\").")
    endif()
endforeach()

enable_language(ASM)

file(GLOB CH32H417_PERIPH_SOURCES "${CH32H417_EVT_PATH}/Peripheral/src/*.c")
add_library(ch32h417_evt STATIC
    ${CH32H417_PERIPH_SOURCES}
    ${CH32H417_EVT_PATH}/Core/core_riscv.c
    ${CH32H417_EVT_PATH}/Debug/debug.c
    ${CH32H417_USER_CONFIG_DIR}/system_ch32h417.c
)
target_include_directories(ch32h417_evt PUBLIC
    ${CH32H417_USER_CONFIG_DIR}
    ${CH32H417_EVT_PATH}/Core
    ${CH32H417_EVT_PATH}/Debug
    ${CH32H417_EVT_PATH}/Peripheral/inc
)
target_compile_definitions(ch32h417_evt PUBLIC
    Core_${CH32H417_CORE}
    Run_Core=Run_Core_${CH32H417_CORE}
    HARP_PLATFORM_CH32H417=1
)
# Silence warnings originating in vendor code.
target_compile_options(ch32h417_evt PRIVATE -w)
set(CH32H417_STARTUP_FILE
    "${CH32H417_EVT_PATH}/Startup/startup_ch32h417_v3f.S" CACHE INTERNAL "")

# Adds the startup code and linker script to an executable and generates
# .hex/.bin outputs plus a size report (analogous to pico_add_extra_outputs).
function(harp_ch32h417_add_executable_outputs target)
    target_sources(${target} PRIVATE ${CH32H417_STARTUP_FILE})
    target_link_options(${target} PRIVATE
        -T${CH32H417_LINKER_SCRIPT}
        -Wl,-Map=$<TARGET_FILE_DIR:${target}>/${target}.map
        -Wl,--print-memory-usage
    )
    set_target_properties(${target} PROPERTIES
        SUFFIX ".elf"
        LINK_DEPENDS ${CH32H417_LINKER_SCRIPT})
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:${target}>
                $<TARGET_FILE_DIR:${target}>/${target}.hex
        COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${target}>
                $<TARGET_FILE_DIR:${target}>/${target}.bin
        COMMAND ${CMAKE_SIZE} $<TARGET_FILE:${target}>
        VERBATIM)
endfunction()
