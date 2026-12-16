/*
 * Root and swap configuration for PANOG2B ramdisk boot
 */
#include <sys/param.h>
#include <sys/conf.h>

dev_t   rootdev = makedev(0, 0);    /* md0a */
dev_t   dumpdev = NODEV;
int     nswap = 0;

struct swdevt swdevt[] = {
    { makedev(0, 1), 0, 0 },    /* md0b (0 blocks: no swap) */
    { NODEV, 0, 0 },
};

extern int ffs_mountroot __P((void));
extern int (*mountroot) __P((void));

void
setconf(void)
{
    mountroot = ffs_mountroot;
}
