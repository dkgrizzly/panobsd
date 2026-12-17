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
#include <sys/stat.h>

#ifdef FDISK_HOST_TEST
#define MAXPARTITIONS   4
#define DP_ACTIVE       0x80
#define PTYPE_UNUSED    0x00
#define PTYPE_BSDFFS    0xb7
#define PTYPE_SWAP      0xb8

struct diskpart {
	u_int8_t  dp_status;
	u_int8_t  dp_start_chs[3];
	u_int8_t  dp_type;
	u_int8_t  dp_end_chs[3];
	u_int32_t dp_offset;
	u_int32_t dp_size;
};
#else
#include <sys/ioctl.h>
#include <sys/disklabel.h>
#include <machine/sdio.h>
#endif

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define SECTSIZE       512u
#define MBR_PART_OFS   446u
#define ALIGN_SECTORS  2048u

struct mbr_part {
	u_int8_t  status;
	u_int8_t  type;
	u_int32_t start;
	u_int32_t size;
};

struct ptype_info {
	u_int8_t    id;
	const char *name;
};

static const struct ptype_info known_ptypes[] = {
	{ 0x00, "Unused" },
	{ 0x06, "FAT16" },
	{ 0x0b, "FAT32" },
	{ 0x0c, "FAT32 LBA" },
	{ 0x0e, "FAT16 LBA" },
	{ 0x82, "LinuxSwap" },
	{ 0x83, "Linux" },
	{ 0xa5, "FreeBSD" },
	{ 0xa6, "OpenBSD" },
	{ 0xa9, "NetBSD" },
	{ 0xb7, "BSD/FFS" },
	{ 0xb8, "BSD/Swap" },
};

static int
get_disk_part(int fd, struct diskpart *dp)
{
#ifdef FDISK_HOST_TEST
	struct stat sb;

	if (fstat(fd, &sb) < 0)
		return -1;
	memset(dp, 0, sizeof(*dp));
	dp->dp_offset = 0u;
	dp->dp_size = (u_int32_t)((unsigned long long)sb.st_size / SECTSIZE);
	return 0;
#else
	return ioctl(fd, DIOCGETPART, dp);
#endif
}

static int
reprobe_disk(int fd)
{
#ifdef FDISK_HOST_TEST
	(void)fd;
	return 0;
#else
	return ioctl(fd, SDIOC_REPROBE, 0);
#endif
}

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
	size_t i;

	for (i = 0; i < sizeof(known_ptypes) / sizeof(known_ptypes[0]); i++) {
		if (known_ptypes[i].id == t)
			return known_ptypes[i].name;
	}
	return "Other";
}

static void
format_size(u_int32_t sectors, char *buf, size_t len)
{
	unsigned long long s = (unsigned long long)sectors;
	unsigned long tenths;

	if (s == 0ULL) {
		snprintf(buf, len, "0 B");
	} else if (s < 2048ULL) {
		snprintf(buf, len, "%lu KB", (unsigned long)(s / 2ULL));
	} else if (s < 2097152ULL) {
		tenths = (unsigned long)((s * 10ULL + 1024ULL) / 2048ULL);
		snprintf(buf, len, "%lu.%lu MB", tenths / 10UL, tenths % 10UL);
	} else {
		tenths = (unsigned long)((s * 10ULL + 1048576ULL) / 2097152ULL);
		snprintf(buf, len, "%lu.%lu GB", tenths / 10UL, tenths % 10UL);
	}
}

static char *
trim_str(char *s)
{
	size_t n;

	while (*s && isspace((unsigned char)*s))
		s++;
	n = strlen(s);
	while (n > 0 && isspace((unsigned char)s[n - 1]))
		s[--n] = '\0';
	return s;
}

static int
prompt_line(const char *prompt, char *buf, size_t cap)
{
	printf("%s", prompt);
	fflush(stdout);
	if (fgets(buf, (int)cap, stdin) == NULL)
		return -1;
	return 0;
}

static void
mbr_decode(const u_int8_t *mbr, struct mbr_part parts[MAXPARTITIONS])
{
	int i;

	for (i = 0; i < MAXPARTITIONS; i++) {
		const u_int8_t *e = mbr + MBR_PART_OFS + (i * 16);
		parts[i].status = e[0];
		parts[i].type   = e[4];
		parts[i].start  = rd32le(e + 8);
		parts[i].size   = rd32le(e + 12);
	}
}

static void
mbr_encode(u_int8_t *mbr, const struct mbr_part parts[MAXPARTITIONS])
{
	int i;

	for (i = 0; i < MAXPARTITIONS; i++) {
		u_int8_t *e = mbr + MBR_PART_OFS + (i * 16);
		memset(e, 0, 16);
		if (parts[i].type != PTYPE_UNUSED && parts[i].size > 0u) {
			e[0] = (parts[i].status & DP_ACTIVE) ? DP_ACTIVE : 0u;
			e[4] = parts[i].type;
			wr32le(e + 8, parts[i].start);
			wr32le(e + 12, parts[i].size);
		}
	}
	mbr[510] = 0x55u;
	mbr[511] = 0xAAu;
}

static int
part_used(const struct mbr_part *p)
{
	return (p->type != PTYPE_UNUSED || p->size != 0u);
}

static u_int32_t
default_align(u_int32_t total)
{
	return (total >= 16384u) ? ALIGN_SECTORS : 1u;
}

static int
range_overlaps(const struct mbr_part *parts, u_int32_t start, u_int32_t size,
    int ignore_idx)
{
	unsigned long long s1 = (unsigned long long)start;
	unsigned long long e1 = s1 + (unsigned long long)size;
	int i;

	for (i = 0; i < MAXPARTITIONS; i++) {
		unsigned long long s2, e2;

		if (i == ignore_idx || !part_used(&parts[i]) || parts[i].size == 0u)
			continue;
		s2 = (unsigned long long)parts[i].start;
		e2 = s2 + (unsigned long long)parts[i].size;
		if (s1 < e2 && s2 < e1)
			return i;
	}
	return -1;
}

static u_int32_t
max_contig_from(const struct mbr_part *parts, u_int32_t total,
    u_int32_t start, int ignore_idx)
{
	u_int32_t limit = total;
	int i;

	if (start >= total)
		return 0u;

	for (i = 0; i < MAXPARTITIONS; i++) {
		if (i == ignore_idx || !part_used(&parts[i]) || parts[i].size == 0u)
			continue;
		if (parts[i].start <= start &&
		    (unsigned long long)parts[i].start + parts[i].size > start)
			return 0u;
		if (parts[i].start > start && parts[i].start < limit)
			limit = parts[i].start;
	}
	return (limit > start) ? (limit - start) : 0u;
}

static u_int32_t
find_default_start(const struct mbr_part *parts, u_int32_t total, int ignore_idx)
{
	u_int32_t align = default_align(total);
	u_int32_t cand = align;
	int changed = 1;
	int i;

	while (changed) {
		changed = 0;
		for (i = 0; i < MAXPARTITIONS; i++) {
			unsigned long long s, e;

			if (i == ignore_idx || !part_used(&parts[i]) ||
			    parts[i].size == 0u)
				continue;
			s = (unsigned long long)parts[i].start;
			e = s + (unsigned long long)parts[i].size;
			if ((unsigned long long)cand >= s &&
			    (unsigned long long)cand < e) {
				unsigned long long aligned;

				if (e >= (unsigned long long)total)
					return 0u;
				aligned = ((e + align - 1ULL) / align) * align;
				cand = (aligned < (unsigned long long)total) ?
				    (u_int32_t)aligned : (u_int32_t)e;
				changed = 1;
			}
		}
	}

	if (cand >= total)
		return 0u;
	return cand;
}

static int
validate_table(const struct mbr_part *parts, u_int32_t total, int verbose)
{
	int i, j, ok = 1;

	for (i = 0; i < MAXPARTITIONS; i++) {
		unsigned long long end;

		if (!part_used(&parts[i]))
			continue;
		if (parts[i].type == PTYPE_UNUSED) {
			if (verbose)
				printf("Slot %d(%c): type 0x00 with non-zero size\n",
				    i + 1, 'a' + i);
			ok = 0;
		}
		if (parts[i].size == 0u) {
			if (verbose)
				printf("Slot %d(%c): size must be > 0\n",
				    i + 1, 'a' + i);
			ok = 0;
			continue;
		}
		if (parts[i].start == 0u) {
			if (verbose)
				printf("Slot %d(%c): start sector 0 overlaps MBR\n",
				    i + 1, 'a' + i);
			ok = 0;
		}
		end = (unsigned long long)parts[i].start +
		    (unsigned long long)parts[i].size;
		if (end > (unsigned long long)total) {
			if (verbose)
				printf("Slot %d(%c): start(%u)+size(%u) exceeds disk (%u)\n",
				    i + 1, 'a' + i, (unsigned)parts[i].start,
				    (unsigned)parts[i].size, (unsigned)total);
			ok = 0;
		}
		for (j = i + 1; j < MAXPARTITIONS; j++) {
			unsigned long long s2, e2;

			if (!part_used(&parts[j]) || parts[j].size == 0u)
				continue;
			s2 = (unsigned long long)parts[j].start;
			e2 = s2 + (unsigned long long)parts[j].size;
			if ((unsigned long long)parts[i].start < e2 && s2 < end) {
				if (verbose)
					printf("Slot %d(%c) overlaps slot %d(%c)\n",
					    i + 1, 'a' + i, j + 1, 'a' + j);
				ok = 0;
			}
		}
	}
	return ok;
}

static void
print_table(const char *devpath, u_int32_t total, int sig_ok,
    const struct mbr_part *parts, int dirty)
{
	char tot_str[32];
	u_int32_t cur, min_s;
	int i, gaps = 0;

	format_size(total, tot_str, sizeof(tot_str));
	printf("%s: %u sectors (%s), MBR sig %s%s\n",
	    devpath, (unsigned)total, tot_str,
	    sig_ok ? "valid" : "invalid",
	    dirty ? " [modified]" : "");
	printf("Slot  Act  ID    Type       Start       End         Sectors     Size\n");
	for (i = 0; i < MAXPARTITIONS; i++) {
		char sz_str[24];
		u_int32_t end = 0u;

		if (parts[i].size > 0u)
			end = parts[i].start + parts[i].size - 1u;
		format_size(parts[i].size, sz_str, sizeof(sz_str));
		printf(" %d/%c   %c   0x%02x  %-9s  %-10u  %-10u  %-10u  %s\n",
		    i + 1, 'a' + i,
		    (parts[i].status & DP_ACTIVE) ? '*' : '-',
		    parts[i].type, ptype_name(parts[i].type),
		    (unsigned)parts[i].start, (unsigned)end,
		    (unsigned)parts[i].size, sz_str);
	}

	cur = default_align(total);
	if (cur >= total)
		cur = 1u;
	printf("Free gaps (>=64 sectors):");
	for (;;) {
		int next_idx = -1;
		u_int32_t next_start = total;

		for (i = 0; i < MAXPARTITIONS; i++) {
			unsigned long long pend;

			if (!part_used(&parts[i]) || parts[i].size == 0u)
				continue;
			pend = (unsigned long long)parts[i].start + parts[i].size;
			if (parts[i].start <= cur && pend > cur) {
				cur = (pend < total) ? (u_int32_t)pend : total;
				continue;
			}
			if (parts[i].start > cur && parts[i].start < next_start) {
				next_start = parts[i].start;
				next_idx = i;
			}
		}
		if (cur < next_start && (next_start - cur) >= 64u) {
			char g_str[24];
			format_size(next_start - cur, g_str, sizeof(g_str));
			printf("%s %u-%u (%s)", gaps ? "," : "",
			    (unsigned)cur, (unsigned)(next_start - 1u), g_str);
			gaps++;
		}
		if (next_idx < 0 || next_start >= total)
			break;
		min_s = parts[next_idx].start + parts[next_idx].size;
		if (min_s <= cur || min_s >= total)
			break;
		cur = min_s;
	}
	if (gaps == 0)
		printf(" none");
	printf("\n");
}

static void
list_ptypes(void)
{
	size_t i;

	printf("Partition IDs (enter hex byte or alias):\n");
	for (i = 0; i < sizeof(known_ptypes) / sizeof(known_ptypes[0]); i++) {
		printf("  0x%02x  %-10s%s",
		    known_ptypes[i].id, known_ptypes[i].name,
		    ((i % 3u) == 2u) ? "\n" : "   ");
	}
	if ((i % 3u) != 0u)
		printf("\n");
	printf("Aliases: ffs, swap, fat, fat16, fat32, linux, linuxswap, freebsd, openbsd, netbsd, unused\n");
}

static void
print_help(void)
{
	printf("Commands:\n"
	       "  p  Print partition table and free gaps\n"
	       "  n  Create a new partition\n"
	       "  e  Edit a partition slot\n"
	       "  t  Change a partition type ID\n"
	       "  d  Delete a partition\n"
	       "  a  Toggle active (*) flag\n"
	       "  l  List known partition type IDs\n"
	       "  o  Clear all partitions in memory\n"
	       "  w  Write MBR to disk and reprobe kernel table\n"
	       "  q  Quit without saving changes\n"
	       "  h  Show this help\n");
}

static int
parse_slot(const char *s)
{
	if (s[0] >= '1' && s[0] <= '4' && s[1] == '\0')
		return s[0] - '1';
	if (s[0] >= 'a' && s[0] <= 'd' && s[1] == '\0')
		return s[0] - 'a';
	if (s[0] >= 'A' && s[0] <= 'D' && s[1] == '\0')
		return s[0] - 'A';
	return -1;
}

static int
prompt_slot(const char *verb, int def_idx)
{
	char line[64];
	char prompt[80];
	char *tok;
	int slot;

	if (def_idx >= 0) {
		snprintf(prompt, sizeof(prompt), "%s slot (1-4 / a-d) [%d/%c]: ",
		    verb, def_idx + 1, 'a' + def_idx);
	} else {
		snprintf(prompt, sizeof(prompt), "%s slot (1-4 / a-d): ", verb);
	}
	if (prompt_line(prompt, line, sizeof(line)) < 0)
		return -1;
	tok = trim_str(line);
	if (*tok == '\0')
		return def_idx;
	slot = parse_slot(tok);
	if (slot < 0) {
		printf("Invalid slot '%s' (use 1-4 or a-d)\n", tok);
		return -1;
	}
	return slot;
}

static int
parse_dec_u64(const char *s, const char **endp, unsigned long long *out)
{
	unsigned long long v = 0ULL;
	const char *p = s;

	if (!isdigit((unsigned char)*p))
		return -1;
	while (isdigit((unsigned char)*p)) {
		unsigned d = (unsigned)(*p - '0');
		if (v > (0xFFFFFFFFFFFFFFFFULL - d) / 10ULL)
			return -1;
		v = v * 10ULL + d;
		p++;
	}
	if (endp)
		*endp = p;
	*out = v;
	return 0;
}

static int
parse_u32_decimal(const char *s, u_int32_t *out)
{
	const char *end = NULL;
	unsigned long long v;

	if (*s == '\0')
		return -1;
	if (parse_dec_u64(s, &end, &v) != 0 || *end != '\0' || v > 0xFFFFFFFFULL)
		return -1;
	*out = (u_int32_t)v;
	return 0;
}

static int
parse_ptype(const char *s, u_int8_t *out)
{
	char *end = NULL;
	unsigned long v;

	if (strcasecmp(s, "ffs") == 0 || strcasecmp(s, "bsd") == 0 ||
	    strcasecmp(s, "bsdffs") == 0 || strcasecmp(s, "panobsd") == 0 ||
	    strcasecmp(s, "litebsd") == 0) {
		*out = PTYPE_BSDFFS;
		return 0;
	}
	if (strcasecmp(s, "swap") == 0 || strcasecmp(s, "bsdswap") == 0) {
		*out = PTYPE_SWAP;
		return 0;
	}
	if (strcasecmp(s, "unused") == 0 || strcasecmp(s, "none") == 0 ||
	    strcasecmp(s, "empty") == 0) {
		*out = PTYPE_UNUSED;
		return 0;
	}
	if (strcasecmp(s, "fat") == 0 || strcasecmp(s, "fat32") == 0) {
		*out = 0x0c;
		return 0;
	}
	if (strcasecmp(s, "fat16") == 0) {
		*out = 0x0e;
		return 0;
	}
	if (strcasecmp(s, "linux") == 0) {
		*out = 0x83;
		return 0;
	}
	if (strcasecmp(s, "linuxswap") == 0) {
		*out = 0x82;
		return 0;
	}
	if (strcasecmp(s, "freebsd") == 0) {
		*out = 0xa5;
		return 0;
	}
	if (strcasecmp(s, "openbsd") == 0) {
		*out = 0xa6;
		return 0;
	}
	if (strcasecmp(s, "netbsd") == 0) {
		*out = 0xa9;
		return 0;
	}

	if (*s == '\0')
		return -1;
	errno = 0;
	v = strtoul(s, &end, 16);
	if (errno != 0 || end == s || *end != '\0' || v > 0xffUL)
		return -1;
	*out = (u_int8_t)v;
	return 0;
}

static int
parse_size_sectors(const char *s, u_int32_t max_secs, u_int32_t *out)
{
	const char *end = NULL;
	unsigned long long v, mult = 1ULL, res;

	if (*s == '+')
		s++;
	if (*s == '\0' || strcasecmp(s, "max") == 0 || strcmp(s, "*") == 0) {
		if (max_secs == 0u)
			return -1;
		*out = max_secs;
		return 0;
	}
	if (*s == '-')
		return -1;

	if (parse_dec_u64(s, &end, &v) != 0 || v == 0ULL)
		return -1;

	if (*end != '\0') {
		char u = (char)tolower((unsigned char)end[0]);
		if (end[1] != '\0' &&
		    !(tolower((unsigned char)end[1]) == 'b' && end[2] == '\0'))
			return -1;
		switch (u) {
		case 'g':
			mult = 2097152ULL;
			break;
		case 'm':
			mult = 2048ULL;
			break;
		case 'k':
			mult = 2ULL;
			break;
		case 's':
			mult = 1ULL;
			break;
		default:
			return -1;
		}
	}

	if (v > (unsigned long long)max_secs / mult)
		return -1;
	res = v * mult;
	if (res == 0ULL || res > (unsigned long long)max_secs)
		return -1;
	*out = (u_int32_t)res;
	return 0;
}

static int
prompt_ptype(u_int8_t def_type, u_int8_t *out)
{
	char line[64];
	char prompt[80];
	char *tok;

	for (;;) {
		snprintf(prompt, sizeof(prompt),
		    "Partition ID (hex or alias, 'l'=list) [0x%02x]: ", def_type);
		if (prompt_line(prompt, line, sizeof(line)) < 0)
			return -1;
		tok = trim_str(line);
		if (*tok == '\0') {
			*out = def_type;
			return 0;
		}
		if (strcasecmp(tok, "l") == 0 || strcasecmp(tok, "list") == 0) {
			list_ptypes();
			continue;
		}
		if (parse_ptype(tok, out) == 0)
			return 0;
		printf("Invalid partition ID '%s'\n", tok);
	}
}

static int
prompt_active(int def_active)
{
	char line[64];
	char prompt[48];
	char *tok;

	snprintf(prompt, sizeof(prompt), "Active/bootable? (y/n) [%c]: ",
	    def_active ? 'y' : 'n');
	if (prompt_line(prompt, line, sizeof(line)) < 0)
		return def_active;
	tok = trim_str(line);
	if (*tok == '\0')
		return def_active;
	return (tok[0] == 'y' || tok[0] == 'Y' || tok[0] == '1') ? 1 : 0;
}

static void
edit_slot_fields(struct mbr_part *parts, u_int32_t total, int slot, int is_new,
    int *dirty)
{
	char line[80], prompt[112], max_str[24];
	char *tok;
	u_int32_t def_start, start, max_secs, def_size, size;
	u_int8_t def_type, ptype;
	int i, has_active = 0, def_act, act;

	for (i = 0; i < MAXPARTITIONS; i++) {
		if (i != slot && (parts[i].status & DP_ACTIVE))
			has_active = 1;
	}

	if (is_new || !part_used(&parts[slot])) {
		def_start = find_default_start(parts, total, slot);
		if (def_start == 0u) {
			printf("No free space available for a new partition.\n");
			return;
		}
	} else {
		def_start = parts[slot].start;
	}

	snprintf(prompt, sizeof(prompt), "Start sector (1-%u) [%u]: ",
	    (unsigned)(total - 1u), (unsigned)def_start);
	if (prompt_line(prompt, line, sizeof(line)) < 0)
		return;
	tok = trim_str(line);
	if (*tok == '\0') {
		start = def_start;
	} else if (parse_u32_decimal(tok, &start) != 0 || start == 0u ||
	    start >= total) {
		printf("Invalid start sector '%s'\n", tok);
		return;
	}

	max_secs = max_contig_from(parts, total, start, slot);
	if (max_secs == 0u) {
		printf("Start sector %u falls inside an existing partition.\n",
		    (unsigned)start);
		return;
	}

	def_size = (!is_new && part_used(&parts[slot]) &&
	    parts[slot].size > 0u && parts[slot].size <= max_secs) ?
	    parts[slot].size : max_secs;
	format_size(max_secs, max_str, sizeof(max_str));
	snprintf(prompt, sizeof(prompt),
	    "Size (e.g. 512M, 2G, 1024K, sectors, 'max'=%s) [%u]: ",
	    max_str, (unsigned)def_size);
	if (prompt_line(prompt, line, sizeof(line)) < 0)
		return;
	tok = trim_str(line);
	if (*tok == '\0') {
		size = def_size;
	} else if (parse_size_sectors(tok, max_secs, &size) != 0) {
		printf("Invalid size '%s' (max contiguous: %u sectors / %s)\n",
		    tok, (unsigned)max_secs, max_str);
		return;
	}

	if (range_overlaps(parts, start, size, slot) >= 0) {
		printf("Range %u..%u overlaps another partition.\n",
		    (unsigned)start, (unsigned)(start + size - 1u));
		return;
	}

	if (!is_new && parts[slot].type != PTYPE_UNUSED)
		def_type = parts[slot].type;
	else if (slot == 1 && parts[0].type == PTYPE_BSDFFS)
		def_type = PTYPE_SWAP;
	else
		def_type = PTYPE_BSDFFS;

	if (prompt_ptype(def_type, &ptype) != 0)
		return;
	if (ptype == PTYPE_UNUSED) {
		memset(&parts[slot], 0, sizeof(parts[slot]));
		*dirty = 1;
		printf("Cleared slot %d(%c).\n", slot + 1, 'a' + slot);
		return;
	}

	def_act = (!is_new && part_used(&parts[slot])) ?
	    ((parts[slot].status & DP_ACTIVE) ? 1 : 0) :
	    (!has_active && ptype == PTYPE_BSDFFS);
	act = prompt_active(def_act);

	parts[slot].start  = start;
	parts[slot].size   = size;
	parts[slot].type   = ptype;
	parts[slot].status = act ? DP_ACTIVE : 0u;
	*dirty = 1;

	format_size(size, max_str, sizeof(max_str));
	printf("Slot %d(%c): type 0x%02x (%s), start %u, %u sectors (%s)%s\n",
	    slot + 1, 'a' + slot, ptype, ptype_name(ptype),
	    (unsigned)start, (unsigned)size, max_str,
	    act ? " [active]" : "");
}

static int
interactive_edit(const char *devpath, int fd, u_int32_t total)
{
	u_int8_t mbr[SECTSIZE];
	struct mbr_part parts[MAXPARTITIONS];
	char line[128];
	int sig_ok, dirty = 0;

	if (lseek(fd, (off_t)0, SEEK_SET) != 0 ||
	    read(fd, mbr, sizeof(mbr)) != (ssize_t)sizeof(mbr)) {
		perror("read MBR");
		return 1;
	}

	sig_ok = (mbr[510] == 0x55u && mbr[511] == 0xAAu);
	if (sig_ok) {
		mbr_decode(mbr, parts);
	} else {
		memset(mbr, 0, sizeof(mbr));
		memset(parts, 0, sizeof(parts));
		printf("Note: MBR signature invalid; starting with empty table in memory.\n");
	}

	print_table(devpath, total, sig_ok, parts, dirty);
	printf("Type 'h' for interactive help.\n");

	for (;;) {
		char *cmd;
		int slot, i;

		if (prompt_line("fdisk> ", line, sizeof(line)) < 0) {
			printf("\n");
			if (dirty)
				printf("Exiting without saving changes.\n");
			return 0;
		}
		cmd = trim_str(line);
		if (*cmd == '\0')
			continue;

		switch ((char)tolower((unsigned char)cmd[0])) {
		case 'p':
			print_table(devpath, total, sig_ok, parts, dirty);
			break;
		case 'n':
			slot = -1;
			for (i = 0; i < MAXPARTITIONS; i++) {
				if (!part_used(&parts[i])) {
					slot = i;
					break;
				}
			}
			if (slot < 0) {
				printf("All 4 MBR slots are in use (use 'd' or 'e').\n");
				break;
			}
			slot = prompt_slot("New partition", slot);
			if (slot < 0)
				break;
			if (part_used(&parts[slot])) {
				printf("Slot %d(%c) is already in use (use 'e' or 'd').\n",
				    slot + 1, 'a' + slot);
				break;
			}
			edit_slot_fields(parts, total, slot, 1, &dirty);
			break;
		case 'e':
			slot = prompt_slot("Edit", 0);
			if (slot < 0)
				break;
			edit_slot_fields(parts, total, slot, 0, &dirty);
			break;
		case 't': {
			u_int8_t ptype;

			slot = prompt_slot("Type", 0);
			if (slot < 0)
				break;
			if (!part_used(&parts[slot])) {
				printf("Slot %d(%c) is unused.\n", slot + 1, 'a' + slot);
				break;
			}
			if (prompt_ptype(parts[slot].type, &ptype) == 0) {
				if (ptype == PTYPE_UNUSED) {
					memset(&parts[slot], 0, sizeof(parts[slot]));
					printf("Cleared slot %d(%c).\n", slot + 1, 'a' + slot);
				} else {
					parts[slot].type = ptype;
					printf("Slot %d(%c) type set to 0x%02x (%s).\n",
					    slot + 1, 'a' + slot, ptype, ptype_name(ptype));
				}
				dirty = 1;
			}
			break;
		}
		case 'd':
			slot = prompt_slot("Delete", -1);
			if (slot < 0)
				break;
			memset(&parts[slot], 0, sizeof(parts[slot]));
			dirty = 1;
			printf("Deleted slot %d(%c).\n", slot + 1, 'a' + slot);
			break;
		case 'a':
			slot = prompt_slot("Toggle active", 0);
			if (slot < 0)
				break;
			if (!part_used(&parts[slot])) {
				printf("Slot %d(%c) is unused.\n", slot + 1, 'a' + slot);
				break;
			}
			parts[slot].status = (parts[slot].status & DP_ACTIVE) ? 0u : DP_ACTIVE;
			dirty = 1;
			printf("Slot %d(%c) active=%s.\n", slot + 1, 'a' + slot,
			    (parts[slot].status & DP_ACTIVE) ? "yes" : "no");
			break;
		case 'l':
			list_ptypes();
			break;
		case 'o':
			memset(parts, 0, sizeof(parts));
			dirty = 1;
			printf("Cleared all partitions in memory.\n");
			break;
		case 'w':
			if (!validate_table(parts, total, 1)) {
				printf("Partition table has errors; not written.\n");
				break;
			}
			mbr_encode(mbr, parts);
			if (lseek(fd, (off_t)0, SEEK_SET) != 0 ||
			    write(fd, mbr, sizeof(mbr)) != (ssize_t)sizeof(mbr)) {
				perror("write MBR");
				return 1;
			}
			if (reprobe_disk(fd) < 0) {
				perror("SDIOC_REPROBE");
				return 1;
			}
			printf("Wrote MBR partition table to %s.\n", devpath);
			print_table(devpath, total, 1, parts, 0);
			return 0;
		case 'q':
			if (dirty)
				printf("Exiting without saving changes.\n");
			return 0;
		case 'h':
		case '?':
			print_help();
			break;
		default:
			printf("Unknown command '%s' (type 'h' for help).\n", cmd);
			break;
		}
	}
}

static int
print_mbr(const char *devpath, int fd)
{
	struct diskpart dp;
	struct mbr_part parts[MAXPARTITIONS];
	u_int8_t mbr[SECTSIZE];
	int sig_ok;

	if (get_disk_part(fd, &dp) < 0) {
		perror("DIOCGETPART");
		return 1;
	}
	if (lseek(fd, (off_t)0, SEEK_SET) != 0 ||
	    read(fd, mbr, sizeof(mbr)) != (ssize_t)sizeof(mbr)) {
		perror("read MBR");
		return 1;
	}

	sig_ok = (mbr[510] == 0x55u && mbr[511] == 0xAAu);
	mbr_decode(mbr, parts);
	print_table(devpath, dp.dp_size, sig_ok, parts, 0);
	return 0;
}

static void
usage(void)
{
	fprintf(stderr, "usage: fdisk [-e] [-l] [-r] [-i [-s swap_mb]] [device]\n");
	exit(1);
}

int
main(int argc, char **argv)
{
	const char *devpath = "/dev/rsd0";
	char pathbuf[MAXPATHLEN];
	int do_init = 0, do_edit = 0, do_reprobe = 0;
	int ch, fd, rc = 0;
	u_int32_t swap_mb = 0;

	while ((ch = getopt(argc, argv, "eilrs:")) != -1) {
		switch (ch) {
		case 'e':
			do_edit = 1;
			break;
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
	if (do_edit && do_init)
		usage();

	argc -= optind;
	argv += optind;
	if (argc > 1)
		usage();
	if (argc == 1) {
		if (strchr(argv[0], '/') == NULL) {
			if (strncmp(argv[0], "rsd", 3) == 0)
				snprintf(pathbuf, sizeof(pathbuf), "/dev/%s", argv[0]);
			else
				snprintf(pathbuf, sizeof(pathbuf), "/dev/r%s", argv[0]);
			devpath = pathbuf;
		} else {
			devpath = argv[0];
		}
	}

	fd = open(devpath, (do_init || do_edit) ? O_RDWR : O_RDONLY);
	if (fd < 0) {
		fprintf(stderr, "fdisk: open %s: %s\n", devpath, strerror(errno));
		return 1;
	}

	if (do_init || do_edit) {
		struct diskpart dp;

		if (get_disk_part(fd, &dp) < 0) {
			perror("DIOCGETPART");
			close(fd);
			return 1;
		}
		if (dp.dp_offset != 0u) {
			fprintf(stderr, "fdisk: %s is a partition; use whole disk (e.g. /dev/rsd0)\n",
			    devpath);
			close(fd);
			return 1;
		}
		if (dp.dp_size < 64u) {
			fprintf(stderr, "fdisk: %s too small (%u sectors)\n",
			    devpath, (unsigned)dp.dp_size);
			close(fd);
			return 1;
		}

		if (do_edit) {
			rc = interactive_edit(devpath, fd, dp.dp_size);
			close(fd);
			return rc;
		}

		{
			u_int8_t mbr[SECTSIZE];
			u_int32_t total = dp.dp_size, start_lba, swap_secs;

			start_lba = default_align(total);
			swap_secs = swap_mb * 2048u;
			if (swap_secs > 0u && start_lba + swap_secs + 64u > total) {
				fprintf(stderr, "fdisk: swap size %u MB exceeds capacity\n",
				    (unsigned)swap_mb);
				close(fd);
				return 1;
			}

			memset(mbr, 0, sizeof(mbr));
			mbr[MBR_PART_OFS + 0] = DP_ACTIVE;
			mbr[MBR_PART_OFS + 4] = PTYPE_BSDFFS;
			wr32le(mbr + MBR_PART_OFS + 8, start_lba);
			wr32le(mbr + MBR_PART_OFS + 12, total - start_lba - swap_secs);

			if (swap_secs > 0u) {
				mbr[MBR_PART_OFS + 16 + 0] = 0u;
				mbr[MBR_PART_OFS + 16 + 4] = PTYPE_SWAP;
				wr32le(mbr + MBR_PART_OFS + 16 + 8, total - swap_secs);
				wr32le(mbr + MBR_PART_OFS + 16 + 12, swap_secs);
			}

			mbr[510] = 0x55u;
			mbr[511] = 0xAAu;

			if (lseek(fd, (off_t)0, SEEK_SET) != 0 ||
			    write(fd, mbr, sizeof(mbr)) != (ssize_t)sizeof(mbr)) {
				perror("write MBR");
				close(fd);
				return 1;
			}
			if (reprobe_disk(fd) < 0) {
				perror("SDIOC_REPROBE");
				close(fd);
				return 1;
			}
		}
	} else if (do_reprobe) {
		if (reprobe_disk(fd) < 0) {
			perror("SDIOC_REPROBE");
			close(fd);
			return 1;
		}
	}

	rc = print_mbr(devpath, fd);
	close(fd);
	return rc;
}
