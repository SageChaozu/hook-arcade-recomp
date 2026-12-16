/*
 * game_sounds.c - Menu Style Retro's sound: the game's own title tune, the cursor sound
 * of its character select, and two of its short sounds for choosing and going back, as the ROM set's sound board
 * plays them. The board is reset, its main CPU held, and given what the game
 * gives it (the commands at power-on, then the tune or the sound); what it
 * plays is taken down. The tune goes round by itself on the board: where it
 * starts again is found by where its sound repeats, and from there it loops.
 * All of it is kept in game_sound_cache.bin beside the program for the next
 * start. Nothing of the game's music or sound is in this program.
 */
#include "app.h"
#include "theme.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define GS_TUNE 0x02          /* the title tune */
#define GS_TUNE_SECONDS 170   /* long enough to hear it go round once after its first 40 s, and more */
#define GS_SFX_SECONDS 2
#define GS_CMD_FRAME 45       /* (theme_jukebox_frame: the power-on commands at 3 and 4, the tune at 45) */
/* the select screen's cursor; then, among the game's short sounds that are notes (not noise or voices), one whose pitch
 * rises for choosing and one whose pitch falls for going back (picked by measuring all of 0x22-0xff: length, pitch at
 * its start and end, how much like noise) */
#define GS_SFX 3
static const uint8_t sfx_cmd[GS_SFX] = { 0x73, 0x6e, 0x5d };
#define GS_MAGIC 0x33534748u   /* "HGS3" */

enum { GS_IDLE, GS_TUNE_JOB, GS_SFX_JOB, GS_DONE, GS_FAILED };
static int state = GS_IDLE, job_frame, job_frames, sfx_i;
static uint32_t made_for;
static int16_t *buf;
static int buf_n, buf_cap;
static int16_t *tune;
static int tune_n, tune_loop;
static int16_t *sfx[GS_SFX];
static int sfx_n[GS_SFX];

static void take(App *a)
{
	float tmp[4096];
	size_t n;
	while ((n = m92_sound_take(a->snd, tmp, 4096)) > 0) {
		if (job_frame <= GS_CMD_FRAME) continue;   /* (from the command on) */
		if (buf_n + (int)n > buf_cap) {
			int cap = buf_cap ? buf_cap * 2 : 1 << 20;
			while (cap < buf_n + (int)n) cap *= 2;
			int16_t *b = (int16_t *)realloc(buf, sizeof(int16_t) * (size_t)cap);
			if (!b) return;
			buf = b;
			buf_cap = cap;
		}
		for (size_t i = 0; i < n; i++) {
			float v = tmp[i] * 32767.0f;
			buf[buf_n++] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
		}
	}
}

static void job_begin(App *a, int seconds)
{
	m92_reset(a->m);
	a->m->main_held = true;
	static float sink[4096];
	while (m92_sound_take(a->snd, sink, 4096) > 0) {}
	job_frame = 0;
	job_frames = GS_CMD_FRAME + seconds * 60;
	buf_n = 0;
}

/* how loud, block by block (the mean of the samples' sizes) */
static float *loudness(const int16_t *p, int n, int blk, int *ne)
{
	*ne = n / blk;
	float *env = (float *)malloc(sizeof(float) * (size_t)(*ne > 0 ? *ne : 1));
	if (!env) return NULL;
	for (int i = 0; i < *ne; i++) {
		double s = 0;
		for (int k = 0; k < blk; k++) s += abs(p[i * blk + k]);
		env[i] = (float)(s / blk);
	}
	return env;
}

/* where the tune starts again: ten seconds from 40 s on (past its opening) found again later, by its loudness a hundredth of a second at a
 * time, then a thousandth. (Not to the sample: the chips' waves are not where they were a round before, though the
 * notes are.) Returns the length of a round in samples, or 0 */
static int find_round(const int16_t *p, int n, int rate)
{
	int ne;
	const int blk = rate / 100, ref = 4000, win = 1000;
	float *env = loudness(p, n, blk, &ne);
	if (!env) return 0;
	int best = 0;
	double best_err = 1e30, energy = 1;
	if (ne >= ref + win + 1600) {
		for (int k = 0; k < win; k++) energy += env[ref + k];
		for (int lag = 1500; ref + lag + win <= ne; lag++) {   /* (a round of at least 15 s) */
			double e = 0;
			for (int k = 0; k < win && e < best_err; k++) e += fabs(env[ref + k] - env[ref + lag + k]);
			if (e < best_err) { best_err = e; best = lag; }
		}
	}
	free(env);
	if (!best || best_err / energy > 0.3) return 0;
	/* (the finer blocks counted from the same samples: positions in the coarse ones are blk / fb of them) */
	const int fb = rate / 1000, fref = (int)((long long)ref * blk / fb), fwin = (int)((long long)win * blk / fb);
	const int centre = (int)((long long)best * blk / fb), reach = 2 * blk / fb + 1;
	float *fine = loudness(p, n, fb, &ne);
	if (!fine) return best * blk;
	int round = centre;
	double fe = 1e30;
	for (int lag = centre - reach; lag <= centre + reach; lag++) {
		if (fref + lag + fwin > ne) break;
		double e = 0;
		for (int k = 0; k < fwin && e < fe; k++) e += fabs(fine[fref + k] - fine[fref + lag + k]);
		if (e < fe) { fe = e; round = lag; }
	}
	free(fine);
	return round * fb;
}

/* ---- the cache ------------------------------------------------------------------------------------ */
static void cache_path(App *a, char *out, size_t n) { snprintf(out, n, "%sgame_sound_cache.bin", a->base_dir); }

static void cache_save(App *a)
{
	char p[1100];
	cache_path(a, p, sizeof(p));
	FILE *f = fopen(p, "wb");
	if (!f) return;
	const uint32_t hdr[4] = { GS_MAGIC, a->roms.info.id, (uint32_t)tune_n, (uint32_t)tune_loop };
	fwrite(hdr, sizeof(hdr), 1, f);
	fwrite(tune, sizeof(int16_t), (size_t)tune_n, f);
	for (int k = 0; k < GS_SFX; k++) {
		const uint32_t n = (uint32_t)sfx_n[k];
		fwrite(&n, sizeof(n), 1, f);
		fwrite(sfx[k], sizeof(int16_t), n, f);
	}
	fclose(f);
}

static bool cache_load(App *a)
{
	char p[1100];
	cache_path(a, p, sizeof(p));
	FILE *f = fopen(p, "rb");
	if (!f) return false;
	uint32_t hdr[4];
	bool ok = fread(hdr, sizeof(hdr), 1, f) == 1 && hdr[0] == GS_MAGIC && hdr[1] == a->roms.info.id && hdr[2] > 0 &&
		hdr[2] < 60u * 60 * M92_AUDIO_RATE && hdr[3] < hdr[2];
	if (ok) {
		tune = (int16_t *)malloc(sizeof(int16_t) * hdr[2]);
		ok = tune && fread(tune, sizeof(int16_t), hdr[2], f) == hdr[2];
		tune_n = (int)hdr[2];
		tune_loop = (int)hdr[3];
	}
	for (int k = 0; ok && k < GS_SFX; k++) {
		uint32_t n;
		ok = fread(&n, sizeof(n), 1, f) == 1 && n > 0 && n < 10u * M92_AUDIO_RATE;
		if (ok) {
			sfx[k] = (int16_t *)malloc(sizeof(int16_t) * n);
			ok = sfx[k] && fread(sfx[k], sizeof(int16_t), n, f) == n;
			sfx_n[k] = (int)n;
		}
	}
	fclose(f);
	return ok;
}

static void release(void)
{
	free(tune); tune = NULL; tune_n = tune_loop = 0;
	for (int k = 0; k < GS_SFX; k++) { free(sfx[k]); sfx[k] = NULL; sfx_n[k] = 0; }
}

static void hand_over(void)
{
	music_set_game(tune, tune_n, tune_loop, M92_AUDIO_RATE);
	music_set_sample(GAME_SFX_MOVE, sfx[0], sfx_n[0], M92_AUDIO_RATE);
	music_set_sample(GAME_SFX_SELECT, sfx[1], sfx_n[1], M92_AUDIO_RATE);
	music_set_sample(GAME_SFX_BACK, sfx[2], sfx_n[2], M92_AUDIO_RATE);
}

/* ---- a little at a time ----------------------------------------------------------------------------- */
bool game_sounds_done(const App *a) { return !a->have_rom || ((state == GS_DONE || state == GS_FAILED) && made_for == a->roms.info.id); }
bool game_sounds_busy(void) { return state == GS_TUNE_JOB || state == GS_SFX_JOB; }

float game_sounds_progress(const App *a)
{
	if (game_sounds_done(a)) return 1.0f;
	if (state == GS_TUNE_JOB) return 0.9f * job_frame / (float)job_frames;
	if (state == GS_SFX_JOB) return 0.9f + 0.1f * (sfx_i + job_frame / (float)job_frames) / (float)GS_SFX;
	return 0.0f;
}

void game_sounds_abort(App *a)
{
	if (!game_sounds_busy()) return;
	state = GS_IDLE;
	if (a->m) { a->m->main_held = false; m92_reset(a->m); }
}

bool game_sounds_step(App *a, double seconds)
{
	if (!a->have_rom || !a->m) return false;
	if (made_for != a->roms.info.id && !game_sounds_busy()) { state = GS_IDLE; release(); }
	if (state == GS_DONE || state == GS_FAILED) return false;
	if (state == GS_IDLE) {
		made_for = a->roms.info.id;
		if (cache_load(a)) { hand_over(); state = GS_DONE; return false; }
		release();
		job_begin(a, GS_TUNE_SECONDS);
		state = GS_TUNE_JOB;
	}
	const Uint64 t0 = SDL_GetPerformanceCounter(), budget = (Uint64)(seconds * (double)SDL_GetPerformanceFrequency());
	while (job_frame < job_frames && SDL_GetPerformanceCounter() - t0 < budget) {
		theme_jukebox_frame(a->m, job_frame, state == GS_TUNE_JOB ? GS_TUNE : -1);
		if (state == GS_SFX_JOB && job_frame == GS_CMD_FRAME) m92_sound_command(a->m, sfx_cmd[sfx_i]);
		a->m->no_draw = true;   /* (only the sound is wanted) */
		m92_run_frame(a->m);
		a->m->no_draw = false;
		job_frame++;
		take(a);
	}
	if (job_frame < job_frames) return true;
	if (state == GS_TUNE_JOB) {
		const int round = find_round(buf, buf_n, M92_AUDIO_RATE);
		/* from the start to a round after 40 s, going back to 40 s (or the whole of it, if no round was found) */
		const int from = round ? 40 * M92_AUDIO_RATE : 0, n = round ? from + round : buf_n;
		tune = (int16_t *)malloc(sizeof(int16_t) * (size_t)n);
		if (!tune || n <= 0) { state = GS_FAILED; game_sounds_abort(a); return false; }
		memcpy(tune, buf, sizeof(int16_t) * (size_t)n);
		if (round) {
			/* the seam: the round's last moment faded into what comes just before 40 s (where it goes back to) */
			const int fade = M92_AUDIO_RATE / 16;
			for (int i = 0; i < fade; i++) {
				const float t = (float)i / fade;
				tune[n - fade + i] = (int16_t)(tune[n - fade + i] * (1.0f - t) + buf[from - fade + i] * t);
			}
		}
		tune_n = n;
		tune_loop = from;
		sfx_i = 0;
		job_begin(a, GS_SFX_SECONDS);
		state = GS_SFX_JOB;
		return true;
	}
	/* a sound: up to where it has died away */
	int end = buf_n;
	while (end > 0 && abs(buf[end - 1]) < 40) end--;
	sfx_n[sfx_i] = end > 0 ? end : 1;
	sfx[sfx_i] = (int16_t *)malloc(sizeof(int16_t) * (size_t)sfx_n[sfx_i]);
	if (sfx[sfx_i]) memcpy(sfx[sfx_i], buf, sizeof(int16_t) * (size_t)sfx_n[sfx_i]);
	if (++sfx_i < GS_SFX) { job_begin(a, GS_SFX_SECONDS); return true; }
	a->m->main_held = false;
	m92_reset(a->m);
	free(buf); buf = NULL; buf_n = buf_cap = 0;
	if (!sfx[0] || !sfx[1] || !sfx[2]) { state = GS_FAILED; return false; }
	cache_save(a);
	hand_over();
	state = GS_DONE;
	return false;
}
