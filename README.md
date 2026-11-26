# sharp-memory-lcd-driver

A small, MCU-independent C driver for **Sharp memory-in-pixel LCDs** (the reflective,
always-on black-and-white "memory LCDs"), written from Sharp's spec sheet for the
**LS044Q7DH01** (4.4", 320 × 240, spec LCP2111038A). Sharp's other monochrome memory LCDs
with 8-bit line addresses (LS013B7DH03, LS027B7DH01, ...) use the same serial protocol.

- **No platform code.** You give it three small callbacks (chip select, send bytes, wait);
  it builds every frame. The same code runs on a PC (the unit test) and any MCU.
- **Sends only what changed.** It keeps a 1-bit copy of what the panel shows and sends only
  the gate lines that differ. That matters most when the panel is used **rotated 90°**
  (portrait on a landscape panel): every screen row then crosses every panel line, and
  redrawing "the changed rows" would otherwise mean the whole screen every time.
- **Rotation** 0 / 90 / 180 / 270, **any pixel source** (a callback per pixel, or the
  included helper for a plain 1-bit framebuffer), **DMA-friendly** (two line buffers in
  turn, so the next line is built while the last one goes out).
- No allocation, C11, MIT licence.

## Status

> ⚠️ **Untested on real hardware.** The author does not have the panel yet. The frame
> format is checked against the spec sheet by a host unit test (and the test was itself
> checked by breaking the driver on purpose).

**Not stated in the LS044Q7DH01 spec, assumed:** a pixel bit of **1 is white** (as on
Sharp's other memory LCDs; set `white_one = false` if your image is inverted). Which edge
of the glass is line 1 depends on your mounting: try another `rot` if it is upside down.

Panels with more than 255 lines (10-bit addresses, e.g. LS032B7DD02) and JDI's colour
memory LCDs are not supported.

## Using it

```c
#include "mip_lcd.h"

static uint8_t shadow[240 * 320 / 8];
static mip_lcd_t lcd = {
    .bus = &my_bus,          /* your select / send / wait */
    .panel_w = 320,          /* pixels per gate line (native) */
    .panel_h = 240,          /* gate lines (native) */
    .rot = MIP_ROT_90,       /* use it as 240 x 320 portrait */
    .white_one = true,
    .shadow = shadow,
};

mip_lcd_init(&lcd);          /* checks the settings; sends nothing */
mip_lcd_clear(&lcd);         /* All Clear: part of the power-on sequence */

/* Draw into your own framebuffer, then push the rows you touched: */
mip_fb1_t fb = {my_pixels, 240 / 8, true, false};   /* MSB = leftmost, set bit = black */
mip_lcd_update(&lcd, mip_px_1bpp, &fb, y0, y1, false);
```

Any framebuffer format works: pass your own `bool white(void *ctx, int x, int y)`.

### The bus

| callback | what it must do |
|---|---|
| `select(ctx, on)` | SCS **high** = selected. After raising it wait tsSCS (3 µs); before lowering it wait thSCS (1 µs). |
| `send(ctx, data, n)` | Clock out `n` bytes **LSB first**, at 1–2 MHz (LS044Q7DH01). It may return early (DMA) but must first wait for the previous `send`. |
| `wait(ctx)` | Return when every bit is out. |

Most hardware SPI peripherals send MSB first: either bit-reverse the bytes in `send` or
use LSB-first mode if yours has one. Examples:

- `examples/bitbang_example.c`: three GPIOs, for any MCU.
- `examples/rp2_pio/`: RP2040 / RP2350 (Pico SDK), a PIO state machine fed by DMA.

### COM inversion (needed, or the panel degrades)

The liquid crystal must be driven with alternating polarity, 0.5–10 Hz.
- **EXTMODE tied high:** feed a 1–20 Hz square wave (a timer, or an RTC's 1 Hz clock
  output) into EXTCOMIN. The driver has nothing to do.
- **EXTMODE tied low:** call `mip_lcd_toggle_vcom()` about once a second; the driver also
  sends the current polarity in every update.

### Power sequence (LS044Q7DH01, spec §6-2)

On: 5 V up (VDD with or before VDDA) → `mip_lcd_clear()` → DISP high → ≥ 100 µs →
EXTCOMIN running → ≥ 100 µs. Off: `mip_lcd_clear()` → DISP low, EXTCOMIN stopped →
≥ 100 µs → 5 V off. The pixel memory needs the supply: removing it loses the image.
The logic inputs take 3 V levels (2.7 V–VDD high).

### Care (spec p.4)

Sharp recommends showing an inverted or white image for at least an hour a day against
image retention, and rewriting the image regularly against static: pass `all = true` to
`mip_lcd_update` now and then.

## Building the test

```sh
cmake -S . -B build && cmake --build build && ctest --test-dir build
```

## Contributing

Issues and pull requests are welcome, especially reports from anyone who has run it on a
panel.

## Licence

MIT; see `LICENSE`. Sharp's spec sheet is not included (copyright); it is available from
the usual distributors.
