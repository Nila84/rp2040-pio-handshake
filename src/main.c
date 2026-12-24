#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "pico/stdlib.h"
#include "hardware/pio.h"
#include "handshake.pio.h"

#define BUILD_TAG __DATE__ " " __TIME__

// ---------------- Pin configuration ----------------

#define TX_DATA   2
#define TX_CLK    3
#define TX_READY  4

#define RX_DATA   6
#define RX_CLK    7
#define RX_READY  8

#define RX_READY_THRESHOLD 7

#define TEST_A_TIMEOUT_MS 2000
#define TEST_B_TIMEOUT_MS 8000
#define BACKPRESSURE_HOLD_MS 2000
#define STRESS_TEST_BYTES 2000

#if (RX_CLK != RX_DATA + 1)
#error "RX_CLK must be RX_DATA + 1"
#endif

// ---------------- Frame construction ----------------

// Frame format:
// START (1) | DATA (8 bits, MSB-first) | STOP (1)

static inline uint32_t build_frame10(uint8_t byte) {
    uint32_t frame =
        (1u << 9) |
        ((uint32_t)byte << 1) |
        1u;

    // Align the 10-bit frame with the MSB of the OSR.
    return frame << 22;
}

// ---------------- Transmitter initialization ----------------

static void hs_tx_init(
    PIO pio,
    uint sm,
    uint offset,
    float clkdiv
) {
    pio_sm_config c =
        hs_tx_program_get_default_config(offset);

    sm_config_set_out_pins(&c, TX_DATA, 1);
    sm_config_set_sideset_pins(&c, TX_CLK);
    sm_config_set_in_pins(&c, TX_READY);

    // Shift left for MSB-first transmission.
    sm_config_set_out_shift(&c, false, false, 32);

    sm_config_set_clkdiv(&c, clkdiv);

    pio_gpio_init(pio, TX_DATA);
    pio_gpio_init(pio, TX_CLK);
    pio_gpio_init(pio, TX_READY);

    gpio_pull_down(TX_READY);

    pio_sm_init(pio, sm, offset, &c);

    // Initialize DATA and CLK to logic low.
    pio_sm_set_pins_with_mask(
        pio,
        sm,
        0,
        (1u << TX_DATA) | (1u << TX_CLK)
    );

    pio_sm_set_consecutive_pindirs(
        pio, sm, TX_DATA, 1, true
    );

    pio_sm_set_consecutive_pindirs(
        pio, sm, TX_CLK, 1, true
    );

    pio_sm_set_consecutive_pindirs(
        pio, sm, TX_READY, 1, false
    );
}

// ---------------- Receiver initialization ----------------

static void hs_rx_init(
    PIO pio,
    uint sm,
    uint offset,
    float clkdiv
) {
    pio_sm_config c =
        hs_rx_program_get_default_config(offset);

    // Relative input pins:
    // pin 0 = DATA
    // pin 1 = CLK
    sm_config_set_in_pins(&c, RX_DATA);

    // Shift left to assemble the received byte.
    sm_config_set_in_shift(&c, false, false, 32);

    sm_config_set_set_pins(&c, RX_READY, 1);

    // Join the FIFOs to create an eight-word RX FIFO.
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);

    // MOV STATUS returns a nonzero value when
    // the RX FIFO level is below the threshold.
    sm_config_set_mov_status(
        &c,
        STATUS_RX_LESSTHAN,
        RX_READY_THRESHOLD
    );

    sm_config_set_clkdiv(&c, clkdiv);

    pio_gpio_init(pio, RX_DATA);
    pio_gpio_init(pio, RX_CLK);
    pio_gpio_init(pio, RX_READY);

    gpio_pull_down(RX_DATA);
    gpio_pull_down(RX_CLK);

    pio_sm_init(pio, sm, offset, &c);

    // Keep READY low until the receiver starts.
    pio_sm_set_pins_with_mask(
        pio, sm, 0, 1u << RX_READY
    );

    pio_sm_set_consecutive_pindirs(
        pio, sm, RX_DATA, 2, false
    );

    pio_sm_set_consecutive_pindirs(
        pio, sm, RX_READY, 1, true
    );
}

// ---------------- Non-blocking communication ----------------

static inline bool hs_try_send_byte(
    PIO pio,
    uint sm_tx,
    uint8_t byte
) {
    if (pio_sm_is_tx_fifo_full(pio, sm_tx)) {
        return false;
    }

    pio_sm_put(pio, sm_tx, build_frame10(byte));

    return true;
}

static inline bool hs_try_read_byte(
    PIO pio,
    uint sm_rx,
    uint8_t *out
) {
    if (pio_sm_is_rx_fifo_empty(pio, sm_rx)) {
        return false;
    }

    // Read the complete 10-bit frame.
    uint32_t frame = pio_sm_get(pio, sm_rx) & 0x3FFu;

    bool start_bit = (frame >> 9) & 1u;
    bool stop_bit = frame & 1u;

    // Validate framing bits.
    if (!start_bit || !stop_bit) {
        printf(
            "[ERROR] Invalid frame: 0x%03lX\n",
            (unsigned long)frame
        );

        return false;
    }

    // Extract the eight payload bits.
    *out = (uint8_t)((frame >> 1) & 0xFFu);

    return true;
}
// ---------------- Timeout-based communication ----------------

static bool hs_send_byte_timeout(
    PIO pio,
    uint sm_tx,
    uint8_t byte,
    uint32_t timeout_ms
) {
    absolute_time_t deadline =
        make_timeout_time_ms(timeout_ms);

    while (!hs_try_send_byte(pio, sm_tx, byte)) {
        if (time_reached(deadline)) {
            return false;
        }

        tight_loop_contents();
    }

    return true;
}

static bool hs_read_byte_timeout(
    PIO pio,
    uint sm_rx,
    uint8_t *out,
    uint32_t timeout_ms
) {
    absolute_time_t deadline =
        make_timeout_time_ms(timeout_ms);

    while (!hs_try_read_byte(pio, sm_rx, out)) {
        if (time_reached(deadline)) {
            return false;
        }

        tight_loop_contents();
    }

    return true;
}

// ---------------- Data integrity ----------------

// Simple FNV-like hash for stream integrity checks.

static inline uint32_t hash_step(
    uint32_t hash,
    uint8_t byte
) {
    return (hash * 16777619u) ^ byte;
}

// ---------------- TEST A: Basic loopback ----------------

static bool test_patterns(
    PIO pio,
    uint sm_tx,
    uint sm_rx
) {
    const uint8_t patterns[] = {
        0x55,
        0xAA,
        0x00,
        0xFF,
        0x0C,
        'H',
        'i',
        '!'
    };

    const unsigned count = sizeof(patterns);

    printf("\n[TEST A] Pattern-based loopback\n");
    printf("[TEST A] Sending %u bytes\n", count);

    for (unsigned i = 0; i < count; i++) {
        uint8_t received;

        printf("[TX] 0x%02X\n", patterns[i]);

        if (!hs_send_byte_timeout(
                pio,
                sm_tx,
                patterns[i],
                TEST_A_TIMEOUT_MS
            )) {
            printf("[FAIL] TX timeout at index %u\n", i);
            return false;
        }

        if (!hs_read_byte_timeout(
                pio,
                sm_rx,
                &received,
                TEST_A_TIMEOUT_MS
            )) {
            printf("[FAIL] RX timeout at index %u\n", i);
            return false;
        }

        printf("[RX] 0x%02X\n", received);

        if (received != patterns[i]) {
            printf(
                "[FAIL] Mismatch at index %u: "
                "expected 0x%02X, received 0x%02X\n",
                i,
                patterns[i],
                received
            );

            return false;
        }
    }

    printf("[PASS] TEST A OK\n");

    return true;
}

// ---------------- TEST B: FIFO backpressure ----------------

static bool test_backpressure(
    PIO pio,
    uint sm_tx,
    uint sm_rx
) {
    printf("\n[TEST B] FIFO backpressure stress test\n");

    uint32_t tx_hash = 2166136261u;
    uint32_t rx_hash = 2166136261u;

    unsigned tx_count = 0;
    unsigned rx_count = 0;

    // Phase 1: Fill the FIFOs without reading RX.
    // Non-blocking writes prevent a software deadlock.

    printf("[TEST B] Filling FIFOs without reading RX...\n");

    absolute_time_t deadline =
        make_timeout_time_ms(TEST_B_TIMEOUT_MS);

    while (true) {
        if (tx_count < STRESS_TEST_BYTES) {
            uint8_t byte = (uint8_t)(tx_count & 0xFFu);

            if (hs_try_send_byte(pio, sm_tx, byte)) {
                tx_hash = hash_step(tx_hash, byte);
                tx_count++;
            }
        }

        unsigned rx_level =
            pio_sm_get_rx_fifo_level(pio, sm_rx);

        bool ready = gpio_get(TX_READY);

        if (
            !ready &&
            rx_level >= RX_READY_THRESHOLD &&
            pio_sm_is_tx_fifo_full(pio, sm_tx)
        ) {
            break;
        }

        if (time_reached(deadline)) {
            printf(
                "[FAIL] Backpressure was not detected\n"
            );

            return false;
        }

        tight_loop_contents();
    }

    unsigned stalled_rx_level =
        pio_sm_get_rx_fifo_level(pio, sm_rx);

    printf("[TEST B] Backpressure detected\n");
    printf("[TEST B] READY = %d\n", gpio_get(TX_READY));
    printf("[TEST B] RX FIFO level = %u\n", stalled_rx_level);

    // Phase 2: Keep the receiver stalled.

    printf("[TEST B] Holding backpressure for %u ms\n",
           BACKPRESSURE_HOLD_MS);

    sleep_ms(BACKPRESSURE_HOLD_MS);

    if (
        gpio_get(TX_READY) ||
        !pio_sm_is_tx_fifo_full(pio, sm_tx) ||
        pio_sm_get_rx_fifo_level(pio, sm_rx) != stalled_rx_level
    ) {
        printf("[FAIL] Unexpected state during backpressure\n");
        return false;
    }

    printf("[PASS] Backpressure maintained successfully\n");

    // Phase 3: Drain RX and continue sending.
    // Interleaving RX reads and TX writes allows
    // the transmitter to resume without deadlocking.

    printf("[TEST B] Resuming communication...\n");

    deadline = make_timeout_time_ms(TEST_B_TIMEOUT_MS);

    while (rx_count < STRESS_TEST_BYTES) {
        uint8_t received;

        if (hs_try_read_byte(pio, sm_rx, &received)) {
            uint8_t expected =
                (uint8_t)(rx_count & 0xFFu);

            if (received != expected) {
                printf(
                    "[FAIL] Data mismatch at index %u: "
                    "expected 0x%02X, received 0x%02X\n",
                    rx_count,
                    expected,
                    received
                );

                return false;
            }

            rx_hash = hash_step(rx_hash, received);
            rx_count++;
        }

        if (tx_count < STRESS_TEST_BYTES) {
            uint8_t byte =
                (uint8_t)(tx_count & 0xFFu);

            if (hs_try_send_byte(pio, sm_tx, byte)) {
                tx_hash = hash_step(tx_hash, byte);
                tx_count++;
            }
        }

        if (time_reached(deadline)) {
            printf(
                "[FAIL] Stress test timeout: "
                "TX=%u, RX=%u\n",
                tx_count,
                rx_count
            );

            return false;
        }

        tight_loop_contents();
    }

    // Phase 4: Verify data integrity.

    printf("[TEST B] TX count = %u\n", tx_count);
    printf("[TEST B] RX count = %u\n", rx_count);

    printf("[TEST B] TX hash = 0x%08lX\n",
           (unsigned long)tx_hash);

    printf("[TEST B] RX hash = 0x%08lX\n",
           (unsigned long)rx_hash);

    if (
        tx_count != STRESS_TEST_BYTES ||
        rx_count != STRESS_TEST_BYTES ||
        tx_hash != rx_hash
    ) {
        printf("[FAIL] Data integrity check failed\n");
        return false;
    }

    printf("[PASS] TEST B OK\n");

    return true;
}

// ---------------- Main ----------------

int main(void) {
    stdio_init_all();

    sleep_ms(1500);

    printf("\n====================================\n");
    printf(" RP2040 PIO Handshake Protocol\n");
    printf("====================================\n");

    printf("[INFO] Build: %s\n", BUILD_TAG);

    PIO pio = pio0;

    const uint sm_tx = 0;
    const uint sm_rx = 1;

    uint off_tx =
        pio_add_program(pio, &hs_tx_program);

    uint off_rx =
        pio_add_program(pio, &hs_rx_program);

    const float clkdiv = 8.0f;

    hs_tx_init(pio, sm_tx, off_tx, clkdiv);
    hs_rx_init(pio, sm_rx, off_rx, clkdiv);

    // Start both state machines synchronously.
    pio_enable_sm_mask_in_sync(
        pio,
        (1u << sm_tx) | (1u << sm_rx)
    );

    printf("\n[INFO] Hardware connections:\n");

    printf("  DATA : GP%d -> GP%d\n", TX_DATA, RX_DATA);
    printf("  CLK  : GP%d -> GP%d\n", TX_CLK, RX_CLK);
    printf("  READY: GP%d -> GP%d\n", RX_READY, TX_READY);

    printf("\n[INFO] PIO clock divider: %.1f\n", clkdiv);

    bool test_a_passed =
        test_patterns(pio, sm_tx, sm_rx);

    bool test_b_passed = false;

    if (test_a_passed) {
        test_b_passed =
            test_backpressure(pio, sm_tx, sm_rx);
    }

    printf("\n====================================\n");
    printf(" Test summary\n");
    printf("====================================\n");

    printf("Pattern loopback : %s\n",
           test_a_passed ? "PASS" : "FAIL");

    printf("FIFO backpressure: %s\n",
           !test_a_passed
               ? "SKIPPED"
               : (test_b_passed ? "PASS" : "FAIL"));

    if (test_a_passed && test_b_passed) {
        printf("\n[SUCCESS] All tests passed.\n");
    } else {
        printf("\n[ERROR] Test execution failed.\n");
    }

    while (true) {
        sleep_ms(1000);
    }
}
