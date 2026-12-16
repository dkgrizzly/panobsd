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
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <util.h>

int
main(int argc, char **argv)
{
    char path[64];
    const char *ttyname = (argc > 1 && argv[1] && argv[1][0]) ? argv[1] : "console";
    int fd;

    if (ttyname[0] == '/')
        snprintf(path, sizeof(path), "%s", ttyname);
    else
        snprintf(path, sizeof(path), "/dev/%s", ttyname);

    fd = open(path, O_RDWR, 0);
    if (fd < 0)
        fd = open("/dev/console", O_RDWR, 0);
    if (fd < 0)
        _exit(1);

    if (login_tty(fd) < 0) {
        (void)setsid();
        (void)dup2(fd, 0);
        (void)dup2(fd, 1);
        (void)dup2(fd, 2);
        if (fd > 2)
            (void)close(fd);
    }

    (void)setenv("PATH", "/sbin:/bin:/usr/sbin:/usr/bin", 1);
    (void)setenv("HOME", "/", 1);
    (void)setenv("TERM", "vt100", 1);
    (void)setenv("TERMCAP", "/etc/termcap", 1);
    (void)setenv("PS1", "# ", 1);

    execl("/bin/sh", "-sh", (char *)0);
    _exit(1);
}
