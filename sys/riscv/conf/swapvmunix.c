/*
 * Root and swap configuration for PANOG2B ramdisk / USB mass storage boot
 */
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/conf.h>
#include <machine/bootinfo.h>

dev_t   rootdev = makedev(0, 0);    /* md0a */
dev_t   dumpdev = NODEV;
int     nswap = 0;
char    root_devname[32] = "/dev/md0a";

struct swdevt swdevt[] = {
    { makedev(0, 1), 0, 0 },    /* md0b or sd0 swap */
    { NODEV, 0, 0 },
};

extern int ffs_mountroot __P((void));
extern int (*mountroot) __P((void));
extern int sd_unit_present __P((int));
extern int sd_find_swap_part __P((int));

static int
str_starts_with(const char *s, const char *prefix)
{
    while (*prefix != '\0') {
        if (*s++ != *prefix++)
            return 0;
    }
    return 1;
}

static const char *
find_bootarg_val(const char *args, const char *key)
{
    int klen = 0;
    const char *p = args;

    while (key[klen] != '\0')
        klen++;
    while (*p != '\0') {
        while (*p == ' ' || *p == '\t')
            p++;
        if (str_starts_with(p, key))
            return p + klen;
        while (*p != '\0' && *p != ' ' && *p != '\t')
            p++;
    }
    return NULL;
}

void
setconf(void)
{
    mountroot = ffs_mountroot;

    if (bootinfo_valid && bootinfo.bootargs[0] != '\0') {
        const char *r = find_bootarg_val(bootinfo.bootargs, "root=");
        if (r && str_starts_with(r, "sd0")) {
            int part = 1;
            char pc = r[3];
            if (pc >= 'a' && pc <= 'd')
                part = (pc - 'a') + 1;
            else if (pc == '\0' || pc == ' ' || pc == '\t')
                part = 0;
            if (sd_unit_present(0)) {
                rootdev = makedev(2, part);
                if (part > 0) {
                    sprintf(root_devname, "/dev/sd0%c", 'a' + part - 1);
                    printf("root on sd0%c\n", 'a' + part - 1);
                } else {
                    sprintf(root_devname, "/dev/sd0");
                    printf("root on sd0\n");
                }
            } else {
                printf("root=sd0 requested but not present, falling back to md0a\n");
            }
        }
    }

    if (sd_unit_present(0)) {
        int swp = sd_find_swap_part(0);
        if (swp > 0)
            swdevt[0].sw_dev = makedev(2, swp);
    }
}
