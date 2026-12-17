/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <X11/Xauth.h>

static int read_u16_be(FILE *fp, unsigned short *out)
{
	unsigned char b[2];
	if (fread(b, 1, 2, fp) != 2)
		return 0;
	*out = (unsigned short)(((unsigned short)b[0] << 8) | b[1]);
	return 1;
}

static int read_counted_str(FILE *fp, unsigned short *len_out, char **buf_out)
{
	unsigned short len = 0;
	char *p;
	if (!read_u16_be(fp, &len))
		return 0;
	p = (char *)malloc((size_t)len + 1u);
	if (!p)
		return 0;
	if (len > 0 && fread(p, 1, len, fp) != len) {
		free(p);
		return 0;
	}
	p[len] = '\0';
	*len_out = len;
	*buf_out = p;
	return 1;
}

static int write_u16_be(FILE *fp, unsigned short val)
{
	unsigned char b[2];
	b[0] = (unsigned char)((val >> 8) & 0xffu);
	b[1] = (unsigned char)(val & 0xffu);
	return fwrite(b, 1, 2, fp) == 2;
}

static int write_counted_str(FILE *fp, unsigned short len, const char *buf)
{
	if (!write_u16_be(fp, len))
		return 0;
	if (len > 0 && (!buf || fwrite(buf, 1, len, fp) != len))
		return 0;
	return 1;
}

char *XauFileName(void)
{
	static char path_buf[512];
	const char *env = getenv("XAUTHORITY");
	const char *home;

	if (env && *env) {
		snprintf(path_buf, sizeof(path_buf), "%s", env);
		return path_buf;
	}
	home = getenv("HOME");
	if (home && *home) {
		if (strcmp(home, "/") == 0)
			snprintf(path_buf, sizeof(path_buf), "/.Xauthority");
		else
			snprintf(path_buf, sizeof(path_buf), "%s/.Xauthority", home);
		return path_buf;
	}
	snprintf(path_buf, sizeof(path_buf), "/.Xauthority");
	return path_buf;
}

Xauth *XauReadAuth(FILE *auth_file)
{
	Xauth *a;
	if (!auth_file)
		return NULL;
	a = (Xauth *)calloc(1, sizeof(Xauth));
	if (!a)
		return NULL;
	if (!read_u16_be(auth_file, &a->family) ||
	    !read_counted_str(auth_file, &a->address_length, &a->address) ||
	    !read_counted_str(auth_file, &a->number_length, &a->number) ||
	    !read_counted_str(auth_file, &a->name_length, &a->name) ||
	    !read_counted_str(auth_file, &a->data_length, &a->data)) {
		XauDisposeAuth(a);
		return NULL;
	}
	return a;
}

int XauWriteAuth(FILE *auth_file, Xauth *auth)
{
	if (!auth_file || !auth)
		return 0;
	if (!write_u16_be(auth_file, auth->family)) return 0;
	if (!write_counted_str(auth_file, auth->address_length, auth->address)) return 0;
	if (!write_counted_str(auth_file, auth->number_length, auth->number)) return 0;
	if (!write_counted_str(auth_file, auth->name_length, auth->name)) return 0;
	if (!write_counted_str(auth_file, auth->data_length, auth->data)) return 0;
	return 1;
}

void XauDisposeAuth(Xauth *auth)
{
	if (!auth)
		return;
	free(auth->address);
	free(auth->number);
	free(auth->name);
	free(auth->data);
	free(auth);
}

static int mem_eq(const char *a, unsigned short al, const char *b, unsigned short bl)
{
	if (al != bl)
		return 0;
	if (al == 0)
		return 1;
	return memcmp(a, b, al) == 0;
}

static int auth_matches_addr(const Xauth *entry,
    unsigned short family,
    unsigned short address_length, const char *address,
    unsigned short number_length, const char *number)
{
	if (entry->family != FamilyWild && family != FamilyWild) {
		if (entry->family != family)
			return 0;
		if (entry->address_length != 0 && address_length != 0 &&
		    !mem_eq(entry->address, entry->address_length, address, address_length))
			return 0;
	}
	if (entry->number_length != 0 && number_length != 0 &&
	    !mem_eq(entry->number, entry->number_length, number, number_length))
		return 0;
	return 1;
}

Xauth *XauGetBestAuthByAddr(
    unsigned short family,
    unsigned short address_length, const char *address,
    unsigned short number_length, const char *number,
    int types_length, char **types, const int *type_lengths)
{
	const char *fname = XauFileName();
	FILE *fp;
	Xauth *entry;
	Xauth *best = NULL;
	int best_prio = 0x7fffffff;

	if (!fname || !*fname)
		return NULL;
	fp = fopen(fname, "rb");
	if (!fp)
		return NULL;

	while ((entry = XauReadAuth(fp)) != NULL) {
		int matched_prio = -1;
		if (!auth_matches_addr(entry, family, address_length, address,
		    number_length, number)) {
			XauDisposeAuth(entry);
			continue;
		}
		if (types_length <= 0 || !types) {
			matched_prio = 0;
		} else {
			int i;
			for (i = 0; i < types_length; i++) {
				int tl = type_lengths ? type_lengths[i] : (int)strlen(types[i]);
				if ((int)entry->name_length == tl &&
				    memcmp(entry->name, types[i], (size_t)tl) == 0) {
					matched_prio = i;
					break;
				}
			}
		}
		if (matched_prio >= 0 && matched_prio < best_prio) {
			XauDisposeAuth(best);
			best = entry;
			best_prio = matched_prio;
			if (best_prio == 0)
				break;
		} else {
			XauDisposeAuth(entry);
		}
	}
	fclose(fp);
	return best;
}

Xauth *XauGetAuthByAddr(
    unsigned short family,
    unsigned short address_length, const char *address,
    unsigned short number_length, const char *number,
    unsigned short name_length, const char *name)
{
	char *t = (char *)name;
	int tl = (int)name_length;
	if (name && name_length > 0)
		return XauGetBestAuthByAddr(family, address_length, address,
		    number_length, number, 1, &t, &tl);
	return XauGetBestAuthByAddr(family, address_length, address,
	    number_length, number, 0, NULL, NULL);
}
