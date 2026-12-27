/*
 * SPU voices mixed by the ARM7 of OMAP2420 (Nokia N95, E90), after spu_c64x.c.
 * The image it runs is this same spu.c with do_channel_work() working on copies in the ARM7's own memory.
 *
 * This work is licensed under the terms of GNU GPL version 2 or later.
 */

#include <stddef.h>
#include "../../../src/symbian/arm7spu.h"

/* what the ARM7 gets with every piece of work */
struct arm7_block {
 REVERBInfo rvb;
 SPUConfig cfg;
 unsigned int noise_count, noise_val;
 char work[offsetof(struct work_item, SSumLR)];
};

/* the sizes the image was built with: ref_sizes in arm7ps1/ref.c */
typedef char arm7_block_size[sizeof(struct arm7_block) == 1272 ? 1 : -1];
typedef char arm7_slot_size[sizeof(struct arm7_block) <= A7_MIX_STEP && NSSIZE * 8 <= A7_SUM_STEP ? 1 : -1];
typedef char arm7_sb_size[sizeof(sample_buf) * (MAXCHAN + 1) == 1600 ? 1 : -1];

static struct {
 unsigned char *win;
 unsigned char *own_ram; // the sound memory while the ARM7 is off
 enum { A7_IDLE, A7_MIXES, A7_UNPACKS } busy;
 int dead, stale;
 unsigned int given; // pieces that the ARM7 has now
 int sb_there; // the ARM7 has the state of the voices
 unsigned int items, packs, by_arm11, waited, wait_ticks, submit_ticks, flushes;
} a7;

/* the next block of the disc image */
static struct {
 enum { UNP_NONE, UNP_WAITS, UNP_RUNS, UNP_READY } state;
 int block;
 unsigned int size, unpacked;
 unsigned int started, taken, late, late_ticks, same, bad;
} unp;

/* sound memory that the mixing itself writes: capture buffers and reverb */
static void a7_flush_mixed(void)
{
 arm7_flush(A7_RAM + 0x800, 0x800);
 if (spu.rvb->StartAddr)
  arm7_flush(A7_RAM + spu.rvb->StartAddr * 2, (0x40000 - spu.rvb->StartAddr) * 2);
}

/* the ARM11 mixes the same once more and compares; bench only */
int g_arm7Check;
#ifdef PS1_BENCH
int g_arm7Die; /* after so many pieces the ARM7 is left without its sign of life */
static struct {
 struct work_item work[WORK_MAXCNT];
 sample_buf sb[MAXCHAN + 1];
 unsigned int noise_count, noise_val, same, bad;
} chk;

static void a7_check_before(void)
{
 arm7_flush(A7_SB, sizeof(chk.sb));
 memcpy(chk.sb, a7.win + A7_SB, sizeof(chk.sb));
 chk.noise_count = spu.dwNoiseCount;
 chk.noise_val = spu.dwNoiseVal;
}

static void a7_check_after(void)
{
 sample_buf *sb = spu.sb_thread;
 unsigned int i, ok = 1;

 arm7_flush(A7_SB, sizeof(chk.sb));
 spu.sb_thread = chk.sb;
 spu.dwNoiseCount = chk.noise_count;
 spu.dwNoiseVal = chk.noise_val;
 for (i = worker->i_done; i != worker->i_done + a7.given; i++) {
  struct work_item *work = &chk.work[i & WORK_I_MASK];
  memset(work->SSumLR, 0, sizeof(work->SSumLR));
  do_channel_work(work);
  ok &= !memcmp(work->SSumLR, worker->i[i & WORK_I_MASK].SSumLR, work->ns_to * 8);
 }
 spu.sb_thread = sb;
 ok = ok && !memcmp(chk.sb, sb, sizeof(chk.sb[0]) * MAXCHAN)
  && spu.dwNoiseCount == arm7_result(0) && spu.dwNoiseVal == arm7_result(1);
 if (ok) chk.same += a7.given; else chk.bad += a7.given;
}
#endif

/* everything that waits, in one piece of work */
static void a7_submit(void)
{
 unsigned int first = worker->i_done, count = worker->i_ready - first;
 unsigned int i, slot, channels = 0, t = arm7_ticks();

#ifdef PS1_BENCH
 if (g_arm7Die && a7.items >= g_arm7Die)
  arm7_abandon();
#endif
 for (i = first; i != first + count; i++)
  channels |= worker->i[i & WORK_I_MASK].channels_on;
 // a line that the ARM11 has written must not land later on what the ARM7 writes
 if (!a7.sb_there)
  a7_flush_mixed();
 else if (channels & 0x0a)
  arm7_flush(A7_RAM + 0x800, 0x800);
 if (!a7.sb_there) {
  arm7_flush(A7_SB, sizeof(sample_buf) * (MAXCHAN + 1));
  arm7_submit(A7_CMD_SB_IN, 0);
  if (!arm7_wait(50)) {
   a7.dead = 1;
   return;
  }
  a7.sb_there = 1;
 }
#ifdef PS1_BENCH
 if (g_arm7Check)
  a7_check_before();
#endif
 if (spu.bMemDirty) {
  spu.bMemDirty = 0;
  arm7_flush(A7_RAM, 512 * 1024);
  a7.flushes++;
 }
 for (i = first; i != first + count; i++) {
  struct arm7_block *b;
  slot = i & WORK_I_MASK;
  b = (void *)(a7.win + A7_MIX + slot * A7_MIX_STEP);
  b->rvb = *spu.rvb;
  b->cfg = spu_config;
  b->noise_count = spu.dwNoiseCount;
  b->noise_val = spu.dwNoiseVal;
  memcpy(b->work, &worker->i[slot], sizeof(b->work));
  arm7_flush(A7_MIX + slot * A7_MIX_STEP, sizeof(*b));
#ifdef PS1_BENCH
  if (g_arm7Check)
   memcpy(&chk.work[slot], &worker->i[slot], sizeof(b->work));
#endif
 }
 arm7_submit(A7_CMD_MIX, (first & WORK_I_MASK) | (count - 1) << 8);
 a7.busy = A7_MIXES;
 a7.given = count;
 a7.items += count;
 a7.packs++;
 a7.submit_ticks += arm7_ticks() - t;
}

/* the voices as the last finished piece has left them, the rest by the ARM11 */
static void a7_mix_here(void)
{
 thread_sync_caches();
 for (; worker->i_done != worker->i_ready; worker->i_done++, a7.by_arm11++)
  do_channel_work(&worker->i[worker->i_done & WORK_I_MASK]);
}

/* takes what is ready, gives what waits; without an answer the ARM11 goes on from the last state */
static void a7_pump(void)
{
 unsigned int i;

 if (a7.busy) {
  if (!arm7_done())
   return;
  if (a7.busy == A7_UNPACKS) {
   unp.state = arm7_result(-1) == 0 && arm7_result(0) == unp.unpacked ? UNP_READY : UNP_NONE;
   a7.busy = A7_IDLE;
  }
 }
 if (a7.busy) {
  a7.busy = A7_IDLE;
  a7.stale = 1;
  if (arm7_result(-1) == 0) {
   for (i = worker->i_done; i != worker->i_done + a7.given; i++) {
    struct work_item *work = &worker->i[i & WORK_I_MASK];
    const unsigned int sum = A7_SUM + (i & WORK_I_MASK) * A7_SUM_STEP;
    arm7_flush(sum, work->ns_to * 8);
    memcpy(work->SSumLR, a7.win + sum, work->ns_to * 8);
   }
   spu.dwNoiseCount = arm7_result(0);
   spu.dwNoiseVal = arm7_result(1);
#ifdef PS1_BENCH
   if (g_arm7Check)
    a7_check_after();
#endif
   worker->i_done += a7.given;
  }
  else
   a7.dead = 1;
 }
 if (!a7.dead && worker->i_done != worker->i_ready)
  a7_submit();
 else if (!a7.dead && unp.state == UNP_WAITS) {
  arm7_flush(A7_IN & ~31, (A7_IN & 31) + unp.size + 4);
  arm7_submit(A7_CMD_INFLATE, unp.size);
  a7.busy = A7_UNPACKS;
  unp.state = UNP_RUNS;
 }
 if (a7.dead) {
  unp.state = UNP_NONE;
  a7_mix_here();
 }
}

unsigned char *arm7_unpack_room(unsigned int size)
{
 if (worker == NULL || a7.dead || unp.state == UNP_RUNS || size > 37632)
  return NULL;
 unp.state = UNP_NONE;
 return a7.win + A7_IN;
}

void arm7_unpack_start(int block, unsigned int size, unsigned int unpacked)
{
 unp.block = block;
 unp.size = size;
 unp.unpacked = unpacked;
 unp.state = UNP_WAITS;
 unp.started++;
 a7_pump();
}

const unsigned char *arm7_unpack_take(int block)
{
 unsigned int t;

 if (worker == NULL)
  return NULL;
 a7_pump();
 if (unp.block != block || unp.state < UNP_RUNS)
  return NULL;
 if (unp.state == UNP_RUNS) {
  t = arm7_ticks();
  unp.late++;
  if (!arm7_wait(200)) {
   a7.busy = A7_IDLE;
   a7.dead = 1;
  }
  a7_pump();
  unp.late_ticks += arm7_ticks() - t;
 }
 if (unp.state != UNP_READY)
  return NULL;
 unp.state = UNP_NONE;
 unp.taken++;
 arm7_flush(A7_OUT, unp.unpacked);
 return a7.win + A7_OUT;
}

void arm7_unpack_checked(int same)
{
 if (same) unp.same++; else unp.bad++;
}

static void thread_work_start(void)
{
 a7_pump();
}

static int thread_get_i_done(void)
{
 a7_pump();
 return worker->i_done;
}

static void thread_work_wait_sync(struct work_item *work, int force)
{
 unsigned int t;

 if (worker->i_done != worker->i_reaped)
  return;
 if (force && a7.busy == A7_UNPACKS) {
  // the block takes longer than this mixing
  a7_mix_here();
  return;
 }
 t = arm7_ticks();
 a7.waited++;
 while (worker->i_done == worker->i_reaped) {
  if (a7.busy && !arm7_wait(200)) {
   a7.busy = A7_IDLE;
   a7.dead = 1;
  }
  a7_pump();
 }
 a7.wait_ticks += arm7_ticks() - t;
}

static void thread_sync_caches(void)
{
 if (a7.stale) {
  a7.stale = 0;
  arm7_flush(A7_SB, sizeof(sample_buf) * (MAXCHAN + 1));
  a7_flush_mixed();
 }
 // the ARM11 may change them now
 a7.sb_there = 0;
}

/* the voices hold addresses in the sound memory */
static void a7_move_ram(unsigned char *to)
{
 unsigned char *from = spu.spuMemC;
 int ch;

 memcpy(to, from, 512 * 1024 + 16);
 for (ch = 0; ch < MAXCHAN; ch++) {
  if (spu.s_chan[ch].pCurr)
   spu.s_chan[ch].pCurr += to - from;
  if (spu.s_chan[ch].pLoop)
   spu.s_chan[ch].pLoop += to - from;
 }
 spu.pSpuIrq += to - from;
 spu.spuMemC = to;
}

/* also in the middle of a game, through SPUconfigure() */
static void init_spu_thread(void)
{
 if (worker)
  return;
 spu.sb_thread = spu.sb_thread_;
 if (!spu_config.iUseThread)
  return;
 memset(&a7, 0, sizeof(a7));
 memset(&unp, 0, sizeof(unp));
 worker = calloc(1, sizeof(*worker));
 if (worker == NULL)
  return;
 a7.win = arm7_open();
 if (a7.win == NULL) {
  free(worker);
  worker = NULL;
  spu_config.iUseThread = 0;
  return;
 }
 a7.own_ram = spu.spuMemC;
 a7_move_ram(a7.win + A7_RAM);
 spu.sb_thread = (sample_buf *)(a7.win + A7_SB);
 memcpy(spu.sb_thread, spu.sb_thread_, sizeof(spu.sb_thread_));
 spu.bMemDirty = 1;
}

static void exit_spu_thread(void)
{
 if (worker == NULL)
  return;
 sync_worker_thread(1);
 thread_sync_caches();
 memcpy(spu.sb_thread_, spu.sb_thread, sizeof(spu.sb_thread_));
 a7_move_ram(a7.own_ram);
 ps1LogFmt("arm7", "items=%u packs=%u by_arm11=%u waited=%u wait_ticks=%u submit_ticks=%u flushes=%u dead=%d",
  a7.items, a7.packs, a7.by_arm11, a7.waited, a7.wait_ticks, a7.submit_ticks, a7.flushes, a7.dead);
 ps1LogFmt("arm7", "blocks=%u taken=%u late=%u late_ticks=%u same=%u bad=%u",
  unp.started, unp.taken, unp.late, unp.late_ticks, unp.same, unp.bad);
#ifdef PS1_BENCH
 if (g_arm7Check)
  ps1LogFmt("arm7", "check same=%u bad=%u", chk.same, chk.bad);
#endif
 arm7_close();
 spu.sb_thread = spu.sb_thread_;
 free(worker);
 worker = NULL;
}

/* 1 - on, returns whether the ARM7 works now */
int arm7_sound(int on)
{
 if (spu.bSpuInit) {
  if (on && worker && a7.dead)
   exit_spu_thread();
  spu_config.iUseThread = on;
  SPUconfigure();
 }
 return arm7_active();
}

int arm7_active(void)
{
 return worker != NULL && !a7.dead;
}
