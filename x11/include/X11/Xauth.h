/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */
#ifndef _X11_XAUTH_H_
#define _X11_XAUTH_H_

#include <stdio.h>

#define FamilyInternet      0
#define FamilyDECnet        1
#define FamilyChaos         2
#define FamilyServerInterpreted 5
#define FamilyInternet6     6
#define FamilyLocal         256
#define FamilyWild          65535
#define FamilyNetname       254
#define FamilyKrb5Principal 253
#define FamilyLocalHost     252

typedef struct xauth {
	unsigned short family;
	unsigned short address_length;
	char          *address;
	unsigned short number_length;
	char          *number;
	unsigned short name_length;
	char          *name;
	unsigned short data_length;
	char          *data;
} Xauth;

char  *XauFileName(void);
Xauth *XauReadAuth(FILE *auth_file);
int    XauWriteAuth(FILE *auth_file, Xauth *auth);
void   XauDisposeAuth(Xauth *auth);

Xauth *XauGetAuthByAddr(
    unsigned short family,
    unsigned short address_length,
    const char    *address,
    unsigned short number_length,
    const char    *number,
    unsigned short name_length,
    const char    *name);

Xauth *XauGetBestAuthByAddr(
    unsigned short family,
    unsigned short address_length,
    const char    *address,
    unsigned short number_length,
    const char    *number,
    int            types_length,
    char         **types,
    const int     *type_lengths);

#endif /* _X11_XAUTH_H_ */
