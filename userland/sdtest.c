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

int
main(void)
{
	static const char payload[] = "PANOBSD_M6_FFS_PERSIST_OK\n";
	static const char rw_check[] = "RW_ROOT_OK\n";
	struct diskpart dp;
	u_int32_t sz = 512u * 1024u;
	char rbuf[64];
	int fd, n;

	char *const fdisk_init_argv[] = {
		"fdisk", "-i", "/dev/rsd1", NULL
	};
	char *const newfs_argv[] = {
		"newfs", "-b", "4096", "-f", "4096", "/dev/rsd1a", NULL
	};
	char *const fsck_argv[] = {
		"fsck", "-p", "/dev/rsd1a", NULL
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

	fd = open("/tmp/m6_rw_root.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) {
		printf("FAIL: create /tmp/m6_rw_root.txt errno=%d\n", errno);
		return 1;
	}
	if (write(fd, rw_check, sizeof(rw_check) - 1) != (ssize_t)(sizeof(rw_check) - 1)) {
		printf("FAIL: write /tmp/m6_rw_root.txt errno=%d\n", errno);
		close(fd);
		return 1;
	}
	close(fd);
	fd = open("/tmp/m6_rw_root.txt", O_RDONLY);
	if (fd < 0) {
		printf("FAIL: reopen /tmp/m6_rw_root.txt errno=%d\n", errno);
		return 1;
	}
	memset(rbuf, 0, sizeof(rbuf));
	n = read(fd, rbuf, sizeof(rbuf) - 1);
	close(fd);
	(void)unlink("/tmp/m6_rw_root.txt");
	if (n != (int)(sizeof(rw_check) - 1) ||
	    memcmp(rbuf, rw_check, sizeof(rw_check) - 1) != 0) {
		printf("FAIL: rw root mismatch n=%d\n", n);
		return 1;
	}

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
	close(fd);

	if (run_cmd("/sbin/fdisk", fdisk_init_argv) < 0)
		goto cleanup;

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
	if (run_cmd("/sbin/fsck", fsck_argv) < 0)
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
