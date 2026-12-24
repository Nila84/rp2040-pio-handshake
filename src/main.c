#include <stdbool.h>
#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/pio.h"
#include "handshake.pio.h"

#define BUILD_TAG __DATE__ " " __TIME__

// ---------------- Pin plan (CHANGE HERE if you want) ----------------
// IMPORTANT: RX uses wait pin 1 as CLK, so RX_CLK must be RX_DATA + 1.
#define TX_DATA   2
#define TX_CLK    3
#define TX_READY  4  // input to TX (from RX_READY)

#define RX_DATA   6
#define RX_CLK    7  // must be RX_DATA+1
#define RX_READY  8  // output from RX (to TX_READY)

#if (RX_CLK != RX_DATA + 1)
#error "RX_CLK must be RX_DATA + 1 because PIO waits on pin 1 for CLK"
#endif
// -------------------------------------------------------------------

static inline uint32_t build_frame10(uint8_t b) {
    // START=1, DATA=D7..D0, STOP=1  => 10 bits
    uint32_t f = (1u << 9) | ((uint32_t)b << 1) | 1u;
    // Align to MSBs so OUT shift-left emits START first
    return f << (32 - 10);
}

static void hs_tx_init(PIO pio, uint sm, uint offset, float clkdiv) {
    pio_sm_config c = hs_tx_program_get_default_config(offset);

    sm_config_set_out_pins(&c, TX_DATA, 1);
    sm_config_set_sideset_pins(&c, TX_CLK);
    sm_config_set_in_pins(&c, TX_READY);

    // shift_left = false means shift to left? (RP2040 SDK: "shift_left" true shifts left)
    // We want to shift LEFT (MSB-first) => set shift_left=true.
    sm_config_set_out_shift(&c, true /*shift_left*/, false /*autopull*/, 0);
    sm_config_set_clkdiv(&c, clkdiv);

    pio_gpio_init(pio, TX_DATA);
    pio_gpio_init(pio, TX_CLK);
    pio_gpio_init(pio, TX_READY);

    pio_sm_set_consecutive_pindirs(pio, sm, TX_DATA, 1, true);
    pio_sm_set_consecutive_pindirs(pio, sm, TX_CLK, 1, true);
    pio_sm_set_consecutive_pindirs(pio, sm, TX_READY, 1, false);

    pio_sm_init(pio, sm, offset, &c);
    pio_sm_set_enabled(pio, sm, true);
}

static void hs_rx_init(PIO pio, uint sm, uint offset, float clkdiv) {
    pio_sm_config c = hs_rx_program_get_default_config(offset);

    // in_base = RX_DATA => pin0=DATA, pin1=CLK
    sm_config_set_in_pins(&c, RX_DATA);
    sm_config_set_in_shift(&c, true /*shift_left*/, false /*autopush*/, 0);

    sm_config_set_set_pins(&c, RX_READY, 1);

    // READY control via MOV STATUS
    // STATUS_RX_LESSTHAN with threshold N: status=1 when RX level < N else 0
    sm_config_set_mov_status(&c, STATUS_RX_LESSTHAN, 7);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);

    sm_config_set_clkdiv(&c, clkdiv);

    pio_gpio_init(pio, RX_DATA);
    pio_gpio_init(pio, RX_CLK);
    pio_gpio_init(pio, RX_READY);

    pio_sm_set_consecutive_pindirs(pio, sm, RX_DATA, 2, false);   // DATA+CLK are inputs
    pio_sm_set_consecutive_pindirs(pio, sm, RX_READY, 1, true);  // READY is output

    pio_sm_init(pio, sm, offset, &c);
    pio_sm_set_enabled(pio, sm, true);
}

static inline void hs_send_byte(PIO pio, uint sm_tx, uint8_t b) {
    uint32_t frame = build_frame10(b);

    // Wait until TX FIFO has space (so we can print diagnostics instead of blocking forever)
    absolute_time_t t0 = get_absolute_time();
    bool warned = false;

    while (pio_sm_is_tx_fifo_full(pio, sm_tx)) {
        if (!warned && absolute_time_diff_us(t0, get_absolute_time()) > 200000) { // 200 ms
            // If TX FIFO stays full, TX SM is probably stalled (READY low or RX not running)
            int r = gpio_get(TX_READY);
            printf("[WARN] TX FIFO full >200ms. Possible stall. TX_READY(pin %d)=%d\n", TX_READY, r);
            warned = true;
        }
        tight_loop_contents();
    }

    pio_sm_put(pio, sm_tx, frame);
}


static inline bool hs_try_read_byte(PIO pio, uint sm_rx, uint8_t *out) {
    if (pio_sm_is_rx_fifo_empty(pio, sm_rx)) return false;
    uint32_t w = pio_sm_get(pio, sm_rx);
    *out = (uint8_t)(w & 0xFF);
    return true;
}

// Simple hash for "no-loss/no-dup" sanity
static inline uint32_t hash_step(uint32_t h, uint8_t b) {
    return (h * 16777619u) ^ b; // FNV-like
}

int main() {
    stdio_init_all();
    sleep_ms(1500);
    printf("\n[HS] PIO Handshake Loopback Test\n");
    printf("[HS] Build: %s\n", BUILD_TAG);

    // Load programs
    PIO pio = pio0;
    uint sm_tx = 0;
    uint sm_rx = 1;

    uint off_tx = pio_add_program(pio, &hs_tx_program);
    uint off_rx = pio_add_program(pio, &hs_rx_program);

    // Slow down clocks for easier bring-up
    float clkdiv = 8.0f;

    hs_tx_init(pio, sm_tx, off_tx, clkdiv);
    hs_rx_init(pio, sm_rx, off_rx, clkdiv);

    printf("[HS] Pins:\n");
    printf("  TX: DATA=%d CLK=%d READY_IN=%d\n", TX_DATA, TX_CLK, TX_READY);
    printf("  RX: DATA=%d CLK=%d READY_OUT=%d (NOTE RX_CLK must be RX_DATA+1)\n", RX_DATA, RX_CLK, RX_READY);
    printf("[HS] Wire loopback:\n");
    printf("  TX_DATA -> RX_DATA\n");
    printf("  TX_CLK  -> RX_CLK\n");
    printf("  RX_READY_OUT -> TX_READY_IN\n\n");

    // ---------------- TEST A: pattern bytes ----------------
    uint8_t pat[] = {0x55, 0xAA, 0x00, 0xFF, 0x0C, 'H', 'i', '!'};
    printf("[TEST A] Sending %u bytes...\n", (unsigned)sizeof(pat));

    for (unsigned i = 0; i < sizeof(pat); i++) {
        printf("[TX] 0x%02X\n", pat[i]);
        hs_send_byte(pio, sm_tx, pat[i]);

        // Wait until one byte arrives (with timeout)
        absolute_time_t t0 = get_absolute_time();
        while (true) {
            uint8_t r;
            if (hs_try_read_byte(pio, sm_rx, &r)) {
                printf("[RX] 0x%02X\n", r);
                if (r != pat[i]) {
                    printf("[FAIL] Mismatch at i=%u: sent 0x%02X got 0x%02X\n", i, pat[i], r);
                    while (1) tight_loop_contents();
                }
                break;
            }
            if (absolute_time_diff_us(t0, get_absolute_time()) > 2000000) { // 2s
                printf("[FAIL] Timeout waiting RX at i=%u\n", i);
                while (1) tight_loop_contents();
            }
        }
    }
    printf("[PASS] TEST A OK\n\n");

    // ---------------- TEST B: force RX FIFO fill -> READY low -> stall ----------------
    printf("[TEST B] Forcing stall by NOT reading RX for 2 seconds...\n");

    uint32_t tx_hash = 2166136261u;
    uint32_t rx_hash = 2166136261u;
    const int N = 2000;

    // Blast bytes quickly
    for (int i = 0; i < N; i++) {
        uint8_t b = (uint8_t)(i & 0xFF);
        hs_send_byte(pio, sm_tx, b);
        tx_hash = hash_step(tx_hash, b);
    }

    // Hold: don't drain RX so FIFO fills, RX_READY should go low, TX should stall naturally.
    sleep_ms(2000);

    printf("[TEST B] Now draining RX...\n");
    int rx_count = 0;
    absolute_time_t t1 = get_absolute_time();
    while (rx_count < N) {
        uint8_t b;
        if (hs_try_read_byte(pio, sm_rx, &b)) {
            rx_hash = hash_step(rx_hash, b);
            rx_count++;
        } else {
            // if TX was stalled, it will resume as READY rises
            tight_loop_contents();
        }
        if (absolute_time_diff_us(t1, get_absolute_time()) > 8000000) { // 8s
            printf("[FAIL] Timeout draining RX: got %d/%d\n", rx_count, N);
            while (1) tight_loop_contents();
        }
    }

    printf("[TEST B] TX_hash=0x%08X RX_hash=0x%08X\n", tx_hash, rx_hash);
    if (tx_hash != rx_hash) {
        printf("[FAIL] Hash mismatch (loss/dup/order issue)\n");
        while (1) tight_loop_contents();
    }
    printf("[PASS] TEST B OK\n");

    while (1) {
        sleep_ms(1000);
    }
}

