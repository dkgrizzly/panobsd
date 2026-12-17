/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */
#ifndef _X11_X_H_
#define _X11_X_H_

#include <sys/types.h>
#include <stdint.h>

#define X_PROTOCOL              11
#define X_PROTOCOL_REVISION     0

typedef uint32_t XID;
typedef uint32_t Mask;
typedef uint32_t Atom;
typedef uint32_t VisualID;
typedef uint32_t Time;
typedef XID Window;
typedef XID Drawable;
typedef XID Font;
typedef XID Pixmap;
typedef XID Cursor;
typedef XID Colormap;
typedef XID GContext;
typedef XID KeySym;
typedef uint8_t KeyCode;

#ifndef None
#define None                    0L
#endif
#define ParentRelative          1L
#define CopyFromParent          0L
#define PointerWindow           0L
#define InputFocus              1L
#define PointerRoot             1L
#define AnyPropertyType         0L
#define AnyKey                  0L
#define AnyButton               0L
#define AllTemporary            0L
#define CurrentTime             0L
#define NoSymbol                0L

/* Event masks */
#define NoEventMask             0L
#define KeyPressMask            (1L << 0)
#define KeyReleaseMask          (1L << 1)
#define ButtonPressMask         (1L << 2)
#define ButtonReleaseMask       (1L << 3)
#define EnterWindowMask         (1L << 4)
#define LeaveWindowMask         (1L << 5)
#define PointerMotionMask       (1L << 6)
#define PointerMotionHintMask   (1L << 7)
#define Button1MotionMask       (1L << 8)
#define Button2MotionMask       (1L << 9)
#define Button3MotionMask       (1L << 10)
#define ButtonMotionMask        (1L << 13)
#define ExposureMask            (1L << 15)
#define VisibilityChangeMask    (1L << 16)
#define StructureNotifyMask     (1L << 17)
#define ResizeRedirectMask      (1L << 18)
#define SubstructureNotifyMask  (1L << 19)
#define SubstructureRedirectMask (1L << 20)
#define FocusChangeMask         (1L << 21)
#define PropertyChangeMask      (1L << 22)

/* Event names */
#define KeyPress                2
#define KeyRelease              3
#define ButtonPress             4
#define ButtonRelease           5
#define MotionNotify            6
#define EnterNotify             7
#define LeaveNotify             8
#define FocusIn                 9
#define FocusOut                10
#define KeymapNotify            11
#define Expose                  12
#define GraphicsExpose          13
#define NoExpose                14
#define CreateNotify            16
#define DestroyNotify           17
#define UnmapNotify             18
#define MapNotify               19
#define MapRequest              20
#define ReparentNotify          21
#define ConfigureNotify         22
#define ConfigureRequest        23
#define PropertyNotify          28
#define SelectionClear          29
#define SelectionRequest        30
#define SelectionNotify         31
#define ClientMessage           33
#define MappingNotify           34
#define LASTEvent               35

/* Key & button masks */
#define ShiftMask               (1 << 0)
#define LockMask                (1 << 1)
#define ControlMask             (1 << 2)
#define Mod1Mask                (1 << 3)
#define Button1Mask             (1 << 8)
#define Button2Mask             (1 << 9)
#define Button3Mask             (1 << 10)
#define Button4Mask             (1 << 11)
#define Button5Mask             (1 << 12)

#define Button1                 1
#define Button2                 2
#define Button3                 3
#define Button4                 4
#define Button5                 5

/* Grab modes & status */
#define GrabModeSync            0
#define GrabModeAsync           1
#define GrabSuccess             0
#define AlreadyGrabbed          1
#define RevertToNone            (int)None
#define RevertToPointerRoot     (int)PointerRoot
#define RevertToParent          2

/* Property modes */
#define PropModeReplace         0
#define PropModePrepend         1
#define PropModeAppend          2

/* Window attributes */
#define CWBackPixmap            (1L << 0)
#define CWBackPixel             (1L << 1)
#define CWBorderPixmap          (1L << 2)
#define CWBorderPixel           (1L << 3)
#define CWEventMask             (1L << 11)
#define CWOverrideRedirect      (1L << 9)

/* ConfigureWindow mask */
#define CWX                     (1 << 0)
#define CWY                     (1 << 1)
#define CWWidth                 (1 << 2)
#define CWHeight                (1 << 3)
#define CWBorderWidth           (1 << 4)
#define CWSibling               (1 << 5)
#define CWStackMode             (1 << 6)
#define Above                   0
#define Below                   1

/* Window classes & map state */
#define CopyFromParent          0L
#define InputOutput             1
#define InputOnly               2
#define IsUnmapped              0
#define IsUnviewable            1
#define IsViewable              2

/* GC functions & masks */
#define GXclear                 0x0
#define GXand                   0x1
#define GXcopy                  0x3
#define GXxor                   0x6
#define GXor                    0x7
#define GXset                   0xf

#define GCFunction              (1L << 0)
#define GCPlaneMask             (1L << 1)
#define GCForeground            (1L << 2)
#define GCBackground            (1L << 3)
#define GCLineWidth             (1L << 4)
#define GCLineStyle             (1L << 5)
#define GCFont                  (1L << 14)
#define GCSubwindowMode         (1L << 15)
#define GCGraphicsExposures     (1L << 16)
#define ClipByChildren          0
#define IncludeInferiors        1

/* Polygon/image/coord modes */
#define CoordModeOrigin         0
#define CoordModePrevious       1
#define Complex                 0
#define Nonconvex               1
#define Convex                  2
#define XYBitmap                0
#define XYPixmap                1
#define ZPixmap                 2
#define LSBFirst                0
#define MSBFirst                1

/* Error codes */
#define Success                 0
#define BadRequest              1
#define BadValue                2
#define BadWindow               3
#define BadPixmap               4
#define BadAtom                 5
#define BadCursor               6
#define BadFont                 7
#define BadMatch                8
#define BadDrawable             9
#define BadAccess               10
#define BadAlloc                11
#define BadColor                12
#define BadGC                   13
#define BadIDChoice             14
#define BadName                 15
#define BadLength               16
#define BadImplementation       17

/* Visual classes */
#define StaticGray              0
#define GrayScale               1
#define StaticColor             2
#define PseudoColor             3
#define TrueColor               4
#define DirectColor             5

#endif /* _X11_X_H_ */
