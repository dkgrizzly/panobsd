/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <stdlib.h>
#include <string.h>
#include "xfbdev_internal.h"

/* RENDER v0.11 Opcodes & Constants */
#define X_RenderQueryVersion           0
#define X_RenderQueryPictFormats       1
#define X_RenderCreatePicture          4
#define X_RenderChangePicture          5
#define X_RenderSetPictureClipRectangles 6
#define X_RenderFreePicture            7
#define X_RenderComposite              8
#define X_RenderTrapezoids            10
#define X_RenderCreateGlyphSet        17
#define X_RenderFreeGlyphSet          19
#define X_RenderAddGlyphs             20
#define X_RenderFreeGlyphs            22
#define X_RenderCompositeGlyphs8      23
#define X_RenderCompositeGlyphs16     24
#define X_RenderCompositeGlyphs32     25
#define X_RenderFillRectangles        26
#define X_RenderQueryFilters          29
#define X_RenderCreateSolidFill       33

#define PICT_FORMAT_A1       1u
#define PICT_FORMAT_A8       2u
#define PICT_FORMAT_RGB565   3u
#define PICT_FORMAT_XRGB8888 4u
#define PICT_FORMAT_ARGB8888 5u
#define PICT_FORMAT_INDEX8   6u

#define PictOpClear 0
#define PictOpSrc   1
#define PictOpDst   2
#define PictOpOver  3
#define PictOpIn    5
#define PictOpAtop  9

#define MAX_PICTURES   256
#define MAX_GLYPHSETS   32
#define MAX_SET_GLYPHS 256

typedef struct {
	int      active;
	uint32_t id;
	int      owner_cli;
	Drawable drawable;
	uint32_t format;
	uint8_t  is_solid;
	uint8_t  repeat;
	uint32_t solid_argb;
	int16_t  clip_x_org;
	int16_t  clip_y_org;
	SRect   *clip_rects;
	int      nclip_rects;
} SPicture;

typedef struct {
	int      used;
	uint32_t gid;
	uint16_t w, h;
	int16_t  x, y, xoff, yoff;
	uint8_t *data; /* 1 byte per pixel alpha/color or 4 bytes per pixel ARGB */
} SGlyphEntry;

typedef struct {
	int         active;
	uint32_t    id;
	int         owner_cli;
	uint32_t    format;
	SGlyphEntry entries[MAX_SET_GLYPHS];
} SGlyphSet;

static SPicture  g_pics[MAX_PICTURES];
static SGlyphSet g_gsets[MAX_GLYPHSETS];

static uint16_t r_rd16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static int16_t  r_rds16(const uint8_t *p) { int16_t v; memcpy(&v, p, 2); return v; }
static uint32_t r_rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static int32_t  r_rds32(const uint8_t *p) { int32_t v; memcpy(&v, p, 4); return v; }
static void     r_wr16(uint8_t *p, uint16_t v) { memcpy(p, &v, 2); }
static void     r_wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

static SPicture *find_pic(uint32_t id)
{
	int i;
	for (i = 0; i < MAX_PICTURES; i++) {
		if (g_pics[i].active && g_pics[i].id == id)
			return &g_pics[i];
	}
	return NULL;
}

static SGlyphSet *find_gset(uint32_t id)
{
	int i;
	for (i = 0; i < MAX_GLYPHSETS; i++) {
		if (g_gsets[i].active && g_gsets[i].id == id)
			return &g_gsets[i];
	}
	return NULL;
}

static void free_pic_slot(SPicture *p)
{
	free(p->clip_rects);
	memset(p, 0, sizeof(*p));
}

static void free_gset_slot(SGlyphSet *gs)
{
	int j;
	for (j = 0; j < MAX_SET_GLYPHS; j++)
		free(gs->entries[j].data);
	memset(gs, 0, sizeof(*gs));
}

void xfbdev_render_free_client(int ci)
{
	int i;
	for (i = 0; i < MAX_PICTURES; i++) {
		if (g_pics[i].active && g_pics[i].owner_cli == ci)
			free_pic_slot(&g_pics[i]);
	}
	for (i = 0; i < MAX_GLYPHSETS; i++) {
		if (g_gsets[i].active && g_gsets[i].owner_cli == ci)
			free_gset_slot(&g_gsets[i]);
	}
}

void xfbdev_render_reset_all(void)
{
	int i;
	for (i = 0; i < MAX_PICTURES; i++)
		if (g_pics[i].active) free_pic_slot(&g_pics[i]);
	for (i = 0; i < MAX_GLYPHSETS; i++)
		if (g_gsets[i].active) free_gset_slot(&g_gsets[i]);
}

static int pic_clipped(const SPicture *p, int x, int y)
{
	int i;
	if (!p->clip_rects || p->nclip_rects == 0)
		return 1;
	for (i = 0; i < p->nclip_rects; i++) {
		int rx = p->clip_x_org + p->clip_rects[i].x;
		int ry = p->clip_y_org + p->clip_rects[i].y;
		if (x >= rx && y >= ry &&
		    x < rx + (int)p->clip_rects[i].w &&
		    y < ry + (int)p->clip_rects[i].h)
			return 1;
	}
	return 0;
}

static uint32_t pic_sample_argb(const SPicture *p, int x, int y)
{
	uint16_t dw = 0, dh = 0;
	uint8_t dep = 0;
	uint32_t px;

	if (!p)
		return 0xFFFFFFFFu;
	if (p->is_solid)
		return p->solid_argb;
	if (xfbdev_drawable_size(p->drawable, &dw, &dh, &dep) != 0 || dw == 0 || dh == 0)
		return 0u;

	if (p->repeat) {
		x %= (int)dw; if (x < 0) x += (int)dw;
		y %= (int)dh; if (y < 0) y += (int)dh;
	} else if (x < 0 || y < 0 || x >= (int)dw || y >= (int)dh) {
		return 0u;
	}

	px = xfbdev_drawable_get_argb(p->drawable, x, y);
	if (p->format == PICT_FORMAT_A8) {
		uint8_t a = (uint8_t)((px >> 24) & 0xffu);
		return ((uint32_t)a << 24);
	}
	if (p->format == PICT_FORMAT_A1) {
		uint8_t a = (px & 1u) ? 0xffu : 0u;
		return ((uint32_t)a << 24);
	}
	if (p->format == PICT_FORMAT_INDEX8 || p->format == PICT_FORMAT_RGB565 ||
	    p->format == PICT_FORMAT_XRGB8888)
		return px | 0xFF000000u;
	return px;
}

static uint32_t blend_premul(uint8_t op, uint32_t src, uint32_t dst, uint8_t mask_a)
{
	uint32_t sa = (src >> 24) & 0xffu;
	uint32_t sr = (src >> 16) & 0xffu;
	uint32_t sg = (src >> 8)  & 0xffu;
	uint32_t sb = src & 0xffu;

	uint32_t da = (dst >> 24) & 0xffu;
	uint32_t dr = (dst >> 16) & 0xffu;
	uint32_t dg = (dst >> 8)  & 0xffu;
	uint32_t db = dst & 0xffu;

	uint32_t oa, or_, og, ob, inv_sa;

	if (mask_a != 255u) {
		sa = (sa * mask_a + 127u) / 255u;
		sr = (sr * mask_a + 127u) / 255u;
		sg = (sg * mask_a + 127u) / 255u;
		sb = (sb * mask_a + 127u) / 255u;
	}

	switch (op) {
	case PictOpClear:
		return 0u;
	case PictOpSrc:
		oa = sa; or_ = sr; og = sg; ob = sb;
		break;
	case PictOpDst:
		return dst;
	case PictOpIn:
		oa  = (sa * da + 127u) / 255u;
		or_ = (sr * da + 127u) / 255u;
		og  = (sg * da + 127u) / 255u;
		ob  = (sb * da + 127u) / 255u;
		break;
	case PictOpAtop:
		inv_sa = 255u - sa;
		oa  = da;
		or_ = (sr * da + dr * inv_sa + 127u) / 255u;
		og  = (sg * da + dg * inv_sa + 127u) / 255u;
		ob  = (sb * da + db * inv_sa + 127u) / 255u;
		break;
	case PictOpOver:
	default:
		if (sa == 255u) {
			oa = 255u; or_ = sr; og = sg; ob = sb;
		} else if (sa == 0u) {
			return dst;
		} else {
			inv_sa = 255u - sa;
			oa  = sa + (da * inv_sa + 127u) / 255u;
			or_ = sr + (dr * inv_sa + 127u) / 255u;
			og  = sg + (dg * inv_sa + 127u) / 255u;
			ob  = sb + (db * inv_sa + 127u) / 255u;
		}
		break;
	}
	if (oa > 255u) oa = 255u;
	if (or_ > 255u) or_ = 255u;
	if (og > 255u) og = 255u;
	if (ob > 255u) ob = 255u;
	return (oa << 24) | (or_ << 16) | (og << 8) | ob;
}

static void parse_pic_attrs(SPicture *p, uint32_t vmask, const uint32_t *vals, int avail)
{
	int vi = 0, bit;
	for (bit = 0; bit < 14; bit++) {
		uint32_t m = 1u << bit;
		if (!(vmask & m))
			continue;
		if (vi >= avail)
			break;
		if (bit == 0) /* CPRepeat */
			p->repeat = (uint8_t)(vals[vi] != 0);
		vi++;
	}
}

static void handle_query_pict_formats(int ci)
{
	/* 6 xPictFormInfo (28B each) + 1 xPictScreen (8B) + 4 depths (8B + visuals*8B) + 1 subpixel (4B) */
	static const struct {
		uint32_t id;
		uint8_t  type;
		uint8_t  depth;
		uint16_t rs, rm, gs, gm, bs, bm, as, am;
		uint32_t cmap;
	} fmts[6] = {
		{ PICT_FORMAT_A1,       1,  1,  0,    0,  0,    0, 0,    0,  0, 0x01, 0u },
		{ PICT_FORMAT_A8,       1,  8,  0,    0,  0,    0, 0,    0,  0, 0xff, 0u },
		{ PICT_FORMAT_RGB565,   1, 16, 11, 0x1f,  5, 0x3f, 0, 0x1f,  0,    0, 0u },
		{ PICT_FORMAT_XRGB8888, 1, 24, 16, 0xff,  8, 0xff, 0, 0xff,  0,    0, 0u },
		{ PICT_FORMAT_ARGB8888, 1, 32, 16, 0xff,  8, 0xff, 0, 0xff, 24, 0xff, 0u },
		{ PICT_FORMAT_INDEX8,   0,  8,  0,    0,  0,    0, 0,    0,  0,    0, 0x20u },
	};
	uint8_t rep[32];
	uint8_t *extra, *p;
	size_t extra_bytes;
	uint8_t scr_depth = (g_scr_bpp == 32) ? 24 : g_scr_bpp;
	uint32_t scr_fmt = (g_scr_bpp == 32) ? PICT_FORMAT_XRGB8888 :
	    ((g_scr_bpp == 8) ? PICT_FORMAT_INDEX8 : PICT_FORMAT_RGB565);
	int i;

	/* Total extra: 6*28 (168) + 8 (screen) + 4*8 (depths) + 1*8 (1 visual on screen depth) + 4 (subpixel) = 212 */
	extra_bytes = 6u * 28u + 8u + 4u * 8u + 8u + 4u;
	memset(rep, 0, sizeof(rep));
	rep[0] = 1;
	r_wr16(rep + 2, g_clients[ci].seq);
	r_wr32(rep + 4, (uint32_t)(extra_bytes / 4u));
	r_wr32(rep + 8, 6);  /* numFormats */
	r_wr32(rep + 12, 1); /* numScreens */
	r_wr32(rep + 16, 4); /* numDepths */
	r_wr32(rep + 20, 1); /* numVisuals */
	r_wr32(rep + 24, 1); /* numSubpixel */
	xfbdev_send_pkt(ci, rep);

	extra = (uint8_t *)calloc(1, extra_bytes);
	if (!extra)
		return;
	p = extra;
	for (i = 0; i < 6; i++) {
		r_wr32(p + 0, fmts[i].id);
		p[4] = fmts[i].type;
		p[5] = fmts[i].depth;
		r_wr16(p + 8, fmts[i].rs);
		r_wr16(p + 10, fmts[i].rm);
		r_wr16(p + 12, fmts[i].gs);
		r_wr16(p + 14, fmts[i].gm);
		r_wr16(p + 16, fmts[i].bs);
		r_wr16(p + 18, fmts[i].bm);
		r_wr16(p + 20, fmts[i].as);
		r_wr16(p + 22, fmts[i].am);
		r_wr32(p + 24, fmts[i].cmap);
		p += 28;
	}
	/* xPictScreen */
	r_wr32(p + 0, 4);       /* numDepths */
	r_wr32(p + 4, scr_fmt); /* fallback */
	p += 8;

	/* Depth 1, 8, 32 (0 visuals) + Screen depth (16 or 24, 1 visual 0x21) */
	{
		uint8_t depths[4] = { 1, 8, 16, 32 };
		if (scr_depth == 24) depths[2] = 24;
		for (i = 0; i < 4; i++) {
			uint16_t nvis = (depths[i] == scr_depth) ? 1 : 0;
			p[0] = depths[i];
			r_wr16(p + 2, nvis);
			p += 8;
			if (nvis) {
				r_wr32(p + 0, 0x21u);
				r_wr32(p + 4, scr_fmt);
				p += 8;
			}
		}
	}
	r_wr32(p, 0); /* SubPixelUnknown */

	if (g_clients[ci].active && xfbdev_write_all(g_clients[ci].fd, extra, extra_bytes) != 0)
		xfbdev_close_client(ci);
	free(extra);
}

static void render_composite_glyphs(int ci, uint8_t op, uint32_t src_id, uint32_t dst_id,
    uint32_t gset_id, int16_t x_src, int16_t y_src, const uint8_t *elts, size_t elen, int char_sz)
{
	SPicture *src = find_pic(src_id);
	SPicture *dst = find_pic(dst_id);
	SGlyphSet *gs = find_gset(gset_id);
	uint16_t dw = 0, dh = 0;
	uint8_t ddep = 0;
	int pen_x = 0, pen_y = 0;
	int solid_src = 0, solid_opaque = 0;
	uint32_t solid_argb = 0u, solid_px = 0u;
	size_t off = 0;
	(void)ci; (void)x_src; (void)y_src;

	if (!src || !dst || !gs || xfbdev_drawable_size(dst->drawable, &dw, &dh, &ddep) != 0)
		return;

	solid_src = src->is_solid;
	if (solid_src) {
		solid_argb = src->solid_argb;
		if (((solid_argb >> 24) & 0xffu) == 255u) {
			solid_opaque = 1;
			solid_px = xfbdev_argb_to_pixel(
			    (uint8_t)((solid_argb >> 16) & 0xffu),
			    (uint8_t)((solid_argb >> 8) & 0xffu),
			    (uint8_t)(solid_argb & 0xffu), ddep);
		}
	}

	while (off + 8u <= elen) {
		uint8_t cnt = elts[off];
		int16_t dx = r_rds16(elts + off + 4);
		int16_t dy = r_rds16(elts + off + 6);
		off += 8u;
		if (cnt == 255u) {
			if (off + 4u > elen) break;
			gset_id = r_rd32(elts + off);
			gs = find_gset(gset_id);
			off += 4u;
			continue;
		}
		pen_x += dx;
		pen_y += dy;
		if (!gs)
			break;
		for (uint8_t k = 0; k < cnt && off + (size_t)char_sz <= elen; k++) {
			uint32_t gid = 0;
			int j;
			SGlyphEntry *ge = NULL;
			if (char_sz == 1) gid = elts[off];
			else if (char_sz == 2) gid = r_rd16(elts + off);
			else gid = r_rd32(elts + off);
			off += (size_t)char_sz;

			for (j = 0; j < MAX_SET_GLYPHS; j++) {
				if (gs->entries[j].used && gs->entries[j].gid == gid) {
					ge = &gs->entries[j];
					break;
				}
			}
			if (ge && ge->data) {
				int gx0 = pen_x - ge->x;
				int gy0 = pen_y - ge->y;
				for (uint16_t ry = 0; ry < ge->h; ry++) {
					int dy_p = gy0 + ry;
					if (dy_p < 0 || dy_p >= (int)dh) continue;
					for (uint16_t rx = 0; rx < ge->w; rx++) {
						int dx_p = gx0 + rx;
						uint8_t alpha;
						uint32_t sv, dv, out;
						if (dx_p < 0 || dx_p >= (int)dw || !pic_clipped(dst, dx_p, dy_p))
							continue;
						alpha = ge->data[ry * ge->w + rx];
						if (alpha == 0)
							continue;
						if (solid_opaque && alpha == 255u &&
						    (op == PictOpOver || op == PictOpSrc)) {
							xfbdev_fill_rect(dst->drawable, dx_p, dy_p, 1, 1, solid_px);
							continue;
						}
						sv = solid_src ? solid_argb : pic_sample_argb(src, dx_p, dy_p);
						dv = xfbdev_drawable_get_argb(dst->drawable, dx_p, dy_p);
						out = blend_premul(op, sv, dv, alpha);
						xfbdev_drawable_put_argb(dst->drawable, dx_p, dy_p, out);
					}
				}
			}
			if (ge) {
				pen_x += ge->xoff;
				pen_y += ge->yoff;
			}
		}
		off = (off + 3u) & ~3u;
	}
}

void xfbdev_render_handle(int ci, const uint8_t *req, size_t len)
{
	uint8_t sub = req[1];
	uint8_t rep[32];

	switch (sub) {
	case X_RenderQueryVersion:
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		r_wr16(rep + 2, g_clients[ci].seq);
		r_wr32(rep + 8, 0);
		r_wr32(rep + 12, 11);
		xfbdev_send_pkt(ci, rep);
		break;

	case X_RenderQueryPictFormats:
		handle_query_pict_formats(ci);
		break;

	case X_RenderCreatePicture: {
		uint32_t pid, drw, fmt, vmask;
		int slot = -1, i;
		if (len < 20u) break;
		pid = r_rd32(req + 4);
		drw = r_rd32(req + 8);
		fmt = r_rd32(req + 12);
		vmask = r_rd32(req + 16);
		for (i = 0; i < MAX_PICTURES; i++) {
			if (!g_pics[i].active) { slot = i; break; }
		}
		if (slot >= 0) {
			memset(&g_pics[slot], 0, sizeof(SPicture));
			g_pics[slot].active = 1;
			g_pics[slot].id = pid;
			g_pics[slot].owner_cli = ci;
			g_pics[slot].drawable = drw;
			g_pics[slot].format = fmt;
			if (len > 20u)
				parse_pic_attrs(&g_pics[slot], vmask,
				    (const uint32_t *)(req + 20), (int)((len - 20u) / 4u));
		}
		break;
	}

	case X_RenderChangePicture: {
		SPicture *p;
		if (len < 12u) break;
		p = find_pic(r_rd32(req + 4));
		if (p && len > 12u)
			parse_pic_attrs(p, r_rd32(req + 8),
			    (const uint32_t *)(req + 12), (int)((len - 12u) / 4u));
		break;
	}

	case X_RenderSetPictureClipRectangles: {
		SPicture *p;
		int n, i;
		if (len < 12u) break;
		p = find_pic(r_rd32(req + 4));
		if (!p) break;
		p->clip_x_org = r_rds16(req + 8);
		p->clip_y_org = r_rds16(req + 10);
		n = (int)((len - 12u) / 8u);
		if (n > MAX_CLIP_RECTS) n = MAX_CLIP_RECTS;
		free(p->clip_rects);
		p->clip_rects = NULL;
		p->nclip_rects = 0;
		if (n > 0) {
			p->clip_rects = (SRect *)malloc((size_t)n * sizeof(SRect));
			if (p->clip_rects) {
				for (i = 0; i < n; i++) {
					const uint8_t *rp = req + 12u + (size_t)i * 8u;
					p->clip_rects[i].x = r_rds16(rp + 0);
					p->clip_rects[i].y = r_rds16(rp + 2);
					p->clip_rects[i].w = r_rd16(rp + 4);
					p->clip_rects[i].h = r_rd16(rp + 6);
				}
				p->nclip_rects = n;
			}
		}
		break;
	}

	case X_RenderFreePicture: {
		SPicture *p = (len >= 8u) ? find_pic(r_rd32(req + 4)) : NULL;
		if (p) free_pic_slot(p);
		break;
	}

	case X_RenderCreateSolidFill: {
		int slot = -1, i;
		uint16_t r16, g16, b16, a16;
		if (len < 16u) break;
		for (i = 0; i < MAX_PICTURES; i++) {
			if (!g_pics[i].active) { slot = i; break; }
		}
		if (slot >= 0) {
			r16 = r_rd16(req + 8);
			g16 = r_rd16(req + 10);
			b16 = r_rd16(req + 12);
			a16 = r_rd16(req + 14);
			memset(&g_pics[slot], 0, sizeof(SPicture));
			g_pics[slot].active = 1;
			g_pics[slot].id = r_rd32(req + 4);
			g_pics[slot].owner_cli = ci;
			g_pics[slot].is_solid = 1;
			g_pics[slot].format = PICT_FORMAT_ARGB8888;
			g_pics[slot].solid_argb =
			    (((uint32_t)(a16 >> 8)) << 24) |
			    (((uint32_t)(r16 >> 8)) << 16) |
			    (((uint32_t)(g16 >> 8)) << 8)  |
			    ((uint32_t)(b16 >> 8));
		}
		break;
	}

	case X_RenderComposite: {
		SPicture *src, *msk, *dst;
		uint8_t op;
		int16_t sx, sy, mx, my, dx, dy;
		uint16_t w, h, dw = 0, dh = 0;
		uint8_t ddep = 0;
		int ry, rx;

		if (len < 36u) break;
		op  = req[4];
		src = find_pic(r_rd32(req + 8));
		msk = r_rd32(req + 12) ? find_pic(r_rd32(req + 12)) : NULL;
		dst = find_pic(r_rd32(req + 16));
		if (!src || !dst || xfbdev_drawable_size(dst->drawable, &dw, &dh, &ddep) != 0)
			break;
		sx = r_rds16(req + 20);
		sy = r_rds16(req + 22);
		mx = r_rds16(req + 24);
		my = r_rds16(req + 26);
		dx = r_rds16(req + 28);
		dy = r_rds16(req + 30);
		w  = r_rd16(req + 32);
		h  = r_rd16(req + 34);

		if (src->is_solid && !msk && (!dst->clip_rects || dst->nclip_rects == 0)) {
			uint32_t argb = src->solid_argb;
			uint8_t sa = (uint8_t)((argb >> 24) & 0xffu);
			if (op == PictOpOver && sa == 0u)
				break;
			if (op == PictOpClear || op == PictOpSrc || (op == PictOpOver && sa == 255u)) {
				uint32_t px = (op == PictOpClear) ? 0u : xfbdev_argb_to_pixel(
				    (uint8_t)((argb >> 16) & 0xffu),
				    (uint8_t)((argb >> 8) & 0xffu),
				    (uint8_t)(argb & 0xffu), ddep);
				xfbdev_fill_rect(dst->drawable, dx, dy, (int)w, (int)h, px);
				break;
			}
		}

		for (ry = 0; ry < (int)h; ry++) {
			int py = dy + ry;
			if (py < 0 || py >= (int)dh) continue;
			for (rx = 0; rx < (int)w; rx++) {
				int px = dx + rx;
				uint32_t sv, dv, out;
				uint8_t ma = 255u;
				if (px < 0 || px >= (int)dw || !pic_clipped(dst, px, py))
					continue;
				sv = pic_sample_argb(src, sx + rx, sy + ry);
				if (msk)
					ma = (uint8_t)(pic_sample_argb(msk, mx + rx, my + ry) >> 24);
				dv = xfbdev_drawable_get_argb(dst->drawable, px, py);
				out = blend_premul(op, sv, dv, ma);
				xfbdev_drawable_put_argb(dst->drawable, px, py, out);
			}
		}
		break;
	}

	case X_RenderFillRectangles: {
		uint8_t op;
		SPicture *dst;
		uint16_t dw = 0, dh = 0;
		uint8_t ddep = 0;
		uint32_t argb;
		int n, i;

		if (len < 20u) break;
		op  = req[4];
		dst = find_pic(r_rd32(req + 8));
		if (!dst || xfbdev_drawable_size(dst->drawable, &dw, &dh, &ddep) != 0)
			break;
		argb = (((uint32_t)(r_rd16(req + 18) >> 8)) << 24) |
		       (((uint32_t)(r_rd16(req + 12) >> 8)) << 16) |
		       (((uint32_t)(r_rd16(req + 14) >> 8)) << 8)  |
		       ((uint32_t)(r_rd16(req + 16) >> 8));
		n = (int)((len - 20u) / 8u);
		if ((!dst->clip_rects || dst->nclip_rects == 0) &&
		    (op == PictOpClear || op == PictOpSrc ||
		    (op == PictOpOver && ((argb >> 24) & 0xffu) == 255u))) {
			uint32_t px = (op == PictOpClear) ? 0u : xfbdev_argb_to_pixel(
			    (uint8_t)((argb >> 16) & 0xffu),
			    (uint8_t)((argb >> 8) & 0xffu),
			    (uint8_t)(argb & 0xffu), ddep);
			for (i = 0; i < n; i++) {
				const uint8_t *rp = req + 20u + (size_t)i * 8u;
				xfbdev_fill_rect(dst->drawable, r_rds16(rp + 0), r_rds16(rp + 2),
				    (int)r_rd16(rp + 4), (int)r_rd16(rp + 6), px);
			}
			break;
		}
		for (i = 0; i < n; i++) {
			const uint8_t *rp = req + 20u + (size_t)i * 8u;
			int16_t rx0 = r_rds16(rp + 0), ry0 = r_rds16(rp + 2);
			uint16_t rw = r_rd16(rp + 4), rh = r_rd16(rp + 6);
			int y, x;
			for (y = ry0; y < ry0 + (int)rh; y++) {
				if (y < 0 || y >= (int)dh) continue;
				for (x = rx0; x < rx0 + (int)rw; x++) {
					uint32_t dv, out;
					if (x < 0 || x >= (int)dw || !pic_clipped(dst, x, y))
						continue;
					dv = xfbdev_drawable_get_argb(dst->drawable, x, y);
					out = blend_premul(op, argb, dv, 255u);
					xfbdev_drawable_put_argb(dst->drawable, x, y, out);
				}
			}
		}
		break;
	}

	case X_RenderTrapezoids: {
		uint8_t op;
		SPicture *src, *dst;
		int16_t sx0, sy0;
		uint16_t dw = 0, dh = 0;
		uint8_t ddep = 0;
		int n, i;

		if (len < 24u) break;
		op  = req[4];
		src = find_pic(r_rd32(req + 8));
		dst = find_pic(r_rd32(req + 12));
		if (!src || !dst || xfbdev_drawable_size(dst->drawable, &dw, &dh, &ddep) != 0)
			break;
		sx0 = r_rds16(req + 20);
		sy0 = r_rds16(req + 22);
		n = (int)((len - 24u) / 40u);
		for (i = 0; i < n; i++) {
			const uint8_t *tp = req + 24u + (size_t)i * 40u;
			int32_t top = r_rds32(tp + 0), bot = r_rds32(tp + 4);
			int32_t lp1x = r_rds32(tp + 8),  lp1y = r_rds32(tp + 12);
			int32_t lp2x = r_rds32(tp + 16), lp2y = r_rds32(tp + 20);
			int32_t rp1x = r_rds32(tp + 24), rp1y = r_rds32(tp + 28);
			int32_t rp2x = r_rds32(tp + 32), rp2y = r_rds32(tp + 36);
			int y0 = top >> 16, y1 = (bot + 65535) >> 16;
			int y;
			if (y0 < 0) y0 = 0;
			if (y1 > (int)dh) y1 = (int)dh;
			for (y = y0; y < y1; y++) {
				int32_t yfx = (y << 16) + 32768;
				int32_t ldx = lp2x - lp1x, ldy = lp2y - lp1y;
				int32_t rdx = rp2x - rp1x, rdy = rp2y - rp1y;
				int xl, xr, x;
				if (yfx < top || yfx > bot) continue;
				xl = (ldy != 0) ? (int)((lp1x + ((int64_t)(yfx - lp1y) * ldx) / ldy) >> 16) : (lp1x >> 16);
				xr = (rdy != 0) ? (int)((rp1x + ((int64_t)(yfx - rp1y) * rdx) / rdy) >> 16) : (rp1x >> 16);
				if (xl > xr) { int t = xl; xl = xr; xr = t; }
				if (xl < 0) xl = 0;
				if (xr > (int)dw) xr = (int)dw;
				for (x = xl; x < xr; x++) {
					uint32_t sv, dv, out;
					if (!pic_clipped(dst, x, y)) continue;
					sv = pic_sample_argb(src, sx0 + x, sy0 + y);
					dv = xfbdev_drawable_get_argb(dst->drawable, x, y);
					out = blend_premul(op, sv, dv, 255u);
					xfbdev_drawable_put_argb(dst->drawable, x, y, out);
				}
			}
		}
		break;
	}

	case X_RenderCreateGlyphSet: {
		int i;
		if (len < 12u) break;
		for (i = 0; i < MAX_GLYPHSETS; i++) {
			if (!g_gsets[i].active) {
				memset(&g_gsets[i], 0, sizeof(SGlyphSet));
				g_gsets[i].active = 1;
				g_gsets[i].id = r_rd32(req + 4);
				g_gsets[i].owner_cli = ci;
				g_gsets[i].format = r_rd32(req + 8);
				break;
			}
		}
		break;
	}

	case X_RenderFreeGlyphSet: {
		SGlyphSet *gs = (len >= 8u) ? find_gset(r_rd32(req + 4)) : NULL;
		if (gs) free_gset_slot(gs);
		break;
	}

	case X_RenderAddGlyphs: {
		SGlyphSet *gs;
		uint32_t ng, i;
		size_t info_off, bmp_off;
		if (len < 12u) break;
		gs = find_gset(r_rd32(req + 4));
		ng = r_rd32(req + 8);
		if (!gs || ng > 256u) break;
		info_off = 12u + (size_t)ng * 4u;
		bmp_off = info_off + (size_t)ng * 12u;
		if (bmp_off > len) break;
		for (i = 0; i < ng; i++) {
			uint32_t gid = r_rd32(req + 12u + i * 4u);
			const uint8_t *gi = req + info_off + i * 12u;
			uint16_t w = r_rd16(gi + 0), h = r_rd16(gi + 2);
			int16_t x = r_rds16(gi + 4), y = r_rds16(gi + 6);
			int16_t xo = r_rds16(gi + 8), yo = r_rds16(gi + 10);
			size_t row_pad = ((size_t)w + 3u) & ~3u;
			size_t bsz = row_pad * (size_t)h;
			int j, slot = -1;
			if (bmp_off + bsz > len) break;
			for (j = 0; j < MAX_SET_GLYPHS; j++) {
				if (gs->entries[j].used && gs->entries[j].gid == gid) { slot = j; break; }
				if (!gs->entries[j].used && slot < 0) slot = j;
			}
			if (slot >= 0) {
				SGlyphEntry *ge = &gs->entries[slot];
				free(ge->data);
				ge->used = 1;
				ge->gid = gid;
				ge->w = w; ge->h = h;
				ge->x = x; ge->y = y;
				ge->xoff = xo; ge->yoff = yo;
				ge->data = (uint8_t *)malloc((size_t)(w ? w : 1) * (size_t)(h ? h : 1));
				if (ge->data) {
					for (uint16_t ry = 0; ry < h; ry++)
						memcpy(ge->data + ry * w, req + bmp_off + ry * row_pad, w);
				}
			}
			bmp_off += bsz;
		}
		break;
	}

	case X_RenderCompositeGlyphs8:
	case X_RenderCompositeGlyphs16:
	case X_RenderCompositeGlyphs32: {
		if (len < 28u) break;
		render_composite_glyphs(ci, req[4], r_rd32(req + 8), r_rd32(req + 12),
		    r_rd32(req + 20), r_rds16(req + 24), r_rds16(req + 26),
		    req + 28u, len - 28u,
		    (sub == X_RenderCompositeGlyphs8) ? 1 : ((sub == X_RenderCompositeGlyphs16) ? 2 : 4));
		break;
	}

	case X_RenderQueryFilters:
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		r_wr16(rep + 2, g_clients[ci].seq);
		xfbdev_send_pkt(ci, rep);
		break;

	default:
		break;
	}
}
