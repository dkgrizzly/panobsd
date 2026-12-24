// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBoot LittleFS Boot Volume (/boot/) over M25P128 SPI Flash Region

#include "spifs.h"
#include "spi_flash.h"
#include "libc_min.h"

#ifdef PANOBOOT_G1

int spifs_is_mounted(void) { return 0; }
int spifs_format(void) { return -1; }
int spifs_mount(int auto_format) { (void)auto_format; return -1; }
int spifs_sync(void) { return 0; }
int spifs_read_file(const char *path, uint8_t *dst, uint32_t cap, uint32_t *out_len)
{ (void)path; (void)dst; (void)cap; (void)out_len; return -1; }
int spifs_write_file(const char *path, const uint8_t *data, uint32_t len)
{ (void)path; (void)data; (void)len; return -1; }
int spifs_remove(const char *path) { (void)path; return -1; }
int spifs_list_dir(const char *path, spifs_dirent_t *out, uint32_t max_entries, uint32_t *out_cnt)
{ (void)path; (void)out; (void)max_entries; if (out_cnt) *out_cnt = 0u; return -1; }
int spifs_stat_fs(uint32_t *used_blocks, uint32_t *total_blocks, uint32_t *block_size)
{
    if (used_blocks) *used_blocks = 0u;
    if (total_blocks) *total_blocks = 0u;
    if (block_size) *block_size = 0u;
    return -1;
}

#else

#include "../third_party/littlefs/lfs.h"

#define SPIFS_BLOCK_SIZE   4096u
#define SPIFS_BLOCK_COUNT  (G2_SPIFS_FLASH_SIZE / SPIFS_BLOCK_SIZE)
#define SPIFS_PAGE_SIZE    256u
#define SPIFS_LOOKAHEAD_SZ 64u

uint32_t lfs_crc(uint32_t crc, const void *buffer, size_t size)
{
    static const uint32_t rtable[16] = {
        0x00000000u, 0x1db71064u, 0x3b6e20c8u, 0x26d930acu,
        0x76dc4190u, 0x6b6b51f4u, 0x4db26158u, 0x5005713cu,
        0xedb88320u, 0xf00f9344u, 0xd6d6a3e8u, 0xcb61b38cu,
        0x9b64c2b0u, 0x86d3d2d4u, 0xa00ae278u, 0xbdbdf21cu,
    };
    const uint8_t *data = (const uint8_t *)buffer;
    for (size_t i = 0u; i < size; i++) {
        crc = (crc >> 4) ^ rtable[(crc ^ (data[i] >> 0)) & 0xfu];
        crc = (crc >> 4) ^ rtable[(crc ^ (data[i] >> 4)) & 0xfu];
    }
    return crc;
}

static lfs_t   g_lfs;
static int     g_mounted = 0;
static uint8_t g_read_buf[SPIFS_PAGE_SIZE];
static uint8_t g_prog_buf[SPIFS_PAGE_SIZE];
static uint8_t g_lookahead_buf[SPIFS_LOOKAHEAD_SZ];
static uint8_t g_file_buf[SPIFS_PAGE_SIZE];

static int bd_read(const struct lfs_config *c, lfs_block_t block,
                   lfs_off_t off, void *buffer, lfs_size_t size)
{
    uint32_t addr = block * c->block_size + off;
    return (spi_flash_region_read(addr, buffer, size) == 0) ? LFS_ERR_OK : LFS_ERR_IO;
}

static int bd_prog(const struct lfs_config *c, lfs_block_t block,
                   lfs_off_t off, const void *buffer, lfs_size_t size)
{
    uint32_t addr = block * c->block_size + off;
    return (spi_flash_region_prog(addr, buffer, size) == 0) ? LFS_ERR_OK : LFS_ERR_IO;
}

static int bd_erase(const struct lfs_config *c, lfs_block_t block)
{
    uint32_t addr = block * c->block_size;
    return (spi_flash_region_erase_4k(addr) == 0) ? LFS_ERR_OK : LFS_ERR_IO;
}

static int bd_sync(const struct lfs_config *c)
{
    (void)c;
    return (spi_flash_region_sync() == 0) ? LFS_ERR_OK : LFS_ERR_IO;
}

static const struct lfs_config g_lfs_cfg = {
    .context          = NULL,
    .read             = bd_read,
    .prog             = bd_prog,
    .erase            = bd_erase,
    .sync             = bd_sync,
    .read_size        = SPIFS_PAGE_SIZE,
    .prog_size        = SPIFS_PAGE_SIZE,
    .block_size       = SPIFS_BLOCK_SIZE,
    .block_count      = SPIFS_BLOCK_COUNT,
    .block_cycles     = 500,
    .cache_size       = SPIFS_PAGE_SIZE,
    .lookahead_size   = SPIFS_LOOKAHEAD_SZ,
    .read_buffer      = g_read_buf,
    .prog_buffer      = g_prog_buf,
    .lookahead_buffer = g_lookahead_buf,
    .name_max         = 0,
    .file_max         = 0,
    .attr_max         = 0,
};

static const char *norm_path(const char *path)
{
    if (!path)
        return "/";
    while (path[0] == '/' && path[1] == '/')
        path++;
    return path[0] ? path : "/";
}

static int ensure_parent_dirs(const char *path)
{
    char tmp[96];
    strncpy(tmp, path, sizeof(tmp) - 1u);
    tmp[sizeof(tmp) - 1u] = '\0';

    for (size_t i = 1u; tmp[i]; i++) {
        if (tmp[i] == '/') {
            tmp[i] = '\0';
            int err = lfs_mkdir(&g_lfs, tmp);
            if (err < 0 && err != LFS_ERR_EXIST)
                return err;
            tmp[i] = '/';
        }
    }
    return 0;
}

int spifs_is_mounted(void)
{
    return g_mounted;
}

int spifs_format(void)
{
    if (g_mounted) {
        (void)lfs_unmount(&g_lfs);
        g_mounted = 0;
    }
    spi_flash_region_reset_cache();
    int err = lfs_format(&g_lfs, &g_lfs_cfg);
    if (err < 0)
        return err;
    err = lfs_mount(&g_lfs, &g_lfs_cfg);
    if (err < 0)
        return err;
    g_mounted = 1;
    err = lfs_mkdir(&g_lfs, "/boot");
    if (err < 0 && err != LFS_ERR_EXIST)
        return err;
    return spifs_sync();
}

int spifs_mount(int auto_format)
{
    if (g_mounted)
        return 0;
    spi_flash_region_reset_cache();
    int err = lfs_mount(&g_lfs, &g_lfs_cfg);
    if (err < 0 && auto_format)
        return spifs_format();
    if (err < 0)
        return err;
    g_mounted = 1;
    (void)lfs_mkdir(&g_lfs, "/boot");
    return spifs_sync();
}

int spifs_sync(void)
{
    return (spi_flash_region_sync() == 0) ? 0 : -1;
}

int spifs_read_file(const char *path, uint8_t *dst, uint32_t cap, uint32_t *out_len)
{
    if (!g_mounted || !path || !dst)
        return -1;
    const char *p = norm_path(path);
    lfs_file_t f;
    struct lfs_file_config fc;
    memset(&fc, 0, sizeof(fc));
    fc.buffer = g_file_buf;

    int err = lfs_file_opencfg(&g_lfs, &f, p, LFS_O_RDONLY, &fc);
    if (err < 0)
        return err;

    lfs_soff_t sz = lfs_file_size(&g_lfs, &f);
    if (sz < 0 || (uint32_t)sz > cap) {
        (void)lfs_file_close(&g_lfs, &f);
        return -2;
    }

    uint32_t total = 0u;
    while (total < (uint32_t)sz) {
        lfs_ssize_t n = lfs_file_read(&g_lfs, &f, dst + total, (uint32_t)sz - total);
        if (n <= 0) {
            (void)lfs_file_close(&g_lfs, &f);
            return -3;
        }
        total += (uint32_t)n;
    }
    (void)lfs_file_close(&g_lfs, &f);
    if (out_len)
        *out_len = total;
    return 0;
}

int spifs_write_file(const char *path, const uint8_t *data, uint32_t len)
{
    if (!g_mounted || !path || (!data && len > 0u))
        return -1;
    const char *p = norm_path(path);
    int rc = ensure_parent_dirs(p);
    if (rc < 0)
        return rc;

    lfs_file_t f;
    struct lfs_file_config fc;
    memset(&fc, 0, sizeof(fc));
    fc.buffer = g_file_buf;

    int err = lfs_file_opencfg(&g_lfs, &f, p, LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC, &fc);
    if (err < 0)
        return err;

    uint32_t off = 0u;
    while (off < len) {
        lfs_ssize_t n = lfs_file_write(&g_lfs, &f, data + off, len - off);
        if (n <= 0) {
            (void)lfs_file_close(&g_lfs, &f);
            return (n < 0) ? (int)n : -2;
        }
        off += (uint32_t)n;
    }
    err = lfs_file_close(&g_lfs, &f);
    if (err < 0)
        return err;
    return spifs_sync();
}

int spifs_remove(const char *path)
{
    if (!g_mounted || !path)
        return -1;
    int err = lfs_remove(&g_lfs, norm_path(path));
    if (err < 0)
        return err;
    return spifs_sync();
}

int spifs_list_dir(const char *path, spifs_dirent_t *out, uint32_t max_entries, uint32_t *out_cnt)
{
    if (!g_mounted || !path || !out_cnt)
        return -1;
    lfs_dir_t dir;
    int err = lfs_dir_open(&g_lfs, &dir, norm_path(path));
    if (err < 0)
        return err;

    uint32_t cnt = 0u;
    struct lfs_info info;
    while (lfs_dir_read(&g_lfs, &dir, &info) > 0) {
        if (strcmp(info.name, ".") == 0 || strcmp(info.name, "..") == 0)
            continue;
        if (out && cnt < max_entries) {
            strncpy(out[cnt].name, info.name, sizeof(out[cnt].name) - 1u);
            out[cnt].name[sizeof(out[cnt].name) - 1u] = '\0';
            out[cnt].size   = (uint32_t)info.size;
            out[cnt].is_dir = (info.type == LFS_TYPE_DIR) ? 1u : 0u;
        }
        cnt++;
    }
    (void)lfs_dir_close(&g_lfs, &dir);
    *out_cnt = cnt;
    return 0;
}

int spifs_stat_fs(uint32_t *used_blocks, uint32_t *total_blocks, uint32_t *block_size)
{
    if (!g_mounted)
        return -1;
    lfs_ssize_t used = lfs_fs_size(&g_lfs);
    if (used < 0)
        return (int)used;
    if (used_blocks)
        *used_blocks = (uint32_t)used;
    if (total_blocks)
        *total_blocks = g_lfs_cfg.block_count;
    if (block_size)
        *block_size = g_lfs_cfg.block_size;
    return 0;
}

#endif
