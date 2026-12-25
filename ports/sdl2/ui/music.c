/*
 * music.c - original music for the menus, made here and now by a small
 * synthesizer: a swashbuckling jig in D minor (6/8), the pirates' theme, then
 * a bright turn to F major, the theme again with a fairy's bells, and a
 * moonlit interlude. Fiddle-like lead, plucked bass, strings, celesta, frame
 * drum and shaker, through a reverb. Nothing in it comes from the game.
 *
 * Or it plays the title theme that theme.c renders with the game's own sound
 * chips and instruments (read from the user's ROM set at run time).
 *
 * assets/music.ogg, if present, plays instead. Menu sounds are mixed here too.
 */
#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#define STB_VORBIS_NO_PUSHDATA_API
#include "stb_vorbis.c"
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#undef L
#undef R
#undef C

#define TAU_F 6.28318530718f

/* ---- the score ----------------------------------------------------------------------- */
typedef struct { signed char note; unsigned char dur; } N;   /* MIDI note (0 = rest), eighths */
enum { D4 = 62, E4 = 64, F4 = 65, G4 = 67, A4 = 69, Bb4 = 70, B4 = 71, C5 = 72, Cs5 = 73, D5 = 74, E5 = 76, F5 = 77,
	G5 = 79, A5 = 81, Bb5 = 82 };

/* A: the pirates' theme */
static const N mel_a[] = {
	{A4,2},{D5,1},{D5,2},{E5,1},   {F5,2},{E5,1},{D5,2},{A4,1},
	{Bb4,2},{D5,1},{F5,2},{D5,1},  {E5,3},{C5,3},
	{A4,2},{D5,1},{D5,2},{F5,1},   {G5,2},{F5,1},{D5,2},{Bb4,1},
	{G4,1},{Bb4,1},{D5,1},{Cs5,2},{E5,1}, {D5,4},{0,1},{A4,1},
};
/* B: the turn to the major, all sails up */
static const N mel_b[] = {
	{C5,1},{F5,1},{A5,1},{A5,2},{G5,1},  {G5,2},{E5,1},{C5,2},{E5,1},
	{F5,2},{D5,1},{A4,2},{D5,1},         {Bb4,2},{D5,1},{F5,3},
	{A5,2},{F5,1},{C5,2},{F5,1},         {G5,1},{A5,1},{G5,1},{E5,2},{C5,1},
	{D5,2},{Bb4,1},{E5,2},{Cs5,1},       {D5,4},{0,1},{A4,1},
};
/* C: moonlight on the water */
static const N mel_c[] = {
	{F5,3},{D5,3}, {C5,3},{A4,3}, {Bb4,3},{D5,3}, {Cs5,6},
	{D5,3},{F5,3}, {A5,3},{G5,1},{F5,2}, {G5,3},{D5,3}, {E5,3},{Cs5,2},{A4,1},
};

/* chords per half bar: the bass note (MIDI, octave 2) and minor or not */
typedef struct { signed char root; bool minor; } Ch;
#define cD {38, true}
#define cBb {34, false}
#define cC {36, false}
#define cF {41, false}
#define cG {43, true}
#define cA {45, false}
static const Ch ch_a[16] = { cD, cD, cD, cD, cBb, cBb, cC, cC, cD, cD, cBb, cBb, cG, cA, cD, cD };
static const Ch ch_b[16] = { cF, cF, cC, cC, cD, cD, cBb, cBb, cF, cF, cC, cC, cBb, cA, cD, cD };
static const Ch ch_c[16] = { cBb, cBb, cF, cF, cG, cG, cA, cA, cBb, cBb, cF, cF, cG, cG, cA, cA };

enum { SEC_A, SEC_B, SEC_A2, SEC_C };
static const int song[] = { SEC_A, SEC_B, SEC_A2, SEC_C };
#define SONG_SECTIONS 4
#define BAR 6
#define SECTION_EIGHTHS (8 * BAR)
#define SONG_EIGHTHS (SONG_SECTIONS * SECTION_EIGHTHS)
#define TEMPO 112.0   /* dotted quarters a minute */

/* ---- instruments ---------------------------------------------------------------------- */
enum { I_LEAD, I_BASS, I_PAD, I_BELL, I_KICK, I_SHAKER, I_TOM, I_CLUCK, I_MALLET };
typedef struct {
	int inst;
	bool sfx;
	float freq, vel;
	float ph[3];
	float lp, lp2, hp_prev;
	int t, gate, delay;
	bool live;
} Voice;
#define MAX_VOICES 48
static Voice voices[MAX_VOICES];

typedef struct { double at; int inst; int note; float gate; float vel; } Ev;   /* seconds */
#define MAX_EVENTS 8192
static Ev events[MAX_EVENTS];
static int nevents;
static double song_len, loop_at;   /* seconds: the end, and where it goes back to */
static int loop_event;             /* the first event at or after loop_at */

static int rate = 48000;
static double samples_per_eighth;
static double song_pos;       /* in samples */
static int next_event;
#define EIGHTH_SECS (60.0 / (TEMPO * 3.0))
static int pending_song = -1;      /* a new piece, once the current one has faded: 0 the jig, 1 the remix, 2 the game's tune */
static int current_song;
/* the remix (theme.c renders it with the game's own sound chips): the whole
 * piece at the output rate, going round from loop_from once it reaches the end */
static int16_t *pcm;
static int pcm_n, pcm_loop;
static int pcm_pos;
/* the game's own title tune (game_sounds.c), the same way; and whether it (and the game's menu sounds) are wanted */
static int16_t *gpcm;
static int gpcm_n, gpcm_loop, gpcm_pos;
static bool use_game, want_remix;
static bool play_sample(int id, float pitch, float vol, int delay);
static float gain, gain_target;
static bool playing;
static uint32_t noise = 0x1234567u;

/* the reverb */
static float comb_buf[4][4096], comb_lp[4];
static int comb_len[4], comb_i[4];
static float ap_buf[2][1024];
static int ap_len[2], ap_i[2];

/* a song from a file instead */
static float *ogg;
static int ogg_len, ogg_rate;
static double ogg_pos;

static float mtof(int m) { return 440.0f * powf(2.0f, (m - 69) / 12.0f); }
static float white(void) { noise ^= noise << 13; noise ^= noise >> 17; noise ^= noise << 5; return (float)(int32_t)noise / 2147483648.0f; }

static void add_ev_t(double at, int inst, int note, float gate_secs, float vel)
{
	if (nevents < MAX_EVENTS) events[nevents++] = (Ev){ at, inst, note, gate_secs, vel };
}

static void add_ev(int eighth, int inst, int note, float gate, float vel)
{
	add_ev_t(eighth * EIGHTH_SECS, inst, note, (float)(gate * EIGHTH_SECS), vel);
}

static int ev_cmp(const void *a, const void *b)
{
	double d = ((const Ev *)a)->at - ((const Ev *)b)->at;
	return d < 0 ? -1 : (d > 0 ? 1 : 0);
}

static void finish_song(double len, double loop)
{
	qsort(events, (size_t)nevents, sizeof(Ev), ev_cmp);
	song_len = len;
	loop_at = loop;
	loop_event = 0;
	while (loop_event < nevents && events[loop_event].at < loop_at) loop_event++;
}

static void chord_notes(Ch c, int out[3])
{
	int base = c.root + 12;
	while (base < 50) base += 12;
	out[0] = base;
	out[1] = base + (c.minor ? 3 : 4);
	out[2] = base + 7;
}

static void build_song(void)
{
	nevents = 0;
	for (int s = 0; s < SONG_SECTIONS; s++) {
		int sec = song[s];
		int at = s * SECTION_EIGHTHS;
		const N *mel = sec == SEC_B ? mel_b : (sec == SEC_C ? mel_c : mel_a);
		int nmel = sec == SEC_B ? (int)(sizeof(mel_b) / sizeof(N)) : (sec == SEC_C ? (int)(sizeof(mel_c) / sizeof(N)) : (int)(sizeof(mel_a) / sizeof(N)));
		const Ch *ch = sec == SEC_B ? ch_b : (sec == SEC_C ? ch_c : ch_a);
		bool calm = sec == SEC_C;
		/* the tune */
		int e = at;
		for (int i = 0; i < nmel; i++) {
			if (mel[i].note) {
				float g = mel[i].dur >= 3 ? mel[i].dur * 0.97f : mel[i].dur * 0.82f;
				float accent = ((e - at) % 3 == 0) ? 1.0f : 0.8f;
				add_ev(e, I_LEAD, mel[i].note, g, (calm ? 0.75f : 1.0f) * accent);
				/* the theme's return: the fairy's bells double it an octave up */
				if (sec == SEC_A2) add_ev(e, I_BELL, mel[i].note + 12, 1, 0.45f);
			}
			e += mel[i].dur;
		}
		for (int half = 0; half < 16; half++) {
			int h0 = at + half * 3;
			Ch c = ch[half];
			int tri[3];
			chord_notes(c, tri);
			/* strings: one chord a half bar, held */
			for (int k = 0; k < 3; k++) add_ev(h0, I_PAD, tri[k], 2.95f, calm ? 1.0f : 0.7f);
			if (calm) {
				/* the bass breathes, the bells ripple */
				if (half % 2 == 0) add_ev(h0, I_BASS, c.root, 5.5f, 0.8f);
				static const int arp[3] = { 0, 1, 2 };
				for (int k = 0; k < 3; k++) {
					int idx = (half & 1) ? 2 - arp[k] : arp[k];
					add_ev(h0 + k, I_BELL, tri[idx] + 24, 1, 0.38f);
				}
				if (half % 4 == 0) add_ev(h0, I_KICK, 0, 1, 0.45f);
			} else {
				add_ev(h0, I_BASS, c.root, 1.6f, 1.0f);
				add_ev(h0 + 2, I_BASS, c.root + 7, 0.8f, 0.55f);
				add_ev(h0, I_KICK, 0, 1, (half & 1) ? 0.7f : 1.0f);
				add_ev(h0 + 1, I_SHAKER, 0, 1, 0.35f);
				add_ev(h0 + 2, I_SHAKER, 0, 1, 0.65f);
				if (half % 4 == 0) add_ev(h0, I_BELL, tri[2] + 24, 1, 0.22f);
			}
		}
		if (!calm) {
			/* a drum fill into the next section */
			int f = at + SECTION_EIGHTHS - 3;
			add_ev(f, I_TOM, 50, 1, 0.7f);
			add_ev(f + 1, I_TOM, 47, 1, 0.8f);
			add_ev(f + 2, I_TOM, 43, 1, 0.95f);
		}
	}
	finish_song(SONG_EIGHTHS * EIGHTH_SECS, 0);
}

static void trigger(int inst, float freq, float gate_secs, float vel, bool sfx, int delay)
{
	Voice *v = NULL;
	for (int i = 0; i < MAX_VOICES; i++) if (!voices[i].live) { v = &voices[i]; break; }
	if (!v) {   /* take the oldest */
		v = &voices[0];
		for (int i = 1; i < MAX_VOICES; i++) if (voices[i].t > v->t) v = &voices[i];
	}
	memset(v, 0, sizeof(*v));
	v->inst = inst;
	v->sfx = sfx;
	v->freq = freq;
	v->vel = vel;
	v->gate = (int)(gate_secs * rate);
	v->delay = delay;
	v->live = true;
	for (int k = 0; k < 3; k++) v->ph[k] = (float)(k * 0.31);
}

static inline float saw(float *ph, float inc)
{
	*ph += inc;
	if (*ph >= 1.0f) *ph -= 1.0f;
	return 2.0f * *ph - 1.0f;
}

static inline float sine(float *ph, float inc)
{
	*ph += inc;
	if (*ph >= 1.0f) *ph -= 1.0f;
	return sinf(TAU_F * *ph);
}

static inline float lp1(float *st, float x, float cutoff)
{
	float a = 1.0f - expf(-TAU_F * cutoff / (float)rate);
	*st += a * (x - *st);
	return *st;
}

/* one sample of a voice; false once it is silent for good */
static bool voice_sample(Voice *v, float *out)
{
	if (v->delay > 0) { v->delay--; *out = 0; return true; }
	float sr = (float)rate;
	float t = v->t / sr;
	float rel = v->t > v->gate ? (v->t - v->gate) / sr : 0.0f;
	float s = 0, env;
	switch (v->inst) {
	case I_LEAD: {
		float att = t < 0.012f ? t / 0.012f : 1.0f;
		env = att * (0.68f + 0.32f * expf(-t / 0.18f)) * expf(-rel / 0.05f);
		float vib = 1.0f + 0.0045f * (t > 0.18f ? fminf(1.0f, (t - 0.18f) / 0.25f) : 0.0f) * sinf(TAU_F * 5.6f * t);
		float inc = v->freq * vib / sr;
		float a = saw(&v->ph[0], inc * 1.0023f), b = saw(&v->ph[1], inc * 0.9977f);
		v->ph[2] += inc;
		if (v->ph[2] >= 1.0f) v->ph[2] -= 1.0f;
		float sq = v->ph[2] < 0.32f ? 1.0f : -1.0f;
		float x = 0.5f * (a + b) + 0.35f * sq;
		x = lp1(&v->lp, x, 1800.0f + 2600.0f * expf(-t / 0.08f));
		x = lp1(&v->lp2, x, 4200.0f);
		s = x * env * 0.20f * v->vel;
		if (rel > 0.4f) return false;
		break;
	}
	case I_BASS: {
		env = (t < 0.004f ? t / 0.004f : 1.0f) * expf(-t / 0.42f) * expf(-rel / 0.04f);
		float inc = v->freq / sr;
		v->ph[0] += inc;
		if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
		float tri = 4.0f * fabsf(v->ph[0] - 0.5f) - 1.0f;
		float x = tri + 0.35f * (2.0f * v->ph[0] - 1.0f);
		x = lp1(&v->lp, x, 500.0f + 1400.0f * expf(-t / 0.05f));
		s = x * env * 0.42f * v->vel;
		if (rel > 0.3f || t > 4.0f) return false;
		break;
	}
	case I_PAD: {
		float att = t < 0.28f ? t / 0.28f : 1.0f;
		env = att * expf(-rel / 0.35f);
		float inc = v->freq / sr;
		float x = saw(&v->ph[0], inc * 0.996f) + saw(&v->ph[1], inc) + saw(&v->ph[2], inc * 1.004f);
		x = lp1(&v->lp, x, 1100.0f);
		x = lp1(&v->lp2, x, 1400.0f);
		s = x * env * 0.032f * v->vel;
		if (rel > 2.0f) return false;
		break;
	}
	case I_BELL: {
		env = (t < 0.002f ? t / 0.002f : 1.0f) * expf(-t / (v->sfx ? 0.09f : 0.55f));
		float inc = v->freq / sr;
		float x = sine(&v->ph[0], inc) + 0.35f * expf(-t / 0.12f) * sine(&v->ph[1], inc * 2.0f)
			+ 0.18f * expf(-t / 0.05f) * sine(&v->ph[2], inc * 4.07f);
		s = x * env * 0.13f * v->vel;
		if (t > 3.0f) return false;
		break;
	}
	case I_MALLET: {
		/* the menus' choosing and going back: a soft wooden bar (a quick start, its overtone gone first, a short ring) */
		env = (t < 0.004f ? t / 0.004f : 1.0f) * expf(-t / 0.16f);
		const float inc = v->freq / sr;
		const float x = sine(&v->ph[0], inc) + 0.5f * expf(-t / 0.025f) * sine(&v->ph[1], inc * 3.98f)
			+ 0.2f * expf(-t / 0.06f) * sine(&v->ph[2], inc * 2.0f);
		s = x * env * 0.16f * v->vel;
		if (t > 1.2f) return false;
		break;
	}
	case I_KICK: {
		env = expf(-t / 0.2f);
		float f = 52.0f + 90.0f * expf(-t / 0.028f);
		float x = sine(&v->ph[0], f / sr) + (t < 0.004f ? 0.4f * white() : 0.0f);
		s = x * env * 0.5f * v->vel;
		if (t > 0.9f) return false;
		break;
	}
	case I_SHAKER: {
		env = (t < 0.003f ? t / 0.003f : 1.0f) * expf(-t / 0.035f);
		float n = white();
		float x = n - v->hp_prev;
		v->hp_prev = n;
		s = x * env * 0.09f * v->vel;
		if (t > 0.3f) return false;
		break;
	}
	case I_CLUCK: {
		/* a hen's "bawk": a reedy squawk that falls in pitch, with a little rasp */
		env = (t < 0.006f ? t / 0.006f : 1.0f) * expf(-t / 0.07f);
		float f = v->freq * (1.0f + 0.6f * expf(-t / 0.02f)) * (1.0f - 0.35f * t / 0.18f);
		v->ph[0] += f / sr;
		if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
		float x = (v->ph[0] < 0.3f ? 1.0f : -0.45f) + 0.25f * white();
		x = lp1(&v->lp, x, 2400.0f);
		s = x * env * 0.16f * v->vel;
		if (t > 0.25f) return false;
		break;
	}
	case I_TOM: {
		env = expf(-t / 0.22f);
		float f = v->freq * (1.0f + 0.5f * expf(-t / 0.03f));
		s = sine(&v->ph[0], f / sr) * env * 0.38f * v->vel;
		if (t > 1.0f) return false;
		break;
	}
	}
	v->t++;
	*out = s;
	return true;
}

static float reverb(float x)
{
	float acc = 0;
	for (int k = 0; k < 4; k++) {
		float y = comb_buf[k][comb_i[k]];
		comb_lp[k] = y * 0.72f + comb_lp[k] * 0.28f;
		comb_buf[k][comb_i[k]] = x + comb_lp[k] * 0.80f;
		if (++comb_i[k] >= comb_len[k]) comb_i[k] = 0;
		acc += y;
	}
	acc *= 0.25f;
	for (int k = 0; k < 2; k++) {
		float b = ap_buf[k][ap_i[k]];
		float y = -acc + b;
		ap_buf[k][ap_i[k]] = acc + b * 0.5f;
		if (++ap_i[k] >= ap_len[k]) ap_i[k] = 0;
		acc = y;
	}
	return acc;
}

static void restart_song(void)
{
	song_pos = 0;
	next_event = 0;
	for (int i = 0; i < MAX_VOICES; i++) if (!voices[i].sfx) voices[i].live = false;
}

/* the rendered remix: n samples at src_rate, repeating from loop_from. A copy is
 * kept (at the output rate); music_use_remix then chooses it or the jig */
static int16_t *to_rate(const int16_t *src, int n, int src_rate, int *m_out)
{
	int m = (int)((double)n * rate / src_rate);
	int16_t *b = (int16_t *)malloc(sizeof(int16_t) * (size_t)(m + 1));
	if (!b) return NULL;
	for (int i = 0; i < m; i++) {
		double x = (double)i * src_rate / rate;
		int j = (int)x;
		double f = x - j;
		int a = src[j], c = j + 1 < n ? src[j + 1] : a;
		b[i] = (int16_t)(a + (c - a) * f);
	}
	*m_out = m;
	return b;
}

static void choose_song(void);

bool music_set_game(const int16_t *src, int n, int loop_from, int src_rate)
{
	if (!src || n <= 0 || src_rate <= 0 || loop_from < 0 || loop_from >= n) return false;
	int m;
	int16_t *b = to_rate(src, n, src_rate, &m);
	if (!b) return false;
	if (current_song == 2) { current_song = 0; build_song(); restart_song(); }   /* the old one is going */
	free(gpcm);
	gpcm = b;
	gpcm_n = m;
	gpcm_loop = (int)((double)loop_from * rate / src_rate);
	gpcm_pos = 0;
	choose_song();
	return true;
}

bool music_has_game(void) { return gpcm != NULL; }

void music_use_game(bool on)
{
	if (use_game == on) return;
	use_game = on;
	choose_song();
}

bool music_set_remix(const int16_t *src, int n, int loop_from, int src_rate)
{
	if (!src || n <= 0 || src_rate <= 0 || loop_from < 0 || loop_from >= n) return false;
	int m;
	int16_t *b = to_rate(src, n, src_rate, &m);
	if (!b) return false;
	if (current_song == 1) { current_song = 0; build_song(); restart_song(); }   /* the old one is going */
	free(pcm);
	pcm = b;
	pcm_n = m;
	pcm_loop = (int)((double)loop_from * rate / src_rate);
	pcm_pos = 0;
	return true;
}

bool music_has_remix(void) { return pcm != NULL; }

void music_use_remix(bool on)
{
	want_remix = on;
	choose_song();
}

/* the piece wanted now: the game's tune (Retro), else the remix if wanted and made, else the jig */
static void choose_song(void)
{
	int want = use_game && gpcm ? 2 : want_remix && pcm ? 1 : 0;
	if (want == (pending_song >= 0 ? pending_song : current_song)) return;
	pending_song = want;
	if (gain <= 0.0f && !playing) {   /* nothing to fade: straight away */
		current_song = pending_song;
		pending_song = -1;
		if (current_song == 0) build_song();
		pcm_pos = gpcm_pos = 0;
		restart_song();
	}
}

/* how far into the title theme the music is (seconds), while it plays; else -1 */
double music_remix_time(void)
{
	if (current_song != 1 || pending_song >= 0 || !pcm || !playing) return -1;
	return (double)pcm_pos / rate;
}

bool music_is_remix(void) { return (pending_song >= 0 ? pending_song : current_song) == 1; }

void music_init(const char *base_dir, int device_rate)
{
	rate = device_rate > 0 ? device_rate : 48000;
	samples_per_eighth = rate * 60.0 / (TEMPO * 3.0);
	static const int cl[4] = { 1557, 1617, 1491, 1422 }, al[2] = { 225, 556 };
	for (int k = 0; k < 4; k++) { comb_len[k] = cl[k] * rate / 44100; if (comb_len[k] > 4096) comb_len[k] = 4096; }
	for (int k = 0; k < 2; k++) { ap_len[k] = al[k] * rate / 44100; if (ap_len[k] > 1024) ap_len[k] = 1024; }
	build_song();
	restart_song();
	/* a song of your own */
	const char *dirs[] = { "assets/", "../../assets/", "../assets/" };
	for (int d = 0; d < 3 && !ogg; d++) {
		char path[1200];
		snprintf(path, sizeof(path), "%s%smusic.ogg", base_dir ? base_dir : "", dirs[d]);
		int ch = 0, sr = 0;
		short *pcm = NULL;
		int n = stb_vorbis_decode_filename(path, &ch, &sr, &pcm);
		if (n > 0 && pcm && ch > 0) {
			ogg = (float *)malloc(sizeof(float) * (size_t)n);
			for (int i = 0; i < n; i++) {
				int acc = 0;
				for (int c = 0; c < ch; c++) acc += pcm[i * ch + c];
				ogg[i] = acc / (32768.0f * ch);
			}
			ogg_len = n;
			ogg_rate = sr;
		}
		free(pcm);
	}
}

/* straight in at full volume, from the start (for recording the title screen) */
void music_start_now(void)
{
	restart_song();
	ogg_pos = 0;
	pcm_pos = 0;
	playing = true;
	gain = gain_target = 1.0f;
}

void music_set_playing(bool on)
{
	if (on && !playing && gain <= 0.0001f) { restart_song(); ogg_pos = 0; pcm_pos = 0; gpcm_pos = 0; }
	playing = on;
	gain_target = on ? 1.0f : 0.0f;
}

static float song_sample(void)
{
	if (ogg) {
		int i = (int)ogg_pos;
		float fr = (float)(ogg_pos - i);
		float a = ogg[i % ogg_len], b = ogg[(i + 1) % ogg_len];
		ogg_pos += (double)ogg_rate / rate;
		if (ogg_pos >= ogg_len) ogg_pos -= ogg_len;
		return (a + (b - a) * fr) * 0.8f;
	}
	/* the events due now */
	const double now = song_pos / rate;
	while (next_event < nevents && events[next_event].at <= now) {
		const Ev *e = &events[next_event++];
		float f = e->note ? mtof(e->note) : 0.0f;
		trigger(e->inst, f, e->gate, e->vel, false, 0);
	}
	song_pos += 1.0;
	if (song_pos >= song_len * rate) { song_pos = loop_at * rate; next_event = loop_event; }
	float dry = 0;
	for (int i = 0; i < MAX_VOICES; i++) {
		Voice *v = &voices[i];
		if (!v->live || v->sfx) continue;
		float s;
		if (!voice_sample(v, &s)) { v->live = false; continue; }
		dry += s;
	}
	/* a DC blocker (the lead's pulse wave is not centred) */
	static float dc_x, dc_y;
	float x = dry + 0.30f * reverb(dry);
	float y = x - dc_x + 0.9985f * dc_y;
	dc_x = x;
	dc_y = y;
	return y;
}

static float samples_out(void);

void music_mix(float *mono, int frames, float music_volume, float sfx_volume)
{
	const float step = 1.0f / (0.9f * rate);
	for (int i = 0; i < frames; i++) {
		float out = 0;
		float target = pending_song >= 0 ? 0.0f : gain_target;
		if (gain < target) { gain += step; if (gain > target) gain = target; }
		else if (gain > target) { gain -= step * 1.5f; if (gain < target) gain = target; }
		if (pending_song >= 0 && gain <= 0.0f) {
			/* the old piece has faded: the new one from its start */
			current_song = pending_song;
			pending_song = -1;
			if (current_song == 0) build_song();
			pcm_pos = gpcm_pos = 0;
			restart_song();
		}
		if (gain > 0.0f && current_song == 2 && gpcm) {
			/* the game's own title tune, as its board plays it */
			out += gpcm[gpcm_pos] * (0.85f / 32768.0f) * gain * gain * music_volume;
			if (++gpcm_pos >= gpcm_n) gpcm_pos = gpcm_loop;
		} else if (gain > 0.0f && current_song == 1 && pcm && !ogg) {
			/* the remix, as rendered */
			out += pcm[pcm_pos] * (0.85f / 32768.0f) * gain * gain * music_volume;
			if (++pcm_pos >= pcm_n) pcm_pos = pcm_loop;
		} else if (gain > 0.0f) {
			float s = song_sample();
			out += (s / (1.0f + fabsf(s))) * gain * gain * music_volume;
		}
		for (int k = 0; k < MAX_VOICES; k++) {
			Voice *v = &voices[k];
			if (!v->live || !v->sfx) continue;
			float s;
			if (!voice_sample(v, &s)) { v->live = false; continue; }
			out += s * sfx_volume;
		}
		out += samples_out() * sfx_volume;
		float y = mono[i] + out;
		mono[i] = y > 1.0f ? 1.0f : (y < -1.0f ? -1.0f : y);
	}
}

bool music_render_wav(const char *path, int seconds)
{
	FILE *f = fopen(path, "wb");
	if (!f) return false;
	uint32_t n = (uint32_t)(seconds * rate);
	uint32_t bytes = n * 2;
	uint8_t h[44] = { 'R', 'I', 'F', 'F' };
	uint32_t v32;
	uint16_t v16;
#define P32(o, x) (v32 = (x), memcpy(h + (o), &v32, 4))
#define P16(o, x) (v16 = (uint16_t)(x), memcpy(h + (o), &v16, 2))
	P32(4, 36 + bytes);
	memcpy(h + 8, "WAVEfmt ", 8);
	P32(16, 16); P16(20, 1); P16(22, 1); P32(24, (uint32_t)rate); P32(28, (uint32_t)rate * 2); P16(32, 2); P16(34, 16);
	memcpy(h + 36, "data", 4);
	P32(40, bytes);
	fwrite(h, 1, 44, f);
	music_set_playing(true);
	gain = 1.0f;
	float buf[1024];
	float peak = 0;
	for (uint32_t done = 0; done < n;) {
		int m = n - done > 1024 ? 1024 : (int)(n - done);
		memset(buf, 0, sizeof(buf));
		music_mix(buf, m, 1.0f, 1.0f);
		int16_t o[1024];
		for (int i = 0; i < m; i++) { o[i] = (int16_t)(buf[i] * 32767.0f); if (fabsf(buf[i]) > peak) peak = fabsf(buf[i]); }
		fwrite(o, 2, (size_t)m, f);
		done += (uint32_t)m;
	}
	fclose(f);
	printf("music: %d s to %s (peak %.2f, length %.1f s, loops from %.1f s)\n", seconds, path, peak, song_len, loop_at);
	return true;
}

/* ---- menu sounds ------------------------------------------------------------------------ */
static bool play_sample(int id, float pitch, float vol, int delay);
static float *smp[SAMPLE_IDS];
void sfx_move(void)
{
	if (use_game && smp[GAME_SFX_MOVE]) { play_sample(GAME_SFX_MOVE, 1.0f, 0.9f, 0); return; }
	trigger(I_BELL, mtof(91), 1, 0.9f, true, 0);
}
void sfx_select(void)
{
	if (use_game && smp[GAME_SFX_SELECT]) { play_sample(GAME_SFX_SELECT, 1.0f, 0.9f, 0); return; }
	trigger(I_MALLET, mtof(76), 1, 1.0f, true, 0);           /* (up a fifth: yes) */
	trigger(I_MALLET, mtof(83), 1, 1.0f, true, rate / 18);
}
/* the chickens' own voices (theme.c takes them out of the ROM set's samples),
 * at the output rate; without them, made-up ones */
static int smp_n[SAMPLE_IDS];
typedef struct { int id, delay; double pos, step; float vol; bool live; } SamplePlay;
#define SAMPLE_PLAYS 8
static SamplePlay splay[SAMPLE_PLAYS];

void music_set_sample(int id, const int16_t *src, int n, int src_rate)
{
	if (id < 0 || id >= SAMPLE_IDS || n <= 0 || src_rate <= 0) return;
	int m = (int)((double)n * rate / src_rate);
	float *b = (float *)malloc(sizeof(float) * (size_t)(m + 1));
	if (!b) return;
	for (int i = 0; i < m; i++) {
		double x = (double)i * src_rate / rate;
		int j = (int)x;
		float f = (float)(x - j);
		float a = src[j] / 32768.0f, c = j + 1 < n ? src[j + 1] / 32768.0f : 0.0f;
		b[i] = a + (c - a) * f;
	}
	for (int k = 0; k < SAMPLE_PLAYS; k++) if (splay[k].id == id) splay[k].live = false;
	free(smp[id]);
	smp[id] = b;
	smp_n[id] = m;
}

static bool play_sample(int id, float pitch, float vol, int delay)
{
	if (id < 0 || id >= SAMPLE_IDS || !smp[id]) return false;
	int best = 0;
	for (int k = 0; k < SAMPLE_PLAYS; k++) { if (!splay[k].live) { best = k; break; } if (splay[k].pos > splay[best].pos) best = k; }
	splay[best] = (SamplePlay){ id, delay, 0.0, pitch, vol, true };
	return true;
}

static float samples_out(void)
{
	float out = 0;
	for (int k = 0; k < SAMPLE_PLAYS; k++) {
		SamplePlay *p = &splay[k];
		if (!p->live) continue;
		if (p->delay > 0) { p->delay--; continue; }
		int j = (int)p->pos;
		if (j + 1 >= smp_n[p->id]) { p->live = false; continue; }
		float f = (float)(p->pos - j);
		out += (smp[p->id][j] + (smp[p->id][j + 1] - smp[p->id][j]) * f) * p->vol;
		p->pos += p->step;
	}
	return out;
}

void sfx_crow(void)
{
	if (play_sample(CHICK_CROW, 1.0f, 0.75f, 0)) return;
	trigger(I_CLUCK, 700.0f, 0.2f, 0.9f, true, 0);
	trigger(I_CLUCK, 820.0f, 0.2f, 0.9f, true, rate / 6);
	trigger(I_CLUCK, 980.0f, 0.2f, 0.9f, true, rate / 3);
	trigger(I_CLUCK, 900.0f, 0.2f, 1.0f, true, rate / 2);
}

void sfx_cluck(float pitch)
{
	/* as in the boss tune: a few clucks a sixteenth apart, and now and then a squawk after them */
	if (smp[CHICK_CLUCK]) {
		int n = pitch > 1.15f ? 4 : pitch > 1.0f ? 3 : 2, gap = (int)(rate * 0.115);
		for (int i = 0; i < n; i++) play_sample(CHICK_CLUCK, 0.97f + 0.03f * (float)(i % 3), 0.6f, i * gap);
		if (pitch > 1.2f) play_sample(CHICK_SQUAWK, 1.0f, 0.55f, n * gap);
		return;
	}
	trigger(I_CLUCK, 620.0f * pitch, 0.2f, 1.0f, true, 0);
	trigger(I_CLUCK, 760.0f * pitch, 0.2f, 0.8f, true, rate / 9);
	if (pitch > 1.1f) trigger(I_CLUCK, 540.0f * pitch, 0.2f, 0.9f, true, rate / 4);
}

void sfx_step(int step)
{
	static const int scale[7] = { 0, 2, 4, 5, 7, 9, 11 };
	if (step < 0) step = 0;
	if (step > 15) step = 15;
	trigger(I_BELL, mtof(79 + 12 * (step / 7) + scale[step % 7]), 1, 1.1f, true, 0);
}

/* an achievement earned: the bell climbing a major arpeggio, its top note held */
void sfx_achievement(void)
{
	static const int notes[5] = { 79, 84, 88, 91, 96 };
	for (int i = 0; i < 5; i++) trigger(I_BELL, mtof(notes[i]), i == 4 ? 2.0f : 1.0f, i == 4 ? 1.2f : 0.95f, true, i * rate / 14);
}

void sfx_back(void)
{
	if (use_game && smp[GAME_SFX_BACK]) { play_sample(GAME_SFX_BACK, 1.0f, 0.9f, 0); return; }
	trigger(I_MALLET, mtof(69), 1, 0.95f, true, 0);          /* (down a fourth: back) */
	trigger(I_MALLET, mtof(64), 1, 0.95f, true, rate / 18);
}
