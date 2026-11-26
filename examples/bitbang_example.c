/*
 * bitbang_example.c — the smallest possible mip_bus_t: three GPIOs, bit-banged.
 * Replace gpio_write() and delay_us() with your platform's. MIT licence.
 *
 * Fine for a first test of a panel; for real use, a hardware SPI (with the bytes
 * bit-reversed, since most SPI peripherals send MSB first) or the RP2 PIO example is
 * faster. The panel's clock limit is 1-2 MHz.
 */
#include <stdbool.h>
#include <stdint.h>

#include "mip_lcd.h"

#define PIN_SCLK 2
#define PIN_SI   3
#define PIN_SCS  4

extern void gpio_write(int pin, bool high); /* your platform */
extern void delay_us(unsigned us);          /* your platform */

static void bb_select(void *ctx, bool on)
{
    (void)ctx;
    if (on) {
        gpio_write(PIN_SCS, true);
        delay_us(3); /* tsSCS */
    } else {
        delay_us(1); /* thSCS */
        gpio_write(PIN_SCS, false);
        delay_us(1);
    }
}

static void bb_send(void *ctx, const uint8_t *data, size_t n)
{
    (void)ctx;
    for (size_t i = 0; i < n; i++) {
        for (int b = 0; b < 8; b++) { /* LSB first */
            gpio_write(PIN_SI, (data[i] >> b) & 1u);
            delay_us(1);
            gpio_write(PIN_SCLK, true); /* the panel samples on the rising edge */
            delay_us(1);
            gpio_write(PIN_SCLK, false);
        }
    }
}

static void bb_wait(void *ctx)
{
    (void)ctx; /* bb_send returns when the bits are out */
}

static const mip_bus_t bus = {NULL, bb_select, bb_send, bb_wait};
static uint8_t shadow[240 * 320 / 8];
static uint8_t framebuffer[240 * 320 / 8]; /* your 1-bit drawing, 240 x 320 portrait */

static mip_lcd_t lcd = {
    .bus = &bus,
    .panel_w = 320, /* LS044Q7DH01: 320 pixels per line, 240 lines */
    .panel_h = 240,
    .rot = MIP_ROT_90, /* used in portrait */
    .white_one = true,
    .shadow = shadow,
};

void example(void)
{
    /* Power-on (LCP2111038A §6-2): 5 V on; clear; DISP high; >= 100 us; start EXTCOMIN
     * (or, with EXTMODE low, call mip_lcd_toggle_vcom() about once a second). */
    mip_lcd_init(&lcd);
    mip_lcd_clear(&lcd);

    /* ... draw into framebuffer: 1 bit per pixel, 30 bytes per row, bit 7 = leftmost ... */
    mip_fb1_t fb = {framebuffer, 240 / 8, true, false}; /* MSB first, set bit = black */
    mip_lcd_update(&lcd, mip_px_1bpp, &fb, 0, mip_lcd_screen_h(&lcd) - 1, false);
}
