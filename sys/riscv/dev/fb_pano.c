/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/conf.h>
#include <sys/ioctl.h>
#include <sys/tty.h>
#include <sys/proc.h>
#include <sys/uio.h>
#include <sys/errno.h>

#include <vm/vm.h>

#include <machine/machConst.h>
#include <machine/bootinfo.h>
#include <machine/pmap.h>
#include <machine/fbio.h>

#include "fb.h"

#define FB_MAX_COLS     240u
#define FB_MAX_ROWS     54u
#define FB_GLYPH_W      8u
#define FB_GLYPH_H      20u
#define FB_DEFAULT_ATTR 0x07u /* Light grey on black */

struct fb_mode_desc {
    u_int16_t width;
    u_int16_t height;
    u_int16_t h_sync_start;
    u_int16_t h_sync_end;
    u_int16_t h_total;
    u_int16_t v_sync_start;
    u_int16_t v_sync_end;
    u_int16_t v_total;
    u_int32_t pixclk_khz;
    u_int8_t  hsync_pos;
    u_int8_t  vsync_pos;
    u_int8_t  dcm_m;
    u_int8_t  dcm_d;
};

static const struct fb_mode_desc fb_modes[] = {
    {  640,  480,  656,  752,  800,  490,  492,  525,  25175, 0, 0, 64, 127 },
    {  800,  600,  840,  968, 1056,  601,  605,  628,  40000, 1, 1,  4,   5 },
    { 1024,  768, 1048, 1184, 1344,  771,  777,  806,  65000, 0, 0, 13,  10 },
    { 1280,  720, 1390, 1430, 1650,  725,  730,  750,  74250, 1, 1, 52,  35 },
    { 1280, 1024, 1328, 1440, 1688, 1025, 1028, 1066, 108000, 1, 1, 54,  25 },
    { 1920, 1080, 2008, 2052, 2200, 1084, 1089, 1125, 148500, 1, 1, 89,  30 },
};

#define NUM_FB_MODES (sizeof(fb_modes) / sizeof(fb_modes[0]))

/* Compact 8x8 ASCII font (0x20..0x7E), scaled 2x vertically to 8x16 cells */
static const u_int8_t fb_font8x8[95][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* ' ' */
    {0x18,0x3C,0x3C,0x18,0x18,0x00,0x18,0x00}, /* '!' */
    {0x6C,0x6C,0x24,0x00,0x00,0x00,0x00,0x00}, /* '"' */
    {0x6C,0xFE,0x6C,0x6C,0xFE,0x6C,0x00,0x00}, /* '#' */
    {0x18,0x7E,0xC0,0x7C,0x06,0xFC,0x18,0x00}, /* '$' */
    {0x00,0xC6,0xCC,0x18,0x30,0x66,0xC6,0x00}, /* '%' */
    {0x38,0x6C,0x38,0x76,0xDC,0xCC,0x76,0x00}, /* '&' */
    {0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00}, /* '\'' */
    {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00}, /* '(' */
    {0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00}, /* ')' */
    {0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00}, /* '*' */
    {0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00}, /* '+' */
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30}, /* ',' */
    {0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00}, /* '-' */
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}, /* '.' */
    {0x06,0x0C,0x18,0x30,0x60,0xC0,0x80,0x00}, /* '/' */
    {0x7C,0xC6,0xCE,0xDE,0xF6,0xE6,0x7C,0x00}, /* '0' */
    {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00}, /* '1' */
    {0x7C,0xC6,0x06,0x1C,0x30,0x66,0xFE,0x00}, /* '2' */
    {0x7C,0xC6,0x06,0x3C,0x06,0xC6,0x7C,0x00}, /* '3' */
    {0x1C,0x3C,0x6C,0xCC,0xFE,0x0C,0x1E,0x00}, /* '4' */
    {0xFE,0xC0,0xFC,0x06,0x06,0xC6,0x7C,0x00}, /* '5' */
    {0x38,0x60,0xC0,0xFC,0xC6,0xC6,0x7C,0x00}, /* '6' */
    {0xFE,0xC6,0x0C,0x18,0x30,0x30,0x30,0x00}, /* '7' */
    {0x7C,0xC6,0xC6,0x7C,0xC6,0xC6,0x7C,0x00}, /* '8' */
    {0x7C,0xC6,0xC6,0x7E,0x06,0x0C,0x78,0x00}, /* '9' */
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00}, /* ':' */
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x30}, /* ';' */
    {0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x00}, /* '<' */
    {0x00,0x00,0x7E,0x00,0x00,0x7E,0x00,0x00}, /* '=' */
    {0x60,0x30,0x18,0x0C,0x18,0x30,0x60,0x00}, /* '>' */
    {0x7C,0xC6,0x0C,0x18,0x18,0x00,0x18,0x00}, /* '?' */
    {0x7C,0xC6,0xDE,0xDE,0xDC,0xC0,0x7E,0x00}, /* '@' */
    {0x38,0x6C,0xC6,0xFE,0xC6,0xC6,0xC6,0x00}, /* 'A' */
    {0xFC,0x66,0x66,0x7C,0x66,0x66,0xFC,0x00}, /* 'B' */
    {0x3C,0x66,0xC0,0xC0,0xC0,0x66,0x3C,0x00}, /* 'C' */
    {0xF8,0x6C,0x66,0x66,0x66,0x6C,0xF8,0x00}, /* 'D' */
    {0xFE,0x62,0x68,0x78,0x68,0x62,0xFE,0x00}, /* 'E' */
    {0xFE,0x62,0x68,0x78,0x68,0x60,0xF0,0x00}, /* 'F' */
    {0x3C,0x66,0xC0,0xC0,0xCE,0x66,0x3E,0x00}, /* 'G' */
    {0xC6,0xC6,0xC6,0xFE,0xC6,0xC6,0xC6,0x00}, /* 'H' */
    {0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, /* 'I' */
    {0x1E,0x0C,0x0C,0x0C,0xCC,0xCC,0x78,0x00}, /* 'J' */
    {0xE6,0x66,0x6C,0x78,0x6C,0x66,0xE6,0x00}, /* 'K' */
    {0xF0,0x60,0x60,0x60,0x62,0x66,0xFE,0x00}, /* 'L' */
    {0xC6,0xEE,0xFE,0xFE,0xD6,0xC6,0xC6,0x00}, /* 'M' */
    {0xC6,0xE6,0xF6,0xDE,0xCE,0xC6,0xC6,0x00}, /* 'N' */
    {0x7C,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00}, /* 'O' */
    {0xFC,0x66,0x66,0x7C,0x60,0x60,0xF0,0x00}, /* 'P' */
    {0x7C,0xC6,0xC6,0xC6,0xD6,0xDE,0x7C,0x06}, /* 'Q' */
    {0xFC,0x66,0x66,0x7C,0x6C,0x66,0xE6,0x00}, /* 'R' */
    {0x7C,0xC6,0x60,0x38,0x0C,0xC6,0x7C,0x00}, /* 'S' */
    {0x7E,0x5A,0x18,0x18,0x18,0x18,0x3C,0x00}, /* 'T' */
    {0xC6,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00}, /* 'U' */
    {0xC6,0xC6,0xC6,0xC6,0x6C,0x38,0x10,0x00}, /* 'V' */
    {0xC6,0xC6,0xC6,0xD6,0xFE,0xEE,0xC6,0x00}, /* 'W' */
    {0xC6,0x6C,0x38,0x10,0x38,0x6C,0xC6,0x00}, /* 'X' */
    {0x66,0x66,0x66,0x3C,0x18,0x18,0x3C,0x00}, /* 'Y' */
    {0xFE,0xC6,0x0C,0x18,0x30,0x62,0xFE,0x00}, /* 'Z' */
    {0x3C,0x30,0x30,0x30,0x30,0x30,0x3C,0x00}, /* '[' */
    {0xC0,0x60,0x30,0x18,0x0C,0x06,0x02,0x00}, /* '\\' */
    {0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00}, /* ']' */
    {0x10,0x38,0x6C,0xC6,0x00,0x00,0x00,0x00}, /* '^' */
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF}, /* '_' */
    {0x30,0x18,0x0C,0x00,0x00,0x00,0x00,0x00}, /* '`' */
    {0x00,0x00,0x78,0x0C,0x7C,0xCC,0x76,0x00}, /* 'a' */
    {0xE0,0x60,0x7C,0x66,0x66,0x66,0xDC,0x00}, /* 'b' */
    {0x00,0x00,0x7C,0xC6,0xC0,0xC6,0x7C,0x00}, /* 'c' */
    {0x1C,0x0C,0x7C,0xCC,0xCC,0xCC,0x76,0x00}, /* 'd' */
    {0x00,0x00,0x7C,0xC6,0xFE,0xC0,0x7C,0x00}, /* 'e' */
    {0x38,0x6C,0x60,0xF0,0x60,0x60,0xF0,0x00}, /* 'f' */
    {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0xF8}, /* 'g' */
    {0xE0,0x60,0x6C,0x76,0x66,0x66,0xE6,0x00}, /* 'h' */
    {0x18,0x00,0x38,0x18,0x18,0x18,0x3C,0x00}, /* 'i' */
    {0x06,0x00,0x0E,0x06,0x06,0x66,0x66,0x3C}, /* 'j' */
    {0xE0,0x60,0x66,0x6C,0x78,0x6C,0xE6,0x00}, /* 'k' */
    {0x38,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, /* 'l' */
    {0x00,0x00,0xEC,0xFE,0xD6,0xD6,0xC6,0x00}, /* 'm' */
    {0x00,0x00,0xDC,0x66,0x66,0x66,0x66,0x00}, /* 'n' */
    {0x00,0x00,0x7C,0xC6,0xC6,0xC6,0x7C,0x00}, /* 'o' */
    {0x00,0x00,0xDC,0x66,0x66,0x7C,0x60,0xF0}, /* 'p' */
    {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0x1E}, /* 'q' */
    {0x00,0x00,0xDC,0x76,0x60,0x60,0xF0,0x00}, /* 'r' */
    {0x00,0x00,0x7E,0xC0,0x7C,0x06,0xFC,0x00}, /* 's' */
    {0x30,0x30,0xFC,0x30,0x30,0x36,0x1C,0x00}, /* 't' */
    {0x00,0x00,0xCC,0xCC,0xCC,0xCC,0x76,0x00}, /* 'u' */
    {0x00,0x00,0xC6,0xC6,0xC6,0x6C,0x38,0x00}, /* 'v' */
    {0x00,0x00,0xC6,0xD6,0xD6,0xFE,0x6C,0x00}, /* 'w' */
    {0x00,0x00,0xC6,0x6C,0x38,0x6C,0xC6,0x00}, /* 'x' */
    {0x00,0x00,0xC6,0xC6,0xC6,0x7E,0x06,0xFC}, /* 'y' */
    {0x00,0x00,0xFE,0x0C,0x38,0x60,0xFE,0x00}, /* 'z' */
    {0x0E,0x18,0x18,0x70,0x18,0x18,0x0E,0x00}, /* '{' */
    {0x18,0x18,0x18,0x00,0x18,0x18,0x18,0x00}, /* '|' */
    {0x70,0x18,0x18,0x0E,0x18,0x18,0x70,0x00}, /* '}' */
    {0x76,0xDC,0x00,0x00,0x00,0x00,0x00,0x00}  /* '~' */
};

static const u_int16_t ansi_rgb565[16] = {
    0x0000u, 0xA800u, 0x0540u, 0xAA80u, 0x0015u, 0xA815u, 0x0555u, 0xAD55u,
    0x52AAu, 0xFAAAu, 0x57EAu, 0xFFE0u, 0x52BFu, 0xFABFu, 0x57FFu, 0xFFFFu,
};

static const u_int32_t ansi_xrgb8888[16] = {
    0x00000000u, 0x00AA0000u, 0x0000AA00u, 0x00AA5500u,
    0x000000AAu, 0x00AA00AAu, 0x0000AAAAu, 0x00AAAAAAu,
    0x00555555u, 0x00FF5555u, 0x0055FF55u, 0x00FFFF55u,
    0x005555FFu, 0x00FF55FFu, 0x0055FFFFu, 0x00FFFFFFu,
};

struct tty fbtty_tty[NFB];
int fbtty_cnt = NFB;

static int fb_attached = 0;
static int fb_edid_valid = 0;
static u_int32_t fb_phys_base = PANO_FB_OFFSET + DRAM_PHYS_BASE;
static u_int32_t fb_dram_offset = PANO_FB_OFFSET;
static u_int32_t fb_phys_uncached = PANO_FB_PHYS_UNCACHED;
static u_int32_t fb_kseg1_base = PANO_FB_KSEG1;
static u_int32_t fb_max_size = PANO_FB_MAX_SIZE;
static u_int8_t fb_edid_raw[128];
static u_int16_t fb_width = 640;
static u_int16_t fb_height = 480;
static u_int16_t fb_pitch = 640;
static u_int8_t  fb_bpp = 8;
static u_int32_t fb_size = 640u * 480u;
static u_int32_t fb_palette[256];
static int fb_kd_mode = KD_TEXT;
static int fb_cur_enabled = 0;

/* Dual-Head CH7301C state (Head 0 = DVI0 0x76, Head 1 = DVI1 0x75) */
static int       fb_head_present[2]   = { 1, 0 };
static int       fb_head_enc_acked[2] = { 0, 0 };
static int       fb_head_enabled[2]   = { 1, 0 };
static int       fb_head_mirror       = 1;
static u_int16_t fb_head_w[2]         = { 640, 640 };
static u_int16_t fb_head_h[2]         = { 480, 480 };
static u_int16_t fb_head_ox[2]        = { 0, 0 };
static u_int16_t fb_head_oy[2]        = { 0, 0 };
static u_int32_t fb_head_ctrl_mode    = 0;

/* VT100 terminal state */
static u_int16_t fb_cols = 80;
static u_int16_t fb_rows = 30;
static u_int16_t vt_row = 0;
static u_int16_t vt_col = 0;
static u_int8_t  vt_attr = FB_DEFAULT_ATTR;
static int       vt_reverse = 0;
static int       vt_bold = 0;
static int       vt_cursor_on = 1;
static int       vt_esc_state = 0; /* 0=normal, 1=ESC, 2=CSI, 3=CSI? */
static int       vt_params[8];
static int       vt_nparams = 0;
static int       vt_cur_param = -1;
static u_int16_t fb_cells[FB_MAX_ROWS][FB_MAX_COLS];

static void
fb_delay_us(u_int32_t us)
{
    u_int32_t t0 = PANO_TIME_US_LO;
    while ((u_int32_t)(PANO_TIME_US_LO - t0) < us)
        ;
}

static void
ddc_set(int scl, int sda)
{
    PANO_VID_DDC = (scl ? PANO_VID_DDC_SCL_OE_N : 0u) |
                   (sda ? PANO_VID_DDC_SDA_OE_N : 0u) |
                   PANO_VID_DDC_ENC_SCL_OE_N | PANO_VID_DDC_ENC_SDA_OE_N;
}

static int
ddc_tx_byte(u_int8_t b)
{
    int i, ack;

    for (i = 7; i >= 0; i--) {
        int bit = (b >> i) & 1;
        ddc_set(0, bit); fb_delay_us(5u);
        ddc_set(1, bit); fb_delay_us(6u);
        ddc_set(0, bit); fb_delay_us(4u);
    }
    ddc_set(0, 1); fb_delay_us(5u);
    ddc_set(1, 1); fb_delay_us(6u);
    ack = !(PANO_VID_DDC & PANO_VID_DDC_SDA_IN);
    ddc_set(0, 1); fb_delay_us(5u);
    return ack;
}

static u_int8_t
ddc_rx_byte(int send_ack)
{
    u_int8_t v = 0;
    int i;

    for (i = 7; i >= 0; i--) {
        ddc_set(0, 1); fb_delay_us(5u);
        ddc_set(1, 1); fb_delay_us(6u);
        if (PANO_VID_DDC & PANO_VID_DDC_SDA_IN)
            v |= (u_int8_t)(1u << i);
        ddc_set(0, 1); fb_delay_us(4u);
    }
    ddc_set(0, send_ack ? 0 : 1); fb_delay_us(5u);
    ddc_set(1, send_ack ? 0 : 1); fb_delay_us(6u);
    ddc_set(0, 1); fb_delay_us(5u);
    return v;
}

static int
fb_edid_checksum_ok(const u_int8_t raw[128])
{
    static const u_int8_t hdr[8] = { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 };
    u_int8_t sum = 0;
    int i;

    for (i = 0; i < 8; i++) {
        if (raw[i] != hdr[i])
            return 0;
    }
    for (i = 0; i < 128; i++)
        sum = (u_int8_t)(sum + raw[i]);
    return sum == 0;
}

static int
fb_read_ddc_edid(u_int8_t raw[128])
{
    int i, ok = 0;

    ddc_set(1, 1); fb_delay_us(20u);
    ddc_set(1, 0); fb_delay_us(5u);
    ddc_set(0, 0); fb_delay_us(5u);

    if (ddc_tx_byte(0xA0u) && ddc_tx_byte(0x00u)) {
        ddc_set(0, 1); fb_delay_us(5u);
        ddc_set(1, 1); fb_delay_us(5u);
        ddc_set(1, 0); fb_delay_us(5u);
        ddc_set(0, 0); fb_delay_us(5u);
        if (ddc_tx_byte(0xA1u)) {
            for (i = 0; i < 128; i++)
                raw[i] = ddc_rx_byte(i < 127);
            ok = 1;
        }
    }
    ddc_set(0, 0); fb_delay_us(5u);
    ddc_set(1, 0); fb_delay_us(5u);
    ddc_set(1, 1); fb_delay_us(10u);

    if (!ok)
        return -1;
    return fb_edid_checksum_ok(raw) ? 0 : -1;
}

static int __attribute__((unused))
fb_edid_supports(const u_int8_t *raw, u_int16_t w, u_int16_t h)
{
    int i;

    if (!raw || !fb_edid_valid)
        return (w == 640 && h == 480);

    for (i = 0; i < 4; i++) {
        const u_int8_t *p = raw + 54 + i * 18;
        u_int16_t pclk10k = (u_int16_t)p[0] | ((u_int16_t)p[1] << 8);
        if (pclk10k != 0) {
            u_int16_t ha = (u_int16_t)p[2] | (((u_int16_t)p[4] & 0xF0u) << 4);
            u_int16_t va = (u_int16_t)p[5] | (((u_int16_t)p[7] & 0xF0u) << 4);
            if (ha == w && va == h)
                return 1;
        }
    }
    for (i = 0; i < 8; i++) {
        u_int8_t b0 = raw[38 + i * 2];
        u_int8_t b1 = raw[39 + i * 2];
        u_int16_t sw, sh;
        if (b0 == 0x01u && b1 == 0x01u)
            continue;
        sw = (u_int16_t)(((u_int16_t)b0 + 31u) * 8u);
        switch ((b1 >> 6) & 3u) {
        case 0: sh = (u_int16_t)((sw * 10u) / 16u); break;
        case 1: sh = (u_int16_t)((sw * 3u) / 4u); break;
        case 2: sh = (u_int16_t)((sw * 4u) / 5u); break;
        default: sh = (u_int16_t)((sw * 9u) / 16u); break;
        }
        if (sw == w && sh == h)
            return 1;
    }
    if (w == 640 && h == 480 && (raw[35] & 0x20u)) return 1;
    if (w == 800 && h == 600 && ((raw[35] & 0x01u) || (raw[36] & 0x80u))) return 1;
    if (w == 1024 && h == 768 && (raw[36] & 0x08u)) return 1;
    if (w == 1280 && h == 1024 && (raw[36] & 0x02u)) return 1;
    return 0;
}

static void
enc_set(int scl, int sda)
{
    PANO_VID_DDC = PANO_VID_DDC_SCL_OE_N | PANO_VID_DDC_SDA_OE_N |
                   (scl ? PANO_VID_DDC_ENC_SCL_OE_N : 0u) |
                   (sda ? PANO_VID_DDC_ENC_SDA_OE_N : 0u);
}

static int
enc_tx_byte(u_int8_t b)
{
    int i, ack;

    for (i = 7; i >= 0; i--) {
        int bit = (b >> i) & 1;
        enc_set(0, bit); fb_delay_us(5u);
        enc_set(1, bit); fb_delay_us(6u);
        enc_set(0, bit); fb_delay_us(4u);
    }
    enc_set(0, 1); fb_delay_us(5u);
    enc_set(1, 1); fb_delay_us(6u);
    ack = !(PANO_VID_DDC & PANO_VID_DDC_ENC_SDA_IN);
    enc_set(0, 1); fb_delay_us(5u);
    return ack;
}

static int
ch7301_write_reg(u_int8_t addr7, u_int8_t reg, u_int8_t val)
{
    int ok;

    enc_set(1, 0); fb_delay_us(6u);
    enc_set(0, 0); fb_delay_us(6u);
    ok = enc_tx_byte((u_int8_t)(addr7 << 1)) && enc_tx_byte(reg) && enc_tx_byte(val);
    enc_set(0, 0); fb_delay_us(5u);
    enc_set(1, 0); fb_delay_us(5u);
    enc_set(1, 1); fb_delay_us(10u);
    return ok;
}

static int
ch7301_init(int head, u_int32_t pixclk_khz)
{
    u_int8_t addr7 = (head == 1) ? 0x75u : 0x76u;
    int hi = (pixclk_khz > 65000u);

    enc_set(1, 1);
    fb_delay_us(50u);
    if (!ch7301_write_reg(addr7, 0x1Cu, 0x00u))
        return 0;
    (void)ch7301_write_reg(addr7, 0x1Du, 0x48u);
    (void)ch7301_write_reg(addr7, 0x1Fu, 0x80u);
    (void)ch7301_write_reg(addr7, 0x21u, 0x09u);
    (void)ch7301_write_reg(addr7, 0x33u, hi ? 0x06u : 0x08u);
    (void)ch7301_write_reg(addr7, 0x34u, hi ? 0x26u : 0x16u);
    (void)ch7301_write_reg(addr7, 0x36u, hi ? 0xA0u : 0x60u);
    (void)ch7301_write_reg(addr7, 0x48u, 0x18u);
    (void)ch7301_write_reg(addr7, 0x49u, 0xC0u);
    return 1;
}

static void
ch7301_powerdown(int head)
{
    u_int8_t addr7 = (head == 1) ? 0x75u : 0x76u;

    enc_set(1, 1);
    fb_delay_us(20u);
    (void)ch7301_write_reg(addr7, 0x49u, 0xC1u);
}

static void
fb_flush_palette(u_int32_t start, u_int32_t count)
{
    u_int32_t i;

    for (i = 0; i < count && (start + i) < 256u; i++)
        PANO_FB_PAL(start + i) = fb_palette[start + i] & 0x00FFFFFFu;
}

static void
fb_init_default_palette(void)
{
    static const u_int8_t steps[6] = { 0u, 51u, 102u, 153u, 204u, 255u };
    u_int32_t i, r, g, b;

    for (i = 0; i < 16u; i++)
        fb_palette[i] = ansi_xrgb8888[i];
    for (r = 0; r < 6u; r++) {
        for (g = 0; g < 6u; g++) {
            for (b = 0; b < 6u; b++) {
                u_int32_t idx = 16u + r * 36u + g * 6u + b;
                fb_palette[idx] = ((u_int32_t)steps[r] << 16) |
                                  ((u_int32_t)steps[g] << 8) |
                                  (u_int32_t)steps[b];
            }
        }
    }
    for (i = 0; i < 24u; i++) {
        u_int32_t v = (i == 23u) ? 255u : (8u + i * 10u);
        fb_palette[232u + i] = (v << 16) | (v << 8) | v;
    }
    fb_flush_palette(0u, 256u);
}

static void
fb_blit_wait(void)
{
    while (PANO_VID_STATUS(0) & PANO_VID_STAT_BLIT_BUSY)
        ;
}

static void
fb_hw_fill_async(u_int16_t x, u_int16_t y, u_int16_t w, u_int16_t h, u_int32_t color)
{
    if (x >= fb_width || y >= fb_height || w == 0 || h == 0)
        return;
    if ((u_int32_t)x + w > fb_width)
        w = fb_width - x;
    if ((u_int32_t)y + h > fb_height)
        h = fb_height - y;

    fb_blit_wait();
    PANO_BLIT_DST_BASE = fb_dram_offset;
    PANO_BLIT_PITCH    = fb_pitch;
    PANO_BLIT_DST_XY   = (((u_int32_t)y & 0xFFFu) << 16) | (x & 0xFFFu);
    PANO_BLIT_SIZE     = (((u_int32_t)h & 0xFFFu) << 16) | (w & 0xFFFu);
    PANO_BLIT_COLOR    = color;
    PANO_BLIT_CTRL     = PANO_BLIT_OP_FILL |
                         (fb_bpp == 8 ? PANO_BLIT_FMT_PAL8 :
                         (fb_bpp == 32 ? PANO_BLIT_FMT_RGB888 : 0u));
    (void)PANO_VID_STATUS(0);
    (void)PANO_VID_STATUS(0);
}

static void
fb_hw_fill(u_int16_t x, u_int16_t y, u_int16_t w, u_int16_t h, u_int32_t color)
{
    fb_hw_fill_async(x, y, w, h, color);
    fb_blit_wait();
}

static void
fb_hw_copy_async(u_int16_t sx, u_int16_t sy, u_int16_t dx, u_int16_t dy,
    u_int16_t w, u_int16_t h)
{
    if (sx >= fb_width || sy >= fb_height || dx >= fb_width || dy >= fb_height)
        return;
    if (w == 0 || h == 0)
        return;
    if ((u_int32_t)sx + w > fb_width)
        w = fb_width - sx;
    if ((u_int32_t)dx + w > fb_width)
        w = fb_width - dx;
    if ((u_int32_t)sy + h > fb_height)
        h = fb_height - sy;
    if ((u_int32_t)dy + h > fb_height)
        h = fb_height - dy;

    fb_blit_wait();
    PANO_BLIT_SRC_BASE = fb_dram_offset;
    PANO_BLIT_DST_BASE = fb_dram_offset;
    PANO_BLIT_PITCH    = fb_pitch;
    PANO_BLIT_SRC_XY   = (((u_int32_t)sy & 0xFFFu) << 16) | (sx & 0xFFFu);
    PANO_BLIT_DST_XY   = (((u_int32_t)dy & 0xFFFu) << 16) | (dx & 0xFFFu);
    PANO_BLIT_SIZE     = (((u_int32_t)h & 0xFFFu) << 16) | (w & 0xFFFu);
    PANO_BLIT_CTRL     = PANO_BLIT_OP_COPY |
                         (fb_bpp == 8 ? PANO_BLIT_FMT_PAL8 :
                         (fb_bpp == 32 ? PANO_BLIT_FMT_RGB888 : 0u));
    (void)PANO_VID_STATUS(0);
    (void)PANO_VID_STATUS(0);
}

static void
fb_hw_copy(u_int16_t sx, u_int16_t sy, u_int16_t dx, u_int16_t dy,
    u_int16_t w, u_int16_t h)
{
    fb_hw_copy_async(sx, sy, dx, dy, w, h);
    fb_blit_wait();
}

static u_int32_t
fb_attr_fg(u_int8_t attr)
{
    u_int8_t idx = attr & 0x0Fu;
    if (fb_bpp == 8)
        return (u_int32_t)idx;
    return (fb_bpp == 32) ? ansi_xrgb8888[idx] : ansi_rgb565[idx];
}

static u_int32_t
fb_attr_bg(u_int8_t attr)
{
    u_int8_t idx = (attr >> 4) & 0x0Fu;
    if (fb_bpp == 8)
        return (u_int32_t)idx;
    return (fb_bpp == 32) ? ansi_xrgb8888[idx] : ansi_rgb565[idx];
}

static void
fb_render_cell(u_int16_t row, u_int16_t col, int cursor_inv)
{
    u_int16_t cell;
    u_int8_t ch, attr;
    u_int32_t fg, bg;
    const u_int8_t *g;
    u_int32_t py0, px0;
    int y, x;

    if (!fb_attached || fb_kd_mode != KD_TEXT)
        return;
    if (row >= fb_rows || col >= fb_cols)
        return;

    cell = fb_cells[row][col];
    ch   = (u_int8_t)(cell & 0xFFu);
    attr = (u_int8_t)(cell >> 8);
    if (ch < 0x20 || ch > 0x7E)
        ch = ' ';
    fg = cursor_inv ? fb_attr_bg(attr) : fb_attr_fg(attr);
    bg = cursor_inv ? fb_attr_fg(attr) : fb_attr_bg(attr);
    g = fb_font8x8[ch - 0x20u];
    py0 = (u_int32_t)row * FB_GLYPH_H;
    px0 = (u_int32_t)col * FB_GLYPH_W;

    fb_blit_wait();
    if (fb_bpp == 8) {
        u_int32_t fg8 = fg & 0xFFu;
        u_int32_t bg8 = bg & 0xFFu;
        u_int32_t bg32 = bg8 | (bg8 << 8) | (bg8 << 16) | (bg8 << 24);
        for (y = 0; y < 2; y++) {
            volatile u_int32_t *lt = (volatile u_int32_t *)(fb_kseg1_base +
                (py0 + (u_int32_t)y) * fb_pitch + px0);
            volatile u_int32_t *lb = (volatile u_int32_t *)(fb_kseg1_base +
                (py0 + 18u + (u_int32_t)y) * fb_pitch + px0);
            lt[0] = bg32; lt[1] = bg32;
            lb[0] = bg32; lb[1] = bg32;
        }
        for (y = 0; y < 8; y++) {
            u_int8_t bits = g[y];
            volatile u_int32_t *l0 = (volatile u_int32_t *)(fb_kseg1_base +
                (py0 + 2u + (u_int32_t)y * 2u) * fb_pitch + px0);
            volatile u_int32_t *l1 = (volatile u_int32_t *)(fb_kseg1_base +
                (py0 + 3u + (u_int32_t)y * 2u) * fb_pitch + px0);
            u_int32_t w0 = ((bits & 0x80u) ? fg8 : bg8) |
                           (((bits & 0x40u) ? fg8 : bg8) << 8) |
                           (((bits & 0x20u) ? fg8 : bg8) << 16) |
                           (((bits & 0x10u) ? fg8 : bg8) << 24);
            u_int32_t w1 = ((bits & 0x08u) ? fg8 : bg8) |
                           (((bits & 0x04u) ? fg8 : bg8) << 8) |
                           (((bits & 0x02u) ? fg8 : bg8) << 16) |
                           (((bits & 0x01u) ? fg8 : bg8) << 24);
            l0[0] = w0; l0[1] = w1;
            l1[0] = w0; l1[1] = w1;
        }
    } else if (fb_bpp == 32) {
        for (y = 0; y < 2; y++) {
            volatile u_int32_t *lt = (volatile u_int32_t *)(fb_kseg1_base +
                (py0 + (u_int32_t)y) * fb_pitch) + px0;
            volatile u_int32_t *lb = (volatile u_int32_t *)(fb_kseg1_base +
                (py0 + 18u + (u_int32_t)y) * fb_pitch) + px0;
            for (x = 0; x < 8; x++) {
                lt[x] = bg;
                lb[x] = bg;
            }
        }
        for (y = 0; y < 8; y++) {
            u_int8_t bits = g[y];
            volatile u_int32_t *l0 = (volatile u_int32_t *)(fb_kseg1_base +
                (py0 + 2u + (u_int32_t)y * 2u) * fb_pitch) + px0;
            volatile u_int32_t *l1 = (volatile u_int32_t *)(fb_kseg1_base +
                (py0 + 3u + (u_int32_t)y * 2u) * fb_pitch) + px0;
            for (x = 0; x < 8; x++) {
                u_int32_t px = (bits & (0x80u >> x)) ? fg : bg;
                l0[x] = px;
                l1[x] = px;
            }
        }
    } else {
        u_int32_t bg32 = (bg & 0xFFFFu) | ((bg & 0xFFFFu) << 16);
        u_int32_t fg16 = fg & 0xFFFFu;
        u_int32_t bg16 = bg & 0xFFFFu;

        /* 4 x 32-bit paired-pixel KSEG1 stores halve uncached DDR2 writes */
        for (y = 0; y < 2; y++) {
            volatile u_int32_t *lt = (volatile u_int32_t *)(fb_kseg1_base +
                (py0 + (u_int32_t)y) * fb_pitch + px0 * 2u);
            volatile u_int32_t *lb = (volatile u_int32_t *)(fb_kseg1_base +
                (py0 + 18u + (u_int32_t)y) * fb_pitch + px0 * 2u);
            lt[0] = bg32; lt[1] = bg32; lt[2] = bg32; lt[3] = bg32;
            lb[0] = bg32; lb[1] = bg32; lb[2] = bg32; lb[3] = bg32;
        }
        for (y = 0; y < 8; y++) {
            u_int8_t bits = g[y];
            volatile u_int32_t *l0 = (volatile u_int32_t *)(fb_kseg1_base +
                (py0 + 2u + (u_int32_t)y * 2u) * fb_pitch + px0 * 2u);
            volatile u_int32_t *l1 = (volatile u_int32_t *)(fb_kseg1_base +
                (py0 + 3u + (u_int32_t)y * 2u) * fb_pitch + px0 * 2u);
            u_int32_t p01 = ((bits & 0x80u) ? fg16 : bg16) | (((bits & 0x40u) ? fg16 : bg16) << 16);
            u_int32_t p23 = ((bits & 0x20u) ? fg16 : bg16) | (((bits & 0x10u) ? fg16 : bg16) << 16);
            u_int32_t p45 = ((bits & 0x08u) ? fg16 : bg16) | (((bits & 0x04u) ? fg16 : bg16) << 16);
            u_int32_t p67 = ((bits & 0x02u) ? fg16 : bg16) | (((bits & 0x01u) ? fg16 : bg16) << 16);
            l0[0] = p01; l0[1] = p23; l0[2] = p45; l0[3] = p67;
            l1[0] = p01; l1[1] = p23; l1[2] = p45; l1[3] = p67;
        }
    }
}

static void
vt_draw_cursor(int on)
{
    if (vt_cursor_on || !on)
        fb_render_cell(vt_row, vt_col, on && vt_cursor_on);
}

static void
vt_clear_cells(u_int16_t r0, u_int16_t c0, u_int16_t r1, u_int16_t c1)
{
    u_int16_t r, c;
    u_int16_t blank = (u_int16_t)' ' | ((u_int16_t)vt_attr << 8);

    if (r1 >= fb_rows) r1 = fb_rows - 1;
    if (c1 >= fb_cols) c1 = fb_cols - 1;
    for (r = r0; r <= r1; r++)
        for (c = c0; c <= c1; c++)
            fb_cells[r][c] = blank;

    if (fb_attached && fb_kd_mode == KD_TEXT && c1 >= c0 && r1 >= r0) {
        fb_hw_fill_async(c0 * FB_GLYPH_W, r0 * FB_GLYPH_H,
            (u_int16_t)((c1 - c0 + 1u) * FB_GLYPH_W),
            (u_int16_t)((r1 - r0 + 1u) * FB_GLYPH_H),
            fb_attr_bg(vt_attr));
    }
}

static void
vt_scroll_up(void)
{
    u_int16_t r, c;
    u_int16_t blank = (u_int16_t)' ' | ((u_int16_t)vt_attr << 8);

    for (r = 1; r < fb_rows; r++)
        for (c = 0; c < fb_cols; c++)
            fb_cells[r - 1][c] = fb_cells[r][c];
    for (c = 0; c < fb_cols; c++)
        fb_cells[fb_rows - 1][c] = blank;

    if (fb_attached && fb_kd_mode == KD_TEXT) {
        u_int16_t vis_h = (u_int16_t)(fb_rows * FB_GLYPH_H);
        fb_hw_copy_async(0, FB_GLYPH_H, 0, 0, fb_cols * FB_GLYPH_W,
            (u_int16_t)(vis_h - FB_GLYPH_H));
        fb_hw_fill_async(0, (u_int16_t)(vis_h - FB_GLYPH_H),
            fb_cols * FB_GLYPH_W, FB_GLYPH_H, fb_attr_bg(vt_attr));
    }
    vt_row = fb_rows - 1;
}

static void
fb_redraw_all_cells(void)
{
    u_int16_t r, c;

    fb_hw_fill(0, 0, fb_width, fb_height, fb_attr_bg(FB_DEFAULT_ATTR));
    for (r = 0; r < fb_rows; r++)
        for (c = 0; c < fb_cols; c++)
            fb_render_cell(r, c, 0);
    vt_draw_cursor(1);
}

static void
vt_update_attr(void)
{
    u_int8_t fg = vt_attr & 0x0Fu;
    u_int8_t bg = (vt_attr >> 4) & 0x0Fu;
    if (vt_bold && fg < 8u)
        fg |= 8u;
    vt_attr = (u_int8_t)(fg | (bg << 4));
}

static void
vt_csi_exec(char final)
{
    int p0 = (vt_nparams > 0 && vt_params[0] > 0) ? vt_params[0] : 0;
    int p1 = (vt_nparams > 1 && vt_params[1] > 0) ? vt_params[1] : 0;
    int i;

    if (vt_esc_state == 3) {
        if (p0 == 25) {
            vt_cursor_on = (final == 'h') ? 1 : 0;
            vt_draw_cursor(vt_cursor_on);
        }
        return;
    }

    switch (final) {
    case 'H':
    case 'f': {
        int r = (p0 > 0 ? p0 - 1 : 0);
        int c = (p1 > 0 ? p1 - 1 : 0);
        if (r >= fb_rows) r = fb_rows - 1;
        if (c >= fb_cols) c = fb_cols - 1;
        vt_row = (u_int16_t)r;
        vt_col = (u_int16_t)c;
        break;
    }
    case 'A': {
        int n = p0 ? p0 : 1;
        vt_row = (vt_row > n) ? (u_int16_t)(vt_row - n) : 0;
        break;
    }
    case 'B': {
        int n = p0 ? p0 : 1;
        vt_row = (vt_row + n < fb_rows) ? (u_int16_t)(vt_row + n) : (fb_rows - 1);
        break;
    }
    case 'C': {
        int n = p0 ? p0 : 1;
        vt_col = (vt_col + n < fb_cols) ? (u_int16_t)(vt_col + n) : (fb_cols - 1);
        break;
    }
    case 'D': {
        int n = p0 ? p0 : 1;
        vt_col = (vt_col > n) ? (u_int16_t)(vt_col - n) : 0;
        break;
    }
    case 'J':
        if (p0 == 2) {
            vt_clear_cells(0, 0, fb_rows - 1, fb_cols - 1);
            vt_row = 0;
            vt_col = 0;
        } else if (p0 == 0) {
            vt_clear_cells(vt_row, vt_col, vt_row, fb_cols - 1);
            if (vt_row + 1 < fb_rows)
                vt_clear_cells(vt_row + 1, 0, fb_rows - 1, fb_cols - 1);
        }
        break;
    case 'K':
        if (p0 == 0)
            vt_clear_cells(vt_row, vt_col, vt_row, fb_cols - 1);
        else if (p0 == 1)
            vt_clear_cells(vt_row, 0, vt_row, vt_col);
        else if (p0 == 2)
            vt_clear_cells(vt_row, 0, vt_row, fb_cols - 1);
        break;
    case 'm':
        if (vt_nparams == 0) {
            vt_attr = FB_DEFAULT_ATTR;
            vt_bold = 0;
            vt_reverse = 0;
            break;
        }
        for (i = 0; i < vt_nparams; i++) {
            int v = vt_params[i];
            if (v == 0) {
                vt_attr = FB_DEFAULT_ATTR;
                vt_bold = 0;
                vt_reverse = 0;
            } else if (v == 1) {
                vt_bold = 1;
                vt_update_attr();
            } else if (v == 7) {
                if (!vt_reverse) {
                    vt_reverse = 1;
                    vt_attr = (u_int8_t)(((vt_attr & 0x0Fu) << 4) | ((vt_attr >> 4) & 0x0Fu));
                }
            } else if (v == 27) {
                if (vt_reverse) {
                    vt_reverse = 0;
                    vt_attr = (u_int8_t)(((vt_attr & 0x0Fu) << 4) | ((vt_attr >> 4) & 0x0Fu));
                }
            } else if (v >= 30 && v <= 37) {
                u_int8_t fg = (u_int8_t)(v - 30);
                if (vt_bold) fg |= 8u;
                vt_attr = (u_int8_t)((vt_attr & 0xF0u) | fg);
            } else if (v == 39) {
                vt_attr = (u_int8_t)((vt_attr & 0xF0u) | (FB_DEFAULT_ATTR & 0x0Fu));
            } else if (v >= 40 && v <= 47) {
                vt_attr = (u_int8_t)((vt_attr & 0x0Fu) | (((u_int8_t)(v - 40)) << 4));
            } else if (v == 49) {
                vt_attr = (u_int8_t)(vt_attr & 0x0Fu);
            }
        }
        break;
    default:
        break;
    }
}

void
fbcon_putc(int c)
{
    int ch = c & 0xFF;

    if (!fb_attached)
        return;

    vt_draw_cursor(0);

    if (vt_esc_state == 1) {
        if (ch == '[') {
            vt_esc_state = 2;
            vt_nparams = 0;
            vt_cur_param = -1;
            bzero(vt_params, sizeof(vt_params));
        } else {
            vt_esc_state = 0;
        }
        vt_draw_cursor(1);
        return;
    }

    if (vt_esc_state == 2 || vt_esc_state == 3) {
        if (ch == '?' && vt_nparams == 0 && vt_cur_param < 0) {
            vt_esc_state = 3;
            return;
        }
        if (ch >= '0' && ch <= '9') {
            if (vt_cur_param < 0) vt_cur_param = 0;
            vt_cur_param = vt_cur_param * 10 + (ch - '0');
            return;
        }
        if (ch == ';') {
            if (vt_nparams < 8)
                vt_params[vt_nparams++] = (vt_cur_param >= 0) ? vt_cur_param : 0;
            vt_cur_param = -1;
            return;
        }
        if (vt_cur_param >= 0 && vt_nparams < 8)
            vt_params[vt_nparams++] = vt_cur_param;
        vt_csi_exec((char)ch);
        vt_esc_state = 0;
        vt_draw_cursor(1);
        return;
    }

    if (ch == 0x1B) {
        vt_esc_state = 1;
    } else if (ch == '\r') {
        vt_col = 0;
    } else if (ch == '\n') {
        vt_col = 0;
        if (++vt_row >= fb_rows)
            vt_scroll_up();
    } else if (ch == '\b') {
        if (vt_col > 0)
            vt_col--;
    } else if (ch == '\t') {
        u_int16_t next = (u_int16_t)((vt_col + 8u) & ~7u);
        vt_col = (next < fb_cols) ? next : (fb_cols - 1);
    } else if (ch >= 0x20 && ch <= 0x7E) {
        fb_cells[vt_row][vt_col] = (u_int16_t)ch | ((u_int16_t)vt_attr << 8);
        fb_render_cell(vt_row, vt_col, 0);
        vt_col++;
        if (vt_col >= fb_cols) {
            vt_col = 0;
            if (++vt_row >= fb_rows)
                vt_scroll_up();
        }
    }

    vt_draw_cursor(1);
}

static void
fb_program_head(int head, const struct fb_mode_desc *m, u_int8_t bpp, u_int32_t ctrl,
    u_int16_t ox, u_int16_t oy)
{
    u_int32_t w;

    PANO_VID_CTRL(head) = 0u;
    if (PANO_IS_G1()) {
        u_int32_t t0;
        ctrl &= ~PANO_VID_CTRL_EXT_PIXCLK;
        PANO_IDT_WORD = PANO_IDT_VGA_25175KHZ;
        for (w = 0; w < 10000u && (PANO_IDT_STATUS & PANO_IDT_BUSY); w++)
            ;
        t0 = PANO_TIME_US_LO;
        while ((u_int32_t)(PANO_TIME_US_LO - t0) < 5000u) {
            u_int32_t edges = (PANO_IDT_STATUS >> 16) & 0xFFFFu;
            if (edges >= 980u && edges <= 1080u) {
                ctrl |= PANO_VID_CTRL_EXT_PIXCLK;
                break;
            }
        }
        fb_head_enc_acked[head] = 0;
    } else {
        PANO_VID_CLK_PROG(head) = (((u_int32_t)m->dcm_m & 0xFFu) << 8) |
                                  ((u_int32_t)m->dcm_d & 0xFFu);
        for (w = 0; w < 20000u && (PANO_VID_STATUS(head) & PANO_VID_STAT_CLK_PROG_BUSY); w++)
            ;
        fb_head_enc_acked[head] = ch7301_init(head, m->pixclk_khz);
    }

    PANO_VID_FB_BASE(head)  = fb_dram_offset;
    PANO_VID_FB_PITCH(head) = fb_pitch;
    PANO_VID_HTIM0(head)    = (((u_int32_t)m->h_total & 0xFFFu) << 16) | (m->width & 0xFFFu);
    PANO_VID_HTIM1(head)    = (((u_int32_t)m->h_sync_end & 0xFFFu) << 16) | (m->h_sync_start & 0xFFFu);
    PANO_VID_VTIM0(head)    = (((u_int32_t)m->v_total & 0xFFFu) << 16) | (m->height & 0xFFFu);
    PANO_VID_VTIM1(head)    = (((u_int32_t)m->v_sync_end & 0xFFFu) << 16) | (m->v_sync_start & 0xFFFu);
    PANO_VID_ORIGIN(head)   = (((u_int32_t)oy & 0xFFFu) << 16) | (ox & 0xFFFu);
    PANO_VID_STATUS(head)   = PANO_VID_STAT_VBLANK_IRQ | PANO_VID_STAT_DMA_OVERRUN |
                              PANO_VID_STAT_BLIT_DONE_IRQ;
    PANO_VID_CTRL(head)     = ctrl;

    fb_head_enabled[head] = (ctrl & PANO_VID_CTRL_EN) ? 1 : 0;
    fb_head_w[head]       = m->width;
    fb_head_h[head]       = m->height;
    fb_head_ox[head]      = ox;
    fb_head_oy[head]      = oy;
    (void)bpp;
}

static int
fb_apply_mode_internal(const struct fb_mode_desc *m, u_int8_t bpp)
{
    u_int32_t pitch, sz, ctrl;
    u_int16_t new_cols, new_rows;

    /* Temporarily limit scanout to mirrored 640x480 paletted 8bpp to conserve DDR2 bandwidth. */
    if (!m || m->width != 640 || m->height != 480 || bpp != 8)
        return EINVAL;

    pitch = (u_int32_t)m->width;
    sz = pitch * (u_int32_t)m->height;
    if (sz > fb_max_size)
        return ENOMEM;

    fb_blit_wait();
    PANO_CUR_CTRL = 0u;
    fb_cur_enabled = 0;

    fb_width  = m->width;
    fb_height = m->height;
    fb_pitch  = (u_int16_t)pitch;
    fb_bpp    = bpp;
    fb_size   = sz;

    ctrl = PANO_VID_CTRL_EN | PANO_VID_CTRL_EXT_PIXCLK | PANO_VID_CTRL_FMT_PAL8 |
           (m->hsync_pos ? PANO_VID_CTRL_HSYNC_POS : 0u) |
           (m->vsync_pos ? PANO_VID_CTRL_VSYNC_POS : 0u);
    fb_head_ctrl_mode = ctrl;
    fb_program_head(0, m, bpp, ctrl, fb_head_ox[0], fb_head_oy[0]);
    if (fb_head_present[1] && fb_head_enabled[1]) {
        fb_head_mirror = 1;
        fb_program_head(1, m, bpp, ctrl | PANO_VID_CTRL_MIRROR_H0, 0u, 0u);
    }

    new_cols = fb_width / FB_GLYPH_W;
    new_rows = fb_height / FB_GLYPH_H;
    if (new_cols > FB_MAX_COLS) new_cols = FB_MAX_COLS;
    if (new_rows > FB_MAX_ROWS) new_rows = FB_MAX_ROWS;
    fb_cols = new_cols;
    fb_rows = new_rows;
    if (vt_row >= fb_rows) vt_row = fb_rows - 1;
    if (vt_col >= fb_cols) vt_col = fb_cols - 1;

    fbtty_tty[0].t_winsize.ws_row = fb_rows;
    fbtty_tty[0].t_winsize.ws_col = fb_cols;
    fbtty_tty[0].t_winsize.ws_xpixel = fb_width;
    fbtty_tty[0].t_winsize.ws_ypixel = fb_height;

    if (fb_kd_mode == KD_TEXT)
        fb_redraw_all_cells();
    else
        fb_hw_fill(0, 0, fb_width, fb_height, 0u);

    return 0;
}

static int
fb_set_kdmode(int mode)
{
    if (mode != KD_TEXT && mode != KD_GRAPHICS)
        return EINVAL;
    if (mode == fb_kd_mode)
        return 0;

    fb_kd_mode = mode;
    if (mode == KD_GRAPHICS) {
        vt_draw_cursor(0);
    } else {
        PANO_CUR_CTRL = 0u;
        fb_cur_enabled = 0;
        fb_init_default_palette();
        fb_redraw_all_cells();
    }
    return 0;
}

void
fbcon_force_text(void)
{
    if (!fb_attached)
        return;
    if (fb_kd_mode != KD_TEXT) {
        fb_cur_enabled = 0;
        PANO_CUR_CTRL = 0u;
        (void)fb_set_kdmode(KD_TEXT);
    }
}

void
fb_pano_cursor_move(int16_t x, int16_t y)
{
    if (!fb_attached)
        return;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= (int16_t)fb_width) x = (int16_t)(fb_width - 1);
    if (y >= (int16_t)fb_height) y = (int16_t)(fb_height - 1);
    PANO_CUR_POS = (((u_int32_t)(u_int16_t)y) << 16) | (u_int16_t)x;
}

void
fb_pano_get_bounds(u_int16_t *w, u_int16_t *h)
{
    if (w) *w = fb_width;
    if (h) *h = fb_height;
}

static int
bootargs_has_console_fb(const char *s)
{
    const char *p = s;
    if (!p)
        return 0;
    while (*p) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (bcmp(p, "console=fb0", 11) == 0 &&
            (p[11] == '\0' || p[11] == ' ' || p[11] == '\t'))
            return 1;
        if (bcmp(p, "console=ttyv0", 13) == 0 &&
            (p[13] == '\0' || p[13] == ' ' || p[13] == '\t'))
            return 1;
        while (*p && *p != ' ' && *p != '\t')
            p++;
    }
    return 0;
}

void
fb_pano_attach(int unit)
{
    extern dev_t cn_dev;
    const struct fb_mode_desc *best = &fb_modes[0];
    size_t i;

    if (unit != 0)
        return;

    if (bootinfo_valid && bootinfo.fb_phys >= DRAM_PHYS_BASE)
        fb_phys_base = bootinfo.fb_phys;
    else
        fb_phys_base = PANO_IS_G1() ? 0x41F00000u : (DRAM_PHYS_BASE + PANO_FB_OFFSET);
    fb_dram_offset   = fb_phys_base - DRAM_PHYS_BASE;
    fb_phys_uncached = fb_phys_base | 0x20000000u;
    fb_kseg1_base    = PHYS_TO_KSEG1(fb_phys_base);
    fb_max_size      = PANO_IS_G1() ? 0x000F0000u : PANO_FB_MAX_SIZE;

    if (bootinfo_valid && bootinfo.edid_valid && fb_edid_checksum_ok(bootinfo.edid_raw)) {
        bcopy(bootinfo.edid_raw, fb_edid_raw, 128);
        fb_edid_valid = 1;
    } else if (fb_read_ddc_edid(fb_edid_raw) == 0) {
        fb_edid_valid = 1;
    }

    /* Default text console is 640x480@60 (80x24 with 8x20 cells); keep EDID for X11 XRandR. */
    vt_attr = FB_DEFAULT_ATTR;
    for (i = 0; i < FB_MAX_ROWS; i++) {
        u_int16_t c;
        for (c = 0; c < FB_MAX_COLS; c++)
            fb_cells[i][c] = (u_int16_t)' ' | ((u_int16_t)FB_DEFAULT_ATTR << 8);
    }

    fb_attached = 1;
    fb_kd_mode = KD_TEXT;
    fb_head_present[0] = 1;
    fb_head_present[1] = (!PANO_IS_G1() && (PANO_VID_STATUS(0) & PANO_VID_STAT_DUAL_HEAD_CAP)) ? 1 : 0;
    fb_head_mirror     = 1;
    fb_head_enabled[1] = fb_head_present[1];
    fb_init_default_palette();
    (void)fb_apply_mode_internal(best, 8);

    if (bootinfo_valid && bootargs_has_console_fb(bootinfo.bootargs))
        cn_dev = makedev(19, 0);

    printf("fb0: %ux%ux%u (VT100 %ux%u%s%s%s) at 0x%08x\n",
        fb_width, fb_height, fb_bpp, fb_cols, fb_rows,
        fb_edid_valid ? ", EDID" : "",
        fb_head_present[1] ? ", dual-head" : "",
        (cn_dev == makedev(19, 0)) ? ", console" : "",
        fb_phys_uncached);
}

/* -------------------------------------------------------------------------
 * /dev/fb0 character & mmap device (major 18)
 * ------------------------------------------------------------------------- */
int
fbopen(dev_t dev, int flag, int mode, struct proc *p)
{
    if (minor(dev) != 0 || !fb_attached)
        return ENXIO;
    return 0;
}

int
fbclose(dev_t dev, int flag, int mode, struct proc *p)
{
    if (minor(dev) != 0)
        return ENXIO;
    if (fb_kd_mode != KD_TEXT)
        (void)fb_set_kdmode(KD_TEXT);
    return 0;
}

int
fbread(dev_t dev, struct uio *uio, int flag)
{
    u_int32_t off;
    int error = 0;

    if (minor(dev) != 0 || !fb_attached)
        return ENXIO;
    fb_blit_wait();
    while (uio->uio_resid > 0 && uio->uio_offset < (off_t)fb_size) {
        u_int32_t avail = fb_size - (u_int32_t)uio->uio_offset;
        u_int32_t chunk = (uio->uio_resid < (int)avail) ? (u_int32_t)uio->uio_resid : avail;
        off = (u_int32_t)uio->uio_offset;
        error = uiomove((caddr_t)(fb_kseg1_base + off), (int)chunk, uio);
        if (error)
            break;
    }
    return error;
}

int
fbwrite(dev_t dev, struct uio *uio, int flag)
{
    u_int32_t off;
    int error = 0;

    if (minor(dev) != 0 || !fb_attached)
        return ENXIO;
    fb_blit_wait();
    while (uio->uio_resid > 0 && uio->uio_offset < (off_t)fb_size) {
        u_int32_t avail = fb_size - (u_int32_t)uio->uio_offset;
        u_int32_t chunk = (uio->uio_resid < (int)avail) ? (u_int32_t)uio->uio_resid : avail;
        off = (u_int32_t)uio->uio_offset;
        error = uiomove((caddr_t)(fb_kseg1_base + off), (int)chunk, uio);
        if (error)
            break;
    }
    return error;
}

int
fbmap(dev_t dev, int off, int prot)
{
    if (minor(dev) != 0 || !fb_attached)
        return -1;
    if (off < 0 || (u_int32_t)off >= fb_max_size)
        return -1;
    return (int)riscv_btop(fb_phys_uncached + (u_int32_t)off);
}

int
fbioctl(dev_t dev, u_long cmd, caddr_t data, int flag, struct proc *p)
{
    if (minor(dev) != 0 || !fb_attached)
        return ENXIO;

    switch (cmd) {
    case FBIOGET_INFO: {
        struct pano_fb_info *inf = (struct pano_fb_info *)data;
        inf->width      = fb_width;
        inf->height     = fb_height;
        inf->pitch      = fb_pitch;
        inf->bpp        = fb_bpp;
        inf->fb_size    = fb_size;
        inf->cols       = fb_cols;
        inf->rows       = fb_rows;
        inf->kd_mode    = (u_int32_t)fb_kd_mode;
        inf->caps       = PANO_FB_CAP_BLIT2D | PANO_FB_CAP_CURSOR |
                          PANO_FB_CAP_PALETTE |
                          (fb_head_present[1] ? PANO_FB_CAP_DUAL_HEAD : 0u);
        inf->edid_valid = (u_int32_t)fb_edid_valid;
        inf->mode_count = 1u;
        return 0;
    }
    case FBIOSET_MODE: {
        struct pano_fb_mode *rm = (struct pano_fb_mode *)data;
        u_int8_t req_bpp = (u_int8_t)(rm->bpp ? rm->bpp : 8u);
        if (rm->width == 640u && rm->height == 480u && req_bpp == 8u)
            return fb_apply_mode_internal(&fb_modes[0], 8u);
        return EINVAL;
    }
    case FBIO_BLIT_FILL: {
        struct pano_fb_fill *f = (struct pano_fb_fill *)data;
        fb_hw_fill(f->x, f->y, f->w, f->h, f->color);
        return 0;
    }
    case FBIO_BLIT_COPY: {
        struct pano_fb_copy *c = (struct pano_fb_copy *)data;
        fb_hw_copy(c->src_x, c->src_y, c->dst_x, c->dst_y, c->w, c->h);
        return 0;
    }
    case FBIO_CURSOR_SET: {
        struct pano_fb_cursor_img *ci = (struct pano_fb_cursor_img *)data;
        static u_int8_t kbuf[4096];
        u_int32_t i, w;
        int error;

        if (!ci->bitmap)
            return EINVAL;
        error = copyin((void *)ci->bitmap, kbuf, sizeof(kbuf));
        if (error)
            return error;
        PANO_CUR_HOTSPOT = (((u_int32_t)(ci->hot_y & 0x3Fu)) << 16) | (ci->hot_x & 0x3Fu);
        for (i = 0; i < 16; i++)
            PANO_CUR_PAL(i) = ci->palette[i];
        for (w = 0; w < 1024u; w++) {
            u_int32_t word = (u_int32_t)kbuf[w * 4u + 0u] |
                             ((u_int32_t)kbuf[w * 4u + 1u] << 8) |
                             ((u_int32_t)kbuf[w * 4u + 2u] << 16) |
                             ((u_int32_t)kbuf[w * 4u + 3u] << 24);
            PANO_CUR_BITMAP(w) = word;
        }
        return 0;
    }
    case FBIO_CURSOR_MOVE: {
        struct pano_fb_cursor_pos *cp = (struct pano_fb_cursor_pos *)data;
        fb_pano_cursor_move(cp->x, cp->y);
        fb_cur_enabled = cp->enable ? 1 : 0;
        PANO_CUR_CTRL = fb_cur_enabled ? 1u : 0u;
        return 0;
    }
    case FBIO_CURSOR_ENABLE: {
        int en = *(int *)data;
        fb_cur_enabled = en ? 1 : 0;
        PANO_CUR_CTRL = fb_cur_enabled ? 1u : 0u;
        return 0;
    }
    case KDSETMODE:
        return fb_set_kdmode(*(int *)data);
    case KDGETMODE:
        *(int *)data = fb_kd_mode;
        return 0;
    case FBIOGET_EDID: {
        struct pano_fb_edid *ed = (struct pano_fb_edid *)data;
        ed->valid = (u_int32_t)fb_edid_valid;
        if (fb_edid_valid)
            bcopy(fb_edid_raw, ed->raw, 128);
        else
            bzero(ed->raw, 128);
        return 0;
    }
    case FBIOGET_HEAD_INFO: {
        struct pano_fb_head_info *hi = (struct pano_fb_head_info *)data;
        int h = (int)hi->head;
        if (h < 0 || h > 1)
            return EINVAL;
        hi->present    = (u_int32_t)fb_head_present[h];
        hi->enc_acked  = (u_int32_t)fb_head_enc_acked[h];
        hi->enabled    = (u_int32_t)fb_head_enabled[h];
        hi->mirror     = (h == 1) ? (u_int32_t)fb_head_mirror : 1u;
        hi->width      = (u_int32_t)fb_head_w[h];
        hi->height     = (u_int32_t)fb_head_h[h];
        hi->bpp        = (u_int32_t)fb_bpp;
        hi->pitch      = (u_int32_t)fb_pitch;
        hi->origin_x   = (u_int32_t)fb_head_ox[h];
        hi->origin_y   = (u_int32_t)fb_head_oy[h];
        hi->clk_locked = (fb_head_present[h] &&
                          (PANO_VID_STATUS(h) & PANO_VID_STAT_CLK_LOCKED)) ? 1u : 0u;
        return 0;
    }
    case FBIOSET_HEAD_MODE: {
        struct pano_fb_head_mode *hm = (struct pano_fb_head_mode *)data;
        const struct fb_mode_desc *m = NULL;
        u_int32_t ctrl, ox, oy;
        int h = (int)hm->head;
        size_t i;

        if (h < 0 || h > 1)
            return EINVAL;
        if (!fb_head_present[h])
            return ENXIO;

        if (h == 0) {
            if (!hm->enable)
                return EINVAL;
            if (hm->origin_x >= 4096u || hm->origin_y >= 4096u)
                return EINVAL;
            for (i = 0; i < NUM_FB_MODES; i++) {
                if (fb_modes[i].width == fb_width && fb_modes[i].height == fb_height) {
                    m = &fb_modes[i];
                    break;
                }
            }
            if (!m)
                m = &fb_modes[0];
            fb_head_ox[0] = (u_int16_t)hm->origin_x;
            fb_head_oy[0] = (u_int16_t)hm->origin_y;
            PANO_VID_ORIGIN(0) = (((u_int32_t)fb_head_oy[0] & 0xFFFu) << 16) |
                                 (fb_head_ox[0] & 0xFFFu);
            if (hm->width && hm->height && (hm->width != fb_width || hm->height != fb_height))
                return EINVAL;
            (void)m;
            return 0;
        }

        if (!hm->enable) {
            fb_head_enabled[1] = 0;
            PANO_VID_CTRL(1) = 0u;
            if (!PANO_IS_G1())
                ch7301_powerdown(1);
            return 0;
        }

        if (!hm->mirror)
            return EINVAL;
        fb_head_mirror = 1;
        ox = 0u;
        oy = 0u;
        m = &fb_modes[0];
        ctrl = fb_head_ctrl_mode | PANO_VID_CTRL_MIRROR_H0;
        fb_head_enabled[1] = 1;
        fb_program_head(1, m, fb_bpp, ctrl, (u_int16_t)ox, (u_int16_t)oy);
        return 0;
    }
    case FBIOGET_PALETTE: {
        struct pano_fb_palette *pal = (struct pano_fb_palette *)data;
        u_int32_t i;
        if (pal->start >= 256u || pal->count == 0u || pal->count > 256u ||
            (pal->start + pal->count) > 256u)
            return EINVAL;
        for (i = 0; i < pal->count; i++)
            pal->entries[i] = fb_palette[pal->start + i] & 0x00FFFFFFu;
        return 0;
    }
    case FBIOSET_PALETTE: {
        struct pano_fb_palette *pal = (struct pano_fb_palette *)data;
        u_int32_t i;
        if (pal->start >= 256u || pal->count == 0u || pal->count > 256u ||
            (pal->start + pal->count) > 256u)
            return EINVAL;
        for (i = 0; i < pal->count; i++)
            fb_palette[pal->start + i] = pal->entries[i] & 0x00FFFFFFu;
        fb_flush_palette(pal->start, pal->count);
        return 0;
    }
    default:
        return ENOTTY;
    }
}

/* -------------------------------------------------------------------------
 * /dev/ttyv0 disconnectable framebuffer VT100 tty (major 19)
 * ------------------------------------------------------------------------- */
static int
fbttyparam(struct tty *tp, struct termios *t)
{
    tp->t_ispeed = t->c_ispeed;
    tp->t_ospeed = t->c_ospeed;
    tp->t_cflag = t->c_cflag;
    return 0;
}

static void
fbttystart(struct tty *tp)
{
    int s, c;

    s = spltty();
    if (tp->t_state & (TS_TIMEOUT | TS_BUSY | TS_TTSTOP))
        goto out;
    if (tp->t_outq.c_cc <= tp->t_lowat) {
        if (tp->t_state & TS_ASLEEP) {
            tp->t_state &= ~TS_ASLEEP;
            wakeup((caddr_t)&tp->t_outq);
        }
        selwakeup(&tp->t_wsel);
    }
    if (tp->t_outq.c_cc == 0)
        goto out;
    tp->t_state |= TS_BUSY;
    while (tp->t_outq.c_cc > 0) {
        c = getc(&tp->t_outq);
        fbcon_putc(c);
    }
    tp->t_state &= ~TS_BUSY;
    if (tp->t_outq.c_cc <= tp->t_lowat) {
        if (tp->t_state & TS_ASLEEP) {
            tp->t_state &= ~TS_ASLEEP;
            wakeup((caddr_t)&tp->t_outq);
        }
        selwakeup(&tp->t_wsel);
    }
out:
    splx(s);
}

int
fbttyopen(dev_t dev, int flag, int mode, struct proc *p)
{
    int unit = minor(dev);
    struct tty *tp;

    if (unit >= NFB || !fb_attached)
        return ENXIO;
    tp = &fbtty_tty[unit];
    if (!tp->t_rawq.c_cs)
        clalloc(&tp->t_rawq, 256, 1);
    if (!tp->t_canq.c_cs)
        clalloc(&tp->t_canq, 256, 1);
    if (!tp->t_outq.c_cs)
        clalloc(&tp->t_outq, 256, 0);

    tp->t_oproc = fbttystart;
    tp->t_param = fbttyparam;
    tp->t_dev   = dev;

    if (!(tp->t_state & TS_ISOPEN)) {
        tp->t_state |= TS_WOPEN;
        ttychars(tp);
        tp->t_iflag = TTYDEF_IFLAG;
        tp->t_oflag = TTYDEF_OFLAG;
        tp->t_cflag = CS8 | CREAD | CLOCAL;
        tp->t_lflag = TTYDEF_LFLAG;
        tp->t_ispeed = 115200;
        tp->t_ospeed = 115200;
        tp->t_hiwat = 255;
        tp->t_lowat = 32;
        tp->t_winsize.ws_row = fb_rows;
        tp->t_winsize.ws_col = fb_cols;
        tp->t_winsize.ws_xpixel = fb_width;
        tp->t_winsize.ws_ypixel = fb_height;
        tp->t_state |= TS_CARR_ON;
    } else if ((tp->t_state & TS_XCLUDE) && p->p_ucred->cr_uid != 0) {
        return EBUSY;
    }

    return (*linesw[tp->t_line].l_open)(dev, tp);
}

int
fbttyclose(dev_t dev, int flag, int mode, struct proc *p)
{
    struct tty *tp = &fbtty_tty[minor(dev)];

    (*linesw[tp->t_line].l_close)(tp, flag);
    return ttyclose(tp);
}

int
fbttyread(dev_t dev, struct uio *uio, int flag)
{
    struct tty *tp = &fbtty_tty[minor(dev)];
    return (*linesw[tp->t_line].l_read)(tp, uio, flag);
}

int
fbttywrite(dev_t dev, struct uio *uio, int flag)
{
    struct tty *tp = &fbtty_tty[minor(dev)];
    return (*linesw[tp->t_line].l_write)(tp, uio, flag);
}

int
fbttyioctl(dev_t dev, u_long cmd, caddr_t data, int flag, struct proc *p)
{
    struct tty *tp = &fbtty_tty[minor(dev)];
    int error;

    if (cmd == KDSETMODE)
        return fb_set_kdmode(*(int *)data);
    if (cmd == KDGETMODE) {
        *(int *)data = fb_kd_mode;
        return 0;
    }

    error = (*linesw[tp->t_line].l_ioctl)(tp, cmd, data, flag, p);
    if (error >= 0)
        return error;
    error = ttioctl(tp, cmd, data, flag);
    if (error >= 0)
        return error;
    return ENOTTY;
}

int
fbttystop(struct tty *tp, int flag)
{
    int s = spltty();
    if (tp->t_state & TS_BUSY) {
        if (!(tp->t_state & TS_TTSTOP))
            tp->t_state |= TS_FLUSH;
    }
    splx(s);
    return 0;
}

void
fbtty_input_char(int c)
{
    struct tty *tp = &fbtty_tty[0];

    if (tp->t_state & TS_ISOPEN)
        (*linesw[tp->t_line].l_rint)(c & 0xFF, tp);
}
