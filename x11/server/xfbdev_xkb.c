/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <stdlib.h>
#include <string.h>
#include "xfbdev_internal.h"

#define X_kbUseExtension        0
#define X_kbSelectEvents        1
#define X_kbBell                3
#define X_kbGetState            4
#define X_kbLatchLockState      5
#define X_kbGetControls         6
#define X_kbSetControls         7
#define X_kbGetMap              8
#define X_kbSetMap              9
#define X_kbGetCompatMap       10
#define X_kbSetCompatMap       11
#define X_kbGetIndicatorState  12
#define X_kbGetIndicatorMap    13
#define X_kbSetIndicatorMap    14
#define X_kbGetNamedIndicator  15
#define X_kbSetNamedIndicator  16
#define X_kbGetNames           17
#define X_kbSetNames           18
#define X_kbGetGeometry        19
#define X_kbSetGeometry        20
#define X_kbPerClientFlags     21
#define X_kbListComponents     22
#define X_kbGetKbdByName       23
#define X_kbGetDeviceInfo      24
#define X_kbSetDeviceInfo      25
#define X_kbSetDebuggingFlags 101

static uint16_t k_rd16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static uint32_t k_rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static void k_wr16(uint8_t *p, uint16_t v) { memcpy(p, &v, 2); }
static void k_wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

static uint16_t g_xkb_repeat_delay = 400;
static uint16_t g_xkb_repeat_interval = 40;
static uint32_t g_xkb_enabled_ctrls = 1u; /* XkbRepeatKeysMask */

void xfbdev_xkb_handle(int ci, const uint8_t *req, size_t len)
{
	uint8_t sub = req[1];
	uint8_t rep[96];

	memset(rep, 0, sizeof(rep));
	rep[0] = 1;
	k_wr16(rep + 2, g_clients[ci].seq);

	switch (sub) {
	case X_kbUseExtension:
		rep[1] = 1; /* supported */
		k_wr16(rep + 8, 1);  /* serverMajor */
		k_wr16(rep + 10, 0); /* serverMinor */
		xfbdev_send_pkt(ci, rep);
		break;

	case X_kbSelectEvents:
	case X_kbBell:
	case X_kbLatchLockState:
	case X_kbSetMap:
	case X_kbSetCompatMap:
	case X_kbSetIndicatorMap:
	case X_kbSetNamedIndicator:
	case X_kbSetNames:
	case X_kbSetGeometry:
	case X_kbSetDeviceInfo:
		/* No reply */
		break;

	case X_kbGetState: {
		uint8_t km = (uint8_t)(g_kbd_mods & 0xffu);
		rep[1] = 3; /* core keyboard deviceID */
		rep[8] = km;  /* mods */
		rep[9] = km;  /* baseMods */
		rep[18] = km; /* compatState */
		rep[19] = km; /* grabMods */
		rep[20] = km; /* compatGrabMods */
		rep[21] = km; /* lookupMods */
		rep[22] = km; /* compatLookupMods */
		k_wr16(rep + 24, (uint16_t)(g_ptr_mods & 0xff00u)); /* ptrBtnState */
		xfbdev_send_pkt(ci, rep);
		break;
	}

	case X_kbGetControls:
		rep[1] = 3;
		k_wr32(rep + 4, 15); /* 32 + 60 = 92 bytes -> length = 15 words */
		rep[8] = 1;          /* mkDfltBtn */
		rep[9] = 1;          /* numGroups */
		k_wr16(rep + 20, g_xkb_repeat_delay);
		k_wr16(rep + 22, g_xkb_repeat_interval ? g_xkb_repeat_interval : 40u);
		k_wr32(rep + 56, g_xkb_enabled_ctrls);
		memset(rep + 60, 0xff, 32); /* perKeyRepeat[32] */
		xfbdev_send_pkt(ci, rep);
		if (g_clients[ci].active && xfbdev_write_all(g_clients[ci].fd, rep + 32, 60) != 0)
			xfbdev_close_client(ci);
		break;

	case X_kbSetControls:
		if (len >= 40u) {
			uint32_t affect_en = k_rd32(req + 24);
			uint32_t en = k_rd32(req + 28);
			uint32_t change = k_rd32(req + 32);
			g_xkb_enabled_ctrls = (g_xkb_enabled_ctrls & ~affect_en) | (en & affect_en);
			if (change & 1u) {
				uint16_t rd = k_rd16(req + 36);
				uint16_t ri = k_rd16(req + 38);
				if (rd > 0) g_xkb_repeat_delay = rd;
				if (ri > 0) g_xkb_repeat_interval = ri;
			}
		}
		break;

	case X_kbGetMap:
		/* Minimal valid XkbGetMapReply (40 bytes fixed header with 8B extra) */
		rep[1] = 3;
		k_wr32(rep + 4, 2);   /* 8 extra bytes */
		rep[10] = 8;          /* minKeyCode */
		rep[11] = 255;        /* maxKeyCode */
		rep[18] = 8;          /* firstKeySym */
		rep[19] = 0;          /* nKeySyms */
		xfbdev_send_pkt(ci, rep);
		if (g_clients[ci].active && xfbdev_write_all(g_clients[ci].fd, rep + 32, 8) != 0)
			xfbdev_close_client(ci);
		break;

	case X_kbGetNames:
		rep[1] = 3;
		k_wr32(rep + 4, 0);
		rep[12] = 8;   /* minKeyCode */
		rep[13] = 255; /* maxKeyCode */
		xfbdev_send_pkt(ci, rep);
		break;

	case X_kbPerClientFlags: {
		uint32_t sup = (len >= 12u) ? k_rd32(req + 8) : 0u;
		uint32_t val = (len >= 16u) ? k_rd32(req + 12) : 0u;
		rep[1] = 3;
		k_wr32(rep + 8, sup);
		k_wr32(rep + 12, val);
		xfbdev_send_pkt(ci, rep);
		break;
	}

	case X_kbGetCompatMap:
	case X_kbGetIndicatorState:
	case X_kbGetIndicatorMap:
	case X_kbGetNamedIndicator:
	case X_kbGetGeometry:
	case X_kbListComponents:
	case X_kbGetKbdByName:
	case X_kbGetDeviceInfo:
	case X_kbSetDebuggingFlags:
		rep[1] = 3;
		xfbdev_send_pkt(ci, rep);
		break;

	default:
		break;
	}
}
