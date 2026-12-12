/*
 * ns_sound.c - Hook's sound driver ("Rev 3.45 M92", the V35 program) as native code.
 *
 * Written from the program itself: each routine below names the address of the one it does the
 * work of. The driver's state stays in the sound RAM as the program kept it (offsets are the V35's,
 * A0000 + offset), so the native driver and the board can be compared byte for byte and can take
 * over from each other between ticks.
 *
 * The RAM:
 *   000-87F  tasks, 0x40 bytes each. 000 reads the commands and owns the effects; 040 is the music
 *            (its children are the tune's tracks); 080-83F are free slots (32)
 *   8C0-8D1  the command queue (16) and its write and read indexes
 *   8D2-953  the free slots (a ring of 64 words) and its read and write indexes
 *   954      the music task (for effects that change its volume or tempo)
 *   956-965  the channels: [chip] words (0 the YM2151's 8 channels, 1 the GA20's 4): usable, kept
 *            for the music, held, shared, fixed, held by effects, and two rotating choosers
 *   966-9E5  what each YM2151 channel was given: channel, instrument, its address, its registers
 *   9EA      commands are taken (0 until a command 0 after start-up)
 *   9EB-9EC  timer ticks waiting, and being worked through
 * A task: +0 state, +2 flags (1: its children wait this tick), +3 depth, +4 next, +6 parent,
 *   +8 number, +9 order to the music, +A where it reads, +C volume, +D note or tempo, +E time to the
 *   next step, +F time to the note's end, +12 chip, +14 its channel's record, +16 instrument or tempo
 *   count, +18 instrument, +19-1B fade, +1C-1E channel masks (fixed, shared, held) or tempo slide,
 *   +1F channel, +20 loops (up to 4: count, start, end)
 */
#include "ns_sound.h"
#include "ns_replace.h"
#include "../m92/m92_sound.h"
#include "../m92/m92.h"
#include <string.h>

/* FNV-1a of the program's code, 0480-14AF, in World's and the US version's sound ROM */
#define NS_DRIVER_HASH 0x2f8cbd81u

/* ---- the driver's view of memory ------------------------------------------------------------ */
typedef struct Ns {
	M92Sound *s;
	uint8_t *ram;
	const uint8_t *rom;
	uint16_t ds, es;        /* the program's data segments: it leaves them set from one task to the next */
	uint16_t bp, si;        /* the task being run, and the one before it in the list */
	uint8_t muted;          /* the music's notes are not started (a replacement plays instead) */
	uint8_t aborted;        /* the driver started again part-way through a tick */
	uint8_t timed;          /* in a tick: writes are given the board's times */
	int64_t t;              /* the time of the last write */
	uint32_t acc, states;   /* the work since the last write: bytes read or written, tasks looked at */
} Ns;

#define SS 0xa0000u

static uint8_t rd(Ns *n, uint32_t lin)
{
	n->acc++;
	lin &= 0xfffff;
	if (lin >= SS && lin < SS + 0x4000) return n->ram[lin - SS];
	if (lin < 0x20000) return n->rom[lin];
	if (lin >= 0xffff0) return n->rom[0x1fff0 + (lin - 0xffff0)];
	if (lin >= 0xa8000 && lin < 0xa8048) return m92_sound_bus_read8(n->s, lin);
	return 0;
}

static void wr(Ns *n, uint32_t lin, uint8_t v)
{
	n->acc++;
	lin &= 0xfffff;
	if (lin >= SS && lin < SS + 0x4000) { n->ram[lin - SS] = v; return; }
	if (lin >= 0xa8000 && lin < 0xa8048) m92_sound_bus_write8(n->s, lin, v);
	/* (the ROM, and nothing) */
}

static inline uint8_t ss8(Ns *n, uint16_t off) { return rd(n, SS + off); }
static inline void ss8w(Ns *n, uint16_t off, uint8_t v) { wr(n, SS + off, v); }
static inline uint16_t ss16(Ns *n, uint16_t off) { return (uint16_t)(ss8(n, off) | ss8(n, (uint16_t)(off + 1)) << 8); }
static inline void ss16w(Ns *n, uint16_t off, uint16_t v) { ss8w(n, off, (uint8_t)v); ss8w(n, (uint16_t)(off + 1), (uint8_t)(v >> 8)); }
static inline uint8_t seg8(Ns *n, uint16_t seg, uint16_t off) { return rd(n, ((uint32_t)seg << 4) + off); }
static inline uint16_t seg16(Ns *n, uint16_t seg, uint16_t off) { return (uint16_t)(seg8(n, seg, off) | seg8(n, seg, (uint16_t)(off + 1)) << 8); }
#define ds8(o) seg8(n, n->ds, (uint16_t)(o))
#define ds16(o) seg16(n, n->ds, (uint16_t)(o))
#define es8(o) seg8(n, n->es, (uint16_t)(o))
#define es16(o) seg16(n, n->es, (uint16_t)(o))
/* the program's own segment (0040): its tables */
#define CS 0x0040
#define cs8(o) seg8(n, CS, (uint16_t)(o))
#define cs16(o) seg16(n, CS, (uint16_t)(o))
/* the current task's fields */
#define T(o) ss8(n, (uint16_t)(n->bp + (o)))
#define TW(o, v) ss8w(n, (uint16_t)(n->bp + (o)), (uint8_t)(v))
#define T16(o) ss16(n, (uint16_t)(n->bp + (o)))
#define T16W(o, v) ss16w(n, (uint16_t)(n->bp + (o)), (uint16_t)(v))
/* the header's segments: tunes, instruments, effects, GA20 samples */
#define SEG_TUNES cs16(0x40)
#define SEG_INSTRUMENTS cs16(0x42)
#define SEG_EFFECTS cs16(0x44)
#define SEG_SAMPLES cs16(0x48)

/* ---- time ---------------------------------------------------------------------------------------
 * The native driver does a tick's work at once, but gives each write the time the board would. The
 * board's program spends its time on two things: waiting for the YM2151 (busy for 64 of its clocks after
 * each write) and the work between writes, which goes with how much memory it touches. Measured on the
 * board over 12,000 frames of the attract (99,000 writes): a fixed time for each place a write is made
 * from, 2.85 us for each byte read or written since the last write and 11.2 us for each task looked at.
 * That gives each write's time to 10 us (one standard deviation) and a tick's length to tens of us, so
 * the sound comes when the board's comes, and a tick that runs past the next timer interrupt does so here
 * too (the board then folds two ticks into one). */
enum {
	S_NONE, S_ACK, S_GA_SAMPLE, S_GA_RATE, S_GA_VOL, S_GA_PLAY, S_GA_STOP, S_BLOCK, S_CON, S_KC, S_KF, S_TL,
	S_RLFB, S_KEYON, S_LFO1, S_LFO0, S_KEYOFF, S_MUTE, S_ADJUST, S_COUNT
};
/* the fixed time before a write from each place, in microseconds */
static const float site_base[S_COUNT] = {
	0, 0, 14.47f, 16.07f, 36.67f, 11.64f, -3.13f, 18.02f, 8.93f, 75.87f, 19.30f, 26.35f,
	12.76f, 14.30f, 16.87f, 20.56f, 16.62f, 15.90f, 33.38f
};
#define US_PER_ACCESS 2.8511
#define US_PER_TASK 11.1992
#define US_LEAST 7.0
#define US(x) ((int64_t)((x) * 1e12))
#define NS_TICK_TAIL US(60.0)       /* the work after a tick's last write */

static void advance(Ns *n, uint8_t site)
{
	if (n->timed && site != S_NONE) {
		double us = site_base[site] + US_PER_ACCESS * n->acc + US_PER_TASK * n->states;
		if (us < US_LEAST) us = US_LEAST;
		n->t += US(us);
		n->s->time = n->t;
	}
	n->acc = n->states = 0;
}

static void ym_at(Ns *n, uint8_t reg, uint8_t data, uint8_t site)   /* 0701 */
{
	advance(n, site);
	if (n->muted && reg == 0x08 && (data & 0x78)) return;   /* a music note's key-on */
	wr(n, 0xa8040, reg);
	wr(n, 0xa8042, data);
}

static void ga20_at(Ns *n, uint8_t reg, uint8_t data, uint8_t site)
{
	advance(n, site);
	if (n->muted && (reg & 7) == 6 && (data & 2)) return;   /* a music sample started */
	wr(n, 0xa8000 + 2u * reg, data);
}


/* ---- queues and slots ------------------------------------------------------------------------ */
static void cmd_put(Ns *n, uint8_t c)   /* 04E6 */
{
	uint8_t w = ss8(n, 0x8d0);
	ss8w(n, (uint16_t)(0x8c0 + w), c);
	ss8w(n, 0x8d0, (uint8_t)((w + 1) & 0xf));
}

static int cmd_get(Ns *n, uint8_t *out)   /* 04FF */
{
	for (;;) {
		uint8_t r = ss8(n, 0x8d1);
		if (r == ss8(n, 0x8d0)) return 0;
		uint8_t c = ss8(n, (uint16_t)(0x8c0 + r));
		ss8w(n, 0x8d1, (uint8_t)((r + 1) & 0xf));
		if (ss8(n, 0x9ea) & c) { *out = c; return 1; }
		if (c == 0) ss8w(n, 0x9ea, 0xff);   /* commands taken from now on (and 0 itself is not one) */
	}
}

static void slot_free(Ns *n, uint16_t slot)   /* 054D */
{
	uint8_t w = ss8(n, 0x953);
	ss16w(n, (uint16_t)(0x8d2 + 2 * w), slot);
	ss8w(n, 0x953, (uint8_t)((w + 1) & 0x3f));
}

static int slot_take(Ns *n, uint16_t *slot)   /* 056A */
{
	uint8_t r = ss8(n, 0x952);
	if (r == ss8(n, 0x953)) { *slot = 0x880; return 0; }
	*slot = ss16(n, (uint16_t)(0x8d2 + 2 * r));
	ss8w(n, 0x952, (uint8_t)((r + 1) & 0x3f));
	return 1;
}

static void tasks_init(Ns *n)   /* 0594 */
{
	for (uint16_t slot = 0x80, i = 0; i < 32; i++, slot += 0x40)
		slot_free(n, slot);
	ss16w(n, 0x04, 0x00); ss8w(n, 0x03, 0); ss8w(n, 0x02, 0); ss8w(n, 0x00, 2);
	ss16w(n, 0x46, 0x00); ss16w(n, 0x44, 0x40); ss8w(n, 0x43, 0); ss8w(n, 0x42, 0); ss8w(n, 0x40, 1);
}

/* past `t`'s children: the last task before one no deeper than `t` */
static uint16_t past_children(Ns *n, uint16_t t)   /* 05CD */
{
	uint8_t depth = ss8(n, (uint16_t)(t + 3));
	for (;;) {
		uint16_t next = ss16(n, (uint16_t)(t + 4));
		if (depth < ss8(n, (uint16_t)(next + 3))) { t = next; continue; }
		return t;
	}
}

/* a new task after the current one (deeper by one; `after_children`: after its children too). The
 * new task becomes current; 0 (and nothing changed) if no slot is free */
static int task_new(Ns *n, int after_children)   /* 05DD */
{
	uint16_t slot;
	if (!slot_take(n, &slot)) return 0;
	uint16_t parent = n->bp, at = n->bp;
	uint8_t depth = 0;
	if (after_children) {
		depth = ss8(n, (uint16_t)(parent + 3));
		at = past_children(n, parent);
	}
	uint16_t next = ss16(n, (uint16_t)(at + 4));
	ss16w(n, (uint16_t)(at + 4), slot);
	n->bp = slot;
	T16W(6, parent);
	T16W(4, next);
	TW(3, depth + 1);
	TW(2, 0);
	TW(0, 0);
	return 1;
}

/* an effect that moves to the YM2151 hands its channel to a copy of itself, which lets it ring out */
static void task_fork(Ns *n)   /* 0614 */
{
	const uint16_t me = n->bp;
	n->bp = ss16(n, (uint16_t)(me + 6));
	if (task_new(n, 1)) {
		const uint16_t t = n->bp;
		ss8w(n, (uint16_t)(t + 0x08), ss8(n, (uint16_t)(me + 0x08)));
		ss8w(n, (uint16_t)(t + 0x18), ss8(n, (uint16_t)(me + 0x18)));
		for (uint16_t f = 0x1f; f >= 0x1c; f--) {
			ss8w(n, (uint16_t)(t + f), ss8(n, (uint16_t)(me + f)));
			ss8w(n, (uint16_t)(me + f), 0);
		}
		ss16w(n, (uint16_t)(t + 0x12), ss16(n, (uint16_t)(me + 0x12)));
		ss16w(n, (uint16_t)(me + 0x12), 0);
		ss8w(n, t, 7);
	}
	n->bp = me;
}

/* ---- channels -------------------------------------------------------------------------------- */
static void set_kept(Ns *n, uint16_t mask)   /* 06EB: the channels kept for the music */
{
	ss16w(n, 0x958, mask);
}

static void ch_fixed(Ns *n)   /* 08A7: the music track's own channel */
{
	const uint16_t chip = T16(0x12);
	if (T(0x1c)) return;
	uint8_t c = (uint8_t)(~ss8(n, (uint16_t)(0x95e + chip)) & ss8(n, (uint16_t)(0x956 + chip)));
	if (!c) return;
	uint8_t bit = 1;
	while (!(bit & c)) bit <<= 1;
	ss8w(n, (uint16_t)(0x95e + chip), ss8(n, (uint16_t)(0x95e + chip)) | bit);
	TW(0x1c, bit);
}

/* of `want`, the channels free; `zf` as the program leaves its zero flag (set: none it likes) */
static uint8_t ch_free(Ns *n, uint16_t chip, uint8_t want, int *zf)   /* 08F0 */
{
	uint8_t a = (uint8_t)(~(ss8(n, (uint16_t)(0x95c + chip)) | ss8(n, (uint16_t)(0x960 + chip))) & ss8(n, (uint16_t)(0x956 + chip)) & want);
	if (!a) { *zf = 1; return 0; }
	uint8_t b = (uint8_t)(~ss8(n, (uint16_t)(0x95a + chip)) & a);
	if (b) { *zf = 0; return b; }
	*zf = 1;
	return a;
}

static uint8_t ch_claim(Ns *n, uint8_t bit)   /* 0917 */
{
	const uint16_t chip = T16(0x12);
	uint8_t c = 8, a = bit;
	for (;;) { c--; const int carry = a & 0x80; a <<= 1; if (carry) break; }
	if (ss8(n, (uint16_t)(0x95a + chip)) & bit) {
		ss8w(n, (uint16_t)(0x95c + chip), ss8(n, (uint16_t)(0x95c + chip)) | bit);
		TW(0x1d, bit);
	}
	ss8w(n, (uint16_t)(0x95a + chip), ss8(n, (uint16_t)(0x95a + chip)) | bit);
	TW(0x1e, bit);
	TW(0x1f, c);
	if (T(0x18) >= 0x80) return bit;
	const uint16_t rec = (uint16_t)(0x966 + c * 16);
	T16W(0x14, rec);
	ss8w(n, rec, c);
	return bit;
}

static void ch_check(Ns *n)   /* 096A: a shared channel taken over by another */
{
	const uint16_t chip = T16(0x12);
	if ((uint8_t)(~T(0x1d) & T(0x1e) & ss8(n, (uint16_t)(0x95c + chip)))) TW(0x1e, 0);
}

static void ch_release(Ns *n, uint8_t fixed)   /* 0983 */
{
	const uint16_t chip = T16(0x12);
	fixed &= ss8(n, (uint16_t)(0x95e + chip));
	if (fixed) {
		ss8w(n, (uint16_t)(0x95e + chip), ss8(n, (uint16_t)(0x95e + chip)) & (uint8_t)~fixed);
		TW(0x1c, 0);
	}
	ss8w(n, (uint16_t)(0x95c + chip), ss8(n, (uint16_t)(0x95c + chip)) & (uint8_t)~T(0x1d));
	TW(0x1d, 0);
	const uint8_t held = T(0x1e);
	ss8w(n, (uint16_t)(0x95a + chip), ss8(n, (uint16_t)(0x95a + chip)) & (uint8_t)~held);
	ss8w(n, (uint16_t)(0x960 + chip), ss8(n, (uint16_t)(0x960 + chip)) & (uint8_t)~held);
	TW(0x1e, 0);
}

/* ---- the GA20 -------------------------------------------------------------------------------- */
static void ga_sample(Ns *n, uint8_t inst)   /* 0BF7: a sample's start and end from the sample table */
{
	n->es = SEG_SAMPLES;
	uint16_t at = (uint8_t)(inst + inst);
	const uint8_t reg = (uint8_t)(T(0x1f) * 8);
	for (int k = 0; k < 4; k++, at++) ga20_at(n, (uint8_t)(reg + k), es8(at), S_GA_SAMPLE);
}

static void ga_rate(Ns *n, uint8_t note)   /* 0C28 */
{
	note = (uint8_t)(note - 0x2b);
	if (note >= 0x33) note = 0x1a;
	ga20_at(n, (uint8_t)(T(0x1f) * 8 + 4), cs8(0x8c7 + note), S_GA_RATE);
}

static void ga_volume(Ns *n, uint8_t v)   /* 0C4E */
{
	v = (uint8_t)(0x7f - v);
	if (v >= 0x2f) v = 0x2f;
	ga20_at(n, (uint8_t)(T(0x1f) * 8 + 5), cs8(0x8fa + v), S_GA_VOL);
}

static void ga_play(Ns *n) { ga20_at(n, (uint8_t)(T(0x1f) * 8 + 6), 2, S_GA_PLAY); }   /* 0C76 */
static int ga_busy(Ns *n) { return rd(n, 0xa800e + 16u * T(0x1f)) & 1; }   /* 0C8C */
static void ga_stop(Ns *n) { if (ga_busy(n)) ga20_at(n, (uint8_t)(T(0x1f) * 8 + 6), 0, S_GA_STOP); }   /* 0CA4 */

/* ---- the YM2151 ------------------------------------------------------------------------------ */
/* `count` registers from the table at `*tab` (| `ch`), data from the instrument at `*src`; those whose
 * bit is set in `keep` (from the top) also go to the channel's record at `*rec` */
static void ym_block(Ns *n, uint16_t *tab, uint16_t *src, uint16_t *rec, int count, uint8_t ch, uint8_t keep)   /* 0A58 */
{
	for (; count > 0; count--) {
		const uint8_t data = es8(*src);
		ym_at(n, (uint8_t)(cs8(*tab) | ch), data, S_BLOCK);
		const int carry = keep & 0x80;
		keep <<= 1;
		if (carry) { ss8w(n, *rec, data); (*rec)++; }
		(*src)++;
		(*tab)++;
	}
}

static void instrument(Ns *n, uint8_t inst)   /* 09D7 */
{
	if (inst & 0x80) { ga_sample(n, inst); return; }
	n->es = SEG_INSTRUMENTS;
	uint16_t src = es16((uint8_t)(inst + inst));
	T16W(0x16, src);
	uint16_t rec = T16(0x14);
	const uint8_t ch = T(0x1f) & 7;
	ss8w(n, rec, ch);
	ss8w(n, (uint16_t)(rec + 1), inst);
	ss16w(n, (uint16_t)(rec + 2), src);
	rec = (uint16_t)(rec + 4);
	uint16_t tab;
	if (es8(src) != 0) {
		tab = 0x7d9;
		ym_block(n, &tab, &src, &rec, 4, 0, 0);   /* the LFO */
	} else {
		src = (uint16_t)(src + 4);
	}
	ym_at(n, (uint8_t)(cs8(0x7dd) | ch), es8(src) & 0x3f, S_CON);
	tab = 0x7de;
	src++;
	ym_block(n, &tab, &src, &rec, 1, ch, 0);
	tab = 0x7df;
	ym_block(n, &tab, &src, &rec, 16, ch, 0xff);
	tab = 0x7ef;
	ym_block(n, &tab, &src, &rec, 8, ch, 0xf0);
}

static void pitch(Ns *n, uint8_t note, uint8_t fraction)   /* 0A74 */
{
	if (T(0x18) >= 0x80) { ga_rate(n, note); return; }
	uint8_t q = (uint8_t)(note - 1), r = 0;
	for (int i = 0; i < 8; i++) {
		const uint8_t carry = q >> 7;
		q = (uint8_t)(q << 1);
		r = (uint8_t)((r << 1) | carry);
		if (r >= 3) { r -= 3; q++; }
	}
	const uint8_t kc = (uint8_t)((uint8_t)(q << 2) + r);
	if (kc & 0x80) return;
	const uint8_t ch = T(0x1f);
	ym_at(n, (uint8_t)(0x28 | ch), kc, S_KC);
	ym_at(n, (uint8_t)(0x30 | ch), fraction, S_KF);
}

static void pitch_slide(Ns *n, uint16_t by)   /* 0AB5 */
{
	const uint16_t p = (uint16_t)((T(0x1a) | T(0x0d) << 8) + by);
	if ((p >> 8) >= 0x80) return;
	TW(0x1a, p);
	TW(0x0d, p >> 8);
	pitch(n, (uint8_t)(p >> 8), (uint8_t)p);
}

static void volume(Ns *n, uint8_t v)   /* 0ACC */
{
	if (T(0x18) >= 0x80) { ga_volume(n, v); return; }
	const uint8_t att = (uint8_t)(0x7f - v);
	uint16_t rec = T16(0x14);
	const uint8_t ch = ss8(n, rec) & 7;
	uint16_t src = ss16(n, (uint16_t)(rec + 2));
	n->es = SEG_INSTRUMENTS;
	uint8_t carriers = es8(src + 0x1e);
	uint16_t tab = 0x7e3;
	do {
		if (carriers & 0x11) {
			uint8_t tl = (uint8_t)(att + es8(src + 0xa));
			if (tl >= 0x80) tl = 0x7f;
			ss8w(n, (uint16_t)(rec + 8), tl);
			ym_at(n, (uint8_t)(cs8(tab) | ch), tl, S_TL);
		}
		rec++; src++; tab++;
		carriers = (uint8_t)((carriers >> 1) & 0x77);
	} while (carriers);
}

static void key_ops(Ns *n, uint8_t ops)   /* 0B48 */
{
	const uint16_t rec = T16(0x14);
	const uint16_t src = T16(0x16);
	n->es = SEG_INSTRUMENTS;
	ym_at(n, (uint8_t)((ss8(n, rec) & 7) | 0x20), es8(src + 4), S_RLFB);
	ops = (uint8_t)((ops & 0x78) | ss8(n, rec));
	ss8w(n, rec, ops);
	ym_at(n, 0x08, ops & 0x7f, S_KEYON);
}

static void key_on(Ns *n)   /* 0B22 */
{
	if (T(0x18) >= 0x80) { ga_play(n); return; }
	const uint16_t src = T16(0x16);
	n->es = SEG_INSTRUMENTS;
	key_ops(n, es8(src + 0x24));
	ym_at(n, 0x01, es8(src + 0x23), S_LFO1);
	ym_at(n, 0x01, 0, S_LFO0);
}

static void key_off(Ns *n, uint8_t ops)   /* 0B83 */
{
	const uint16_t rec = T16(0x14);
	const uint8_t v = (uint8_t)(~(ops & 0x78) & ss8(n, rec));
	ss8w(n, rec, v);
	ym_at(n, 0x08, v & 0x7f, S_KEYOFF);
}

static void key_off_all(Ns *n)   /* 0B78 */
{
	if (T(0x18) >= 0x80) { ga_stop(n); return; }
	key_off(n, 0x78);
}

static void mute(Ns *n)   /* 0B9B: release rates up, so the channel falls silent */
{
	if (T(0x18) >= 0x80) return;
	const uint16_t rec = T16(0x14);
	ss8w(n, rec, ss8(n, rec) & 0x7f);
	const uint8_t ch = ss8(n, rec) & 7;
	const uint16_t src = ss16(n, (uint16_t)(rec + 2));
	n->es = SEG_INSTRUMENTS;
	for (int k = 0; k < 4; k++)
		ym_at(n, (uint8_t)(cs8(0x7f3 + k) | ch), es8(src + 0x1a + k) | 0x0f, S_MUTE);
}

/* an effect's change to some of its operators' registers (the record's bytes at `at`, the bits `mask`) */
static void ops_adjust(Ns *n, uint16_t tab, uint8_t mask, uint8_t at, uint8_t which, uint8_t by)   /* 117D */
{
	uint16_t rec = T16(0x14);
	ss8w(n, rec, ss8(n, rec) & 0x7f);
	rec = (uint16_t)(rec + at);
	for (int k = 0; k < 4; k++, tab++, rec++) {
		const int carry = which & 1;
		which >>= 1;
		if (!carry) continue;
		const uint8_t v = ss8(n, rec) & mask;
		if (!(by & 0x80) ? v >= mask : v == 0) continue;
		const uint8_t out = (uint8_t)((uint8_t)(v + by) | ((uint8_t)~mask & ss8(n, rec)));
		ss8w(n, rec, out);
		ym_at(n, (uint8_t)(cs8(tab) | T(0x1f)), out, S_ADJUST);
	}
}

/* ---- loops ------------------------------------------------------------------------------------- */
static void loop_start(Ns *n, uint8_t count, uint16_t at)   /* 0834 */
{
	const uint8_t d = T(0x20);
	if (d >= 4) return;
	TW(0x20, d + 1);
	const uint16_t e = (uint16_t)(n->bp + d * 5);
	ss8w(n, (uint16_t)(e + 0x21), count);
	ss16w(n, (uint16_t)(e + 0x22), at);
}

static uint16_t loop_end(Ns *n, uint16_t at)   /* 0855: back to the start, or on when the count runs out */
{
	uint8_t d = T(0x20);
	if (!d) return at;
	d--;
	const uint16_t e = (uint16_t)(n->bp + d * 5);
	ss16w(n, (uint16_t)(e + 0x24), at);
	uint8_t c = ss8(n, (uint16_t)(e + 0x21));
	if (c == 0) return ss16(n, (uint16_t)(e + 0x22));   /* forever */
	c--;
	ss8w(n, (uint16_t)(e + 0x21), c);
	if (c == 0) { TW(0x20, T(0x20) - 1); return at; }
	return ss16(n, (uint16_t)(e + 0x22));
}

static uint16_t loop_last(Ns *n, uint16_t at)   /* 0882: on the last time through, on to the loop's end */
{
	uint8_t d = T(0x20);
	if (!d) return at;
	d--;
	const uint16_t e = (uint16_t)(n->bp + d * 5);
	if ((uint8_t)(ss8(n, (uint16_t)(e + 0x21)) - 1) != 0) return at;
	TW(0x20, T(0x20) - 1);
	return ss16(n, (uint16_t)(e + 0x24));
}

/* ---- tasks: shared ----------------------------------------------------------------------------- */
static void st_free(Ns *n)   /* 068A: a finished task leaves the list (once its children have) */
{
	const uint8_t depth = T(3);
	if (!depth) return;
	const uint16_t next = T16(4);
	if (depth < ss8(n, (uint16_t)(next + 3))) return;
	ss16w(n, (uint16_t)(n->si + 4), next);
	slot_free(n, n->bp);
	n->bp = n->si;
}

static void parent_order(Ns *n, uint8_t order)   /* 14A5 */
{
	ss8w(n, (uint16_t)(T16(6) + 9), order);
}

static void task_stop(Ns *n)   /* 1443 */
{
	if (T(0x1e)) { key_off_all(n); mute(n); }
	ch_release(n, 0);
	TW(0, 0);
}

static void stop_number(Ns *n, uint8_t number)   /* 145F: the other effects with this number */
{
	const uint16_t me = n->bp;
	n->bp = 0;
	const uint8_t depth = T(3);
	for (;;) {
		n->bp = T16(4);
		if (depth >= T(3)) break;
		if (n->bp == me) continue;
		if (T(8) == number) task_stop(n);
	}
	n->bp = me;
}

static void stop_others(Ns *n)   /* 1484 */
{
	const uint16_t me = n->bp;
	n->bp = 0;
	const uint8_t depth = T(3);
	for (;;) {
		n->bp = T16(4);
		if (depth >= T(3)) break;
		if (n->bp != me) task_stop(n);
	}
	n->bp = me;
	parent_order(n, 0x83);
}

static void boot(Ns *n, uint8_t warm);

/* ---- task 0: commands -------------------------------------------------------------------------- */
static void st_commands(Ns *n)   /* 0D7B */
{
	if (T(9)) { TW(0, T(0) + 1); return; }
	uint8_t c;
	if (!cmd_get(n, &c)) return;
	if (c < 0x20) { TW(9, c); TW(0, T(0) + 1); return; }
	const uint8_t number = (uint8_t)(c - 0x20);
	n->ds = SEG_EFFECTS;
	const uint16_t at = ds16(2u * number);
	if (!at) return;
	const uint16_t me = n->bp;
	if (task_new(n, 1)) {
		TW(0, 4);
		TW(8, number);
		T16W(0xa, at);
	}
	n->bp = me;
}

static void st_tune(Ns *n)   /* 0DBB: a tune to start, once the last has ended */
{
	if (T(0xa)) return;
	const uint8_t c = T(9);
	TW(9, 0);
	if (!c) { TW(0, T(0) - 1); return; }
	if (c & 0x80) { set_kept(n, cs16(0x5c)); return; }
	TW(0xa, c);
	ss8w(n, 0x48, (uint8_t)(c - 1));
	ss8w(n, 0x40, 8);
	ss16w(n, 0x954, 0x40);
	TW(0, T(0) - 1);
}

/* ---- the music --------------------------------------------------------------------------------- */
static void st_music_start(Ns *n)   /* 0DEB: the tune's header: volume, tempo, its tracks */
{
	n->ds = SEG_TUNES;
	uint16_t at = ds16(2u * T(8));
	TW(0xc, ds8(at));
	TW(0xd, ds8(at + 1));
	uint8_t tracks = ds8(at + 2);
	at = (uint16_t)(at + 3);
	do {
		const int carry = tracks & 0x80;
		tracks <<= 1;
		if (carry) {
			const uint16_t me = n->bp;
			if (task_new(n, 1)) {
				T16W(0xa, ds16(at));
				TW(0, 0xc);
			}
			n->bp = me;
		}
		at = (uint16_t)(at + 2);
	} while (tracks);
	TW(0x19, 0);
	TW(0x1c, 0);
	TW(2, T(2) | 1);
	TW(0, T(0) + 1);
}

static void fade_step(Ns *n)   /* 0EDD */
{
	if (!T(0x19)) return;
	TW(0x1a, T(0x1a) - 1);
	if (T(0x1a)) return;
	TW(0x1a, T(0x19));
	if (T(0x1b) == T(0xc)) TW(0x19, 0);
	/* (otherwise the program means to step the volume; under the board's decryption those bytes are
	 * no-ops, a compare and a write to ROM, and the volume stays) */
}

static void tempo_step(Ns *n)   /* 0F05 */
{
	if (!T(0x1c)) return;
	TW(0x1d, T(0x1d) - 1);
	if (T(0x1d)) return;
	TW(0x1d, T(0x1c));
	if (T(0x1e) == T(0xd)) TW(0x1c, 0);
	/* (and the tempo stays: as fade_step) */
}

static void st_music_play(Ns *n)   /* 0E39: the tempo: whether the tracks step this tick */
{
	n->ds = SEG_TUNES;
	TW(9, ss8(n, (uint16_t)(T16(6) + 9)));
	const uint8_t t8 = (uint8_t)((T(0x18) + 1) & 7);
	TW(0x18, t8);
	if (!t8) { fade_step(n); tempo_step(n); }
	uint16_t count = T16(0x16);
	const uint16_t tempo = T(0xd);
	uint8_t k = ss8(n, 0x9ec);
	do count = (uint16_t)(count + tempo); while (--k);
	uint16_t step = 0;
	k = cs8(0x59);
	do step = (uint16_t)(step + 0x138); while (--k);
	if (count >= step) {
		T16W(0x16, count - step);
		const uint16_t next = T16(4);
		if (T(3) < ss8(n, (uint16_t)(next + 3))) { TW(2, T(2) & 0xfe); return; }
		TW(0, T(0) + 1);
	} else {
		T16W(0x16, count);
	}
	TW(2, T(2) | 1);
}

static void st_music_end(Ns *n)   /* 0E9D */
{
	n->ds = SEG_TUNES;
	if (T(9) == 0x83) {
		const uint16_t held = (uint16_t)(ss16(n, 0x960) | ss16(n, 0x95e) | ss16(n, 0x95c) | ss16(n, 0x95a));
		if (held & 0xff) { boot(n, 0xbb); return; }
		if (held >> 8) { boot(n, 0x7c); return; }
	}
	ss8w(n, (uint16_t)(T16(6) + 0xa), 0);
	TW(0, 1);
}

static void st_track_init(Ns *n)   /* 0F5F */
{
	TW(0x18, 0); TW(0x1f, 0); TW(0x1c, 0); TW(0x1d, 0); TW(0x1e, 0);
	T16W(0x12, 0);
	TW(0x20, 0); TW(0xf, 0);
	TW(8, 0xf0);
	TW(0, T(0) + 1);
}

static int ch_for_note(Ns *n)   /* 0F2D */
{
	const uint16_t chip = T16(0x12);
	uint8_t want = T(0x1c);
	if (!want) want = (uint8_t)~ss8(n, (uint16_t)(0x95e + chip));
	int zf;
	const uint8_t c = ch_free(n, chip, want, &zf);
	if (!c) return 0;
	uint8_t pick = ss8(n, (uint16_t)(0x962 + chip)), bit;
	do { bit = pick; pick = (uint8_t)((pick << 1) | (pick >> 7)); } while (!(bit & c));
	ss8w(n, (uint16_t)(0x962 + chip), pick);
	ch_claim(n, bit);
	return 1;
}

static void track_stop(Ns *n)   /* 10C6 */
{
	if (T(0x1e)) { key_off_all(n); mute(n); }
	ch_release(n, T(0x1c));
	TW(0, 0);
}

static void track_read(Ns *n, uint16_t at)   /* 0F96 */
{
	for (;;) {
		const uint8_t op = ds8(at);
		if (op & 0x80) {
			const uint8_t arg = ds8(at + 1);
			switch ((op >> 4) & 7) {
			case 0: at = loop_last(n, at); break;
			case 2: if (op == 0xa8) at = loop_end(n, at); else loop_start(n, arg, at); break;
			case 3:
				ch_release(n, T(0x1c));
				if (op != 0xb8) ch_fixed(n);
				break;
			case 4: {
				const uint8_t fixed = T(0x1c);
				if ((T(0x18) ^ arg) & 0x80) ch_release(n, fixed);
				TW(0x18, arg);
				T16W(0x12, (arg & 0x80) ? 1 : 0);
				if (fixed) ch_fixed(n);
				break;
			}
			case 7: if (op == 0xff) { track_stop(n); return; } break;
			default: break;
			}
			at = (uint16_t)(at + 4);
			continue;
		}
		/* a note: number, length, time held, volume */
		const uint8_t was_held = T(0xf);
		TW(0xd, op);
		TW(0x1a, 0);
		TW(0xe, ds8(at + 1));
		const uint8_t held = ds8(at + 2);
		TW(0xf, held);
		uint8_t v = ds8(at + 3);
		at = (uint16_t)(at + 4);
		T16W(0xa, at);
		v = (uint8_t)(v + ss8(n, (uint16_t)(T16(6) + 0xc)) - 0x7f);
		if (v & 0x80) v = 0;
		TW(0xc, v);
		const uint8_t have = T(0x1e);
		if (was_held) {
			if (!have) goto done;
			goto play;
		}
		if (!held) goto done;
		if (!have && !ch_for_note(n)) goto done;
		mute(n);
		instrument(n, T(0x18));
	play:
		volume(n, T(0xc));
		pitch(n, T(0xd), T(0x1a));
		key_on(n);
	done:
		TW(0, T(0) + 1);
		return;
	}
}

static void st_track_read(Ns *n)   /* 0F81 */
{
	ch_check(n);
	if (ss8(n, (uint16_t)(T16(6) + 9))) { track_stop(n); return; }
	track_read(n, T16(0xa));
}

static void st_track_wait(Ns *n)   /* 101D */
{
	ch_check(n);
	if (ss8(n, (uint16_t)(T16(6) + 9))) { track_stop(n); return; }
	uint8_t held = T(0xf);
	if (held) {
		held--;
		TW(0xf, held);
		if (!held) {
			if (T(0x1e)) key_off_all(n);
			ch_release(n, 0);
		}
	}
	TW(0xe, T(0xe) - 1);
	if (T(0xe)) return;
	TW(0, T(0) - 1);
	track_read(n, T16(0xa));
}

/* ---- effects ----------------------------------------------------------------------------------- */
static int steal(Ns *n)   /* 10E3: an effect of a number at least ours, on the same chip, gives up its channel */
{
	uint8_t number = T(8), got = 0;
	const uint8_t chip = T(0x18);
	const uint16_t me = n->bp;
	uint16_t victim = 0;
	n->bp = 0;
	const uint8_t depth = T(3);
	for (;;) {
		n->bp = T16(4);
		if (depth >= T(3)) break;
		if (n->bp == me || !T(0x1e) || ((chip ^ T(0x18)) & 0x80) || T(8) < number) continue;
		got = T(0x1e);
		number = T(8);
		victim = n->bp;
	}
	if (got) { n->bp = victim; task_stop(n); }
	n->bp = me;
	return got != 0;
}

static int ch_for_effect(Ns *n)   /* 112F */
{
	const uint16_t chip = T16(0x12);
	if (T(0x1e)) return 1;
	int zf;
	uint8_t c = ch_free(n, chip, (uint8_t)~ss8(n, (uint16_t)(0x958 + chip)), &zf);
	if (!c) {
		if (!steal(n)) return 0;
		c = ch_free(n, chip, (uint8_t)~ss8(n, (uint16_t)(0x958 + chip)), &zf);
		if (zf) return 0;
	}
	uint8_t pick = ss8(n, (uint16_t)(0x964 + chip)), bit;
	do { bit = pick; pick = (uint8_t)((pick >> 1) | (pick << 7)); } while (!(bit & c));
	ss8w(n, (uint16_t)(0x964 + chip), pick);
	bit = ch_claim(n, bit);
	ss8w(n, (uint16_t)(0x960 + chip), ss8(n, (uint16_t)(0x960 + chip)) | bit);
	return 1;
}

static void effect_end(Ns *n)   /* 1422 */
{
	if (T(0x1e)) {
		if (T(0x18) >= 0x80) { TW(0, 7); return; }   /* the sample plays out first */
		key_off(n, 0x78);
		mute(n);
	}
	ch_release(n, 0);
	TW(0, 0);
}

static void effect_read(Ns *n)   /* 11E9 */
{
	n->ds = SEG_EFFECTS;
	uint16_t at = T16(0xa);
	for (;;) {
		const uint8_t op = ds8(at);
		uint8_t arg = ds8(at + 1);
		if (op & 0x80) {
			switch ((op >> 4) & 7) {
			case 0: if (T(0x18) < 0x80) ops_adjust(n, 0x7df, 0x70, 4, op, arg); goto wait;   /* detune */
			case 1: if (T(0x18) < 0x80) ops_adjust(n, 0x7ef, 0xc0, 0xc, op, arg); goto wait;
			case 2: if (T(0x18) < 0x80) ops_adjust(n, 0x7df, 0x0f, 4, op, arg); goto wait;   /* multiple */
			case 3: if (T(0x18) < 0x80) ops_adjust(n, 0x7e3, 0xff, 8, op, arg); goto wait;   /* level */
			case 6:
				switch (op & 0xf) {
				case 0x0:
					if (T(0x18) >= 0x80) { ga_sample(n, T(0x18)); ga_play(n); }
					else key_ops(n, arg);
					goto wait;
				case 0x1:
					if (T(0x18) >= 0x80) ga_stop(n);
					else key_off(n, arg);
					goto wait;
				case 0x2:
					if (T(0x18) < 0x80)
						pitch_slide(n, (uint16_t)(((arg & 0x80) ? 0xff00 : 0) | ((arg << 6) & 0xc0)));
					goto wait;
				case 0x4:   /* instrument */
					if (T(0x1e) && ((T(0x18) ^ arg) & 0x80)) {
						if (!(arg & 0x80)) task_fork(n);
						else ch_release(n, 0);
					}
					TW(0x18, arg);
					T16W(0x12, (arg & 0x80) ? 1 : 0);
					if (!ch_for_effect(n)) { effect_end(n); return; }
					mute(n);
					instrument(n, T(0x18));
					break;
				case 0x5: loop_start(n, arg, at); break;
				case 0x6: at = loop_end(n, at); break;
				case 0x7: TW(0xc, arg); volume(n, arg); break;
				case 0xf: goto wait;
				default: break;
				}
				at = (uint16_t)(at + 3);
				continue;
			case 7: {
				const uint8_t lo = ds8(at + 2);
				switch (op & 0xf) {
				case 0x6: set_kept(n, (uint16_t)(arg | cs8(0x5d) << 8)); effect_end(n); return;
				case 0x7: {   /* the music's volume, or a fade */
					const uint16_t m = ss16(n, 0x954);
					if (!arg) ss8w(n, (uint16_t)(m + 0xc), lo);
					else {
						if (arg & 0x80) arg = (uint8_t)-arg;
						ss8w(n, (uint16_t)(m + 0x1b), lo);
						ss8w(n, (uint16_t)(m + 0x19), arg);
						ss8w(n, (uint16_t)(m + 0x1a), arg);
					}
					T16W(0xa, at + 3);
					return;
				}
				case 0x8: {   /* the music's tempo, or a slide (the program negates the wrong register: the step keeps its sign) */
					const uint16_t m = ss16(n, 0x954);
					if (!arg) ss8w(n, (uint16_t)(m + 0xd), lo);
					else {
						ss8w(n, (uint16_t)(m + 0x1c), arg);
						ss8w(n, (uint16_t)(m + 0x1d), arg);
						ss8w(n, (uint16_t)(m + 0x1e), lo);
					}
					T16W(0xa, at + 3);
					return;
				}
				case 0xa: stop_others(n); effect_end(n); return;
				case 0xb: parent_order(n, 0x81); effect_end(n); return;
				case 0xd: stop_number(n, arg); T16W(0xa, at + 3); return;
				case 0xf: effect_end(n); return;
				default: at = (uint16_t)(at + 3); continue;
				}
			}
			default:   /* 0xC0-0xDF */
				at = (uint16_t)(at + 3);
				continue;
			}
		}
		/* a note */
		TW(0xd, op);
		TW(0x1a, 0);
		pitch(n, op, 0);
	wait: {
			const uint8_t t = ds8(at + 2);
			at = (uint16_t)(at + 3);
			if (!t) continue;
			TW(0xe, t);
			T16W(0xa, at);
			TW(0, T(0) + 1);
			return;
		}
	}
}

static void st_effect_init(Ns *n)   /* 11C6 */
{
	TW(0x20, 0); TW(0x18, 0); TW(0x1f, 0); TW(0x1c, 0); TW(0x1d, 0); TW(0x1e, 0);
	T16W(0x12, 0);
	TW(0, T(0) + 1);
	effect_read(n);
}

static void st_effect_wait(Ns *n)   /* 1240 */
{
	TW(0xe, T(0xe) - 1);
	if (T(0xe)) return;
	TW(0, T(0) - 1);
	effect_read(n);
}

static void st_effect_sample(Ns *n)   /* 124B: waits for its sample to end */
{
	if (ga_busy(n)) return;
	ch_release(n, 0);
	TW(0, 0);
}

/* ---- the tick ---------------------------------------------------------------------------------- */
static void run_state(Ns *n)   /* the table at 0952 */
{
	n->states++;
	switch (T(0) & 0xf) {
	case 0: case 11: case 15: st_free(n); break;
	case 1: break;
	case 2: st_commands(n); break;
	case 3: st_tune(n); break;
	case 4: st_effect_init(n); break;
	case 5: effect_read(n); break;
	case 6: st_effect_wait(n); break;
	case 7: st_effect_sample(n); break;
	case 8: st_music_start(n); break;
	case 9: st_music_play(n); break;
	case 10: st_music_end(n); break;
	case 12: st_track_init(n); break;
	case 13: st_track_read(n); break;
	case 14: st_track_wait(n); break;
	}
}

static void run_list(Ns *n, uint16_t head)   /* 0666 */
{
	n->bp = head;
	n->si = head;
	do {
		run_state(n);
		if (n->aborted) return;
		if (T(2) & 1) n->bp = past_children(n, n->bp);
		const uint16_t next = T16(4);
		n->si = n->bp;
		n->bp = next;
	} while (T(3) != 0);
}

/* ---- start-up ------------------------------------------------------------------------------------ */
static void ym_init(Ns *n)   /* 0721 */
{
	for (uint8_t ch = 0; ch < 8; ch++) {
		ym_at(n, 0x08, ch, S_NONE);
		for (uint8_t r = (uint8_t)(0xe0 + ch); r >= 0xe0; r = (uint8_t)(r + 8))
			ym_at(n, r, 0x0f, S_NONE);
	}
	ym_at(n, 0x10, 0xc8, S_NONE);   /* timer A: 4 ms */
	ym_at(n, 0x11, 0x00, S_NONE);
	ym_at(n, 0x14, 0x15, S_NONE);
}

static void ram_init(Ns *n)   /* 06B5 */
{
	memset(n->ram, 0, 0x9ed);
	tasks_init(n);
	ss16w(n, 0x956, 0x0fff);
	ss16w(n, 0x962, 0x0101);
	ss16w(n, 0x964, 0x8080);
	set_kept(n, cs16(0x5c));
}

static void ns_open(Ns *n, M92Sound *s)
{
	memset(n, 0, sizeof(*n));
	n->s = s;
	n->ram = s->ram;
	n->rom = s->rom;
	n->ds = n->es = 0xa000;
}

/* 0805: from the reset (warm 0) or when the music's end finds channels still held (0807, warm != 0) */
static void boot(Ns *n, uint8_t warm)
{
	ram_init(n);
	ym_init(n);
	ss8w(n, 0x9ea, warm ? 0xff : 0);
	if (warm) {
		/* the program starts again from the top, its stack and the tick abandoned; it answers the main CPU */
		wr(n, 0xa8044, 0xff);
		m92_ns_schedule_answer(n->s, 1);
		n->aborted = 1;
	}
}

void ns_boot(M92Sound *s)
{
	Ns n;
	ns_open(&n, s);
	boot(&n, 0);
}

void ns_boot_answer(M92Sound *s, int latch_seen)
{
	Ns n;
	ns_open(&n, s);
	wr(&n, 0xa8044, 0);   /* (it clears the latch's interrupt) */
	wr(&n, 0xa8046, 0);
	ns_seed_v35(s);
	/* a command latched while the program started is taken as soon as it lets interrupts in */
	if (latch_seen) ns_command(s, m92_soundlatch_read(s->board));
}

void ns_command(M92Sound *s, uint8_t command)   /* 0795 */
{
	Ns n;
	ns_open(&n, s);
	/* an effect with a replacement: played in its place, and the driver never hears of it */
	if (!s->repl || !ns_replace_effect(s->repl, command, s->board->frame_number))
		cmd_put(&n, command);
	wr(&n, 0xa8044, command);
}

/* 07A5, the YM2151's interrupt, NS_IRQ_LATENCY after the timer: the flag acknowledged, and the tick (unless the
 * last is still being worked through: then it waits, and the next is a double). Returns when the work ends */
int64_t ns_timer_irq(M92Sound *s, int busy)
{
	Ns n;
	ns_open(&n, s);
	const uint8_t flags = rd(&n, 0xa8042) & 3;
	if (!flags) return s->time;
	n.timed = 1;
	n.t = s->time;
	ym_at(&n, 0x14, (uint8_t)((flags << 4) | 5), S_NONE);
	ss8w(&n, 0x9eb, (uint8_t)(ss8(&n, 0x9eb) + 1));
	if (busy || ss8(&n, 0x9ec)) return n.t;
	ss8w(&n, 0x9ec, ss8(&n, 0x9eb));
	ss8w(&n, 0x9eb, 0);
	run_list(&n, 0x00);
	if (!n.aborted) {
		/* the music's list: its notes are the ones a replacement keeps quiet (a tune asked for has been started
		 * by now, in list 0) */
		if (s->repl) s->ns_mute_music = (uint8_t)ns_replace_music(s->repl, s->ram[NS_TUNE_ACTIVE]);   /* (not through rd: no work the board does) */
		n.muted = s->ns_mute_music;
		run_list(&n, 0x40);
		n.muted = 0;
	}
	if (!n.aborted) ss8w(&n, 0x9ec, 0);
	return n.t + NS_TICK_TAIL;
}

/* ---- the board's V35, kept ready ------------------------------------------------------------------ */
int ns_supported(const uint8_t *rom)
{
	/* the driver's code and tables where this file expects them: World's (and the US version's) program */
	static const char rev[] = "Rev 3.45 M92";
	if (memcmp(rom + 0x44b, rev, sizeof(rev) - 1) != 0) return 0;
	if (rom[0x1fff1] != 0x05 || rom[0x1fff2] != 0x04) return 0;   /* reset to 0040:0405 */
	uint32_t h = 2166136261u;
	for (unsigned a = 0x480; a < 0x14b0; a++) h = (h ^ rom[a]) * 16777619u;
	return h == NS_DRIVER_HASH;
}

void ns_seed_v35(M92Sound *s)
{
	/* what 0491 sets up (the CPU's registers moved to 9FF00-, its clock, its interrupt inputs), then the
	 * state the program idles in: interrupts on, at 0832 (JMP $) */
	v35_sfr_wr8(&s->cpu, 0xff, 0x9f);
	v35_sfr_wr8(&s->cpu, 0xeb, 0x4c);
	v35_sfr_wr8(&s->cpu, 0x0a, 0x80);
	v35_sfr_wr8(&s->cpu, 0x4c, 0x07);
	v35_sfr_wr8(&s->cpu, 0x4d, 0x07);
	v35_sfr_wr8(&s->cpu, 0x4e, 0x47);
	v35_sfr_wr8(&s->cpu, 0xe1, 0x00);
	v35_sfr_wr8(&s->cpu, 0xe8, 0x55);
	v35_sfr_wr8(&s->cpu, 0xe9, 0x55);
	v35_sfr_wr8(&s->cpu, 0xeb, 0x0c);
	v35_set_idle(&s->cpu, 0x0040, 0x0432, 0xa000, 0x0dee);
}

int ns_v35_idle(M92Sound *s)
{
	return v35_is_idle(&s->cpu, 0x0040, 0x0432);
}
