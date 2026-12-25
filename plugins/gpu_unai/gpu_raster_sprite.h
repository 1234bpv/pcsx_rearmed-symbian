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

#ifndef __GPU_UNAI_GPU_RASTER_SPRITE_H__
#define __GPU_UNAI_GPU_RASTER_SPRITE_H__

///////////////////////////////////////////////////////////////////////////////
//  GPU internal sprite drawing functions

// "Pixel skip": the width left of the columns on show, x and u move to the first of them.
static inline s32 spriteSkipColumns(s32 &x0, s32 w, u32 &u0)
{
	const s32 cut = unai_skip_x0 - x0;
	if (cut > 0) { x0 += cut; u0 += cut; w -= cut; }
	return Min2(w, unai_skip_x1 - x0);
}

// Shorter rows cost less than starting the driver again after a skipped one.
#define SPRITE_SKIP_WIDTH 24

void gpuDrawS(PtrUnion packet, const PS gpuSpriteDriver, s32 *w_out, s32 *h_out)
{
	s32 x0, x1, y0, y1;
	u32 u0, v0;

	//NOTE: Must 11-bit sign-extend the whole sum here, not just packet X/Y,
	// or sprites in 1st level of SkullMonkeys disappear when walking right.
	// This now matches behavior of Mednafen and PCSX Rearmed's gpu_neon:
	x0 = GPU_EXPANDSIGN(le16_to_s16(packet.U2[2]) + gpu_unai.DrawingOffset[0]);
	y0 = GPU_EXPANDSIGN(le16_to_s16(packet.U2[3]) + gpu_unai.DrawingOffset[1]);

	u32 w = le16_to_u16(packet.U2[6]) & 0x3ff; // Max width is 1023
	u32 h = le16_to_u16(packet.U2[7]) & 0x1ff; // Max height is 511
	x1 = x0 + w;
	y1 = y0 + h;

	s32 xmin, xmax, ymin, ymax;
	xmin = gpu_unai.DrawingArea[0];	xmax = gpu_unai.DrawingArea[2];
	ymin = gpu_unai.DrawingArea[1];	ymax = gpu_unai.DrawingArea[3];

	u0 = packet.U1[8];
	v0 = packet.U1[9];

	s32 temp;
	temp = ymin - y0;
	if (temp > 0) { y0 = ymin; v0 += temp; }
	if (y1 > ymax) y1 = ymax;
	if (y1 <= y0) return;

	temp = xmin - x0;
	if (temp > 0) { x0 = xmin; u0 += temp; }
	if (x1 > xmax) x1 = xmax;
	x1 -= x0;
	if (x1 <= 0) return;
	*w_out = x1;
	*h_out = y1 - y0;
	PRIMSTAT_SPAN(x1 * (y1 - y0));

	if (unai_skip_page)
		gpuSkipTexture(u0, v0, u0 + x1 - 1, v0 + (y1 - y0) - 1);
	if (unai_skip_runs && !gpu_unai_sw_off) {
		x1 = spriteSkipColumns(x0, x1, u0);
		if (x1 <= 0) return;
	}
	le16_t *Pixel = &gpu_unai.vram[FRAME_OFFSET(x0, y0)];

	gpu_unai.inn.r8 = packet.U1[0];
	gpu_unai.inn.g8 = packet.U1[1];
	gpu_unai.inn.b8 = packet.U1[2];
	gpu_unai.inn.u = u0;
	gpu_unai.inn.v = v0;
	gpu_unai.inn.y0 = y0;
	gpu_unai.inn.y1 = y1;
	// Row checkerboard: only the rows of this phase, one call a row, so the assembler drivers
	// skip them as well; the other rows keep what the buffer held, as polygons do.
	if (unai_checker == 2 && !gpu_unai_sw_off) {
		for (s32 y = y0; y < y1; y++) {
			if ((y + unai_checker_phase) & 1) continue;
			gpu_unai.inn.v = v0 + (y - y0);
			gpu_unai.inn.y0 = y;
			gpu_unai.inn.y1 = y + 1;
			gpuSpriteDriver(Pixel + (y - y0) * FRAME_WIDTH, x1, (u8 *)gpu_unai.inn.TBA, gpu_unai.inn);
		}
		return;
	}
	if (unai_skip_runs && x1 >= SPRITE_SKIP_WIDTH && !gpu_unai_sw_off) {
		for (s32 y = y0, n; y < y1; y += n) {
			n = Min2<s32>(unai_skip_runs[y], y1 - y);
			if (n) {
				gpu_unai.inn.v = v0 + (y - y0);
				gpu_unai.inn.y0 = y;
				gpu_unai.inn.y1 = y + n;
				gpuSpriteDriver(Pixel + (y - y0) * FRAME_WIDTH, x1, (u8 *)gpu_unai.inn.TBA, gpu_unai.inn);
			}
			n += !n;
		}
		return;
	}
	if (!gpu_unai_sw_off)
		gpuSpriteDriver(Pixel, x1, (u8 *)gpu_unai.inn.TBA, gpu_unai.inn);
}

// What is particular to rectangles: bits 12 and 13 of GP0(E1h) mirror them left to right and upside
// down, and one that starts at an odd texel repeats the last texel of every 64 bits read before.
#define SPRITE_REPEAT 1
static inline u32 spriteFlags()
{
	const u32 u0 = gpu_unai.PacketBuffer.U1[8], w = le16_to_u16(gpu_unai.PacketBuffer.U2[6]) & 0x3ff;
	const u32 flip = gpu_unai.GPU_GP1 & 0x3000, block = 32 >> (gpu_unai.TEXT_MODE >> 5);
	return flip | ((u0 & 1) && !(flip & 0x1000) && (u0 & (block - 1)) + w > block ? SPRITE_REPEAT : 0);
}

// Few rectangles need that, so every row is unpacked in the order it is drawn and goes to the driver
// for 16 bits per pixel.
void gpuDrawSUnpacked(PtrUnion packet, const PS gpuSpriteDriver, u32 flip, s32 *w_out, s32 *h_out)
{
	s32 x0 = GPU_EXPANDSIGN(le16_to_s16(packet.U2[2]) + gpu_unai.DrawingOffset[0]);
	s32 y0 = GPU_EXPANDSIGN(le16_to_s16(packet.U2[3]) + gpu_unai.DrawingOffset[1]);
	s32 x1 = Min2<s32>(x0 + (le16_to_u16(packet.U2[6]) & 0x3ff), gpu_unai.DrawingArea[2]);
	s32 y1 = Min2<s32>(y0 + (le16_to_u16(packet.U2[7]) & 0x1ff), gpu_unai.DrawingArea[3]);
	const s32 du = (flip & 0x1000) ? -1 : 1, dv = (flip & 0x2000) ? -1 : 1;
	u32 u0 = packet.U1[8] | (du < 0), v0 = packet.U1[9];

	const s32 left = gpu_unai.DrawingArea[0] - x0, top = gpu_unai.DrawingArea[1] - y0;
	if (left > 0) { x0 += left; u0 += left * du; }
	if (top > 0) { y0 += top; v0 += top * dv; }
	const s32 w = x1 - x0;
	if (w <= 0 || y1 <= y0) return;
	*w_out = w;
	*h_out = y1 - y0;
	PRIMSTAT_SPAN(w * (y1 - y0));
	if (unai_skip_page)
		gpuSkipTexture(0, 0, 255, 255);
	if (gpu_unai_sw_off) return;

	le16_t row[256] __attribute__((aligned(32)));
	const s32 texels = Min2<s32>(w, 256);
	const u32 repeat = (flip & SPRITE_REPEAT) ? (32 >> (gpu_unai.TEXT_MODE >> 5)) - 1 : 0x100;
	const u32 mask = gpu_unai.inn.mask_v00u, u_mask = mask & 0xff, v_mask = mask >> 24;
	const le16_t *clut = gpu_unai.inn.CBA;
	gpu_unai.inn.r8 = packet.U1[0];
	gpu_unai.inn.g8 = packet.U1[1];
	gpu_unai.inn.b8 = packet.U1[2];
	gpu_unai.inn.mask_v00u = 0xff0000ff;
	gpu_unai.inn.u = 0;
	for (s32 y = y0; y < y1; y++, v0 += dv) {
		if (unai_checker == 2 && ((y + unai_checker_phase) & 1)) continue;
		const u8 *t = (const u8 *)gpu_unai.inn.TBA + (v0 & v_mask) * 2048;
		u32 u = u0;
		for (s32 i = 0; i < texels; i++, u += du) {
			const u32 a = ((u & repeat) ? u : u - (repeat != 0x100)) & u_mask;
			if (gpu_unai.TEXT_MODE == 1 << 5) row[i] = clut[(t[a >> 1] >> ((a & 1) << 2)) & 15];
			else if (gpu_unai.TEXT_MODE == 2 << 5) row[i] = clut[t[a]];
			else row[i] = ((const le16_t *)t)[a];
		}
		gpu_unai.inn.v = 0;
		gpu_unai.inn.y0 = y;
		gpu_unai.inn.y1 = y + 1;
		gpuSpriteDriver(&gpu_unai.vram[FRAME_OFFSET(x0, y)], w, (u8 *)row, gpu_unai.inn);
	}
	gpu_unai.inn.mask_v00u = mask;
}

void gpuDrawT(PtrUnion packet, const PT gpuTileDriver, s32 *w_out, s32 *h_out)
{
	s32 x0, x1, y0, y1;

	// This now matches behavior of Mednafen and PCSX Rearmed's gpu_neon:
	x0 = GPU_EXPANDSIGN(le16_to_s16(packet.U2[2]) + gpu_unai.DrawingOffset[0]);
	y0 = GPU_EXPANDSIGN(le16_to_s16(packet.U2[3]) + gpu_unai.DrawingOffset[1]);

	u32 w = le16_to_u16(packet.U2[4]) & 0x3ff; // Max width is 1023
	u32 h = le16_to_u16(packet.U2[5]) & 0x1ff; // Max height is 511
	x1 = x0 + w;
	y1 = y0 + h;

	s32 xmin, xmax, ymin, ymax;
	xmin = gpu_unai.DrawingArea[0];	xmax = gpu_unai.DrawingArea[2];
	ymin = gpu_unai.DrawingArea[1];	ymax = gpu_unai.DrawingArea[3];

	if (y0 < ymin) y0 = ymin;
	if (y1 > ymax) y1 = ymax;
	if (y1 <= y0) return;

	if (x0 < xmin) x0 = xmin;
	if (x1 > xmax) x1 = xmax;
	x1 -= x0;
	if (x1 <= 0) return;
	*w_out = x1;
	*h_out = y1 - y0;
	PRIMSTAT_SPAN(x1 * (y1 - y0));

	if (unai_skip_runs && !gpu_unai_sw_off) {
		u32 u0 = 0;
		x1 = spriteSkipColumns(x0, x1, u0);
		if (x1 <= 0) return;
	}
	const u16 Data = GPU_RGB16(le32_to_u32(packet.U4[0]));
	le16_t *Pixel = &gpu_unai.vram[FRAME_OFFSET(x0, y0)];

	gpu_unai.inn.y0 = y0;
	gpu_unai.inn.y1 = y1;
	if (unai_checker == 2 && !gpu_unai_sw_off) {
		for (s32 y = y0; y < y1; y++) {
			if ((y + unai_checker_phase) & 1) continue;
			gpu_unai.inn.y0 = y;
			gpu_unai.inn.y1 = y + 1;
			gpuTileDriver(Pixel + (y - y0) * FRAME_WIDTH, Data, x1, gpu_unai.inn);
		}
		return;
	}
	if (unai_skip_runs && x1 >= SPRITE_SKIP_WIDTH && !gpu_unai_sw_off) {
		for (s32 y = y0, n; y < y1; y += n) {
			n = Min2<s32>(unai_skip_runs[y], y1 - y);
			if (n) {
				gpu_unai.inn.y0 = y;
				gpu_unai.inn.y1 = y + n;
				gpuTileDriver(Pixel + (y - y0) * FRAME_WIDTH, Data, x1, gpu_unai.inn);
			}
			n += !n;
		}
		return;
	}
	if (!gpu_unai_sw_off)
		gpuTileDriver(Pixel, Data, x1, gpu_unai.inn);
}

#endif /* __GPU_UNAI_GPU_RASTER_SPRITE_H__ */
