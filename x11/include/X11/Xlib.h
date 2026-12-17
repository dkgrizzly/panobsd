/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */
#ifndef _X11_XLIB_H_
#define _X11_XLIB_H_

#include <X11/X.h>
#include <stddef.h>

#define True  1
#define False 0
#define AllPlanes ((unsigned long)~0L)
typedef int Bool;
typedef int Status;

typedef struct _XDisplay Display;

typedef struct {
	unsigned long pixel;
	unsigned short red, green, blue;
	char flags;
	char pad;
} XColor;

typedef struct {
	short x, y;
} XPoint;

typedef struct {
	short x1, y1, x2, y2;
} XSegment;

typedef struct {
	short x, y;
	unsigned short width, height;
} XRectangle;

typedef struct {
	short x, y;
	unsigned short width, height;
	short angle1, angle2;
} XArc;

typedef struct {
	int function;
	unsigned long plane_mask;
	unsigned long foreground;
	unsigned long background;
	int line_width;
	int line_style;
	int cap_style;
	int join_style;
	int fill_style;
	int fill_rule;
	int arc_mode;
	Pixmap tile;
	Pixmap stipple;
	int ts_x_origin;
	int ts_y_origin;
	Font font;
	int subwindow_mode;
	Bool graphics_exposures;
	int clip_x_origin;
	int clip_y_origin;
	Pixmap clip_mask;
	int dash_offset;
	char dashes;
} XGCValues;

typedef XID GC;

typedef struct {
	unsigned long background_pixmap;
	unsigned long background_pixel;
	unsigned long border_pixmap;
	unsigned long border_pixel;
	int bit_gravity;
	int win_gravity;
	int backing_store;
	unsigned long backing_planes;
	unsigned long backing_pixel;
	Bool save_under;
	long event_mask;
	long do_not_propagate_mask;
	Bool override_redirect;
	Colormap colormap;
	Cursor cursor;
} XSetWindowAttributes;

typedef struct {
	int x, y;
	int width, height;
	int border_width;
	int depth;
	void *visual;
	Window root;
	int c_class;
	int bit_gravity;
	int win_gravity;
	int backing_store;
	unsigned long backing_planes;
	unsigned long backing_pixel;
	Bool save_under;
	Colormap colormap;
	Bool map_installed;
	int map_state;
	long all_event_masks;
	long your_event_mask;
	long do_not_propagate_mask;
	Bool override_redirect;
} XWindowAttributes;

typedef struct {
	int x, y;
	int width, height;
	int border_width;
	Window sibling;
	int stack_mode;
} XWindowChanges;

typedef struct {
	VisualID visualid;
	int c_class;
	unsigned long red_mask, green_mask, blue_mask;
	int bits_per_rgb;
	int map_entries;
} Visual;

typedef struct {
	int depth;
	int nvisuals;
	Visual *visuals;
} Depth;

typedef struct {
	Window root;
	int width, height;
	int mwidth, mheight;
	int ndepths;
	Depth *depths;
	int root_depth;
	Visual *root_visual;
	GC default_gc;
	Colormap cmap;
	unsigned long white_pixel;
	unsigned long black_pixel;
} Screen;

typedef struct {
	short lbearing;
	short rbearing;
	short width;
	short ascent;
	short descent;
	unsigned short attributes;
} XCharStruct;

typedef struct {
	Font fid;
	unsigned direction;
	unsigned min_char_or_byte2;
	unsigned max_char_or_byte2;
	unsigned min_byte1;
	unsigned max_byte1;
	Bool all_chars_exist;
	unsigned default_char;
	int n_properties;
	XCharStruct min_bounds;
	XCharStruct max_bounds;
	XCharStruct *per_char;
	int ascent;
	int descent;
} XFontStruct;

typedef struct {
	int width, height;
	int xoffset;
	int format;
	char *data;
	int byte_order;
	int bitmap_unit;
	int bitmap_bit_order;
	int bitmap_pad;
	int depth;
	int bytes_per_line;
	int bits_per_pixel;
	unsigned long red_mask;
	unsigned long green_mask;
	unsigned long blue_mask;
} XImage;

/* Event structs */
typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window window;
} XAnyEvent;

typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window window;
	Window root;
	Window subwindow;
	Time time;
	int x, y;
	int x_root, y_root;
	unsigned int state;
	unsigned int keycode;
	Bool same_screen;
} XKeyEvent;
typedef XKeyEvent XKeyPressedEvent;
typedef XKeyEvent XKeyReleasedEvent;

typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window window;
	Window root;
	Window subwindow;
	Time time;
	int x, y;
	int x_root, y_root;
	unsigned int state;
	unsigned int button;
	Bool same_screen;
} XButtonEvent;

typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window window;
	Window root;
	Window subwindow;
	Time time;
	int x, y;
	int x_root, y_root;
	unsigned int state;
	char is_hint;
	Bool same_screen;
} XMotionEvent;

typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window window;
	Window root;
	Window subwindow;
	Time time;
	int x, y;
	int x_root, y_root;
	int mode;
	int detail;
	Bool same_screen;
	Bool focus;
	unsigned int state;
} XCrossingEvent;

typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window window;
	int mode;
	int detail;
} XFocusChangeEvent;

typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window window;
	int x, y;
	int width, height;
	int count;
} XExposeEvent;

typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window event;
	Window window;
	int x, y;
	int width, height;
	int border_width;
	Window above;
	Bool override_redirect;
} XConfigureEvent;

typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window parent;
	Window window;
	int x, y;
	int width, height;
	int border_width;
	Window above;
	int detail;
	unsigned long value_mask;
} XConfigureRequestEvent;

typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window event;
	Window window;
	Bool from_configure;
} XUnmapEvent;

typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window event;
	Window window;
	Bool override_redirect;
} XMapEvent;

typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window parent;
	Window window;
} XMapRequestEvent;

typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window event;
	Window window;
	Window parent;
	int x, y;
	Bool override_redirect;
} XReparentEvent;

typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window event;
	Window window;
} XDestroyWindowEvent;

typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window window;
	Atom atom;
	Time time;
	int state;
} XPropertyEvent;

typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window window;
	Atom message_type;
	int format;
	union {
		char b[20];
		short s[10];
		long l[5];
	} data;
} XClientMessageEvent;

typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window window;
	int request;
	int first_keycode;
	int count;
} XMappingEvent;

typedef union _XEvent {
	int type;
	XAnyEvent xany;
	XKeyEvent xkey;
	XButtonEvent xbutton;
	XMotionEvent xmotion;
	XCrossingEvent xcrossing;
	XFocusChangeEvent xfocus;
	XExposeEvent xexpose;
	XConfigureEvent xconfigure;
	XConfigureRequestEvent xconfigurerequest;
	XUnmapEvent xunmap;
	XMapEvent xmap;
	XMapRequestEvent xmaprequest;
	XReparentEvent xreparent;
	XDestroyWindowEvent xdestroywindow;
	XPropertyEvent xproperty;
	XClientMessageEvent xclient;
	XMappingEvent xmapping;
	long pad[24];
} XEvent;

/* Macros matching Xlib */
#define DefaultScreen(dpy)          0
#define RootWindow(dpy, scr)        XRootWindow((dpy), (scr))
#define DefaultRootWindow(dpy)      XRootWindow((dpy), 0)
#define DisplayWidth(dpy, scr)      XDisplayWidth((dpy), (scr))
#define DisplayHeight(dpy, scr)     XDisplayHeight((dpy), (scr))
#define DisplayWidthMM(dpy, scr)    (DisplayWidth(dpy, scr) / 4)
#define DisplayHeightMM(dpy, scr)   (DisplayHeight(dpy, scr) / 4)
#define DefaultDepth(dpy, scr)      XDefaultDepth((dpy), (scr))
#define DefaultGC(dpy, scr)         XDefaultGC((dpy), (scr))
#define DefaultColormap(dpy, scr)   XDefaultColormap((dpy), (scr))
#define DefaultVisual(dpy, scr)     XDefaultVisual((dpy), (scr))
#define BlackPixel(dpy, scr)        XBlackPixel((dpy), (scr))
#define WhitePixel(dpy, scr)        XWhitePixel((dpy), (scr))
#define ConnectionNumber(dpy)       XConnectionNumber(dpy)

/* Connection & screen info */
Display *XOpenDisplay(const char *display_name);
int      XCloseDisplay(Display *dpy);
int      XFlush(Display *dpy);
int      XSync(Display *dpy, Bool discard);
int      XConnectionNumber(Display *dpy);
Window   XRootWindow(Display *dpy, int scr);
int      XDisplayWidth(Display *dpy, int scr);
int      XDisplayHeight(Display *dpy, int scr);
int      XDefaultDepth(Display *dpy, int scr);
GC       XDefaultGC(Display *dpy, int scr);
Colormap XDefaultColormap(Display *dpy, int scr);
Visual  *XDefaultVisual(Display *dpy, int scr);
unsigned long XBlackPixel(Display *dpy, int scr);
unsigned long XWhitePixel(Display *dpy, int scr);
const char *XDisplayName(const char *str);
const char *XServerVendor(Display *dpy);

/* Windows */
Window XCreateWindow(Display *dpy, Window parent, int x, int y,
    unsigned int width, unsigned int height, unsigned int border_width,
    int depth, unsigned int c_class, Visual *visual,
    unsigned long valuemask, XSetWindowAttributes *attributes);
Window XCreateSimpleWindow(Display *dpy, Window parent, int x, int y,
    unsigned int width, unsigned int height, unsigned int border_width,
    unsigned long border, unsigned long background);
int    XDestroyWindow(Display *dpy, Window w);
int    XMapWindow(Display *dpy, Window w);
int    XMapSubwindows(Display *dpy, Window w);
int    XUnmapWindow(Display *dpy, Window w);
int    XReparentWindow(Display *dpy, Window w, Window parent, int x, int y);
int    XMoveWindow(Display *dpy, Window w, int x, int y);
int    XResizeWindow(Display *dpy, Window w, unsigned int width, unsigned int height);
int    XMoveResizeWindow(Display *dpy, Window w, int x, int y,
    unsigned int width, unsigned int height);
int    XConfigureWindow(Display *dpy, Window w, unsigned int value_mask,
    XWindowChanges *values);
int    XRaiseWindow(Display *dpy, Window w);
int    XLowerWindow(Display *dpy, Window w);
int    XSetWindowBackground(Display *dpy, Window w, unsigned long pixel);
int    XSetWindowBorder(Display *dpy, Window w, unsigned long pixel);
int    XChangeWindowAttributes(Display *dpy, Window w, unsigned long valuemask,
    XSetWindowAttributes *attributes);
int    XSelectInput(Display *dpy, Window w, long event_mask);
int    XClearWindow(Display *dpy, Window w);
int    XClearArea(Display *dpy, Window w, int x, int y,
    unsigned int width, unsigned int height, Bool exposures);
Status XGetGeometry(Display *dpy, Drawable d, Window *root_return,
    int *x_return, int *y_return, unsigned int *width_return,
    unsigned int *height_return, unsigned int *border_width_return,
    unsigned int *depth_return);
Status XGetWindowAttributes(Display *dpy, Window w, XWindowAttributes *attrs);
Status XQueryTree(Display *dpy, Window w, Window *root_return,
    Window *parent_return, Window **children_return, unsigned int *nchildren_return);
int    XFree(void *data);

/* GCs & Pixmaps */
GC     XCreateGC(Display *dpy, Drawable d, unsigned long valuemask, XGCValues *values);
int    XFreeGC(Display *dpy, GC gc);
int    XChangeGC(Display *dpy, GC gc, unsigned long valuemask, XGCValues *values);
int    XSetForeground(Display *dpy, GC gc, unsigned long foreground);
int    XSetBackground(Display *dpy, GC gc, unsigned long background);
int    XSetFunction(Display *dpy, GC gc, int function);
int    XSetLineAttributes(Display *dpy, GC gc, unsigned int line_width,
    int line_style, int cap_style, int join_style);
int    XSetFont(Display *dpy, GC gc, Font font);
int    XSetSubwindowMode(Display *dpy, GC gc, int subwindow_mode);
Pixmap XCreatePixmap(Display *dpy, Drawable d, unsigned int width,
    unsigned int height, unsigned int depth);
int    XFreePixmap(Display *dpy, Pixmap pixmap);

/* Drawing */
int XDrawPoint(Display *dpy, Drawable d, GC gc, int x, int y);
int XDrawLine(Display *dpy, Drawable d, GC gc, int x1, int y1, int x2, int y2);
int XDrawLines(Display *dpy, Drawable d, GC gc, XPoint *points, int npoints, int mode);
int XDrawSegments(Display *dpy, Drawable d, GC gc, XSegment *segments, int nsegments);
int XDrawRectangle(Display *dpy, Drawable d, GC gc, int x, int y,
    unsigned int width, unsigned int height);
int XFillRectangle(Display *dpy, Drawable d, GC gc, int x, int y,
    unsigned int width, unsigned int height);
int XFillRectangles(Display *dpy, Drawable d, GC gc, XRectangle *rects, int nrects);
int XDrawArc(Display *dpy, Drawable d, GC gc, int x, int y,
    unsigned int width, unsigned int height, int angle1, int angle2);
int XFillArc(Display *dpy, Drawable d, GC gc, int x, int y,
    unsigned int width, unsigned int height, int angle1, int angle2);
int XFillPolygon(Display *dpy, Drawable d, GC gc, XPoint *points,
    int npoints, int shape, int mode);
int XCopyArea(Display *dpy, Drawable src, Drawable dest, GC gc,
    int src_x, int src_y, unsigned int width, unsigned int height,
    int dest_x, int dest_y);

/* Images */
XImage *XCreateImage(Display *dpy, Visual *visual, unsigned int depth, int format,
    int offset, char *data, unsigned int width, unsigned int height,
    int bitmap_pad, int bytes_per_line);
int     XPutImage(Display *dpy, Drawable d, GC gc, XImage *image,
    int src_x, int src_y, int dest_x, int dest_y,
    unsigned int width, unsigned int height);
XImage *XGetImage(Display *dpy, Drawable d, int x, int y,
    unsigned int width, unsigned int height, unsigned long plane_mask, int format);
unsigned long XGetPixel(XImage *ximage, int x, int y);
int     XPutPixel(XImage *ximage, int x, int y, unsigned long pixel);
int     XDestroyImage(XImage *ximage);

/* Fonts & text */
Font         XLoadFont(Display *dpy, const char *name);
int          XUnloadFont(Display *dpy, Font font);
XFontStruct *XLoadQueryFont(Display *dpy, const char *name);
int          XFreeFont(Display *dpy, XFontStruct *font_struct);
int          XTextWidth(XFontStruct *font_struct, const char *string, int count);
int          XDrawString(Display *dpy, Drawable d, GC gc, int x, int y,
    const char *string, int length);
int          XDrawImageString(Display *dpy, Drawable d, GC gc, int x, int y,
    const char *string, int length);

/* Atoms, properties, WM helpers */
Atom   XInternAtom(Display *dpy, const char *atom_name, Bool only_if_exists);
char  *XGetAtomName(Display *dpy, Atom atom);
int    XChangeProperty(Display *dpy, Window w, Atom property, Atom type,
    int format, int mode, const unsigned char *data, int nelements);
int    XDeleteProperty(Display *dpy, Window w, Atom property);
int    XGetWindowProperty(Display *dpy, Window w, Atom property, long long_offset,
    long long_length, Bool delete_prop, Atom req_type, Atom *actual_type_return,
    int *actual_format_return, unsigned long *nitems_return,
    unsigned long *bytes_after_return, unsigned char **prop_return);
int    XStoreName(Display *dpy, Window w, const char *window_name);
Status XFetchName(Display *dpy, Window w, char **window_name_return);
Status XSetWMProtocols(Display *dpy, Window w, Atom *protocols, int count);
Status XSendEvent(Display *dpy, Window w, Bool propagate, long event_mask, XEvent *event_send);

/* Colors */
Status XAllocColor(Display *dpy, Colormap cmap, XColor *screen_in_out);
Status XAllocNamedColor(Display *dpy, Colormap cmap, const char *color_name,
    XColor *screen_def_return, XColor *exact_def_return);
Status XParseColor(Display *dpy, Colormap cmap, const char *spec, XColor *exact_def_return);

/* Input, focus, grabs, events */
int  XNextEvent(Display *dpy, XEvent *event_return);
int  XPeekEvent(Display *dpy, XEvent *event_return);
int  XPending(Display *dpy);
Bool XCheckTypedWindowEvent(Display *dpy, Window w, int event_type, XEvent *event_return);
int  XGrabPointer(Display *dpy, Window grab_window, Bool owner_events,
    unsigned int event_mask, int pointer_mode, int keyboard_mode,
    Window confine_to, Cursor cursor, Time time);
int  XUngrabPointer(Display *dpy, Time time);
int  XGrabButton(Display *dpy, unsigned int button, unsigned int modifiers,
    Window grab_window, Bool owner_events, unsigned int event_mask,
    int pointer_mode, int keyboard_mode, Window confine_to, Cursor cursor);
int  XUngrabButton(Display *dpy, unsigned int button, unsigned int modifiers,
    Window grab_window);
int  XSetInputFocus(Display *dpy, Window focus, int revert_to, Time time);
int  XGetInputFocus(Display *dpy, Window *focus_return, int *revert_to_return);
Bool XQueryPointer(Display *dpy, Window w, Window *root_return, Window *child_return,
    int *root_x_return, int *root_y_return, int *win_x_return, int *win_y_return,
    unsigned int *mask_return);
int  XWarpPointer(Display *dpy, Window src_w, Window dest_w, int src_x, int src_y,
    unsigned int src_width, unsigned int src_height, int dest_x, int dest_y);
int  XBell(Display *dpy, int percent);
Bool XQueryExtension(Display *dpy, const char *name, int *major_opcode_return,
    int *first_event_return, int *first_error_return);

/* X11R6 helper functions shared cleanly between xlib and xutil */
KeySym XLookupKeysym(XKeyEvent *key_event, int index);
int    XLookupString(XKeyEvent *event_struct, char *buffer_return,
    int bytes_buffer, KeySym *keysym_return, void *status_in_out);

/* Access control & font path */
typedef struct {
	int   family;
	int   length;
	char *address;
} XHostAddress;

int    XSetFontPath(Display *dpy, char **directories, int ndirs);
char **XGetFontPath(Display *dpy, int *npaths_return);
int    XFreeFontPath(char **list);
char **XListFonts(Display *dpy, const char *pattern, int maxnames, int *actual_count_return);
int    XFreeFontNames(char **list);

int           XAddHost(Display *dpy, XHostAddress *host);
int           XRemoveHost(Display *dpy, XHostAddress *host);
XHostAddress *XListHosts(Display *dpy, int *nhosts_return, Bool *state_return);
int           XEnableAccessControl(Display *dpy);
int           XDisableAccessControl(Display *dpy);

/* Internal RANDR / extension hooks */
int  _XRRDispatchModeRequest(Display *dpy, int req_op, Window w,
    int size_idx, int sub_val, void *out_buf, size_t out_cap);
void _XRRUpdateDisplayDimensions(Display *dpy, int width, int height);
XID  _XAllocID(Display *dpy);
int  _XSendRawRequest(Display *dpy, const void *req, size_t req_len,
    int expect_reply, void *rep32_out, uint8_t **extra_out, size_t *extra_len_out);

#endif /* _X11_XLIB_H_ */
