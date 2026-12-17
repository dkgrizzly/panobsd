/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <string.h>
#include "../common/xdmcp.h"

void xdm_buf_init_wr(XdmBuf *b, uint8_t *backing, size_t cap)
{
	b->data = backing;
	b->len = 0;
	b->cap = cap;
	b->pos = 0;
	b->err = 0;
}

void xdm_buf_init_rd(XdmBuf *b, const uint8_t *data, size_t len)
{
	b->data = (uint8_t *)data;
	b->len = len;
	b->cap = len;
	b->pos = 0;
	b->err = 0;
}

void xdm_wr8(XdmBuf *b, uint8_t v)
{
	if (b->err || b->len + 1u > b->cap) { b->err = 1; return; }
	b->data[b->len++] = v;
}

void xdm_wr16(XdmBuf *b, uint16_t v)
{
	if (b->err || b->len + 2u > b->cap) { b->err = 1; return; }
	b->data[b->len++] = (uint8_t)((v >> 8) & 0xffu);
	b->data[b->len++] = (uint8_t)(v & 0xffu);
}

void xdm_wr32(XdmBuf *b, uint32_t v)
{
	if (b->err || b->len + 4u > b->cap) { b->err = 1; return; }
	b->data[b->len++] = (uint8_t)((v >> 24) & 0xffu);
	b->data[b->len++] = (uint8_t)((v >> 16) & 0xffu);
	b->data[b->len++] = (uint8_t)((v >> 8) & 0xffu);
	b->data[b->len++] = (uint8_t)(v & 0xffu);
}

void xdm_wr_array8(XdmBuf *b, const uint8_t *p, uint16_t len)
{
	xdm_wr16(b, len);
	if (b->err || b->len + len > b->cap) { b->err = 1; return; }
	if (len > 0 && p)
		memcpy(b->data + b->len, p, len);
	b->len += len;
}

void xdm_wr_header(XdmBuf *b, uint16_t opcode)
{
	xdm_wr16(b, XDMCP_VERSION);
	xdm_wr16(b, opcode);
	xdm_wr16(b, 0);
}

void xdm_wr_finish_header(XdmBuf *b)
{
	uint16_t pay;
	if (b->err || b->len < 6u)
		return;
	pay = (uint16_t)(b->len - 6u);
	b->data[4] = (uint8_t)((pay >> 8) & 0xffu);
	b->data[5] = (uint8_t)(pay & 0xffu);
}

uint8_t xdm_rd8(XdmBuf *b)
{
	if (b->err || b->pos + 1u > b->len) { b->err = 1; return 0; }
	return b->data[b->pos++];
}

uint16_t xdm_rd16(XdmBuf *b)
{
	uint16_t v;
	if (b->err || b->pos + 2u > b->len) { b->err = 1; return 0; }
	v = (uint16_t)(((uint16_t)b->data[b->pos] << 8) | b->data[b->pos + 1]);
	b->pos += 2u;
	return v;
}

uint32_t xdm_rd32(XdmBuf *b)
{
	uint32_t v;
	if (b->err || b->pos + 4u > b->len) { b->err = 1; return 0; }
	v = ((uint32_t)b->data[b->pos] << 24) |
	    ((uint32_t)b->data[b->pos + 1] << 16) |
	    ((uint32_t)b->data[b->pos + 2] << 8) |
	    b->data[b->pos + 3];
	b->pos += 4u;
	return v;
}

int xdm_rd_array8(XdmBuf *b, uint8_t *out, size_t max_len, uint16_t *out_len)
{
	uint16_t l = xdm_rd16(b);
	if (b->err || b->pos + l > b->len) { b->err = 1; return -1; }
	if (l > max_len) { b->err = 1; return -1; }
	if (l > 0 && out)
		memcpy(out, b->data + b->pos, l);
	if (out && l < max_len)
		out[l] = '\0';
	b->pos += l;
	if (out_len) *out_len = l;
	return 0;
}

int xdm_rd_header(XdmBuf *b, uint16_t *opcode_out, uint16_t *len_out)
{
	uint16_t ver = xdm_rd16(b);
	uint16_t op  = xdm_rd16(b);
	uint16_t l   = xdm_rd16(b);
	if (b->err || ver != XDMCP_VERSION || b->pos + l > b->len) {
		b->err = 1;
		return -1;
	}
	if (opcode_out) *opcode_out = op;
	if (len_out) *len_out = l;
	return 0;
}
