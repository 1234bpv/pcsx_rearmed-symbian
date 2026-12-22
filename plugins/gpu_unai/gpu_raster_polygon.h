/***************************************************************************
*   Copyright (C) 2010 PCSX4ALL Team                                      *
*   Copyright (C) 2010 Unai                                               *
*                                                                         *
*   This program is free software; you can redistribute it and/or modify  *
*   it under the terms of the GNU General Public License as published by  *
*   the Free Software Foundation; either version 2 of the License, or     *
*   (at your option) any later version.                                   *
*                                                                         *
*   This program is distributed in the hope that it will be useful,       *
*   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
*   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
*   GNU General Public License for more details.                          *
*                                                                         *
*   You should have received a copy of the GNU General Public License     *
*   along with this program; if not, write to the                         *
*   Free Software Foundation, Inc.,                                       *
*   51 Franklin Street, Fifth Floor, Boston, MA 02111-1307 USA.           *
***************************************************************************/

#ifndef __GPU_UNAI_GPU_RASTER_POLYGON_H__
#define __GPU_UNAI_GPU_RASTER_POLYGON_H__

//senquack - NOTE: GPU Unai poly routines have been rewritten/adapted
// from DrHell routines to fix multiple issues. See README_senquack.txt

///////////////////////////////////////////////////////////////////////////////
// Shared poly vertex buffer, able to handle 3 or 4-pt polys of any type.
///////////////////////////////////////////////////////////////////////////////

struct PolyVertex {
	s32 x, y; // Sign-extended 11-bit X,Y coords
	union {
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
		struct { u8 pad[2], v, u; } tex; // Texture coords (if used)
#else
		struct { u8 u, v, pad[2]; } tex; // Texture coords (if used)
#endif
		u32 tex_word;
	};
	union {
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
		struct { u8 pad, b, g, r; } col; // 24-bit RGB color (if used)
#else
		struct { u8 r, g, b, pad; } col; // 24-bit RGB color (if used)
#endif
		u32 col_word;
	};
};

enum PolyAttribute {
	POLYATTR_TEXTURE = (1 << 0),
	POLYATTR_GOURAUD = (1 << 1)
};

enum PolyType {
	POLYTYPE_F  = 0,
	POLYTYPE_FT = (POLYATTR_TEXTURE),
	POLYTYPE_G  = (POLYATTR_GOURAUD),
	POLYTYPE_GT = (POLYATTR_TEXTURE | POLYATTR_GOURAUD)
};

///////////////////////////////////////////////////////////////////////////////
// polyInitVertexBuffer()
// Fills vbuf[] array with data from any type of poly draw-command packet.
///////////////////////////////////////////////////////////////////////////////
static void polyInitVertexBuffer(PolyVertex *vbuf, const PtrUnion packet, PolyType ptype, u32 is_quad)
{
	bool texturing = ptype & POLYATTR_TEXTURE;
	bool gouraud   = ptype & POLYATTR_GOURAUD;

	int vert_stride = 1; // Stride of vertices in cmd packet, in 32-bit words
	if (texturing)
		vert_stride++;
	if (gouraud)
		vert_stride++;

	int num_verts = (is_quad) ? 4 : 3;
	le32_t *ptr;

	// X,Y coords
	ptr = &packet.U4[1];
	for (int i=0;  i < num_verts; ++i, ptr += vert_stride) {
		u32 coords = le32_to_u32(*ptr);
		vbuf[i].x = GPU_EXPANDSIGN(coords);
		vbuf[i].y = GPU_EXPANDSIGN(coords >> 16);
	}

	// U,V texture coords (if applicable)
	if (texturing) {
		ptr = &packet.U4[2];
		for (int i=0;  i < num_verts; ++i, ptr += vert_stride)
			vbuf[i].tex_word = le32_to_u32(*ptr);
	}

	// Colors (if applicable)
	if (gouraud) {
		ptr = &packet.U4[0];
		for (int i=0;  i < num_verts; ++i, ptr += vert_stride)
			vbuf[i].col_word = le32_to_u32(*ptr);
	}
}

///////////////////////////////////////////////////////////////////////////////
//  Helper functions to determine which vertex in a 2 or 3 vertex array
//   has the highest/lowest X/Y coordinate.
//   Note: the comparison logic is such that, given a set of vertices with
//    identical values for a given coordinate, a different index will be
//    returned from vertIdxOfLeast..() than a call to vertIdxOfHighest..().
//    This ensures that, during the vertex-ordering phase of rasterization,
//    all three vertices remain unique.
///////////////////////////////////////////////////////////////////////////////

template<typename T>
static inline int vertIdxOfLeastXCoord2(const T *Tptr)
{
	return (Tptr[0].x <= Tptr[1].x) ? 0 : 1;
}

template<typename T>
static inline int vertIdxOfLeastXCoord3(const T *Tptr)
{
	int least_of_v0_v1 = vertIdxOfLeastXCoord2(Tptr);
	return (Tptr[least_of_v0_v1].x <= Tptr[2].x) ? least_of_v0_v1 : 2;
}

template<typename T>
static inline int vertIdxOfLeastYCoord2(const T *Tptr)
{
	return (Tptr[0].y <= Tptr[1].y) ? 0 : 1;
}

template<typename T>
static inline int vertIdxOfLeastYCoord3(const T *Tptr)
{
	int least_of_v0_v1 = vertIdxOfLeastYCoord2(Tptr);
	return (Tptr[least_of_v0_v1].y <= Tptr[2].y) ? least_of_v0_v1 : 2;
}

template<typename T>
static inline int vertIdxOfHighestXCoord2(const T *Tptr)
{
	return (Tptr[1].x >= Tptr[0].x) ? 1 : 0;
}

template<typename T>
static inline int vertIdxOfHighestXCoord3(const T *Tptr)
{
	int highest_of_v0_v1 = vertIdxOfHighestXCoord2(Tptr);
	return (Tptr[2].x >= Tptr[highest_of_v0_v1].x) ? 2 : highest_of_v0_v1;
}

template<typename T>
static inline int vertIdxOfHighestYCoord2(const T *Tptr)
{
	return (Tptr[1].y >= Tptr[0].y) ? 1 : 0;
}

template<typename T>
static inline int vertIdxOfHighestYCoord3(const T *Tptr)
{
	int highest_of_v0_v1 = vertIdxOfHighestYCoord2(Tptr);
	return (Tptr[2].y >= Tptr[highest_of_v0_v1].y) ? 2 : highest_of_v0_v1;
}

///////////////////////////////////////////////////////////////////////////////
// polyUseTriangle()
//  Determines if the specified triangle should be rendered. If so, it
//  fills the given array of vertex pointers, vert_ptrs, in order of
//  increasing Y coordinate values, as required by rasterization algorithm.
//  Parameter 'tri_num' is 0 for first triangle (idx 0,1,2 of vbuf[]),
//   or 1 for second triangle of a quad (idx 1,2,3 of vbuf[]).
//  Returns true if triangle should be rendered, false if not.
///////////////////////////////////////////////////////////////////////////////
static bool polyUseTriangle(const PolyVertex *vbuf, int tri_num, const PolyVertex **vert_ptrs, s32 &x_off, s32 &y_off)
{
	// Using verts 0,1,2 or is this the 2nd pass of a quad (verts 1,2,3)?
	const PolyVertex *tri_ptr = &vbuf[(tri_num == 0) ? 0 : 1];

	// Get indices of highest/lowest X,Y coords within triangle
	int idx_lowest_x  = vertIdxOfLeastXCoord3(tri_ptr);
	int idx_highest_x = vertIdxOfHighestXCoord3(tri_ptr);
	int idx_lowest_y  = vertIdxOfLeastYCoord3(tri_ptr);
	int idx_highest_y = vertIdxOfHighestYCoord3(tri_ptr);

	// Maximum absolute distance between any two X coordinates is 1023,
	//  and for Y coordinates is 511 (PS1 hardware limitation)
	int lowest_x  = tri_ptr[idx_lowest_x].x;
	int highest_x = tri_ptr[idx_highest_x].x;
	int lowest_y  = tri_ptr[idx_lowest_y].y;
	int highest_y = tri_ptr[idx_highest_y].y;
	if ((highest_x - lowest_x) >= CHKMAX_X ||
	    (highest_y - lowest_y) >= CHKMAX_Y)
		return false;

	// Determine offsets
	x_off = gpu_unai.DrawingOffset[0];
	y_off = gpu_unai.DrawingOffset[1];
	x_off = GPU_EXPANDSIGN(lowest_x + x_off) - lowest_x;
	y_off = GPU_EXPANDSIGN(lowest_y + y_off) - lowest_y;

	// Determine if triangle is completely outside clipping range
	s32 xmin, xmax, ymin, ymax;
	xmin = gpu_unai.DrawingArea[0];  xmax = gpu_unai.DrawingArea[2];
	ymin = gpu_unai.DrawingArea[1];  ymax = gpu_unai.DrawingArea[3];
	int clipped_lowest_x  = Max2(xmin, lowest_x + x_off);
	int clipped_lowest_y  = Max2(ymin, lowest_y + y_off);
	int clipped_highest_x = Min2(xmax, highest_x + x_off);
	int clipped_highest_y = Min2(ymax, highest_y + y_off);
	if (clipped_lowest_x >= clipped_highest_x ||
	    clipped_lowest_y >= clipped_highest_y)
		return false;

	// Order vertex ptrs by increasing y value (draw routines need this).
	// The middle index is deduced by a binary math trick that depends
	//  on index range always being between 0..2
	vert_ptrs[0] = tri_ptr + idx_lowest_y;
	vert_ptrs[1] = tri_ptr + ((idx_lowest_y + idx_highest_y) ^ 3);
	vert_ptrs[2] = tri_ptr + idx_highest_y;
	return true;
}

///////////////////////////////////////////////////////////////////////////////
//  GPU internal polygon drawing functions
///////////////////////////////////////////////////////////////////////////////

// The counting builds hook the per-pixel spans, so they keep them.
#if defined(HAVE_ARMV6) && defined(GPU_UNAI_ARM_ASM) && !defined(UNAI_DRAWSTATS) && !defined(UNAI_CF_PROFILE) && \
    defined(GPU_UNAI_USE_YDIV_TABLE)
#define POLY_ROWS_ASM
///////////////////////////////////////////////////////////////////////////////
// Flat light is constant over a polygon, so light the CLUT instead of every
//  pixel; an unlit polygon has the neutral light. Entries are 32-bit because
//  a visible texel may light to 0. Gouraud light changes with every pixel, so
//  there the CLUT is only split into the factors of the multiplications:
//  g << 16 | r and mask << 31 | visible << 16 | b.
// Neighbours use a few CLUTs by turns, hence the tables. A key is the place of
//  the CLUT and the age of the VRAM, whatever writes VRAM calls polyClutsDrop().
///////////////////////////////////////////////////////////////////////////////
static struct PolyClut {
	u32 entries[16];
	u32 clut[8];
	u32 key, light, unused[6];
} polyCluts[32] __attribute__((aligned(32)));
static struct PolySplit {
	u32 entries[32];
	u32 clut[8];
	u32 key, unused[7];
} polySplits[16] __attribute__((aligned(32)));
static u32 polyClutAge = 0x10000;  // in the top halfword
#define POLY_CLUT_CHECK 0xffff     // no key: compare the colours every time

// 256 entries are too many to compare or to light ahead: the key is the CLUT
//  address, dropped together with the others.
static struct {
	u32 entries[256];
	const le16_t *clut;
	u32 light;
} polyLit8 __attribute__((aligned(32)));

// Shared with the row loops in gpu_arm.S, which advance the first four fields and dst.
static struct {
	u32 u; fixed x3, x4; u32 v;    // x3, x4 are fixed_ONE - 1 ahead, u and v fixed_HALF
	s32 du3; fixed dx3, dx4; s32 dv3;
	const le16_t *src; const u32 *entries; s32 du4; u32 mask; s32 dv4; le16_t *dst; s32 xmin, xmax;
	s32 stride, rows; const le16_t *clut; u32 light;  // light: the colour when there is no texture
	u32 r, g, b; s32 dr3, dg3, db3, dr4, dg4, db4, unused; gcol_t gInc;  // Gouraud only
	u32 offset, area_max, area_min;  // y << 16 | x
	le16_t *vram; void (*rowLoop)(void *);
	u32 pad[3], scratch[10];
} polyRows __attribute__((aligned(32)));
typedef void (*PolyRowsFn)(void *);

#ifndef PS1_NO_DIAG
int unai_lit = 255;  // flat: 1 - 4bpp, 2 - 8bpp; Gouraud: 4 - 4bpp, 8 - 8bpp; 16 - untextured; 32 - 4bpp blend 1..3; 64 - set-up;
                     // 128 - display lists
#else
static const int unai_lit = 255;
#endif

// Drawing may repaint a CLUT that lies inside the drawing area.
static bool polyClutDrawn(int x, int y, int w)
{
	return y >= gpu_unai.DrawingArea[1] && y < gpu_unai.DrawingArea[3] &&
	       x < gpu_unai.DrawingArea[2] && x + w > gpu_unai.DrawingArea[0];
}

// False if the copy already has the colours of this CLUT.
static bool polyClutRead(u32 *copy, u32 &key, u32 place, bool changed)
{
	const u32 *src = (const u32 *)&gpu_unai.vram[place << 4];
	u32 diff = changed;
	for (int i = 0; i < 8; i++)
		diff |= copy[i] ^ src[i];
	key = polyClutDrawn((place & 63) << 4, place >> 6, 16) ? POLY_CLUT_CHECK : place | polyClutAge;
	if (!diff)
		return false;
	for (int i = 0; i < 8; i++)
		copy[i] = src[i];
	return true;
}

static noinline void polyClutLight(PolyClut &c, u32 place, u32 light)
{
	if (polyClutRead(c.clut, c.key, place, c.light != light)) {
		c.light = light;
		clut16_light_asm(c.entries, c.clut, light);
	}
}

static noinline void polyClutSplit(PolySplit &c, u32 place)
{
	if (!polyClutRead(c.clut, c.key, place, false))
		return;
	for (int i = 0; i < 16; i++) {
		const u32 t = le16_to_u16(((const le16_t *)c.clut)[i]);
		c.entries[i * 2]     = (t & 0x3e0) << 11 | (t & 0x1f);
		c.entries[i * 2 + 1] = (t & 0x8000) << 16 | (t != 0) << 16 | (t >> 10 & 0x1f);
	}
}

static inline void polyRows4(u32 place, u32 light)
{
	PolyClut &c = polyCluts[(place ^ place >> 6 ^ light >> 3 ^ light >> 14) & 31];
	if (c.key != (place | polyClutAge) || c.light != light)
		polyClutLight(c, place, light);
	polyRows.entries = c.entries;
	polyRows.mask = gpu_unai.inn.mask_v00u & ~7;  // u bits 0..2 select within a word
}

static inline void polyRows4G(u32 place)
{
	PolySplit &c = polySplits[(place ^ place >> 6) & 15];
	if (c.key != (place | polyClutAge))
		polyClutSplit(c, place);
	polyRows.entries = c.entries;
}

static PolyRowsFn polyRows8(const le16_t *clut, u32 light)
{
	const int pos = clut - (const le16_t *)gpu_unai.vram;
	const int x = pos & (FRAME_WIDTH - 1), y = pos / FRAME_WIDTH;
	if (x > FRAME_WIDTH - 256 || polyClutDrawn(x, y, 256))
		return NULL;
	if (polyLit8.clut != clut || polyLit8.light != light) {
		memset(polyLit8.entries, 0, sizeof(polyLit8.entries));
		polyLit8.clut = clut;
		polyLit8.light = light;
	}
	polyRows.entries = polyLit8.entries;
	polyRows.clut = clut;
	polyRows.light = light;
	return poly_8bp_rows_std_asm;
}

// The row loop that draws the same as this span driver, or NULL.
static PolyRowsFn polyRowsFor(PP span)
{
	static const struct { u8 driver, lit; } kinds[] = {
		{ 0x00, 16 }, { 0x81, 16 },
		{ 0x21, 1 }, { 0x20, 1 }, { 0x23, 1 }, { 0x22, 1 }, { 0x2b, 32 }, { 0x2a, 32 },
		{ 0x33, 32 }, { 0x32, 32 }, { 0x3b, 32 }, { 0x3a, 32 },
		{ 0xa1, 4 }, { 0xa3, 4 }, { 0xab, 32 }, { 0xb3, 32 }, { 0xbb, 32 }, { 0x41, 2 }, { 0x40, 2 }, { 0xc1, 8 }
	};
	const int count = sizeof(kinds) / sizeof(kinds[0]);
	static PP last;
	static int kind = count;
	const le16_t *const clut = gpu_unai.inn.CBA;
	const u32 place = (clut - (const le16_t *)gpu_unai.vram) >> 4;
	const u32 light = gpu_unai.inn.bgr0888 & 0xffffff, neutral = 0x808080;

	if (span != last) {
		last = span;
		for (kind = 0; kind < count; kind++)
			if (span == gpuPolySpanDrivers[kinds[kind].driver])
				break;
	}
	if (kind == count || !(unai_lit & kinds[kind].lit))
		return NULL;

	polyRows.src = gpu_unai.inn.TBA;
	polyRows.mask = gpu_unai.inn.mask_v00u;
	switch (kinds[kind].driver) {
	case 0x00: polyRows.light = gpu_unai.inn.PixelData; return poly_utx_rows_std_asm;
	case 0x81: return poly_utx_g_rows_std_asm;
	case 0x21: polyRows4(place, light); return poly_4bp_rows_std_asm;
	case 0x20: polyRows4(place, neutral); return poly_4bp_rows_std_asm;
	case 0x23: polyRows4(place, light); return poly_4bp_rows_st0_asm;
	case 0x22: polyRows4(place, neutral); return poly_4bp_rows_st0_asm;
	case 0x2b: polyRows4(place, light); return poly_4bp_rows_st1_asm;
	case 0x2a: polyRows4(place, neutral); return poly_4bp_rows_st1_asm;
	case 0x33: polyRows4(place, light); return poly_4bp_rows_st2_asm;
	case 0x32: polyRows4(place, neutral); return poly_4bp_rows_st2_asm;
	case 0x3b: polyRows4(place, light); return poly_4bp_rows_st3_asm;
	case 0x3a: polyRows4(place, neutral); return poly_4bp_rows_st3_asm;
	case 0xa1: polyRows4G(place); return poly_4bp_g_rows_std_asm;
	case 0xa3: polyRows4G(place); return poly_4bp_g_rows_st0_asm;
	case 0xab: polyRows4G(place); return poly_4bp_g_rows_st1_asm;
	case 0xb3: polyRows4G(place); return poly_4bp_g_rows_st2_asm;
	case 0xbb: polyRows4G(place); return poly_4bp_g_rows_st3_asm;
	case 0x41: return polyRows8(clut, light);
	case 0x40: polyRows.entries = (const u32 *)clut; return poly_8bp_l0_rows_std_asm;
	default:   polyRows.entries = (const u32 *)clut; return poly_8bp_g_rows_std_asm;
	}
}

static inline s32 smmul(s32 a, s32 b)
{
	s32 r;
	asm("smmul %0, %1, %2" : "=r" (r) : "r" (a), "r" (b));
	return r;
}

static inline s32 smmls(s32 a, s32 b, s32 c)
{
	s32 r;
	asm("smmls %0, %2, %3, %1" : "=r" (r) : "r" (a), "r" (b), "r" (c));
	return r;
}

// (n << FIXED_BITS) / d, bit for bit: the bounds are those of GPU_DIV_Y().
static inline fixed polyDivY(s32 n, s32 recip)
{
	n <<= 3 + FIXED_BITS;
	return smmul(n, recip) + ((u32)n >> 31);
}

// The same for the area of a triangle, |n| <= 2 * 255 * 511 and 0 < d <= 2 * 1023 * 511 + 1.
//  Newton steps from a 9-bit seed; the result is above 2^60 / (d << shift) by so little
//  that the truncated quotient is exact, checked for every d.
static inline s32 polyRecipArea(u32 d, int &shift)
{
	static const u8 seed[32] = {
		248, 233, 219, 206, 193, 181, 170, 159, 149, 139, 130, 121, 112, 104, 96, 89,
		82, 75, 68, 62, 56, 50, 45, 39, 34, 29, 24, 19, 15, 10, 6, 2
	};
	const int zeros = __builtin_clz(d);
	d <<= zeros;
	s32 x = (256 + seed[(d >> 26) - 32]) << 21;
	d >>= 1;
	x = smmls(x, x, smmul(d, x) << 4);
	x = smmls(x, x, smmul(d, x) << 4);
	x = smmls(x, x, (s32)(((s64)(s32)d * x) >> 28));
	shift = 32 - zeros;
	return x + 1 + (d == 1u << 30);
}

static inline s32 polyDivArea(s32 n, s32 recip, int shift)
{
	n <<= 3 + FIXED_BITS;
	return (smmul(n, recip) >> shift) + ((u32)n >> 31);
}

// Values along the left edge from a to b, k rows below a. step: 1 if every second row is drawn.
template<bool TEX, bool GOURAUD>
static inline void polyRowsLeft(const le32_t *a, const le32_t *b, s32 xa, s32 dx, s32 recip, s32 k, int step)
{
	s32 d = polyDivY(dx, recip);
	polyRows.x3 = i2x(xa) + fixed_ONE - 1 + d * k;
	polyRows.dx3 = d << step;
	if (TEX) {
		const u32 ta = le32_to_u32(a[1]), tb = le32_to_u32(b[1]);
		d = polyDivY((s32)(tb & 0xff) - (s32)(ta & 0xff), recip);
		polyRows.u = i2x(ta & 0xff) + fixed_HALF + d * k;
		polyRows.du3 = d << step;
		d = polyDivY((s32)(tb >> 8 & 0xff) - (s32)(ta >> 8 & 0xff), recip);
		polyRows.v = i2x(ta >> 8 & 0xff) + fixed_HALF + d * k;
		polyRows.dv3 = d << step;
	}
	if (GOURAUD) {
		const u32 ca = le32_to_u32(a[-1]), cb = le32_to_u32(b[-1]);
		d = polyDivY((s32)(cb & 0xff) - (s32)(ca & 0xff), recip);
		polyRows.r = i2x(ca & 0xff) + fixed_HALF + d * k;
		polyRows.dr3 = d << step;
		d = polyDivY((s32)(cb >> 8 & 0xff) - (s32)(ca >> 8 & 0xff), recip);
		polyRows.g = i2x(ca >> 8 & 0xff) + fixed_HALF + d * k;
		polyRows.dg3 = d << step;
		d = polyDivY((s32)(cb >> 16 & 0xff) - (s32)(ca >> 16 & 0xff), recip);
		polyRows.b = i2x(ca >> 16 & 0xff) + fixed_HALF + d * k;
		polyRows.db3 = d << step;
	}
}

static inline void polyRowsRight(s32 xa, s32 dx, s32 recip, s32 k, int step)
{
	const s32 d = polyDivY(dx, recip);
	polyRows.x4 = i2x(xa) + fixed_ONE - 1 + d * k;
	polyRows.dx4 = d << step;
}

// One triangle, the same pixels as gpuDrawPoly*() below. v0 points to the x, y word of the first
//  vertex inside the packet: its colour is the word before, its texture coordinates the word after.
template<bool TEX, bool GOURAUD>
static void polyRowsTriangle(const le32_t *v0, int stride, PolyRowsFn rows, int step)
{
	const le32_t *v1 = v0 + stride, *v2 = v1 + stride, *vt;
	s32 y0 = GPU_EXPANDSIGN(le32_to_u32(*v0) >> 16);
	s32 y1 = GPU_EXPANDSIGN(le32_to_u32(*v1) >> 16);
	s32 y2 = GPU_EXPANDSIGN(le32_to_u32(*v2) >> 16), t;

	if (y0 > y1) { t = y0; y0 = y1; y1 = t; vt = v0; v0 = v1; v1 = vt; }
	if (y1 > y2) { t = y1; y1 = y2; y2 = t; vt = v1; v1 = v2; v2 = vt; }
	if (y0 > y1) { t = y0; y0 = y1; y1 = t; vt = v0; v0 = v1; v1 = vt; }

	s32 x0 = GPU_EXPANDSIGN(le32_to_u32(*v0));
	s32 x1 = GPU_EXPANDSIGN(le32_to_u32(*v1));
	s32 x2 = GPU_EXPANDSIGN(le32_to_u32(*v2));
	s32 lo = x0, hi = x0;
	if (x1 < lo) lo = x1;
	if (x1 > hi) hi = x1;
	if (x2 < lo) lo = x2;
	if (x2 > hi) hi = x2;

	const s32 h20 = y2 - y0, h21 = y2 - y1;
	if (hi - lo >= CHKMAX_X || h20 >= CHKMAX_Y || hi == lo || h20 == 0)
		return;

	const s32 ymin = gpu_unai.DrawingArea[1], ymax = gpu_unai.DrawingArea[3];
	const s32 left = GPU_EXPANDSIGN(lo + gpu_unai.DrawingOffset[0]);
	const s32 top  = GPU_EXPANDSIGN(y0 + gpu_unai.DrawingOffset[1]);
	if (left >= polyRows.xmax || left + hi - lo <= polyRows.xmin ||
	    top >= ymax || top + h20 <= ymin)
		return;
	x0 += left - lo;
	x1 += left - lo;
	x2 += left - lo;
	y1 += top - y0;
	y2 = top + h20;

	const s32 x20 = x2 - x0, x21 = x2 - x1;
	const s32 dx = x21 * h20 - x20 * h21;
	if (TEX || GOURAUD) {
		int shift = 0;
		const s32 recip = dx ? polyRecipArea(dx < 0 ? -dx : dx, shift) : 0;
		const s32 ya = dx < 0 ? -h20 : h20, yb = dx < 0 ? -h21 : h21;
#define POLY_GRADIENT(word, bit) \
		({ const s32 a2 = le32_to_u32(v2[word]) >> (bit) & 0xff; \
		polyDivArea((a2 - (s32)(le32_to_u32(v1[word]) >> (bit) & 0xff)) * ya - \
		            (a2 - (s32)(le32_to_u32(v0[word]) >> (bit) & 0xff)) * yb, recip, shift); })
		if (TEX) {
			polyRows.du4 = POLY_GRADIENT(1, 0);
			polyRows.dv4 = POLY_GRADIENT(1, 8);
		}
		if (GOURAUD) {
			const s32 dr4 = POLY_GRADIENT(-1, 0), dg4 = POLY_GRADIENT(-1, 8), db4 = POLY_GRADIENT(-1, 16);
			polyRows.dr4 = dr4;
			polyRows.dg4 = dg4;
			polyRows.db4 = db4;
			polyRows.gInc = gpuPackGouraudColInc(dr4, dg4, db4);
			polyRows.gInc.raw32[1] |= 0xffff0000;  // counts the pixels down
		}
#undef POLY_GRADIENT
	}

	// The row loops leave the edges at the row after the last one, so the long edge
	//  is set up only once.
	s32 y = Max2(top, ymin);
	y += (y + unai_checker_phase) & step;
	s32 count = Min2(y1, ymax) - y;
	polyRows.dst = (le16_t *)gpu_unai.vram + FRAME_OFFSET(0, y) - 1;
	if (dx < 0) {
		polyRowsLeft<TEX, GOURAUD>(v0, v2, x0, x20, s_yRecip[h20], y - top, step);
		if (count > 0)
			polyRowsRight(x0, x1 - x0, s_yRecip[y1 - top], y - top, step);
	} else {
		polyRowsRight(x0, x20, s_yRecip[h20], y - top, step);
		if (count > 0)
			polyRowsLeft<TEX, GOURAUD>(v0, v1, x0, x1 - x0, s_yRecip[y1 - top], y - top, step);
	}
	if (count > 0) {
		count = (count + step) >> step;
		polyRows.rows = count;
		rows(&polyRows);
		y += count << step;
	}

	count = Min2(y2, ymax) - y;
	if (count <= 0)
		return;
	if (dx < 0)
		polyRowsRight(x1, x21, s_yRecip[h21], y - y1, step);
	else
		polyRowsLeft<TEX, GOURAUD>(v1, v2, x1, x21, s_yRecip[h21], y - y1, step);
	polyRows.rows = (count + step) >> step;
	rows(&polyRows);
}

// poly_triangle*_asm hand over the triangles cut by the upper or the lower edge of the drawing area.
#define POLY_ROWS_CUT(name, tex, gouraud) \
extern "C" void name(void *, const void *v0, u32 stride) \
{ \
	polyRowsTriangle<tex, gouraud>((const le32_t *)v0, stride, polyRows.rowLoop, 0); \
}
POLY_ROWS_CUT(polyRowsCut, false, false)
POLY_ROWS_CUT(polyRowsCutT, true, false)
POLY_ROWS_CUT(polyRowsCutG, false, true)
POLY_ROWS_CUT(polyRowsCutGT, true, true)
#undef POLY_ROWS_CUT

typedef void (*PolyTriangleFn)(void *, const void *, u32);
static const PolyTriangleFn polyTriangle[4] = {
	poly_triangle_asm, poly_triangle_t_asm, poly_triangle_g_asm, poly_triangle_gt_asm
};

static void polyRowsArea()
{
	polyRows.offset = (u32)gpu_unai.DrawingOffset[1] << 16 | (u16)gpu_unai.DrawingOffset[0];
	polyRows.area_max = (u32)gpu_unai.DrawingArea[3] << 16 | (u16)gpu_unai.DrawingArea[2];
	polyRows.area_min = (u32)gpu_unai.DrawingArea[1] << 16 | (u16)gpu_unai.DrawingArea[0];
	polyRows.vram = (le16_t *)gpu_unai.vram - 1;
}

// False if there is no row loop for this polygon.
template<bool TEX, bool GOURAUD>
static bool polyRowsDraw(const PtrUnion packet, PP span, bool is_quad, PolyType ptype)
{
	if (unai_checker == 1 || gpu_unai.inn.ilace_mask || gpu_unai_sw_off)
		return false;
#ifndef PS1_NO_DIAG
	if (unai_dstFlat)
		return false;
#endif
	if (gpu_unai.DrawingArea[0] >= gpu_unai.DrawingArea[2] ||
	    gpu_unai.DrawingArea[1] >= gpu_unai.DrawingArea[3])
		return false;
	const PolyRowsFn rows = polyRowsFor(span);
	if (!rows)
		return false;

	const int step = unai_checker >> 1;  // 1: "checkrow"
	const int stride = 1 + (ptype & POLYATTR_TEXTURE ? 1 : 0) + (ptype & POLYATTR_GOURAUD ? 1 : 0);
	polyRows.xmin = gpu_unai.DrawingArea[0];
	polyRows.xmax = gpu_unai.DrawingArea[2];
	polyRows.stride = (FRAME_WIDTH * 2) << step;
	if (!step && (unai_lit & 64)) {
		const PolyTriangleFn triangle = polyTriangle[GOURAUD * 2 + TEX];
		polyRowsArea();
		polyRows.rowLoop = rows;
		triangle(&polyRows, &packet.U4[1], stride);
		if (is_quad)
			triangle(&polyRows, &packet.U4[1] + stride, stride);
		return true;
	}
	polyRowsTriangle<TEX, GOURAUD>(&packet.U4[1], stride, rows, step);
	if (is_quad)
		polyRowsTriangle<TEX, GOURAUD>(&packet.U4[1] + stride, stride, rows, step);
	return true;
}

static void polyClutsDrop()
{
	polyLit8.clut = NULL;
	polyClutAge += 0x10000;
	if (!polyClutAge) {  // the old keys would be valid again
		for (int i = 0; i < 32; i++)
			polyCluts[i].key = POLY_CLUT_CHECK;
		for (int i = 0; i < 16; i++)
			polySplits[i].key = POLY_CLUT_CHECK;
	}
}

// Prepare for polyDrawPacket(). False: the present settings need the span drivers.
static bool polyBegin()
{
	const gpu_unai_config_t &config = gpu_unai.config;
	if (!(unai_lit & 128) || unai_checker_req || unai_checker || gpu_unai.inn.ilace_mask || gpu_unai_sw_off ||
	    gpu_unai.Masking || gpu_unai.PixelMSB || !config.lighting || config.fast_lighting || !config.blending ||
	    (config.dithering && (config.force_dithering || (gpu_unai.GPU_GP1 & (1 << 9)))) ||
	    gpu_unai.DrawingArea[0] >= gpu_unai.DrawingArea[2] || gpu_unai.DrawingArea[1] >= gpu_unai.DrawingArea[3])
		return false;
#ifndef PS1_NO_DIAG
	if (unai_dstFlat)
		return false;
#endif
	polyRows.xmin = gpu_unai.DrawingArea[0];
	polyRows.xmax = gpu_unai.DrawingArea[2];
	polyRows.stride = FRAME_WIDTH * 2;
	polyRowsArea();
	return true;
}

void gpuSetTexture(u16 tpage);

// Draw the polygon where it lies in the display list: the same picture as by renderer_do_cmd_list().
//  False: it has no row loop or may be a sprite, nothing is drawn.
static bool polyDrawPacket(const le32_t *list, u32 cmd)
{
#define ROWS4(rows) rows, rows, rows, rows
#define ROWS0 NULL, NULL, NULL, NULL
	// Index: texture page bits 5..8, that is blending mode and depth; 16 - Gouraud, 32 - blended.
	static const PolyRowsFn loops[64] = {
		ROWS4(poly_4bp_rows_std_asm), ROWS4(poly_8bp_rows_std_asm), ROWS0, ROWS0,
		ROWS4(poly_4bp_g_rows_std_asm), ROWS4(poly_8bp_g_rows_std_asm), ROWS0, ROWS0,
		poly_4bp_rows_st0_asm, poly_4bp_rows_st1_asm, poly_4bp_rows_st2_asm, poly_4bp_rows_st3_asm, ROWS0, ROWS0, ROWS0,
		poly_4bp_g_rows_st0_asm, poly_4bp_g_rows_st1_asm, poly_4bp_g_rows_st2_asm, poly_4bp_g_rows_st3_asm, ROWS0, ROWS0, ROWS0
	};
#undef ROWS4
#undef ROWS0
	const u32 neutral = 0x808080, textured = cmd >> 2 & 1;
	const u32 stride = 1 + textured + (cmd >> 4 & 1);
	const u32 word = le32_to_u32(list[0]);
	u32 light = word & 0xffffff, smooth = 0;
	PolyRowsFn rows;

	if ((cmd & 16) && (cmd & 5) != 5) {
		u32 diff = (word ^ le32_to_u32(list[stride])) | (word ^ le32_to_u32(list[stride * 2]));
		if (cmd & 8)
			diff |= word ^ le32_to_u32(list[stride * 3]);
		smooth = (diff & 0xf8f8f8) ? 16 : 0;
		if (!smooth && (light & 0xf8f8f8) == neutral)
			light = neutral;
	}
	if (textured) {
		const u32 page = le32_to_u32(list[2 + stride]) >> 16 & 0x1ff;
		if ((gpu_unai.GPU_GP1 & 0x1ff) != page)
			gpuSetTexture(page);
		if (cmd & 8) {
			const u32 xy0 = le32_to_u32(list[1]), xy1 = le32_to_u32(list[1 + stride]);
			const u32 xy2 = le32_to_u32(list[1 + stride * 2]), xy3 = le32_to_u32(list[1 + stride * 3]);
			if ((((xy0 ^ xy1) | (xy2 ^ xy3)) >> 16) == 0 && (((xy0 ^ xy2) | (xy1 ^ xy3)) & 0xffff) == 0)
				return false;
		}
		rows = loops[(page >> 5) | smooth | (cmd & 2) << 4];
		if (!rows)
			return false;
		const u32 place = le32_to_u32(list[2]) >> 16 & 0x7fff;
		if (cmd & 1)
			light = neutral;
		polyRows.src = gpu_unai.inn.TBA;
		polyRows.mask = gpu_unai.inn.mask_v00u;
		if (!(page & 0x80)) {
			if (smooth)
				polyRows4G(place);
			else
				polyRows4(place, light);
		} else {
			const le16_t *const clut = &gpu_unai.vram[place << 4];
			if (smooth || light == neutral) {
				polyRows.entries = (const u32 *)clut;
				if (!smooth)
					rows = poly_8bp_l0_rows_std_asm;
			} else if (!polyRows8(clut, light))
				return false;
		}
	} else {
		if (cmd & 2)
			return false;
		polyRows.light = GPU_RGB16(word);
		rows = smooth ? poly_utx_g_rows_std_asm : poly_utx_rows_std_asm;
	}
	const PolyTriangleFn triangle = polyTriangle[smooth >> 3 | textured];
	polyRows.rowLoop = rows;
	triangle(&polyRows, &list[1], stride);
	if (cmd & 8)
		triangle(&polyRows, &list[1 + stride], stride);
	return true;
}
#else
static inline void polyClutsDrop() {}
static inline bool polyBegin() { return false; }
static inline bool polyDrawPacket(const le32_t *, u32) { return false; }
#endif

/*----------------------------------------------------------------------
gpuDrawPolyF - Flat-shaded, untextured poly
----------------------------------------------------------------------*/
extern int unai_checker, unai_checker_phase;

void gpuDrawPolyF(const PtrUnion packet, const PP gpuPolySpanDriver, u32 is_quad,
	PolyType ptype = POLYTYPE_F)
{
	// Set up bgr555 color to be used across calls in inner driver
	gpu_unai.inn.PixelData = GPU_RGB16(le32_to_u32(packet.U4[0]));
#ifdef POLY_ROWS_ASM
	if (polyRowsDraw<false, false>(packet, gpuPolySpanDriver, is_quad, ptype))
		return;
#endif

	PolyVertex vbuf[4];
	polyInitVertexBuffer(vbuf, packet, ptype, is_quad);

	int total_passes = is_quad ? 2 : 1;
	int cur_pass = 0;
	do
	{
		const PolyVertex* vptrs[3];
		s32 x_off, y_off;
		if (!polyUseTriangle(vbuf, cur_pass, vptrs, x_off, y_off))
			continue;

		s32 xa, xb, ya, yb;
		s32 x3, dx3, x4, dx4, dx;
		s32 x0, x1, x2, y0, y1, y2;

		x0 = vptrs[0]->x + x_off;  y0 = vptrs[0]->y + y_off;
		x1 = vptrs[1]->x + x_off;  y1 = vptrs[1]->y + y_off;
		x2 = vptrs[2]->x + x_off;  y2 = vptrs[2]->y + y_off;

		ya = y2 - y0;
		yb = y2 - y1;
		dx = (x2 - x1) * ya - (x2 - x0) * yb;

		for (int loop0 = 2; loop0; loop0--) {
			if (loop0 == 2) {
				ya = y0;  yb = y1;
				x3 = x4 = i2x(x0);
				if (dx < 0) {
#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
					dx3 = ((y2 - y0) != 0) ? (fixed)(((x2 - x0) << FIXED_BITS) * FloatInv(y2 - y0)) : 0;
					dx4 = ((y1 - y0) != 0) ? (fixed)(((x1 - x0) << FIXED_BITS) * FloatInv(y1 - y0)) : 0;
#else
					dx3 = ((y2 - y0) != 0) ? (fixed)(((x2 - x0) << FIXED_BITS) / (float)(y2 - y0)) : 0;
					dx4 = ((y1 - y0) != 0) ? (fixed)(((x1 - x0) << FIXED_BITS) / (float)(y1 - y0)) : 0;
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
					dx3 = ((y2 - y0) != 0) ? xLoDivx((x2 - x0), (y2 - y0)) : 0;
					dx4 = ((y1 - y0) != 0) ? xLoDivx((x1 - x0), (y1 - y0)) : 0;
#else
					dx3 = ((y2 - y0) != 0) ? GPU_DIV_Y((x2 - x0) << FIXED_BITS, (y2 - y0)) : 0;
					dx4 = ((y1 - y0) != 0) ? GPU_DIV_Y((x1 - x0) << FIXED_BITS, (y1 - y0)) : 0;
#endif
#endif
				} else {
#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
					dx3 = ((y1 - y0) != 0) ? (fixed)(((x1 - x0) << FIXED_BITS) * FloatInv(y1 - y0)) : 0;
					dx4 = ((y2 - y0) != 0) ? (fixed)(((x2 - x0) << FIXED_BITS) * FloatInv(y2 - y0)) : 0;
#else
					dx3 = ((y1 - y0) != 0) ? (fixed)(((x1 - x0) << FIXED_BITS) / (float)(y1 - y0)) : 0;
					dx4 = ((y2 - y0) != 0) ? (fixed)(((x2 - x0) << FIXED_BITS) / (float)(y2 - y0)) : 0;
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
					dx3 = ((y1 - y0) != 0) ? xLoDivx((x1 - x0), (y1 - y0)) : 0;
					dx4 = ((y2 - y0) != 0) ? xLoDivx((x2 - x0), (y2 - y0)) : 0;
#else
					dx3 = ((y1 - y0) != 0) ? GPU_DIV_Y((x1 - x0) << FIXED_BITS, (y1 - y0)) : 0;
					dx4 = ((y2 - y0) != 0) ? GPU_DIV_Y((x2 - x0) << FIXED_BITS, (y2 - y0)) : 0;
#endif
#endif
				}
			} else {
				//senquack - break out of final loop if nothing to be drawn (1st loop
				//           must always be taken to setup dx3/dx4)
				if (y1 == y2) break;

				ya = y1;  yb = y2;

				if (dx < 0) {
					x3 = i2x(x0) + (dx3 * (y1 - y0));
					x4 = i2x(x1);
#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
					dx4 = ((y2 - y1) != 0) ? (fixed)(((x2 - x1) << FIXED_BITS) * FloatInv(y2 - y1)) : 0;
#else
					dx4 = ((y2 - y1) != 0) ? (fixed)(((x2 - x1) << FIXED_BITS) / (float)(y2 - y1)) : 0;
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
					dx4 = ((y2 - y1) != 0) ? xLoDivx ((x2 - x1), (y2 - y1)) : 0;
#else
					dx4 = ((y2 - y1) != 0) ? GPU_DIV_Y((x2 - x1) << FIXED_BITS, (y2 - y1)) : 0;
#endif
#endif
				} else {
					x3 = i2x(x1);
					x4 = i2x(x0) + (dx4 * (y1 - y0));
#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
					dx3 = ((y2 - y1) != 0) ? (fixed)(((x2 - x1) << FIXED_BITS) * FloatInv(y2 - y1)) : 0;
#else
					dx3 = ((y2 - y1) != 0) ? (fixed)(((x2 - x1) << FIXED_BITS) / (float)(y2 - y1)) : 0;
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
					dx3 = ((y2 - y1) != 0) ? xLoDivx ((x2 - x1), (y2 - y1)) : 0;
#else
					dx3 = ((y2 - y1) != 0) ? GPU_DIV_Y((x2 - x1) << FIXED_BITS, (y2 - y1)) : 0;
#endif
#endif
				}
			}

			s32 xmin, xmax, ymin, ymax;
			xmin = gpu_unai.DrawingArea[0];  xmax = gpu_unai.DrawingArea[2];
			ymin = gpu_unai.DrawingArea[1];  ymax = gpu_unai.DrawingArea[3];

			if ((ymin - ya) > 0) {
				x3 += (dx3 * (ymin - ya));
				x4 += (dx4 * (ymin - ya));
				ya = ymin;
			}

			if (yb > ymax) yb = ymax;

			int loop1 = yb - ya;
#ifdef UNAI_DRAWSTATS
			unai_drawCnt[11] += (unsigned)loop1;
			if (unai_spanOff >= 3) continue;
#endif
			if (loop1 <= 0)
				continue;

			le16_t* PixelBase = &gpu_unai.vram[FRAME_OFFSET(0, ya)];
			int li=gpu_unai.inn.ilace_mask;
			int pi=(ProgressiveInterlaceEnabled()?(gpu_unai.inn.ilace_mask+1):0);
			int pif=(ProgressiveInterlaceEnabled()?(gpu_unai.prog_ilace_flag?(gpu_unai.inn.ilace_mask+1):0):1);
			// Both row tests are dead unless interlacing is on, and li/pi/pif do not stay
			// in registers here: one loop-invariant test saves two stack reads a row.
			const int ilace = li | pi;

			for (; loop1; --loop1, ya++, PixelBase += FRAME_WIDTH,
					x3 += dx3, x4 += dx4 )
			{
				if (ilace) {
					if (ya&li) continue;
					if ((ya&pi)==pif) continue;
				}
				if (unai_checker == 2 && ((ya + unai_checker_phase) & 1)) continue;

				xa = FixedCeilToInt(x3);  xb = FixedCeilToInt(x4);
				// 37 percent of the rows of a scene like this are empty; interpolating
				// their gradients first and discarding them afterwards was pure loss.
				// Clamping only narrows the span, so an empty one stays empty.
				if (xa >= xb) continue;
				if ((xmin - xa) > 0) xa = xmin;
				if (xb > xmax) xb = xmax;
				if (unai_checker == 1 && ((xa + ya + unai_checker_phase) & 1)) xa++;
				if ((xb - xa) > 0) {
					PRIMSTAT_SPAN(xb - xa);
					if (!gpu_unai_sw_off)
						gpuPolySpanDriver(gpu_unai, PixelBase + xa, unai_checker == 1 ? (u32)((xb - xa + 1) >> 1) : (u32)(xb - xa), ya);
				}
			}
		}
	} while (++cur_pass < total_passes);
}

/*----------------------------------------------------------------------
gpuDrawPolyFT - Flat-shaded, textured poly
----------------------------------------------------------------------*/
void gpuDrawPolyFT(const PtrUnion packet, const PP gpuPolySpanDriver, u32 is_quad,
	PolyType ptype = POLYTYPE_FT)
{
	// r8/g8/b8 used if texture-blending & dithering is applied (24-bit light)
	gpu_unai.inn.r8 = packet.U1[0];
	gpu_unai.inn.g8 = packet.U1[1];
	gpu_unai.inn.b8 = packet.U1[2];

#ifdef POLY_ROWS_ASM
	if (polyRowsDraw<true, false>(packet, gpuPolySpanDriver, is_quad, ptype))
		return;
#endif
	PolyVertex vbuf[4];
	polyInitVertexBuffer(vbuf, packet, ptype, is_quad);

	int total_passes = is_quad ? 2 : 1;
	int cur_pass = 0;
	do
	{
		const PolyVertex* vptrs[3];
		s32 x_off, y_off;
		if (!polyUseTriangle(vbuf, cur_pass, vptrs, x_off, y_off))
			continue;

		s32 xa, xb, ya, yb;
		s32 x3, dx3, x4, dx4, dx;
		s32 u3, du3, v3, dv3;
		s32 x0, x1, x2, y0, y1, y2;
		s32 u0, u1, u2, v0, v1, v2;
		s32 du4, dv4;

		x0 = vptrs[0]->x + x_off; y0 = vptrs[0]->y + y_off;
		u0 = vptrs[0]->tex.u;     v0 = vptrs[0]->tex.v;
		x1 = vptrs[1]->x + x_off; y1 = vptrs[1]->y + y_off;
		u1 = vptrs[1]->tex.u;     v1 = vptrs[1]->tex.v;
		x2 = vptrs[2]->x + x_off; y2 = vptrs[2]->y + y_off;
		u2 = vptrs[2]->tex.u;     v2 = vptrs[2]->tex.v;

		ya = y2 - y0;
		yb = y2 - y1;
		dx4 = (x2 - x1) * ya - (x2 - x0) * yb;
		du4 = (u2 - u1) * ya - (u2 - u0) * yb;
		dv4 = (v2 - v1) * ya - (v2 - v0) * yb;
		dx = dx4;
		if (dx4 < 0) {
			dx4 = -dx4;
			du4 = -du4;
			dv4 = -dv4;
		}

#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
		if (dx4 != 0) {
			float finv = FloatInv(dx4);
			du4 = (fixed)((du4 << FIXED_BITS) * finv);
			dv4 = (fixed)((dv4 << FIXED_BITS) * finv);
		} else {
			du4 = dv4 = 0;
		}
#else
		if (dx4 != 0) {
			float fdiv = dx4;
			du4 = (fixed)((du4 << FIXED_BITS) / fdiv);
			dv4 = (fixed)((dv4 << FIXED_BITS) / fdiv);
		} else {
			du4 = dv4 = 0;
		}
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
		if (dx4 != 0) {
			int iF, iS;
			xInv(dx4, iF, iS);
			du4 = xInvMulx(du4, iF, iS);
			dv4 = xInvMulx(dv4, iF, iS);
		} else {
			du4 = dv4 = 0;
		}
#else
		if (dx4 != 0) {
			du4 = GPU_FAST_DIV(du4 << FIXED_BITS, dx4);
			dv4 = GPU_FAST_DIV(dv4 << FIXED_BITS, dx4);
		} else {
			du4 = dv4 = 0;
		}
#endif
#endif

		// Set u,v increments for inner driver
		gpu_unai.inn.u_inc = du4;
		gpu_unai.inn.v_inc = dv4;
		if (unai_checker == 1) { gpu_unai.inn.u_inc = du4 * 2; gpu_unai.inn.v_inc = dv4 * 2; }

		//senquack - TODO: why is it always going through 2 iterations when sometimes one would suffice here?
		//			 (SAME ISSUE ELSEWHERE)
		for (s32 loop0 = 2; loop0; loop0--) {
			if (loop0 == 2) {
				ya = y0;  yb = y1;
				x3 = x4 = i2x(x0);
				u3 = i2x(u0);  v3 = i2x(v0);
				if (dx < 0) {
#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
					if ((y2 - y0) != 0) {
						float finv = FloatInv(y2 - y0);
						dx3 = (fixed)(((x2 - x0) << FIXED_BITS) * finv);
						du3 = (fixed)(((u2 - u0) << FIXED_BITS) * finv);
						dv3 = (fixed)(((v2 - v0) << FIXED_BITS) * finv);
					} else {
						dx3 = du3 = dv3 = 0;
					}
					dx4 = ((y1 - y0) != 0) ? (fixed)(((x1 - x0) << FIXED_BITS) * FloatInv(y1 - y0)) : 0;
#else
					if ((y2 - y0) != 0) {
						float fdiv = y2 - y0;
						dx3 = (fixed)(((x2 - x0) << FIXED_BITS) / fdiv);
						du3 = (fixed)(((u2 - u0) << FIXED_BITS) / fdiv);
						dv3 = (fixed)(((v2 - v0) << FIXED_BITS) / fdiv);
					} else {
						dx3 = du3 = dv3 = 0;
					}
					dx4 = ((y1 - y0) != 0) ? (fixed)(((x1 - x0) << FIXED_BITS) / (float)(y1 - y0)) : 0;
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
					if ((y2 - y0) != 0) {
						int iF, iS;
						xInv((y2 - y0), iF, iS);
						dx3 = xInvMulx((x2 - x0), iF, iS);
						du3 = xInvMulx((u2 - u0), iF, iS);
						dv3 = xInvMulx((v2 - v0), iF, iS);
					} else {
						dx3 = du3 = dv3 = 0;
					}
					dx4 = ((y1 - y0) != 0) ? xLoDivx((x1 - x0), (y1 - y0)) : 0;
#else
					if ((y2 - y0) != 0) {
						dx3 = GPU_DIV_Y((x2 - x0) << FIXED_BITS, (y2 - y0));
						du3 = GPU_DIV_Y((u2 - u0) << FIXED_BITS, (y2 - y0));
						dv3 = GPU_DIV_Y((v2 - v0) << FIXED_BITS, (y2 - y0));
					} else {
						dx3 = du3 = dv3 = 0;
					}
					dx4 = ((y1 - y0) != 0) ? GPU_DIV_Y((x1 - x0) << FIXED_BITS, (y1 - y0)) : 0;
#endif
#endif
				} else {
#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
					if ((y1 - y0) != 0) {
						float finv = FloatInv(y1 - y0);
						dx3 = (fixed)(((x1 - x0) << FIXED_BITS) * finv);
						du3 = (fixed)(((u1 - u0) << FIXED_BITS) * finv);
						dv3 = (fixed)(((v1 - v0) << FIXED_BITS) * finv);
					} else {
						dx3 = du3 = dv3 = 0;
					}
					dx4 = ((y2 - y0) != 0) ? (fixed)(((x2 - x0) << FIXED_BITS) * FloatInv(y2 - y0)) : 0;
#else
					if ((y1 - y0) != 0) {
						float fdiv = y1 - y0;
						dx3 = (fixed)(((x1 - x0) << FIXED_BITS) / fdiv);
						du3 = (fixed)(((u1 - u0) << FIXED_BITS) / fdiv);
						dv3 = (fixed)(((v1 - v0) << FIXED_BITS) / fdiv);
					} else {
						dx3 = du3 = dv3 = 0;
					}
					dx4 = ((y2 - y0) != 0) ? (fixed)(((x2 - x0) << FIXED_BITS) / (float)(y2 - y0)) : 0;
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
					if ((y1 - y0) != 0) {
						int iF, iS;
						xInv((y1 - y0), iF, iS);
						dx3 = xInvMulx((x1 - x0), iF, iS);
						du3 = xInvMulx((u1 - u0), iF, iS);
						dv3 = xInvMulx((v1 - v0), iF, iS);
					} else {
						dx3 = du3 = dv3 = 0;
					}
					dx4 = ((y2 - y0) != 0) ? xLoDivx((x2 - x0), (y2 - y0)) : 0;
#else
					if ((y1 - y0) != 0) {
						dx3 = GPU_DIV_Y((x1 - x0) << FIXED_BITS, (y1 - y0));
						du3 = GPU_DIV_Y((u1 - u0) << FIXED_BITS, (y1 - y0));
						dv3 = GPU_DIV_Y((v1 - v0) << FIXED_BITS, (y1 - y0));
					} else {
						dx3 = du3 = dv3 = 0;
					}
					dx4 = ((y2 - y0) != 0) ? GPU_DIV_Y((x2 - x0) << FIXED_BITS, (y2 - y0)) : 0;
#endif
#endif
				}
			} else {
				//senquack - break out of final loop if nothing to be drawn (1st loop
				//           must always be taken to setup dx3/dx4)
				if (y1 == y2) break;

				ya = y1;  yb = y2;

				if (dx < 0) {
					x3 = i2x(x0);
					x4 = i2x(x1);
					u3 = i2x(u0);
					v3 = i2x(v0);
					if ((y1 - y0) != 0) {
						x3 += (dx3 * (y1 - y0));
						u3 += (du3 * (y1 - y0));
						v3 += (dv3 * (y1 - y0));
					}
#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
					dx4 = ((y2 - y1) != 0) ? (fixed)(((x2 - x1) << FIXED_BITS) * FloatInv(y2 - y1)) : 0;
#else
					dx4 = ((y2 - y1) != 0) ? (fixed)(((x2 - x1) << FIXED_BITS) / (float)(y2 - y1)) : 0;
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
					dx4 = ((y2 - y1) != 0) ? xLoDivx((x2 - x1), (y2 - y1)) : 0;
#else
					dx4 = ((y2 - y1) != 0) ? GPU_DIV_Y((x2 - x1) << FIXED_BITS, (y2 - y1)) : 0;
#endif
#endif
				} else {
					x3 = i2x(x1);
					x4 = i2x(x0) + (dx4 * (y1 - y0));
					u3 = i2x(u1);
					v3 = i2x(v1);
#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
					if ((y2 - y1) != 0) {
						float finv = FloatInv(y2 - y1);
						dx3 = (fixed)(((x2 - x1) << FIXED_BITS) * finv);
						du3 = (fixed)(((u2 - u1) << FIXED_BITS) * finv);
						dv3 = (fixed)(((v2 - v1) << FIXED_BITS) * finv);
					} else {
						dx3 = du3 = dv3 = 0;
					}
#else
					if ((y2 - y1) != 0) {
						float fdiv = y2 - y1;
						dx3 = (fixed)(((x2 - x1) << FIXED_BITS) / fdiv);
						du3 = (fixed)(((u2 - u1) << FIXED_BITS) / fdiv);
						dv3 = (fixed)(((v2 - v1) << FIXED_BITS) / fdiv);
					} else {
						dx3 = du3 = dv3 = 0;
					}
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
					if ((y2 - y1) != 0) {
						int iF, iS;
						xInv((y2 - y1), iF, iS);
						dx3 = xInvMulx((x2 - x1), iF, iS);
						du3 = xInvMulx((u2 - u1), iF, iS);
						dv3 = xInvMulx((v2 - v1), iF, iS);
					} else {
						dx3 = du3 = dv3 = 0;
					}
#else 
					if ((y2 - y1) != 0) {
						dx3 = GPU_DIV_Y((x2 - x1) << FIXED_BITS, (y2 - y1));
						du3 = GPU_DIV_Y((u2 - u1) << FIXED_BITS, (y2 - y1));
						dv3 = GPU_DIV_Y((v2 - v1) << FIXED_BITS, (y2 - y1));
					} else {
						dx3 = du3 = dv3 = 0;
					}
#endif
#endif
				}
			}

			s32 xmin, xmax, ymin, ymax;
			xmin = gpu_unai.DrawingArea[0];  xmax = gpu_unai.DrawingArea[2];
			ymin = gpu_unai.DrawingArea[1];  ymax = gpu_unai.DrawingArea[3];

			if ((ymin - ya) > 0) {
				x3 += dx3 * (ymin - ya);
				x4 += dx4 * (ymin - ya);
				u3 += du3 * (ymin - ya);
				v3 += dv3 * (ymin - ya);
				ya = ymin;
			}

			if (yb > ymax) yb = ymax;

			int loop1 = yb - ya;
#ifdef UNAI_DRAWSTATS
			unai_drawCnt[11] += (unsigned)loop1;
			if (unai_spanOff >= 3) continue;
#endif
			if (loop1 <= 0)
				continue;

			le16_t* PixelBase = &gpu_unai.vram[FRAME_OFFSET(0, ya)];
			int li=gpu_unai.inn.ilace_mask;
			int pi=(ProgressiveInterlaceEnabled()?(gpu_unai.inn.ilace_mask+1):0);
			int pif=(ProgressiveInterlaceEnabled()?(gpu_unai.prog_ilace_flag?(gpu_unai.inn.ilace_mask+1):0):1);
			// Both row tests are dead unless interlacing is on, and li/pi/pif do not stay
			// in registers here: one loop-invariant test saves two stack reads a row.
			const int ilace = li | pi;

			for (; loop1; --loop1, ++ya, PixelBase += FRAME_WIDTH,
					x3 += dx3, x4 += dx4,
					u3 += du3, v3 += dv3 )
			{
				if (ilace) {
					if (ya&li) continue;
					if ((ya&pi)==pif) continue;
				}
				if (unai_checker == 2 && ((ya + unai_checker_phase) & 1)) continue;

				u32 u4, v4;

				xa = FixedCeilToInt(x3);  xb = FixedCeilToInt(x4);
				// 37 percent of the rows of a scene like this are empty; interpolating
				// their gradients first and discarding them afterwards was pure loss.
				// Clamping only narrows the span, so an empty one stays empty.
				if (xa >= xb) continue;
				u4 = u3;  v4 = v3;

				fixed itmp = i2x(xa) - x3;
				if (itmp != 0) {
					u4 += (du4 * itmp) >> FIXED_BITS;
					v4 += (dv4 * itmp) >> FIXED_BITS;
				}

				u4 += fixed_HALF;
				v4 += fixed_HALF;

				if ((xmin - xa) > 0) {
					u4 += du4 * (xmin - xa);
					v4 += dv4 * (xmin - xa);
					xa = xmin;
				}
				if (unai_checker == 1 && ((xa + ya + unai_checker_phase) & 1)) { u4 += du4; v4 += dv4; xa++; }

				// Set u,v coords for inner driver
				gpu_unai.inn.u = u4;
				gpu_unai.inn.v = v4;

				if (xb > xmax) xb = xmax;
				if ((xb - xa) > 0) {
					PRIMSTAT_SPAN(xb - xa);
					if (!gpu_unai_sw_off)
						gpuPolySpanDriver(gpu_unai, PixelBase + xa, unai_checker == 1 ? (u32)((xb - xa + 1) >> 1) : (u32)(xb - xa), ya);
				}
			}
		}
	} while (++cur_pass < total_passes);
}

/*----------------------------------------------------------------------
gpuDrawPolyG - Gouraud-shaded, untextured poly
----------------------------------------------------------------------*/
void gpuDrawPolyG(const PtrUnion packet, const PP gpuPolySpanDriver, u32 is_quad)
{
#ifdef POLY_ROWS_ASM
	if (polyRowsDraw<false, true>(packet, gpuPolySpanDriver, is_quad, POLYTYPE_G))
		return;
#endif
	PolyVertex vbuf[4];
	polyInitVertexBuffer(vbuf, packet, POLYTYPE_G, is_quad);

	int total_passes = is_quad ? 2 : 1;
	int cur_pass = 0;
	do
	{
		const PolyVertex* vptrs[3];
		s32 x_off, y_off;
		if (!polyUseTriangle(vbuf, cur_pass, vptrs, x_off, y_off))
			continue;

		s32 xa, xb, ya, yb;
		s32 x3, dx3, x4, dx4, dx;
		s32 r3, dr3, g3, dg3, b3, db3;
		s32 x0, x1, x2, y0, y1, y2;
		s32 r0, r1, r2, g0, g1, g2, b0, b1, b2;
		s32 dr4, dg4, db4;

		x0 = vptrs[0]->x + x_off; y0 = vptrs[0]->y + y_off;
		r0 = vptrs[0]->col.r;     g0 = vptrs[0]->col.g;  b0 = vptrs[0]->col.b;
		x1 = vptrs[1]->x + x_off; y1 = vptrs[1]->y + y_off;
		r1 = vptrs[1]->col.r;     g1 = vptrs[1]->col.g;  b1 = vptrs[1]->col.b;
		x2 = vptrs[2]->x + x_off; y2 = vptrs[2]->y + y_off;
		r2 = vptrs[2]->col.r;     g2 = vptrs[2]->col.g;  b2 = vptrs[2]->col.b;

		ya = y2 - y0;
		yb = y2 - y1;
		dx4 = (x2 - x1) * ya - (x2 - x0) * yb;
		dr4 = (r2 - r1) * ya - (r2 - r0) * yb;
		dg4 = (g2 - g1) * ya - (g2 - g0) * yb;
		db4 = (b2 - b1) * ya - (b2 - b0) * yb;
		dx = dx4;
		if (dx4 < 0) {
			dx4 = -dx4;
			dr4 = -dr4;
			dg4 = -dg4;
			db4 = -db4;
		}

#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
		if (dx4 != 0) {
			float finv = FloatInv(dx4);
			dr4 = (fixed)((dr4 << FIXED_BITS) * finv);
			dg4 = (fixed)((dg4 << FIXED_BITS) * finv);
			db4 = (fixed)((db4 << FIXED_BITS) * finv);
		} else {
			dr4 = dg4 = db4 = 0;
		}
#else
		if (dx4 != 0) {
			float fdiv = dx4;
			dr4 = (fixed)((dr4 << FIXED_BITS) / fdiv);
			dg4 = (fixed)((dg4 << FIXED_BITS) / fdiv);
			db4 = (fixed)((db4 << FIXED_BITS) / fdiv);
		} else {
			dr4 = dg4 = db4 = 0;
		}
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
		if (dx4 != 0) {
			int iF, iS;
			xInv(dx4, iF, iS);
			dr4 = xInvMulx(dr4, iF, iS);
			dg4 = xInvMulx(dg4, iF, iS);
			db4 = xInvMulx(db4, iF, iS);
		} else {
			dr4 = dg4 = db4 = 0;
		}
#else
		if (dx4 != 0) {
			dr4 = GPU_FAST_DIV(dr4 << FIXED_BITS, dx4);
			dg4 = GPU_FAST_DIV(dg4 << FIXED_BITS, dx4);
			db4 = GPU_FAST_DIV(db4 << FIXED_BITS, dx4);
		} else {
			dr4 = dg4 = db4 = 0;
		}
#endif
#endif
		// Setup packed Gouraud increment for inner driver
		gpu_unai.inn.gInc = unai_checker == 1 ? gpuPackGouraudColInc(dr4 * 2, dg4 * 2, db4 * 2)
			: gpuPackGouraudColInc(dr4, dg4, db4);

		for (s32 loop0 = 2; loop0; loop0--) {
			if (loop0 == 2) {
				ya = y0;
				yb = y1;
				x3 = x4 = i2x(x0);
				r3 = i2x(r0);
				g3 = i2x(g0);
				b3 = i2x(b0);
				if (dx < 0) {
#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
					if ((y2 - y0) != 0) {
						float finv = FloatInv(y2 - y0);
						dx3 = (fixed)(((x2 - x0) << FIXED_BITS) * finv);
						dr3 = (fixed)(((r2 - r0) << FIXED_BITS) * finv);
						dg3 = (fixed)(((g2 - g0) << FIXED_BITS) * finv);
						db3 = (fixed)(((b2 - b0) << FIXED_BITS) * finv);
					} else {
						dx3 = dr3 = dg3 = db3 = 0;
					}
					dx4 = ((y1 - y0) != 0) ? (fixed)(((x1 - x0) << FIXED_BITS) * FloatInv(y1 - y0)) : 0;
#else
					if ((y2 - y0) != 0) {
						float fdiv = y2 - y0;
						dx3 = (fixed)(((x2 - x0) << FIXED_BITS) / fdiv);
						dr3 = (fixed)(((r2 - r0) << FIXED_BITS) / fdiv);
						dg3 = (fixed)(((g2 - g0) << FIXED_BITS) / fdiv);
						db3 = (fixed)(((b2 - b0) << FIXED_BITS) / fdiv);
					} else {
						dx3 = dr3 = dg3 = db3 = 0;
					}
					dx4 = ((y1 - y0) != 0) ? (fixed)(((x1 - x0) << FIXED_BITS) / (float)(y1 - y0)) : 0;
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
					if ((y2 - y0) != 0) {
						int iF, iS;
						xInv((y2 - y0), iF, iS);
						dx3 = xInvMulx((x2 - x0), iF, iS);
						dr3 = xInvMulx((r2 - r0), iF, iS);
						dg3 = xInvMulx((g2 - g0), iF, iS);
						db3 = xInvMulx((b2 - b0), iF, iS);
					} else {
						dx3 = dr3 = dg3 = db3 = 0;
					}
					dx4 = ((y1 - y0) != 0) ? xLoDivx((x1 - x0), (y1 - y0)) : 0;
#else
					if ((y2 - y0) != 0) {
						dx3 = GPU_DIV_Y((x2 - x0) << FIXED_BITS, (y2 - y0));
						dr3 = GPU_DIV_Y((r2 - r0) << FIXED_BITS, (y2 - y0));
						dg3 = GPU_DIV_Y((g2 - g0) << FIXED_BITS, (y2 - y0));
						db3 = GPU_DIV_Y((b2 - b0) << FIXED_BITS, (y2 - y0));
					} else {
						dx3 = dr3 = dg3 = db3 = 0;
					}
					dx4 = ((y1 - y0) != 0) ? GPU_DIV_Y((x1 - x0) << FIXED_BITS, (y1 - y0)) : 0;
#endif
#endif
				} else {
#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
					if ((y1 - y0) != 0) {
						float finv = FloatInv(y1 - y0);
						dx3 = (fixed)(((x1 - x0) << FIXED_BITS) * finv);
						dr3 = (fixed)(((r1 - r0) << FIXED_BITS) * finv);
						dg3 = (fixed)(((g1 - g0) << FIXED_BITS) * finv);
						db3 = (fixed)(((b1 - b0) << FIXED_BITS) * finv);
					} else {
						dx3 = dr3 = dg3 = db3 = 0;
					}
					dx4 = ((y2 - y0) != 0) ? (fixed)(((x2 - x0) << FIXED_BITS) * FloatInv(y2 - y0)) : 0;
#else
					if ((y1 - y0) != 0) {
						float fdiv = y1 - y0;
						dx3 = (fixed)(((x1 - x0) << FIXED_BITS) / fdiv);
						dr3 = (fixed)(((r1 - r0) << FIXED_BITS) / fdiv);
						dg3 = (fixed)(((g1 - g0) << FIXED_BITS) / fdiv);
						db3 = (fixed)(((b1 - b0) << FIXED_BITS) / fdiv);
					} else {
						dx3 = dr3 = dg3 = db3 = 0;
					}
					dx4 = ((y2 - y0) != 0) ? (fixed)(((x2 - x0) << FIXED_BITS) / (float)(y2 - y0)) : 0;
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
					if ((y1 - y0) != 0) {
						int iF, iS;
						xInv((y1 - y0), iF, iS);
						dx3 = xInvMulx((x1 - x0), iF, iS);
						dr3 = xInvMulx((r1 - r0), iF, iS);
						dg3 = xInvMulx((g1 - g0), iF, iS);
						db3 = xInvMulx((b1 - b0), iF, iS);
					} else {
						dx3 = dr3 = dg3 = db3 = 0;
					}
					dx4 = ((y2 - y0) != 0) ? xLoDivx((x2 - x0), (y2 - y0)) : 0;
#else
					if ((y1 - y0) != 0) {
						dx3 = GPU_DIV_Y((x1 - x0) << FIXED_BITS, (y1 - y0));
						dr3 = GPU_DIV_Y((r1 - r0) << FIXED_BITS, (y1 - y0));
						dg3 = GPU_DIV_Y((g1 - g0) << FIXED_BITS, (y1 - y0));
						db3 = GPU_DIV_Y((b1 - b0) << FIXED_BITS, (y1 - y0));
					} else {
						dx3 = dr3 = dg3 = db3 = 0;
					}
					dx4 = ((y2 - y0) != 0) ? GPU_DIV_Y((x2 - x0) << FIXED_BITS, (y2 - y0)) : 0;
#endif
#endif
				}
			} else {
				//senquack - break out of final loop if nothing to be drawn (1st loop
				//           must always be taken to setup dx3/dx4)
				if (y1 == y2) break;

				ya = y1;  yb = y2;

				if (dx < 0) {
					x3 = i2x(x0);  x4 = i2x(x1);
					r3 = i2x(r0);  g3 = i2x(g0);  b3 = i2x(b0);

					if ((y1 - y0) != 0) {
						x3 += (dx3 * (y1 - y0));
						r3 += (dr3 * (y1 - y0));
						g3 += (dg3 * (y1 - y0));
						b3 += (db3 * (y1 - y0));
					}

#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
					dx4 = ((y2 - y1) != 0) ? (fixed)(((x2 - x1) << FIXED_BITS) * FloatInv(y2 - y1)) : 0;
#else
					dx4 = ((y2 - y1) != 0) ? (fixed)(((x2 - x1) << FIXED_BITS) / (float)(y2 - y1)) : 0;
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
					dx4 = ((y2 - y1) != 0) ? xLoDivx((x2 - x1), (y2 - y1)) : 0;
#else
					dx4 = ((y2 - y1) != 0) ? GPU_DIV_Y((x2 - x1) << FIXED_BITS, (y2 - y1)) : 0;
#endif
#endif
				} else {
					x3 = i2x(x1);
					x4 = i2x(x0) + (dx4 * (y1 - y0));

					r3 = i2x(r1);  g3 = i2x(g1);  b3 = i2x(b1);

#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
					if ((y2 - y1) != 0) {
						float finv = FloatInv(y2 - y1);
						dx3 = (fixed)(((x2 - x1) << FIXED_BITS) * finv);
						dr3 = (fixed)(((r2 - r1) << FIXED_BITS) * finv);
						dg3 = (fixed)(((g2 - g1) << FIXED_BITS) * finv);
						db3 = (fixed)(((b2 - b1) << FIXED_BITS) * finv);
					} else {
						dx3 = dr3 = dg3 = db3 = 0;
					}
#else
					if ((y2 - y1) != 0) {
						float fdiv = y2 - y1;
						dx3 = (fixed)(((x2 - x1) << FIXED_BITS) / fdiv);
						dr3 = (fixed)(((r2 - r1) << FIXED_BITS) / fdiv);
						dg3 = (fixed)(((g2 - g1) << FIXED_BITS) / fdiv);
						db3 = (fixed)(((b2 - b1) << FIXED_BITS) / fdiv);
					} else {
						dx3 = dr3 = dg3 = db3 = 0;
					}
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
					if ((y2 - y1) != 0) {
						int iF, iS;
						xInv((y2 - y1), iF, iS);
						dx3 = xInvMulx((x2 - x1), iF, iS);
						dr3 = xInvMulx((r2 - r1), iF, iS);
						dg3 = xInvMulx((g2 - g1), iF, iS);
						db3 = xInvMulx((b2 - b1), iF, iS);
					} else {
						dx3 = dr3 = dg3 = db3 = 0;
					}
#else
					if ((y2 - y1) != 0) {
						dx3 = GPU_DIV_Y((x2 - x1) << FIXED_BITS, (y2 - y1));
						dr3 = GPU_DIV_Y((r2 - r1) << FIXED_BITS, (y2 - y1));
						dg3 = GPU_DIV_Y((g2 - g1) << FIXED_BITS, (y2 - y1));
						db3 = GPU_DIV_Y((b2 - b1) << FIXED_BITS, (y2 - y1));
					} else {
						dx3 = dr3 = dg3 = db3 = 0;
					}
#endif
#endif
				}
			}

			s32 xmin, xmax, ymin, ymax;
			xmin = gpu_unai.DrawingArea[0];  xmax = gpu_unai.DrawingArea[2];
			ymin = gpu_unai.DrawingArea[1];  ymax = gpu_unai.DrawingArea[3];

			if ((ymin - ya) > 0) {
				x3 += (dx3 * (ymin - ya));
				x4 += (dx4 * (ymin - ya));
				r3 += (dr3 * (ymin - ya));
				g3 += (dg3 * (ymin - ya));
				b3 += (db3 * (ymin - ya));
				ya = ymin;
			}

			if (yb > ymax) yb = ymax;

			int loop1 = yb - ya;
#ifdef UNAI_DRAWSTATS
			unai_drawCnt[11] += (unsigned)loop1;
			if (unai_spanOff >= 3) continue;
#endif
			if (loop1 <= 0)
				continue;

			le16_t* PixelBase = &gpu_unai.vram[FRAME_OFFSET(0, ya)];
			int li=gpu_unai.inn.ilace_mask;
			int pi=(ProgressiveInterlaceEnabled()?(gpu_unai.inn.ilace_mask+1):0);
			int pif=(ProgressiveInterlaceEnabled()?(gpu_unai.prog_ilace_flag?(gpu_unai.inn.ilace_mask+1):0):1);
			// Both row tests are dead unless interlacing is on, and li/pi/pif do not stay
			// in registers here: one loop-invariant test saves two stack reads a row.
			const int ilace = li | pi;

			for (; loop1; --loop1, ++ya, PixelBase += FRAME_WIDTH,
					x3 += dx3, x4 += dx4,
					r3 += dr3, g3 += dg3, b3 += db3 )
			{
				if (ilace) {
					if (ya&li) continue;
					if ((ya&pi)==pif) continue;
				}
				if (unai_checker == 2 && ((ya + unai_checker_phase) & 1)) continue;

				u32 r4, g4, b4;

				xa = FixedCeilToInt(x3);
				xb = FixedCeilToInt(x4);
				if (xa >= xb) continue;
				r4 = r3;  g4 = g3;  b4 = b3;

				fixed itmp = i2x(xa) - x3;
				if (itmp != 0) {
					r4 += (dr4 * itmp) >> FIXED_BITS;
					g4 += (dg4 * itmp) >> FIXED_BITS;
					b4 += (db4 * itmp) >> FIXED_BITS;
				}

				r4 += fixed_HALF;
				g4 += fixed_HALF;
				b4 += fixed_HALF;

				if ((xmin - xa) > 0) {
					r4 += (dr4 * (xmin - xa));
					g4 += (dg4 * (xmin - xa));
					b4 += (db4 * (xmin - xa));
					xa = xmin;
				}
				if (unai_checker == 1 && ((xa + ya + unai_checker_phase) & 1)) { r4 += dr4; g4 += dg4; b4 += db4; xa++; }

				// Setup packed Gouraud color for inner driver
				gpu_unai.inn.gCol = gpuPackGouraudCol(r4, g4, b4);

				if (xb > xmax) xb = xmax;
				if ((xb - xa) > 0) {
					PRIMSTAT_SPAN(xb - xa);
					if (!gpu_unai_sw_off)
						gpuPolySpanDriver(gpu_unai, PixelBase + xa, unai_checker == 1 ? (u32)((xb - xa + 1) >> 1) : (u32)(xb - xa), ya);
				}
			}
		}
	} while (++cur_pass < total_passes);
}

/*----------------------------------------------------------------------
gpuDrawPolyGT - Gouraud-shaded, textured poly
----------------------------------------------------------------------*/
void gpuDrawPolyGT(const PtrUnion packet, const PP gpuPolySpanDriver, u32 is_quad)
{
#ifdef POLY_ROWS_ASM
	if (polyRowsDraw<true, true>(packet, gpuPolySpanDriver, is_quad, POLYTYPE_GT))
		return;
#endif
	PolyVertex vbuf[4];
	polyInitVertexBuffer(vbuf, packet, POLYTYPE_GT, is_quad);

	int total_passes = is_quad ? 2 : 1;
	int cur_pass = 0;
	do
	{
		const PolyVertex* vptrs[3];
		s32 x_off, y_off;
		if (!polyUseTriangle(vbuf, cur_pass, vptrs, x_off, y_off))
			continue;

		s32 xa, xb, ya, yb;
		s32 x3, dx3, x4, dx4, dx;
		s32 u3, du3, v3, dv3;
		s32 r3, dr3, g3, dg3, b3, db3;
		s32 x0, x1, x2, y0, y1, y2;
		s32 u0, u1, u2, v0, v1, v2;
		s32 r0, r1, r2, g0, g1, g2, b0, b1, b2;
		s32 du4, dv4;
		s32 dr4, dg4, db4;

		x0 = vptrs[0]->x + x_off; y0 = vptrs[0]->y + y_off;
		u0 = vptrs[0]->tex.u;     v0 = vptrs[0]->tex.v;
		r0 = vptrs[0]->col.r;     g0 = vptrs[0]->col.g;  b0 = vptrs[0]->col.b;
		x1 = vptrs[1]->x + x_off; y1 = vptrs[1]->y + y_off;
		u1 = vptrs[1]->tex.u;     v1 = vptrs[1]->tex.v;
		r1 = vptrs[1]->col.r;     g1 = vptrs[1]->col.g;  b1 = vptrs[1]->col.b;
		x2 = vptrs[2]->x + x_off; y2 = vptrs[2]->y + y_off;
		u2 = vptrs[2]->tex.u;     v2 = vptrs[2]->tex.v;
		r2 = vptrs[2]->col.r;     g2 = vptrs[2]->col.g;  b2 = vptrs[2]->col.b;

		ya = y2 - y0;
		yb = y2 - y1;
		dx4 = (x2 - x1) * ya - (x2 - x0) * yb;
		du4 = (u2 - u1) * ya - (u2 - u0) * yb;
		dv4 = (v2 - v1) * ya - (v2 - v0) * yb;
		dr4 = (r2 - r1) * ya - (r2 - r0) * yb;
		dg4 = (g2 - g1) * ya - (g2 - g0) * yb;
		db4 = (b2 - b1) * ya - (b2 - b0) * yb;
		dx = dx4;
		if (dx4 < 0) {
			dx4 = -dx4;
			du4 = -du4;
			dv4 = -dv4;
			dr4 = -dr4;
			dg4 = -dg4;
			db4 = -db4;
		}

#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
		if (dx4 != 0) {
			float finv = FloatInv(dx4);
			du4 = (fixed)((du4 << FIXED_BITS) * finv);
			dv4 = (fixed)((dv4 << FIXED_BITS) * finv);
			dr4 = (fixed)((dr4 << FIXED_BITS) * finv);
			dg4 = (fixed)((dg4 << FIXED_BITS) * finv);
			db4 = (fixed)((db4 << FIXED_BITS) * finv);
		} else {
			du4 = dv4 = dr4 = dg4 = db4 = 0;
		}
#else
		if (dx4 != 0) {
			float fdiv = dx4;
			du4 = (fixed)((du4 << FIXED_BITS) / fdiv);
			dv4 = (fixed)((dv4 << FIXED_BITS) / fdiv);
			dr4 = (fixed)((dr4 << FIXED_BITS) / fdiv);
			dg4 = (fixed)((dg4 << FIXED_BITS) / fdiv);
			db4 = (fixed)((db4 << FIXED_BITS) / fdiv);
		} else {
			du4 = dv4 = dr4 = dg4 = db4 = 0;
		}
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
		if (dx4 != 0) {
			int iF, iS;
			xInv(dx4, iF, iS);
			du4 = xInvMulx(du4, iF, iS);
			dv4 = xInvMulx(dv4, iF, iS);
			dr4 = xInvMulx(dr4, iF, iS);
			dg4 = xInvMulx(dg4, iF, iS);
			db4 = xInvMulx(db4, iF, iS);
		} else {
			du4 = dv4 = dr4 = dg4 = db4 = 0;
		}
#else
		if (dx4 != 0) {
			du4 = GPU_FAST_DIV(du4 << FIXED_BITS, dx4);
			dv4 = GPU_FAST_DIV(dv4 << FIXED_BITS, dx4);
			dr4 = GPU_FAST_DIV(dr4 << FIXED_BITS, dx4);
			dg4 = GPU_FAST_DIV(dg4 << FIXED_BITS, dx4);
			db4 = GPU_FAST_DIV(db4 << FIXED_BITS, dx4);
		} else {
			du4 = dv4 = dr4 = dg4 = db4 = 0;
		}
#endif
#endif
		// Set u,v increments and packed Gouraud increment for inner driver
		gpu_unai.inn.u_inc = du4;
		gpu_unai.inn.v_inc = dv4;
		gpu_unai.inn.gInc = gpuPackGouraudColInc(dr4, dg4, db4);
		if (unai_checker == 1) {
			gpu_unai.inn.u_inc = du4 * 2;
			gpu_unai.inn.v_inc = dv4 * 2;
			gpu_unai.inn.gInc = gpuPackGouraudColInc(dr4 * 2, dg4 * 2, db4 * 2);
		}

		for (s32 loop0 = 2; loop0; loop0--) {
			if (loop0 == 2) {
				ya = y0;  yb = y1;
				x3 = x4 = i2x(x0);
				u3 = i2x(u0);  v3 = i2x(v0);
				r3 = i2x(r0);  g3 = i2x(g0);  b3 = i2x(b0);
				if (dx < 0) {
#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
					if ((y2 - y0) != 0) {
						float finv = FloatInv(y2 - y0);
						dx3 = (fixed)(((x2 - x0) << FIXED_BITS) * finv);
						du3 = (fixed)(((u2 - u0) << FIXED_BITS) * finv);
						dv3 = (fixed)(((v2 - v0) << FIXED_BITS) * finv);
						dr3 = (fixed)(((r2 - r0) << FIXED_BITS) * finv);
						dg3 = (fixed)(((g2 - g0) << FIXED_BITS) * finv);
						db3 = (fixed)(((b2 - b0) << FIXED_BITS) * finv);
					} else {
						dx3 = du3 = dv3 = dr3 = dg3 = db3 = 0;
					}
					dx4 = ((y1 - y0) != 0) ? (fixed)(((x1 - x0) << FIXED_BITS) * FloatInv(y1 - y0)) : 0;
#else
					if ((y2 - y0) != 0) {
						float fdiv = y2 - y0;
						dx3 = (fixed)(((x2 - x0) << FIXED_BITS) / fdiv);
						du3 = (fixed)(((u2 - u0) << FIXED_BITS) / fdiv);
						dv3 = (fixed)(((v2 - v0) << FIXED_BITS) / fdiv);
						dr3 = (fixed)(((r2 - r0) << FIXED_BITS) / fdiv);
						dg3 = (fixed)(((g2 - g0) << FIXED_BITS) / fdiv);
						db3 = (fixed)(((b2 - b0) << FIXED_BITS) / fdiv);
					} else {
						dx3 = du3 = dv3 = dr3 = dg3 = db3 = 0;
					}
					dx4 = ((y1 - y0) != 0) ? (fixed)(((x1 - x0) << FIXED_BITS) / (float)(y1 - y0)) : 0;
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
					if ((y2 - y0) != 0) {
						int iF, iS;
						xInv((y2 - y0), iF, iS);
						dx3 = xInvMulx((x2 - x0), iF, iS);
						du3 = xInvMulx((u2 - u0), iF, iS);
						dv3 = xInvMulx((v2 - v0), iF, iS);
						dr3 = xInvMulx((r2 - r0), iF, iS);
						dg3 = xInvMulx((g2 - g0), iF, iS);
						db3 = xInvMulx((b2 - b0), iF, iS);
					} else {
						dx3 = du3 = dv3 = dr3 = dg3 = db3 = 0;
					}
					dx4 = ((y1 - y0) != 0) ? xLoDivx((x1 - x0), (y1 - y0)) : 0;
#else
					if ((y2 - y0) != 0) {
						dx3 = GPU_DIV_Y((x2 - x0) << FIXED_BITS, (y2 - y0));
						du3 = GPU_DIV_Y((u2 - u0) << FIXED_BITS, (y2 - y0));
						dv3 = GPU_DIV_Y((v2 - v0) << FIXED_BITS, (y2 - y0));
						dr3 = GPU_DIV_Y((r2 - r0) << FIXED_BITS, (y2 - y0));
						dg3 = GPU_DIV_Y((g2 - g0) << FIXED_BITS, (y2 - y0));
						db3 = GPU_DIV_Y((b2 - b0) << FIXED_BITS, (y2 - y0));
					} else {
						dx3 = du3 = dv3 = dr3 = dg3 = db3 = 0;
					}
					dx4 = ((y1 - y0) != 0) ? GPU_DIV_Y((x1 - x0) << FIXED_BITS, (y1 - y0)) : 0;
#endif
#endif
				} else {
#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
					if ((y1 - y0) != 0) {
						float finv = FloatInv(y1 - y0);
						dx3 = (fixed)(((x1 - x0) << FIXED_BITS) * finv);
						du3 = (fixed)(((u1 - u0) << FIXED_BITS) * finv);
						dv3 = (fixed)(((v1 - v0) << FIXED_BITS) * finv);
						dr3 = (fixed)(((r1 - r0) << FIXED_BITS) * finv);
						dg3 = (fixed)(((g1 - g0) << FIXED_BITS) * finv);
						db3 = (fixed)(((b1 - b0) << FIXED_BITS) * finv);
					} else {
						dx3 = du3 = dv3 = dr3 = dg3 = db3 = 0;
					}
					dx4 = ((y2 - y0) != 0) ? (fixed)(((x2 - x0) << FIXED_BITS) * FloatInv(y2 - y0)) : 0;
#else
					if ((y1 - y0) != 0) {
						float fdiv = y1 - y0;
						dx3 = (fixed)(((x1 - x0) << FIXED_BITS) / fdiv);
						du3 = (fixed)(((u1 - u0) << FIXED_BITS) / fdiv);
						dv3 = (fixed)(((v1 - v0) << FIXED_BITS) / fdiv);
						dr3 = (fixed)(((r1 - r0) << FIXED_BITS) / fdiv);
						dg3 = (fixed)(((g1 - g0) << FIXED_BITS) / fdiv);
						db3 = (fixed)(((b1 - b0) << FIXED_BITS) / fdiv);
					} else {
						dx3 = du3 = dv3 = dr3 = dg3 = db3 = 0;
					}
					dx4 = ((y2 - y0) != 0) ? (fixed)(((x2 - x0) << FIXED_BITS) / float(y2 - y0)) : 0;
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
					if ((y1 - y0) != 0) {
						int iF, iS;
						xInv((y1 - y0), iF, iS);
						dx3 = xInvMulx((x1 - x0), iF, iS);
						du3 = xInvMulx((u1 - u0), iF, iS);
						dv3 = xInvMulx((v1 - v0), iF, iS);
						dr3 = xInvMulx((r1 - r0), iF, iS);
						dg3 = xInvMulx((g1 - g0), iF, iS);
						db3 = xInvMulx((b1 - b0), iF, iS);
					} else {
						dx3 = du3 = dv3 = dr3 = dg3 = db3 = 0;
					}
					dx4 = ((y2 - y0) != 0) ? xLoDivx((x2 - x0), (y2 - y0)) : 0;
#else
					if ((y1 - y0) != 0) {
						dx3 = GPU_DIV_Y((x1 - x0) << FIXED_BITS, (y1 - y0));
						du3 = GPU_DIV_Y((u1 - u0) << FIXED_BITS, (y1 - y0));
						dv3 = GPU_DIV_Y((v1 - v0) << FIXED_BITS, (y1 - y0));
						dr3 = GPU_DIV_Y((r1 - r0) << FIXED_BITS, (y1 - y0));
						dg3 = GPU_DIV_Y((g1 - g0) << FIXED_BITS, (y1 - y0));
						db3 = GPU_DIV_Y((b1 - b0) << FIXED_BITS, (y1 - y0));
					} else {
						dx3 = du3 = dv3 = dr3 = dg3 = db3 = 0;
					}
					dx4 = ((y2 - y0) != 0) ? GPU_DIV_Y((x2 - x0) << FIXED_BITS, (y2 - y0)) : 0;
#endif
#endif
				}
			} else {
				//senquack - break out of final loop if nothing to be drawn (1st loop
				//           must always be taken to setup dx3/dx4)
				if (y1 == y2) break;

				ya = y1;  yb = y2;

				if (dx < 0) {
					x3 = i2x(x0);  x4 = i2x(x1);
					u3 = i2x(u0);  v3 = i2x(v0);
					r3 = i2x(r0);  g3 = i2x(g0);  b3 = i2x(b0);

					if ((y1 - y0) != 0) {
						x3 += (dx3 * (y1 - y0));
						u3 += (du3 * (y1 - y0));
						v3 += (dv3 * (y1 - y0));
						r3 += (dr3 * (y1 - y0));
						g3 += (dg3 * (y1 - y0));
						b3 += (db3 * (y1 - y0));
					}

#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
					dx4 = ((y2 - y1) != 0) ? (fixed)(((x2 - x1) << FIXED_BITS) * FloatInv(y2 - y1)) : 0;
#else
					dx4 = ((y2 - y1) != 0) ? (fixed)(((x2 - x1) << FIXED_BITS) / (float)(y2 - y1)) : 0;
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
					dx4 = ((y2 - y1) != 0) ? xLoDivx((x2 - x1), (y2 - y1)) : 0;
#else
					dx4 = ((y2 - y1) != 0) ? GPU_DIV_Y((x2 - x1) << FIXED_BITS, (y2 - y1)) : 0;
#endif
#endif
				} else {
					x3 = i2x(x1);
					x4 = i2x(x0) + (dx4 * (y1 - y0));

					u3 = i2x(u1);  v3 = i2x(v1);
					r3 = i2x(r1);  g3 = i2x(g1);  b3 = i2x(b1);
#ifdef GPU_UNAI_USE_FLOATMATH
#ifdef GPU_UNAI_USE_FLOAT_DIV_MULTINV
					if ((y2 - y1) != 0) {
						float finv = FloatInv(y2 - y1);
						dx3 = (fixed)(((x2 - x1) << FIXED_BITS) * finv);
						du3 = (fixed)(((u2 - u1) << FIXED_BITS) * finv);
						dv3 = (fixed)(((v2 - v1) << FIXED_BITS) * finv);
						dr3 = (fixed)(((r2 - r1) << FIXED_BITS) * finv);
						dg3 = (fixed)(((g2 - g1) << FIXED_BITS) * finv);
						db3 = (fixed)(((b2 - b1) << FIXED_BITS) * finv);
					} else {
						dx3 = du3 = dv3 = dr3 = dg3 = db3 = 0;
					}
#else
					if ((y2 - y1) != 0) {
						float fdiv = y2 - y1;
						dx3 = (fixed)(((x2 - x1) << FIXED_BITS) / fdiv);
						du3 = (fixed)(((u2 - u1) << FIXED_BITS) / fdiv);
						dv3 = (fixed)(((v2 - v1) << FIXED_BITS) / fdiv);
						dr3 = (fixed)(((r2 - r1) << FIXED_BITS) / fdiv);
						dg3 = (fixed)(((g2 - g1) << FIXED_BITS) / fdiv);
						db3 = (fixed)(((b2 - b1) << FIXED_BITS) / fdiv);
					} else {
						dx3 = du3 = dv3 = dr3 = dg3 = db3 = 0;
					}
#endif
#else  // Integer Division:
#ifdef GPU_UNAI_USE_INT_DIV_MULTINV
					if ((y2 - y1) != 0) {
						int iF, iS;
						xInv((y2 - y1), iF, iS);
						dx3 = xInvMulx((x2 - x1), iF, iS);
						du3 = xInvMulx((u2 - u1), iF, iS);
						dv3 = xInvMulx((v2 - v1), iF, iS);
						dr3 = xInvMulx((r2 - r1), iF, iS);
						dg3 = xInvMulx((g2 - g1), iF, iS);
						db3 = xInvMulx((b2 - b1), iF, iS);
					} else {
						dx3 = du3 = dv3 = dr3 = dg3 = db3 = 0;
					}
#else
					if ((y2 - y1) != 0) {
						dx3 = GPU_DIV_Y((x2 - x1) << FIXED_BITS, (y2 - y1));
						du3 = GPU_DIV_Y((u2 - u1) << FIXED_BITS, (y2 - y1));
						dv3 = GPU_DIV_Y((v2 - v1) << FIXED_BITS, (y2 - y1));
						dr3 = GPU_DIV_Y((r2 - r1) << FIXED_BITS, (y2 - y1));
						dg3 = GPU_DIV_Y((g2 - g1) << FIXED_BITS, (y2 - y1));
						db3 = GPU_DIV_Y((b2 - b1) << FIXED_BITS, (y2 - y1));
					} else {
						dx3 = du3 = dv3 = dr3 = dg3 = db3 = 0;
					}
#endif
#endif
				}
			}

			s32 xmin, xmax, ymin, ymax;
			xmin = gpu_unai.DrawingArea[0];  xmax = gpu_unai.DrawingArea[2];
			ymin = gpu_unai.DrawingArea[1];  ymax = gpu_unai.DrawingArea[3];

			if ((ymin - ya) > 0) {
				x3 += (dx3 * (ymin - ya));
				x4 += (dx4 * (ymin - ya));
				u3 += (du3 * (ymin - ya));
				v3 += (dv3 * (ymin - ya));
				r3 += (dr3 * (ymin - ya));
				g3 += (dg3 * (ymin - ya));
				b3 += (db3 * (ymin - ya));
				ya = ymin;
			}

			if (yb > ymax) yb = ymax;

			int loop1 = yb - ya;
#ifdef UNAI_DRAWSTATS
			unai_drawCnt[11] += (unsigned)loop1;
			if (unai_spanOff >= 3) continue;
#endif
			if (loop1 <= 0)
				continue;

			le16_t* PixelBase = &gpu_unai.vram[FRAME_OFFSET(0, ya)];
			int li=gpu_unai.inn.ilace_mask;
			int pi=(ProgressiveInterlaceEnabled()?(gpu_unai.inn.ilace_mask+1):0);
			int pif=(ProgressiveInterlaceEnabled()?(gpu_unai.prog_ilace_flag?(gpu_unai.inn.ilace_mask+1):0):1);
			// Both row tests are dead unless interlacing is on, and li/pi/pif do not stay
			// in registers here: one loop-invariant test saves two stack reads a row.
			const int ilace = li | pi;

			for (; loop1; --loop1, ++ya, PixelBase += FRAME_WIDTH,
					x3 += dx3, x4 += dx4,
					u3 += du3, v3 += dv3,
					r3 += dr3, g3 += dg3, b3 += db3 )
			{
				if (ilace) {
					if (ya&li) continue;
					if ((ya&pi)==pif) continue;
				}
				if (unai_checker == 2 && ((ya + unai_checker_phase) & 1)) continue;

				u32 u4, v4;
				u32 r4, g4, b4;

				xa = FixedCeilToInt(x3);
				xb = FixedCeilToInt(x4);
				if (xa >= xb) continue;
				u4 = u3;  v4 = v3;
				r4 = r3;  g4 = g3;  b4 = b3;

				fixed itmp = i2x(xa) - x3;
				if (itmp != 0) {
					u4 += (du4 * itmp) >> FIXED_BITS;
					v4 += (dv4 * itmp) >> FIXED_BITS;
					r4 += (dr4 * itmp) >> FIXED_BITS;
					g4 += (dg4 * itmp) >> FIXED_BITS;
					b4 += (db4 * itmp) >> FIXED_BITS;
				}

				u4 += fixed_HALF;
				v4 += fixed_HALF;
				r4 += fixed_HALF;
				g4 += fixed_HALF;
				b4 += fixed_HALF;

				if ((xmin - xa) > 0) {
					u4 += du4 * (xmin - xa);
					v4 += dv4 * (xmin - xa);
					r4 += dr4 * (xmin - xa);
					g4 += dg4 * (xmin - xa);
					b4 += db4 * (xmin - xa);
					xa = xmin;
				}
				if (unai_checker == 1 && ((xa + ya + unai_checker_phase) & 1)) { u4 += du4; v4 += dv4; r4 += dr4; g4 += dg4; b4 += db4; xa++; }

				// Set packed Gouraud color and u,v coords for inner driver
				gpu_unai.inn.u = u4;
				gpu_unai.inn.v = v4;
				gpu_unai.inn.gCol = gpuPackGouraudCol(r4, g4, b4);

				if (xb > xmax) xb = xmax;
				if ((xb - xa) > 0) {
					PRIMSTAT_SPAN(xb - xa);
					if (!gpu_unai_sw_off)
						gpuPolySpanDriver(gpu_unai, PixelBase + xa, unai_checker == 1 ? (u32)((xb - xa + 1) >> 1) : (u32)(xb - xa), ya);
				}
			}
		}
	} while (++cur_pass < total_passes);
}

#endif /* __GPU_UNAI_GPU_RASTER_POLYGON_H__ */
