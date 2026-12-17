/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <stdio.h>
#include <string.h>
#include <X11/Xlib.h>

int main(int argc, char **argv)
{
	const char *dname = NULL;
	const char *solid = "darkslategray";
	Display *dpy;
	Window root;
	XColor sc, ex;
	int i;

	for (i = 1; i < argc; i++) {
		if ((strcmp(argv[i], "-display") == 0 || strcmp(argv[i], "-d") == 0) && i + 1 < argc)
			dname = argv[++i];
		else if (strcmp(argv[i], "-solid") == 0 && i + 1 < argc)
			solid = argv[++i];
	}

	dpy = XOpenDisplay(dname);
	if (!dpy) {
		fprintf(stderr, "xsetroot: cannot open display\n");
		return 1;
	}
	root = DefaultRootWindow(dpy);
	if (!XAllocNamedColor(dpy, DefaultColormap(dpy, 0), solid, &sc, &ex)) {
		fprintf(stderr, "xsetroot: unknown color '%s'\n", solid);
		XCloseDisplay(dpy);
		return 1;
	}
	XSetWindowBackground(dpy, root, sc.pixel);
	XClearWindow(dpy, root);
	XFlush(dpy);
	XCloseDisplay(dpy);
	return 0;
}
