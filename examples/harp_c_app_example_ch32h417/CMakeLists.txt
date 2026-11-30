cmake_minimum_required(VERSION 3.13)
# Configure with:
#   cmake -B build -DCMAKE_TOOLCHAIN_FILE=../../firmware/cmake/ch32h417_toolchain.cmake \
#         -DCH32H417_EVT_PATH=<path/to/ch32h417>/EVT/EXAM/SRC
if(NOT CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE
        ${CMAKE_CURRENT_LIST_DIR}/../../firmware/cmake/ch32h417_toolchain.cmake)
endif()
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type")
endif()

find_package(Git REQUIRED)
execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short=7 HEAD OUTPUT_VARIABLE COMMIT_ID OUTPUT_STRIP_TRAILING_WHITESPACE)
message(STATUS "Computed Git Hash: ${COMMIT_ID}")
add_definitions(-DGIT_HASH="${COMMIT_ID}") # Usable in source code.

# Specify USB Manufacturer and Product descriptions.
add_definitions(-DUSBD_MANUFACTURER="Allen Institute")
add_definitions(-DUSBD_PRODUCT="Example Device")
# Replace with your own USB VID/PID.
#add_definitions(-DUSBD_VID=0x1234 -DUSBD_PID=0x5678)

set(CMAKE_CXX_STANDARD 23)

project(harp_c_app_example_ch32h417 C CXX ASM)

set(HARP_PLATFORM CH32H417 CACHE STRING "" FORCE)
add_subdirectory(../../firmware build) # Path to harp.core.

add_executable(${PROJECT_NAME}
    src/main.cpp
)

target_link_libraries(${PROJECT_NAME} harp_c_app harp_sync)

harp_ch32h417_add_executable_outputs(${PROJECT_NAME})
