# RP2040 PIO Handshake Protocol

A hardware-level synchronous serial communication
experiment for the Raspberry Pi Pico (RP2040),
implemented in C and PIO assembly.

## Features

- Custom PIO transmitter and receiver
- DATA, CLK and READY handshake signals
- 10-bit frame structure
- MSB-first data transmission
- FIFO-based flow control
- Loopback verification
- USB serial diagnostics
- Data integrity checks

## Hardware Connections

| Signal | TX GPIO | RX GPIO |
|--------|---------|---------|
| DATA   | GP2     | GP6     |
| CLK    | GP3     | GP7     |
| READY  | GP4     | GP8     |

READY is driven by the receiver and read by the
transmitter.

## Project Structure

    .
    ├── CMakeLists.txt
    └── src/
        ├── CMakeLists.txt
        ├── main.c
        └── handshake.pio

## Requirements

- Raspberry Pi Pico (RP2040)
- Raspberry Pi Pico SDK
- ARM GNU Toolchain
- CMake
- Ninja or Make

## Build

Set PICO_SDK_PATH to your local Pico SDK directory.

    cmake -S . -B build
    cmake --build build

The generated UF2 firmware can be found in
the build directory.

## Testing

The firmware includes pattern-based loopback testing
and an experimental FIFO backpressure stress test.

## Technologies

C, PIO Assembly, RP2040, Embedded Systems, CMake
