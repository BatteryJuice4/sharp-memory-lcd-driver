/*
 * mip_lcd.h — Sharp memory-in-pixel (memory LCD) panels, MCU-independent.
 * https://github.com/BatteryJuice4/sharp-memory-lcd-driver — MIT licence.
 *
 * Written from Sharp's spec LCP2111038A (LS044Q7DH01, 4.4" 320 x 240), §6-5 and §6-6.
 * A frame is SCS high, the mode bits M0 M1 M2 and 5 dummy bits, then for each gate line
 * its 8-bit address, the line's pixels (D1 first) and 8 dummy bits, and 8 more dummy bits
 * after the last line; several lines may follow one another in one frame. Everything is
 * sent least significant bit first: line 1 has AG0 = H, line 240 has AG4..AG7 = H. All
 * Clear (M2) writes white. Sharp's other black-and-white memory LCDs with 8-bit line
 * addresses (LS013B7DH03, LS027B7DH01, ...) use the same protocol; panels with more than
 * 255 lines (10-bit addresses) are not supported.
 *
 * COM inversion: with EXTMODE tied high the panel takes it from the EXTCOMIN pin (a 1-20
 * Hz square wave from a timer or an RTC) and M1 is ignored. With EXTMODE low, toggle
 * `vcom` (mip_lcd_toggle_vcom) at about 1 Hz; the driver sends it as M1 in every frame.
 *
 * Not stated in LCP2111038A, so assumed from Sharp's other memory LCDs: a pixel bit of 1
 * is white. Clear `white_one` if the image comes out inverted.
 *
 * The driver keeps a 1-bit copy of what the panel shows (`shadow`) and sends only the
 * lines whose pixels changed. This matters when the panel is used rotated 90 degrees:
 * every screen row then crosses every gate line, so "send the changed rows" alone would
 * mean the whole screen every time.
 *
 * You provide a small bus (mip_bus_t: chip select, send, wait) and say where pixels come
 * from (a mip_pixel_fn, or mip_px_1bpp for a plain 1-bit framebuffer). No allocation, no
 * platform headers.
 *
 * UNTESTED ON HARDWARE: verified against the spec sheet with a host unit test only.
 */
#ifndef MIP_LCD_H
#define MIP_LCD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MIP_LINE_MAX_PX 400 /* longest gate line supported (pixels) */
#define MIP_LINES_MAX   255 /* 8-bit gate line addresses */

/* Mode byte (sent LSB first: bit 0 = M0). */
#define MIP_M0_UPDATE 0x01u /* data update */
#define MIP_M1_VCOM   0x02u /* frame inversion (EXTMODE = L only) */
#define MIP_M2_CLEAR  0x04u /* all clear */

typedef struct {
    void *ctx;
    /* SCS: true = high (selected). Include the setup time after rising (tsSCS, 3 us on the
     * LS044Q7DH01) and the hold time before falling (thSCS, 1 us; the driver calls wait()
     * first, so the last bit is out). */
    void (*select)(void *ctx, bool on);
    /* Send n bytes, each LSB first, at the panel's clock (1-2 MHz on the LS044Q7DH01).
     * May return before they are out (DMA), but must first wait for the previous send to
     * finish: the driver reuses a buffer once the send after it has returned. */
    void (*send)(void *ctx, const uint8_t *data, size_t n);
    /* Wait until everything sent is out on the wire. */
    void (*wait)(void *ctx);
} mip_bus_t;

/* How your screen sits on the panel. x runs along a screen row, y down the screen. */
typedef enum {
    MIP_ROT_0 = 0, /* screen row y = gate line y + 1, x = pixel x */
    MIP_ROT_90,    /* panel turned 90 degrees clockwise (gate line 1 on the right) */
    MIP_ROT_180,   /* upside down */
    MIP_ROT_270,   /* panel turned 90 degrees anticlockwise (gate line 1 on the left) */
} mip_rot_t;

/* Is screen pixel (x, y) white? */
typedef bool (*mip_pixel_fn)(void *ctx, int x, int y);

/* A plain 1-bit framebuffer for mip_px_1bpp. */
typedef struct {
    const uint8_t *data;
    int stride;     /* bytes per row */
    bool msb_first; /* pixel x is bit 7 - (x & 7) of its byte, else bit x & 7 */
    bool one_white; /* a set bit is white */
} mip_fb1_t;

/* mip_pixel_fn for a mip_fb1_t (pass the mip_fb1_t as ctx). */
bool mip_px_1bpp(void *ctx, int x, int y);

typedef struct {
    const mip_bus_t *bus;
    int16_t panel_w; /* pixels per gate line (the panel's native width), multiple of 8 */
    int16_t panel_h; /* gate lines (native height) */
    uint8_t rot;     /* mip_rot_t */
    bool white_one;  /* a pixel bit of 1 is white (true on Sharp's panels) */
    bool vcom;       /* M1, for EXTMODE = L (mip_lcd_toggle_vcom) */
    uint8_t *shadow; /* panel_h * panel_w / 8 bytes, yours: what the panel shows */
    uint8_t buf_mode; /* mode byte being sent */
    uint8_t buf[2][MIP_LINE_MAX_PX / 8 + 2]; /* line packets being sent */
} mip_lcd_t;

/* Screen size in your orientation. */
int mip_lcd_screen_w(const mip_lcd_t *m);
int mip_lcd_screen_h(const mip_lcd_t *m);

/* Check the settings and mark the shadow white (the state after mip_lcd_clear). False if
 * the panel size or rotation is not supported. Sends nothing. */
bool mip_lcd_init(mip_lcd_t *m);

/* All Clear: the panel's memory becomes white, and so does the shadow. Also the pixel
 * memory initialisation of the power-on and power-off sequences. */
void mip_lcd_clear(mip_lcd_t *m);

/* EXTMODE = L only: flip M1 and send a display-mode frame carrying it. Call at a steady
 * rate (about 1 Hz; the LS044Q7DH01 allows 0.5-10 Hz COM frequency). */
void mip_lcd_toggle_vcom(mip_lcd_t *m);

/*
 * Bring the panel up to date with screen rows [y0, y1]: every pixel in those rows is read
 * through `white` and the gate lines that differ from the shadow are sent, in one frame.
 * `all` resends every line of the screen whatever changed (Sharp recommends rewriting
 * now and then against static, LCP2111038A p.4). Returns the number of lines sent.
 */
int mip_lcd_update(mip_lcd_t *m, mip_pixel_fn white, void *ctx, int y0, int y1, bool all);

#ifdef __cplusplus
}
#endif

#endif /* MIP_LCD_H */
