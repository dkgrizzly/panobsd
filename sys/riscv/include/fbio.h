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

#ifndef _RISCV_FBIO_H_
#define _RISCV_FBIO_H_

#include <sys/types.h>
#include <sys/ioccom.h>

#define KD_TEXT         0
#define KD_GRAPHICS     1

#define PANO_FB_CAP_BLIT2D      0x00000001u
#define PANO_FB_CAP_CURSOR      0x00000002u
#define PANO_FB_CAP_DUAL_HEAD   0x00000004u
#define PANO_FB_CAP_PALETTE     0x00000008u

struct pano_fb_info {
    u_int32_t width;
    u_int32_t height;
    u_int32_t pitch;
    u_int32_t bpp;
    u_int32_t fb_size;
    u_int32_t cols;
    u_int32_t rows;
    u_int32_t kd_mode;
    u_int32_t caps;
    u_int32_t edid_valid;
    u_int32_t mode_count;
};

struct pano_fb_mode {
    u_int32_t width;
    u_int32_t height;
    u_int32_t bpp;
};

struct pano_fb_fill {
    u_int16_t x;
    u_int16_t y;
    u_int16_t w;
    u_int16_t h;
    u_int32_t color;
};

struct pano_fb_copy {
    u_int16_t src_x;
    u_int16_t src_y;
    u_int16_t dst_x;
    u_int16_t dst_y;
    u_int16_t w;
    u_int16_t h;
};

struct pano_fb_cursor_pos {
    int16_t   x;
    int16_t   y;
    u_int32_t enable;
};

struct pano_fb_cursor_img {
    u_int8_t  hot_x;
    u_int8_t  hot_y;
    u_int16_t reserved;
    u_int32_t palette[16];
    const u_int8_t *bitmap; /* User pointer to 4096-byte (64x64) 4-bit palette index bitmap */
};

struct pano_fb_edid {
    u_int32_t valid;
    u_int8_t  raw[128];
};

struct pano_fb_head_info {
    u_int32_t head;        /* IN: 0 or 1 */
    u_int32_t present;     /* OUT: hardware head present */
    u_int32_t enc_acked;   /* OUT: CH7301C I2C ACKed (0x76 / 0x75) */
    u_int32_t enabled;     /* OUT: scanout enabled */
    u_int32_t mirror;      /* OUT: 1 if Head 1 mirrors Head 0 */
    u_int32_t width;       /* OUT: active width */
    u_int32_t height;      /* OUT: active height */
    u_int32_t bpp;         /* OUT: bits per pixel (16/32) */
    u_int32_t pitch;       /* OUT: bytes per scanline */
    u_int32_t origin_x;    /* OUT: viewport X offset in framebuffer */
    u_int32_t origin_y;    /* OUT: viewport Y offset in framebuffer */
    u_int32_t clk_locked;  /* OUT: DCM_CLKGEN locked */
};

struct pano_fb_head_mode {
    u_int32_t head;        /* 0 or 1 */
    u_int32_t enable;      /* 0=disable/powerdown CH7301C, 1=enable */
    u_int32_t mirror;      /* Head 1 only: 1=mirror Head 0, 0=independent */
    u_int32_t width;       /* 0=inherit Head 0 */
    u_int32_t height;      /* 0=inherit Head 0 */
    u_int32_t origin_x;    /* viewport X offset (independent mode) */
    u_int32_t origin_y;    /* viewport Y offset (independent mode) */
};

struct pano_fb_palette {
    u_int32_t start;       /* first CLUT entry (0..255) */
    u_int32_t count;       /* number of entries (1..256) */
    u_int32_t entries[256]; /* 0x00RRGGBB */
};

#define FBIOGET_INFO        _IOR('F', 1, struct pano_fb_info)
#define FBIOSET_MODE        _IOWR('F', 2, struct pano_fb_mode)
#define FBIO_BLIT_FILL      _IOW('F', 3, struct pano_fb_fill)
#define FBIO_BLIT_COPY      _IOW('F', 4, struct pano_fb_copy)
#define FBIO_CURSOR_SET     _IOW('F', 5, struct pano_fb_cursor_img)
#define FBIO_CURSOR_MOVE    _IOW('F', 6, struct pano_fb_cursor_pos)
#define FBIO_CURSOR_ENABLE  _IOW('F', 7, int)
#define FBIOGET_EDID        _IOR('F', 8, struct pano_fb_edid)
#define FBIOGET_HEAD_INFO   _IOWR('F', 9, struct pano_fb_head_info)
#define FBIOSET_HEAD_MODE   _IOWR('F', 10, struct pano_fb_head_mode)
#define FBIOGET_PALETTE     _IOWR('F', 11, struct pano_fb_palette)
#define FBIOSET_PALETTE     _IOW('F', 12, struct pano_fb_palette)

#define KDSETMODE           _IOW('K', 10, int)
#define KDGETMODE           _IOR('K', 11, int)

#endif /* _RISCV_FBIO_H_ */
