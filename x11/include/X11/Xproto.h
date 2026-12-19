/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */
#ifndef _X11_XPROTO_H_
#define _X11_XPROTO_H_

#include <X11/X.h>

/* Core X11R6 Request Opcodes */
#define X_CreateWindow          1
#define X_ChangeWindowAttributes 2
#define X_GetWindowAttributes   3
#define X_DestroyWindow         4
#define X_DestroySubwindows     5
#define X_ReparentWindow        7
#define X_MapWindow             8
#define X_MapSubwindows         9
#define X_UnmapWindow           10
#define X_ConfigureWindow       12
#define X_CirculateWindow       13
#define X_GetGeometry           14
#define X_QueryTree             15
#define X_InternAtom            16
#define X_GetAtomName           17
#define X_ChangeProperty        18
#define X_DeleteProperty        19
#define X_GetProperty           20
#define X_ListProperties        21
#define X_SetSelectionOwner     22
#define X_GetSelectionOwner     23
#define X_ConvertSelection      24
#define X_SendEvent             25
#define X_GrabPointer           26
#define X_UngrabPointer         27
#define X_GrabButton            28
#define X_UngrabButton          29
#define X_GrabKeyboard          31
#define X_UngrabKeyboard        32
#define X_GrabKey               33
#define X_UngrabKey             34
#define X_QueryPointer          38
#define X_GetMotionEvents       39
#define X_TranslateCoords       40
#define X_WarpPointer           41
#define X_SetInputFocus         42
#define X_GetInputFocus         43
#define X_QueryKeymap           44
#define X_OpenFont              45
#define X_CloseFont             46
#define X_QueryFont             47
#define X_QueryTextExtents      48
#define X_ListFonts             49
#define X_ListFontsWithInfo     50
#define X_SetFontPath           51
#define X_GetFontPath           52
#define X_CreatePixmap          53
#define X_FreePixmap            54
#define X_CreateGC              55
#define X_ChangeGC              56
#define X_SetClipRectangles     59
#define X_FreeGC                60
#define X_ClearArea             61
#define X_CopyArea              62
#define X_CopyPlane             63
#define X_PolyPoint             64
#define X_PolyLine              65
#define X_PolySegment           66
#define X_PolyRectangle         67
#define X_PolyArc               68
#define X_FillPoly              69
#define X_PolyFillRectangle     70
#define X_PolyFillArc           71
#define X_PutImage              72
#define X_GetImage              73
#define X_PolyText8             74
#define X_PolyText16            75
#define X_ImageText8            76
#define X_ImageText16           77
#define X_ListInstalledColormaps 83
#define X_AllocColor            84
#define X_AllocNamedColor       85
#define X_AllocColorCells       86
#define X_AllocColorPlanes      87
#define X_FreeColors            88
#define X_StoreColors           89
#define X_StoreNamedColor       90
#define X_QueryColors           91
#define X_LookupColor           92
#define X_CreateCursor          93
#define X_CreateGlyphCursor     94
#define X_FreeCursor            95
#define X_RecolorCursor         96
#define X_QueryBestSize         97
#define X_QueryExtension        98
#define X_ListExtensions        99
#define X_GetKeyboardMapping    101
#define X_GetKeyboardControl    103
#define X_Bell                  104
#define X_GetPointerControl     106
#define X_GetScreenSaver        108
#define X_ChangeHosts           109
#define X_ListHosts             110
#define X_SetAccessControl      111
#define X_KillClient            113
#define X_SetPointerMapping     116
#define X_GetPointerMapping     117
#define X_SetModifierMapping    118
#define X_GetModifierMapping    119
#define X_NoOperation           127

/* Extension major opcodes & bases */
#define PANO_BIGREQ_NAME        "BIG-REQUESTS"
#define PANO_BIGREQ_OPCODE      133
#define PANO_XKB_NAME           "XKEYBOARD"
#define PANO_XKB_OPCODE         135
#define PANO_XKB_EVENT_BASE     85
#define PANO_XKB_ERROR_BASE     137
#define PANO_RENDER_NAME        "RENDER"
#define PANO_RENDER_OPCODE      139
#define PANO_RENDER_EVENT_BASE  90
#define PANO_RENDER_ERROR_BASE  142
#define PANO_RANDR_NAME         "RANDR"
#define PANO_RANDR_OPCODE       140
#define PANO_RANDR_EVENT_BASE   64
#define PANO_RANDR_ERROR_BASE   128

/* Wire headers (packed/little-endian on RV32 and x86_64) */
typedef struct __attribute__((packed)) {
	uint8_t  byteOrder;     /* 'l' (0x6c) or 'B' (0x42) */
	uint8_t  pad1;
	uint16_t majorVersion;
	uint16_t minorVersion;
	uint16_t nbytesAuthProto;
	uint16_t nbytesAuthString;
	uint16_t pad2;
} xConnClientPrefix;

typedef struct __attribute__((packed)) {
	uint8_t  success;       /* 1 = Success, 0 = Failed */
	uint8_t  lengthReason;
	uint16_t majorVersion;
	uint16_t minorVersion;
	uint16_t length;        /* additional data length in 4-byte units */
} xConnSetupPrefix;

typedef struct __attribute__((packed)) {
	uint32_t release;
	uint32_t ridBase;
	uint32_t ridMask;
	uint32_t motionBufferSize;
	uint16_t nbytesVendor;
	uint16_t maxRequestSize;
	uint8_t  numRoots;
	uint8_t  numFormats;
	uint8_t  imageByteOrder;
	uint8_t  bitmapBitOrder;
	uint8_t  bitmapScanlineUnit;
	uint8_t  bitmapScanlinePad;
	uint8_t  minKeyCode;
	uint8_t  maxKeyCode;
	uint32_t pad2;
} xConnSetup;

typedef struct __attribute__((packed)) {
	uint8_t  depth;
	uint8_t  bitsPerPixel;
	uint8_t  scanLinePad;
	uint8_t  pad1[5];
} xPixmapFormat;

typedef struct __attribute__((packed)) {
	uint32_t visualID;
	uint8_t  c_class;
	uint8_t  bitsPerRGB;
	uint16_t colormapEntries;
	uint32_t redMask;
	uint32_t greenMask;
	uint32_t blueMask;
	uint32_t pad;
} xVisualType;

typedef struct __attribute__((packed)) {
	uint8_t  depth;
	uint8_t  pad1;
	uint16_t nVisuals;
	uint32_t pad2;
} xDepth;

typedef struct __attribute__((packed)) {
	uint32_t windowId;
	uint32_t defaultColormap;
	uint32_t whitePixel;
	uint32_t blackPixel;
	uint32_t currentInputMask;
	uint16_t pixWidth;
	uint16_t pixHeight;
	uint16_t mmWidth;
	uint16_t mmHeight;
	uint16_t minInstalledMaps;
	uint16_t maxInstalledMaps;
	uint32_t rootVisualID;
	uint8_t  backingStore;
	uint8_t  saveUnders;
	uint8_t  rootDepth;
	uint8_t  nDepths;
} xWindowRoot;

typedef struct __attribute__((packed)) {
	uint8_t  reqType;
	uint8_t  data;
	uint16_t length;        /* length in 4-byte words */
} xReq;

typedef struct __attribute__((packed)) {
	uint8_t  type;          /* 0 = Error, 1 = Reply, 2.. = Event */
	uint8_t  data;
	uint16_t sequenceNumber;
	uint32_t length;        /* extra 4-byte words after 32-byte header */
	uint32_t pad[6];
} xGenericReply;

typedef struct __attribute__((packed)) {
	uint8_t  type;          /* 0 */
	uint8_t  errorCode;
	uint16_t sequenceNumber;
	uint32_t resourceID;
	uint16_t minorCode;
	uint8_t  majorCode;
	uint8_t  pad[21];
} xError;

typedef struct __attribute__((packed)) {
	uint8_t  type;
	uint8_t  detail;
	uint16_t sequenceNumber;
	union {
		uint32_t w32[7];
		struct {
			uint32_t time;
			uint32_t root;
			uint32_t event;
			uint32_t child;
			int16_t  rootX;
			int16_t  rootY;
			int16_t  eventX;
			int16_t  eventY;
			uint16_t state;
			uint8_t  sameScreen;
			uint8_t  pad1;
		} keyButtonPointer;
		struct {
			uint32_t window;
			uint16_t x;
			uint16_t y;
			uint16_t width;
			uint16_t height;
			uint16_t count;
			uint16_t pad[7];
		} expose;
		struct {
			uint32_t event;
			uint32_t window;
			uint32_t parent;
			int16_t  x;
			int16_t  y;
			uint16_t width;
			uint16_t height;
			uint16_t borderWidth;
			uint32_t aboveSibling;
			uint8_t  overrideRedirect;
			uint8_t  pad[3];
		} configure;
		struct {
			uint32_t parent;
			uint32_t window;
			int16_t  x;
			int16_t  y;
			uint16_t width;
			uint16_t height;
			uint16_t borderWidth;
			uint16_t valueMask;
			uint32_t sibling;
			uint32_t stackMode;
		} configureRequest;
		struct {
			uint32_t event;
			uint32_t window;
			uint8_t  fromConfigure;
			uint8_t  overrideRedirect;
			uint8_t  pad[18];
		} mapUnmap;
		struct {
			uint32_t parent;
			uint32_t window;
			uint32_t pad[5];
		} mapRequest;
		struct {
			uint32_t event;
			uint32_t window;
			uint32_t parent;
			int16_t  x;
			int16_t  y;
			uint8_t  override;
			uint8_t  pad[11];
		} reparent;
		struct {
			uint32_t window;
			uint32_t atom;
			uint32_t time;
			uint8_t  state;
			uint8_t  pad[15];
		} property;
		struct {
			uint32_t window;
			uint32_t type;
			uint8_t  data8[20];
		} clientMessage;
		struct {
			uint8_t  rotation;
			uint32_t timestamp;
			uint32_t configTimestamp;
			uint32_t root;
			uint32_t window;
			uint16_t sizeID;
			uint16_t subpixelOrder;
			uint16_t widthInPixels;
			uint16_t heightInPixels;
			uint16_t widthInMillimeters;
			uint16_t heightInMillimeters;
		} rrScreenChange;
	} u;
} xEvent;

#endif /* _X11_XPROTO_H_ */
