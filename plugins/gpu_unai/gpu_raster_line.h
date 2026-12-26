/***************************************************************************
*   Copyright (C) 2010 PCSX4ALL Team                                      *
*   Copyright (C) 2010 Unai                                               *
*   Copyright (C) 2016 Senquack (dansilsby <AT> gmail <DOT> com)          *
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

#ifndef __GPU_UNAI_GPU_RASTER_LINE_H__
#define __GPU_UNAI_GPU_RASTER_LINE_H__

///////////////////////////////////////////////////////////////////////////////
//  GPU internal line drawing functions
//
// The steps of the PlayStation: along the longer axis from the left end (from the second point if
// both are at one column), the other coordinate in 32.32 and the colours in 8.12. Pixels of one
// row or column go to gpuPixelSpanFn at once.

static inline int lineDitherColour(int c, int d)
{
	c += d;
	return c < 0 ? 0 : c > 255 ? 31 : c >> 3;
}

static void gpuDrawLine(int x0, int y0, u32 c0, int x1, int y1, u32 c1, bool gouraud,
	const PSD gpuPixelSpanDriver, bool dither)
{
	if (gpu_unai_sw_off) return;
	// The offset is in already: the leftmost and the topmost point wrap at 11 bits, as in polyUseTriangle().
	const int left = Min2(x0, x1), top = Min2(y0, y1);
	const int wx = GPU_EXPANDSIGN(left) - left, wy = GPU_EXPANDSIGN(top) - top;
	x0 += wx; x1 += wx; y0 += wy; y1 += wy;
	int dx = x1 - x0, dy = y1 - y0;
	const int k = Max2(dx < 0 ? -dx : dx, dy < 0 ? -dy : dy);
	if (dx >= CHKMAX_X || dx <= -CHKMAX_X || dy >= CHKMAX_Y || dy <= -CHKMAX_Y)
		return;
	if (dx <= 0 && k) {
		SwapValues(x0, x1);
		SwapValues(y0, y1);
		SwapValues(c0, c1);
		dx = -dx; dy = -dy;
	}

	const bool wide = dx == k;
	const int xmin = gpu_unai.DrawingArea[0], xmax = gpu_unai.DrawingArea[2] - 1;
	const int ymin = gpu_unai.DrawingArea[1], ymax = gpu_unai.DrawingArea[3] - 1;
	const int start = wide ? x0 : y0, lo = wide ? xmin : ymin, hi = wide ? xmax : ymax;
	const int nlo = wide ? ymin : xmin, nhi = wide ? ymax : xmax;
	const int dn = wide ? dy : dx, sign = !wide && dy < 0 ? -1 : 1;

	int i = Max2(0, sign > 0 ? lo - start : start - hi);
	const int last = Min2(k, sign > 0 ? hi - start : start - lo);
	if (i > last) return;

	s64 step = 0;  // rounded away from zero
	if (dn) {
		const u32 a = (u32)(dn < 0 ? -dn : dn) << 16, r = a % k;
		step = ((s64)(a / k) << 16) + ((r << 16) + k - 1) / k;
		if (dn < 0) step = -step;
	}
	s64 n = ((s64)(wide ? y0 : x0) << 32) + 0x80000000u - (!wide || dn < 0 ? 1024 : 0) + step * i;

	GouraudColor g;
	const u32 r0 = ((c0 & 0xff) << 16) + 0x8000;
	const u32 g0 = ((c0 >> 8 & 0xff) << 16) + 0x8000;
	const u32 b0 = ((c0 >> 16 & 0xff) << 16) + 0x8000;
	g.r_incr = g.g_incr = g.b_incr = 0;
	if (gouraud && k) {
		g.r_incr = (((int)(c1 & 0xff) - (int)(c0 & 0xff)) * 4096 / k) * 16;
		g.g_incr = (((int)(c1 >> 8 & 0xff) - (int)(c0 >> 8 & 0xff)) * 4096 / k) * 16;
		g.b_incr = (((int)(c1 >> 16 & 0xff) - (int)(c0 >> 16 & 0xff)) * 4096 / k) * 16;
	}

	static const s8 matrix[4][4] = {{-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};
	const ptrdiff_t incr = wide ? FRAME_BYTES_PER_PIXEL : sign * FRAME_BYTE_STRIDE;
	const uintptr_t col16 = GPU_RGB16(c0);

	while (i <= last) {
		const int at = (int)(n >> 32), from = i, major = start + sign * i;
		do {
			n += step;
			i++;
		} while (i <= last && (int)(n >> 32) == at && !dither);
		if (at < nlo || at > nhi)
			continue;
		g.r = r0 + from * g.r_incr;
		g.g = g0 + from * g.g_incr;
		g.b = b0 + from * g.b_incr;
		const int x = wide ? major : at, y = wide ? at : major;
		le16_t *dst = &gpu_unai.vram[FRAME_OFFSET(x, y)];
		uintptr_t data = col16;
		if (dither) {
			const int d = matrix[y & 3][x & 3];
			const u32 r = lineDitherColour(g.r >> 16, d), gr = lineDitherColour(g.g >> 16, d);
			const u32 b = lineDitherColour(g.b >> 16, d);
			data = r | gr << 5 | b << 10;
			g.r = r << 19; g.g = gr << 19; g.b = b << 19;
		}
		gpuPixelSpanDriver(dst, gouraud ? (uintptr_t)&g : data, incr, i - from);
	}
}

void gpuDrawLineF(PtrUnion packet, const PSD gpuPixelSpanDriver, bool dither)
{
	const u32 c = le32_to_u32(packet.U4[0]);
	gpuDrawLine(GPU_EXPANDSIGN(le16_to_s16(packet.U2[2])) + gpu_unai.DrawingOffset[0],
		GPU_EXPANDSIGN(le16_to_s16(packet.U2[3])) + gpu_unai.DrawingOffset[1], c,
		GPU_EXPANDSIGN(le16_to_s16(packet.U2[4])) + gpu_unai.DrawingOffset[0],
		GPU_EXPANDSIGN(le16_to_s16(packet.U2[5])) + gpu_unai.DrawingOffset[1], c,
		false, gpuPixelSpanDriver, dither);
}

void gpuDrawLineG(PtrUnion packet, const PSD gpuPixelSpanDriver, bool dither)
{
	gpuDrawLine(GPU_EXPANDSIGN(le16_to_s16(packet.U2[2])) + gpu_unai.DrawingOffset[0],
		GPU_EXPANDSIGN(le16_to_s16(packet.U2[3])) + gpu_unai.DrawingOffset[1],
		le32_to_u32(packet.U4[0]),
		GPU_EXPANDSIGN(le16_to_s16(packet.U2[6])) + gpu_unai.DrawingOffset[0],
		GPU_EXPANDSIGN(le16_to_s16(packet.U2[7])) + gpu_unai.DrawingOffset[1],
		le32_to_u32(packet.U4[2]), true, gpuPixelSpanDriver, dither);
}

#endif /* __GPU_UNAI_GPU_RASTER_LINE_H__ */
