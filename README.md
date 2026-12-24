# RP2040 PIO Handshake Protocol

![Language](https://img.shields.io/badge/Language-C-blue)
![Platform](https://img.shields.io/badge/Platform-RP2040-C51A4A)
![Hardware](https://img.shields.io/badge/Hardware-Raspberry%20Pi%20Pico-green)
![Assembly](https://img.shields.io/badge/Assembly-PIO-orange)
[![Firmware Build](https://github.com/Nila84/rp2040-pio-handshake/actions/workflows/build.yml/badge.svg)](https://github.com/Nila84/rp2040-pio-handshake/actions/workflows/build.yml)

A custom synchronous serial communication protocol for the
Raspberry Pi Pico (RP2040), implemented using C and Programmable
I/O (PIO) assembly.

The project explores hardware-level communication, deterministic
signal timing, FIFO-based flow control, and hardware–software
co-design through a transmitter–receiver loopback architecture.

## Overview

Instead of relying on standard communication peripherals such as
UART or SPI, this project implements a custom serial protocol
using two independent PIO state machines.

The transmitter generates the serial data and clock signals, while
the receiver controls the READY signal according to its available
FIFO capacity.

The CPU handles frame construction, data validation, and testing,
while the PIO state machines manage signal-level communication.

## Features

- Custom synchronous serial communication protocol
- Independent PIO transmitter and receiver state machines
- Hardware-controlled DATA, CLK, and READY signals
- 10-bit frame structure
- MSB-first data transmission
- FIFO-based hardware flow control
- Frame-boundary backpressure
- START and STOP bit validation
- Non-blocking FIFO operations
- Timeout-based communication tests
- Pattern-based loopback verification
- Stress testing and data integrity checks
- USB serial diagnostics

## System Architecture

```mermaid
flowchart LR
    CPU["RP2040 CPU<br/>Frame Construction and Testing"]
    TX["PIO SM 0<br/>Transmitter"]
    RX["PIO SM 1<br/>Receiver"]

    CPU -->|TX FIFO| TX
    TX -->|DATA| RX
    TX -->|CLK| RX
    RX -->|READY| TX
    RX -->|RX FIFO| CPU
```

Both state machines operate within the RP2040 PIO0 peripheral.

### Transmitter

The transmitter:

1. Retrieves a frame from the TX FIFO.
2. Waits for the receiver's READY signal.
3. Transmits the frame in MSB-first order.
4. Generates the synchronous clock signal using PIO side-set.
5. Inserts an inter-frame gap before the next transmission.

### Receiver

The receiver:

1. Monitors its RX FIFO capacity.
2. Controls the READY signal.
3. Samples incoming data on rising clock edges.
4. Assembles the complete 10-bit frame.
5. Pushes the received frame into the RX FIFO.

Frame validation and payload extraction are performed in C.

## Communication Protocol

### Signals

| Signal | Direction | Description |
|--------|-----------|-------------|
| DATA | TX → RX | Serial data |
| CLK | TX → RX | Synchronous transmission clock |
| READY | RX → TX | Receiver-controlled flow control |

### Frame Format

Each frame contains 10 bits:

```text
+-------+----+----+----+----+----+----+----+----+------+
| START | D7 | D6 | D5 | D4 | D3 | D2 | D1 | D0 | STOP |
+-------+----+----+----+----+----+----+----+----+------+
    1                  8 data bits                 1

                 Transmission order →
```

| Field | Size | Description |
|-------|------|-------------|
| START | 1 bit | Logic high |
| DATA | 8 bits | Payload, MSB-first |
| STOP | 1 bit | Logic high |

The frame is aligned to the most significant bits of the
transmitter's Output Shift Register (OSR).

The receiver shifts incoming bits into its Input Shift Register
(ISR), and the CPU extracts the payload after validating the
framing bits.

## Timing Diagram

![RP2040 PIO Handshake Timing](timing-diagram.svg)

The diagram illustrates the transmission of a 10-bit frame
with a payload of `0xA5`, including rising-edge sampling,
MSB-first transmission, and receiver-controlled backpressure.

The waveform is derived from the PIO instruction sequence
and represents the intended timing behavior rather than
a measured logic analyzer capture.

## Hardware Flow Control

Flow control is implemented using the READY signal and the
receiver's FIFO status.

The receiver uses a joined RX FIFO with a capacity of eight words.

| RX FIFO Level | READY at Frame Boundary |
|---------------|-------------------------|
| Below 7 | HIGH |
| 7 or above | LOW |

When READY becomes low, the transmitter waits before starting
another frame.

Once sufficient FIFO capacity becomes available, the receiver
asserts READY again, allowing communication to resume.

This mechanism is designed to prevent receiver overflow without
requiring continuous CPU intervention.

## Hardware Connections

The project uses a single Raspberry Pi Pico with external
GPIO loopback connections.

| Signal | Output GPIO | Input GPIO |
|--------|-------------|------------|
| DATA | GP2 | GP6 |
| CLK | GP3 | GP7 |
| READY | GP8 | GP4 |

```text
Raspberry Pi Pico (RP2040)

Transmitter                    Receiver

GP2  -------- DATA ---------> GP6
GP3  -------- CLK ----------> GP7
GP4  <------- READY ---------- GP8
```

> GPIO numbers refer to RP2040 GPIO identifiers, not physical
> header pin numbers.

RX_CLK must be adjacent to RX_DATA because the receiver uses
relative PIO input pin addressing.

Make the connections with the board powered off.

## Project Structure

```text
rp2040-pio-handshake/
├── .gitignore
├── CMakeLists.txt
├── README.md
└── src/
    ├── CMakeLists.txt
    ├── main.c
    └── handshake.pio
```

| File | Description |
|------|-------------|
| `main.c` | PIO initialization, frame handling, and verification tests |
| `handshake.pio` | Transmitter and receiver PIO assembly programs |
| `CMakeLists.txt` | Project configuration and Pico SDK integration |
| `src/CMakeLists.txt` | Firmware target and PIO header generation |

## Requirements

### Hardware

- Raspberry Pi Pico (RP2040)
- Three jumper wires
- USB data cable

### Software

- Raspberry Pi Pico SDK
- ARM GNU Toolchain
- CMake
- Make or Ninja
- Git
- Serial terminal

## Build Instructions

Clone the repository:

```bash
git clone https://github.com/Nila84/rp2040-pio-handshake.git
cd rp2040-pio-handshake
```

Configure the Pico SDK path:

```bash
export PICO_SDK_PATH=/path/to/pico-sdk
```

Configure and build the firmware:

```bash
cmake -S . -B build
cmake --build build
```

Alternatively, provide the SDK path directly:

```bash
cmake -S . -B build -DPICO_SDK_PATH=/path/to/pico-sdk
cmake --build build
```

The generated firmware is expected at:

```text
build/src/pio_handshake_test.uf2
```

## Running the Firmware

1. Connect the GPIO loopback wires.
2. Hold the BOOTSEL button on the Raspberry Pi Pico.
3. Connect the board to the computer using USB.
4. Release the BOOTSEL button.
5. Copy the generated UF2 file to the RPI-RP2 drive.
6. Open the USB serial interface.
7. Reset the board if necessary and observe the test output.

The firmware automatically executes its verification tests
after initialization.

## Testing and Verification

### Test A — Pattern-Based Loopback

Verifies basic communication using predefined byte patterns.

```text
0x55
0xAA
0x00
0xFF
0x0C
'H'
'i'
'!'
```

The test checks:

- Correct frame transmission
- Correct bit ordering
- Payload reconstruction
- START and STOP bit validation
- Byte-level data integrity

### Test B — FIFO Backpressure Stress Test

Designed to evaluate communication under receiver congestion
using a stream of 2,000 bytes.

The test consists of four phases:

1. Fill the FIFOs without draining the receiver.
2. Detect and maintain the backpressure condition.
3. Resume communication by interleaving RX reads and TX writes.
4. Compare transmitted and received data.

Verification includes byte-by-byte comparison, stream counts,
hash-based integrity checks, and communication timeouts.

## Expected Output

A successful execution should report a summary similar to:

```text
Pattern loopback : PASS
FIFO backpressure: PASS

[SUCCESS] All tests passed.
```

This is illustrative output, not a recorded hardware test result.

## Current Status

- [x] PIO transmitter and receiver implementation
- [x] START and STOP bit validation
- [x] FIFO-based flow control
- [x] Protocol documentation and timing diagram
- [x] Automated firmware build using GitHub Actions
- [x] Successful compilation with Pico SDK 2.2.0
- [x] ELF and UF2 firmware generation
- [ ] Hardware validation of the revised implementation
- [ ] Logic analyzer measurements
- [ ] Throughput and latency benchmarking

## Limitations

- Custom protocol without compatibility with UART or SPI.
- No CRC or automatic retransmission.
- No automatic resynchronization after framing errors.
- Single-board loopback configuration.
- Timing and throughput have not yet been benchmarked.

## Future Work

- Logic analyzer-based timing verification
- Throughput and latency benchmarking
- DMA-based FIFO management
- Interrupt-driven communication
- CRC-based error detection
- Automatic frame resynchronization
- Communication between two independent RP2040 boards

## Technologies

- C
- PIO Assembly
- Raspberry Pi RP2040
- Pico SDK
- Embedded Systems
- Digital Communication
- Hardware–Software Co-design
- CMake

## References

- [RP2040 Datasheet](https://datasheets.raspberrypi.com/rp2040/rp2040-datasheet.pdf)
- [Raspberry Pi Pico SDK](https://github.com/raspberrypi/pico-sdk)
- [Raspberry Pi Pico Examples](https://github.com/raspberrypi/pico-examples)

