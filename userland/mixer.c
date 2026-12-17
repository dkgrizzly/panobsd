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
#include <sys/soundcard.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *
route_name(int r)
{
    switch (r) {
    case PANO_AUD_ROUTE_BOTH:      return "both";
    case PANO_AUD_ROUTE_HEADPHONE: return "hp";
    case PANO_AUD_ROUTE_SPEAKER:   return "spk";
    case PANO_AUD_ROUTE_AUTO_HP:   return "auto";
    default:                       return "unknown";
    }
}

static void
print_mixer(int fd)
{
    int vol = 0, pcm = 0, bass = 0, treb = 0, route = 0;

    (void)ioctl(fd, SOUND_MIXER_READ_VOLUME, &vol);
    (void)ioctl(fd, SOUND_MIXER_READ_PCM, &pcm);
    (void)ioctl(fd, SOUND_MIXER_READ_BASS, &bass);
    (void)ioctl(fd, SOUND_MIXER_READ_TREBLE, &treb);
    (void)ioctl(fd, PANO_AUD_GET_ROUTE, &route);
    printf("vol    : %d:%d\n", vol & 0x7F, (vol >> 8) & 0x7F);
    printf("pcm    : %d:%d\n", pcm & 0x7F, (pcm >> 8) & 0x7F);
    printf("bass   : %d\n", bass & 0x7F);
    printf("treble : %d\n", treb & 0x7F);
    printf("route  : %s\n", route_name(route));
}

int
main(int argc, char **argv)
{
    int fd, val;

    fd = open("/dev/mixer", O_RDWR);
    if (fd < 0) {
        perror("open /dev/mixer");
        return 1;
    }
    if (argc < 2) {
        print_mixer(fd);
        close(fd);
        return 0;
    }
    if (argc < 3) {
        fprintf(stderr, "usage: mixer [vol|pcm|bass|treble <0..100> | route <both|hp|spk|auto>]\n");
        close(fd);
        return 1;
    }
    if (strcmp(argv[1], "vol") == 0) {
        val = atoi(argv[2]);
        val = (val & 0x7F) | ((val & 0x7F) << 8);
        if (ioctl(fd, SOUND_MIXER_WRITE_VOLUME, &val) < 0) {
            perror("SOUND_MIXER_WRITE_VOLUME");
            close(fd);
            return 1;
        }
    } else if (strcmp(argv[1], "pcm") == 0) {
        val = atoi(argv[2]);
        val = (val & 0x7F) | ((val & 0x7F) << 8);
        if (ioctl(fd, SOUND_MIXER_WRITE_PCM, &val) < 0) {
            perror("SOUND_MIXER_WRITE_PCM");
            close(fd);
            return 1;
        }
    } else if (strcmp(argv[1], "bass") == 0) {
        val = atoi(argv[2]);
        if (ioctl(fd, SOUND_MIXER_WRITE_BASS, &val) < 0) {
            perror("SOUND_MIXER_WRITE_BASS");
            close(fd);
            return 1;
        }
    } else if (strcmp(argv[1], "treble") == 0) {
        val = atoi(argv[2]);
        if (ioctl(fd, SOUND_MIXER_WRITE_TREBLE, &val) < 0) {
            perror("SOUND_MIXER_WRITE_TREBLE");
            close(fd);
            return 1;
        }
    } else if (strcmp(argv[1], "route") == 0) {
        if (strcmp(argv[2], "both") == 0)
            val = PANO_AUD_ROUTE_BOTH;
        else if (strcmp(argv[2], "hp") == 0)
            val = PANO_AUD_ROUTE_HEADPHONE;
        else if (strcmp(argv[2], "spk") == 0)
            val = PANO_AUD_ROUTE_SPEAKER;
        else if (strcmp(argv[2], "auto") == 0)
            val = PANO_AUD_ROUTE_AUTO_HP;
        else {
            fprintf(stderr, "mixer: unknown route '%s'\n", argv[2]);
            close(fd);
            return 1;
        }
        if (ioctl(fd, PANO_AUD_SET_ROUTE, &val) < 0) {
            perror("PANO_AUD_SET_ROUTE");
            close(fd);
            return 1;
        }
    } else {
        fprintf(stderr, "mixer: unknown control '%s'\n", argv[1]);
        close(fd);
        return 1;
    }
    print_mixer(fd);
    close(fd);
    return 0;
}
