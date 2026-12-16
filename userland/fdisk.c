/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 */

#include <sys/types.h>
#include <sys/param.h>
#include <sys/ioctl.h>
#include <sys/disklabel.h>
#include <machine/sdio.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SECTSIZE 512u

static u_int32_t
rd32le(const u_int8_t *p)
{
	return (u_int32_t)p[0] | ((u_int32_t)p[1] << 8) |
	       ((u_int32_t)p[2] << 16) | ((u_int32_t)p[3] << 24);
}

static void
wr32le(u_int8_t *p, u_int32_t v)
{
	p[0] = (u_int8_t)(v & 0xFFu);
	p[1] = (u_int8_t)((v >> 8) & 0xFFu);
	p[2] = (u_int8_t)((v >> 16) & 0xFFu);
	p[3] = (u_int8_t)(v >> 24);
}

static const char *
ptype_name(u_int8_t t)
{
	switch (t) {
	case PTYPE_UNUSED:
		return "Unused";
	case PTYPE_BSDFFS:
		return "BSD/FFS";
	case PTYPE_SWAP:
		return "Swap";
	case 0xa5:
		return "FreeBSD";
	case 0xa6:
		return "OpenBSD";
	case 0xa9:
		return "NetBSD";
	case 0x82:
		return "LinuxSwap";
	case 0x83:
		return "Linux";
	case 0x06:
	case 0x0b:
	case 0x0c:
	case 0x0e:
		return "FAT";
	default:
		return "Other";
	}
}

static int
print_mbr(const char *devpath, int fd)
{
	struct diskpart dp;
	u_int8_t mbr[SECTSIZE];
	int i, sig_ok;

	if (ioctl(fd, DIOCGETPART, &dp) < 0) {
		perror("DIOCGETPART");
		return 1;
	}
	if (lseek(fd, (off_t)0, SEEK_SET) != 0 ||
	    read(fd, mbr, sizeof(mbr)) != (ssize_t)sizeof(mbr)) {
		perror("read MBR");
		return 1;
	}

	sig_ok = (mbr[510] == 0x55u && mbr[511] == 0xAAu);
	printf("%s: %u sectors (%u KB), MBR sig %s (0x%02x 0x%02x)\n",
	    devpath, (unsigned)dp.dp_size, (unsigned)(dp.dp_size / 2u),
	    sig_ok ? "valid" : "invalid", mbr[510], mbr[511]);
	printf("Part  Act  Type              Start       Sectors     Size(KB)\n");
	for (i = 0; i < MAXPARTITIONS; i++) {
		const u_int8_t *e = mbr + 446 + (i * 16);
		u_int8_t status = e[0];
		u_int8_t ptype = e[4];
		u_int32_t start = rd32le(e + 8);
		u_int32_t secs = rd32le(e + 12);

		printf("  %c    %c   0x%02x (%-9s)  %-10u  %-10u  %u\n",
		    'a' + i, (status & DP_ACTIVE) ? '*' : '-',
		    ptype, ptype_name(ptype),
		    (unsigned)start, (unsigned)secs, (unsigned)(secs / 2u));
	}
	return 0;
}

static void
usage(void)
{
	fprintf(stderr, "usage: fdisk [-l] [-r] [-i [-s swap_mb]] [device]\n");
	exit(1);
}

int
main(int argc, char **argv)
{
	const char *devpath = "/dev/rsd0";
	int do_init = 0, do_reprobe = 0, ch, fd, rc = 0;
	u_int32_t swap_mb = 0;

	while ((ch = getopt(argc, argv, "ilrs:")) != -1) {
		switch (ch) {
		case 'i':
			do_init = 1;
			break;
		case 'l':
			break;
		case 'r':
			do_reprobe = 1;
			break;
		case 's': {
			long v = strtol(optarg, NULL, 10);
			if (v < 0)
				usage();
			swap_mb = (u_int32_t)v;
			break;
		}
		default:
			usage();
		}
	}
	argc -= optind;
	argv += optind;
	if (argc > 1)
		usage();
	if (argc == 1)
		devpath = argv[0];

	fd = open(devpath, do_init ? O_RDWR : O_RDONLY);
	if (fd < 0) {
		fprintf(stderr, "fdisk: open %s: %s\n", devpath, strerror(errno));
		return 1;
	}

	if (do_init) {
		struct diskpart dp;
		u_int8_t mbr[SECTSIZE];
		u_int32_t total, start_lba, swap_secs;

		if (ioctl(fd, DIOCGETPART, &dp) < 0) {
			perror("DIOCGETPART");
			close(fd);
			return 1;
		}
		total = dp.dp_size;
		if (total < 64u) {
			fprintf(stderr, "fdisk: %s too small (%u sectors)\n",
			    devpath, (unsigned)total);
			close(fd);
			return 1;
		}

		start_lba = (total >= 16384u) ? 2048u : 1u;
		swap_secs = swap_mb * 2048u;
		if (swap_secs > 0u && start_lba + swap_secs + 64u > total) {
			fprintf(stderr, "fdisk: swap size %u MB exceeds capacity\n",
			    (unsigned)swap_mb);
			close(fd);
			return 1;
		}

		memset(mbr, 0, sizeof(mbr));
		mbr[446 + 0] = DP_ACTIVE;
		mbr[446 + 4] = PTYPE_BSDFFS;
		wr32le(mbr + 446 + 8, start_lba);
		wr32le(mbr + 446 + 12, total - start_lba - swap_secs);

		if (swap_secs > 0u) {
			mbr[446 + 16 + 0] = 0u;
			mbr[446 + 16 + 4] = PTYPE_SWAP;
			wr32le(mbr + 446 + 16 + 8, total - swap_secs);
			wr32le(mbr + 446 + 16 + 12, swap_secs);
		}

		mbr[510] = 0x55u;
		mbr[511] = 0xAAu;

		if (lseek(fd, (off_t)0, SEEK_SET) != 0 ||
		    write(fd, mbr, sizeof(mbr)) != (ssize_t)sizeof(mbr)) {
			perror("write MBR");
			close(fd);
			return 1;
		}
		if (ioctl(fd, SDIOC_REPROBE, 0) < 0) {
			perror("SDIOC_REPROBE");
			close(fd);
			return 1;
		}
	} else if (do_reprobe) {
		if (ioctl(fd, SDIOC_REPROBE, 0) < 0) {
			perror("SDIOC_REPROBE");
			close(fd);
			return 1;
		}
	}

	rc = print_mbr(devpath, fd);
	close(fd);
	return rc;
}
