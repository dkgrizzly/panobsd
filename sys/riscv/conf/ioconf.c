/*
 * PanoBSD PANOG2B pseudo-device initialization table
 */
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/device.h>

extern void ptyattach __P((int));

struct pdevinit pdevinit[] = {
    { ptyattach, 4 },
    { NULL, 0 }
};
