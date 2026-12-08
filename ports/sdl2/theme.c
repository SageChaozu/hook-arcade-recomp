/*
 * theme.c - the title screen's music: an arcade title theme written for this
 * port, inspired by the stage 1 boss tune (the Butcher and his chickens) and
 * played by the game's own sound chips with the game's own instruments.
 *
 * The notes are this file's (see "the piece" below): a fanfare the chickens
 * answer, a heroic theme in G minor over the boss tune's walking bass riff, a
 * bridge in the boss tune's own manner (a plucked lead trading bars with the
 * chickens) and the theme again in harmony. The sounds are the game's: the
 * board's sound CPU plays a few seconds of three of its tunes with the main
 * CPU held while every write it makes to the YM2151 is taken down, and the
 * instruments are read out of that (the title tune's brass and strings, the
 * boss tune's bass and plucked lead, the select tune's hi-hats); the drums,
 * the timpani and the chickens are samples in the ROM set that the GA20 plays.
 * A YM2151 and a GA20 of its own then play the piece, and the result is kept
 * beside the program (title_music_cache.bin) for the next start. Nothing of
 * the game's music or sound is in this program.
 */
#include "app.h"
#include "theme.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stddef.h>
#include <math.h>

/* the commands the game gives the sound board at power-on, then the tune */
void theme_jukebox_frame(M92 *m, int frame, int tune)
{
	if (frame == 3) m92_sound_command(m, 0x00);
	if (frame == 4) m92_sound_command(m, 0x20);
	if (frame == 45 && tune >= 0) m92_sound_command(m, (uint8_t)tune);
}

/* ---- everything the sound CPU tells the two chips, for a tune ---------------------------- */
static ChipLog *clog_out;
static uint8_t clog_addr;

static void log_add(ChipLog *l, uint32_t t, uint8_t chip, uint8_t reg, uint8_t data)
{
	if (l->n == l->cap) {
		int cap = l->cap ? l->cap * 2 : 65536;
		ChipEv *e = (ChipEv *)realloc(l->ev, sizeof(ChipEv) * (size_t)cap);
		if (!e) return;
		l->ev = e;
		l->cap = cap;
	}
	l->ev[l->n++] = (ChipEv){ t, chip, reg, data, 0 };
}

static void clog_ym(M92Sound *s, unsigned offset, uint8_t data)
{
	if (offset == 0) clog_addr = data;
	else if (clog_out) log_add(clog_out, (uint32_t)(s->dbg_samples - s->dbg_base), 0, clog_addr, data);
}

static void clog_ga20(M92Sound *s, unsigned offset, uint8_t data)
{
	if (clog_out) log_add(clog_out, (uint32_t)(s->dbg_samples - s->dbg_base), 1, (uint8_t)offset, data);
}

static int clog_frame, clog_frames, clog_tune;

bool chip_capture_begin(App *a, int tune, int seconds, ChipLog *out)
{
	if (!a->m || !a->have_rom) return false;
	out->n = 0;
	out->rate = M92_AUDIO_RATE;
	m92_reset(a->m);
	a->m->main_held = true;
	a->snd->dbg_base = a->snd->dbg_samples;
	clog_out = out;
	clog_frame = 0;
	clog_frames = seconds * 60;
	clog_tune = tune;
	m92_ym_log = clog_ym;
	m92_ga20_log = clog_ga20;
	return true;
}

bool chip_capture_step(App *a, int frames)
{
	if (!clog_out) return true;
	float sink[4096];
	for (int k = 0; k < frames && clog_frame < clog_frames; k++, clog_frame++) {
		theme_jukebox_frame(a->m, clog_frame, clog_tune);
		a->m->no_draw = true;   /* (only the chips are listened to) */
		m92_run_frame(a->m);
		a->m->no_draw = false;
		while (m92_sound_take(a->snd, sink, 4096) > 0) {}
	}
	if (clog_frame < clog_frames) return false;
	chip_capture_abort(a);
	return true;
}

bool chip_capturing(void) { return clog_out != NULL; }

void chip_capture_abort(App *a)
{
	if (!clog_out) return;
	m92_ym_log = NULL;
	m92_ga20_log = NULL;
	clog_out = NULL;
	if (a->m) m92_reset(a->m);
}

/* ---- the stream of chip writes the piece is written into ---------------------------------- */
typedef struct MixEv { double t; uint32_t seq; uint8_t chip, reg, data; } MixEv;
typedef struct Mix {
	MixEv *ev;
	int n, cap;
	int cur[256];          /* the YM2151's registers as written so far (-1: never) */
	bool failed;
} Mix;

static void mix_add(Mix *m, double t, uint8_t chip, uint8_t reg, uint8_t data)
{
	if (m->n == m->cap) {
		int cap = m->cap ? m->cap * 2 : 131072;
		MixEv *e = (MixEv *)realloc(m->ev, sizeof(MixEv) * (size_t)cap);
		if (!e) { m->failed = true; return; }
		m->ev = e;
		m->cap = cap;
	}
	m->ev[m->n] = (MixEv){ t, (uint32_t)m->n, chip, reg, data };
	m->n++;
	if (chip == 0 && reg != 0x08) m->cur[reg] = data;
}

static int mix_cmp(const void *a, const void *b)
{
	const MixEv *x = (const MixEv *)a, *y = (const MixEv *)b;
	if (x->t != y->t) return x->t < y->t ? -1 : 1;
	return x->seq < y->seq ? -1 : (x->seq > y->seq);
}

/* a tune's YM2151 registers as they stand just before time t */
static void snapshot(const ChipLog *l, double t, int reg[256])
{
	for (int i = 0; i < 256; i++) reg[i] = -1;
	for (int i = 0; i < l->n && l->ev[i].t < t; i++)
		if (l->ev[i].chip == 0 && l->ev[i].reg != 0x08) reg[l->ev[i].reg] = l->ev[i].data;
}

static int first_event(const ChipLog *l, double t)
{
	int lo = 0, hi = l->n;
	while (lo < hi) { int mid = (lo + hi) / 2; if (l->ev[mid].t < t) lo = mid + 1; else hi = mid; }
	return lo;
}

/* ---- the game's instruments ------------------------------------------------------------------
 * An instrument is what a YM2151 channel's registers hold when one of the
 * game's tunes plays a note on it: which tune, which channel and which of its
 * notes are written here, with a checksum of what should be found there (so
 * a ROM set that differs is noticed, and the jig plays instead). */
#define BOSS_TUNE 0x0b
#define SELECT_TUNE 0x13
#define TITLE_TUNE 0x02
#define BOSS_SECONDS 20
#define SELECT_SECONDS 6
#define TITLE_SECONDS 13
#define SELECT_BAR 116708.78    /* the select tune's bar, in YM2151 samples; its hi-hat plays from bar 1 */

typedef struct Patch { uint8_t fbcon, pmsams; uint8_t op[4][6]; } Patch;   /* per operator: 40 60 80 a0 c0 e0 */

static uint32_t crc32_bytes(const uint8_t *p, int n)
{
	uint32_t c = 0xffffffffu;
	for (int i = 0; i < n; i++) {
		c ^= p[i];
		for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1)));
	}
	return ~c;
}

/* which operators sound (the others shape them): by the algorithm */
static bool is_carrier(int con, int op) { return op == 3 || (op == 2 && con >= 4) || (op == 1 && con >= 5) || con == 7; }

/* the channel's registers at its note number `index` (from 0) of a tune */
static bool patch_find(const ChipLog *l, int ch, int index, uint32_t crc, Patch *p)
{
	int reg[256], count = 0;
	bool keyed = false;
	for (int i = 0; i < 256; i++) reg[i] = 0;
	for (int i = 0; i < l->n; i++) {
		const ChipEv *e = &l->ev[i];
		if (e->chip != 0) continue;
		if (e->reg != 0x08) { reg[e->reg] = e->data; continue; }
		if ((e->data & 7) != ch) continue;
		bool on = (e->data & 0x78) != 0;
		if (on && !keyed && count++ == index) {
			uint8_t body[2 + 4 * 6];
			int n = 0, con = reg[0x20 + ch] & 7;
			p->fbcon = (uint8_t)(reg[0x20 + ch] & 0x3f);
			p->pmsams = (uint8_t)reg[0x38 + ch];
			body[n++] = p->fbcon;
			body[n++] = p->pmsams;
			for (int op = 0; op < 4; op++) {
				int o = op * 8 + ch;
				for (int k = 0; k < 6; k++) p->op[op][k] = (uint8_t)reg[0x40 + 0x20 * k + o];
				body[n++] = p->op[op][0]; body[n++] = p->op[op][2]; body[n++] = p->op[op][3];
				body[n++] = p->op[op][4]; body[n++] = p->op[op][5];
				if (!is_carrier(con, op)) body[n++] = p->op[op][1] & 0x7f;
			}
			uint32_t got = crc32_bytes(body, n);
			if (got != crc && getenv("HOOK_TITLE_DEBUG")) fprintf(stderr, "title music: channel %d note %d is %08x, not %08x\n", ch, index, got, crc);
			return got == crc;
		}
		keyed = on;
	}
	return false;
}

/* a channel given an instrument; level: 0.75 dB quieter a step */
static void voice_load(Mix *m, double t, int ch, const Patch *p, int level)
{
	int con = p->fbcon & 7;
	mix_add(m, t, 0, 0x08, (uint8_t)ch);
	mix_add(m, t, 0, (uint8_t)(0x20 + ch), (uint8_t)(0xc0 | p->fbcon));
	mix_add(m, t, 0, (uint8_t)(0x30 + ch), 0);
	mix_add(m, t, 0, (uint8_t)(0x38 + ch), p->pmsams);
	for (int op = 0; op < 4; op++) {
		int o = op * 8 + ch;
		for (int k = 0; k < 6; k++) {
			int v = p->op[op][k];
			if (k == 1 && is_carrier(con, op)) { v = (v & 0x7f) + level; if (v > 127) v = 127; if (v < 0) v = 0; }
			mix_add(m, t, 0, (uint8_t)(0x40 + 0x20 * k + o), (uint8_t)v);
		}
	}
}

/* ---- the piece -------------------------------------------------------------------------------
 * 138 beats a minute, in sixteenths; G minor. YM2151 channels: 0 the brass,
 * 1 a second brass, 2 and 3 the plucked lead (two instruments on the same
 * notes, as the boss tune has it), 4 the bass, 5 and 6 strings, 7 the hi-hat.
 * GA20 channels: 0 the chickens and the crash, 1 the kick, 2 the snare, 3 the
 * timpani. */
#define TEMPO 138.0
#define SIX (M92_AUDIO_RATE * 60.0 / TEMPO / 4.0)   /* a sixteenth, in YM2151 samples */
#define BAR (16 * SIX)

enum {
	TR_LEAD = 1, TR_HARMONY = 2, TR_PLUCK = 4, TR_BASS = 8, TR_STRINGS = 16, TR_HATS = 32,
	TR_KICK = 64, TR_SNARE = 128, TR_TIMPANI = 256, TR_CHICKENS = 512, TR_CRASH = 1024
};
static unsigned solo;   /* HOOK_TITLE_SOLO=mask: only these parts (to hear, or measure, each) */
static bool part(unsigned track) { return !solo || (solo & track); }

typedef struct Piece {
	Mix *m;
	const ChipLog *select;
	double select_t0;
} Piece;

static uint8_t midi_kc(int midi)
{
	/* the YM2151's key code: octave, then a note code that skips every fourth value, from C# */
	static const uint8_t code[12] = { 0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14 };
	int k = midi - 13;
	if (k < 0) k = 0;
	int oct = k / 12;
	if (oct > 7) oct = 7;
	return (uint8_t)(oct << 4 | code[k % 12]);
}

static void fm_note(Mix *m, double t, double dur, int ch, int midi)
{
	mix_add(m, t, 0, (uint8_t)(0x28 + ch), midi_kc(midi));
	mix_add(m, t, 0, 0x08, (uint8_t)(0x78 | ch));
	mix_add(m, t + dur, 0, 0x08, (uint8_t)ch);
}

/* "G4:2 Bb4:2 r:4 F#5": notes and rests one after another, each so many
 * sixteenths long (1 if not said), on a channel (and a second, if any) */
static void seq(Piece *p, unsigned track, double t0, int ch, int ch2, const char *s, double gate)
{
	if (!part(track)) return;
	double t = t0;
	for (;;) {
		while (*s == ' ') s++;
		if (!*s) break;
		int midi = -1;
		if (*s == 'r') s++;
		else {
			static const int base[7] = { 9, 11, 0, 2, 4, 5, 7 };   /* A B C D E F G */
			int n = base[*s - 'A'];
			s++;
			if (*s == '#') { n++; s++; } else if (*s == 'b') { n--; s++; }
			midi = 12 * (*s - '0' + 1) + n;
			s++;
		}
		int len = 1;
		if (*s == ':') { char *end; len = (int)strtol(s + 1, &end, 10); s = end; }
		if (midi >= 0) {
			double dur = len * SIX * gate;
			if (dur > len * SIX - 400) dur = len * SIX - 400;   /* the key must come up before the next note */
			fm_note(p->m, t, dur, ch, midi);
			if (ch2 >= 0) fm_note(p->m, t, dur, ch2, midi);
		}
		t += len * SIX;
	}
}

/* a GA20 channel told to play a sample */
static void ga20_hit(Mix *m, double t, int ch, uint32_t start, uint32_t end, int rate, int volume)
{
	uint8_t b = (uint8_t)(ch << 3);
	mix_add(m, t, 1, b | 0, (uint8_t)(start >> 4));
	mix_add(m, t, 1, b | 1, (uint8_t)(start >> 12));
	mix_add(m, t, 1, b | 2, (uint8_t)(end >> 4));
	mix_add(m, t, 1, b | 3, (uint8_t)(end >> 12));
	mix_add(m, t, 1, b | 5, (uint8_t)volume);
	mix_add(m, t, 1, b | 4, (uint8_t)rate);
	mix_add(m, t, 1, b | 6, 2);
}

/* the samples (where they are in the GA20's ROM, and the rates the game plays them at) */
static void kick(Piece *p, double t) { if (part(TR_KICK)) ga20_hit(p->m, t, 1, 0x06c80, 0x06f90, 168, 30); }
static void snare(Piece *p, double t, int volume) { if (part(TR_SNARE)) ga20_hit(p->m, t, 2, 0x05ef0, 0x06c80, 212, volume); }
static void crash(Piece *p, double t) { if (part(TR_CRASH)) ga20_hit(p->m, t, 0, 0x014c0, 0x05ef0, 212, 16); }
#define TIMP_G 167   /* the timpani tuned to G and to D (the title tune has it lower) */
#define TIMP_D 137
static void timpani(Piece *p, double t, int rate, int volume) { if (part(TR_TIMPANI)) ga20_hit(p->m, t, 3, 0x00010, 0x014c0, rate, volume); }
static void cluck(Piece *p, double t)
{
	static const int rates[3] = { 204, 201, 197 };   /* as the boss tune varies them */
	static int n;
	if (part(TR_CHICKENS)) ga20_hit(p->m, t, 0, 0x07c30, 0x080a0, rates[n++ % 3], 16);
}
static void squawk(Piece *p, double t) { if (part(TR_CHICKENS)) ga20_hit(p->m, t, 0, 0x06f90, 0x07c30, 184, 12); }
static void crow(Piece *p, double t) { if (part(TR_CHICKENS)) ga20_hit(p->m, t, 0, 0x11100, 0x13790, 131, 15); }

/* the chickens: a cluck on each sixteenth marked 'c', a squawk on 'S' */
static void chickens(Piece *p, double t0, const char *pattern)
{
	for (int i = 0; pattern[i]; i++) {
		if (pattern[i] == 'c') cluck(p, t0 + i * SIX);
		else if (pattern[i] == 'S') squawk(p, t0 + i * SIX);
	}
}

/* a timpani roll over n sixteenths: sixteenths, then thirty-seconds, growing */
static void roll(Piece *p, double t0, int n, int rate)
{
	int hits = n / 2 + (n - n / 2) * 2;
	for (int i = 0; i < hits; i++) {
		double t = i < n / 2 ? t0 + i * SIX : t0 + (n / 2) * SIX + (i - n / 2) * SIX / 2;
		timpani(p, t, rate, 3 + 7 * i / hits);
	}
}

/* the drums of a bar: kick 'k', snare 's' (a soft one 'g'), both 'b', on its sixteenths */
static void drums(Piece *p, double t0, const char *pattern)
{
	for (int i = 0; pattern[i]; i++) {
		double t = t0 + i * SIX;
		if (pattern[i] == 'k') kick(p, t);
		else if (pattern[i] == 's') snare(p, t, 14);
		else if (pattern[i] == 'g') snare(p, t, 6);
		else if (pattern[i] == 'b') { kick(p, t); snare(p, t, 14); }
	}
}
#define BEAT      "k...s...k.k.s..."
#define BEAT_PUSH "k...s...k.k.s.k."
#define BEAT_FILL "k...s...k.k.ssss"

/* the hi-hat: the select tune's own bar of it, stretched to this tempo */
static void hats(Piece *p, double t0, int bars)
{
	const ChipLog *sel = p->select;
	if (!part(TR_HATS) || !sel) return;
	const double margin = SELECT_BAR / 160;   /* the driver's writes for a beat come just before and after it */
	double s0 = p->select_t0 + SELECT_BAR - margin, s1 = s0 + SELECT_BAR;
	int snap[256];
	snapshot(sel, s0, snap);
	for (int n = 0; n < bars; n++) {
		double b0 = t0 + n * BAR;
		mix_add(p->m, b0, 0, 0x08, 7);
		for (int r = 0x27; r < 0x100; r += 8)
			if (snap[r] >= 0 && p->m->cur[r] != snap[r]) mix_add(p->m, b0, 0, (uint8_t)r, (uint8_t)snap[r]);
		for (int i = first_event(sel, s0); i < sel->n && sel->ev[i].t < s1; i++) {
			const ChipEv *e = &sel->ev[i];
			if (e->chip != 0) continue;
			bool mine = e->reg == 0x08 ? (e->data & 7) == 7 : (e->reg >= 0x20 && (e->reg & 7) == 7);
			if (mine) mix_add(p->m, b0 + (e->t - s0 - margin) * BAR / SELECT_BAR + 200, 0, e->reg, e->data);
		}
	}
	mix_add(p->m, t0 + bars * BAR - 1, 0, 0x08, 7);
}

/* the strings: two notes together, at the sixteenths and for the lengths of a rhythm */
typedef struct Hit { int at, len; } Hit;
static const Hit tresillo[] = { { 0, 3 }, { 3, 3 }, { 6, 2 }, { 8, 3 }, { 11, 3 }, { 14, 2 } };   /* 3+3+2, twice */
static const Hit two_stabs[] = { { 0, 1 }, { 2, 1 } };                                             /* the boss tune's two stabs */
static const Hit held[] = { { 0, 16 } };
#define RHYTHM(r) r, (int)(sizeof(r) / sizeof(Hit))

static void strings(Piece *p, double t0, int from, int to, int low, int high, const Hit *rhythm, int n)
{
	if (!part(TR_STRINGS)) return;
	for (int i = 0; i < n; i++) {
		if (rhythm[i].at < from || rhythm[i].at >= to) continue;
		double t = t0 + rhythm[i].at * SIX, dur = rhythm[i].len * SIX * 0.85;
		fm_note(p->m, t, dur, 5, low);
		fm_note(p->m, t, dur, 6, high);
	}
}

/* notes by number, for the strings */
enum { F3s = 54, G3 = 55, A3 = 57, Bb3 = 58, B3 = 59, C4 = 60, D4 = 62, E4 = 64, F4 = 65, F4s = 66 };

/* the bass: the boss tune's riff (three eighths, a chromatic walk down to the
 * fifth) on G, on C and on D, and plain octaves for the other chords */
#define RIFF_G "G2:2 G2:2 G2:2 G2 F#2 r F2 Eb2 r:3 D2:2"
#define RIFF_C "C3:2 C3:2 C3:2 C3 B2 r Bb2 Ab2 r:3 G2:2"
#define RIFF_D "D3:2 D3:2 D3:2 D3 C#3 r C3 Bb2 r:3 A2:2"

/* the opening, four bars: the crow over a timpani roll, then three calls of
 * the brass, each answered by the chickens, and a run up into the theme */
static void intro(Piece *p, double t0)
{
	double b1 = t0, b2 = t0 + BAR, b3 = t0 + 2 * BAR, b4 = t0 + 3 * BAR;
	crow(p, b1);
	roll(p, b1 + 8 * SIX, 8, TIMP_D);

	crash(p, b2);
	seq(p, TR_LEAD, b2, 0, -1, "G4:3 D5:3 G5:6", 0.88);
	seq(p, TR_HARMONY, b2, 1, -1, "D4:3 Bb4:3 D5:6", 0.88);
	seq(p, TR_BASS, b2, 4, -1, "G2:3 G2:3 G2:6", 0.9);
	strings(p, b2, 0, 16, Bb3, D4, RHYTHM(tresillo));
	drums(p, b2, "k..k..b.....s...");
	timpani(p, b2, TIMP_G, 9); timpani(p, b2 + 3 * SIX, TIMP_G, 9); timpani(p, b2 + 6 * SIX, TIMP_G, 10);
	chickens(p, b2, "............cccc");

	seq(p, TR_LEAD, b3, 0, -1, "Bb4:3 F5:3 Bb5:6", 0.88);
	seq(p, TR_HARMONY, b3, 1, -1, "F4:3 D5:3 F5:6", 0.88);
	seq(p, TR_BASS, b3, 4, -1, "Bb2:3 Bb2:3 Bb2:6", 0.9);
	strings(p, b3, 0, 16, D4, F4, RHYTHM(tresillo));
	drums(p, b3, "k..k..b.....s...");
	timpani(p, b3, TIMP_D, 9); timpani(p, b3 + 3 * SIX, TIMP_D, 9); timpani(p, b3 + 6 * SIX, TIMP_D, 10);
	chickens(p, b3, "............ccS.");

	seq(p, TR_LEAD, b4, 0, -1, "A4:3 D5:3 F#5:2 D5 E5 F#5 G5 A5 Bb5 C6 D6", 0.88);
	seq(p, TR_HARMONY, b4, 1, -1, "F#4:3 A4:3 D5:10", 0.9);
	seq(p, TR_BASS, b4, 4, -1, "D2:3 D2:3 D2:2 D2:2 D2:2 D2:2 D2:2", 0.9);
	strings(p, b4, 0, 16, F3s, A3, RHYTHM(tresillo));
	drums(p, b4, "k..k..b.k.k.ssss");
	timpani(p, b4, TIMP_D, 9); timpani(p, b4 + 3 * SIX, TIMP_D, 9);
	roll(p, b4 + 8 * SIX, 8, TIMP_D);
}

/* the theme, eight bars: Gm Gm Eb F, Gm Gm Eb-F Gm. The second time (full)
 * the second brass sings under it, the plucked lead doubles it, and it ends
 * on G major over a roll */
static void theme(Piece *p, double t0, bool full)
{
	static const char *lead[8] = {
		"G4:2 Bb4:2 C5:2 D5:6 G5:4",
		"F5:4 D5:2 Bb4:2 C5:2 D5:6",
		"Bb4:2 C5:2 D5:2 Eb5:6 G5:4",
		"F5:4 C5:2 A4:2 C5:2 F5:2 A5:4",
		"Bb5:6 A5:2 G5:4 D5:4",
		"F5:2 G5:2 F5:2 D5:2 Bb4:2 C5:2 D5:4",
		"Eb5:2 D5:2 Eb5:2 G5:2 F5:2 G5:2 A5:4",
		"G5:8",
	};
	static const char *under[8] = {
		"D4:2 G4:2 A4:2 Bb4:6 D5:4",
		"D5:4 Bb4:2 G4:2 A4:2 Bb4:6",
		"G4:2 A4:2 Bb4:2 Bb4:6 Eb5:4",
		"C5:4 A4:2 F4:2 A4:2 C5:2 F5:4",
		"G5:6 F5:2 D5:4 Bb4:4",
		"D5:2 D5:2 D5:2 Bb4:2 G4:2 A4:2 Bb4:4",
		"G4:2 G4:2 G4:2 Bb4:2 A4:2 C5:2 F5:4",
		"B4:8",
	};
	static const char *bass[8] = {
		RIFF_G, RIFF_G,
		"Eb2:2 Eb2:2 Eb3:2 Eb2:2 Eb2:2 Eb2:2 Eb3:2 Eb2:2",
		"F2:2 F2:2 F3:2 F2:2 F2:2 F2:2 A2:2 C3:2",
		RIFF_G, RIFF_G,
		"Eb2:2 Eb2:2 Eb3:2 Eb2:2 F2:2 F2:2 F3:2 F#2:2",
		RIFF_G,
	};
	for (int b = 0; b < 8; b++) {
		double t = t0 + b * BAR;
		seq(p, TR_LEAD, t, 0, -1, lead[b], 0.9);
		if (full) {
			seq(p, TR_HARMONY, t, 1, -1, under[b], 0.9);
			seq(p, TR_PLUCK, t, 2, 3, lead[b], 0.7);
		}
		seq(p, TR_BASS, t, 4, -1, bass[b], 0.9);
		drums(p, t, b == 3 ? BEAT_FILL : b == 7 ? (full ? BEAT_FILL : BEAT) : b == 6 ? BEAT_PUSH : BEAT);
	}
	hats(p, t0, 8);
	crash(p, t0);
	if (full) crash(p, t0 + 4 * BAR);
	strings(p, t0, 0, 16, Bb3, D4, RHYTHM(tresillo));
	strings(p, t0 + BAR, 0, 16, Bb3, D4, RHYTHM(tresillo));
	strings(p, t0 + 2 * BAR, 0, 16, G3, Bb3, RHYTHM(tresillo));
	strings(p, t0 + 3 * BAR, 0, 16, A3, C4, RHYTHM(tresillo));
	strings(p, t0 + 4 * BAR, 0, 16, Bb3, D4, RHYTHM(tresillo));
	strings(p, t0 + 5 * BAR, 0, 16, Bb3, D4, RHYTHM(tresillo));
	strings(p, t0 + 6 * BAR, 0, 8, G3, Bb3, RHYTHM(tresillo));
	strings(p, t0 + 6 * BAR, 8, 16, A3, C4, RHYTHM(tresillo));
	strings(p, t0 + 7 * BAR, 0, 16, full ? B3 : Bb3, D4, RHYTHM(tresillo));
	/* its last bar: the long note, and the chickens have the rest of it */
	if (full) roll(p, t0 + 7 * BAR + 8 * SIX, 8, TIMP_D);
	chickens(p, t0 + 7 * BAR, full ? "........cccccS.." : "........cccc.cS.");
}

/* the bridge, eight bars, in the boss tune's manner: G7 G7 C7 G7, G7 C7 D7
 * D7. The plucked lead plays half a bar and the chickens answer; then the
 * brass joins with the boss tune's two stabs, and it all climbs on D to the
 * crow and a roll */
static void bridge(Piece *p, double t0)
{
	static const char *pluck[8] = {
		"G4:2 B4:2 D5:2 E5:2",
		"F5:2 E5:2 D5:2 B4:2",
		"C5:2 E5:2 G5:2 A5:2",
		"G5:2 F5:2 D5:2 B4:2 G4:4",
		"B4:2 C5:2 D5:2 F5:2 G5:4",
		"E4:2 F4:2 G4:2 Bb4:2 C5:4",
		"D5 F#5 A5 F#5 D5 F#5 A5 F#5 D5 F#5 A5 C6 A5 F#5 A5 C6",
		"",
	};
	static const char *answer[8] = {
		"........cccc.cS.",
		"........ccc.S...",
		"........cccc.cS.",
		"............cccc",
		"", "",
		"cccccccccccccccc",
		"",
	};
	static const char *bass[8] = { RIFF_G, RIFF_G, RIFF_C, RIFF_G, RIFF_G, RIFF_C, RIFF_D, "D2:2 D2:2 D2:2 D2:2 D2:2 D2:2 D2:2 D2:2" };
	static const int chord[8][2] = { { B3, F4 }, { B3, F4 }, { Bb3, E4 }, { B3, F4 }, { B3, F4 }, { Bb3, E4 }, { C4, F4s }, { C4, F4s } };
	for (int b = 0; b < 8; b++) {
		double t = t0 + b * BAR;
		seq(p, TR_PLUCK, t, 2, 3, pluck[b], 0.7);
		chickens(p, t, answer[b]);
		seq(p, TR_BASS, t, 4, -1, bass[b], 0.9);
		if (b < 6) strings(p, t, 0, 16, chord[b][0], chord[b][1], RHYTHM(two_stabs));
		else strings(p, t, 0, 16, chord[b][0], chord[b][1], RHYTHM(held));
		drums(p, t, b == 3 ? BEAT_FILL : b == 6 ? "k.g.s.g.k.g.s.g." : b == 7 ? "k...k...k...ssss" : BEAT);
	}
	hats(p, t0, 7);
	/* the brass: the two stabs at the end of bars 5 and 6, then held through the climb */
	seq(p, TR_LEAD, t0 + 4 * BAR, 0, -1, "r:12 D5 r D5", 0.8);
	seq(p, TR_HARMONY, t0 + 4 * BAR, 1, -1, "r:12 B4 r B4", 0.8);
	seq(p, TR_LEAD, t0 + 5 * BAR, 0, -1, "r:12 E5 r E5", 0.8);
	seq(p, TR_HARMONY, t0 + 5 * BAR, 1, -1, "r:12 Bb4 r Bb4", 0.8);
	seq(p, TR_LEAD, t0 + 6 * BAR, 0, -1, "D5:16 D5:4 F#5:4 A5:4 C6:4", 0.92);
	seq(p, TR_HARMONY, t0 + 6 * BAR, 1, -1, "A4:16 A4:4 D5:4 F#5:4 A5:4", 0.92);
	crow(p, t0 + 7 * BAR);
	roll(p, t0 + 7 * BAR, 16, TIMP_D);
}

typedef struct Instruments { Patch brass, strings, bass, pluck_a, pluck_b; } Instruments;

static bool find_instruments(const ChipLog *boss, const ChipLog *title, Instruments *in)
{
	return patch_find(title, 1, 38, 0x4d611aa9u, &in->brass) &&      /* the title tune's brass */
		patch_find(title, 3, 57, 0x873030e4u, &in->strings) &&       /* and its strings */
		patch_find(boss, 1, 0, 0x70542510u, &in->bass) &&            /* the boss tune's bass */
		patch_find(boss, 2, 16, 0xe1dc865fu, &in->pluck_a) &&        /* and the two halves of its lead */
		patch_find(boss, 3, 16, 0xa555a100u, &in->pluck_b);
}

/* how loud each instrument is (0.75 dB quieter a step, from how the game had
 * it); HOOK_TITLE_LEVEL_name=steps to try another */
static int level_of(const char *name, int normal)
{
	char var[64];
	snprintf(var, sizeof(var), "HOOK_TITLE_LEVEL_%s", name);
	const char *e = getenv(var);
	return e ? atoi(e) : normal;
}

/* the whole stream: the opening, then theme, bridge, theme twice over (the
 * second time is the one that goes round: it starts with the first one's last
 * notes still sounding) */
static bool compose(const ChipLog *boss, const ChipLog *select, const ChipLog *title, ChipLog *out, uint32_t *loop_from, uint32_t *total)
{
	Instruments in;
	if (!find_instruments(boss, title, &in)) return false;
	Mix m;
	memset(&m, 0, sizeof(m));
	for (int i = 0; i < 256; i++) m.cur[i] = -1;
	Piece p = { &m, select, -1 };
	for (int i = 0; i < select->n; i++)
		if (select->ev[i].chip == 0 && select->ev[i].reg == 0x08 && (select->ev[i].data & 0x78)) { p.select_t0 = select->ev[i].t; break; }
	if (p.select_t0 < 0 || select->ev[select->n - 1].t < p.select_t0 + 2 * SELECT_BAR) return false;
	const char *s = getenv("HOOK_TITLE_SOLO");
	solo = s ? (unsigned)strtoul(s, NULL, 0) : 0;

	voice_load(&m, 0, 0, &in.brass, level_of("BRASS", 3));
	voice_load(&m, 0, 1, &in.brass, level_of("BRASS2", 9));
	voice_load(&m, 0, 2, &in.pluck_a, level_of("PLUCK", -4));
	voice_load(&m, 0, 3, &in.pluck_b, level_of("PLUCK", -4));
	voice_load(&m, 0, 4, &in.bass, level_of("BASS", -4));
	voice_load(&m, 0, 5, &in.strings, level_of("STRINGS", 6));
	voice_load(&m, 0, 6, &in.strings, level_of("STRINGS", 6));

	double at = 2000;   /* a moment for the instruments to be set */
	intro(&p, at); at += 4 * BAR;
	for (int pass = 0; pass < 2; pass++) {
		if (pass == 1) *loop_from = (uint32_t)(at + 0.5);
		theme(&p, at, false); at += 8 * BAR;
		bridge(&p, at); at += 8 * BAR;
		theme(&p, at, true); at += 8 * BAR;
	}
	*total = (uint32_t)(at + 0.5);
	if (m.failed) { free(m.ev); return false; }
	qsort(m.ev, (size_t)m.n, sizeof(MixEv), mix_cmp);
	out->n = 0;
	out->rate = M92_AUDIO_RATE;
	for (int i = 0; i < m.n; i++) log_add(out, (uint32_t)(m.ev[i].t + 0.5), m.ev[i].chip, m.ev[i].reg, m.ev[i].data);
	bool ok = out->n == m.n;
	free(m.ev);
	return ok;
}

/* ---- the player: a YM2151 and a GA20 of its own ------------------------------------------- */
typedef struct Player {
	void *ym;
	Ga20Channel ga[4];
	uint8_t ga_regs[32];
	const uint8_t *samples;
	const ChipLog *log;
	int next;
	uint32_t pos, total;
	int16_t *out;
	float peak;
	uint32_t clipped;
} Player;

#define PLAYER_GAIN 0.80f

static bool player_begin(Player *p, const ChipLog *log, const uint8_t *samples, uint32_t total)
{
	memset(p, 0, sizeof(*p));
	p->ym = ym2151_create(NULL);
	p->out = (int16_t *)malloc(sizeof(int16_t) * (size_t)(total + 1));
	if (!p->ym || !p->out) return false;
	ym2151_reset(p->ym);
	p->samples = samples;
	p->log = log;
	p->total = total;
	return true;
}

static void player_end(Player *p)
{
	if (p->ym) ym2151_destroy(p->ym);
	p->ym = NULL;
}

/* as the board's (m92_sound.c, from MAME's iremga20.cpp) */
static void player_ga20_write(Player *p, unsigned offset, uint8_t data)
{
	offset &= 0x1f;
	p->ga_regs[offset] = data;
	int ch = (int)(offset >> 3);
	switch (offset & 7) {
	case 4: p->ga[ch].rate = data; break;
	case 5: p->ga[ch].volume = (data * 256u) / (data + 10u); break;
	case 6:
		if (data & 2) {
			p->ga[ch].play = 1;
			p->ga[ch].pos = (uint32_t)(p->ga_regs[ch << 3 | 0] | p->ga_regs[ch << 3 | 1] << 8) << 4;
			p->ga[ch].end = (uint32_t)(p->ga_regs[ch << 3 | 2] | p->ga_regs[ch << 3 | 3] << 8) << 4;
			p->ga[ch].counter = 0x100;
		} else {
			p->ga[ch].play = 0;
		}
		break;
	}
}

/* some more of it; true when it is all there */
static bool player_step(Player *p, int samples)
{
	const ChipLog *l = p->log;
	for (int n = 0; n < samples && p->pos < p->total; n++, p->pos++) {
		while (p->next < l->n && l->ev[p->next].t <= p->pos) {
			const ChipEv *e = &l->ev[p->next++];
			if (e->chip == 0) { ym2151_write(p->ym, 0, e->reg); ym2151_write(p->ym, 1, e->data); }
			else player_ga20_write(p, e->reg, e->data);
		}
		int32_t acc = 0;
		for (int tick = 0; tick < 16; tick++) {
			for (int i = 0; i < 4; i++) {
				Ga20Channel *ch = &p->ga[i];
				if (!ch->play) continue;
				int sample = p->samples[ch->pos & 0x7ffff];
				if (sample == 0x00) { ch->play = 0; continue; }
				acc += (sample - 0x80) * (int32_t)ch->volume;
				ch->counter--;
				if (ch->counter <= (int32_t)ch->rate) { ch->pos++; ch->counter = 0x100; }
			}
		}
		int32_t l32, r32;
		ym2151_generate(p->ym, &l32, &r32);
		/* the board's speaker: the YM2151's two outputs at 0.40, the GA20 at 1.0 */
		float v = 0.40f * ((float)l32 / 32768.0f) + 0.40f * ((float)r32 / 32768.0f) + ((float)acc / 16.0f) / (32768.0f * 4.0f);
		if (fabsf(v) > p->peak) p->peak = fabsf(v);
		v *= PLAYER_GAIN;
		if (v > 1.0f) { v = 1.0f; p->clipped++; } else if (v < -1.0f) { v = -1.0f; p->clipped++; }
		p->out[p->pos] = (int16_t)(v * 32767.0f);
	}
	return p->pos >= p->total;
}

/* ---- the title music, a little at a time ---------------------------------------------------- */
#define TITLE_MAGIC 0x314d5448u   /* "HTM1" */
#define TITLE_VERSION 2u          /* of the piece: a new one makes the old cache stale */

enum { TM_IDLE, TM_BOSS, TM_SELECT, TM_TITLE, TM_RENDER, TM_DONE, TM_FAILED };
static int tm_state = TM_IDLE;
static uint32_t tm_rom;
static ChipLog tm_boss, tm_select, tm_title, tm_mix;
static Player tm_player;
static uint32_t tm_loop_from, tm_total;

static void cache_path(App *a, char *path, size_t n) { snprintf(path, n, "%stitle_music_cache.bin", a->base_dir); }

static bool cache_load(App *a)
{
	char path[1100];
	cache_path(a, path, sizeof(path));
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	uint32_t h[6];
	bool ok = fread(h, 4, 6, f) == 6 && h[0] == TITLE_MAGIC && h[1] == a->roms.info.id && h[2] == TITLE_VERSION &&
		h[3] > 0 && h[4] > 0 && h[4] < 60u * 1000 * 1000 && h[5] < h[4];
	if (ok) {
		int16_t *pcm = (int16_t *)malloc(sizeof(int16_t) * (size_t)h[4]);
		ok = pcm && fread(pcm, 2, h[4], f) == h[4] && music_set_remix(pcm, (int)h[4], (int)h[5], (int)h[3]);
		free(pcm);
	}
	fclose(f);
	return ok;
}

static void cache_save(App *a, const int16_t *pcm, uint32_t n, uint32_t loop_from)
{
	char path[1100];
	cache_path(a, path, sizeof(path));
	FILE *f = fopen(path, "wb");
	if (!f) return;
	uint32_t h[6] = { TITLE_MAGIC, a->roms.info.id, TITLE_VERSION, M92_AUDIO_RATE, n, loop_from };
	fwrite(h, 4, 6, f);
	fwrite(pcm, 2, n, f);
	fclose(f);
}

static void tm_free(void)
{
	free(tm_boss.ev); free(tm_select.ev); free(tm_title.ev); free(tm_mix.ev);
	memset(&tm_boss, 0, sizeof(tm_boss));
	memset(&tm_select, 0, sizeof(tm_select));
	memset(&tm_title, 0, sizeof(tm_title));
	memset(&tm_mix, 0, sizeof(tm_mix));
	player_end(&tm_player);
	free(tm_player.out);
	tm_player.out = NULL;
}

static bool title_music_work(App *a, double seconds);
bool title_music_update(App *a) { return title_music_work(a, 1.0 / 200); }

/* as much as SECONDS allow (the loading screen gives it most of a frame; the menus, once, gave it 5 ms) */
bool title_music_step(App *a, double seconds) { return title_music_work(a, seconds); }

bool title_music_done(const App *a) { return !a->have_rom || ((tm_state == TM_DONE || tm_state == TM_FAILED) && tm_rom == a->roms.info.id); }

/* how far along, 0-1: the three tunes played on the chips (by frames), then the piece rendered (by samples) */
float title_music_progress(const App *a)
{
	if (title_music_done(a)) return 1.0f;
	const float play = (float)(BOSS_SECONDS + SELECT_SECONDS + TITLE_SECONDS);
	const float sofar = clog_frames ? (float)clog_frame / (float)clog_frames : 0.0f;
	switch (tm_state) {
	case TM_BOSS: return 0.7f * (sofar * BOSS_SECONDS) / play;
	case TM_SELECT: return 0.7f * (BOSS_SECONDS + sofar * SELECT_SECONDS) / play;
	case TM_TITLE: return 0.7f * (BOSS_SECONDS + SELECT_SECONDS + sofar * TITLE_SECONDS) / play;
	case TM_RENDER: return 0.7f + 0.3f * (tm_total ? (float)tm_player.pos / (float)tm_total : 0.0f);
	default: return 0.0f;
	}
}

static bool title_music_work(App *a, double seconds)
{
	if (!a->m || !a->have_rom) return false;
	if ((tm_state == TM_DONE || tm_state == TM_FAILED) && tm_rom == a->roms.info.id) return false;
	if (tm_state == TM_IDLE || tm_rom != a->roms.info.id) {
		chip_capture_abort(a);
		tm_free();
		tm_rom = a->roms.info.id;
		if (cache_load(a)) { tm_state = TM_DONE; return false; }
		if (!chip_capture_begin(a, BOSS_TUNE, BOSS_SECONDS, &tm_boss)) { tm_state = TM_FAILED; return false; }
		tm_state = TM_BOSS;
	}
	/* a little each frame, the menus (and the jig) going on meanwhile */
	const Uint64 t0 = SDL_GetPerformanceCounter(), budget = (Uint64)((double)SDL_GetPerformanceFrequency() * seconds);
	while (SDL_GetPerformanceCounter() - t0 < budget) {
		if (tm_state == TM_BOSS) {
			if (!chip_capture_step(a, 2)) continue;
			if (!chip_capture_begin(a, SELECT_TUNE, SELECT_SECONDS, &tm_select)) { tm_state = TM_FAILED; break; }
			tm_state = TM_SELECT;
		} else if (tm_state == TM_SELECT) {
			if (!chip_capture_step(a, 2)) continue;
			if (!chip_capture_begin(a, TITLE_TUNE, TITLE_SECONDS, &tm_title)) { tm_state = TM_FAILED; break; }
			tm_state = TM_TITLE;
		} else if (tm_state == TM_TITLE) {
			if (!chip_capture_step(a, 2)) continue;
			if (!compose(&tm_boss, &tm_select, &tm_title, &tm_mix, &tm_loop_from, &tm_total) ||
				!player_begin(&tm_player, &tm_mix, a->roms.samples, tm_total)) { tm_state = TM_FAILED; break; }
			tm_state = TM_RENDER;
		} else if (tm_state == TM_RENDER) {
			if (!player_step(&tm_player, 1024)) continue;
			if (music_set_remix(tm_player.out, (int)tm_total, (int)tm_loop_from, M92_AUDIO_RATE)) {
				cache_save(a, tm_player.out, tm_total, tm_loop_from);
				tm_state = TM_DONE;
			} else tm_state = TM_FAILED;
			break;
		} else break;
	}
	if (tm_state == TM_DONE || tm_state == TM_FAILED) { tm_free(); return false; }
	return true;
}

/* the game is starting: the board is wanted (the rendering, which does not need it, waits) */
void title_music_abort(App *a)
{
	if (tm_state == TM_BOSS || tm_state == TM_SELECT || tm_state == TM_TITLE) {
		chip_capture_abort(a);
		tm_free();
		tm_state = TM_IDLE;
	}
}

/* --title-wav FILE: the piece to a WAV at the chips' own rate, all at once
 * (HOOK_TITLE_SOLO=mask for some of its parts only) */
int title_music_wav(App *a, const char *path)
{
	ChipLog boss = { 0 }, sel = { 0 }, title = { 0 }, mix = { 0 };
	Player p;
	uint32_t loop_from = 0, total = 0;
	int rc = 1;
	memset(&p, 0, sizeof(p));
	if (!chip_capture_begin(a, BOSS_TUNE, BOSS_SECONDS, &boss)) return 1;
	while (!chip_capture_step(a, 600)) {}
	if (!chip_capture_begin(a, SELECT_TUNE, SELECT_SECONDS, &sel)) return 1;
	while (!chip_capture_step(a, 600)) {}
	if (!chip_capture_begin(a, TITLE_TUNE, TITLE_SECONDS, &title)) return 1;
	while (!chip_capture_step(a, 600)) {}
	if (!compose(&boss, &sel, &title, &mix, &loop_from, &total)) { fprintf(stderr, "the game's instruments are not where they were expected\n"); goto done; }
	if (!player_begin(&p, &mix, a->roms.samples, total)) goto done;
	while (!player_step(&p, 65536)) {}
	FILE *f = fopen(path, "wb");
	if (!f) goto done;
	uint8_t h[44] = { 'R', 'I', 'F', 'F' };
	uint32_t bytes = total * 2, v32;
	uint16_t v16;
	v32 = 36 + bytes; memcpy(h + 4, &v32, 4);
	memcpy(h + 8, "WAVEfmt ", 8);
	v32 = 16; memcpy(h + 16, &v32, 4);
	v16 = 1; memcpy(h + 20, &v16, 2); memcpy(h + 22, &v16, 2);
	v32 = M92_AUDIO_RATE; memcpy(h + 24, &v32, 4);
	v32 = M92_AUDIO_RATE * 2; memcpy(h + 28, &v32, 4);
	v16 = 2; memcpy(h + 32, &v16, 2);
	v16 = 16; memcpy(h + 34, &v16, 2);
	memcpy(h + 36, "data", 4); memcpy(h + 40, &bytes, 4);
	fwrite(h, 1, 44, f);
	fwrite(p.out, 2, total, f);
	fclose(f);
	printf("title music: %.2f s to %s (%d writes, loops from %.2f s, peak %.2f, %u clipped)\n",
		total / (double)M92_AUDIO_RATE, path, mix.n, loop_from / (double)M92_AUDIO_RATE, p.peak, p.clipped);
	rc = 0;
done:
	player_end(&p);
	free(p.out);
	free(boss.ev); free(sel.ev); free(title.ev); free(mix.ev);
	return rc;
}

/* ---- the chickens' voices for the menus ------------------------------------------------------
 * The cluck, the squawk and the crow are samples of the GA20's (the boss tune
 * plays them); they are cut out of the ROM set as it is loaded and given to
 * music.c, at the rates the boss tune plays them. */
void chicken_sounds_update(App *a)
{
	static uint32_t rom;
	static const struct { uint32_t start, end; int rate; } s[CHICK_SOUNDS] = {
		{ 0x07c30, 0x080a0, 204 }, { 0x06f90, 0x07c30, 184 }, { 0x11100, 0x13790, 131 },
		{ 0x014c0, 0x05ef0, 212 }, { 0x00010, 0x014c0, 167 }, { 0x06c80, 0x06f90, 168 },   /* crash, timpani on G, kick */
	};
	if (!a->have_rom || !a->roms.samples || rom == a->roms.info.id) return;
	rom = a->roms.info.id;
	for (int k = 0; k < CHICK_SOUNDS; k++) {
		int n = 0, max = (int)(s[k].end - s[k].start);
		int16_t *pcm = (int16_t *)malloc(sizeof(int16_t) * (size_t)max);
		if (!pcm) return;
		while (n < max && a->roms.samples[s[k].start + n] != 0) {   /* a zero ends a sample */
			pcm[n] = (int16_t)((a->roms.samples[s[k].start + n] - 0x80) * 256);
			n++;
		}
		/* the GA20 steps at a quarter of the YM2151's clock, a byte every (256 - rate) steps */
		music_set_sample(k, pcm, n, (int)(M92_YM_CLOCK / 4 / (256 - s[k].rate)));
		free(pcm);
	}
}
