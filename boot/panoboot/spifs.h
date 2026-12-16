// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBoot LittleFS Boot Volume (/boot/) Interface

#ifndef PANOBOOT_SPIFS_H
#define PANOBOOT_SPIFS_H

#include <stdint.h>

typedef struct {
    char     name[64];
    uint32_t size;
    uint8_t  is_dir;
} spifs_dirent_t;

int spifs_mount(int auto_format);
int spifs_format(void);
int spifs_sync(void);
int spifs_is_mounted(void);
int spifs_read_file(const char *path, uint8_t *dst, uint32_t cap, uint32_t *out_len);
int spifs_write_file(const char *path, const uint8_t *data, uint32_t len);
int spifs_remove(const char *path);
int spifs_list_dir(const char *path, spifs_dirent_t *out, uint32_t max_entries, uint32_t *out_cnt);
int spifs_stat_fs(uint32_t *used_blocks, uint32_t *total_blocks, uint32_t *block_size);

#endif
