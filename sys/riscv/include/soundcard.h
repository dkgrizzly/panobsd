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

#ifndef _RISCV_SOUNDCARD_H_
#define _RISCV_SOUNDCARD_H_

#include <sys/types.h>
#include <sys/ioccom.h>

/*
 * Standard OSS Audio Sample Formats
 */
#define AFMT_QUERY              0x00000000
#define AFMT_MU_LAW             0x00000001
#define AFMT_A_LAW              0x00000002
#define AFMT_IMA_ADPCM          0x00000004
#define AFMT_U8                 0x00000008
#define AFMT_S16_LE             0x00000010
#define AFMT_S16_BE             0x00000020
#define AFMT_S8                 0x00000040
#define AFMT_U16_LE             0x00000080
#define AFMT_U16_BE             0x00000100
#define AFMT_S24_LE             0x00000200
#define AFMT_S32_LE             0x00001000
#define AFMT_S16_NE             AFMT_S16_LE

/*
 * /dev/dsp IOCTLs (OSS v3 compatible)
 */
struct audio_buf_info {
    int fragments;
    int fragstotal;
    int fragsize;
    int bytes;
};

#define SNDCTL_DSP_RESET        _IO('P', 0)
#define SNDCTL_DSP_SYNC         _IO('P', 1)
#define SNDCTL_DSP_SPEED        _IOWR('P', 2, int)
#define SNDCTL_DSP_STEREO       _IOWR('P', 3, int)
#define SNDCTL_DSP_GETBLKSIZE   _IOR('P', 4, int)
#define SNDCTL_DSP_SETFMT       _IOWR('P', 5, int)
#define SNDCTL_DSP_CHANNELS     _IOWR('P', 6, int)
#define SNDCTL_DSP_POST         _IO('P', 8)
#define SNDCTL_DSP_SETFRAGMENT  _IOWR('P', 10, int)
#define SNDCTL_DSP_GETFMTS      _IOR('P', 11, int)
#define SNDCTL_DSP_GETOSPACE    _IOR('P', 12, struct audio_buf_info)
#define SNDCTL_DSP_GETISPACE    _IOR('P', 13, struct audio_buf_info)
#define SNDCTL_DSP_NONBLOCK     _IO('P', 14)
#define SNDCTL_DSP_GETCAPS      _IOR('P', 15, int)
#define SNDCTL_DSP_GETODELAY    _IOR('P', 23, int)

#define DSP_CAP_BATCH           0x00004000
#define DSP_CAP_REALTIME        0x00002000

/*
 * /dev/mixer IOCTLs (OSS v3 compatible)
 */
#define SOUND_MIXER_NRDEVICES   25
#define SOUND_MIXER_VOLUME      0
#define SOUND_MIXER_BASS        1
#define SOUND_MIXER_TREBLE      2
#define SOUND_MIXER_PCM         4
#define SOUND_MIXER_SPEAKER     5
#define SOUND_MIXER_LINE        6
#define SOUND_MIXER_MIC         7

#define SOUND_MIXER_DEVMASK     0xfe
#define SOUND_MIXER_RECMASK     0xfd
#define SOUND_MIXER_STEREODEVS  0xfb
#define SOUND_MIXER_CAPS        0xfc

#define MIXER_READ(dev)         _IOR('M', (dev), int)
#define MIXER_WRITE(dev)        _IOWR('M', (dev), int)

#define SOUND_MIXER_READ_VOLUME     MIXER_READ(SOUND_MIXER_VOLUME)
#define SOUND_MIXER_WRITE_VOLUME    MIXER_WRITE(SOUND_MIXER_VOLUME)
#define SOUND_MIXER_READ_BASS       MIXER_READ(SOUND_MIXER_BASS)
#define SOUND_MIXER_WRITE_BASS      MIXER_WRITE(SOUND_MIXER_BASS)
#define SOUND_MIXER_READ_TREBLE     MIXER_READ(SOUND_MIXER_TREBLE)
#define SOUND_MIXER_WRITE_TREBLE    MIXER_WRITE(SOUND_MIXER_TREBLE)
#define SOUND_MIXER_READ_PCM        MIXER_READ(SOUND_MIXER_PCM)
#define SOUND_MIXER_WRITE_PCM       MIXER_WRITE(SOUND_MIXER_PCM)
#define SOUND_MIXER_READ_DEVMASK    MIXER_READ(SOUND_MIXER_DEVMASK)
#define SOUND_MIXER_READ_RECMASK    MIXER_READ(SOUND_MIXER_RECMASK)
#define SOUND_MIXER_READ_STEREODEVS MIXER_READ(SOUND_MIXER_STEREODEVS)
#define SOUND_MIXER_READ_CAPS       MIXER_READ(SOUND_MIXER_CAPS)

#define SOUND_MASK_VOLUME       (1 << SOUND_MIXER_VOLUME)
#define SOUND_MASK_BASS         (1 << SOUND_MIXER_BASS)
#define SOUND_MASK_TREBLE       (1 << SOUND_MIXER_TREBLE)
#define SOUND_MASK_PCM          (1 << SOUND_MIXER_PCM)

/*
 * PanoBSD Audio Routing & Hardware Telemetry Extensions
 */
#define PANO_AUD_ROUTE_BOTH         0
#define PANO_AUD_ROUTE_HEADPHONE    1
#define PANO_AUD_ROUTE_SPEAKER      2
#define PANO_AUD_ROUTE_AUTO_HP      3

struct pano_audio_stats {
    u_int32_t frames;
    u_int32_t underruns;
    u_int32_t fifo_level;
    u_int32_t dma_rd_off;
    u_int32_t irq_count;
    u_int16_t peak_l;
    u_int16_t peak_r;
    u_int16_t wm8750_ok;
    u_int16_t running;
};

#define PANO_AUD_SET_ROUTE      _IOW('A', 1, int)
#define PANO_AUD_GET_ROUTE      _IOR('A', 2, int)
#define PANO_AUD_GET_STATS      _IOR('A', 3, struct pano_audio_stats)

#endif /* _RISCV_SOUNDCARD_H_ */
