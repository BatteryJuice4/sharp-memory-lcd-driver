/*
 * test_mip_lcd.c — the Sharp memory LCD frames (src/mip_lcd.c) against a fake bus.
 * https://github.com/BatteryJuice4/sharp-memory-lcd-driver — MIT licence.
 *
 * The fake bus behaves like DMA: it reads a buffer only when the next send starts or on
 * wait, so a driver that reused a buffer too early would show up as wrong bytes. Checks
 * the format from LCP2111038A §6-5/6-6 (mode byte, LSB-first address from 1, 320 pixel
 * bits, 8 dummy bits per line, 8 more at the end), All Clear, the rotations, the
 * changed-lines-only rule, the pixel polarity, the VCOM flag and the 1-bit helper.
 */
#include <string.h>

#include "mip_lcd.h"
#include "test.h"

#define W 240 /* portrait screen */
#define H 320

static uint8_t g_out[16384];
static int g_n;
static int g_selects, g_deselects;
static bool g_selected;
static const uint8_t *g_pending;
static size_t g_pending_n;
static bool g_bad; /* data sent while not selected */

static void flush_pending(void)
{
    if (g_pending) {
        memcpy(g_out + g_n, g_pending, g_pending_n);
        g_n += (int)g_pending_n;
        g_pending = NULL;
    }
}

static void f_select(void *ctx, bool on)
{
    (void)ctx;
    if (on) {
        g_selects++;
    } else {
        flush_pending(); /* must have waited already; checked below */
        g_deselects++;
    }
    g_selected = on;
}

static void f_send(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    if (!g_selected) {
        g_bad = true;
    }
    flush_pending(); /* the previous transfer completes now */
    g_pending = d;
    g_pending_n = n;
}

static void f_wait(void *ctx)
{
    (void)ctx;
    flush_pending();
}

static const mip_bus_t g_bus = {NULL, f_select, f_send, f_wait};

static uint8_t g_shadow[240 * 40];
static uint8_t g_fb[W * H / 2];

static void reset_out(void)
{
    g_n = 0;
    g_selects = g_deselects = 0;
}

static void fb_fill(uint8_t c)
{
    memset(g_fb, (uint8_t)(c | (c << 4)), sizeof(g_fb));
}

static void fb_set(int x, int y, uint8_t c)
{
    int i = y * W + x;
    if (i & 1) {
        g_fb[i / 2] = (uint8_t)((g_fb[i / 2] & 0x0F) | (c << 4));
    } else {
        g_fb[i / 2] = (uint8_t)((g_fb[i / 2] & 0xF0) | c);
    }
}

/* The test's screen: 4 bits per pixel, value 7 = white (any other value is black). */
static bool px4(void *ctx, int x, int y)
{
    int w = *(const int *)ctx;
    int i = y * w + x;
    uint8_t b = g_fb[i / 2];
    return ((i & 1) ? (b >> 4) : (b & 0x0F)) == 7;
}
static int g_w = W;

/* Offset of line packet `i` (0-based, in sending order) in g_out. */
static int pkt(int i)
{
    return 1 + i * (40 + 2);
}

int main(void)
{
    mip_lcd_t m = {.bus = &g_bus, .panel_w = 320, .panel_h = 240, .rot = MIP_ROT_90,
                   .white_one = true, .shadow = g_shadow};
    CHECK(mip_lcd_init(&m));
    CHECK_EQ(mip_lcd_screen_w(&m), W);
    CHECK_EQ(mip_lcd_screen_h(&m), H);

    /* ---- bad sizes are refused ---- */
    mip_lcd_t bad = m;
    bad.panel_w = 321;
    CHECK(!mip_lcd_init(&bad));
    bad = m;
    bad.panel_h = 300;
    CHECK(!mip_lcd_init(&bad));

    /* ---- All Clear: M2 then dummies, inside one SCS frame ---- */
    reset_out();
    mip_lcd_clear(&m);
    CHECK_EQ(g_n, 2);
    CHECK_EQ(g_out[0], 0x04); /* M0 L, M1 L, M2 H (LSB first) */
    CHECK_EQ(g_out[1], 0x00);
    CHECK_EQ(g_selects, 1);
    CHECK_EQ(g_deselects, 1);

    /* ---- a white screen after a clear changes nothing: no frame at all ---- */
    fb_fill(7);
    reset_out();
    CHECK_EQ(mip_lcd_update(&m, px4, &g_w, 0, H - 1, false), 0);
    CHECK_EQ(g_n, 0);
    CHECK_EQ(g_selects, 0);

    /* ---- `all` sends every line: mode, 240 x (address, 40 bytes, dummy), trailer ---- */
    reset_out();
    CHECK_EQ(mip_lcd_update(&m, px4, &g_w, 0, 0, true), 240);
    CHECK_EQ(g_n, 1 + 240 * 42 + 1);
    CHECK_EQ(g_out[0], 0x01); /* M0 = H: data update */
    bool addrs_ok = true, data_ok = true;
    for (int i = 0; i < 240; i++) {
        addrs_ok &= g_out[pkt(i)] == i + 1; /* lines from 1, LSB-first byte = the number */
        for (int b = 0; b < 40; b++) {
            data_ok &= g_out[pkt(i) + 1 + b] == 0xFF; /* white = 1 */
        }
        data_ok &= g_out[pkt(i) + 41] == 0x00;
    }
    CHECK(addrs_ok);
    CHECK(data_ok);
    CHECK_EQ(g_out[g_n - 1], 0x00);
    CHECK_EQ(g_selects, 1);
    CHECK_EQ(g_deselects, 1);
    CHECK(!g_bad);

    /* ---- one black pixel, rotated 90: screen (5, 10) is line 240-5 = 235, pixel 11 ---- */
    fb_set(5, 10, 0);
    reset_out();
    CHECK_EQ(mip_lcd_update(&m, px4, &g_w, 10, 10, false), 1);
    CHECK_EQ(g_n, 1 + 42 + 1);
    CHECK_EQ(g_out[pkt(0)], 235);
    CHECK_EQ(g_out[pkt(0) + 1 + 1], (uint8_t)~(1u << 2)); /* pixel index 10: byte 1, bit 2 */
    CHECK_EQ(g_out[pkt(0) + 1 + 0], 0xFF);
    CHECK_EQ(g_shadow[234 * 40 + 1], (uint8_t)~(1u << 2));

    /* ---- rows outside [y0, y1] are not looked at ---- */
    fb_set(6, 200, 0);
    reset_out();
    CHECK_EQ(mip_lcd_update(&m, px4, &g_w, 0, 199, false), 0);
    CHECK_EQ(mip_lcd_update(&m, px4, &g_w, 200, 200, false), 1);
    CHECK_EQ(g_out[pkt(0)], 240 - 6);

    /* ---- several changed lines go in one frame, in order, buffers not clobbered ---- */
    for (int x = 0; x < 8; x++) {
        fb_set(100 + x, 50, (uint8_t)(x & 1 ? 4 : 0)); /* red counts as black too */
    }
    reset_out();
    CHECK_EQ(mip_lcd_update(&m, px4, &g_w, 50, 50, false), 8);
    CHECK_EQ(g_selects, 1);
    CHECK_EQ(g_n, 1 + 8 * 42 + 1);
    bool order_ok = true;
    for (int i = 0; i < 8; i++) {
        int line = 240 - (107 - i); /* lines ascend, so screen x descends */
        order_ok &= g_out[pkt(i)] == line;
        order_ok &= g_out[pkt(i) + 1 + 50 / 8] == (uint8_t)~(1u << (50 % 8));
        order_ok &= g_out[pkt(i) + 41] == 0x00;
    }
    CHECK(order_ok);

    /* ---- writing the same picture again sends nothing ---- */
    reset_out();
    CHECK_EQ(mip_lcd_update(&m, px4, &g_w, 0, H - 1, false), 0);

    /* ---- back to white: those lines go white again ---- */
    fb_fill(7);
    reset_out();
    CHECK_EQ(mip_lcd_update(&m, px4, &g_w, 0, H - 1, false), 10);

    /* ---- rotated 270: screen (5, 10) is line 6, pixel 320-10 = 310 ---- */
    mip_lcd_t m2 = m;
    m2.rot = MIP_ROT_270;
    CHECK(mip_lcd_init(&m2));
    fb_set(5, 10, 0);
    reset_out();
    CHECK_EQ(mip_lcd_update(&m2, px4, &g_w, 10, 10, false), 1);
    CHECK_EQ(g_out[pkt(0)], 6);
    CHECK_EQ(g_out[pkt(0) + 1 + 309 / 8], (uint8_t)~(1u << (309 % 8)));

    /* ---- inverted polarity: white is 0 ---- */
    mip_lcd_t m3 = m;
    m3.white_one = false;
    CHECK(mip_lcd_init(&m3));
    CHECK_EQ(g_shadow[0], 0x00);
    reset_out();
    CHECK_EQ(mip_lcd_update(&m3, px4, &g_w, 10, 10, false), 1);
    CHECK_EQ(g_out[pkt(0) + 1 + 1], (uint8_t)(1u << 2));

    /* ---- a panel that is portrait already: rows are lines, only those rows are sent ---- */
    static uint8_t sh4[320 * 30];
    mip_lcd_t m4 = {.bus = &g_bus, .panel_w = 240, .panel_h = 240, .rot = MIP_ROT_0,
                    .white_one = true, .shadow = sh4};
    CHECK(mip_lcd_init(&m4));
    fb_fill(7);
    memset(g_fb, 0x00, 240 / 2); /* screen row 0 (width 240) black */
    reset_out();
    CHECK_EQ(mip_lcd_update(&m4, px4, &g_w, 0, 3, false), 1);
    CHECK_EQ(g_out[pkt(0) - 1 + 1], 1);
    CHECK_EQ(g_out[2 + 0], 0x00);

    /* ---- upside down: screen (5, 10) is line 240-10 = 230, pixel 320-1-5 = 314 ---- */
    static uint8_t sh5[240 * 40];
    int w5 = 320;
    mip_lcd_t m5 = {.bus = &g_bus, .panel_w = 320, .panel_h = 240, .rot = MIP_ROT_180,
                    .white_one = true, .shadow = sh5};
    CHECK(mip_lcd_init(&m5));
    CHECK_EQ(mip_lcd_screen_w(&m5), 320);
    memset(g_fb, 0x77, sizeof(g_fb)); /* the same buffer, read as 320 x 240 */
    {
        int i = 10 * 320 + 5;
        g_fb[i / 2] = (uint8_t)((i & 1) ? 0x07 : 0x70);
    }
    reset_out();
    CHECK_EQ(mip_lcd_update(&m5, px4, &w5, 10, 10, false), 1);
    CHECK_EQ(g_out[pkt(0)], 230);
    CHECK_EQ(g_out[pkt(0) + 1 + 314 / 8], (uint8_t)~(1u << (314 % 8)));
    {
        int i = 200 * 320 + 5; /* row 200 = line 40: outside rows 10..10, so not looked at */
        g_fb[i / 2] = (uint8_t)((i & 1) ? 0x07 : 0x70);
    }
    reset_out();
    CHECK_EQ(mip_lcd_update(&m5, px4, &w5, 10, 10, false), 0);
    CHECK_EQ(mip_lcd_update(&m5, px4, &w5, 200, 200, false), 1);
    CHECK_EQ(g_out[pkt(0)], 40);

    /* ---- VCOM (EXTMODE = L): toggling sends M1 in a display-mode frame, then in updates ---- */
    reset_out();
    mip_lcd_toggle_vcom(&m5);
    CHECK_EQ(g_n, 2);
    CHECK_EQ(g_out[0], 0x02); /* M0 L, M1 H, M2 L */
    memset(g_fb, 0x77, sizeof(g_fb));
    reset_out();
    CHECK_EQ(mip_lcd_update(&m5, px4, &w5, 10, 10, false), 1);
    CHECK_EQ(g_out[0], 0x03); /* M0 H, M1 H */
    reset_out();
    mip_lcd_clear(&m5);
    CHECK_EQ(g_out[0], 0x06); /* M2 H, M1 H */

    /* ---- the 1-bit framebuffer helper, both bit orders and polarities ---- */
    uint8_t fb1[2 * 2] = {0x01, 0x80, 0x00, 0x00}; /* 16 x 2 */
    mip_fb1_t f = {fb1, 2, false, true};
    CHECK(mip_px_1bpp(&f, 0, 0));
    CHECK(!mip_px_1bpp(&f, 7, 0));
    CHECK(mip_px_1bpp(&f, 15, 0));
    CHECK(!mip_px_1bpp(&f, 0, 1));
    f.msb_first = true;
    CHECK(mip_px_1bpp(&f, 7, 0));
    CHECK(mip_px_1bpp(&f, 8, 0));
    CHECK(!mip_px_1bpp(&f, 0, 0));
    f.one_white = false;
    CHECK(!mip_px_1bpp(&f, 7, 0));
    CHECK(mip_px_1bpp(&f, 0, 1));

    CHECK(!g_bad);
    TEST_MAIN_END();
}
