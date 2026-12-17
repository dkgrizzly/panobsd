/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <X11/Xauth.h>
#include <X11/XdmWrap.h>

#define MAX_ENTRIES 128

static Xauth *g_entries[MAX_ENTRIES];
static int    g_nentries = 0;
static int    g_dirty = 0;
static int    g_quiet = 0;
static char   g_file[512];

static int hex_to_bytes(const char *hex, uint8_t *out, size_t max_out)
{
	size_t n = strlen(hex);
	size_t i;
	if ((n & 1u) != 0 || (n / 2u) > max_out)
		return -1;
	for (i = 0; i < n / 2u; i++) {
		unsigned int v = 0;
		if (sscanf(hex + i * 2u, "%2x", &v) != 1)
			return -1;
		out[i] = (uint8_t)v;
	}
	return (int)(n / 2u);
}

static int parse_display(const char *dpy, uint16_t *fam, uint8_t addr_buf[4],
    uint16_t *alen, char *host_buf, size_t hcap, char *num_buf, size_t ncap)
{
	const char *colon = strchr(dpy, ':');
	const char *dot;
	size_t hl, nl;

	if (!colon)
		return -1;
	hl = (size_t)(colon - dpy);
	colon++;
	dot = strchr(colon, '.');
	nl = dot ? (size_t)(dot - colon) : strlen(colon);
	if (nl == 0 || nl >= ncap)
		return -1;
	memcpy(num_buf, colon, nl);
	num_buf[nl] = '\0';

	if (hl == 0 || strncmp(dpy, "unix", hl) == 0 ||
	    strncmp(dpy, "localhost/unix", hl) == 0) {
		*fam = FamilyLocal;
		if (gethostname(host_buf, hcap) != 0)
			snprintf(host_buf, hcap, "localhost");
		host_buf[hcap - 1] = '\0';
		*alen = (uint16_t)strlen(host_buf);
		return 0;
	}
	if (hl >= hcap) hl = hcap - 1u;
	memcpy(host_buf, dpy, hl);
	host_buf[hl] = '\0';
	{
		struct in_addr ina;
		if (inet_aton(host_buf, &ina) != 0) {
			*fam = FamilyInternet;
			memcpy(addr_buf, &ina.s_addr, 4);
			*alen = 4;
			return 0;
		}
		{
			struct hostent *he = gethostbyname(host_buf);
			if (he && he->h_addr_list && he->h_addr_list[0]) {
				*fam = FamilyInternet;
				memcpy(addr_buf, he->h_addr_list[0], 4);
				*alen = 4;
				return 0;
			}
		}
	}
	*fam = FamilyLocal;
	*alen = (uint16_t)strlen(host_buf);
	return 0;
}

static void load_file(void)
{
	FILE *fp = fopen(g_file, "rb");
	Xauth *au;
	if (!fp)
		return;
	while (g_nentries < MAX_ENTRIES && (au = XauReadAuth(fp)) != NULL)
		g_entries[g_nentries++] = au;
	fclose(fp);
}

static int save_file(void)
{
	FILE *fp;
	int i;
	mode_t old;
	if (!g_dirty)
		return 0;
	old = umask(0077);
	fp = fopen(g_file, "wb");
	umask(old);
	if (!fp) {
		if (!g_quiet) perror(g_file);
		return -1;
	}
	for (i = 0; i < g_nentries; i++) {
		if (!XauWriteAuth(fp, g_entries[i])) {
			fclose(fp);
			return -1;
		}
	}
	fclose(fp);
	g_dirty = 0;
	return 0;
}

static int add_entry(uint16_t fam, const uint8_t *addr, uint16_t alen,
    const char *num, const char *proto, const uint8_t *data, uint16_t dlen)
{
	int i;
	Xauth *au = (Xauth *)calloc(1, sizeof(Xauth));
	if (!au) return -1;
	au->family = fam;
	au->address_length = alen;
	au->address = (char *)malloc(alen ? alen : 1u);
	if (alen > 0) memcpy(au->address, addr, alen);
	au->number_length = (unsigned short)strlen(num);
	au->number = strdup(num);
	au->name_length = (unsigned short)strlen(proto);
	au->name = strdup(proto);
	au->data_length = dlen;
	au->data = (char *)malloc(dlen ? dlen : 1u);
	if (dlen > 0) memcpy(au->data, data, dlen);

	for (i = 0; i < g_nentries; i++) {
		Xauth *e = g_entries[i];
		if (e->family == au->family &&
		    e->address_length == au->address_length &&
		    (au->address_length == 0 || memcmp(e->address, au->address, au->address_length) == 0) &&
		    e->number_length == au->number_length &&
		    (au->number_length == 0 || memcmp(e->number, au->number, au->number_length) == 0) &&
		    e->name_length == au->name_length &&
		    memcmp(e->name, au->name, au->name_length) == 0) {
			XauDisposeAuth(e);
			g_entries[i] = au;
			g_dirty = 1;
			return 0;
		}
	}
	if (g_nentries < MAX_ENTRIES) {
		g_entries[g_nentries++] = au;
		g_dirty = 1;
		return 0;
	}
	XauDisposeAuth(au);
	return -1;
}

static int cmd_list(const char *filter_dpy)
{
	int i;
	uint16_t ffam = FamilyWild, falen = 0;
	uint8_t faddr4[4];
	char fhost[128], fnum[16];
	int have_filter = 0;

	if (filter_dpy) {
		if (parse_display(filter_dpy, &ffam, faddr4, &falen, fhost, sizeof(fhost), fnum, sizeof(fnum)) != 0)
			return 1;
		have_filter = 1;
	}

	for (i = 0; i < g_nentries; i++) {
		const Xauth *e = g_entries[i];
		uint16_t j;
		if (have_filter) {
			const uint8_t *fa = (ffam == FamilyInternet) ? faddr4 : (const uint8_t *)fhost;
			if (e->family != ffam || e->address_length != falen ||
			    (falen > 0 && memcmp(e->address, fa, falen) != 0) ||
			    e->number_length != strlen(fnum) ||
			    memcmp(e->number, fnum, e->number_length) != 0)
				continue;
		}
		if (e->family == FamilyInternet && e->address_length == 4) {
			struct in_addr ina;
			memcpy(&ina.s_addr, e->address, 4);
			printf("%s:%.*s  %.*s  ", inet_ntoa(ina),
			    (int)e->number_length, e->number ? e->number : "",
			    (int)e->name_length, e->name ? e->name : "");
		} else {
			printf("%.*s/unix:%.*s  %.*s  ",
			    (int)e->address_length, e->address ? e->address : "",
			    (int)e->number_length, e->number ? e->number : "",
			    (int)e->name_length, e->name ? e->name : "");
		}
		for (j = 0; j < e->data_length; j++)
			printf("%02x", (unsigned char)e->data[j]);
		printf("\n");
	}
	return 0;
}

static int run_cmd(int argc, char **argv)
{
	if (argc == 0) return 0;
	if (strcmp(argv[0], "list") == 0) {
		return cmd_list(argc > 1 ? argv[1] : NULL);
	} else if (strcmp(argv[0], "info") == 0) {
		printf("Authority file: %s\nEntries: %d\n", g_file, g_nentries);
		return 0;
	} else if (strcmp(argv[0], "add") == 0 && argc >= 4) {
		uint16_t fam, alen;
		uint8_t addr4[4], key[64];
		char host[128], num[16];
		const char *proto = argv[2];
		int dlen;
		if (strcmp(proto, ".") == 0) proto = "MIT-MAGIC-COOKIE-1";
		if (parse_display(argv[1], &fam, addr4, &alen, host, sizeof(host), num, sizeof(num)) != 0) {
			fprintf(stderr, "xauth: bad display '%s'\n", argv[1]);
			return 1;
		}
		dlen = hex_to_bytes(argv[3], key, sizeof(key));
		if (dlen <= 0) {
			fprintf(stderr, "xauth: bad hex cookie '%s'\n", argv[3]);
			return 1;
		}
		return add_entry(fam, (fam == FamilyInternet) ? addr4 : (const uint8_t *)host,
		    alen, num, proto, key, (uint16_t)dlen) == 0 ? 0 : 1;
	} else if (strcmp(argv[0], "generate") == 0 && argc >= 2) {
		uint16_t fam, alen;
		uint8_t addr4[4], key[16];
		char host[128], num[16];
		const char *proto = (argc >= 3 && strcmp(argv[2], ".") != 0) ? argv[2] : "MIT-MAGIC-COOKIE-1";
		if (parse_display(argv[1], &fam, addr4, &alen, host, sizeof(host), num, sizeof(num)) != 0)
			return 1;
		xdm_random_bytes(key, 16);
		if (strcmp(proto, "XDM-AUTHORIZATION-1") == 0)
			key[8] = 0;
		return add_entry(fam, (fam == FamilyInternet) ? addr4 : (const uint8_t *)host,
		    alen, num, proto, key, 16) == 0 ? 0 : 1;
	} else if (strcmp(argv[0], "remove") == 0 && argc >= 2) {
		uint16_t fam, alen;
		uint8_t addr4[4];
		char host[128], num[16];
		int i;
		if (parse_display(argv[1], &fam, addr4, &alen, host, sizeof(host), num, sizeof(num)) != 0)
			return 1;
		for (i = g_nentries - 1; i >= 0; i--) {
			Xauth *e = g_entries[i];
			const uint8_t *fa = (fam == FamilyInternet) ? addr4 : (const uint8_t *)host;
			if (e->family == fam && e->address_length == alen &&
			    (alen == 0 || memcmp(e->address, fa, alen) == 0) &&
			    e->number_length == strlen(num) &&
			    memcmp(e->number, num, e->number_length) == 0) {
				XauDisposeAuth(e);
				g_entries[i] = g_entries[--g_nentries];
				g_dirty = 1;
			}
		}
		return 0;
	}
	fprintf(stderr, "usage: xauth [-f file] [add|generate|list|remove|info] ...\n");
	return 1;
}

int main(int argc, char **argv)
{
	int i = 1, rc = 0;
	snprintf(g_file, sizeof(g_file), "%s", XauFileName());
	while (i < argc && argv[i][0] == '-') {
		if (strcmp(argv[i], "-f") == 0 && i + 1 < argc)
			snprintf(g_file, sizeof(g_file), "%s", argv[++i]);
		else if (strcmp(argv[i], "-q") == 0)
			g_quiet = 1;
		else if (strcmp(argv[i], "-b") == 0 || strcmp(argv[i], "-i") == 0 || strcmp(argv[i], "-n") == 0)
			;
		else
			break;
		i++;
	}
	load_file();
	if (i < argc) {
		rc = run_cmd(argc - i, argv + i);
	} else {
		rc = cmd_list(NULL);
	}
	if (save_file() != 0)
		rc = 1;
	for (i = 0; i < g_nentries; i++)
		XauDisposeAuth(g_entries[i]);
	return rc;
}
