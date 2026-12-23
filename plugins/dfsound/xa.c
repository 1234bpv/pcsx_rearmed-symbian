/***************************************************************************
                            xa.c  -  description
                             -------------------
    begin                : Wed May 15 2002
    copyright            : (C) 2002 by Pete Bernert
    email                : BlackDove@addcom.de
 ***************************************************************************/
/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version. See also the license.txt file for *
 *   additional informations.                                              *
 *                                                                         *
 ***************************************************************************/

#include "stdafx.h"
#include "spu.h"
#define _IN_XA
#include <stdint.h>
#include "../../include/psemu_plugin_defs.h"

// will be included from spu.c
#ifdef _IN_SPU

////////////////////////////////////////////////////////////////////////
// XA GLOBALS
////////////////////////////////////////////////////////////////////////

static int gauss_ptr = 0;
static int gauss_window[8] = {0, 0, 0, 0, 0, 0, 0, 0};

#define gvall0 gauss_window[gauss_ptr]
#define gvall(x) gauss_window[(gauss_ptr+x)&3]
#define gvalr0 gauss_window[4+gauss_ptr]
#define gvalr(x) gauss_window[4+((gauss_ptr+x)&3)]

////////////////////////////////////////////////////////////////////////
// MIX XA & CDDA
////////////////////////////////////////////////////////////////////////

INLINE void SkipCD(int ns_to, int decode_pos)
{
 int cursor = decode_pos;
 int ns;

 if(spu.XAPlay != spu.XAFeed)
 {
  for(ns = 0; ns < ns_to*2; ns += 2)
   {
    if(spu.XAPlay != spu.XAFeed) spu.XAPlay++;
    if(spu.XAPlay == spu.XAEnd) spu.XAPlay=spu.XAStart;

    spu.spuMem[cursor] = 0;
    spu.spuMem[cursor + 0x400/2] = 0;
    cursor = (cursor + 1) & 0x1ff;
   }
 }
 else if(spu.CDDAPlay != spu.CDDAFeed)
 {
  for(ns = 0; ns < ns_to*2; ns += 2)
   {
    if(spu.CDDAPlay != spu.CDDAFeed) spu.CDDAPlay++;
    if(spu.CDDAPlay == spu.CDDAEnd) spu.CDDAPlay=spu.CDDAStart;

    spu.spuMem[cursor] = 0;
    spu.spuMem[cursor + 0x400/2] = 0;
    cursor = (cursor + 1) & 0x1ff;
   }
 }
 spu.XALastVal = 0;
}

#ifdef HAVE_ARMV6
// asm code; count is even and above 0, cd_copy is aligned to a word, gains are pairs of s16
extern void mix_cd(int *SSumLR, const unsigned int *src, unsigned short *cd_copy,
  int count, int l_gains, int r_gains);
extern void add_level(int *SSumLR, int count, int l, int r);
extern void fill_samples(unsigned short *dst, int count, int value);
#else
static void add_level(int *SSumLR, int count, int l, int r)
{
 int i;
 for (i = 0; i < count; i++)
  {
   SSumLR[i * 2] += l;
   SSumLR[i * 2 + 1] += r;
  }
}

static void fill_samples(unsigned short *dst, int count, int value)
{
 while (count-- > 0)
  *dst++ = value;
}
#endif

// The ring is empty: the same value till the end.
static void mix_cd_value(int *SSumLR, int *RVB, int ns_to, int cursor, uint32_t v,
  int vll, int vrl, int vlr, int vrr)
{
 int l1 = (short)v, r1 = (short)(v >> 16);
 int l = (l1 * vll + r1 * vrl) >> 15;
 int r = (r1 * vrr + l1 * vlr) >> 15;
 int n;

 ssat32_to_16(l);
 ssat32_to_16(r);
 if ((l | r) && (spu.spuCtrl & CTRL_CD))
  add_level(SSumLR, ns_to, l, r);
 if ((l | r) && (spu.spuCtrl & CTRL_CDREVERB))
  add_level(RVB, ns_to, l, r);
 for (; ns_to > 0; ns_to -= n)
  {
   n = 0x200 - cursor;
   if (n > ns_to)
    n = ns_to;
   fill_samples(spu.spuMem + cursor, n, HTOLE16(v));
   fill_samples(spu.spuMem + cursor + 0x400/2, n, HTOLE16(v >> 16));
   cursor = (cursor + n) & 0x1ff;
  }
}

// Play from the ring of XA or CDDA, an empty one repeats the last value.
static noinline void mix_cd_ring(int *SSumLR, int *RVB, int ns_to, int cursor,
  unsigned int **ring_play, const unsigned int *feed,
  unsigned int *start, const unsigned int *end)
{
 int vll = spu.iLeftXAVol * spu.cdv.ll >> 7;
 int vrl = spu.iLeftXAVol * spu.cdv.rl >> 7;
 int vlr = spu.iRightXAVol * spu.cdv.lr >> 7;
 int vrr = spu.iRightXAVol * spu.cdv.rr >> 7;
 unsigned short *mem = spu.spuMem;
 unsigned int *play = *ring_play;
 uint32_t v = spu.XALastVal;
 int ctrl = spu.spuCtrl;
 int l1, r1, l, r;
#ifdef HAVE_ARMV6
 int packed = !(((vll + 0x8000) | (vrl + 0x8000) | (vlr + 0x8000) | (vrr + 0x8000)) & ~0xffff)
   && (ctrl & (CTRL_CD | CTRL_CDREVERB)) == CTRL_CD;
#endif

 while (ns_to > 0)
  {
#ifdef HAVE_ARMV6
   if (packed && !(cursor & 1))
    {
     int count = (play <= feed ? feed : end) - play;
     if (count > ns_to) count = ns_to;
     if (count > 0x200 - cursor) count = 0x200 - cursor;
     count &= ~1;
     if (count > 0)
      {
       mix_cd(SSumLR, play, &mem[cursor], count,
         (vll & 0xffff) | (vrl << 16), (vlr & 0xffff) | (vrr << 16));
       SSumLR += count * 2;
       cursor = (cursor + count) & 0x1ff;
       ns_to -= count;
       play += count;
       v = play[-1];
       if (play == end) play = start;
       continue;
      }
    }
#endif
   if (play == feed && play != end)
    {
     mix_cd_value(SSumLR, RVB, ns_to, cursor, v, vll, vrl, vlr, vrr);
     break;
    }
   v = *play++;
   if (play == end) play = start;

   l1 = (short)v, r1 = (short)(v >> 16);
   l = (l1 * vll + r1 * vrl) >> 15;
   r = (r1 * vrr + l1 * vlr) >> 15;
   ssat32_to_16(l);
   ssat32_to_16(r);
   if (ctrl & CTRL_CD)
    {
     SSumLR[0] += l;
     SSumLR[1] += r;
    }
   if (unlikely(ctrl & CTRL_CDREVERB))
    {
     RVB[0] += l;
     RVB[1] += r;
    }
   SSumLR += 2;
   RVB += 2;

   mem[cursor] = HTOLE16(v);
   mem[cursor + 0x400/2] = HTOLE16(v >> 16);
   cursor = (cursor + 1) & 0x1ff;
   ns_to--;
  }
 *ring_play = play;
 spu.XALastVal = v;
}

INLINE void MixCD(int *SSumLR, int *RVB, int ns_to, int decode_pos)
{
 int cursor = decode_pos;
 int ns;

 // note: spu volume doesn't affect cd capture
 if ((spu.cdv.ll | spu.cdv.lr | spu.cdv.rl | spu.cdv.rr) == 0)
 {
  SkipCD(ns_to, decode_pos);
  return;
 }

 if(spu.XAPlay != spu.XAFeed || spu.XARepeat > 0)
 {
  if(spu.XAPlay == spu.XAFeed)
   spu.XARepeat--;

  mix_cd_ring(SSumLR, RVB, ns_to, cursor,
    &spu.XAPlay, spu.XAFeed, spu.XAStart, spu.XAEnd);
 }
 // occasionally CDDAFeed underflows by a few samples due to poor timing,
 // hence this 'ns_to < 8'
 else if(spu.CDDAPlay != spu.CDDAFeed || ns_to < 8)
 {
  mix_cd_ring(SSumLR, RVB, ns_to, cursor,
    &spu.CDDAPlay, spu.CDDAFeed, spu.CDDAStart, spu.CDDAEnd);
 }
 else if (spu.cdClearSamples > 0)
 {
  for(ns = 0; ns < ns_to; ns++)
   {
    spu.spuMem[cursor] = spu.spuMem[cursor + 0x400/2] = 0;
    cursor = (cursor + 1) & 0x1ff;
   }
  spu.cdClearSamples -= ns_to;
  spu.XALastVal = 0;
 }
}

////////////////////////////////////////////////////////////////////////
// small linux time helper... only used for watchdog
////////////////////////////////////////////////////////////////////////

#if 0
static unsigned long timeGetTime_spu()
{
#if defined(NO_OS)
 return 0;
#elif defined(_WIN32)
 return GetTickCount();
#else
 struct timeval tv;
 gettimeofday(&tv, 0);                                 // well, maybe there are better ways
 return tv.tv_sec * 1000 + tv.tv_usec/1000;            // to do that, but at least it works
#endif
}
#endif

////////////////////////////////////////////////////////////////////////
// FEED XA 
////////////////////////////////////////////////////////////////////////

// Without interpolation, sinc is 16.16.
static void feed_xa_nearest(const xa_decode_t *xap, int count, int sinc)
{
 const uint32_t *stereo = (const uint32_t *)xap->pcm;
 const uint16_t *mono = (const uint16_t *)xap->pcm;
 unsigned int *start = spu.XAStart, *end = spu.XAEnd;
 unsigned int *feed = spu.XAFeed, *play = spu.XAPlay;
 uint32_t pos = 0;

 while (count > 0)
  {
   int run = (feed < play ? play : end) - feed;
   if (run > count) run = count;
   count -= run;

   if (xap->stereo)
    for (; run > 0; run--, pos += sinc)
     *feed++ = stereo[pos >> 16];
   else
    for (; run > 0; run--, pos += sinc)
     *feed++ = mono[pos >> 16] * 0x10001u;

   if (feed == end) feed = start;
   if (feed == play)
    {
     if (play != start) feed = play - 1;
     break;
    }
  }
 spu.XAFeed = feed;
}

void FeedXA(const xa_decode_t *xap)
{
 int sinc,spos,i,iSize,iPlace,vl,vr;

 if(!spu.bSPUIsOpen) return;

 spu.XARepeat  = 3;                                    // set up repeat

#if 0//def XA_HACK
 iSize=((45500*xap->nsamples)/xap->freq);              // get size
#else
 iSize=((44100*xap->nsamples)/xap->freq);              // get size
#endif
 if(!iSize) return;                                    // none? bye

 if(spu.XAFeed<spu.XAPlay) iPlace=spu.XAPlay-spu.XAFeed; // how much space in my buf?
 else              iPlace=(spu.XAEnd-spu.XAFeed) + (spu.XAPlay-spu.XAStart);

 if(iPlace==0) return;                                 // no place at all

 //----------------------------------------------------//
#if 0
 if(spu_config.iXAPitch)                               // pitch change option?
  {
   static DWORD dwLT=0;
   static DWORD dwFPS=0;
   static int   iFPSCnt=0;
   static int   iLastSize=0;
   static DWORD dwL1=0;
   DWORD dw=timeGetTime_spu(),dw1,dw2;

   iPlace=iSize;

   dwFPS+=dw-dwLT;iFPSCnt++;

   dwLT=dw;
                                       
   if(iFPSCnt>=10)
    {
     if(!dwFPS) dwFPS=1;
     dw1=1000000/dwFPS; 
     if(dw1>=(dwL1-100) && dw1<=(dwL1+100)) dw1=dwL1;
     else dwL1=dw1;
     dw2=(xap->freq*100/xap->nsamples);
     if((!dw1)||((dw2+100)>=dw1)) iLastSize=0;
     else
      {
       iLastSize=iSize*dw2/dw1;
       if(iLastSize>iPlace) iLastSize=iPlace;
       iSize=iLastSize;
      }
     iFPSCnt=0;dwFPS=0;
    }
   else
    {
     if(iLastSize) iSize=iLastSize;
    }
  }
#endif
 //----------------------------------------------------//

 spos=0x10000L;
 sinc = (xap->nsamples << 16) / iSize;                 // calc freq by num / size

 if (spu_config.iUseInterpolation != 2)
  {
   feed_xa_nearest(xap, iSize, sinc);
   return;
  }

 if(xap->stereo)
{
   uint32_t * pS=(uint32_t *)xap->pcm;
   uint32_t l=0;

#if 0
   if(spu_config.iXAPitch)
    {
     int32_t l1,l2;short s;
     for(i=0;i<iSize;i++)
      {
       if(spu_config.iUseInterpolation==2)
        {
         while(spos>=0x10000L)
          {
           l = *pS++;
           gauss_window[gauss_ptr] = (short)LOWORD(l);
           gauss_window[4+gauss_ptr] = (short)HIWORD(l);
           gauss_ptr = (gauss_ptr+1) & 3;
           spos -= 0x10000L;
          }
         vl = (spos >> 6) & ~3;
         vr=(gauss[vl]*gvall0) >> 15;
         vr+=(gauss[vl+1]*gvall(1)) >> 15;
         vr+=(gauss[vl+2]*gvall(2)) >> 15;
         vr+=(gauss[vl+3]*gvall(3)) >> 15;
         l= vr & 0xffff;
         vr=(gauss[vl]*gvalr0) >> 15;
         vr+=(gauss[vl+1]*gvalr(1)) >> 15;
         vr+=(gauss[vl+2]*gvalr(2)) >> 15;
         vr+=(gauss[vl+3]*gvalr(3)) >> 15;
         l |= vr << 16;
        }
       else
        {
         while(spos>=0x10000L)
          {
           l = *pS++;
           spos -= 0x10000L;
          }
        }

       s=(short)LOWORD(l);
       l1=s;
       l1=(l1*iPlace)/iSize;
       ssat32_to_16(l1);
       s=(short)HIWORD(l);
       l2=s;
       l2=(l2*iPlace)/iSize;
       ssat32_to_16(l2);
       l=(l1&0xffff)|(l2<<16);

       *spu.XAFeed++=l;

       if(spu.XAFeed==spu.XAEnd) spu.XAFeed=spu.XAStart;
       if(spu.XAFeed==spu.XAPlay)
        {
         if(spu.XAPlay!=spu.XAStart) spu.XAFeed=spu.XAPlay-1;
         break;
        }

       spos += sinc;
      }
    }
   else
#endif
    {
     for(i=0;i<iSize;i++)
      {
       if(spu_config.iUseInterpolation==2)
        {
         while(spos>=0x10000L)
          {
           l = *pS++;
           gauss_window[gauss_ptr] = (short)LOWORD(l);
           gauss_window[4+gauss_ptr] = (short)HIWORD(l);
           gauss_ptr = (gauss_ptr+1) & 3;
           spos -= 0x10000L;
          }
         vl = (spos >> 6) & ~3;
         vr=(gauss[vl]*gvall0) >> 15;
         vr+=(gauss[vl+1]*gvall(1)) >> 15;
         vr+=(gauss[vl+2]*gvall(2)) >> 15;
         vr+=(gauss[vl+3]*gvall(3)) >> 15;
         l= vr & 0xffff;
         vr=(gauss[vl]*gvalr0) >> 15;
         vr+=(gauss[vl+1]*gvalr(1)) >> 15;
         vr+=(gauss[vl+2]*gvalr(2)) >> 15;
         vr+=(gauss[vl+3]*gvalr(3)) >> 15;
         l |= vr << 16;
        }
       else
        {
         while(spos>=0x10000L)
          {
           l = *pS++;
           spos -= 0x10000L;
          }
        }

       *spu.XAFeed++=l;

       if(spu.XAFeed==spu.XAEnd) spu.XAFeed=spu.XAStart;
       if(spu.XAFeed==spu.XAPlay)
        {
         if(spu.XAPlay!=spu.XAStart) spu.XAFeed=spu.XAPlay-1;
         break;
        }

       spos += sinc;
      }
    }
  }
 else
  {
   unsigned short * pS=(unsigned short *)xap->pcm;
   uint32_t l;short s=0;

#if 0
   if(spu_config.iXAPitch)
    {
     int32_t l1;
     for(i=0;i<iSize;i++)
      {
       if(spu_config.iUseInterpolation==2)
        {
         while(spos>=0x10000L)
          {
           gauss_window[gauss_ptr] = (short)*pS++;
           gauss_ptr = (gauss_ptr+1) & 3;
           spos -= 0x10000L;
          }
         vl = (spos >> 6) & ~3;
         vr=(gauss[vl]*gvall0) >> 15;
         vr+=(gauss[vl+1]*gvall(1)) >> 15;
         vr+=(gauss[vl+2]*gvall(2)) >> 15;
         vr+=(gauss[vl+3]*gvall(3)) >> 15;
         l1=s= vr;
         l1 &= 0xffff;
        }
       else
        {
         while(spos>=0x10000L)
          {
           s = *pS++;
           spos -= 0x10000L;
          }
         l1=s;
        }

       l1=(l1*iPlace)/iSize;
       ssat32_to_16(l1);
       l=(l1&0xffff)|(l1<<16);
       *spu.XAFeed++=l;

       if(spu.XAFeed==spu.XAEnd) spu.XAFeed=spu.XAStart;
       if(spu.XAFeed==spu.XAPlay)
        {
         if(spu.XAPlay!=spu.XAStart) spu.XAFeed=spu.XAPlay-1;
         break;
        }

       spos += sinc;
      }
    }
   else
#endif
    {
     for(i=0;i<iSize;i++)
      {
       if(spu_config.iUseInterpolation==2)
        {
         while(spos>=0x10000L)
          {
           gauss_window[gauss_ptr] = (short)*pS++;
           gauss_ptr = (gauss_ptr+1) & 3;
           spos -= 0x10000L;
          }
         vl = (spos >> 6) & ~3;
         vr=(gauss[vl]*gvall0) >> 15;
         vr+=(gauss[vl+1]*gvall(1)) >> 15;
         vr+=(gauss[vl+2]*gvall(2)) >> 15;
         vr+=(gauss[vl+3]*gvall(3)) >> 15;
         l=s= vr;
        }
       else
        {
         while(spos>=0x10000L)
          {
           s = *pS++;
           spos -= 0x10000L;
          }
         l=s;
        }

       l &= 0xffff;
       *spu.XAFeed++=(l|(l<<16));

       if(spu.XAFeed==spu.XAEnd) spu.XAFeed=spu.XAStart;
       if(spu.XAFeed==spu.XAPlay)
        {
         if(spu.XAPlay!=spu.XAStart) spu.XAFeed=spu.XAPlay-1;
         break;
        }

       spos += sinc;
      }
    }
  }
}

////////////////////////////////////////////////////////////////////////
// FEED CDDA
////////////////////////////////////////////////////////////////////////

void FeedCDDA(unsigned char *pcm, int nBytes)
{
 int space;
 space=(spu.CDDAPlay-spu.CDDAFeed-1)*4 & (CDDA_BUFFER_SIZE - 1);
 if (space < nBytes) {
  log_unhandled("FeedCDDA: %d/%d\n", nBytes, space);
  return;
 }

 while(nBytes>0)
  {
   if(spu.CDDAFeed==spu.CDDAEnd) spu.CDDAFeed=spu.CDDAStart;
   space=(spu.CDDAPlay-spu.CDDAFeed-1)*4 & (CDDA_BUFFER_SIZE - 1);
   if(spu.CDDAFeed+space/4>spu.CDDAEnd)
    space=(spu.CDDAEnd-spu.CDDAFeed)*4;
   if(space>nBytes)
    space=nBytes;

   memcpy(spu.CDDAFeed,pcm,space);
   spu.CDDAFeed+=space/4;
   nBytes-=space;
   pcm+=space;
  }
}

#endif
// vim:shiftwidth=1:expandtab
