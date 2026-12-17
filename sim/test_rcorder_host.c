// SPDX-License-Identifier: GPL-3.0-or-later

#define _POSIX_C_SOURCE 200809L

#include <assert.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern int rcorder_run(int argc, char *argv[], FILE *out, FILE *errf);

static void
write_script(const char *dir, const char *name, const char *body, char *out_path, size_t cap)
{
	FILE *fp;

	snprintf(out_path, cap, "%s/%s", dir, name);
	fp = fopen(out_path, "w");
	assert(fp != NULL);
	fputs(body, fp);
	fclose(fp);
}

static void
read_file_str(FILE *fp, char *buf, size_t cap)
{
	size_t n;

	fflush(fp);
	rewind(fp);
	n = fread(buf, 1, cap - 1, fp);
	buf[n] = '\0';
}

static int
line_pos(const char *hay, const char *sub)
{
	const char *p = strstr(hay, sub);

	if (p == NULL)
		return -1;
	return (int)(p - hay);
}

static void
test_synthetic_cases(void)
{
	char tmpl[] = "/tmp/panobsd_rcorder_XXXXXX";
	char *dir = mkdtemp(tmpl);
	char a[256], b[256], c[256], d[256], e[256];
	char c1[256], c2[256], m[256];
	char outbuf[4096], errbuf[4096];
	FILE *outf, *errf;

	assert(dir != NULL);

	write_script(dir, "a.sh",
	    "#!/bin/sh\n# PROVIDE: alpha\n# KEYWORD: nostart\necho a\n", a, sizeof(a));
	write_script(dir, "b.sh",
	    "#!/bin/sh\n# PROVIDE: beta\n# REQUIRE: alpha\n# KEYWORD: shutdown\necho b\n", b, sizeof(b));
	write_script(dir, "c.sh",
	    "#!/bin/sh\n# PROVIDE: gamma\n# REQUIRE: beta\n# KEYWORD: shutdown\necho c\n", c, sizeof(c));
	write_script(dir, "d.sh",
	    "#!/bin/sh\n# PROVIDE: delta\n# BEFORE: alpha\necho d\n", d, sizeof(d));
	write_script(dir, "e.sh",
	    "#!/bin/sh\n# PROVIDE: beta\n# REQUIRE: delta\necho e\n", e, sizeof(e));

	/* 1. Boot filter (-s nostart) + BEFORE + multi-provider PROVIDE. */
	outf = tmpfile();
	errf = tmpfile();
	assert(outf != NULL && errf != NULL);
	{
		char *argv[] = { "rcorder", "-s", "nostart", c, b, a, d, e, NULL };
		int rc = rcorder_run(8, argv, outf, errf);
		assert(rc == 0);
	}
	read_file_str(outf, outbuf, sizeof(outbuf));
	read_file_str(errf, errbuf, sizeof(errbuf));
	fclose(outf);
	fclose(errf);
	assert(errbuf[0] == '\0');
	assert(line_pos(outbuf, "/a.sh\n") < 0);
	assert(line_pos(outbuf, "/d.sh\n") >= 0);
	assert(line_pos(outbuf, "/b.sh\n") >= 0);
	assert(line_pos(outbuf, "/e.sh\n") >= 0);
	assert(line_pos(outbuf, "/c.sh\n") >= 0);
	assert(line_pos(outbuf, "/d.sh\n") < line_pos(outbuf, "/e.sh\n"));
	assert(line_pos(outbuf, "/b.sh\n") < line_pos(outbuf, "/c.sh\n"));
	assert(line_pos(outbuf, "/e.sh\n") < line_pos(outbuf, "/c.sh\n"));

	/* 2. Shutdown filter (-k shutdown). */
	outf = tmpfile();
	errf = tmpfile();
	assert(outf != NULL && errf != NULL);
	{
		char *argv[] = { "rcorder", "-k", "shutdown", c, b, a, d, e, NULL };
		int rc = rcorder_run(8, argv, outf, errf);
		assert(rc == 0);
	}
	read_file_str(outf, outbuf, sizeof(outbuf));
	read_file_str(errf, errbuf, sizeof(errbuf));
	fclose(outf);
	fclose(errf);
	assert(errbuf[0] == '\0');
	assert(line_pos(outbuf, "/a.sh\n") < 0);
	assert(line_pos(outbuf, "/d.sh\n") < 0);
	assert(line_pos(outbuf, "/e.sh\n") < 0);
	assert(line_pos(outbuf, "/b.sh\n") >= 0);
	assert(line_pos(outbuf, "/c.sh\n") >= 0);
	assert(line_pos(outbuf, "/b.sh\n") < line_pos(outbuf, "/c.sh\n"));

	/* 3. Cycle & missing provider handling (warns without aborting). */
	write_script(dir, "cyc1.sh",
	    "#!/bin/sh\n# PROVIDE: cyc1\n# REQUIRE: cyc2\n", c1, sizeof(c1));
	write_script(dir, "cyc2.sh",
	    "#!/bin/sh\n# PROVIDE: cyc2\n# REQUIRE: cyc1 nonexistent\n", c2, sizeof(c2));
	write_script(dir, "miss.sh",
	    "#!/bin/sh\n# PROVIDE: leaf\n# REQUIRE: cyc2\n", m, sizeof(m));

	outf = tmpfile();
	errf = tmpfile();
	assert(outf != NULL && errf != NULL);
	{
		char *argv[] = { "rcorder", c1, c2, m, NULL };
		int rc = rcorder_run(4, argv, outf, errf);
		assert(rc == 0);
	}
	read_file_str(outf, outbuf, sizeof(outbuf));
	read_file_str(errf, errbuf, sizeof(errbuf));
	fclose(outf);
	fclose(errf);
	assert(strstr(errbuf, "Circular dependency") != NULL);
	assert(strstr(errbuf, "has no providers") != NULL);
	assert(line_pos(outbuf, "/cyc1.sh\n") >= 0);
	assert(line_pos(outbuf, "/cyc2.sh\n") >= 0);
	assert(line_pos(outbuf, "/miss.sh\n") >= 0);

	unlink(a);
	unlink(b);
	unlink(c);
	unlink(d);
	unlink(e);
	unlink(c1);
	unlink(c2);
	unlink(m);
	rmdir(dir);
}

static void
test_real_rc_d(void)
{
	glob_t g;
	char **argv;
	int argc;
	size_t i;
	char outbuf[8192], errbuf[4096];
	FILE *outf, *errf;

	assert(glob("userland/etc/rc.d/*.sh", 0, NULL, &g) == 0);
	assert(g.gl_pathc >= 16);

	argv = (char **)calloc(g.gl_pathc + 4, sizeof(char *));
	assert(argv != NULL);

	/* Boot order (-s nostart). */
	argc = 0;
	argv[argc++] = "rcorder";
	argv[argc++] = "-s";
	argv[argc++] = "nostart";
	for (i = 0; i < g.gl_pathc; i++)
		argv[argc++] = g.gl_pathv[i];

	outf = tmpfile();
	errf = tmpfile();
	assert(outf != NULL && errf != NULL);
	assert(rcorder_run(argc, argv, outf, errf) == 0);
	read_file_str(outf, outbuf, sizeof(outbuf));
	read_file_str(errf, errbuf, sizeof(errbuf));
	fclose(outf);
	fclose(errf);
	if (errbuf[0] != '\0') {
		fprintf(stderr, "rcorder boot errors:\n%s\n", errbuf);
		abort();
	}

	assert(line_pos(outbuf, "/fsck.sh") < line_pos(outbuf, "/root.sh"));
	assert(line_pos(outbuf, "/root.sh") < line_pos(outbuf, "/swap1.sh"));
	assert(line_pos(outbuf, "/root.sh") < line_pos(outbuf, "/mountcritlocal.sh"));
	assert(line_pos(outbuf, "/mountcritlocal.sh") < line_pos(outbuf, "/mountall.sh"));
	assert(line_pos(outbuf, "/swap1.sh") < line_pos(outbuf, "/mountall.sh"));
	assert(line_pos(outbuf, "/mountcritlocal.sh") < line_pos(outbuf, "/sysdb.sh"));
	assert(line_pos(outbuf, "/mountcritlocal.sh") < line_pos(outbuf, "/network.sh"));
	assert(line_pos(outbuf, "/mountcritlocal.sh") < line_pos(outbuf, "/mixer.sh"));
	assert(line_pos(outbuf, "/network.sh") < line_pos(outbuf, "/dhclient.sh"));
	assert(line_pos(outbuf, "/dhclient.sh") < line_pos(outbuf, "/telnetd.sh"));
	assert(line_pos(outbuf, "/mountcritlocal.sh") < line_pos(outbuf, "/syslogd.sh"));
	assert(line_pos(outbuf, "/syslogd.sh") < line_pos(outbuf, "/inetd.sh"));
	assert(line_pos(outbuf, "/mountall.sh") < line_pos(outbuf, "/cleartmp.sh"));
	assert(line_pos(outbuf, "/mountall.sh") < line_pos(outbuf, "/cron.sh"));
	assert(line_pos(outbuf, "/mountall.sh") < line_pos(outbuf, "/xfs.sh"));
	assert(line_pos(outbuf, "/mountall.sh") < line_pos(outbuf, "/local.sh"));
	assert(line_pos(outbuf, "/telnetd.sh") < line_pos(outbuf, "/local.sh"));
	assert(line_pos(outbuf, "/xfs.sh") < line_pos(outbuf, "/local.sh"));

	/* Shutdown order (-k shutdown). */
	argc = 0;
	argv[argc++] = "rcorder";
	argv[argc++] = "-k";
	argv[argc++] = "shutdown";
	for (i = 0; i < g.gl_pathc; i++)
		argv[argc++] = g.gl_pathv[i];

	outf = tmpfile();
	errf = tmpfile();
	assert(outf != NULL && errf != NULL);
	assert(rcorder_run(argc, argv, outf, errf) == 0);
	read_file_str(outf, outbuf, sizeof(outbuf));
	read_file_str(errf, errbuf, sizeof(errbuf));
	fclose(outf);
	fclose(errf);
	if (errbuf[0] != '\0') {
		fprintf(stderr, "rcorder shutdown errors:\n%s\n", errbuf);
		abort();
	}

	assert(line_pos(outbuf, "/network.sh") < 0);
	assert(line_pos(outbuf, "/fsck.sh") < 0);
	assert(line_pos(outbuf, "/root.sh") < 0);
	assert(line_pos(outbuf, "/dhclient.sh") >= 0);
	assert(line_pos(outbuf, "/syslogd.sh") >= 0);
	assert(line_pos(outbuf, "/inetd.sh") >= 0);
	assert(line_pos(outbuf, "/telnetd.sh") >= 0);
	assert(line_pos(outbuf, "/cron.sh") >= 0);
	assert(line_pos(outbuf, "/xfs.sh") >= 0);
	assert(line_pos(outbuf, "/local.sh") >= 0);
	assert(line_pos(outbuf, "/dhclient.sh") < line_pos(outbuf, "/telnetd.sh"));
	assert(line_pos(outbuf, "/telnetd.sh") < line_pos(outbuf, "/local.sh"));

	free(argv);
	globfree(&g);
}

int
main(void)
{
	test_synthetic_cases();
	test_real_rc_d();
	printf("PASS: test_rcorder_host (synthetic + real rc.d boot/shutdown ordering)\n");
	return 0;
}
