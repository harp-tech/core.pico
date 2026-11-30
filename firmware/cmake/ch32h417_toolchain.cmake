# CMake toolchain file for the WCH CH32H417 (QingKe V3F core).
# Usage: cmake -DCMAKE_TOOLCHAIN_FILE=<path>/ch32h417_toolchain.cmake ...
# Set RISCV_TOOLCHAIN_PATH to the toolchain's bin directory if it is not on PATH.
# Set RISCV_TOOLCHAIN_PREFIX to override the auto-detected compiler prefix
# (riscv-none-elf- from xPack, or riscv-wch-elf- from MounRiver Studio).
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR riscv32)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

if(NOT RISCV_TOOLCHAIN_PATH AND DEFINED ENV{RISCV_TOOLCHAIN_PATH})
    set(RISCV_TOOLCHAIN_PATH "$ENV{RISCV_TOOLCHAIN_PATH}")
endif()

if(NOT RISCV_TOOLCHAIN_PREFIX)
    foreach(prefix riscv-none-elf- riscv-wch-elf- riscv32-unknown-elf-
                   riscv64-unknown-elf-)
        find_program(_harp_riscv_gcc ${prefix}gcc
                     HINTS "${RISCV_TOOLCHAIN_PATH}" NO_CACHE)
        if(_harp_riscv_gcc)
            set(RISCV_TOOLCHAIN_PREFIX ${prefix})
            get_filename_component(RISCV_TOOLCHAIN_PATH "${_harp_riscv_gcc}"
                                   DIRECTORY)
            break()
        endif()
    endforeach()
endif()
if(NOT RISCV_TOOLCHAIN_PREFIX)
    message(FATAL_ERROR "No RISC-V GCC found. Set RISCV_TOOLCHAIN_PATH.")
endif()
# Make the detected values visible to try_compile() projects.
set(ENV{RISCV_TOOLCHAIN_PATH} "${RISCV_TOOLCHAIN_PATH}")
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES
     RISCV_TOOLCHAIN_PATH RISCV_TOOLCHAIN_PREFIX)

set(_tc "${RISCV_TOOLCHAIN_PATH}/${RISCV_TOOLCHAIN_PREFIX}")
set(CMAKE_C_COMPILER   "${_tc}gcc")
set(CMAKE_CXX_COMPILER "${_tc}g++")
set(CMAKE_ASM_COMPILER "${_tc}gcc")
set(CMAKE_OBJCOPY      "${_tc}objcopy")
set(CMAKE_SIZE         "${_tc}size")

# V3F core: RV32IMAC + bit-manipulation extensions, no FPU (matches WCH EVT).
set(_arch "-march=rv32imac_zicsr_zifencei_zba_zbb_zbs -mabi=ilp32 -msmall-data-limit=8 -msave-restore")
set(_common "${_arch} -ffunction-sections -fdata-sections -fno-common -fsigned-char")
set(CMAKE_C_FLAGS_INIT "${_common}")
set(CMAKE_CXX_FLAGS_INIT
    "${_common} -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit")
set(CMAKE_ASM_FLAGS_INIT "${_arch} -x assembler-with-cpp")
set(CMAKE_EXE_LINKER_FLAGS_INIT
    "-nostartfiles -Wl,--gc-sections --specs=nano.specs --specs=nosys.specs")
set(CMAKE_C_FLAGS_RELEASE_INIT "-Os")
set(CMAKE_CXX_FLAGS_RELEASE_INIT "-Os")
set(CMAKE_ASM_FLAGS_RELEASE_INIT "")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

set(HARP_PLATFORM CH32H417 CACHE STRING "Target platform: PICO or CH32H417")
