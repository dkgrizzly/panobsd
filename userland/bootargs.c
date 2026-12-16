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
#include <sys/sysctl.h>
#include <machine/cpu.h>

#include <stdio.h>
#include <string.h>

int
main(void)
{
	int mib[2];
	char buf[256];
	size_t len;

	mib[0] = CTL_MACHDEP;
	mib[1] = CPU_BOOTARGS;
	len = sizeof(buf) - 1;
	memset(buf, 0, sizeof(buf));
	if (sysctl(mib, 2, buf, &len, NULL, 0) < 0)
		buf[0] = '\0';
	buf[sizeof(buf) - 1] = '\0';
	printf("%s\n", buf);
	return 0;
}
