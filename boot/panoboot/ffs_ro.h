// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone Read-Only MBR + 4.4BSD FFSv1 Filesystem Reader API

#ifndef PANOBOOT_FFS_RO_H
#define PANOBOOT_FFS_RO_H

#include <stdint.h>

typedef int (*ffs_read_sectors_fn)(uint32_t lba, uint32_t count, void *buf, void *ctx);

typedef struct {
    ffs_read_sectors_fn read_fn;
    void    *ctx;
    uint32_t part_lba;
    uint32_t part_sectors;
    int32_t  iblkno;
    int32_t  cgoffset;
    int32_t  cgmask;
    uint32_t ncg;
    uint32_t bsize;
    uint32_t fsize;
    uint32_t frag;
    uint32_t fragshift;
    uint32_t fsbtodb;
    uint32_t nindir;
    uint32_t inopb;
    uint32_t ipg;
    uint32_t fpg;
} ffs_ro_t;

typedef struct {
    uint32_t ino;
    uint32_t size;
    uint8_t  is_dir;
    char     name[64];
} ffs_dirent_t;

int ffs_ro_mount(ffs_ro_t *fs, ffs_read_sectors_fn read_fn, void *ctx);
int ffs_ro_read_file(const ffs_ro_t *fs, const char *path,
                     uint8_t *dst, uint32_t max_len, uint32_t *out_len);
int ffs_ro_list_dir(const ffs_ro_t *fs, const char *path,
                    ffs_dirent_t *ents, uint32_t max_ents, uint32_t *out_cnt);

#endif
