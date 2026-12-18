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

#include <sys/types.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <machine/fbio.h>
#include <machine/hidio.h>

int
main(void)
{
    int fbfd, umsfd, ukbdfd;
    struct pano_fb_info info;
    struct pano_fb_fill fill;
    struct pano_fb_copy copy;
    struct pano_fb_cursor_img cimg;
    struct pano_fb_cursor_pos cpos;
    static unsigned char cbits[4096];
    volatile unsigned short *fbp;
    int mode, raw;
    struct ums_event mev, mev_out;
    struct ums_pos pos;
    struct ukbd_event kev, kev_out;

    fbfd = open("/dev/fb0", O_RDWR, 0);
    if (fbfd < 0) {
        perror("open /dev/fb0");
        return 1;
    }
    if (ioctl(fbfd, FBIOGET_INFO, &info) < 0) {
        perror("FBIOGET_INFO");
        return 1;
    }
    if (info.width < 640 || info.height < 480 || info.kd_mode != KD_TEXT) {
        fprintf(stderr, "bad fb info %ux%u kd=%u\n", info.width, info.height, info.kd_mode);
        return 1;
    }

    fbp = (volatile unsigned short *)mmap(NULL, 4096, PROT_READ | PROT_WRITE,
        MAP_SHARED, fbfd, (off_t)0);
    if (fbp == MAP_FAILED) {
        perror("mmap /dev/fb0");
        return 1;
    }

    mode = KD_GRAPHICS;
    if (ioctl(fbfd, KDSETMODE, &mode) < 0) {
        perror("KDSETMODE graphics");
        return 1;
    }
    mode = -1;
    if (ioctl(fbfd, KDGETMODE, &mode) < 0 || mode != KD_GRAPHICS) {
        fprintf(stderr, "KDGETMODE mismatch: %d\n", mode);
        return 1;
    }

    fill.x = 0; fill.y = 0; fill.w = 16; fill.h = 16;
    fill.color = (info.bpp == 8) ? 0xA5u : 0x1234u;
    if (ioctl(fbfd, FBIO_BLIT_FILL, &fill) < 0) {
        perror("FBIO_BLIT_FILL");
        return 1;
    }
    if (info.bpp == 8) {
        volatile unsigned char *fb8 = (volatile unsigned char *)fbp;
        if (fb8[0] != 0xA5u || fb8[15] != 0xA5u) {
            fprintf(stderr, "blit8 fill/mmap mismatch: got 0x%x 0x%x\n", fb8[0], fb8[15]);
            return 1;
        }
        fb8[info.pitch + 1] = 0x5Au;
        copy.src_x = 1; copy.src_y = 1;
        copy.dst_x = 17; copy.dst_y = 1;
        copy.w = 1; copy.h = 1;
        if (ioctl(fbfd, FBIO_BLIT_COPY, &copy) < 0) {
            perror("FBIO_BLIT_COPY");
            return 1;
        }
        if (fb8[info.pitch + 17] != 0x5Au) {
            fprintf(stderr, "blit8 copy mismatch: got 0x%x\n", fb8[info.pitch + 17]);
            return 1;
        }
    } else {
        if (fbp[0] != 0x1234u) {
            fprintf(stderr, "blit fill/mmap mismatch: got 0x%x\n", fbp[0]);
            return 1;
        }

        fbp[info.pitch / 2] = 0x5678u;
        copy.src_x = 0; copy.src_y = 1;
        copy.dst_x = 16; copy.dst_y = 1;
        copy.w = 1; copy.h = 1;
        if (ioctl(fbfd, FBIO_BLIT_COPY, &copy) < 0) {
            perror("FBIO_BLIT_COPY");
            return 1;
        }
        if (fbp[(info.pitch / 2) + 16] != 0x5678u) {
            fprintf(stderr, "blit copy mismatch: got 0x%x\n", fbp[(info.pitch / 2) + 16]);
            return 1;
        }
    }

    if (info.caps & PANO_FB_CAP_PALETTE) {
        struct pano_fb_palette pal_save, pal_set, pal_get;
        memset(&pal_save, 0, sizeof(pal_save));
        pal_save.start = 42; pal_save.count = 1;
        if (ioctl(fbfd, FBIOGET_PALETTE, &pal_save) < 0) {
            perror("FBIOGET_PALETTE save");
            return 1;
        }
        memset(&pal_set, 0, sizeof(pal_set));
        pal_set.start = 42; pal_set.count = 1;
        pal_set.entries[0] = 0x0012AB34u;
        if (ioctl(fbfd, FBIOSET_PALETTE, &pal_set) < 0) {
            perror("FBIOSET_PALETTE");
            return 1;
        }
        memset(&pal_get, 0, sizeof(pal_get));
        pal_get.start = 42; pal_get.count = 1;
        if (ioctl(fbfd, FBIOGET_PALETTE, &pal_get) < 0 || pal_get.entries[0] != 0x0012AB34u) {
            fprintf(stderr, "palette roundtrip mismatch: got 0x%x\n", (unsigned)pal_get.entries[0]);
            return 1;
        }
        (void)ioctl(fbfd, FBIOSET_PALETTE, &pal_save);
    }

    memset(&cimg, 0, sizeof(cimg));
    memset(cbits, 1, sizeof(cbits));
    cimg.hot_x = 2; cimg.hot_y = 3;
    cimg.palette[1] = 0xFFFFFFFFu;
    cimg.bitmap = cbits;
    if (ioctl(fbfd, FBIO_CURSOR_SET, &cimg) < 0) {
        perror("FBIO_CURSOR_SET");
        return 1;
    }
    cpos.x = 40; cpos.y = 50; cpos.enable = 1;
    if (ioctl(fbfd, FBIO_CURSOR_MOVE, &cpos) < 0) {
        perror("FBIO_CURSOR_MOVE");
        return 1;
    }
    cpos.enable = 0;
    if (ioctl(fbfd, FBIO_CURSOR_MOVE, &cpos) < 0) {
        perror("FBIO_CURSOR_MOVE off");
        return 1;
    }

    mode = KD_TEXT;
    if (ioctl(fbfd, KDSETMODE, &mode) < 0) {
        perror("KDSETMODE text");
        return 1;
    }
    munmap((caddr_t)fbp, 4096);
    close(fbfd);

    umsfd = open("/dev/ums0", O_RDONLY | O_NONBLOCK, 0);
    if (umsfd < 0) {
        perror("open /dev/ums0");
        return 1;
    }
    while (read(umsfd, &mev_out, sizeof(mev_out)) == (int)sizeof(mev_out))
        ;
    memset(&mev, 0, sizeof(mev));
    mev.dx = 12; mev.dy = -5; mev.dz = 1; mev.buttons = 1;
    if (ioctl(umsfd, UMSIOC_INJECT, &mev) < 0) {
        perror("UMSIOC_INJECT");
        return 1;
    }
    {
        int found_ums = 0, tries;
        memset(&mev_out, 0, sizeof(mev_out));
        for (tries = 0; tries < 16; tries++) {
            if (read(umsfd, &mev_out, sizeof(mev_out)) != (int)sizeof(mev_out))
                break;
            if (mev_out.dx == 12 && mev_out.dy == -5 && mev_out.buttons == 1) {
                found_ums = 1;
                break;
            }
        }
        if (!found_ums) {
            fprintf(stderr, "ums read mismatch: dx=%d dy=%d btn=%u\n",
                mev_out.dx, mev_out.dy, mev_out.buttons);
            return 1;
        }
    }
    if (ioctl(umsfd, UMSIOC_GETPOS, &pos) < 0) {
        perror("UMSIOC_GETPOS");
        return 1;
    }
    close(umsfd);

    ukbdfd = open("/dev/ukbd0", O_RDONLY | O_NONBLOCK, 0);
    if (ukbdfd < 0) {
        perror("open /dev/ukbd0");
        return 1;
    }
    raw = UKBD_MODE_RAW;
    if (ioctl(ukbdfd, UKBDIOC_SETMODE, &raw) < 0) {
        perror("UKBDIOC_SETMODE raw");
        return 1;
    }
    while (read(ukbdfd, &kev_out, sizeof(kev_out)) == (int)sizeof(kev_out))
        ;
    kev.usage = 0x04; kev.modifiers = 0x02; kev.pressed = 1; kev.ascii = 0;
    if (ioctl(ukbdfd, UKBDIOC_INJECT, &kev) < 0) {
        perror("UKBDIOC_INJECT");
        return 1;
    }
    {
        int found_kbd = 0, tries;
        memset(&kev_out, 0, sizeof(kev_out));
        for (tries = 0; tries < 16; tries++) {
            if (read(ukbdfd, &kev_out, sizeof(kev_out)) != (int)sizeof(kev_out))
                break;
            if (kev_out.usage == 0x04 && kev_out.pressed == 1 &&
                kev_out.ascii == 'A') {
                found_kbd = 1;
                break;
            }
        }
        if (!found_kbd) {
            fprintf(stderr, "ukbd read mismatch: u=%u p=%u a=%u\n",
                kev_out.usage, kev_out.pressed, kev_out.ascii);
            return 1;
        }
    }
    raw = UKBD_MODE_TTY;
    (void)ioctl(ukbdfd, UKBDIOC_SETMODE, &raw);
    close(ukbdfd);

    printf("M4_FB_HID_PASS\n");
    return 0;
}
