/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <X11/Xlib.h>

static void print_fp(Display *dpy)
{
	int n = 0, i;
	char **fp = XGetFontPath(dpy, &n);
	printf("Font Path:\n  ");
	for (i = 0; i < n; i++)
		printf("%s%s", i ? "," : "", fp[i]);
	printf("\n");
	XFreeFontPath(fp);
}

int main(int argc, char **argv)
{
	Display *dpy = XOpenDisplay(NULL);
	int i;

	if (!dpy) {
		fprintf(stderr, "xset: unable to open display\n");
		return 1;
	}
	if (argc <= 1) {
		print_fp(dpy);
		XCloseDisplay(dpy);
		return 0;
	}

	for (i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (strcmp(a, "q") == 0) {
			print_fp(dpy);
		} else if (strcmp(a, "fp") == 0 && i + 1 < argc) {
			const char *sub = argv[++i];
			if (strcmp(sub, "default") == 0) {
				XSetFontPath(dpy, NULL, 0);
			} else if (strcmp(sub, "rehash") == 0) {
				int n = 0;
				char **cur = XGetFontPath(dpy, &n);
				XSetFontPath(dpy, cur, n);
				XFreeFontPath(cur);
			}
		} else if ((strcmp(a, "fp=") == 0 || strcmp(a, "+fp") == 0 ||
		            strcmp(a, "fp+") == 0 || strcmp(a, "-fp") == 0 ||
		            strcmp(a, "fp-") == 0) && i + 1 < argc) {
			char buf[1024], *tok;
			char *dirs[16];
			int nd = 0, j;
			int ncur = 0;
			char **cur = NULL;

			snprintf(buf, sizeof(buf), "%s", argv[++i]);
			if (strcmp(a, "fp=") != 0)
				cur = XGetFontPath(dpy, &ncur);

			if (strcmp(a, "+fp") == 0) {
				tok = strtok(buf, ",");
				while (tok && nd < 16) { dirs[nd++] = tok; tok = strtok(NULL, ","); }
				for (j = 0; j < ncur && nd < 16; j++) dirs[nd++] = cur[j];
			} else if (strcmp(a, "fp+") == 0) {
				for (j = 0; j < ncur && nd < 16; j++) dirs[nd++] = cur[j];
				tok = strtok(buf, ",");
				while (tok && nd < 16) { dirs[nd++] = tok; tok = strtok(NULL, ","); }
			} else if (strcmp(a, "fp=") == 0) {
				tok = strtok(buf, ",");
				while (tok && nd < 16) { dirs[nd++] = tok; tok = strtok(NULL, ","); }
			} else {
				for (j = 0; j < ncur && nd < 16; j++) {
					if (strcmp(cur[j], buf) != 0)
						dirs[nd++] = cur[j];
				}
			}
			XSetFontPath(dpy, dirs, nd);
			XFreeFontPath(cur);
		}
	}
	XSync(dpy, False);
	XCloseDisplay(dpy);
	return 0;
}
