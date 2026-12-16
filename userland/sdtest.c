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
#include <sys/wait.h>
#include <machine/sdio.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int
run_cmd(const char *path, char *const argv[])
{
	pid_t pid = fork();
	int st = 0;

	if (pid < 0) {
		printf("FAIL: fork %s errno=%d\n", path, errno);
		return -1;
	}
	if (pid == 0) {
		execv(path, argv);
		_exit(127);
	}
	if (waitpid(pid, &st, 0) < 0 || !WIFEXITED(st) || WEXITSTATUS(st) != 0) {
		printf("FAIL: %s status=0x%x\n", path, st);
		return -1;
	}
	return 0;
}

static void
wr32le(u_int8_t *p, u_int32_t v)
{
	p[0] = (u_int8_t)(v & 0xFFu);
	p[1] = (u_int8_t)((v >> 8) & 0xFFu);
	p[2] = (u_int8_t)((v >> 16) & 0xFFu);
	p[3] = (u_int8_t)(v >> 24);
}

int
main(void)
{
	static const char payload[] = "PANOBSD_M6_FFS_PERSIST_OK\n";
	u_int8_t mbr[512];
	struct diskpart dp;
	u_int32_t sz = 512u * 1024u;
	char rbuf[64];
	int fd, n;

	char *const newfs_argv[] = {
		"newfs", "-b", "4096", "-f", "4096", "/dev/rsd1a", NULL
	};
	char *const fsck_argv[] = {
		"fsck_ffs", "-p", "/dev/rsd1a", NULL
	};
	char *const mount_argv[] = {
		"mount", "/dev/sd1a", "/mnt", NULL
	};
	char *const umount_argv[] = {
		"umount", "/mnt", NULL
	};
	char *const df_argv[] = {
		"df", "/mnt", NULL
	};

	fd = open("/dev/rsd1", O_RDWR);
	if (fd < 0) {
		printf("FAIL: open /dev/rsd1 errno=%d\n", errno);
		return 1;
	}
	if (ioctl(fd, SDIOC_MOCK_ATTACH, &sz) < 0) {
		printf("FAIL: SDIOC_MOCK_ATTACH errno=%d\n", errno);
		close(fd);
		return 1;
	}

	memset(mbr, 0, sizeof(mbr));
	mbr[446 + 0] = DP_ACTIVE;
	mbr[446 + 4] = PTYPE_BSDFFS;
	wr32le(mbr + 446 + 8, 1u);
	wr32le(mbr + 446 + 12, 1023u);
	mbr[510] = 0x55u;
	mbr[511] = 0xAAu;

	if (lseek(fd, (off_t)0, SEEK_SET) != 0 ||
	    write(fd, mbr, sizeof(mbr)) != (ssize_t)sizeof(mbr)) {
		printf("FAIL: write MBR errno=%d\n", errno);
		(void)ioctl(fd, SDIOC_MOCK_DETACH, 0);
		close(fd);
		return 1;
	}
	if (ioctl(fd, SDIOC_REPROBE, 0) < 0) {
		printf("FAIL: SDIOC_REPROBE errno=%d\n", errno);
		(void)ioctl(fd, SDIOC_MOCK_DETACH, 0);
		close(fd);
		return 1;
	}
	close(fd);

	fd = open("/dev/rsd1a", O_RDONLY);
	if (fd < 0) {
		printf("FAIL: open /dev/rsd1a errno=%d\n", errno);
		goto cleanup;
	}
	if (ioctl(fd, DIOCGETPART, &dp) < 0) {
		printf("FAIL: DIOCGETPART errno=%d\n", errno);
		close(fd);
		goto cleanup;
	}
	close(fd);
	if (dp.dp_offset != 1u || dp.dp_size != 1023u ||
	    dp.dp_type != PTYPE_BSDFFS) {
		printf("FAIL: part off=%u size=%u type=0x%x\n",
		    dp.dp_offset, dp.dp_size, dp.dp_type);
		goto cleanup;
	}

	if (run_cmd("/sbin/newfs", newfs_argv) < 0)
		goto cleanup;
	if (run_cmd("/sbin/fsck_ffs", fsck_argv) < 0)
		goto cleanup;
	if (run_cmd("/sbin/mount", mount_argv) < 0)
		goto cleanup;

	fd = open("/mnt/m6_persist.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) {
		printf("FAIL: create /mnt/m6_persist.txt errno=%d\n", errno);
		(void)run_cmd("/sbin/umount", umount_argv);
		goto cleanup;
	}
	if (write(fd, payload, sizeof(payload) - 1) != (ssize_t)(sizeof(payload) - 1) ||
	    fsync(fd) < 0) {
		printf("FAIL: write /mnt/m6_persist.txt errno=%d\n", errno);
		close(fd);
		(void)run_cmd("/sbin/umount", umount_argv);
		goto cleanup;
	}
	close(fd);
	sync();

	if (run_cmd("/sbin/umount", umount_argv) < 0)
		goto cleanup;
	if (run_cmd("/sbin/mount", mount_argv) < 0)
		goto cleanup;

	fd = open("/mnt/m6_persist.txt", O_RDONLY);
	if (fd < 0) {
		printf("FAIL: reopen /mnt/m6_persist.txt errno=%d\n", errno);
		(void)run_cmd("/sbin/umount", umount_argv);
		goto cleanup;
	}
	memset(rbuf, 0, sizeof(rbuf));
	n = read(fd, rbuf, sizeof(rbuf) - 1);
	close(fd);
	if (n != (int)(sizeof(payload) - 1) ||
	    memcmp(rbuf, payload, sizeof(payload) - 1) != 0) {
		printf("FAIL: persist mismatch n=%d\n", n);
		(void)run_cmd("/sbin/umount", umount_argv);
		goto cleanup;
	}

	if (run_cmd("/bin/df", df_argv) < 0) {
		(void)run_cmd("/sbin/umount", umount_argv);
		goto cleanup;
	}
	if (run_cmd("/sbin/umount", umount_argv) < 0)
		goto cleanup;

	fd = open("/dev/rsd1", O_RDWR);
	if (fd >= 0) {
		(void)ioctl(fd, SDIOC_MOCK_DETACH, 0);
		close(fd);
	}

	printf("M6_SD_FFS_PASS\n");
	return 0;

cleanup:
	fd = open("/dev/rsd1", O_RDWR);
	if (fd >= 0) {
		(void)ioctl(fd, SDIOC_MOCK_DETACH, 0);
		close(fd);
	}
	return 1;
}
