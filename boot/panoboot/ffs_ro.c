// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone Read-Only MBR + 4.4BSD FFSv1 Filesystem Reader

#include "ffs_ro.h"
#include "libc_min.h"

#define SECTSIZE        512u
#define PTYPE_BSDFFS    0xB7u
#define FFS_SB_OFFSET   16u      // SBLOCK = 8192 bytes = 16 sectors
#define FFS_MAGIC_V1    0x011954
#define FFS_ROOTINO     2u
#define FFS_NDADDR      12u
#define FFS_NIADDR      3u
#define FFS_INODE_SIZE  128u
#define FFS_IFMT        0xF000u
#define FFS_IFDIR       0x4000u
#define FFS_IFREG       0x8000u
#define FFS_MAX_BSIZE   8192u

// Superblock byte offsets (sys/ufs/ffs/fs.h)
#define SB_IBLKNO       16u
#define SB_CGOFFSET     24u
#define SB_CGMASK       28u
#define SB_NCG          44u
#define SB_BSIZE        48u
#define SB_FSIZE        52u
#define SB_FRAG         56u
#define SB_FRAGSHIFT    96u
#define SB_FSBTODB      100u
#define SB_NINDIR       116u
#define SB_INOPB        120u
#define SB_IPG          184u
#define SB_FPG          188u
#define SB_MAGIC        1372u

typedef struct {
    uint16_t mode;
    uint32_t size;
    int32_t  db[FFS_NDADDR];
    int32_t  ib[FFS_NIADDR];
} ffs_inode_t;

static uint8_t        s_sb_buf[1536];
static uint8_t        s_blk_buf[FFS_MAX_BSIZE];
static uint8_t        s_indir1_buf[FFS_MAX_BSIZE];
static uint8_t        s_indir2_buf[FFS_MAX_BSIZE];
static const ffs_ro_t *s_cache_fs   = NULL;
static int32_t        s_cache_ib1   = -1;
static int32_t        s_cache_ib2   = -1;

static uint16_t rd16le(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd32le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int32_t rds32le(const uint8_t *p)
{
    return (int32_t)rd32le(p);
}

static void invalidate_cache(const ffs_ro_t *fs)
{
    if (s_cache_fs != fs) {
        s_cache_fs  = fs;
        s_cache_ib1 = -1;
        s_cache_ib2 = -1;
    }
}

static int read_fs_frags(const ffs_ro_t *fs, int32_t frag_addr,
                         uint32_t bytes, uint8_t *dst)
{
    if (frag_addr <= 0 || bytes == 0u)
        return -1;
    uint32_t lba = fs->part_lba + ((uint32_t)frag_addr << fs->fsbtodb);
    uint32_t secs = (bytes + SECTSIZE - 1u) >> 9;
    return fs->read_fn(lba, secs, dst, fs->ctx);
}

static int load_inode(const ffs_ro_t *fs, uint32_t ino, ffs_inode_t *out)
{
    if (ino == 0u || fs->ipg == 0u || fs->inopb == 0u)
        return -1;

    uint32_t cg = ino / fs->ipg;
    if (cg >= fs->ncg)
        return -1;

    int32_t cgbase  = (int32_t)(cg * fs->fpg);
    int32_t cgoff   = fs->cgoffset * (int32_t)(cg & (uint32_t)~fs->cgmask);
    uint32_t in_cg  = ino % fs->ipg;
    uint32_t blk_ix = in_cg / fs->inopb;
    uint32_t ent_ix = in_cg % fs->inopb;
    int32_t iblk    = cgbase + cgoff + fs->iblkno + (int32_t)(blk_ix << fs->fragshift);

    if (read_fs_frags(fs, iblk, fs->bsize, s_blk_buf) != 0)
        return -1;

    const uint8_t *dp = s_blk_buf + ent_ix * FFS_INODE_SIZE;
    if (rd32le(dp + 12u) != 0u)
        return -1; // >4 GB file unsupported in 32-bit loader

    out->mode = rd16le(dp + 0u);
    out->size = rd32le(dp + 8u);
    for (uint32_t i = 0u; i < FFS_NDADDR; i++)
        out->db[i] = rds32le(dp + 40u + i * 4u);
    for (uint32_t i = 0u; i < FFS_NIADDR; i++)
        out->ib[i] = rds32le(dp + 88u + i * 4u);
    return 0;
}

static int32_t map_file_block(const ffs_ro_t *fs, const ffs_inode_t *in, uint32_t lbn)
{
    invalidate_cache(fs);

    if (lbn < FFS_NDADDR)
        return in->db[lbn];

    uint32_t rem = lbn - FFS_NDADDR;
    if (rem < fs->nindir) {
        if (in->ib[0] <= 0)
            return 0;
        if (s_cache_ib1 != in->ib[0]) {
            if (read_fs_frags(fs, in->ib[0], fs->bsize, s_indir1_buf) != 0)
                return -1;
            s_cache_ib1 = in->ib[0];
        }
        return rds32le(s_indir1_buf + rem * 4u);
    }

    rem -= fs->nindir;
    if (rem < (fs->nindir * fs->nindir)) {
        if (in->ib[1] <= 0)
            return 0;
        if (s_cache_ib2 != in->ib[1]) {
            if (read_fs_frags(fs, in->ib[1], fs->bsize, s_indir2_buf) != 0)
                return -1;
            s_cache_ib2 = in->ib[1];
        }
        int32_t lvl1 = rds32le(s_indir2_buf + (rem / fs->nindir) * 4u);
        if (lvl1 <= 0)
            return 0;
        if (s_cache_ib1 != lvl1) {
            if (read_fs_frags(fs, lvl1, fs->bsize, s_indir1_buf) != 0)
                return -1;
            s_cache_ib1 = lvl1;
        }
        return rds32le(s_indir1_buf + (rem % fs->nindir) * 4u);
    }

    return -1;
}

static uint32_t lbn_disk_bytes(const ffs_ro_t *fs, uint32_t file_size, uint32_t lbn)
{
    uint64_t end = (uint64_t)(lbn + 1u) * (uint64_t)fs->bsize;
    if (lbn >= FFS_NDADDR || (uint64_t)file_size >= end)
        return fs->bsize;
    uint32_t rem = file_size - (lbn * fs->bsize);
    if (rem == 0u)
        return fs->fsize;
    uint32_t nfr = (rem + fs->fsize - 1u) / fs->fsize;
    return nfr * fs->fsize;
}

static int find_in_dir(const ffs_ro_t *fs, const ffs_inode_t *dir,
                       const char *name, uint32_t name_len, uint32_t *ino_out)
{
    if ((dir->mode & FFS_IFMT) != FFS_IFDIR)
        return -1;

    uint32_t nblks = (dir->size + fs->bsize - 1u) / fs->bsize;
    for (uint32_t lbn = 0u; lbn < nblks; lbn++) {
        int32_t blk = map_file_block(fs, dir, lbn);
        if (blk < 0)
            return -1;
        if (blk == 0)
            continue;
        uint32_t rbytes = lbn_disk_bytes(fs, dir->size, lbn);
        if (read_fs_frags(fs, blk, rbytes, s_blk_buf) != 0)
            return -1;

        uint32_t valid = dir->size - lbn * fs->bsize;
        if (valid > fs->bsize) valid = fs->bsize;
        if (valid > rbytes) valid = rbytes;

        uint32_t pos = 0u;
        while (pos + 8u <= valid) {
            uint32_t d_ino    = rd32le(s_blk_buf + pos + 0u);
            uint16_t d_reclen = rd16le(s_blk_buf + pos + 4u);
            uint8_t  d_namlen = s_blk_buf[pos + 7u];
            if (d_reclen < 8u || pos + d_reclen > valid)
                break;
            if (d_ino != 0u && d_namlen == name_len &&
                (pos + 8u + d_namlen) <= (pos + d_reclen) &&
                memcmp(s_blk_buf + pos + 8u, name, name_len) == 0) {
                *ino_out = d_ino;
                return 0;
            }
            pos += d_reclen;
        }
    }
    return -1;
}

static int resolve_path(const ffs_ro_t *fs, const char *path, uint32_t *ino_out, ffs_inode_t *in_out)
{
    if (!fs || !fs->read_fn || !path)
        return -1;

    uint32_t cur_ino = FFS_ROOTINO;
    ffs_inode_t cur;
    if (load_inode(fs, cur_ino, &cur) != 0)
        return -1;

    const char *p = path;
    while (*p != '\0') {
        while (*p == '/')
            p++;
        if (*p == '\0')
            break;
        const char *q = p;
        while (*q != '\0' && *q != '/')
            q++;
        uint32_t nlen = (uint32_t)(q - p);
        if (nlen == 1u && p[0] == '.') {
            p = q;
            continue;
        }
        uint32_t next_ino = 0u;
        if (find_in_dir(fs, &cur, p, nlen, &next_ino) != 0)
            return -1;
        if (load_inode(fs, next_ino, &cur) != 0)
            return -1;
        cur_ino = next_ino;
        p = q;
    }

    if (ino_out) *ino_out = cur_ino;
    if (in_out)  *in_out  = cur;
    return 0;
}

int ffs_ro_mount(ffs_ro_t *fs, ffs_read_sectors_fn read_fn, void *ctx)
{
    if (!fs || !read_fn)
        return -1;

    memset(fs, 0, sizeof(*fs));
    fs->read_fn = read_fn;
    fs->ctx     = ctx;

    // Inspect sector 0 for an MBR with a 0xB7 (4.4BSD FFS) partition; fall back to raw disk.
    if (read_fn(0u, 1u, s_blk_buf, ctx) != 0)
        return -1;
    if (s_blk_buf[510] == 0x55u && s_blk_buf[511] == 0xAAu) {
        for (uint32_t i = 0u; i < 4u; i++) {
            const uint8_t *e = s_blk_buf + 446u + i * 16u;
            uint8_t  ptype = e[4];
            uint32_t start = rd32le(e + 8u);
            uint32_t size  = rd32le(e + 12u);
            if (ptype == PTYPE_BSDFFS && size > 0u) {
                fs->part_lba     = start;
                fs->part_sectors = size;
                break;
            }
        }
    }

    if (read_fn(fs->part_lba + FFS_SB_OFFSET, 3u, s_sb_buf, ctx) != 0)
        goto fail;
    if (rds32le(s_sb_buf + SB_MAGIC) != FFS_MAGIC_V1)
        goto fail;

    fs->iblkno    = rds32le(s_sb_buf + SB_IBLKNO);
    fs->cgoffset  = rds32le(s_sb_buf + SB_CGOFFSET);
    fs->cgmask    = rds32le(s_sb_buf + SB_CGMASK);
    fs->ncg       = rd32le(s_sb_buf + SB_NCG);
    fs->bsize     = rd32le(s_sb_buf + SB_BSIZE);
    fs->fsize     = rd32le(s_sb_buf + SB_FSIZE);
    fs->frag      = rd32le(s_sb_buf + SB_FRAG);
    fs->fragshift = rd32le(s_sb_buf + SB_FRAGSHIFT);
    fs->fsbtodb   = rd32le(s_sb_buf + SB_FSBTODB);
    fs->nindir    = rd32le(s_sb_buf + SB_NINDIR);
    fs->inopb     = rd32le(s_sb_buf + SB_INOPB);
    fs->ipg       = rd32le(s_sb_buf + SB_IPG);
    fs->fpg       = rd32le(s_sb_buf + SB_FPG);

    if (fs->bsize < SECTSIZE || fs->bsize > FFS_MAX_BSIZE ||
        (fs->bsize & (fs->bsize - 1u)) != 0u ||
        fs->fsize < SECTSIZE || fs->fsize > fs->bsize ||
        fs->ipg == 0u || fs->inopb == 0u || fs->fpg == 0u || fs->ncg == 0u ||
        fs->nindir != (fs->bsize / 4u))
        goto fail;

    s_cache_fs  = NULL;
    s_cache_ib1 = -1;
    s_cache_ib2 = -1;

    ffs_inode_t root;
    if (load_inode(fs, FFS_ROOTINO, &root) != 0 || (root.mode & FFS_IFMT) != FFS_IFDIR)
        goto fail;
    return 0;

fail:
    memset(fs, 0, sizeof(*fs));
    return -1;
}

int ffs_ro_read_file(const ffs_ro_t *fs, const char *path,
                     uint8_t *dst, uint32_t max_len, uint32_t *out_len)
{
    if (!fs || !fs->read_fn || !path || !dst)
        return -1;

    ffs_inode_t in;
    if (resolve_path(fs, path, NULL, &in) != 0)
        return -2;
    if ((in.mode & FFS_IFMT) != FFS_IFREG)
        return -3;
    if (in.size > max_len)
        return -4;

    uint32_t done = 0u;
    uint32_t nblks = (in.size + fs->bsize - 1u) / fs->bsize;
    for (uint32_t lbn = 0u; lbn < nblks; lbn++) {
        uint32_t rem = in.size - done;
        uint32_t take = (rem > fs->bsize) ? fs->bsize : rem;
        int32_t blk = map_file_block(fs, &in, lbn);
        if (blk < 0)
            return -5;
        if (blk == 0) {
            memset(dst + done, 0, take);
        } else {
            uint32_t rbytes = lbn_disk_bytes(fs, in.size, lbn);
            if (take == rbytes && (take % SECTSIZE) == 0u) {
                if (read_fs_frags(fs, blk, rbytes, dst + done) != 0)
                    return -5;
            } else {
                if (read_fs_frags(fs, blk, rbytes, s_blk_buf) != 0)
                    return -5;
                memcpy(dst + done, s_blk_buf, take);
            }
        }
        done += take;
    }

    if (out_len)
        *out_len = done;
    return 0;
}

int ffs_ro_list_dir(const ffs_ro_t *fs, const char *path,
                    ffs_dirent_t *ents, uint32_t max_ents, uint32_t *out_cnt)
{
    if (!fs || !fs->read_fn || !ents)
        return -1;

    ffs_inode_t dir;
    if (resolve_path(fs, (path && path[0]) ? path : "/", NULL, &dir) != 0)
        return -2;
    if ((dir.mode & FFS_IFMT) != FFS_IFDIR)
        return -3;

    uint32_t cnt = 0u;
    uint32_t nblks = (dir.size + fs->bsize - 1u) / fs->bsize;
    for (uint32_t lbn = 0u; lbn < nblks && cnt < max_ents; lbn++) {
        int32_t blk = map_file_block(fs, &dir, lbn);
        if (blk < 0)
            return -4;
        if (blk == 0)
            continue;
        uint32_t rbytes = lbn_disk_bytes(fs, dir.size, lbn);
        if (read_fs_frags(fs, blk, rbytes, s_blk_buf) != 0)
            return -4;

        uint32_t valid = dir.size - lbn * fs->bsize;
        if (valid > fs->bsize) valid = fs->bsize;
        if (valid > rbytes) valid = rbytes;

        uint32_t pos = 0u;
        while (pos + 8u <= valid && cnt < max_ents) {
            uint32_t d_ino    = rd32le(s_blk_buf + pos + 0u);
            uint16_t d_reclen = rd16le(s_blk_buf + pos + 4u);
            uint8_t  d_namlen = s_blk_buf[pos + 7u];
            if (d_reclen < 8u || pos + d_reclen > valid)
                break;
            if (d_ino != 0u && d_namlen > 0u && (pos + 8u + d_namlen) <= (pos + d_reclen)) {
                const char *nm = (const char *)(s_blk_buf + pos + 8u);
                int skip = ((d_namlen == 1u && nm[0] == '.') ||
                            (d_namlen == 2u && nm[0] == '.' && nm[1] == '.'));
                if (!skip) {
                    ffs_dirent_t *de = &ents[cnt++];
                    memset(de, 0, sizeof(*de));
                    de->ino = d_ino;
                    uint32_t cpy = (d_namlen >= sizeof(de->name)) ? (sizeof(de->name) - 1u) : d_namlen;
                    memcpy(de->name, nm, cpy);
                    de->name[cpy] = '\0';
                }
            }
            pos += d_reclen;
        }
    }

    // Populate size/is_dir in a second pass since load_inode reuses s_blk_buf
    for (uint32_t i = 0u; i < cnt; i++) {
        ffs_inode_t child;
        if (load_inode(fs, ents[i].ino, &child) == 0) {
            ents[i].is_dir = ((child.mode & FFS_IFMT) == FFS_IFDIR) ? 1u : 0u;
            ents[i].size   = child.size;
        }
    }

    if (out_cnt)
        *out_cnt = cnt;
    return 0;
}
