/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */
#ifndef _X11_EXTENSIONS_RANDR_H_
#define _X11_EXTENSIONS_RANDR_H_

#define RANDR_NAME              "RANDR"
#define RANDR_MAJOR             1
#define RANDR_MINOR             2

#define RR_Rotate_0             1
#define RR_Rotate_90            2
#define RR_Rotate_180           4
#define RR_Rotate_270           8

#define RRScreenChangeNotifyMask (1L << 0)
#define RRScreenChangeNotify     0
#define RRNumberEvents           1
#define RRNumberErrors           0

#define X_RRQueryVersion         0
#define X_RRSetScreenConfig      2
#define X_RRSelectInput          4
#define X_RRGetScreenInfo        5

typedef unsigned short Rotation;
typedef unsigned short SizeID;
typedef unsigned short SubpixelOrder;

#endif /* _X11_EXTENSIONS_RANDR_H_ */
