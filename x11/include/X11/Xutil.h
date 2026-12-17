/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */
#ifndef _X11_XUTIL_H_
#define _X11_XUTIL_H_

#include <X11/Xlib.h>

typedef struct {
	long flags;
	int x, y;
	int width, height;
	int min_width, min_height;
	int max_width, max_height;
	int width_inc, height_inc;
	struct { int x, y; } min_aspect, max_aspect;
	int base_width, base_height;
	int win_gravity;
} XSizeHints;

#define USPosition      (1L << 0)
#define USSize          (1L << 1)
#define PPosition       (1L << 2)
#define PSize           (1L << 3)
#define PMinSize        (1L << 4)
#define PMaxSize        (1L << 5)

typedef struct {
	long flags;
	Bool input;
	int initial_state;
} XWMHints;

#define InputHint       (1L << 0)
#define StateHint       (1L << 1)
#define NormalState     1

typedef struct {
	char *res_name;
	char *res_class;
} XClassHint;

typedef void *XComposeStatus;

static inline XSizeHints *XAllocSizeHints(void)
{
	extern void *calloc(size_t, size_t);
	return (XSizeHints *)calloc(1, sizeof(XSizeHints));
}

static inline void XSetWMNormalHints(Display *dpy, Window w, XSizeHints *hints)
{
	(void)dpy;
	(void)w;
	(void)hints;
}

#endif /* _X11_XUTIL_H_ */
