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

static void
fill_stereo_wave(int16_t *pcm, int frames, int rate_hz, int freq_hz, int phase0)
{
    int half_period = rate_hz / (2 * (freq_hz > 0 ? freq_hz : 440));
    int i;

    if (half_period < 1)
        half_period = 1;
    for (i = 0; i < frames; i++) {
        int ph = (phase0 + i) / half_period;
        int16_t val_l = (ph & 1) ? 12000 : -12000;
        int16_t val_r = ((phase0 + i + (half_period / 2)) / half_period & 1) ? 10000 : -10000;
        pcm[i * 2 + 0] = val_l;
        pcm[i * 2 + 1] = val_r;
    }
}

static int
play_tone(int freq_hz, int ms, int rate_hz)
{
    int dsp, total_frames, written = 0, phase = 0;
    int fmt = AFMT_S16_LE, ch = 2, spd = rate_hz;
    static int16_t chunk[512 * 2];

    dsp = open("/dev/dsp", O_WRONLY);
    if (dsp < 0) {
        perror("open /dev/dsp");
        return 1;
    }
    if (ioctl(dsp, SNDCTL_DSP_SETFMT, &fmt) < 0 ||
        ioctl(dsp, SNDCTL_DSP_CHANNELS, &ch) < 0 ||
        ioctl(dsp, SNDCTL_DSP_SPEED, &spd) < 0) {
        perror("dsp ioctl");
        close(dsp);
        return 1;
    }
    total_frames = (spd * ms) / 1000;
    if (total_frames < 256)
        total_frames = 256;
    while (written < total_frames) {
        int n = total_frames - written;
        if (n > 512)
            n = 512;
        fill_stereo_wave(chunk, n, spd, freq_hz, phase);
        if (write(dsp, chunk, (size_t)(n * 4)) != (ssize_t)(n * 4)) {
            perror("write /dev/dsp");
            close(dsp);
            return 1;
        }
        phase += n;
        written += n;
    }
    (void)ioctl(dsp, SNDCTL_DSP_SYNC, 0);
    close(dsp);
    return 0;
}

int
main(int argc, char **argv)
{
    int mix, dsp;
    int vol, rvol, pcm, rpcm, fmts, fmt, ch, spd;
    struct audio_buf_info abi;
    struct pano_audio_stats st;
    static int16_t wave[2400 * 2];
    ssize_t wr;

    if (argc >= 2 && strcmp(argv[1], "tone") == 0) {
        int f = (argc >= 3) ? atoi(argv[2]) : 440;
        int ms = (argc >= 4) ? atoi(argv[3]) : 500;
        int sr = (argc >= 5) ? atoi(argv[4]) : 48000;
        return play_tone(f, ms, sr);
    }

    mix = open("/dev/mixer", O_RDWR);
    if (mix < 0) {
        perror("open /dev/mixer");
        return 1;
    }
    vol = 80 | (80 << 8);
    if (ioctl(mix, SOUND_MIXER_WRITE_VOLUME, &vol) < 0 ||
        ioctl(mix, SOUND_MIXER_READ_VOLUME, &rvol) < 0 ||
        rvol != (80 | (80 << 8))) {
        fprintf(stderr, "audtest: mixer volume mismatch (%x)\n", rvol);
        close(mix);
        return 1;
    }
    pcm = 95 | (95 << 8);
    if (ioctl(mix, SOUND_MIXER_WRITE_PCM, &pcm) < 0 ||
        ioctl(mix, SOUND_MIXER_READ_PCM, &rpcm) < 0 ||
        rpcm != (95 | (95 << 8))) {
        fprintf(stderr, "audtest: mixer pcm mismatch (%x)\n", rpcm);
        close(mix);
        return 1;
    }

    dsp = open("/dev/dsp", O_WRONLY);
    if (dsp < 0) {
        perror("open /dev/dsp");
        close(mix);
        return 1;
    }
    fmts = 0;
    if (ioctl(dsp, SNDCTL_DSP_GETFMTS, &fmts) < 0 || !(fmts & AFMT_S16_LE)) {
        fprintf(stderr, "audtest: bad fmts mask 0x%x\n", fmts);
        close(dsp);
        close(mix);
        return 1;
    }
    fmt = AFMT_S16_LE;
    ch = 2;
    spd = 48000;
    if (ioctl(dsp, SNDCTL_DSP_SETFMT, &fmt) < 0 || fmt != AFMT_S16_LE ||
        ioctl(dsp, SNDCTL_DSP_CHANNELS, &ch) < 0 || ch != 2 ||
        ioctl(dsp, SNDCTL_DSP_SPEED, &spd) < 0 || spd != 48000) {
        fprintf(stderr, "audtest: parameter setup failed (fmt=%x ch=%d spd=%d)\n",
                fmt, ch, spd);
        close(dsp);
        close(mix);
        return 1;
    }
    if (ioctl(dsp, SNDCTL_DSP_GETOSPACE, &abi) < 0 || abi.fragsize <= 0 || abi.bytes <= 0) {
        fprintf(stderr, "audtest: GETOSPACE failed\n");
        close(dsp);
        close(mix);
        return 1;
    }

    fill_stereo_wave(wave, 2400, 48000, 880, 0);
    wr = write(dsp, wave, sizeof(wave));
    if (wr != (ssize_t)sizeof(wave)) {
        fprintf(stderr, "audtest: short write %ld != %lu\n",
                (long)wr, (unsigned long)sizeof(wave));
        close(dsp);
        close(mix);
        return 1;
    }
    if (ioctl(dsp, SNDCTL_DSP_SYNC, 0) < 0) {
        perror("audtest: SNDCTL_DSP_SYNC");
        close(dsp);
        close(mix);
        return 1;
    }
    memset(&st, 0, sizeof(st));
    if (ioctl(mix, PANO_AUD_GET_STATS, &st) < 0) {
        perror("audtest: PANO_AUD_GET_STATS");
        close(dsp);
        close(mix);
        return 1;
    }
    close(dsp);
    close(mix);

    printf("audtest: frames=%lu irq=%lu underruns=%lu peak=(%u,%u) wm8750=%s\n",
           (unsigned long)st.frames, (unsigned long)st.irq_count,
           (unsigned long)st.underruns, (unsigned)st.peak_l, (unsigned)st.peak_r,
           st.wm8750_ok ? "detected" : "sim");
    if (st.frames < 1000u || st.irq_count == 0u || st.peak_l == 0u || st.peak_r == 0u) {
        fprintf(stderr, "audtest: hardware audio check failed\n");
        return 1;
    }
    printf("M7_AUDIO_PASS\n");
    return 0;
}
