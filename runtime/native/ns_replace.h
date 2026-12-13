/*
 * ns_replace.h - replacement music, effects and samples for the native sound driver: a music pack.
 *
 * A pack is a folder (packs/NAME beside the program). Its files stand in for what the game asks for, by name:
 *   tune_XX.wav     the tune of sound command XX (01-1F); the original's notes are not started while it plays.
 *                   A 'smpl' loop in the file loops it (as the tunes loop); without one it plays once
 *   sfx_XX.wav      the effect of sound command XX (20-FF), played in its place
 *   sample_XX.wav   the GA20's sample XX (00-7F, as the driver numbers them: drums, voices): played wherever the
 *                   original is, stretched to its length at the pitch and volume the game gives it
 * or by a pack.ini in the folder, which maps files of any name and may give loops and loudness:
 *   name = Remastered Soundtrack      (shown in the menu; the folder's name without it)
 *   volume = 80                       (percent, the whole pack; 100 without it)
 *   tune 02 = Neverland.wav, loop 88200 4410000, volume 90
 *   sfx 2a = punch.wav
 *   sample 07 = snare.wav
 * (numbers in hex; loop START END in sample frames, END exclusive, over any 'smpl' loop in the file). What the
 * pack has no file for plays as the original.
 * WAV: 8, 16, 24 or 32-bit PCM or 32-bit float, mono or stereo (mixed to mono), any sample rate.
 * Nothing here is part of the board's state: a replacement changes what is heard, never the game.
 */
#ifndef HOOK_NS_REPLACE_H
#define HOOK_NS_REPLACE_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NsWav {
	float *pcm;                 /* mono, -1..1 */
	uint32_t len, rate;
	int64_t loop_start, loop_end;   /* sample frames, end exclusive; loop_end 0: no loop */
	float gain;                 /* its own loudness (pack.ini's volume) */
} NsWav;

typedef struct NsVoice {
	const NsWav *w;
	double pos, step;
	uint8_t id;
} NsVoice;

#define NS_FX_VOICES 8

typedef struct NsReplace {
	NsWav tune[32], effect[256], sample[128];
	uint32_t sample_start[128], sample_len[128];   /* where each GA20 sample is, and its length (to the 0 that ends it) */
	NsVoice music, fx[NS_FX_VOICES];
	uint8_t music_tune;         /* the tune command being stood in for (0 none) */
	uint64_t fx_frame[256];     /* the frame each effect was last started on (+1): a frame played again after a
	                             * rollback starts it only once */
	float gain;                 /* music and effects: the player's volume setting (the caller's) */
	float pack_gain;            /* the pack's own volume */
	int count;
	char name[64];
} NsReplace;

/* the pack in `dir` (with a '/' at its end); NULL when it has no files. `rom` and `samples`: the sound program
 * (for its sample table) and the GA20's sample ROM. pack.ini's lines that cannot be used are told to stderr */
NsReplace *ns_replace_load(const char *dir, const uint8_t *rom, const uint8_t *samples);
void ns_replace_free(NsReplace *r);
/* a sound command: 1 if its effect is replaced (and started), so the driver is not to see it */
int ns_replace_effect(NsReplace *r, uint8_t command, uint64_t frame);
/* each tick, with the tune playing (its command, 0 none): 1 while it is replaced (the original's notes kept quiet) */
int ns_replace_music(NsReplace *r, uint8_t tune);
/* the next output sample of the music and effects, at `rate` */
float ns_replace_mix(NsReplace *r, uint32_t rate);
/* the replacement for a GA20 sample starting at `start` (a byte address in the sample ROM), and the original's
 * length; NULL when it has none */
const NsWav *ns_replace_sample(const NsReplace *r, uint32_t start, uint32_t *orig_len);
/* the pack's name in `dir` (pack.ini's, or the folder's `fallback`) into out */
void ns_replace_pack_name(const char *dir, const char *fallback, char *out, size_t n);
/* everything stopped (the board's driver takes over) */
void ns_replace_stop(NsReplace *r);

#ifdef __cplusplus
}
#endif
#endif
