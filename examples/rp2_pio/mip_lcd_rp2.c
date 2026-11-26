/*
 * mip_lcd_rp2.c — a mip_bus_t for RP2040 / RP2350 with the Pico SDK: a PIO state machine
 * clocks the bits out, DMA feeds it, SCS is a GPIO. MIT licence.
 *
 * CMake: pico_generate_pio_header(your_target mip_lcd.pio) and link hardware_pio and
 * hardware_dma. SCLK and SI may be any two GPIOs. This version waits for DMA by blocking;
 * with an RTOS, wait on a semaphore given from the DMA interrupt instead.
 */
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "mip_lcd.h"
#include "mip_lcd.pio.h"
#include "pico/time.h"

typedef struct {
    PIO pio;
    uint sm;
    uint dma;
    uint scs;
} rp2_bus_t;

static void rp2_select(void *ctx, bool on)
{
    rp2_bus_t *b = ctx;
    if (on) {
        gpio_put(b->scs, 1);
        busy_wait_us_32(3); /* tsSCS */
    } else {
        busy_wait_us_32(1); /* thSCS */
        gpio_put(b->scs, 0);
        busy_wait_us_32(1);
    }
}

static void rp2_send(void *ctx, const uint8_t *data, size_t n)
{
    rp2_bus_t *b = ctx;
    dma_channel_wait_for_finish_blocking(b->dma); /* the previous buffer is free now */
    dma_channel_transfer_from_buffer_now(b->dma, data, (uint32_t)n);
}

static void rp2_wait(void *ctx)
{
    rp2_bus_t *b = ctx;
    dma_channel_wait_for_finish_blocking(b->dma);
    /* Then until the SM has shifted out the last bit and stalls on an empty FIFO. */
    uint32_t stall = 1u << (PIO_FDEBUG_TXSTALL_LSB + b->sm);
    b->pio->fdebug = stall;
    while (!pio_sm_is_tx_fifo_empty(b->pio, b->sm) || !(b->pio->fdebug & stall)) {
        tight_loop_contents();
    }
}

/* Set up the bus on pins sclk, si, scs at `hz` (1000000 is typical). False if no PIO SM
 * or DMA channel is free. */
bool mip_lcd_rp2_init(rp2_bus_t *b, mip_bus_t *bus, uint sclk, uint si, uint scs, uint hz)
{
    uint offset;
    if (!pio_claim_free_sm_and_add_program(&mip_lcd_program, &b->pio, &b->sm, &offset)) {
        return false;
    }
    int ch = dma_claim_unused_channel(false);
    if (ch < 0) {
        return false;
    }
    b->dma = (uint)ch;
    b->scs = scs;
    gpio_init(scs);
    gpio_put(scs, 0);
    gpio_set_dir(scs, GPIO_OUT);

    pio_sm_config c = mip_lcd_program_get_default_config(offset);
    sm_config_set_out_pins(&c, si, 1);
    sm_config_set_sideset_pins(&c, sclk);
    sm_config_set_out_shift(&c, true, true, 8); /* LSB first, autopull 8 bits */
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (4.0f * (float)hz));
    pio_gpio_init(b->pio, si);
    pio_gpio_init(b->pio, sclk);
    pio_sm_set_pins_with_mask(b->pio, b->sm, 0, (1u << si) | (1u << sclk));
    pio_sm_set_consecutive_pindirs(b->pio, b->sm, si, 1, true);
    pio_sm_set_consecutive_pindirs(b->pio, b->sm, sclk, 1, true);
    pio_sm_init(b->pio, b->sm, offset, &c);
    pio_sm_set_enabled(b->pio, b->sm, true);

    dma_channel_config d = dma_channel_get_default_config(b->dma);
    channel_config_set_transfer_data_size(&d, DMA_SIZE_8);
    channel_config_set_read_increment(&d, true);
    channel_config_set_write_increment(&d, false);
    channel_config_set_dreq(&d, pio_get_dreq(b->pio, b->sm, true));
    dma_channel_configure(b->dma, &d, &b->pio->txf[b->sm], NULL, 0, false);

    bus->ctx = b;
    bus->select = rp2_select;
    bus->send = rp2_send;
    bus->wait = rp2_wait;
    return true;
}
