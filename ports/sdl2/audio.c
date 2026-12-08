/*
 * audio.c - the board's mono stream (55,930 Hz, the YM2151's rate) to the
 * sound device, through a linear resampler whose ratio is nudged by up to
 * 0.5% to keep the device's queue at the target latency (the board runs at
 * 60.01 Hz, the display at whatever it is).
 */
#include "app.h"
#include "ui.h"
#include <math.h>
#include <stdio.h>

static double src_pos;        /* fractional read position */
static float last_sample;
static float in_buf[8192];
static float out_buf[16384];

bool audio_open(App *a)
{
	SDL_AudioSpec want, have;
	SDL_zero(want);
	want.freq = 48000;
	want.format = AUDIO_F32SYS;
	want.channels = 1;
	want.samples = 512;
	a->audio = SDL_OpenAudioDevice(NULL, 0, &want, &have, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
	if (!a->audio) {
		app_message(a, "NO AUDIO DEVICE");
		return false;
	}
	a->audio_rate = have.freq;
	music_init(a->base_dir, a->audio_rate);
	SDL_PauseAudioDevice(a->audio, 0);
	return true;
}

void audio_close(App *a)
{
	if (a->audio) SDL_CloseAudioDevice(a->audio);
	a->audio = 0;
}

int audio_queued_ms(App *a)
{
	if (!a->audio) return 0;
	return (int)(SDL_GetQueuedAudioSize(a->audio) / sizeof(float) * 1000 / (unsigned)a->audio_rate);
}

void audio_push(App *a)
{
	size_t n = m92_sound_take(a->snd, in_buf, sizeof(in_buf) / sizeof(in_buf[0]));
	if (!a->audio || !n) return;
	/* rate control */
	int q = audio_queued_ms(a);
	double err = (double)(q - a->cfg.audio_latency_ms) / (double)a->cfg.audio_latency_ms;
	if (err > 1) err = 1;
	if (err < -1) err = -1;
	double ratio = (double)M92_AUDIO_RATE / (double)a->audio_rate * (1.0 + 0.005 * err);
	if (q > a->cfg.audio_latency_ms * 4) {
		SDL_ClearQueuedAudio(a->audio);   /* way behind (a pause): start again */
	}
	const float vol = a->cfg.volume / 100.0f;
	size_t o = 0;
	while (o < sizeof(out_buf) / sizeof(out_buf[0])) {
		size_t i = (size_t)src_pos;
		if (i >= n) break;
		double fr = src_pos - (double)i;
		float s0 = i ? in_buf[i - 1] : last_sample;
		float s1 = in_buf[i];
		float v = (float)(s0 + (s1 - s0) * fr) * vol;
		if (v > 1.0f) v = 1.0f;
		if (v < -1.0f) v = -1.0f;
		out_buf[o++] = v;
		src_pos += ratio;
	}
	src_pos -= (double)n;
	if (src_pos < 0) src_pos = 0;
	last_sample = in_buf[n - 1];
	music_mix(out_buf, (int)o, a->cfg.music_volume / 100.0f * vol, vol);   /* menu sounds over the game (and the music fading out) */
	SDL_QueueAudio(a->audio, out_buf, (Uint32)(o * sizeof(float)));
}

/* a frame without the game's sound (the launcher, a paused game): keep the
 * device's queue at the target with the menus' music and sounds */
void audio_push_idle(App *a)
{
	if (!a->audio) return;
	int q = audio_queued_ms(a);
	if (SDL_getenv("HOOK_DEBUG_AUDIO")) {
		/* (the menus' music running dry: a gap or a crackle is heard) */
		static Uint32 last;
		const Uint32 now = SDL_GetTicks();
		if (q < 8) fprintf(stderr, "AUDIO: queue %d ms, %u ms since the last top-up%c", q, last ? now - last : 0, 10);
		last = now;
	}
	/* Topped up once a drawn frame: with no more than a frame or so in hand, any slow frame (a busy machine, a covered
	 * window, the window dragged, the title screen's pictures being made on the first run) ran the music dry and it was
	 * heard to stutter. On the menus nothing has to be in time with a picture, so a deeper reserve is kept: filled to the
	 * latency setting and 60 ms more, by as much as it takes (the buffer holds about a third of a second). */
	const int target_ms = a->cfg.audio_latency_ms + 60;
	int want = (target_ms - q) * a->audio_rate / 1000;
	const int most = (int)(sizeof(out_buf) / sizeof(out_buf[0]));
	if (want > most) want = most;
	if (want <= 0) return;
	memset(out_buf, 0, sizeof(float) * (size_t)want);
	const float vol = a->cfg.volume / 100.0f;
	music_mix(out_buf, want, a->cfg.music_volume / 100.0f * vol, vol);
	SDL_QueueAudio(a->audio, out_buf, (Uint32)(want * sizeof(float)));
}
