/***************************************************************************
 *   Copyright (C) 2007 Ryan Schultz, PCSX-df Team, PCSX team              *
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

/*
* Handles PSX DMA functions.
*/

#include "psxdma.h"
#ifdef __arm__
#include "arm_features.h"
#endif
#include "gpu.h"

#ifndef min
#define min(a, b) ((b) < (a) ? (b) : (a))
#endif
#ifndef PSXDMA_LOG
#define PSXDMA_LOG(...)
#endif

// How fast the guest sees the GPU: 100 - as on console, higher - faster.
// This is a deliberate accuracy trade-off. The game waits for the GPU busy bit and for
// DMA completion, so a shorter duration for both makes it flip buffers more frequently:
// more frames displayed, lower emulation rate. Longer - conversely, the game itself
// skips the frame and builds neither ordering tables nor GP0 commands for it.
// BOTH values must be scaled - gpuIdleAfter and the PSXINT_GPUDMA event:
// the busy bit alone does nothing for a game waiting for the transfer to complete.
int g_gpuSpeedPct = 100;

// Signed type is intentional: in DMA chaining the cycle delta can be negative, and
// an unsigned type would turn it into a huge number instead of "already elapsed".
s32 gpu_scale_cycles(s32 cycles) {
	if (cycles <= 0 || g_gpuSpeedPct == 100 || g_gpuSpeedPct <= 0)
		return cycles;
	return (s32)((long long)cycles * 100 / g_gpuSpeedPct);
}

// Dma0/1 in Mdec.c
// Dma3   in CdRom.c

void spuInterrupt() {
	if (HW_DMA4_CHCR & SWAP32(0x01000000))
	{
		HW_DMA4_CHCR &= SWAP32(~0x01000000);
		DMA_INTERRUPT(4);
	}
}

void psxDma4(u32 madr, u32 bcr, u32 chcr) { // SPU
	u32 words, words_max = 0, words_copy;
	u16 *ptr;

	madr &= ~3;
	ptr = getDmaRam(madr, &words_max);
	if (ptr == INVALID_PTR)
		log_unhandled("bad dma4 madr %x\n", madr);

	words = words_copy = (bcr >> 16) * (bcr & 0xffff);
	if (words_copy > words_max) {
		log_unhandled("bad dma4 madr %x bcr %x\n", madr, bcr);
		words_copy = words_max;
	}

	switch (chcr) {
		case 0x01000201: //cpu to spu transfer
			PSXDMA_LOG("*** DMA4 SPU - mem2spu *** %x addr = %x size = %x\n", chcr, madr, bcr);
			if (ptr == INVALID_PTR)
				break;
			SPU_writeDMAMem(ptr, words_copy * 2, psxRegs.cycle);
			HW_DMA4_MADR = SWAPu32(madr + words_copy * 2);
			// This should be much slower, like 12+ cycles/byte, it's like
			// that because the CPU runs too fast and fifo is not emulated.
			// See also set_dma_end().
			set_event(PSXINT_SPUDMA, words * 4 * 4);
			return;

		case 0x01000200: //spu to cpu transfer
			PSXDMA_LOG("*** DMA4 SPU - spu2mem *** %x addr = %x size = %x\n", chcr, madr, bcr);
			if (ptr == INVALID_PTR)
				break;
			SPU_readDMAMem(ptr, words_copy * 2, psxRegs.cycle);
			psxCpu->Clear(madr, words_copy);

			HW_DMA4_MADR = SWAPu32(madr + words_copy * 4);
			set_event(PSXINT_SPUDMA, words * 4 * 4);
			return;

		default:
			log_unhandled("*** DMA4 SPU - unknown *** %x addr = %x size = %x\n", chcr, madr, bcr);
			break;
	}

	HW_DMA4_CHCR &= SWAP32(~0x01000000);
	DMA_INTERRUPT(4);
}

#if 0
// Taken from PEOPS SOFTGPU
static inline boolean CheckForEndlessLoop(u32 laddr, u32 *lUsedAddr) {
	if (laddr == lUsedAddr[1]) return TRUE;
	if (laddr == lUsedAddr[2]) return TRUE;

	if (laddr < lUsedAddr[0]) lUsedAddr[1] = laddr;
	else lUsedAddr[2] = laddr;

	lUsedAddr[0] = laddr;

	return FALSE;
}

static u32 gpuDmaChainSize(u32 addr) {
	u32 size;
	u32 DMACommandCounter = 0;
	u32 lUsedAddr[3];

	lUsedAddr[0] = lUsedAddr[1] = lUsedAddr[2] = 0xffffff;

	// initial linked list ptr (word)
	size = 1;

	do {
		addr &= 0x1ffffc;

		if (DMACommandCounter++ > 2000000) break;
		if (CheckForEndlessLoop(addr, lUsedAddr)) break;

		// # 32-bit blocks to transfer
		size += psxMu8( addr + 3 );

		// next 32-bit pointer
		addr = psxMu32( addr & ~0x3 ) & 0xffffff;
		size += 1;
	} while (!(addr & 0x800000)); // contrary to some documentation, the end-of-linked-list marker is not actually 0xFF'FFFF
                                  // any pointer with bit 23 set will do.

	return size;
}
#endif

void psxDma2(u32 madr, u32 bcr, u32 chcr) { // GPU
	u32 *ptr, madr_next, *madr_next_p;
	u32 words, words_left, words_max, words_copy;
	s32 cycles_last_cmd = 0;
	int do_walking;
	long cycles_sum;

	madr &= ~3;
	switch (chcr) {
		case 0x01000200: // vram2mem
			PSXDMA_LOG("*** DMA2 GPU - vram2mem *** %x addr = %x size = %x\n", chcr, madr, bcr);
			ptr = getDmaRam(madr, &words_max);
			if (ptr == INVALID_PTR) {
				log_unhandled("bad dma2 madr %x\n", madr);
				break;
			}
			// BA blocks * BS words (word = 32-bits)
			words = words_copy = (bcr >> 16) * (bcr & 0xffff);
			if (words > words_max) {
				log_unhandled("bad dma2 madr %x bcr %x\n", madr, bcr);
				words_copy = words_max;
			}
			GPU_readDataMem(ptr, words_copy);
			psxCpu->Clear(madr, words_copy);

			HW_DMA2_MADR = SWAPu32(madr + words_copy * 4);

			// careful: gpu_state_change() also messes with this
			psxRegs.gpuIdleAfter = psxRegs.cycle + gpu_scale_cycles(words / 4 + 16);
			// already 32-bit word size ((size * 4) / 4)
			set_event(PSXINT_GPUDMA, gpu_scale_cycles(words / 4));
			return;

		case 0x01000201: // mem2vram
			PSXDMA_LOG("*** DMA 2 - GPU mem2vram *** %x addr = %x size = %x\n", chcr, madr, bcr);
			words = words_left = (bcr >> 16) * (bcr & 0xffff);
			while (words_left > 0) {
				ptr = getDmaRam(madr, &words_max);
				if (ptr == INVALID_PTR) {
					log_unhandled("bad2 dma madr %x\n", madr);
					break;
				}
				words_copy = min(words_left, words_max);
				GPU_writeDataMem(ptr, words_copy);
				words_left -= words_copy;
				madr += words_copy * 4;
			}

			HW_DMA2_MADR = SWAPu32(madr);

			// careful: gpu_state_change() also messes with this
			psxRegs.gpuIdleAfter = psxRegs.cycle + gpu_scale_cycles(words / 4 + 16);
			// already 32-bit word size ((size * 4) / 4)
			set_event(PSXINT_GPUDMA, gpu_scale_cycles(words / 4));
			return;

		case 0x01000401: // dma chain
			PSXDMA_LOG("*** DMA 2 - GPU dma chain *** %x addr = %x size = %x\n", chcr, madr, bcr);
			// when not emulating walking progress, end immediately
			// (some games abort the dma and read madr so break out of that logic)
			madr_next = 0xffffff;

			do_walking = Config.GpuListWalking;
			if (do_walking < 0)
				do_walking = Config.hacks.gpu_slow_list_walking;
			madr_next_p = do_walking ? &madr_next : NULL;

			cycles_sum = GPU_dmaChain((u32 *)psxRegs.ptrs.psxM, madr & 0x1fffff,
					madr_next_p, &cycles_last_cmd);

			HW_DMA2_MADR = SWAPu32(madr_next);

			// timing hack with some lame heuristics
			if (Config.gpu_timing_override && (do_walking || cycles_sum > 64)
			    && !(HW_GPU_STATUS & SWAP32(PSXGPU_DHEIGHT | PSXGPU_RGB24)))
				cycles_sum = Config.gpu_timing_override;

			psxRegs.gpuIdleAfter = psxRegs.cycle + gpu_scale_cycles(cycles_sum + cycles_last_cmd);
			set_event(PSXINT_GPUDMA, gpu_scale_cycles(cycles_sum));
			//printf("%u dma2cf: %6ld,%4d %08x %08x %08x %08x\n", psxRegs.cycle,
			//  cycles_sum, cycles_last_cmd, madr, bcr, chcr, HW_DMA2_MADR);
			return;

		default:
			log_unhandled("*** DMA 2 - GPU unknown *** %x addr = %x size = %x\n", chcr, madr, bcr);
			break;
	}

	HW_DMA2_CHCR &= SWAP32(~0x01000000);
	DMA_INTERRUPT(2);
}

void gpuInterrupt() {
	if (HW_DMA2_CHCR == SWAP32(0x01000401) && !(HW_DMA2_MADR & SWAP32(0x800000)))
	{
		u32 madr_next = SWAPu32(HW_DMA2_MADR);
		s32 cycles_sum = psxRegs.gpuIdleAfter - psxRegs.cycle;
		s32 cycles_last_cmd = 0;

		do {
			cycles_sum += gpu_scale_cycles(cycles_last_cmd);
			cycles_sum += gpu_scale_cycles(GPU_dmaChain((u32 *)psxRegs.ptrs.psxM,
					madr_next & 0x1fffff, &madr_next, &cycles_last_cmd));
		}
		while (cycles_sum <= 0 && !(madr_next & 0x800000));
		HW_DMA2_MADR = SWAPu32(madr_next);
		psxRegs.gpuIdleAfter = psxRegs.cycle + cycles_sum + gpu_scale_cycles(cycles_last_cmd);
		set_event(PSXINT_GPUDMA, cycles_sum);
		//printf("%u dma2cn: %6d,%4d %08x\n", psxRegs.cycle, cycles_sum,
		//  cycles_last_cmd, HW_DMA2_MADR);
		return;
	}
	if (HW_DMA2_CHCR & SWAP32(0x01000000))
	{
		HW_DMA2_CHCR &= SWAP32(~0x01000000);
		DMA_INTERRUPT(2);
	}
}

void psxAbortDma2() {
	psxRegs.gpuIdleAfter = psxRegs.cycle + gpu_scale_cycles(32);
}

// Links count words downwards from mem, each to the one below it. Returns the word below the last one.
static u32 *link_table(u32 *mem, u32 madr, u32 count)
{
	u32 next = (madr - 4) & 0xffffff;

#ifdef HAVE_ARMV6
	if (count >= 8) {
		asm volatile(
			"	sub r9, %[next], #4\n"
			"	sub r8, %[next], #8\n"
			"	sub r7, %[next], #12\n"
			"	sub r6, %[next], #16\n"
			"	sub r5, %[next], #20\n"
			"	sub r4, %[next], #24\n"
			"	sub r3, %[next], #28\n"
			"	mov r10, %[next]\n"
			"	add %[mem], %[mem], #4\n"
			"	sub %[count], %[count], #8\n"
			"0:\n"
			"	stmdb %[mem]!, {r3-r10}\n"
			"	sub r3, r3, #32\n"
			"	sub r4, r4, #32\n"
			"	sub r5, r5, #32\n"
			"	sub r6, r6, #32\n"
			"	sub r7, r7, #32\n"
			"	sub r8, r8, #32\n"
			"	sub r9, r9, #32\n"
			"	sub r10, r10, #32\n"
			"	subs %[count], %[count], #8\n"
			"	bge 0b\n"
			"	add %[count], %[count], #8\n"
			"	mov %[next], r10\n"
			"	sub %[mem], %[mem], #4\n"
			: [mem] "+r" (mem), [next] "+r" (next), [count] "+r" (count)
			: : "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "cc", "memory");
	}
#endif
	for (; count > 0; count--, next -= 4)
		*mem-- = SWAP32(next & 0xffffff);
	return mem;
}

void psxDma6(u32 madr, u32 bcr, u32 chcr) {
	u32 words, words_max;
	u32 *mem;

	PSXDMA_LOG("*** DMA6 OT *** %x addr = %x size = %x\n", chcr, madr, bcr);

	if (chcr == 0x11000002) {
		madr &= ~3;
		mem = getDmaRam(madr, &words_max);
		if (mem == INVALID_PTR) {
			log_unhandled("bad6 dma madr %x\n", madr);
			HW_DMA6_CHCR &= SWAP32(~0x11000000);
			DMA_INTERRUPT(6);
			return;
		}

		// already 32-bit size
		words = bcr;

		words_max = mem - (u32 *)psxRegs.ptrs.psxM;
		mem = link_table(mem, madr, bcr < words_max ? bcr : words_max);
		*++mem = SWAP32(0xffffff);

		// halted
		psxRegs.cycle += words;
		set_event(PSXINT_GPUOTCDMA, 16);
		return;
	}
	else {
		// Unknown option
		log_unhandled("*** DMA6 OT - unknown *** %x addr = %x size = %x\n", chcr, madr, bcr);
	}

	HW_DMA6_CHCR &= SWAP32(~0x11000000);
	DMA_INTERRUPT(6);
}

void gpuotcInterrupt()
{
	if (HW_DMA6_CHCR & SWAP32(0x01000000))
	{
		HW_DMA6_CHCR &= SWAP32(~0x11000000);
		DMA_INTERRUPT(6);
	}
}
