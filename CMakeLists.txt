cmake_minimum_required(VERSION 3.13)

# Locate the Raspberry Pi Pico SDK.
if(NOT PICO_SDK_PATH AND DEFINED ENV{PICO_SDK_PATH})
    set(PICO_SDK_PATH "$ENV{PICO_SDK_PATH}")
endif()

if(NOT PICO_SDK_PATH)
    message(FATAL_ERROR
        "PICO_SDK_PATH is not set. "
        "Specify the path to the Raspberry Pi Pico SDK."
    )
endif()

get_filename_component(PICO_SDK_PATH
    "${PICO_SDK_PATH}" ABSOLUTE
)

if(NOT EXISTS "${PICO_SDK_PATH}/external/pico_sdk_import.cmake")
    message(FATAL_ERROR
        "Invalid Pico SDK path: ${PICO_SDK_PATH}"
    )
endif()

# Default target board.
set(PICO_BOARD pico CACHE STRING "Target Raspberry Pi Pico board")

# Import the SDK before defining the project.
include("${PICO_SDK_PATH}/external/pico_sdk_import.cmake")

project(pio_handshake_test
    VERSION 1.0.0
    LANGUAGES C CXX ASM
)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)

# Initialize the Pico SDK.
pico_sdk_init()

# Build the application.
add_subdirectory(src)
