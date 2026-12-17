/*
 * replay_bar.c - the controls while a replay plays. Any key, pad button or the mouse brings them up over the
 * bottom of the picture; with nothing pressed for a few seconds they go again (the first press only brings them
 * up). Restart, back ten seconds, rewind, play and pause, the next frame, fast forward, forward ten seconds, play
 * from here (the player takes the game over where it is: replay_take_over) and stop; above them a bar of the
 * whole game, where a click goes to that place.
 *
 * Going anywhere in it: the board is deterministic and the replay has the inputs of every frame, so as it plays
 * the board's state is kept every few seconds (a keyframe), and a jump loads the one before the place and plays on
 * from there unseen and unheard, a chunk each window frame (so a long way forward is a moment, shown as it goes).
 * Rewinding uses the rewind states (Settings) as a game does; when they run out, they are made again from the
 * keyframe before.
 */
#include "app.h"
#include "colors.h"
#include "ui/ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEY_EVERY 300    /* frames between keyframes: 5 seconds */
#define SHOW_MS 3000     /* the controls stay this long after the last press */
#define SEEK_CHUNK 400   /* frames played unseen each window frame while going somewhere */
#define JUMP 600         /* back and forward: 10 seconds */

enum { B_RESTART, B_BACK, B_REWIND, B_PLAY, B_STEP, B_FAST, B_FWD, B_TAKE, B_STOP, B_COUNT };
static const char *names[B_COUNT] = { "RESTART", "BACK 10 SECONDS", "REWIND", "PLAY / PAUSE", "NEXT FRAME",
	"FAST FORWARD", "FORWARD 10 SECONDS", "PLAY FROM HERE", "STOP THE REPLAY" };

static uint8_t **keys;           /* keys[i]: the state at frame i * KEY_EVERY, once it has been played */
static int nkeys;
static unsigned gen = ~0u;       /* the replay they are of */
static int sel = B_PLAY;
static Uint32 shown_until;
static bool rewinding, fast;     /* the controls' modes (Backspace and Tab, held, are the game's as ever) */
static int64_t seek_to = -1;     /* a jump under way: the frame it goes to */
static int64_t seek_from;        /* (for how far along it is) */

/* ---- the layout (in the menus' 1280 x 960) ---- */
#define PX 110
#define PW (UI_W - 2 * PX)
#define PY REPLAY_BAR_TOP
#define PH 184
#define TRACK_X (PX + 150)
#define TRACK_W (PW - 300)
#define TRACK_Y (PY + 34)
#define BW 96
#define BH 64
#define BGAP 8
#define BY (PY + 64)
static int button_x(int i) { return UI_W / 2 - (B_COUNT * BW + (B_COUNT - 1) * BGAP) / 2 + i * (BW + BGAP); }

static void show(void) { shown_until = SDL_GetTicks() + SHOW_MS; }
bool replay_bar_visible(void) { return replay_playing() && (seek_to >= 0 || !SDL_TICKS_PASSED(SDL_GetTicks(), shown_until)); }

static void keys_free(void)
{
	for (int i = 0; i < nkeys; i++) free(keys[i]);
	free(keys);
	keys = NULL;
	nkeys = 0;
}

/* a new replay: no keyframes yet, the controls as they start */
static void begin(App *a)
{
	keys_free();
	nkeys = (int)(replay_length() / KEY_EVERY) + 2;
	keys = (uint8_t **)calloc((size_t)nkeys, sizeof(uint8_t *));
	if (!keys) nkeys = 0;
	gen = replay_generation();
	rewinding = fast = false;
	seek_to = -1;
	sel = B_PLAY;
	show();   /* (up for a moment as it starts: there are controls) */
	(void)a;
}

static void keep_key(App *a)
{
	const uint64_t f = a->m->frame_number;
	if (f % KEY_EVERY) return;
	const uint64_t i = f / KEY_EVERY;
	if (i >= (uint64_t)nkeys || keys[i]) return;
	keys[i] = (uint8_t *)malloc(m92_state_size());
	if (keys[i]) m92_state_save(a->m, keys[i]);
}

void replay_bar_after_frame(App *a)
{
	if (!replay_playing()) return;
	if (gen != replay_generation()) begin(a);
	keep_key(a);
}

/* one frame of the replay, unseen and unheard (or seen: the last of a jump) */
static void run_quiet(App *a, bool draw)
{
	a->m->no_draw = !draw;
	replay_frame(a);
	app_game_frame(a);
	a->m->no_draw = false;
	if (a->snd) {
		float tmp[4096];
		while (m92_sound_take(a->snd, tmp, 4096) > 0) {}
	}
	keep_key(a);
}

/* the keyframe at or before a frame (there is always the first, kept as the replay starts) */
static int key_before(uint64_t f)
{
	int k = (int)(f / KEY_EVERY);
	if (k >= nkeys) k = nkeys - 1;
	while (k > 0 && !keys[k]) k--;
	return keys && nkeys && keys[k] ? k : -1;
}

static void go_to(App *a, int64_t target)
{
	const int64_t end = (int64_t)replay_length();
	if (target > end) target = end;
	if (target < 0) target = 0;
	const int64_t now = (int64_t)a->m->frame_number;
	const int k = key_before((uint64_t)target);
	if (k < 0) return;
	/* (forward, and no keyframe nearer than here: on from here) */
	if (!(target >= now && now >= (int64_t)k * KEY_EVERY)) {
		m92_state_load(a->m, keys[k]);
		colors_replay_back();
	}
	rewind_clear(a);
	seek_from = (int64_t)a->m->frame_number;
	seek_to = target;
	if (seek_to == seek_from) { seek_to = -1; run_quiet(a, true); }   /* (a picture of the place) */
}

/* the rewind states, made again from the keyframe before: when rewinding has used up those it had */
static bool refill(App *a)
{
	const uint64_t now = a->m->frame_number;
	if (now < 2) return false;
	/* (from a keyframe some way back: one just behind would give only states at the place it is now, and the
	 * rewinding would stand still) */
	const int k = key_before(now > 12 ? now - 12 : 0);
	if (k < 0) return false;
	m92_state_load(a->m, keys[k]);
	colors_replay_back();
	rewind_clear(a);
	while (a->m->frame_number < now - 1) {
		run_quiet(a, false);
		rewind_push(a);
	}
	return rewind_count() > 0;
}

/* (at its last frame, or past it: also when a jump has just come to it, before the replay itself has seen it) */
static bool at_end(const App *a) { return replay_ended() || a->m->frame_number >= replay_length(); }

static void stop_modes(void) { rewinding = fast = false; }

static void act(App *a, int b)
{
	const int64_t now = (int64_t)a->m->frame_number;
	switch (b) {
	case B_RESTART: stop_modes(); go_to(a, 0); a->paused = false; break;
	case B_BACK: stop_modes(); go_to(a, now - JUMP); break;
	case B_FWD: stop_modes(); go_to(a, now + JUMP); break;
	case B_REWIND: fast = false; rewinding = !rewinding; if (rewinding) a->paused = false; break;
	case B_FAST: rewinding = false; fast = !fast; if (fast) a->paused = false; break;
	case B_PLAY:
		if (rewinding || fast) { stop_modes(); a->paused = false; break; }
		if (at_end(a)) { go_to(a, 0); a->paused = false; break; }   /* (at the end: from the start again) */
		a->paused = !a->paused;
		break;
	case B_STEP: stop_modes(); a->paused = true; if (!at_end(a)) a->step_frame = true; break;
	case B_TAKE: stop_modes(); shown_until = SDL_GetTicks(); sfx_select(); replay_take_over(a); return;
	case B_STOP: stop_modes(); seek_to = -1; app_reset(a); return;
	}
	sfx_select();
}

static int track_frame(int x)
{
	int64_t f = (int64_t)(x - TRACK_X) * (int64_t)replay_length() / TRACK_W;
	return (int)(f < 0 ? 0 : f > (int64_t)replay_length() ? (int64_t)replay_length() : f);
}

static int hit_button(int x, int y)
{
	if (y < BY || y >= BY + BH) return -1;
	for (int i = 0; i < B_COUNT; i++) if (x >= button_x(i) && x < button_x(i) + BW) return i;
	return -1;
}

static bool on_track(int x, int y) { return y >= TRACK_Y - 16 && y < TRACK_Y + 26 && x >= TRACK_X - 8 && x < TRACK_X + TRACK_W + 8; }

bool replay_bar_event(App *a, const SDL_Event *e)
{
	if (!replay_playing() || a->mode != MODE_GAME || a->menu_open) return false;
	if (gen != replay_generation()) begin(a);
	const bool was = replay_bar_visible();
	switch (e->type) {
	case SDL_KEYDOWN: {
		const SDL_Keycode k = e->key.keysym.sym;
		/* (the function keys, Escape, Tab and Backspace, and Alt with anything, are what they always are) */
		if ((k >= SDLK_F1 && k <= SDLK_F12) || k == SDLK_ESCAPE || k == SDLK_TAB || k == SDLK_BACKSPACE || (e->key.keysym.mod & KMOD_ALT)) return false;
		show();
		if (!was) return true;
		if (k == SDLK_LEFT || k == SDLK_KP_4) { sel = (sel + B_COUNT - 1) % B_COUNT; sfx_move(); }
		else if (k == SDLK_RIGHT || k == SDLK_KP_6) { sel = (sel + 1) % B_COUNT; sfx_move(); }
		else if (!e->key.repeat && (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE)) act(a, sel);
		return true;
	}
	case SDL_CONTROLLERBUTTONDOWN: {
		const int b = e->cbutton.button;
		if (b == SDL_CONTROLLER_BUTTON_GUIDE || b == SDL_CONTROLLER_BUTTON_START || b == SDL_CONTROLLER_BUTTON_BACK) return false;
		show();
		if (!was) return true;
		if (b == SDL_CONTROLLER_BUTTON_DPAD_LEFT) { sel = (sel + B_COUNT - 1) % B_COUNT; sfx_move(); }
		else if (b == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) { sel = (sel + 1) % B_COUNT; sfx_move(); }
		else if (b == SDL_CONTROLLER_BUTTON_A) act(a, sel);
		else if (b == SDL_CONTROLLER_BUTTON_B) { shown_until = SDL_GetTicks(); sfx_back(); }   /* (away now) */
		return true;
	}
	case SDL_MOUSEMOTION: {
		show();
		const int i = hit_button(app_mouse_ui_x(e->motion.x), e->motion.y * UI_H / M92_SCREEN_H);
		if (i >= 0 && i != sel) { sel = i; sfx_move(); }
		return true;
	}
	case SDL_MOUSEBUTTONDOWN: {
		show();
		if (e->button.button != SDL_BUTTON_LEFT) return true;
		const int x = app_mouse_ui_x(e->button.x), y = e->button.y * UI_H / M92_SCREEN_H;
		const int i = hit_button(x, y);
		if (i >= 0) { sel = i; act(a, i); }
		else if (on_track(x, y)) { stop_modes(); go_to(a, track_frame(x)); sfx_select(); }
		return true;
	}
	default: return false;
	}
}

void replay_bar_tick(App *a)
{
	if (!replay_playing()) { rewinding = fast = false; seek_to = -1; return; }
	if (gen != replay_generation()) begin(a);
	if (a->m->frame_number == 0) keep_key(a);
	if (seek_to >= 0) {
		/* a jump under way: a chunk of it now, the last frame of it drawn */
		for (int n = 0; n < SEEK_CHUNK && (int64_t)a->m->frame_number < seek_to; n++)
			run_quiet(a, (int64_t)a->m->frame_number + 1 >= seek_to);
		if ((int64_t)a->m->frame_number >= seek_to) seek_to = -1;
		a->rewinding = a->fast_forward = false;
		return;
	}
	if (at_end(a)) { fast = false; a->paused = true; }
	if (rewinding) {
		if (a->m->frame_number == 0) { rewinding = false; a->paused = true; }
		else if (rewind_count() < 0) go_to(a, (int64_t)a->m->frame_number - 30);   /* (rewinding is off in Settings: in steps) */
		else if (rewind_count() > 0 || refill(a)) a->rewinding = true;
		else { rewinding = false; a->paused = true; }
		if (a->rewinding) colors_replay_back();
	}
	if (fast) a->fast_forward = true;
}

/* ---- drawing ---- */
static void clock_text(char *out, size_t n, uint64_t frames)
{
	const unsigned s = (unsigned)(frames / 60);
	snprintf(out, n, "%u:%02u", s / 60, s % 60);
}

static void icon(UiCanvas *c, int b, float cx, float cy, uint32_t col, bool playing_now, bool retro)
{
	const float s = 15.0f;
	switch (b) {
	case B_RESTART:
		ui_fill_rect(c, (int)(cx - s * 1.0f), (int)(cy - s), (int)(s * 0.3f), (int)(2 * s), col);
		ui_triangle(c, cx - s * 0.6f, cy, s, -1, col);
		break;
	case B_REWIND:
		ui_triangle(c, cx - s * 1.1f, cy, s, -1, col);
		ui_triangle(c, cx + s * 0.05f, cy, s, -1, col);
		break;
	case B_FAST:
		ui_triangle(c, cx + s * 1.1f, cy, s, 1, col);
		ui_triangle(c, cx - s * 0.05f, cy, s, 1, col);
		break;
	case B_PLAY:
		if (playing_now) {
			ui_fill_rect(c, (int)(cx - s * 0.75f), (int)(cy - s), (int)(s * 0.5f), (int)(2 * s), col);
			ui_fill_rect(c, (int)(cx + s * 0.25f), (int)(cy - s), (int)(s * 0.5f), (int)(2 * s), col);
		} else ui_triangle(c, cx + s * 0.7f, cy, s * 1.1f, 1, col);
		break;
	case B_STEP:
		ui_triangle(c, cx + s * 0.4f, cy, s, 1, col);
		ui_fill_rect(c, (int)(cx + s * 0.6f), (int)(cy - s), (int)(s * 0.3f), (int)(2 * s), col);
		break;
	case B_STOP:
		ui_fill_rect(c, (int)(cx - s * 0.8f), (int)(cy - s * 0.8f), (int)(s * 1.6f), (int)(s * 1.6f), col);
		break;
	case B_TAKE: {
		/* a pad: its body, the cross on the left and two buttons on the right, cut out of it */
		const uint32_t hole = retro ? UI_RGBA(8, 6, 32, 255) : UI_RGBA(24, 16, 38, 255);
		const int x0 = (int)(cx - s * 1.4f), y0 = (int)(cy - s * 0.75f), w = (int)(s * 2.8f), h = (int)(s * 1.5f);
		if (retro) ui_fill_rect(c, x0, y0, w, h, col);
		else ui_round_rect(c, x0, y0, w, h, (int)(s * 0.6f), col, col, 0, 0);
		ui_fill_rect(c, (int)(cx - s * 0.95f), (int)(cy - s * 0.12f), (int)(s * 0.8f), (int)(s * 0.26f), hole);
		ui_fill_rect(c, (int)(cx - s * 0.68f), (int)(cy - s * 0.4f), (int)(s * 0.26f), (int)(s * 0.8f), hole);
		ui_disc(c, cx + s * 0.5f, cy + s * 0.15f, s * 0.2f, hole);
		ui_disc(c, cx + s * 0.9f, cy - s * 0.2f, s * 0.2f, hole);
		break;
	}
	case B_BACK: case B_FWD: {
		const char *t = b == B_BACK ? "-10" : "+10";
		const float size = retro ? 20.0f : 26.0f;
		const int w = ui_text_width(FONT_ARCADE, size, t);
		ui_text(c, FONT_ARCADE, size, (int)cx - w / 2, (int)(cy - size * 0.56f), t, col);
		break;
	}
	}
}

void replay_bar_draw(App *a, UiCanvas *c, double t)
{
	if (!replay_bar_visible()) return;
	const bool retro = ui_retro();
	const uint64_t now = a->m->frame_number, len = replay_length() ? replay_length() : 1;
	/* the panel: the portrait frame (Retro), the glass card (Modern) */
	if (retro) ui_retro_frame(c, PX, PY, PW, PH, RETRO_GRID, UI_RGBA(8, 6, 32, 245), false);
	else ui_card(c, PX, PY, PW, PH);
	/* the whole game, and where it is in it */
	char t0[16], t1[16];
	clock_text(t0, sizeof(t0), now > len ? len : now);
	clock_text(t1, sizeof(t1), len);
	const float ts = retro ? 20.0f : 24.0f;
	const uint32_t text = retro ? UI_CREAM : UI_RGBA(250, 242, 222, 255);
	ui_text(c, FONT_ARCADE, ts, PX + 34, TRACK_Y + 5 - (int)(ts * 0.56f), t0, text);
	ui_text(c, FONT_ARCADE, ts, PX + PW - 34 - ui_text_width(FONT_ARCADE, ts, t1), TRACK_Y + 5 - (int)(ts * 0.56f), t1, text);
	const int filled = (int)((uint64_t)TRACK_W * (now > len ? len : now) / len);
	if (retro) {
		ui_fill_rect(c, TRACK_X, TRACK_Y, TRACK_W, 10, UI_RGBA(40, 30, 70, 255));
		ui_fill_rect(c, TRACK_X, TRACK_Y, filled, 10, UI_RGBA(110, 190, 240, 255));
		ui_fill_rect(c, TRACK_X + filled - 4, TRACK_Y - 6, 8, 22, UI_CREAM);
	} else {
		ui_round_rect(c, TRACK_X, TRACK_Y, TRACK_W, 10, 5, UI_RGBA(30, 22, 48, 230), UI_RGBA(30, 22, 48, 230), UI_RGBA(214, 170, 96, 120), 1);
		if (filled > 10) ui_round_rect(c, TRACK_X, TRACK_Y, filled, 10, 5, UI_RGBA(255, 190, 80, 255), UI_RGBA(220, 110, 30, 255), 0, 0);
		ui_glow(c, (float)(TRACK_X + filled), TRACK_Y + 5.0f, 18.0f, UI_RGBA(255, 170, 60, 120));
		ui_disc(c, (float)(TRACK_X + filled), TRACK_Y + 5.0f, 10.0f, UI_RGBA(255, 240, 200, 255));
	}
	if (seek_to >= 0 && seek_to != seek_from) {
		/* (where a jump is going) */
		const int gx = TRACK_X + (int)((uint64_t)TRACK_W * (uint64_t)seek_to / len);
		ui_fill_rect(c, gx - 1, TRACK_Y - 8, 3, 26, retro ? UI_GOLD : UI_RGBA(255, 214, 130, 255));
	}
	/* the buttons */
	const float pulse = 0.5f + 0.5f * sinf((float)t * 5.0f);
	const bool playing_now = !a->paused && !at_end(a);
	for (int i = 0; i < B_COUNT; i++) {
		const int x = button_x(i);
		const bool on = (i == B_REWIND && rewinding) || (i == B_FAST && fast);
		if (i == sel) {
			if (retro) ui_fill_rect(c, x, BY, BW, BH, UI_RGBA(88, 0, 0, 255));
			else {
				ui_glow_rect(c, x, BY, BW, BH, BH / 2, 12, UI_RGBA(255, 150, 50, (int)(40 + 30 * pulse)));
				ui_round_rect(c, x, BY, BW, BH, BH / 2, UI_RGBA(150, 52, 18, 225), UI_RGBA(92, 24, 10, 235), UI_RGBA(255, 214, 130, 230), 2);
			}
		}
		const uint32_t col = on ? UI_RGBA(120, 230, 255, 255) : i == sel ? (retro ? UI_GOLD : UI_RGBA(255, 236, 170, 255)) : text;
		icon(c, i, x + BW / 2.0f, BY + BH / 2.0f, col, playing_now, retro);
	}
	/* what the chosen one does, and what is happening */
	char state[64];
	if (seek_to >= 0 && seek_to != seek_from) {
		char to[16];
		clock_text(to, sizeof(to), (uint64_t)seek_to);
		const int64_t span = seek_to > seek_from ? seek_to - seek_from : 1;
		snprintf(state, sizeof(state), "GOING TO %s  %d%%", to, (int)(100 * ((int64_t)now - seek_from) / span));
	} else if (at_end(a)) snprintf(state, sizeof(state), "THE END");
	else if (rewinding) snprintf(state, sizeof(state), "REWINDING");
	else if (fast) snprintf(state, sizeof(state), "FAST FORWARD");
	else snprintf(state, sizeof(state), "%s", a->paused ? "PAUSED" : "PLAYING");
	const float ls = retro ? 20.0f : 22.0f;
	const int ly = BY + BH + 30 - (int)(ls * 0.56f);
	ui_text(c, FONT_ARCADE, ls, PX + 34, ly, names[sel], retro ? UI_GOLD : UI_RGBA(255, 214, 130, 255));
	ui_text(c, FONT_ARCADE, ls, PX + PW - 34 - ui_text_width(FONT_ARCADE, ls, state), ly, state, retro ? UI_RGBA(110, 190, 240, 255) : text);
}
