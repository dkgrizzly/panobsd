/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */
#ifndef _X11_FONTS_XFS_PROTO_H_
#define _X11_FONTS_XFS_PROTO_H_

#include <stdint.h>

#define FS_DEFAULT_PORT        7100
#define FS_MAJOR_VERSION       2
#define FS_MINOR_VERSION       0

/* Request major opcodes (X Font Service Protocol v2) */
#define FS_Noop                0
#define FS_ListExtensions      1
#define FS_QueryExtension      2
#define FS_ListCatalogues      5
#define FS_ListFonts           13
#define FS_ListFontsWithXInfo  14
#define FS_OpenBitmapFont      15
#define FS_QueryXInfo          16
#define FS_QueryXExtents8      17
#define FS_QueryXExtents16     18
#define FS_QueryXBitmaps8      19
#define FS_QueryXBitmaps16     20
#define FS_CloseFont           21

/* Reply / error discriminators */
#define FS_Reply               0
#define FS_Error               1

#define FSBitmapFormatMaskByte      (1u << 0)
#define FSBitmapFormatMaskBit       (1u << 1)
#define FSBitmapFormatMaskScanlineUnit (1u << 2)
#define FSBitmapFormatMaskScanlinePad  (1u << 3)
#define FSBitmapFormatByteOrderMSB  (1u << 0)
#define FSBitmapFormatBitOrderMSB   (1u << 1)
#define FSBitmapFormatScanlinePad8  (0u << 6)
#define FS_CANONICAL_FORMAT (FSBitmapFormatByteOrderMSB | FSBitmapFormatBitOrderMSB | FSBitmapFormatScanlinePad8)

/* Wire helper APIs for Xfbdev XFS client pool */
int       xfs_parse_spec(const char *spec, char *host_out, size_t hcap, int *port_out);
int       xfs_list_fonts(const char *spec, const char *pattern, int max_names, XFontNameList *out);
XFontObj *xfs_open_font(const char *spec, const char *name);
void      xfs_client_close_all(void);

#endif /* _X11_FONTS_XFS_PROTO_H_ */
