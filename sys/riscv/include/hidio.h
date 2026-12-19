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

#ifndef _RISCV_HIDIO_H_
#define _RISCV_HIDIO_H_

#include <sys/types.h>
#include <sys/ioccom.h>

#define UKBD_MODE_TTY   0
#define UKBD_MODE_RAW   1

#define UMS_PROTO_EVENT 0
#define UMS_PROTO_IMPS2 1

#define UMS_FLAG_ABS    0x01u

struct ukbd_event {
    u_int8_t usage;
    u_int8_t modifiers;
    u_int8_t pressed;
    u_int8_t ascii;
};

struct ums_event {
    int16_t  dx;
    int16_t  dy;
    int8_t   dz;
    int8_t   dw;
    u_int8_t buttons;
    u_int8_t flags;
};

struct ums_pos {
    int16_t  x;
    int16_t  y;
    u_int8_t buttons;
    u_int8_t pad;
};

#define UKBDIOC_SETMODE _IOW('k', 1, int)
#define UKBDIOC_GETMODE _IOR('k', 2, int)
#define UKBDIOC_INJECT  _IOW('k', 3, struct ukbd_event)

#define UMSIOC_SETPROTO _IOW('m', 1, int)
#define UMSIOC_GETPOS   _IOR('m', 2, struct ums_pos)
#define UMSIOC_INJECT   _IOW('m', 3, struct ums_event)

#endif /* _RISCV_HIDIO_H_ */
