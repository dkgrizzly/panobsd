/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <stdlib.h>
#include <string.h>
#include "xfbdev_internal.h"

#define X_kbUseExtension   0
#define X_kbSelectEvents   1
#define X_kbGetState       4
#define X_kbGetControls    6
#define X_kbGetMap         8
#define X_kbGetNames      17
#define X_kbPerClientFlags 21

static void k_wr16(uint8_t *p, uint16_t v) { memcpy(p, &v, 2); }
static void k_wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

void xfbdev_xkb_handle(int ci, const uint8_t *req, size_t len)
{
	uint8_t sub = req[1];
	uint8_t rep[96];
	(void)len;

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
		/* No reply */
		break;

	case X_kbGetState:
		rep[1] = 3; /* core keyboard deviceID */
		rep[8] = (uint8_t)(g_kbd_mods & 0xffu);
		rep[9] = (uint8_t)(g_kbd_mods & 0xffu);
		rep[12] = (uint8_t)(g_kbd_mods & 0xffu);
		rep[14] = (uint8_t)((g_kbd_mods | g_ptr_mods) & 0xffu);
		xfbdev_send_pkt(ci, rep);
		break;

	case X_kbGetControls:
		rep[1] = 3;
		k_wr32(rep + 4, 15); /* 32 + 60 = 92 bytes -> length = 15 words */
		k_wr16(rep + 12, 400); /* repeatDelay */
		k_wr16(rep + 14, 40);  /* repeatInterval */
		xfbdev_send_pkt(ci, rep);
		if (g_clients[ci].active && xfbdev_write_all(g_clients[ci].fd, rep + 32, 60) != 0)
			xfbdev_close_client(ci);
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

	case X_kbPerClientFlags:
		rep[1] = 3;
		k_wr32(rep + 8, (len >= 12u) ? (uint32_t)(req[8] | (req[9] << 8)) : 0u);
		xfbdev_send_pkt(ci, rep);
		break;

	default:
		xfbdev_send_pkt(ci, rep);
		break;
	}
}
