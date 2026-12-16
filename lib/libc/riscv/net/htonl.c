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

#undef htonl
#undef ntohl
#undef htons
#undef ntohs

u_int32_t
htonl(u_int32_t x)
{
    return ((x & 0x000000ffu) << 24) |
           ((x & 0x0000ff00u) << 8)  |
           ((x & 0x00ff0000u) >> 8)  |
           ((x & 0xff000000u) >> 24);
}

u_int32_t
ntohl(u_int32_t x)
{
    return htonl(x);
}

u_int16_t
htons(u_int16_t x)
{
    return (u_int16_t)(((x & 0x00ffu) << 8) | ((x & 0xff00u) >> 8));
}

u_int16_t
ntohs(u_int16_t x)
{
    return htons(x);
}
