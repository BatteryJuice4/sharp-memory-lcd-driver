/*
 * mip_lcd.c — Sharp memory-in-pixel LCD frames (see mip_lcd.h). MIT licence.
 *
 * UNTESTED ON HARDWARE.
 */
#include "mip_lcd.h"

#include <string.h>

static bool sideways(const mip_lcd_t *m)
{
    return m->rot == MIP_ROT_90 || m->rot == MIP_ROT_270;
}

int mip_lcd_screen_w(const mip_lcd_t *m)
{
    return sideways(m) ? m->panel_h : m->panel_w;
}

int mip_lcd_screen_h(const mip_lcd_t *m)
{
    return sideways(m) ? m->panel_w : m->panel_h;
}

static int line_bytes(const mip_lcd_t *m)
{
    return m->panel_w / 8;
}

static void shadow_white(mip_lcd_t *m)
{
    memset(m->shadow, m->white_one ? 0xFF : 0x00, (size_t)m->panel_h * (size_t)line_bytes(m));
}

static uint8_t mode(const mip_lcd_t *m, uint8_t bits)
{
    return (uint8_t)(bits | (m->vcom ? MIP_M1_VCOM : 0u));
}

bool mip_lcd_init(mip_lcd_t *m)
{
    if (!m->bus || !m->shadow || m->panel_w <= 0 || m->panel_w > MIP_LINE_MAX_PX ||
        m->panel_w % 8 || m->panel_h <= 0 || m->panel_h > MIP_LINES_MAX || m->rot > MIP_ROT_270) {
        return false;
    }
    shadow_white(m);
    return true;
}

/* A frame of mode bits and dummies only: 3 mode clocks and "more than 13ck" after. */
static void short_frame(mip_lcd_t *m, uint8_t bits)
{
    uint8_t cmd[2] = {mode(m, bits), 0x00};
    m->bus->select(m->bus->ctx, true);
    m->bus->send(m->bus->ctx, cmd, sizeof(cmd));
    m->bus->wait(m->bus->ctx);
    m->bus->select(m->bus->ctx, false);
}

void mip_lcd_clear(mip_lcd_t *m)
{
    short_frame(m, MIP_M2_CLEAR);
    shadow_white(m);
}

void mip_lcd_toggle_vcom(mip_lcd_t *m)
{
    m->vcom = !m->vcom;
    short_frame(m, 0); /* display mode: memory kept */
}

bool mip_px_1bpp(void *ctx, int x, int y)
{
    const mip_fb1_t *f = (const mip_fb1_t *)ctx;
    uint8_t b = f->data[(size_t)y * (size_t)f->stride + (size_t)(x >> 3)];
    bool set = (b >> (f->msb_first ? 7 - (x & 7) : (x & 7))) & 1u;
    return set == f->one_white;
}

/* Screen position of panel pixel `p` on gate line `l` (both from 0). */
static void to_screen(const mip_lcd_t *m, int p, int l, int *x, int *y)
{
    switch (m->rot) {
    case MIP_ROT_90:
        *x = m->panel_h - 1 - l;
        *y = p;
        break;
    case MIP_ROT_180:
        *x = m->panel_w - 1 - p;
        *y = m->panel_h - 1 - l;
        break;
    case MIP_ROT_270:
        *x = l;
        *y = m->panel_w - 1 - p;
        break;
    default:
        *x = p;
        *y = l;
        break;
    }
}

int mip_lcd_update(mip_lcd_t *m, mip_pixel_fn white, void *ctx, int y0, int y1, bool all)
{
    const int sh = mip_lcd_screen_h(m);
    const int bpl = line_bytes(m);
    if (all) {
        y0 = 0;
        y1 = sh - 1;
    }
    if (y0 < 0) {
        y0 = 0;
    }
    if (y1 > sh - 1) {
        y1 = sh - 1;
    }
    if (y0 > y1) {
        return 0;
    }

    /* Which gate lines, and which pixels along them, the rows touch. */
    int l0 = 0, l1 = m->panel_h - 1, p0 = 0, p1 = m->panel_w - 1;
    switch (m->rot) {
    case MIP_ROT_0:
        l0 = y0;
        l1 = y1;
        break;
    case MIP_ROT_180:
        l0 = m->panel_h - 1 - y1;
        l1 = m->panel_h - 1 - y0;
        break;
    case MIP_ROT_90:
        p0 = y0;
        p1 = y1;
        break;
    default:
        p0 = m->panel_w - 1 - y1;
        p1 = m->panel_w - 1 - y0;
        break;
    }

    int sent = 0, k = 0;
    for (int l = l0; l <= l1; l++) {
        uint8_t *shl = m->shadow + (size_t)l * (size_t)bpl;
        uint8_t *pkt = m->buf[k];
        uint8_t *line = pkt + 1;
        memcpy(line, shl, (size_t)bpl);
        for (int p = p0; p <= p1; p++) {
            int x, y;
            to_screen(m, p, l, &x, &y);
            bool one = white(ctx, x, y) == m->white_one;
            uint8_t bit = (uint8_t)(1u << (p & 7)); /* D1 is sent first: LSB first */
            if (one) {
                line[p >> 3] |= bit;
            } else {
                line[p >> 3] &= (uint8_t)~bit;
            }
        }
        if (!all && !memcmp(line, shl, (size_t)bpl)) {
            continue;
        }
        memcpy(shl, line, (size_t)bpl);
        if (sent == 0) {
            m->buf_mode = mode(m, MIP_M0_UPDATE);
            m->bus->select(m->bus->ctx, true);
            m->bus->send(m->bus->ctx, &m->buf_mode, 1);
        }
        pkt[0] = (uint8_t)(l + 1); /* gate line address, from 1 */
        pkt[1 + bpl] = 0x00;       /* 8 dummy clocks */
        m->bus->send(m->bus->ctx, pkt, (size_t)bpl + 2);
        k ^= 1; /* the other buffer is free: the send after it has returned */
        sent++;
    }
    if (sent) {
        static const uint8_t trailer = 0x00; /* the last line's 8 more dummy clocks */
        m->bus->send(m->bus->ctx, &trailer, 1);
        m->bus->wait(m->bus->ctx);
        m->bus->select(m->bus->ctx, false);
    }
    return sent;
}
