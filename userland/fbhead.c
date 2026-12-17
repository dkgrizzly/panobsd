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
#include <sys/ioctl.h>
#include <machine/fbio.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void
print_head(int fd, u_int32_t head)
{
    struct pano_fb_head_info hi;

    memset(&hi, 0, sizeof(hi));
    hi.head = head;
    if (ioctl(fd, FBIOGET_HEAD_INFO, &hi) < 0) {
        perror("FBIOGET_HEAD_INFO");
        return;
    }
    printf("head%u: present=%u enc=%u en=%u mirror=%u %ux%ux%u origin=(%u,%u) lock=%u\n",
           (unsigned)head, (unsigned)hi.present, (unsigned)hi.enc_acked,
           (unsigned)hi.enabled, (unsigned)hi.mirror,
           (unsigned)hi.width, (unsigned)hi.height, (unsigned)hi.bpp,
           (unsigned)hi.origin_x, (unsigned)hi.origin_y, (unsigned)hi.clk_locked);
}

static int
run_dualhead_test(int fd)
{
    struct pano_fb_info inf;
    struct pano_fb_head_info hi;
    struct pano_fb_head_mode hm;

    if (ioctl(fd, FBIOGET_INFO, &inf) < 0) {
        perror("FBIOGET_INFO");
        return 1;
    }
    if (!(inf.caps & PANO_FB_CAP_DUAL_HEAD)) {
        fprintf(stderr, "fbhead: PANO_FB_CAP_DUAL_HEAD missing (caps=0x%x)\n",
                (unsigned)inf.caps);
        return 1;
    }

    memset(&hi, 0, sizeof(hi));
    hi.head = 1;
    if (ioctl(fd, FBIOGET_HEAD_INFO, &hi) < 0 || !hi.present || !hi.enabled || !hi.mirror) {
        fprintf(stderr, "fbhead: unexpected initial head1 state\n");
        return 1;
    }

    memset(&hm, 0, sizeof(hm));
    hm.head = 1;
    hm.enable = 0;
    if (ioctl(fd, FBIOSET_HEAD_MODE, &hm) < 0) {
        perror("fbhead off");
        return 1;
    }
    memset(&hi, 0, sizeof(hi));
    hi.head = 1;
    if (ioctl(fd, FBIOGET_HEAD_INFO, &hi) < 0 || hi.enabled != 0u) {
        fprintf(stderr, "fbhead: head1 failed to disable\n");
        return 1;
    }

    memset(&hm, 0, sizeof(hm));
    hm.head = 1;
    hm.enable = 1;
    hm.mirror = 0;
    hm.width = 640;
    hm.height = 480;
    hm.origin_x = 16;
    hm.origin_y = 8;
    if (ioctl(fd, FBIOSET_HEAD_MODE, &hm) < 0) {
        perror("fbhead independent");
        return 1;
    }
    memset(&hi, 0, sizeof(hi));
    hi.head = 1;
    if (ioctl(fd, FBIOGET_HEAD_INFO, &hi) < 0 || !hi.enabled || hi.mirror ||
        hi.width != 640u || hi.height != 480u ||
        hi.origin_x != 16u || hi.origin_y != 8u || !hi.clk_locked) {
        fprintf(stderr, "fbhead: independent verification failed (en=%u mir=%u org=%u,%u lock=%u)\n",
                (unsigned)hi.enabled, (unsigned)hi.mirror,
                (unsigned)hi.origin_x, (unsigned)hi.origin_y, (unsigned)hi.clk_locked);
        return 1;
    }

    memset(&hm, 0, sizeof(hm));
    hm.head = 1;
    hm.enable = 1;
    hm.mirror = 1;
    if (ioctl(fd, FBIOSET_HEAD_MODE, &hm) < 0) {
        perror("fbhead restore mirror");
        return 1;
    }
    memset(&hi, 0, sizeof(hi));
    hi.head = 1;
    if (ioctl(fd, FBIOGET_HEAD_INFO, &hi) < 0 || !hi.enabled || !hi.mirror ||
        hi.origin_x != 0u || hi.origin_y != 0u) {
        fprintf(stderr, "fbhead: mirror restore failed\n");
        return 1;
    }

    print_head(fd, 0);
    print_head(fd, 1);
    printf("M7_DUALHEAD_PASS\n");
    return 0;
}

int
main(int argc, char **argv)
{
    struct pano_fb_head_mode hm;
    int fd, rc = 0;

    fd = open("/dev/fb0", O_RDWR);
    if (fd < 0) {
        perror("open /dev/fb0");
        return 1;
    }

    if (argc < 2 || strcmp(argv[1], "status") == 0) {
        print_head(fd, 0);
        print_head(fd, 1);
    } else if (strcmp(argv[1], "test") == 0) {
        rc = run_dualhead_test(fd);
    } else if (strcmp(argv[1], "off") == 0) {
        memset(&hm, 0, sizeof(hm));
        hm.head = 1;
        hm.enable = 0;
        if (ioctl(fd, FBIOSET_HEAD_MODE, &hm) < 0) {
            perror("FBIOSET_HEAD_MODE");
            rc = 1;
        }
    } else if (strcmp(argv[1], "mirror") == 0) {
        memset(&hm, 0, sizeof(hm));
        hm.head = 1;
        hm.enable = 1;
        hm.mirror = 1;
        if (ioctl(fd, FBIOSET_HEAD_MODE, &hm) < 0) {
            perror("FBIOSET_HEAD_MODE");
            rc = 1;
        }
    } else if (strcmp(argv[1], "mode") == 0 && argc >= 4) {
        memset(&hm, 0, sizeof(hm));
        hm.head = 1;
        hm.enable = 1;
        hm.mirror = 0;
        hm.width = (u_int32_t)atoi(argv[2]);
        hm.height = (u_int32_t)atoi(argv[3]);
        if (argc >= 6) {
            hm.origin_x = (u_int32_t)atoi(argv[4]);
            hm.origin_y = (u_int32_t)atoi(argv[5]);
        }
        if (ioctl(fd, FBIOSET_HEAD_MODE, &hm) < 0) {
            perror("FBIOSET_HEAD_MODE");
            rc = 1;
        }
    } else {
        fprintf(stderr, "usage: fbhead [status | off | mirror | mode <W> <H> [ox oy] | test]\n");
        rc = 1;
    }

    close(fd);
    return rc;
}
