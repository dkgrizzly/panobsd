// SPDX-License-Identifier: GPL-3.0-or-later
// Minimal No-FUSE Stub for Host ufstool FFS Image Generation

int
ufs_mount(void *disk, char *dirname)
{
    (void)disk;
    (void)dirname;
    return 1;
}
