/*
 * ns_replace.c - replacement music, effects and samples for the native sound driver (see ns_replace.h).
 */
#include "ns_replace.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- WAV files --------------------------------------------------------------------------------- */
static uint32_t u32le(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t u16le(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static int wav_read(const char *path, NsWav *w)
{
	memset(w, 0, sizeof(*w));
	FILE *f = fopen(path, "rb");
	if (!f) return 0;
	fseek(f, 0, SEEK_END);
	const long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (size < 44 || size > 512L * 1024 * 1024) { fclose(f); return 0; }
	uint8_t *b = (uint8_t *)malloc((size_t)size);
	if (!b || fread(b, 1, (size_t)size, f) != (size_t)size) { free(b); fclose(f); return 0; }
	fclose(f);
	int ok = 0;
	if (memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) goto out;
	unsigned format = 0, channels = 0, bits = 0;
	const uint8_t *data = NULL;
	uint32_t data_len = 0;
	int64_t loop_start = 0, loop_end = 0;
	for (long at = 12; at + 8 <= size; ) {
		const uint32_t len = u32le(b + at + 4);
		const uint8_t *c = b + at + 8;
		if ((long)len > size - at - 8) break;
		if (!memcmp(b + at, "fmt ", 4) && len >= 16) {
			format = u16le(c);
			channels = u16le(c + 2);
			w->rate = u32le(c + 4);
			bits = u16le(c + 14);
			if (format == 0xfffe && len >= 26) format = u16le(c + 24);   /* WAVE_FORMAT_EXTENSIBLE: its sub-format */
		} else if (!memcmp(b + at, "data", 4)) {
			data = c;
			data_len = len;
		} else if (!memcmp(b + at, "smpl", 4) && len >= 36 + 24 && u32le(c + 28) > 0) {
			/* the first loop: its start and end (inclusive) in sample frames */
			loop_start = u32le(c + 36 + 8);
			loop_end = (int64_t)u32le(c + 36 + 12) + 1;
		}
		at += 8 + (long)len + (len & 1);
	}
	if (!data || !channels || !w->rate || !(format == 1 || format == 3)) goto out;
	if (format == 1 && bits != 8 && bits != 16 && bits != 24 && bits != 32) goto out;
	if (format == 3 && bits != 32) goto out;
	const unsigned bytes = bits / 8, frame = bytes * channels;
	w->len = data_len / frame;
	if (!w->len) goto out;
	w->pcm = (float *)malloc(sizeof(float) * w->len);
	if (!w->pcm) goto out;
	for (uint32_t i = 0; i < w->len; i++) {
		float sum = 0;
		for (unsigned ch = 0; ch < channels; ch++) {
			const uint8_t *p = data + (size_t)i * frame + ch * bytes;
			float v;
			if (format == 3) { uint32_t u = u32le(p); memcpy(&v, &u, 4); }
			else if (bits == 8) v = (float)((int)p[0] - 128) / 128.0f;
			else if (bits == 16) v = (float)(int16_t)u16le(p) / 32768.0f;
			else if (bits == 24) v = (float)((int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) >> 8) / 8388608.0f;
			else v = (float)((double)(int32_t)u32le(p) / 2147483648.0);
			sum += v;
		}
		w->pcm[i] = sum / (float)channels;
	}
	if (loop_end > loop_start && loop_end <= (int64_t)w->len) { w->loop_start = loop_start; w->loop_end = loop_end; }
	w->gain = 1.0f;
	ok = 1;
out:
	free(b);
	if (!ok) { free(w->pcm); memset(w, 0, sizeof(*w)); }
	return ok;
}

/* ---- the set ----------------------------------------------------------------------------------- */
/* sample k: where the driver's table puts it (its header's segment at 0048: the start of sample k is word k, its
 * end word k + 1) and its length (it plays until a 0 byte) */
static void sample_place(NsReplace *r, int k, const uint8_t *rom, const uint8_t *samples)
{
	const uint32_t table = (uint32_t)(rom[0x400 + 0x48] | rom[0x400 + 0x49] << 8) << 4;
	const uint32_t start = (uint32_t)(rom[(table + 2u * k) & 0x1ffff] | rom[(table + 2u * k + 1) & 0x1ffff] << 8) << 4;
	uint32_t len = 0;
	while (len < 0x80000 && samples[(start + len) & 0x7ffff]) len++;
	r->sample_start[k] = start;
	r->sample_len[k] = len ? len : 1;
}

static char *trim(char *s)
{
	while (*s == ' ' || *s == '\t') s++;
	char *e = s + strlen(s);
	while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
	return s;
}

/* one slot from a file: an earlier one there is replaced */
static int slot_load(NsWav *slot, const char *path)
{
	NsWav w;
	if (!wav_read(path, &w)) return 0;
	free(slot->pcm);
	*slot = w;
	return 1;
}

static void pack_ini(NsReplace *r, const char *dir, const uint8_t *rom, const uint8_t *samples)
{
	char path[1200], line[1024];
	snprintf(path, sizeof(path), "%spack.ini", dir);
	FILE *f = fopen(path, "r");
	if (!f) return;
	int lineno = 0;
	while (fgets(line, sizeof(line), f)) {
		lineno++;
		char *s = trim(line);
		if (!*s || *s == '#' || *s == ';') continue;
		char *eq = strchr(s, '=');
		if (!eq) { fprintf(stderr, "%s:%d: no '='\n", path, lineno); continue; }
		*eq = 0;
		char *key = trim(s), *val = trim(eq + 1);
		if (!strcmp(key, "name")) { snprintf(r->name, sizeof(r->name), "%s", val); continue; }
		if (!strcmp(key, "volume")) { r->pack_gain = (float)atof(val) / 100.0f; continue; }
		char kind[16];
		unsigned num;
		if (sscanf(key, "%15s %x", kind, &num) != 2) { fprintf(stderr, "%s:%d: '%s' is not 'tune XX', 'sfx XX' or 'sample XX'\n", path, lineno, key); continue; }
		NsWav *slot = NULL;
		if (!strcmp(kind, "tune") && num >= 1 && num < 0x20) slot = &r->tune[num];
		else if (!strcmp(kind, "sfx") && num >= 0x20 && num < 0x100) slot = &r->effect[num];
		else if (!strcmp(kind, "sample") && num < 0x80) slot = &r->sample[num];
		if (!slot) { fprintf(stderr, "%s:%d: no %s %02x (tunes 01-1F, sfx 20-FF, samples 00-7F)\n", path, lineno, kind, num); continue; }
		/* the file, then its options after commas */
		char *opt = strchr(val, ',');
		if (opt) *opt++ = 0;
		char file[1200];
		snprintf(file, sizeof(file), "%s%s", dir, trim(val));
		const int had = slot->pcm != NULL;
		if (!slot_load(slot, file)) { fprintf(stderr, "%s:%d: cannot read %s as a WAV file\n", path, lineno, file); continue; }
		if (!had) r->count++;
		if (slot >= r->sample && slot < r->sample + 0x80) sample_place(r, (int)(slot - r->sample), rom, samples);
		while (opt) {
			char *next = strchr(opt, ',');
			if (next) *next++ = 0;
			long long a, b;
			double v;
			opt = trim(opt);
			if (sscanf(opt, "loop %lld %lld", &a, &b) == 2) {
				if (a >= 0 && b > a && b <= (long long)slot->len) { slot->loop_start = a; slot->loop_end = b; }
				else fprintf(stderr, "%s:%d: loop %lld %lld is outside the file's %u frames\n", path, lineno, a, b, slot->len);
			} else if (sscanf(opt, "volume %lf", &v) == 1) slot->gain = (float)(v / 100.0);
			else if (*opt) fprintf(stderr, "%s:%d: '%s' is not 'loop START END' or 'volume N'\n", path, lineno, opt);
			opt = next;
		}
	}
	fclose(f);
}

NsReplace *ns_replace_load(const char *dir, const uint8_t *rom, const uint8_t *samples)
{
	NsReplace *r = (NsReplace *)calloc(1, sizeof(NsReplace));
	if (!r) return NULL;
	r->gain = 0.4f;
	r->pack_gain = 1.0f;
	char path[1200];
	/* the files named for what they replace, then pack.ini's (which win) */
	for (int k = 1; k < 0x20; k++) {
		snprintf(path, sizeof(path), "%stune_%02x.wav", dir, k);
		r->count += wav_read(path, &r->tune[k]);
	}
	for (int k = 0x20; k < 0x100; k++) {
		snprintf(path, sizeof(path), "%ssfx_%02x.wav", dir, k);
		r->count += wav_read(path, &r->effect[k]);
	}
	for (int k = 0; k < 0x80; k++) {
		snprintf(path, sizeof(path), "%ssample_%02x.wav", dir, k);
		if (!wav_read(path, &r->sample[k])) continue;
		r->count++;
		sample_place(r, k, rom, samples);
	}
	pack_ini(r, dir, rom, samples);
	if (!r->count) { ns_replace_free(r); return NULL; }
	return r;
}

void ns_replace_pack_name(const char *dir, const char *fallback, char *out, size_t n)
{
	snprintf(out, n, "%s", fallback);
	char path[1200], line[1024];
	snprintf(path, sizeof(path), "%spack.ini", dir);
	FILE *f = fopen(path, "r");
	if (!f) return;
	while (fgets(line, sizeof(line), f)) {
		char *s = trim(line), *eq = strchr(s, '=');
		if (!eq) continue;
		*eq = 0;
		if (!strcmp(trim(s), "name") && *trim(eq + 1)) { snprintf(out, n, "%s", trim(eq + 1)); break; }
	}
	fclose(f);
}

void ns_replace_free(NsReplace *r)
{
	if (!r) return;
	for (int k = 0; k < 32; k++) free(r->tune[k].pcm);
	for (int k = 0; k < 256; k++) free(r->effect[k].pcm);
	for (int k = 0; k < 128; k++) free(r->sample[k].pcm);
	free(r);
}

/* ---- playing ----------------------------------------------------------------------------------- */
int ns_replace_effect(NsReplace *r, uint8_t command, uint64_t frame)
{
	if (!r || command < 0x20 || !r->effect[command].pcm) return 0;
	if (r->fx_frame[command] == frame + 1) return 1;   /* (this frame again, after a rollback) */
	r->fx_frame[command] = frame + 1;
	/* the same effect again starts it over; otherwise a free voice, or the one furthest through */
	int pick = -1;
	for (int i = 0; i < NS_FX_VOICES && pick < 0; i++)
		if (r->fx[i].w && r->fx[i].id == command) pick = i;
	for (int i = 0; i < NS_FX_VOICES && pick < 0; i++)
		if (!r->fx[i].w) pick = i;
	if (pick < 0) {
		pick = 0;
		for (int i = 1; i < NS_FX_VOICES; i++)
			if (r->fx[i].pos / r->fx[i].w->len > r->fx[pick].pos / r->fx[pick].w->len) pick = i;
	}
	r->fx[pick] = (NsVoice){ &r->effect[command], 0.0, 0.0, command };
	return 1;
}

int ns_replace_music(NsReplace *r, uint8_t tune)
{
	if (!r) return 0;
	if (tune >= 0x20 || !r->tune[tune].pcm) tune = 0;
	if (tune != r->music_tune) {
		r->music_tune = tune;
		r->music = (NsVoice){ tune ? &r->tune[tune] : NULL, 0.0, 0.0, tune };
	}
	return tune != 0;
}

static float voice_next(NsVoice *v, uint32_t rate)
{
	const NsWav *w = v->w;
	if (!w) return 0;
	const uint32_t i = (uint32_t)v->pos;
	const float fr = (float)(v->pos - i);
	const float a = w->pcm[i];
	uint32_t j = i + 1;
	if (w->loop_end && j >= (uint32_t)w->loop_end) j = (uint32_t)w->loop_start;
	const float b = j < w->len ? w->pcm[j] : 0.0f;
	v->pos += (double)w->rate / (double)rate;
	if (w->loop_end && v->pos >= (double)w->loop_end) v->pos -= (double)(w->loop_end - w->loop_start);
	else if (v->pos >= (double)w->len) v->w = NULL;
	return (a + (b - a) * fr) * w->gain;
}

float ns_replace_mix(NsReplace *r, uint32_t rate)
{
	float v = voice_next(&r->music, rate);
	for (int i = 0; i < NS_FX_VOICES; i++) v += voice_next(&r->fx[i], rate);
	return v * r->gain * r->pack_gain;
}

const NsWav *ns_replace_sample(const NsReplace *r, uint32_t start, uint32_t *orig_len)
{
	if (!r) return NULL;
	for (int k = 0; k < 0x80; k++)
		if (r->sample[k].pcm && r->sample_start[k] == start) { *orig_len = r->sample_len[k]; return &r->sample[k]; }
	return NULL;
}

void ns_replace_stop(NsReplace *r)
{
	if (!r) return;
	memset(&r->music, 0, sizeof(r->music));
	memset(r->fx, 0, sizeof(r->fx));
	r->music_tune = 0;
}
