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
 *
 * THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

#include <sys/types.h>
#include <sys/stat.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct strlist {
	char **items;
	size_t count;
	size_t cap;
};

struct rcfile {
	char *path;
	struct strlist provides;
	struct strlist requires;
	struct strlist befores;
	struct strlist keywords;
	size_t *edges;
	size_t n_edges;
	size_t cap_edges;
	size_t indeg;
	int done;
};

static char *
xstrdup(const char *s)
{
	size_t len = strlen(s) + 1;
	char *p = (char *)malloc(len);

	if (p == NULL) {
		fprintf(stderr, "rcorder: out of memory\n");
		exit(1);
	}
	memcpy(p, s, len);
	return p;
}

static void *
xcalloc(size_t nmemb, size_t size)
{
	void *p = calloc(nmemb ? nmemb : 1, size ? size : 1);

	if (p == NULL) {
		fprintf(stderr, "rcorder: out of memory\n");
		exit(1);
	}
	return p;
}

static void
strlist_push(struct strlist *sl, const char *s)
{
	if (sl->count == sl->cap) {
		size_t ncap = sl->cap ? sl->cap * 2 : 8;
		char **nitems = (char **)realloc(sl->items, ncap * sizeof(char *));
		if (nitems == NULL) {
			fprintf(stderr, "rcorder: out of memory\n");
			exit(1);
		}
		sl->items = nitems;
		sl->cap = ncap;
	}
	sl->items[sl->count++] = xstrdup(s);
}

static void
strlist_free(struct strlist *sl)
{
	size_t i;

	for (i = 0; i < sl->count; i++)
		free(sl->items[i]);
	free(sl->items);
	sl->items = NULL;
	sl->count = 0;
	sl->cap = 0;
}

static int
strlist_contains(const struct strlist *sl, const char *s)
{
	size_t i;

	for (i = 0; i < sl->count; i++) {
		if (strcmp(sl->items[i], s) == 0)
			return 1;
	}
	return 0;
}

static void
add_edge(struct rcfile *files, size_t from, size_t to)
{
	size_t i;
	struct rcfile *f = &files[from];

	if (from == to)
		return;
	for (i = 0; i < f->n_edges; i++) {
		if (f->edges[i] == to)
			return;
	}
	if (f->n_edges == f->cap_edges) {
		size_t ncap = f->cap_edges ? f->cap_edges * 2 : 8;
		size_t *nedges = (size_t *)realloc(f->edges, ncap * sizeof(size_t));
		if (nedges == NULL) {
			fprintf(stderr, "rcorder: out of memory\n");
			exit(1);
		}
		f->edges = nedges;
		f->cap_edges = ncap;
	}
	f->edges[f->n_edges++] = to;
	files[to].indeg++;
}

static void
parse_tokens(struct strlist *dst, char *rest)
{
	char *p = rest;

	while (*p != '\0') {
		char *tok;
		while (*p != '\0' && isspace((unsigned char)*p))
			p++;
		if (*p == '\0')
			break;
		tok = p;
		while (*p != '\0' && !isspace((unsigned char)*p))
			p++;
		if (*p != '\0')
			*p++ = '\0';
		strlist_push(dst, tok);
	}
}

static int
match_directive(char *line, const char *kw1, const char *kw2, char **rest_out)
{
	size_t l1 = strlen(kw1);
	size_t l2 = kw2 ? strlen(kw2) : 0;

	if (strncmp(line, kw1, l1) == 0) {
		*rest_out = line + l1;
		return 1;
	}
	if (kw2 && strncmp(line, kw2, l2) == 0) {
		*rest_out = line + l2;
		return 1;
	}
	return 0;
}

static void
parse_rcfile(struct rcfile *rf, FILE *errf)
{
	FILE *fp;
	char buf[1024];

	fp = fopen(rf->path, "r");
	if (fp == NULL) {
		fprintf(errf, "rcorder: cannot open `%s'\n", rf->path);
		return;
	}
	while (fgets(buf, sizeof(buf), fp) != NULL) {
		char *p = buf;
		char *rest = NULL;

		while (*p != '\0' && (*p == ' ' || *p == '\t'))
			p++;
		if (*p == '\n' || *p == '\r' || *p == '\0')
			continue;
		if (*p != '#')
			break;
		p++;
		while (*p == ' ' || *p == '\t')
			p++;
		if (match_directive(p, "PROVIDE:", "PROVIDES:", &rest))
			parse_tokens(&rf->provides, rest);
		else if (match_directive(p, "REQUIRE:", "REQUIRES:", &rest))
			parse_tokens(&rf->requires, rest);
		else if (match_directive(p, "BEFORE:", NULL, &rest))
			parse_tokens(&rf->befores, rest);
		else if (match_directive(p, "KEYWORD:", "KEYWORDS:", &rest))
			parse_tokens(&rf->keywords, rest);
	}
	fclose(fp);
}

static int
file_should_print(const struct rcfile *rf, const struct strlist *keep,
    const struct strlist *skip)
{
	size_t i;

	if (keep->count > 0) {
		int kept = 0;
		for (i = 0; i < rf->keywords.count; i++) {
			if (strlist_contains(keep, rf->keywords.items[i])) {
				kept = 1;
				break;
			}
		}
		if (!kept)
			return 0;
	}
	for (i = 0; i < rf->keywords.count; i++) {
		if (strlist_contains(skip, rf->keywords.items[i]))
			return 0;
	}
	return 1;
}

int
rcorder_run(int argc, char *argv[], FILE *out, FILE *errf)
{
	struct strlist keep = {0};
	struct strlist skip = {0};
	struct rcfile *files = NULL;
	size_t nfiles = 0;
	size_t done_count = 0;
	int ch;
	int i;

	optind = 1;
#ifdef __GLIBC__
	/* Keep POSIX getopt scanning deterministic across repeated calls. */
#endif
	while ((ch = getopt(argc, argv, "k:s:")) != -1) {
		switch (ch) {
		case 'k':
			strlist_push(&keep, optarg);
			break;
		case 's':
			strlist_push(&skip, optarg);
			break;
		default:
			fprintf(errf, "usage: rcorder [-k keep] [-s skip] file ...\n");
			strlist_free(&keep);
			strlist_free(&skip);
			return 1;
		}
	}

	if (optind >= argc) {
		strlist_free(&keep);
		strlist_free(&skip);
		return 0;
	}

	files = (struct rcfile *)xcalloc((size_t)(argc - optind), sizeof(*files));
	for (i = optind; i < argc; i++) {
		struct stat st;
		if (stat(argv[i], &st) != 0 || !S_ISREG(st.st_mode))
			continue;
		files[nfiles].path = xstrdup(argv[i]);
		parse_rcfile(&files[nfiles], errf);
		nfiles++;
	}

	for (i = 0; (size_t)i < nfiles; i++) {
		size_t j, k;
		for (j = 0; j < files[i].requires.count; j++) {
			const char *req = files[i].requires.items[j];
			int found = 0;
			for (k = 0; k < nfiles; k++) {
				if (strlist_contains(&files[k].provides, req)) {
					add_edge(files, k, (size_t)i);
					found = 1;
				}
			}
			if (!found) {
				fprintf(errf,
				    "rcorder: requirement `%s' in file `%s' has no providers.\n",
				    req, files[i].path);
			}
		}
		for (j = 0; j < files[i].befores.count; j++) {
			const char *bef = files[i].befores.items[j];
			for (k = 0; k < nfiles; k++) {
				if (strlist_contains(&files[k].provides, bef))
					add_edge(files, (size_t)i, k);
			}
		}
	}

	while (done_count < nfiles) {
		size_t pick = nfiles;
		size_t idx;

		for (idx = 0; idx < nfiles; idx++) {
			if (!files[idx].done && files[idx].indeg == 0) {
				pick = idx;
				break;
			}
		}
		if (pick == nfiles) {
			for (idx = 0; idx < nfiles; idx++) {
				if (!files[idx].done) {
					pick = idx;
					break;
				}
			}
			fprintf(errf, "rcorder: Circular dependency on file `%s'.\n",
			    files[pick].path);
		}
		files[pick].done = 1;
		done_count++;
		if (file_should_print(&files[pick], &keep, &skip))
			fprintf(out, "%s\n", files[pick].path);
		for (idx = 0; idx < files[pick].n_edges; idx++) {
			size_t to = files[pick].edges[idx];
			if (!files[to].done && files[to].indeg > 0)
				files[to].indeg--;
		}
	}

	for (i = 0; (size_t)i < nfiles; i++) {
		free(files[i].path);
		free(files[i].edges);
		strlist_free(&files[i].provides);
		strlist_free(&files[i].requires);
		strlist_free(&files[i].befores);
		strlist_free(&files[i].keywords);
	}
	free(files);
	strlist_free(&keep);
	strlist_free(&skip);
	return 0;
}

#ifndef RCORDER_NO_MAIN
int
main(int argc, char *argv[])
{
	return rcorder_run(argc, argv, stdout, stderr);
}
#endif
