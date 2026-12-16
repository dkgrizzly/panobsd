// SPDX-License-Identifier: GPL-3.0-or-later
// Host Utility to Build G2B LittleFS /boot/ SPIFS Image (0x980000..0xFBFFFF)

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../boot/third_party/littlefs/lfs.h"

#define G2_SPIFS_SIZE      0x640000u
#define SPIFS_BLOCK_SIZE   4096u
#define SPIFS_BLOCK_COUNT  (G2_SPIFS_SIZE / SPIFS_BLOCK_SIZE)

static uint8_t *g_flash = NULL;

static int bd_read(const struct lfs_config *c, lfs_block_t block,
                   lfs_off_t off, void *buffer, lfs_size_t size)
{
    uint32_t addr = block * c->block_size + off;
    if (addr + size > G2_SPIFS_SIZE)
        return LFS_ERR_IO;
    memcpy(buffer, g_flash + addr, size);
    return 0;
}

static int bd_prog(const struct lfs_config *c, lfs_block_t block,
                   lfs_off_t off, const void *buffer, lfs_size_t size)
{
    uint32_t addr = block * c->block_size + off;
    if (addr + size > G2_SPIFS_SIZE)
        return LFS_ERR_IO;
    const uint8_t *src = (const uint8_t *)buffer;
    for (uint32_t i = 0u; i < size; i++)
        g_flash[addr + i] &= src[i];
    return 0;
}

static int bd_erase(const struct lfs_config *c, lfs_block_t block)
{
    uint32_t addr = block * c->block_size;
    if (addr + c->block_size > G2_SPIFS_SIZE)
        return LFS_ERR_IO;
    memset(g_flash + addr, 0xFF, c->block_size);
    return 0;
}

static int bd_sync(const struct lfs_config *c)
{
    (void)c;
    return 0;
}

static int add_file(lfs_t *lfs, const char *vfs_path, const char *host_path)
{
    FILE *hf = fopen(host_path, "rb");
    if (!hf) {
        fprintf(stderr, "mkspifs: cannot open %s: %s\n", host_path, strerror(errno));
        return -1;
    }
    if (fseek(hf, 0, SEEK_END) != 0) {
        fclose(hf);
        return -1;
    }
    long fsz = ftell(hf);
    if (fsz < 0) {
        fclose(hf);
        return -1;
    }
    rewind(hf);

    uint8_t *buf = (uint8_t *)malloc((size_t)(fsz > 0 ? fsz : 1));
    if (!buf) {
        fclose(hf);
        return -1;
    }
    if (fsz > 0 && fread(buf, 1, (size_t)fsz, hf) != (size_t)fsz) {
        free(buf);
        fclose(hf);
        return -1;
    }
    fclose(hf);

    char tmp[512];
    if (strlen(vfs_path) >= sizeof(tmp)) {
        free(buf);
        return -1;
    }
    memcpy(tmp, vfs_path, strlen(vfs_path) + 1u);
    for (size_t i = 1; tmp[i]; i++) {
        if (tmp[i] == '/') {
            tmp[i] = '\0';
            int derr = lfs_mkdir(lfs, tmp);
            if (derr < 0 && derr != LFS_ERR_EXIST) {
                free(buf);
                return derr;
            }
            tmp[i] = '/';
        }
    }

    lfs_file_t lf;
    int err = lfs_file_open(lfs, &lf, vfs_path, LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC);
    if (err < 0) {
        fprintf(stderr, "mkspifs: lfs_file_open(%s) failed: %d\n", vfs_path, err);
        free(buf);
        return err;
    }
    if (fsz > 0) {
        lfs_ssize_t w = lfs_file_write(lfs, &lf, buf, (lfs_size_t)fsz);
        if (w != (lfs_ssize_t)fsz) {
            fprintf(stderr, "mkspifs: lfs_file_write(%s) short/err: %ld\n", vfs_path, (long)w);
            (void)lfs_file_close(lfs, &lf);
            free(buf);
            return -1;
        }
    }
    free(buf);
    return lfs_file_close(lfs, &lf);
}

int main(int argc, char **argv)
{
    const char *out_path = NULL;
    int full_size = 0;
    const char *add_specs[64];
    int add_cnt = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(argv[i], "--full") == 0) {
            full_size = 1;
        } else if (strcmp(argv[i], "--add") == 0 && i + 1 < argc) {
            if (add_cnt < 64)
                add_specs[add_cnt++] = argv[++i];
        } else {
            fprintf(stderr, "Usage: %s -o <out.bin> [--full] [--add /vfs/path=host_path]...\n", argv[0]);
            return 1;
        }
    }

    if (!out_path) {
        fprintf(stderr, "mkspifs: missing -o <out.bin>\n");
        return 1;
    }

    g_flash = (uint8_t *)malloc(G2_SPIFS_SIZE);
    if (!g_flash)
        return 1;
    memset(g_flash, 0xFF, G2_SPIFS_SIZE);

    struct lfs_config cfg = {
        .read           = bd_read,
        .prog           = bd_prog,
        .erase          = bd_erase,
        .sync           = bd_sync,
        .read_size      = 256u,
        .prog_size      = 256u,
        .block_size     = SPIFS_BLOCK_SIZE,
        .block_count    = SPIFS_BLOCK_COUNT,
        .block_cycles   = 500,
        .cache_size     = 256u,
        .lookahead_size = 64u,
    };

    lfs_t lfs;
    if (lfs_format(&lfs, &cfg) < 0 || lfs_mount(&lfs, &cfg) < 0) {
        fprintf(stderr, "mkspifs: format/mount failed\n");
        free(g_flash);
        return 1;
    }
    (void)lfs_mkdir(&lfs, "/boot");

    for (int i = 0; i < add_cnt; i++) {
        char spec[512];
        snprintf(spec, sizeof(spec), "%s", add_specs[i]);
        char *eq = strchr(spec, '=');
        if (!eq) {
            fprintf(stderr, "mkspifs: bad --add spec '%s'\n", add_specs[i]);
            (void)lfs_unmount(&lfs);
            free(g_flash);
            return 1;
        }
        *eq = '\0';
        if (add_file(&lfs, spec, eq + 1) < 0) {
            (void)lfs_unmount(&lfs);
            free(g_flash);
            return 1;
        }
    }
    (void)lfs_unmount(&lfs);

    uint32_t out_len = G2_SPIFS_SIZE;
    if (!full_size) {
        uint32_t last = 0u;
        for (uint32_t i = G2_SPIFS_SIZE; i > 0u; i--) {
            if (g_flash[i - 1u] != 0xFFu) {
                last = i;
                break;
            }
        }
        out_len = (last + 4095u) & ~4095u;
        if (out_len < 8192u)
            out_len = 8192u;
    }

    FILE *of = fopen(out_path, "wb");
    if (!of || fwrite(g_flash, 1, out_len, of) != out_len) {
        fprintf(stderr, "mkspifs: failed writing %s\n", out_path);
        if (of) fclose(of);
        free(g_flash);
        return 1;
    }
    fclose(of);
    free(g_flash);
    printf("Generated SPIFS image %s (%u B written, 6.25 MB LittleFS geometry)\n", out_path, out_len);
    return 0;
}
