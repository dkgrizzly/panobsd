// SPDX-License-Identifier: GPL-3.0-or-later
// Freestanding LittleFS Configuration Header for PanoBoot

#ifndef PANOBOOT_LFS_CONFIG_H
#define PANOBOOT_LFS_CONFIG_H

#include "libc_min.h"
#include <stdbool.h>

#define LFS_NO_MALLOC     1
#define LFS_NO_DEBUG      1
#define LFS_NO_WARN       1
#define LFS_NO_ERROR      1
#define LFS_NO_ASSERT     1
#define LFS_NO_INTRINSICS 1

#define LFS_TRACE(...)
#define LFS_DEBUG(...)
#define LFS_WARN(...)
#define LFS_ERROR(...)
#define LFS_ASSERT(test) ((void)0)

#ifdef __cplusplus
extern "C" {
#endif

static inline uint32_t lfs_max(uint32_t a, uint32_t b) { return (a > b) ? a : b; }
static inline uint32_t lfs_min(uint32_t a, uint32_t b) { return (a < b) ? a : b; }
static inline uint32_t lfs_aligndown(uint32_t a, uint32_t alignment) { return a - (a % alignment); }
static inline uint32_t lfs_alignup(uint32_t a, uint32_t alignment) { return lfs_aligndown(a + alignment - 1u, alignment); }

static inline uint32_t lfs_npw2(uint32_t a)
{
    uint32_t r = 0u, s;
    a -= 1u;
    s = (a > 0xFFFFu) << 4; a >>= s; r |= s;
    s = (a > 0x00FFu) << 3; a >>= s; r |= s;
    s = (a > 0x000Fu) << 2; a >>= s; r |= s;
    s = (a > 0x0003u) << 1; a >>= s; r |= s;
    return (r | (a >> 1)) + 1u;
}

static inline uint32_t lfs_ctz(uint32_t a) { return lfs_npw2((a & (0u - a)) + 1u) - 1u; }

static inline uint32_t lfs_popc(uint32_t a)
{
    a = a - ((a >> 1) & 0x55555555u);
    a = (a & 0x33333333u) + ((a >> 2) & 0x33333333u);
    return (((a + (a >> 4)) & 0x0F0F0F0Fu) * 0x01010101u) >> 24;
}

static inline int lfs_scmp(uint32_t a, uint32_t b) { return (int)(unsigned)(a - b); }
static inline uint32_t lfs_fromle32(uint32_t a) { return a; }
static inline uint32_t lfs_tole32(uint32_t a) { return a; }
static inline uint32_t lfs_frombe32(uint32_t a)
{
    return ((a & 0x000000FFu) << 24) |
           ((a & 0x0000FF00u) << 8)  |
           ((a & 0x00FF0000u) >> 8)  |
           ((a & 0xFF000000u) >> 24);
}
static inline uint32_t lfs_tobe32(uint32_t a) { return lfs_frombe32(a); }

uint32_t lfs_crc(uint32_t crc, const void *buffer, size_t size);

static inline void *lfs_malloc(size_t size) { (void)size; return NULL; }
static inline void  lfs_free(void *p) { (void)p; }

#ifdef __cplusplus
}
#endif

#endif
