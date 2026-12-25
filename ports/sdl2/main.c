/*
 * main.c - Hook (Irem, 1992) recompiled: the SDL2 frontend.
 *
 *   hook [--rom PATH] [--interp] [--headless --frames N [--dump FILE.ppm]]
 *   hook --music-wav FILE.wav [SECONDS]   (the menus' original theme, to listen to)
 *   hook --jukebox-wav FILE.wav [SECONDS] [TUNE]   (a tune of the ROM set's sound board; 0b: stage 1 boss)
 *   hook --title-wav FILE.wav   (the title screen's theme, played by the game's sound chips)
 *
 * The board (runtime/m92) runs the recompiled main and sound programs; this
 * file owns the window, the frame pacing and the hotkeys.
 */
#include "app.h"
#include "../../runtime/native/ns_replace.h"
#include "native/nv_video.h"
#include "colors.h"
#include "game.h"
#include "plus_random.h"
#include "ui.h"
#include "theme.h"
#include "art.h"
#include "cpu/v33.h"
#include "cpu/v35.h"
#include "hook_sound_decrypt.h"
#include "foe_bar.h"
#include "native/ng_wide.h"
#include "ra.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>

#ifdef _WIN32
#include <direct.h>
#define make_dir(d) _mkdir(d)
#else
#include <sys/stat.h>
#define make_dir(d) mkdir(d, 0755)
#endif
static void plus_marks(const App *a, uint32_t *fb, int ox, int oy, int step, int cx, int cy, bool at_hud, bool wide_after);   /* (below) */
static int overlay_flags(const App *a, int show);
static void mark_middle(const App *a, const uint32_t *shown);
static void debug_shown(App *a, uint32_t *shown, int show);   /* (below) */

static App app;
static unsigned long loop_count;   /* display frames since the start (debug hooks) */

/* HOOK_DEBUG_KEYS="frame:key,frame:key": press keys at those display frames
 * (with HOOK_DEBUG_SHOT, a way to look at the screens without a person) */
/* "v1back", "v2a", "v1lefttrigger": held for 8 frames on virtual pad 1 or 2 (HOOK_DEBUG_VPADS=N attaches N),
 * pads the game reads as real ones */
static SDL_Joystick *vpad[4];
static int vpad_release[4][32];
static void debug_vpads(void)
{
	static int init;
	if (!init) {
		init = 1;
		const char *e = SDL_getenv("HOOK_DEBUG_VPADS");
		const int n = e ? atoi(e) : 0;
		for (int i = 0; i < n && i < 4; i++) {
			SDL_VirtualJoystickDesc d;
			SDL_zero(d);
			d.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
			d.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
			d.naxes = SDL_CONTROLLER_AXIS_MAX;
			d.nbuttons = SDL_CONTROLLER_BUTTON_MAX;
			d.name = i ? "Virtual Pad 2" : "Virtual Pad 1";
			const int idx = SDL_JoystickAttachVirtualEx(&d);
			vpad[i] = idx >= 0 ? SDL_JoystickOpen(idx) : NULL;
			printf("debug virtual pad %d: %s%c", i + 1, vpad[i] ? "attached" : SDL_GetError(), 10);
		}
	}
	for (int i = 0; i < 4; i++)
		for (int b = 0; b < 32; b++)
			if (vpad[i] && vpad_release[i][b] && (unsigned long)vpad_release[i][b] == loop_count) {
				if (b >= 24) SDL_JoystickSetVirtualAxis(vpad[i], b == 24 ? SDL_CONTROLLER_AXIS_TRIGGERLEFT : SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 0);
				else SDL_JoystickSetVirtualButton(vpad[i], b, 0);
				vpad_release[i][b] = 0;
			}
}

static void debug_vpad_press(int pad, const char *name)
{
	if (pad < 0 || pad > 3 || !vpad[pad]) return;
	char nm[32];
	int hold = 8;   /* "v1back/2": held 2 frames */
	snprintf(nm, sizeof(nm), "%s", name);
	char *sl = strchr(nm, '/');
	if (sl) { *sl = 0; hold = atoi(sl + 1) > 0 ? atoi(sl + 1) : 1; }
	name = nm;
	const SDL_GameControllerAxis x = SDL_GameControllerGetAxisFromString(name);
	const SDL_GameControllerButton b = SDL_GameControllerGetButtonFromString(name);
	int slot = -1;
	if (x == SDL_CONTROLLER_AXIS_TRIGGERLEFT || x == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
		slot = x == SDL_CONTROLLER_AXIS_TRIGGERLEFT ? 24 : 25;
		SDL_JoystickSetVirtualAxis(vpad[pad], x, 32767);
	} else if (b != SDL_CONTROLLER_BUTTON_INVALID) {
		slot = b;
		SDL_JoystickSetVirtualButton(vpad[pad], b, 1);
	}
	if (slot >= 0) vpad_release[pad][slot] = (int)loop_count + hold;
	printf("debug virtual pad %d %s at frame %lu%s%c", pad + 1, name, loop_count, slot < 0 ? " (unknown)" : "", 10);
	fflush(stdout);
}

static void debug_keys(void)
{
	static const char *spec;
	static int init;
	debug_vpads();
	if (!init) {
		/* a copy: on Windows SDL_getenv answers in one shared buffer */
		static char copy[4096];
		const char *e = SDL_getenv("HOOK_DEBUG_KEYS");
		init = 1;
		if (e) { snprintf(copy, sizeof(copy), "%s", e); spec = copy; }
	}
	if (!spec) return;
	for (const char *p = spec; p && *p; ) {
		unsigned long f = strtoul(p, NULL, 10);
		const char *colon = strchr(p, ':');
		const char *comma = strchr(p, ',');
		if (colon && (!comma || colon < comma) && f == loop_count) {
			char name[32];
			size_t n = (size_t)((comma ? comma : colon + strlen(colon)) - (colon + 1));
			if (n >= sizeof(name)) n = sizeof(name) - 1;
			memcpy(name, colon + 1, n);
			name[n] = 0;
			SDL_Event e;
			memset(&e, 0, sizeof(e));
			if (name[0] == 'v' && name[1] >= '1' && name[1] <= '4') {
				debug_vpad_press(name[1] - '1', name + 2);
				p = comma ? comma + 1 : NULL;
				continue;
			}
			if (!strncmp(name, "pad", 3)) {
				/* "pada", "paddpdown", "padstart": a game pad's button (SDL's names) */
				e.type = SDL_CONTROLLERBUTTONDOWN;
				e.cbutton.button = (Uint8)SDL_GameControllerGetButtonFromString(name + 3);
				e.cbutton.state = SDL_PRESSED;
				SDL_PushEvent(&e);
				printf("debug pad %s at frame %lu%c", name + 3, loop_count, 10);
				fflush(stdout);
				e.type = SDL_CONTROLLERBUTTONUP;
				e.cbutton.state = SDL_RELEASED;
				SDL_PushEvent(&e);
				p = comma ? comma + 1 : NULL;
				continue;
			}
			e.type = SDL_KEYDOWN;
			e.key.keysym.sym = SDL_GetKeyFromName(name);
			e.key.keysym.scancode = SDL_GetScancodeFromKey(e.key.keysym.sym);
			int ok = SDL_PushEvent(&e);
			printf("debug key %s (%d) at frame %lu: %d%c", name, (int)e.key.keysym.sym, loop_count, ok, 10);
			fflush(stdout);
			e.type = SDL_KEYUP;
			SDL_PushEvent(&e);
		}
		p = comma ? comma + 1 : NULL;
	}
}
static uint32_t screen_buf[M92_SCREEN_W * M92_SCREEN_H];
static uint8_t hud_mask[M92_SCREEN_W * M92_SCREEN_H];   /* the dots drawn over screen_buf that go with their player's half of the HUD (foe_bar) */
static uint32_t scan_buf[NV_MAX_W * M92_SCREEN_H * 2];
static uint32_t scan_hi[NV_MAX_W * 4 * M92_SCREEN_H * 4];
static uint32_t wide_buf[NV_MAX_W * M92_SCREEN_H];   /* widescreen: the picture with its margins */
static int logical_w = M92_SCREEN_W;   /* the renderer's logical size's width, as last set */

static void path_join(char *out, size_t n, const char *dir, const char *file)
{
	snprintf(out, n, "%s%s", dir, file);
}

static void write_ppm(const char *path, const uint32_t *px, int w, int h)
{
	FILE *f = fopen(path, "wb");
	if (!f) return;
	fprintf(f, "P6\n%d %d\n255\n", w, h);
	for (int i = 0; i < w * h; i++) {
		uint8_t rgb[3] = { (uint8_t)(px[i] >> 16), (uint8_t)(px[i] >> 8), (uint8_t)px[i] };
		fwrite(rgb, 1, 3, f);
	}
	fclose(f);
}

/* the filter's scale: as set, or as the window needs (its picture's height over the arcade's, rounded up, 2-4) */
static int hires_scale(App *a)
{
	if (a->cfg.filter_scale) return a->cfg.filter_scale;
	float sx = 1, sy = 1;
	if (a->ren) SDL_RenderGetScale(a->ren, &sx, &sy);
	const int s = (int)(sy + 0.999f);
	return s < 2 ? 2 : (s > 4 ? 4 : s);
}

/* the game's texture at this size (it changes with the scanlines and the filter) */
static void game_texture(App *a, int w, int h, bool smooth)
{
	int tw = 0, th = 0;
	if (a->tex) SDL_QueryTexture(a->tex, NULL, NULL, &tw, &th);
	if (!a->tex || tw != w || th != h) {
		if (a->tex) SDL_DestroyTexture(a->tex);
		a->tex = SDL_CreateTexture(a->ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
	}
	SDL_SetTextureScaleMode(a->tex, smooth ? SDL_ScaleModeLinear : SDL_ScaleModeNearest);
}

static void save_screenshot(App *a)
{
	char name[1100];
	for (int i = 0; i < 10000; i++) {
		char file[64];
		snprintf(file, sizeof(file), "screenshots/hook_%04d.bmp", i);
		path_join(name, sizeof(name), a->base_dir, file);
		FILE *f = fopen(name, "rb");
		if (f) { fclose(f); continue; }
		char dir[1100];
		path_join(dir, sizeof(dir), a->base_dir, "screenshots");
		make_dir(dir);
		/* (with a filter on: the picture as it is shown, at its higher resolution) */
		int w = M92_SCREEN_W, h = M92_SCREEN_H;
		const uint32_t *hi = hires_picture(a, NULL, hires_scale(a), &w, &h);
		SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(hi ? (void *)hi : (void *)a->m->frame_rgb, w, h, 32,
			w * 4, SDL_PIXELFORMAT_ARGB8888);
		if (s) {
			SDL_SaveBMP(s, name);
			SDL_FreeSurface(s);
			app_message(a, "SCREENSHOT %04d", i);
		}
		return;
	}
}

void app_reset(App *a)
{
	if (replay_playing() || replay_taken()) {
		replay_stop(a);
		hiscore_init(a);   /* the player's own tables again (also after a replay taken over) */
	}
	plus_install(a->m, a->roms.maincpu, &a->sess.plus);
	m92_reset(a->m);
	hiscore_reset(a);
	rewind_clear(a);
	colors_session(a);
	replay_begin(a);
	if (a->sess.training) replay_invalidate();   /* (held health: its inputs alone would not play it back) */
	a->audio_speed = plus_speed(&a->sess.plus);
	ra_reset(a);
}

/* one frame of the game under the session's rules */
void app_game_frame(App *a)
{
	if (practice_on()) practice_input(a);   /* (before Plus reads them) */
	plus_frame(a->m, &a->sess.plus);
	if (practice_on()) practice_before(a);
	else if (a->sess.training) {
		GameTraining t = { a->cfg.train_health != 0, a->cfg.train_lives != 0, a->cfg.train_time != 0, a->cfg.train_calm != 0 || demo_calm(), a->cfg.train_dummies != 0 || demo_dummies() };
		game_training_apply(a->m, &t);
	}
	m92_run_frame(a->m);
	ra_frame(a);   /* (RetroAchievements: they only read the game's memory) */
	if (practice_on()) practice_after(a);
	if (!a->m->no_draw) colors_frame(a);   /* (the players' own colours: on the finished picture only) */
	/* tests (HOOK_DEBUG_SCENES): say when a scene begins */
	static int dbg_scenes = -1, scene_was = -1;
	if (dbg_scenes < 0) dbg_scenes = SDL_getenv("HOOK_DEBUG_SCENES") != NULL;
	if (dbg_scenes && game_running(a->m) && !memcmp(&a->m->ram[0x0a], "TSEG", 4) && a->m->ram[0x2e] != scene_was) {
		scene_was = a->m->ram[0x2e];
		printf("debug scene %d at game frame %llu\n", scene_was, (unsigned long long)a->m->frame_number);
		fflush(stdout);
	}
	if (dbg_scenes && game_running(a->m) && a->m->frame_number % 6000 == 0) {
		/* (and every 6000 frames, who is about: what a stuck run waits on) */
		GameActor act[64];
		const int n = game_actors(a->m, act, 64);
		const uint8_t *ram = a->m->ram;
		printf("debug at %llu scene %d scroll %d hold %d:", (unsigned long long)a->m->frame_number, ram[0x2e], ram[0x64] | (ram[0x65] << 8), ram[0xa8] | (ram[0xa9] << 8));
		for (int i = 0; i < n; i++) printf(" [%s p%d t%d %d,%d,%d hp%d]", act[i].state, act[i].player, act[i].type, act[i].x, act[i].y, act[i].z, act[i].health);
		printf("\n");
		fflush(stdout);
	}
	/* scripted runs (HOOK_DEBUG_KEYS): say who is in play each time that changes */
	static int dbg = -1, was = -1;
	if (dbg < 0) dbg = SDL_getenv("HOOK_DEBUG_KEYS") != NULL;
	if (dbg) {
		const int in = game_active_players(a->m);
		if (in != was) {
			printf("debug players in: %s%s%s%s (0x%x) at loop %lu, game frame %llu\n", in & 1 ? "P1 " : "", in & 2 ? "P2 " : "", in & 4 ? "P3 " : "",
			       in & 8 ? "P4 " : "", in, loop_count, (unsigned long long)a->frames_run);
			fflush(stdout);
			was = in;
		}
	}
}

int app_show(const App *a)
{
	/* in any game (Training, Practice, Arcade, Plus, online, replays): drawn on this screen only */
	return a->mode != MODE_LAUNCHER && !a->sess.ra ? a->cfg.show : 0;   /* (none in a RetroAchievements game) */
}

/* F2: the hit boxes */
static void toggle_boxes(App *a)
{
	if (a->sess.ra && a->mode != MODE_LAUNCHER) { app_message(a, "NO HIT BOXES IN A RETROACHIEVEMENTS GAME"); return; }
	a->cfg.show ^= GSHOW_BOXES;
	app_message(a, a->cfg.show & GSHOW_BOXES ? "HIT BOXES ON" : "HIT BOXES OFF");
}

/* headless dumps: the board's picture with what is drawn over it (the display aids `show`, as HOOK_DEBUG_SHOW gives them,
 * Plus's marks and the players' colours) */
static void debug_shown(App *a, uint32_t *shown, int show)
{
	memset(hud_mask, 0, sizeof(hud_mask));
	memcpy(shown, a->m->frame_rgb, sizeof(uint32_t) * M92_SCREEN_W * M92_SCREEN_H);
	show = a->m->nv ? overlay_flags(a, show) : show;
	if (show) { game_draw_overlay(a->m, shown, show); mark_middle(a, shown); }
	if (show & GSHOW_HEALTH) foe_bar_draw(a, shown, hud_mask);
	if (practice_on()) practice_art_draw(a, shown, hud_mask);
	plus_marks(a, shown, 25, PLUS_BAR_Y, 80, M92_SCREEN_W / 2, practice_on() ? 88 : 52, true, true);   /* (in Practice, under its combo) */
	colors_draw(a, shown);   /* (the choice of colours, and the faces in them) */
}

static void hard_reset(App *a)
{
	app_reset(a);
	app_message(a, "RESET");
}

/* the window at the chosen scale of the picture as it is now (wider than 4:3 in widescreen) */
void app_window_size(App *a)
{
	if (!a->cfg.fullscreen) SDL_SetWindowSize(a->win, logical_w * a->cfg.scale, M92_SCREEN_H * a->cfg.scale);
}

static void apply_window_mode(App *a)
{
	SDL_SetWindowFullscreen(a->win, a->cfg.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
	if (!a->cfg.fullscreen)
		SDL_SetWindowSize(a->win, logical_w * a->cfg.scale, M92_SCREEN_H * a->cfg.scale);
	SDL_RenderSetIntegerScale(a->ren, a->cfg.integer_scale ? SDL_TRUE : SDL_FALSE);
}

static void recreate_texture(App *a)
{
	if (a->tex) SDL_DestroyTexture(a->tex);
	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, a->cfg.smooth ? "linear" : "nearest");
	int h = a->cfg.scanlines ? M92_SCREEN_H * 2 : M92_SCREEN_H;
	a->tex = SDL_CreateTexture(a->ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, M92_SCREEN_W, h);
	SDL_RenderSetLogicalSize(a->ren, logical_w, M92_SCREEN_H);
}

const char *const wide_names[WIDE_COUNT] = { "Off (4:3)", "16:10", "16:9" };

void app_wide_apply(App *a, int margin)
{
	if (!a->m || !a->m->nv) return;
	NvVideo *v = a->m->nv;
	v->margin = margin;
	/* the HUD split to the edges only while a stage is played (playfield 0 is the title, the maps... otherwise) */
	v->hud_spread = margin > 0 && a->cfg.hud_edges && game_stage_up(a->m);
	ng_wide_scenery(a->m, v);   /* (scenery the arcade never showed, mended in the margin) */
}

int app_wide_x(const App *a, int x, int y)
{
	const NvVideo *v = a->m->nv;
	const int m = (v->pw - M92_SCREEN_W) / 2;
	if (!v->hud_spread || !m) return x + m;
	const bool bottom = y >= M92_SCREEN_H - NV_HUD_BOTTOM;
	const uint8_t kind = hud_mask[y * M92_SCREEN_W + x];
	if (kind == HUD_LEFT) return x;
	if (kind == HUD_MIDDLE || (y >= NV_HUD_ROWS && !bottom && kind != HUD_SPREAD)) return x + m;
	const int s = bottom ? m & ~1 : m;   /* (as hud_spread_row moves the HUD's halves) */
	return x + (x < M92_SCREEN_W / 2 ? m - s : m + s);
}

bool app_wide_marked(int x, int y) { return hud_mask[y * M92_SCREEN_W + x] != 0; }

/* the hit boxes in widescreen: drawn on the wide picture itself, so that they go on into the margins (and are not cut in two
 * with the HUD's halves under the top). shown_boxes: they are on for the picture being made */
static bool shown_boxes;
static bool shown_super;   /* the EX Special Attack's effects are still to be drawn, on the wide picture */
static int overlay_flags(const App *a, int show)
{
	shown_boxes = (show & GSHOW_BOXES) && a->m->nv && a->m->nv->pw > M92_SCREEN_W && a->m->renderer != M92_RENDER_BOARD;
	return shown_boxes ? show & ~GSHOW_BOXES : show;
}

void app_wide_boxes(App *a, uint32_t *rgb, int scale)
{
	const int pw = a->m->nv->pw;
	if (shown_boxes && pw > M92_SCREEN_W) game_draw_boxes(a->m, rgb, pw, (pw - M92_SCREEN_W) / 2, scale);
}

/* what was just drawn over `shown` (since the board's picture was put there) belongs in the middle of a wider picture */
static void mark_middle(const App *a, const uint32_t *shown)
{
	for (int i = 0; i < M92_SCREEN_W * M92_SCREEN_H; i++) if (!hud_mask[i] && shown[i] != a->m->frame_rgb[i]) hud_mask[i] = HUD_MIDDLE;
}

void app_wide_picture(App *a, const uint32_t *shown, uint32_t *rgb)
{
	static uint32_t lut[0x2000];
	memcpy(lut, a->m->pen_rgb, sizeof(lut));
	colors_lut(lut);
	const NvVideo *v = a->m->nv;
	const int pw = v->pw, m = (pw - M92_SCREEN_W) / 2;
	for (int y = 0; y < M92_SCREEN_H; y++) {
		const uint16_t *wi = &v->wide_index[y * pw];
		uint32_t *d = &rgb[y * pw];
		for (int x = 0; x < pw; x++) d[x] = lut[wi[x] & 0x1fff];
	}
	app_wide_effects(a, rgb, 1);
	for (int y = 0; y < M92_SCREEN_H; y++) {
		uint32_t *d = &rgb[y * pw];
		/* what the frontend drew over the board's picture (its own colours are in the table) */
		const uint32_t *s = &shown[y * M92_SCREEN_W], *f = &a->m->frame_rgb[y * M92_SCREEN_W];
		for (int x = 0; x < M92_SCREEN_W; x++) if (s[x] != f[x] || app_wide_marked(x, y)) d[app_wide_x(a, x, y)] = s[x];
	}
	app_wide_boxes(a, rgb, 1);
}

/* widescreen as it is shown now: the native renderer draws the margins, for a game being played (the launcher stays 4:3) */
int app_view_w(const App *a)
{
	if (!a->m || a->mode == MODE_LAUNCHER || !a->m->nv || a->m->renderer != M92_RENDER_NATIVE) return M92_SCREEN_W;
	return a->m->nv->pw > M92_SCREEN_W ? a->m->nv->pw : M92_SCREEN_W;
}

/* the renderer's logical size: the picture's (the menus are drawn 4:3 in its middle) */
static void view_logical(App *a, int w)
{
	if (w == logical_w) return;
	logical_w = w;
	SDL_RenderSetLogicalSize(a->ren, w, M92_SCREEN_H);
	if (!a->cfg.fullscreen) SDL_SetWindowSize(a->win, w * a->cfg.scale, M92_SCREEN_H * a->cfg.scale);
}

/* the textures of this frame to the renderer: the game, then the UI over it */
/* The menus outside a game in widescreen: 4:3 in the middle, the sides a soft copy of what is behind them (the menus'
 * picture cut down to 40 x 30 and drawn large, smoothed and darkened), made again every few frames */
static SDL_Texture *backdrop;

static void backdrop_update(App *a, const UiCanvas *c)
{
	enum { BW = 40, BH = 30 };
	static uint32_t px[BW * BH];
	static unsigned n;
	if (backdrop && (n++ & 3)) return;
	const int sx = c->w / BW, sy = c->h / BH;
	for (int by = 0; by < BH; by++)
		for (int bx = 0; bx < BW; bx++) {
			unsigned r = 0, g = 0, b = 0, k = 0;
			for (int y = by * sy; y < (by + 1) * sy; y += 4)
				for (int x = bx * sx; x < (bx + 1) * sx; x += 4) {
					const uint32_t p = c->px[y * c->w + x];
					r += (p >> 16) & 255; g += (p >> 8) & 255; b += p & 255; k++;
				}
			px[by * BW + bx] = 0xff000000u | ((r / k) << 16) | ((g / k) << 8) | (b / k);
		}
	if (!backdrop) {
		backdrop = SDL_CreateTexture(a->ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, BW, BH);
		if (!backdrop) return;
		SDL_SetTextureScaleMode(backdrop, SDL_ScaleModeLinear);
		SDL_SetTextureColorMod(backdrop, 120, 120, 130);
	}
	SDL_UpdateTexture(backdrop, NULL, px, BW * 4);
}

int app_mouse_ui_x(int x)
{
	return (x - (logical_w - M92_SCREEN_W) / 2) * UI_W / M92_SCREEN_W;
}

/* the menus' picture's width outside a game: as wide as a game would be (Widescreen, with the native renderer) */
static int launcher_view_w(const App *a)
{
	if (a->cfg.renderer != M92_RENDER_NATIVE) return M92_SCREEN_W;   /* (the setting: the renderer itself is made with the first frame) */
	return M92_SCREEN_W + 2 * app_wide_margin(a->cfg.widescreen);
}

static void draw_layers(App *a, bool game, bool ui)
{
	SDL_SetRenderDrawColor(a->ren, 0, 0, 0, 255);
	SDL_RenderClear(a->ren);
	if (game) SDL_RenderCopy(a->ren, a->tex, NULL, NULL);
	else if (ui && logical_w > M92_SCREEN_W && backdrop) {
		/* (4:3 kept: as wide as the picture, so taller than it, centred) */
		int lw = 0, lh = 0;
		SDL_RenderGetLogicalSize(a->ren, &lw, &lh);
		if (!lw) SDL_GetRendererOutputSize(a->ren, &lw, &lh);
		const SDL_Rect r = { 0, (lh - lw * 3 / 4) / 2, lw, lw * 3 / 4 };
		SDL_RenderCopy(a->ren, backdrop, NULL, &r);
	}
	if (ui) {
		/* (widescreen: the menus 4:3, in the middle; in the renderer's logical size, or in the output's when it has none) */
		int lw = 0, lh = 0;
		SDL_RenderGetLogicalSize(a->ren, &lw, &lh);
		if (!lw) SDL_GetRendererOutputSize(a->ren, &lw, &lh);
		const int uw = lw * M92_SCREEN_W / logical_w;
		const SDL_Rect r = { (lw - uw) / 2, 0, uw, lh };
		if (logical_w > M92_SCREEN_W && a->menu_open && game) {
			/* (the margins darkened as the menu darkens the picture behind it) */
			const SDL_Rect side[2] = { { 0, 0, r.x, lh }, { r.x + uw, 0, lw - r.x - uw, lh } };
			SDL_SetRenderDrawBlendMode(a->ren, SDL_BLENDMODE_BLEND);
			SDL_SetRenderDrawColor(a->ren, 0, 0, 0, MENU_DIM_ALPHA);
			SDL_RenderFillRects(a->ren, side, 2);
		}
		SDL_RenderCopy(a->ren, a->ui_tex, NULL, logical_w > M92_SCREEN_W ? &r : NULL);
	}
	{
		/* the achievements' pop-ups: small textures of their own over everything, in the menus' 4:3 area */
		int lw = 0, lh = 0;
		SDL_RenderGetLogicalSize(a->ren, &lw, &lh);
		if (!lw) SDL_GetRendererOutputSize(a->ren, &lw, &lh);
		const float uw = (float)lw * M92_SCREEN_W / logical_w;
		ra_overlay_render(a, a->ren, (lw - uw) / 2, 0, uw, (float)lh);
	}
}

/* HOOK_DEBUG_SHOT=frame: what the renderer drew, read back, as debug_shot.bmp */
static void debug_shot(App *a, bool game, bool ui)
{
	static long shot_at = -2;
	if (shot_at == -2) { const char *e = SDL_getenv("HOOK_DEBUG_SHOT"); shot_at = e ? atol(e) : -1; }
	if (shot_at < 0 || (long)loop_count < shot_at) return;
	int ow, oh;
	SDL_GetRendererOutputSize(a->ren, &ow, &oh);
	/* draw this frame's picture again over the whole output and read it back */
	SDL_RenderSetLogicalSize(a->ren, 0, 0);
	SDL_RenderSetViewport(a->ren, NULL);
	draw_layers(a, game, ui);
	SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, ow, oh, 32, SDL_PIXELFORMAT_ARGB8888);
	int ok = s && SDL_RenderReadPixels(a->ren, NULL, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch) == 0;
	SDL_RenderSetLogicalSize(a->ren, logical_w, M92_SCREEN_H);
	if (ok) {
		char path[1100];
		snprintf(path, sizeof(path), "%sdebug_shot.bmp", a->base_dir);
		SDL_SaveBMP(s, path);
		printf("debug shot %dx%d at frame %llu\n", ow, oh, (unsigned long long)a->frames_run);
		fflush(stdout);
	}
	if (s) SDL_FreeSurface(s);
	shot_at = -1;
	draw_layers(a, game, ui);
}

/* Something to see in the menu has happened (a key, a button, the mouse): online, where the game goes on behind the
 * menu, it is drawn again only then (drawing it took 11 ms of every 16.7 here, and on a slower PC, or one running
 * frames again after corrections, the game behind it lagged and its sound broke up) */
static uint32_t ui_events;

/* the menus' style: Retro needs the ROM set's tiles (and the HUD's colours, with the title screen's pictures) */
static void ui_style(App *a)
{
	ui_retro_source(a->have_rom ? a->roms.gfx1 : NULL, a->have_rom ? a->roms.maincpu : NULL, a->roms.info.id);
	ui_set_retro(a->cfg.menu_style != 0);
	music_use_game(a->cfg.menu_style != 0 && music_has_game());   /* (the game's menu sounds in the pause menu too) */
}

static void present(App *a)
{
	const double t = SDL_GetTicks() / 1000.0;
	UiCanvas *c = ui_canvas();
	ui_style(a);
	const bool launcher = a->mode == MODE_LAUNCHER;
	const bool toast = a->message[0] && SDL_GetTicks() < a->message_until;
	bool ui = false, game_ui = false;
	static bool ui_drawn;   /* the texture holds the menu over the game, as last drawn */
	/* the high-resolution layer: the launcher, the menu, messages */
	if (launcher) {
		if (a->menu_open) { ui_scene_draw(c, t, 120); menu_draw(a, c, t); }
		else launcher_draw(a, c, t);
		if (toast && a->menu_open) ui_toast(c, a->message, UI_RGBA(255, 226, 140, 255));
		ui = true;
	} else if (a->menu_open || toast || replay_bar_visible()) {
		/* (what the picture depends on: when it is the same as last time, last time's picture is shown again) */
		static uint32_t drawn_key;
		const uint32_t key = ui_events * 2654435761u ^ (a->menu_open ? 1u : 0u) ^ (toast ? 2u ^ rom_crc32((const uint8_t *)a->message, strlen(a->message)) : 0u);
		if (a->mode != MODE_NETGAME || !ui_drawn || key != drawn_key) {
			ui_clear(c, 0);
			if (a->menu_open) menu_draw(a, c, t);
			else replay_bar_draw(a, c, t);
			ui_toast_bottom(!a->menu_open && replay_bar_visible() ? REPLAY_BAR_TOP - 16 : 0);   /* (above the replay's controls) */
			if (toast) ui_toast(c, a->message, UI_RGBA(255, 226, 140, 255));
			ui_toast_bottom(0);
			SDL_UpdateTexture(a->ui_tex, NULL, c->px, UI_W * 4);
			drawn_key = key;
		}
		ui_drawn = true;
		ui = true;
		game_ui = true;
	}
	if (!game_ui) ui_drawn = false;   /* (the texture is the launcher's now, or nothing is over the game) */
	if (ui && launcher) SDL_UpdateTexture(a->ui_tex, NULL, c->px, UI_W * 4);
	app_wide_apply(a, a->sess.ra && !launcher ? 0 : app_wide_margin(a->cfg.widescreen));   /* (for the frames to come; 4:3 in a RetroAchievements game) */
	if (launcher) {
		/* the game is not running: only the title screen and its menus (widescreen at once if it is chosen) */
		const int lw = launcher_view_w(a);
		if (lw > M92_SCREEN_W) backdrop_update(a, c);
		view_logical(a, lw);
		draw_layers(a, false, true);
		debug_shot(a, false, true);
		SDL_RenderPresent(a->ren);
		return;
	}
	memset(hud_mask, 0, sizeof(hud_mask));
	if (a->m) memcpy(screen_buf, a->m->frame_rgb, sizeof(screen_buf));
	else memset(screen_buf, 0, sizeof(screen_buf));
	/* first what stays in the middle of a wider picture, then what goes out with the HUD */
	if (a->m && app_show(a)) game_draw_overlay(a->m, screen_buf, overlay_flags(a, app_show(a)));
	else shown_boxes = false;
	if (a->mode == MODE_NETGAME && a->np->desynced)
		overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, 2, 12, "OUT OF SYNC WITH THE OTHERS: LEAVE AND HOST AGAIN", 0xff6060);
	if (a->m) mark_middle(a, screen_buf);
	if (a->mode == MODE_NETGAME) {
		char t2[48];
		snprintf(t2, sizeof(t2), "%dP  %dMS", a->np->my_slot + 1, np_ping(a->np));
		overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, M92_SCREEN_W - 6 * (int)strlen(t2) - 2, M92_SCREEN_H - 10, t2, 0x80ff80);
	}
	if (a->cfg.show_fps) {
		char t2[32];
		snprintf(t2, sizeof(t2), "%2.0f FPS", a->fps);
		overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, 2, 2, t2, 0xffffff);
	}
	if (a->fast_forward) overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, M92_SCREEN_W - 26, 2, ">>", 0xffff40);
	if (a->rewinding) overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, M92_SCREEN_W - 26, 2, "<<", 0x40ffff);
	if (replay_playing() && ((SDL_GetTicks() / 500) & 1)) overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, 2, M92_SCREEN_H - 20, "REPLAY", 0xff6060);
	if (a->paused && !a->menu_open) overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, 136, 112, "PAUSED", 0xffffff);
	if (a->m && (app_show(a) & GSHOW_HEALTH)) foe_bar_draw(a, screen_buf, hud_mask);
	if (a->m && a->sess.plus.on) {
		int n = 0, left = plus_rally(a->m, &n);
		if (left && (left > 40 || (left & 4))) {   /* (it blinks as it runs out) */
			char t[32];
			snprintf(t, sizeof(t), "TEAM RALLY X%d", n);
			overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, (M92_SCREEN_W - 6 * (int)strlen(t)) / 2, 40, t, 0xffe040);
		}
		plus_marks(a, screen_buf, 25, PLUS_BAR_Y, 80, M92_SCREEN_W / 2, practice_on() ? 88 : 52, true, true);   /* (in Practice, under its combo) */
	}
	if (a->m && practice_on() && a->mode == MODE_GAME) practice_art_draw(a, screen_buf, hud_mask);   /* (Practice's panels, in the game's own picture) */
	if (a->m && a->mode != MODE_LAUNCHER) colors_draw(a, screen_buf);
	const uint32_t *src = screen_buf;
	int h = M92_SCREEN_H, w = M92_SCREEN_W;
	const int vw = app_view_w(a);
	view_logical(a, vw);
	const int hs = hires_scale(a);
	const uint32_t *hi = a->m ? hires_picture(a, screen_buf, hs, &w, &h) : NULL;
	if (hi) {
		src = hi;
		if (a->cfg.scanlines) {
			/* each of the arcade's lines: its lower half darker */
			const unsigned k = (unsigned)(256 - a->cfg.scanlines * 256 / 100);
			for (int y = 0; y < h; y++) {
				const uint32_t *row = &hi[y * w];
				uint32_t *d = &scan_hi[y * w];
				if (y % hs < (hs + 1) / 2) { memcpy(d, row, (size_t)w * 4); continue; }
				for (int x = 0; x < w; x++) {
					const uint32_t p = row[x];
					d[x] = ((((p >> 16) & 0xff) * k >> 8) << 16) | ((((p >> 8) & 0xff) * k >> 8) << 8) | ((p & 0xff) * k >> 8);
				}
			}
			src = scan_hi;
		}
		/* (shown at another size than drawn: blended, not every so many pixels doubled) */
		float sx = 1, sy = 1;
		SDL_RenderGetScale(a->ren, &sx, &sy);
		game_texture(a, w, h, a->cfg.smooth || (int)(M92_SCREEN_H * sy + 0.5f) != h);
		SDL_UpdateTexture(a->tex, NULL, src, w * 4);
		draw_layers(a, true, ui);
		debug_shot(a, true, ui);
		SDL_RenderPresent(a->ren);
		return;
	}
	if (vw > M92_SCREEN_W) {
		/* widescreen: the native renderer's whole picture, with what was drawn over the board's */
		app_wide_picture(a, screen_buf, wide_buf);
		src = wide_buf;
		w = vw;
	}
	if (a->cfg.scanlines) {
		unsigned k = (unsigned)(256 - a->cfg.scanlines * 256 / 100);
		for (int y = 0; y < M92_SCREEN_H; y++) {
			const uint32_t *row = &src[y * w];
			uint32_t *d0 = &scan_buf[(2 * y) * w], *d1 = d0 + w;
			for (int x = 0; x < w; x++) {
				uint32_t p = row[x];
				d0[x] = p;
				d1[x] = ((((p >> 16) & 0xff) * k >> 8) << 16) | ((((p >> 8) & 0xff) * k >> 8) << 8) | ((p & 0xff) * k >> 8);
			}
		}
		src = scan_buf;
		h *= 2;
	}
	game_texture(a, w, h, a->cfg.smooth != 0);
	SDL_UpdateTexture(a->tex, NULL, src, w * 4);
	draw_layers(a, true, ui);
	debug_shot(a, true, ui);
	SDL_RenderPresent(a->ren);
}

static void hotkey(App *a, SDL_Keycode k, bool shift)
{
	if (a->mode == MODE_LAUNCHER) {
		if (k == SDLK_F11) { a->cfg.fullscreen = !a->cfg.fullscreen; apply_window_mode(a); }
		return;
	}
	if (a->mode == MODE_NETGAME) {
		switch (k) {
		case SDLK_ESCAPE: menu_open(a); break;
		case SDLK_F4: a->cfg.show_fps = !a->cfg.show_fps; break;
		case SDLK_F2: toggle_boxes(a); break;
		case SDLK_F11: a->cfg.fullscreen = !a->cfg.fullscreen; apply_window_mode(a); break;
		case SDLK_F12: save_screenshot(a); break;
		case SDLK_F9: app_renderer_toggle(a); break;
		case SDLK_F1: case SDLK_F3: case SDLK_F5: case SDLK_F7: case SDLK_F8: case SDLK_F10:
			app_message(a, "NOT DURING AN ONLINE GAME"); break;
		default: break;
		}
		return;
	}
	switch (k) {
	case SDLK_ESCAPE: menu_open(a); break;
	case SDLK_F1: a->paused = !a->paused; break;
	case SDLK_F2: toggle_boxes(a); break;
	case SDLK_F3: if (practice_on()) practice_reset(a); else hard_reset(a); break;
	case SDLK_F4: a->cfg.show_fps = !a->cfg.show_fps; break;
	case SDLK_F5: if (state_save_slot(a, a->state_slot)) app_message(a, "SAVED STATE %d", a->state_slot); break;
	case SDLK_F7: if (state_load_slot(a, a->state_slot)) { replay_invalidate(); app_message(a, "LOADED STATE %d", a->state_slot); } else app_message(a, "%s", state_load_error()); break;
	case SDLK_F6: a->state_slot = (a->state_slot + (shift ? 9 : 1)) % 10; app_message(a, "STATE SLOT %d", a->state_slot); break;
	case SDLK_F8: a->step_frame = true; a->paused = true; break;
	case SDLK_F11: a->cfg.fullscreen = !a->cfg.fullscreen; apply_window_mode(a); break;
	case SDLK_F12: save_screenshot(a); break;
	case SDLK_F9: app_renderer_toggle(a); break;
	case SDLK_F10: app_sound_toggle(a); break;
	default: break;
	}
}

/* the build as other players are told it, before the sound driver's mark (create_machine) */
static uint32_t build_base;
#define BUILD_NATIVE_SOUND 0x50554e44u

/* the sound driver changes the main CPU's timing a little (an idle count differs), so players need the same one */
static void net_build_update(App *a)
{
	const bool native = a->snd && a->snd->want_driver == M92_SOUND_NATIVE && m92_sound_native_supported(a->snd);
	a->np->game.build = build_base ^ (native ? BUILD_NATIVE_SOUND : 0);
}

void app_sound_toggle(App *a)
{
	if (a->mode == MODE_NETGAME || a->np->phase != NP_OFF) { app_message(a, "NOT DURING AN ONLINE GAME"); return; }
	a->cfg.sound_driver = !a->cfg.sound_driver;
	if (a->snd && m92_sound_driver(a->snd) != M92_SOUND_COMPARE) {
		m92_sound_set_driver(a->snd, a->cfg.sound_driver ? M92_SOUND_NATIVE : M92_SOUND_BOARD);
		net_build_update(a);
	}
	if (a->cfg.sound_driver && a->snd && !m92_sound_native_supported(a->snd)) app_message(a, "SOUND: BOARD (NO NATIVE DRIVER FOR THIS VERSION)");
	else app_message(a, a->cfg.sound_driver ? "SOUND: NATIVE" : "SOUND: BOARD");
}

static const char *sound_dir_arg;   /* --sound-dir DIR: the music pack in that folder (this run only) */

#ifdef _WIN32
#include <io.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

/* the folders in packs/, sorted by name */
static int pack_list(App *a, char names[][64], int max)
{
	int n = 0;
#ifdef _WIN32
	char pat[1100];
	snprintf(pat, sizeof(pat), "%spacks/*", a->base_dir);
	struct _finddata_t fd;
	intptr_t h = _findfirst(pat, &fd);
	if (h != -1) {
		do if ((fd.attrib & _A_SUBDIR) && fd.name[0] != '.' && n < max && strlen(fd.name) < 64) snprintf(names[n++], 64, "%s", fd.name);
		while (_findnext(h, &fd) == 0);
		_findclose(h);
	}
#else
	char dir[1100];
	snprintf(dir, sizeof(dir), "%spacks", a->base_dir);
	DIR *d = opendir(dir);
	if (d) {
		struct dirent *e;
		while ((e = readdir(d)) && n < max) {
			char path[1200];
			struct stat st;
			snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
			if (e->d_name[0] != '.' && strlen(e->d_name) < 64 && !stat(path, &st) && S_ISDIR(st.st_mode)) snprintf(names[n++], 64, "%s", e->d_name);
		}
		closedir(d);
	}
#endif
	for (int i = 0; i < n; i++)
		for (int j = i + 1; j < n; j++)
			if (strcmp(names[i], names[j]) > 0) { char t[64]; memcpy(t, names[i], 64); memcpy(names[i], names[j], 64); memcpy(names[j], t, 64); }
	return n;
}

/* the music pack chosen (none: the game's own sound) */
static void replace_load(App *a)
{
	if (!a->snd) return;
	ns_replace_free(a->snd->repl);
	a->snd->repl = NULL;
	a->snd->ns_mute_music = 0;
	for (int k = 0; k < 4; k++) a->snd->ga20_repl[k] = NULL;
	if ((!sound_dir_arg && !a->cfg.music_pack[0]) || !a->cfg.replace_volume || !m92_sound_native_supported(a->snd)) return;
	char dir[1200];
	if (sound_dir_arg) snprintf(dir, sizeof(dir), "%s/", sound_dir_arg);
	else snprintf(dir, sizeof(dir), "%spacks/%s/", a->base_dir, a->cfg.music_pack);
	a->snd->repl = ns_replace_load(dir, a->roms.soundcpu, a->roms.samples);
	if (!a->snd->repl) return;
	a->snd->repl->gain = (float)a->cfg.replace_volume / 100.0f;
	if (!a->snd->repl->name[0]) snprintf(a->snd->repl->name, sizeof(a->snd->repl->name), "%s", sound_dir_arg ? sound_dir_arg : a->cfg.music_pack);
}

void app_music_pack_next(App *a, int dir)
{
	char names[64][64];
	const int n = pack_list(a, names, 64);
	if (!n) { a->cfg.music_pack[0] = 0; replace_load(a); app_message(a, "NO MUSIC PACKS IN PACKS/"); return; }
	/* none, then each folder */
	int at = 0;
	for (int i = 0; i < n; i++)
		if (!strcmp(names[i], a->cfg.music_pack)) at = i + 1;
	at = (at + (dir < 0 ? n : 1)) % (n + 1);
	snprintf(a->cfg.music_pack, sizeof(a->cfg.music_pack), "%s", at ? names[at - 1] : "");
	replace_load(a);
	if (!at) app_message(a, "MUSIC PACK: NONE");
	else if (!a->snd || !a->snd->repl) app_message(a, "MUSIC PACK %s HAS NO FILES", names[at - 1]);
	else app_message(a, "MUSIC PACK: %s (%d FILES)%s", a->snd->repl->name, a->snd->repl->count, a->cfg.sound_driver ? "" : " - NATIVE DRIVER ONLY");
}

void app_renderer_toggle(App *a)
{
	a->cfg.renderer = !a->cfg.renderer;
	if (a->m) a->m->renderer = (uint8_t)(a->cfg.renderer ? M92_RENDER_NATIVE : M92_RENDER_BOARD);
	app_message(a, a->cfg.renderer ? "RENDERER: NATIVE" : "RENDERER: BOARD");
}

/* ---- menus with a pad: the left stick acts as the D-pad, and a held direction repeats ---- */
static int nav_button = -1;          /* the D-pad button held (or the stick's direction) */
static uint32_t nav_next;            /* when it repeats */
static SDL_JoystickID nav_pad = -1;

static bool menus_up(App *a) { return a->mode == MODE_LAUNCHER || a->menu_open; }

static void nav_press(int button, SDL_JoystickID which)
{
	SDL_Event e;
	SDL_zero(e);
	e.type = SDL_CONTROLLERBUTTONDOWN;
	e.cbutton.which = which;
	e.cbutton.button = (Uint8)button;
	e.cbutton.state = SDL_PRESSED;
	SDL_PushEvent(&e);
}

/* a stick event to a D-pad press, once per push past the threshold */
static void nav_stick(App *a, const SDL_Event *e)
{
	if (menu_binding()) { nav_button = -1; return; }   /* (waiting for a new button: the stick is not a press) */
	if (e->caxis.axis != SDL_CONTROLLER_AXIS_LEFTX && e->caxis.axis != SDL_CONTROLLER_AXIS_LEFTY) return;
	SDL_GameController *gc = SDL_GameControllerFromInstanceID(e->caxis.which);
	if (!gc) return;
	int x = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTX);
	int y = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTY);
	int dir = -1;
	const int on = 20000, off = 12000;
	if (abs(y) >= abs(x)) { if (y < -on) dir = SDL_CONTROLLER_BUTTON_DPAD_UP; else if (y > on) dir = SDL_CONTROLLER_BUTTON_DPAD_DOWN; }
	else { if (x < -on) dir = SDL_CONTROLLER_BUTTON_DPAD_LEFT; else if (x > on) dir = SDL_CONTROLLER_BUTTON_DPAD_RIGHT; }
	bool centred = abs(x) < off && abs(y) < off;
	if (nav_pad == e->caxis.which && nav_button >= 100) {
		if (centred) nav_button = -1;                 /* let go */
		else if (dir >= 0 && dir + 100 != nav_button) { nav_button = dir + 100; nav_next = SDL_GetTicks() + 380; nav_press(dir, e->caxis.which); }
		return;
	}
	if (dir >= 0 && menus_up(a)) {
		nav_button = dir + 100;   /* 100+: from the stick */
		nav_pad = e->caxis.which;
		nav_next = SDL_GetTicks() + 380;
		nav_press(dir, e->caxis.which);
	}
}

static void nav_repeat(App *a)
{
	if (nav_button < 0) return;
	if (!menus_up(a) || menu_binding()) { nav_button = -1; return; }
	if (SDL_GetTicks() < nav_next) return;
	nav_next = SDL_GetTicks() + 110;
	nav_press(nav_button % 100, nav_pad);
}

static void handle_events(App *a)
{
	SDL_Event e;
	nav_repeat(a);
	while (SDL_PollEvent(&e)) {
		if (a->menu_open) ui_events++;   /* (the menu may look different now) */
		if (e.type == SDL_CONTROLLERAXISMOTION) nav_stick(a, &e);
		if (e.type == SDL_CONTROLLERBUTTONDOWN && menus_up(a) && !menu_binding() && e.cbutton.button >= SDL_CONTROLLER_BUTTON_DPAD_UP &&
			e.cbutton.button <= SDL_CONTROLLER_BUTTON_DPAD_RIGHT && nav_button != e.cbutton.button + 100 && nav_button != e.cbutton.button) {
			/* a real D-pad press: it repeats while held */
			nav_button = e.cbutton.button;
			nav_pad = e.cbutton.which;
			nav_next = SDL_GetTicks() + 380;
		}
		if (e.type == SDL_CONTROLLERBUTTONUP && e.cbutton.button == nav_button) nav_button = -1;
		/* Start and Back together: the menu (the Guide button is often taken by Windows) */
		if (e.type == SDL_CONTROLLERBUTTONDOWN && a->mode != MODE_LAUNCHER && !a->menu_open &&
			(e.cbutton.button == SDL_CONTROLLER_BUTTON_START || e.cbutton.button == SDL_CONTROLLER_BUTTON_BACK)) {
			SDL_GameController *gc = SDL_GameControllerFromInstanceID(e.cbutton.which);
			int other = e.cbutton.button == SDL_CONTROLLER_BUTTON_START ? SDL_CONTROLLER_BUTTON_BACK : SDL_CONTROLLER_BUTTON_START;
			if (gc && SDL_GameControllerGetButton(gc, (SDL_GameControllerButton)other)) { menu_open(a); continue; }
		}
		if (e.type == SDL_QUIT) { a->running = false; continue; }
		if (a->mode == MODE_LAUNCHER && app_preparing(a)) {
			/* the loading screen: nothing to choose until it is done (the window can still be closed, made full
			 * screen or put back, and pads plugged in) */
			if (e.type == SDL_DROPFILE) SDL_free(e.drop.file);
			else if (e.type == SDL_KEYDOWN && !e.key.repeat && (e.key.keysym.sym == SDLK_F11 ||
				(e.key.keysym.sym == SDLK_RETURN && (e.key.keysym.mod & KMOD_ALT)))) {
				a->cfg.fullscreen = !a->cfg.fullscreen;
				apply_window_mode(a);
			} else input_handle_device_event(a, &e);
			continue;
		}
		if (e.type == SDL_DROPFILE) {
			char path[1024];
			snprintf(path, sizeof(path), "%s", e.drop.file);
			SDL_free(e.drop.file);
			if (a->mode == MODE_LAUNCHER) app_load_rom(a, path);
			else app_message(a, "GO BACK TO THE MAIN MENU TO CHANGE THE ROM SET");
			continue;
		}
		/* Alt+Enter, as Windows programs do: full screen or back (the same setting as F11 and Settings, Video), on every
		 * screen; before the menus, which would take the Enter as a choice */
		if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_RETURN && (e.key.keysym.mod & KMOD_ALT)) {
			if (!e.key.repeat) { a->cfg.fullscreen = !a->cfg.fullscreen; apply_window_mode(a); }
			continue;
		}
		input_handle_device_event(a, &e);
		if (a->menu_open && menu_event(a, &e))
			continue;
		if (a->mode == MODE_LAUNCHER && !a->menu_open && launcher_event(a, &e))
			continue;
		if (a->mode != MODE_LAUNCHER && !a->menu_open && input_menu_event(a, &e)) { menu_open(a); continue; }
		if (replay_bar_event(a, &e)) continue;   /* (a replay playing: its controls) */
		if (a->mode == MODE_GAME && !a->menu_open && practice_on() && input_button_event(a, &e, BTN_RESET)) { practice_reset(a); continue; }
		/* Save State and Load State as bound on the controls page: the same as F5 and F7 (the slot F6 picks; not
		 * during an online game) */
		if (a->mode == MODE_GAME && !a->menu_open && input_button_event(a, &e, BTN_SAVE)) { hotkey(a, SDLK_F5, false); continue; }
		if (a->mode == MODE_GAME && !a->menu_open && input_button_event(a, &e, BTN_LOAD)) { hotkey(a, SDLK_F7, false); continue; }
		if (e.type == SDL_KEYDOWN && !e.key.repeat) hotkey(a, e.key.keysym.sym, (e.key.keysym.mod & KMOD_SHIFT) != 0);
		if (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_GUIDE)
			menu_open(a);
	}
	const Uint8 *ks = SDL_GetKeyboardState(NULL);
	a->fast_forward = a->mode == MODE_GAME && !a->menu_open && ks[SDL_SCANCODE_TAB];
	a->rewinding = a->mode == MODE_GAME && !a->menu_open && ks[SDL_SCANCODE_BACKSPACE];
}

void app_message(App *a, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(a->message, sizeof(a->message), fmt, ap);
	va_end(ap);
	a->message_until = SDL_GetTicks() + 2000;
}

static void find_base_dir(App *a)
{
	char *bp = SDL_GetBasePath();
	if (bp) { snprintf(a->base_dir, sizeof(a->base_dir), "%s", bp); SDL_free(bp); }
	else snprintf(a->base_dir, sizeof(a->base_dir), "./");
}

/* ---- the online game drives the board through these ---------------------------------- */
/* (the achievements' progress kept beside each state, not in it: the states are compared between the players, whose
 * achievements differ) */
static void net_save(void *ctx, uint8_t *out) { m92_state_save(((App *)ctx)->m, out); }
static void net_load(void *ctx, const uint8_t *in) { m92_state_load(((App *)ctx)->m, in); }

static void net_run(void *ctx, const uint8_t inputs[NP_MAX_PLAYERS], bool presented)
{
	App *a = (App *)ctx;
	input_to_board(a->m, inputs);
	a->m->no_draw = !presented;   /* (a frame run again after a correction: not seen, so not drawn) */
	app_game_frame(a);
	a->m->no_draw = false;
	a->frames_run++;
	if (presented && (app_show(a) & GSHOW_HEALTH)) foe_bar_track(a);   /* (Enemy Health, for this player's screen; not the frames run again) */
	if (!presented) {
		/* a frame run again after a correction: its sound was heard already */
		float tmp[4096];
		while (m92_sound_take(a->snd, tmp, 4096) > 0) {}
	}
}

/* The colours in an online game: this player's are told to the others, and theirs put on as they are heard (a
 * side channel of the net code: the game itself is the same with or without them). */
static uint8_t looks_heard[NP_MAX_PLAYERS];
static void net_looks(App *a)
{
	Netplay *n = a->np;
	if (n->phase != NP_PLAYING) return;
	uint8_t look[NP_LOOK];
	uint16_t c[16];
	int ch = 0;
	memset(look, 0, sizeof(look));
	if (colors_player_get(n->my_slot, &ch, c)) { look[0] = 1; look[1] = (uint8_t)ch; memcpy(look + 2, c, 32); }
	np_set_look(n, look);
	for (int s = 0; s < NP_MAX_PLAYERS; s++) {
		uint8_t serial = 0;
		const uint8_t *l = np_look(n, s, &serial);
		if (s == n->my_slot || !serial || serial == looks_heard[s]) continue;
		looks_heard[s] = serial;
		memcpy(c, l + 2, 32);
		colors_player(a, s, l[1] < COLOR_CHARS ? l[1] : 0, l[0] ? c : NULL);
	}
}

static void net_start(void *ctx, const NpSettings *s)
{
	App *a = (App *)ctx;
	if (replay_playing()) replay_stop(a);
	replay_invalidate();
	/* the host's rules, DIP switches and cabinet, the same for everyone (no saved high scores online) */
	memcpy(&a->sess.plus, s->plus, sizeof(a->sess.plus));
	plus_clamp(&a->sess.plus);
	a->sess.training = false;
	a->sess.ra = false;
	plus_install(a->m, a->roms.maincpu, &a->sess.plus);
	a->audio_speed = plus_speed(&a->sess.plus);
	m92_reset(a->m);
	rewind_clear(a);
	colors_session(a);
	memset(looks_heard, 0, sizeof(looks_heard));
	a->m->in.dsw = (uint16_t)((s->dsw & ~0x0200) | (s->four_players ? 0 : 0x0200));
	ra_reset(a);
}

static int renderer_arg = -1;   /* --renderer board|native|compare: this run only */
static int render_split_arg;
static int sound_arg = -1;   /* --sound board|native|compare: this run only */
static int filter_arg = -1, filter_scale_arg;   /* --filter: this run only */
static int hires_text_arg;   /* --hires-text: the HUD and the text at the higher resolution (this run only) */
static int no_slowdown_arg;   /* --no-slowdown: the game's rule (this run only) */
static int widescreen_arg = -1;   /* --widescreen MARGIN: dots drawn to each side, and the enemies that much further out (this run only) */

static void create_machine(App *a)
{
	a->m = (M92 *)calloc(1, sizeof(M92));
	a->snd = m92_sound_create(a->m, a->roms.soundcpu, a->roms.samples, hook_sound_decryption_table);
	a->m->snd = a->snd;
	m92_init(a->m, a->roms.maincpu, a->roms.gfx1, a->roms.gfx2);
	a->m->snd = a->snd;
	a->m->render_split = (uint8_t)render_split_arg;
	a->m->renderer = (uint8_t)(renderer_arg >= 0 ? renderer_arg : (a->cfg.renderer ? M92_RENDER_NATIVE : M92_RENDER_BOARD));
	if (widescreen_arg >= 0 && (a->m->nv || (a->m->nv = nv_create()))) a->m->nv->margin = widescreen_arg;
	v33_use_recompiled = a->cfg.recompiled;
	v35_use_recompiled = a->cfg.recompiled;
	m92_sound_set_driver(a->snd, sound_arg >= 0 ? sound_arg : (a->cfg.sound_driver ? M92_SOUND_NATIVE : M92_SOUND_BOARD));
	if (a->snd->cmp && getenv("HOOK_SOUND_DEBUG")) a->snd->cmp->verbose = 1;
	replace_load(a);
	if (a->snd->repl) fprintf(stderr, "music pack: %s, %d files\n", a->snd->repl->name, a->snd->repl->count);
	coverage_install(a);
	m92_reset(a->m);
	NpGame g = { a, m92_state_size(), net_save, net_load, net_run, net_start, 0 };
	/* the build, as other players are told it: the version, and the board as it is at power-on (which changes when how
	 * the board is run changes, as it did within 0.2.0: two such builds played the same game and were reported out of sync) */
	g.build = rom_crc32((const uint8_t *)HOOK_VERSION, strlen(HOOK_VERSION));
	if (a->m->power_on_state) g.build ^= rom_crc32(a->m->power_on_state, m92_state_size());
	build_base = g.build;
	np_init(a->np, &g, a->roms.info.id, a->cfg.player_name);
	net_build_update(a);
	np_set_rom_names(a->np, a->roms.info.title, a->roms.info.words);
}

/* load a ROM set (a zip) and, if it is good, play from it */
bool app_load_rom(App *a, const char *path)
{
	RomSet rs;
	char err[512];
	if (romset_load(&rs, path, err, sizeof(err)) != 0) {
		snprintf(a->rom_error, sizeof(a->rom_error), "%s", err);
		romset_free(&rs);
		if (a->have_rom) app_message(a, "THAT FILE IS NOT A HOOK SET: KEPT THE ONE YOU HAD");
		return false;
	}
	a->rom_error[0] = 0;
	if (!a->have_rom) {
		a->roms = rs;
		create_machine(a);
	} else {
		/* the board keeps its buffers: copy the new set into them */
		memcpy(a->roms.maincpu, rs.maincpu, 0x100000);
		memcpy(a->roms.soundcpu, rs.soundcpu, 0x20000);
		memcpy(a->roms.gfx1, rs.gfx1, 0x100000);
		memcpy(a->roms.gfx2, rs.gfx2, 0x400000);
		memcpy(a->roms.samples, rs.samples, 0x80000);
		a->roms.info = rs.info;
		romset_free(&rs);
		m92_programs_changed(a->m, a->roms.maincpu);   /* (another version's: its own translation) */
		m92_video_invalidate_gfx();
		m92_reset(a->m);
		a->np->rom_crc = a->roms.info.id;
		np_set_rom_names(a->np, a->roms.info.title, a->roms.info.words);
	}
	a->have_rom = true;
	colors_init(a);
	snprintf(a->cfg.rom_path, sizeof(a->cfg.rom_path), "%s", path);
	app_message(a, "ROM SET OK: %s", a->roms.info.words);
	return true;
}

static int rom_explicit;   /* --rom given: use that and nothing else */

/* the ROM set, looked for where people usually keep it, before asking */
static bool find_rom(App *a)
{
	if (rom_explicit) return app_load_rom(a, a->cfg.rom_path);
	char cands[16][1100];
	int n = 0;
	if (a->cfg.rom_path[0]) snprintf(cands[n++], 1100, "%s", a->cfg.rom_path);
	static const char *rel[] = { "hook.zip", "rom/hook.zip", "roms/hook.zip", "ROMs/hook.zip" };
	for (int i = 0; i < 4; i++) path_join(cands[n++], 1100, a->base_dir, rel[i]);
	snprintf(cands[n++], 1100, "rom/hook.zip");
	const char *home = SDL_getenv("USERPROFILE");
	if (!home) home = SDL_getenv("HOME");
	if (home) {
		static const char *sub[] = { "Downloads", "Desktop", "Documents", "Downloads/roms", "Documents/roms" };
		for (int i = 0; i < 5 && n < 16; i++) snprintf(cands[n++], 1100, "%s/%s/hook.zip", home, sub[i]);
	}
	for (int i = 0; i < n; i++) {
		FILE *f = fopen(cands[i], "rb");
		if (!f) continue;
		fclose(f);
		if (app_load_rom(a, cands[i])) return true;
	}
	if (!a->rom_error[0])
		snprintf(a->rom_error, sizeof(a->rom_error), "hook.zip was not found beside the program or in your Downloads, Desktop or Documents.");
	return false;
}

void app_to_launcher(App *a, const char *message)
{
	if (replay_playing()) replay_stop(a);
	if (a->np && np_active(a->np)) np_leave(a->np);
	practice_end(a);
	a->sess.ra = false;
	a->mode = MODE_LAUNCHER;
	a->paused = false;
	if (a->m) {
		m92_reset(a->m);   /* the game stops; the title screen may play its tune */
		hiscore_reset(a);
		rewind_clear(a);
	}
	launcher_open(a, message);
}

void app_leave_online(App *a)
{
	np_leave(a->np);
	app_to_launcher(a, "YOU LEFT THE ONLINE GAME.");
}

void app_start_local(App *a)
{
	if (replay_playing()) replay_stop(a);
	hiscore_init(a);   /* the tables of these rules */
	app_reset(a);
	a->mode = MODE_GAME;
	if (a->sess.plus.on && (a->sess.plus.random & RND_ANY)) {
		char seed[10];
		plus_seed_text(plus_seed(&a->sess.plus), seed);
		app_message(a, "%sSEED %s   5: COIN   1: START   ESC: MENU", a->sess.training ? "TRAINING   " : "", seed);
	}
	else app_message(a, a->sess.training ? "TRAINING   5: COIN   1: START   ESC: MENU" : "5: COIN   1: START   ESC: MENU");
}

void app_plus_rules(const App *a, PlusRules *out)
{
	*out = a->cfg.plus;
	if (!a->cfg.randomizer_on) out->random &= (uint8_t)~RND_ANY;
}

static void start_session(App *a, bool plus, bool training, bool ra)
{
	practice_end(a);
	app_plus_rules(a, &a->sess.plus);
	a->sess.plus.on = plus ? 1 : 0;
	a->sess.plus.wide = (uint8_t)app_wide_margin(a->cfg.widescreen);   /* (a rule of the game: kept in its replay) */
	a->sess.plus.no_slowdown = a->cfg.no_slowdown ? 1 : 0;   /* (so is this) */
	a->sess.ra = ra;
	if (ra) {
		/* the arcade's game, as the set was made on: none of the port's rules */
		a->sess.plus.wide = a->sess.plus.wide_full = 0;
		a->sess.plus.no_slowdown = 0;
		a->sess.plus.random &= (uint8_t)~RND_ANY;
	}
	if (plus) {
		/* a new adventure: its seed kept in the settings, to be seen and played again */
		plus_begin_game(&a->sess.plus);
		memcpy(a->cfg.plus.seed, a->sess.plus.seed, sizeof(a->cfg.plus.seed));
	}
	plus_today(&a->sess.plus);
	a->sess.training = training;
	app_start_local(a);
}

void app_start_session(App *a, bool plus, bool training) { start_session(a, plus, training, false); }
void app_start_ra(App *a) { start_session(a, false, false, true); }

static int dump_list[4096], ndump;
static const char *dump_dir = ".";
static const char *dump_mem;   /* --dump-mem FILE: at the end of a headless run, the board's work RAM, video RAM, sprite RAM and palette */

static const char *wav_path;

/* scripted inputs: lines "frame p1_p2 coins p3_p4" (raw, active low), each
 * applying from its frame on; the same file drives MAME (tools/mame/inputs.lua) */
typedef struct { int frame; uint16_t p1_p2, coins, p3_p4; } ScriptLine;
static ScriptLine *script;
static int nscript, script_pos;

static void load_script(const char *path)
{
	FILE *f = fopen(path, "r");
	if (!f) { fprintf(stderr, "cannot read %s\n", path); exit(1); }
	char line[256];
	script = (ScriptLine *)calloc(100000, sizeof(ScriptLine));
	while (fgets(line, sizeof(line), f) && nscript < 100000) {
		unsigned fr, a, b, c;
		if (line[0] == '#') continue;
		if (sscanf(line, "%u %x %x %x", &fr, &a, &b, &c) == 4) {
			script[nscript].frame = (int)fr; script[nscript].p1_p2 = (uint16_t)a;
			script[nscript].coins = (uint16_t)b; script[nscript].p3_p4 = (uint16_t)c;
			nscript++;
		}
	}
	fclose(f);
}

static void script_apply(App *a, int frame)
{
	while (script_pos < nscript && script[script_pos].frame <= frame) {
		a->m->in.p1_p2 = script[script_pos].p1_p2;
		a->m->in.coins = script[script_pos].coins;
		a->m->in.p3_p4 = script[script_pos].p3_p4;
		script_pos++;
	}
}

static void wav_header(FILE *f, uint32_t samples)
{
	uint32_t rate = M92_AUDIO_RATE, bytes = samples * 2;
	fwrite("RIFF", 1, 4, f); uint32_t v = 36 + bytes; fwrite(&v, 4, 1, f);
	fwrite("WAVEfmt ", 1, 8, f); v = 16; fwrite(&v, 4, 1, f);
	uint16_t s16 = 1; fwrite(&s16, 2, 1, f); s16 = 1; fwrite(&s16, 2, 1, f);
	fwrite(&rate, 4, 1, f); v = rate * 2; fwrite(&v, 4, 1, f);
	s16 = 2; fwrite(&s16, 2, 1, f); s16 = 16; fwrite(&s16, 2, 1, f);
	fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f);
}

static int headless_record;          /* --record: save a replay at the end */

/* tests (HOOK_DEBUG_FREEZE=N): during a stage, a picture that has not changed for N frames is the game stuck. Says
 * what was about (every task and actor), writes the picture (freeze_FRAME.ppm in --dump-dir, or here), and stops
 * the run, so that --record still saves the replay */
static bool freeze_check(App *a, int frame, const char *dir)
{
	static int limit = -1, same;
	static uint32_t last;
	if (limit < 0) limit = getenv("HOOK_DEBUG_FREEZE") ? atoi(getenv("HOOK_DEBUG_FREEZE")) : 0;
	if (limit <= 0) return false;
	uint32_t h = 2166136261u;
	const uint8_t *px = (const uint8_t *)a->m->frame_rgb;
	for (size_t k = 0; k < sizeof(a->m->frame_rgb); k += 4) h = (h ^ (uint32_t)(px[k] | px[k + 1] << 8 | px[k + 2] << 16)) * 16777619u;
	const uint8_t *r = a->m->ram;
	const bool stage = game_running(a->m) && !memcmp(&r[0x0a], "TSEG", 4);
	same = stage && h == last ? same + 1 : 0;
	last = h;
	/* (every object's script, attack and hurt box and kind, the last 512 frames) */
	static uint8_t ohist[512][0x88][10];
	for (unsigned sl = 0; sl < 0x88; sl++) {
		const unsigned o = 0x0300u + 0x100u * sl;
		uint8_t *q = ohist[frame % 512][sl];
		q[0] = r[o + 0x30]; q[1] = r[o + 0x31]; q[2] = r[o + 0x32]; q[3] = r[o + 0x33]; q[4] = r[o + 0x1d]; q[5] = r[o + 0x1c]; q[6] = r[o + 0x5a]; q[7] = r[o + 0x0b]; q[8] = r[o]; q[9] = r[o + 1];
	}
	/* (the players' scripts, the last 512 frames: what led to it) */
	static char hist[512][4][24];
	for (int p = 0; p < 4; p++) {
		const unsigned o = 0x8500u + 0x100u * (unsigned)p;
		char st[7];
		for (int k = 0; k < 6; k++) { const uint8_t c = r[o + 0xa + (k ^ 1)]; st[k] = c >= 32 && c < 127 ? (char)c : '.'; }
		st[6] = 0;
		snprintf(hist[frame % 512][p], sizeof(hist[0][0]), "%04x:%04x %s %02x", r[o + 0x32] | r[o + 0x33] << 8, r[o + 0x30] | r[o + 0x31] << 8, st, r[o + 0x1c]);
	}
	if (frame % 6000 == 0) { printf("debug alive at %d scene %d\n", frame, r[0x2e]); fflush(stdout); }
	if (same < limit) return false;
	printf("debug FREEZE at frame %d (picture unchanged %d frames) scene %d root %.6s\n", frame, same, r[0x2e], (const char *)&r[0x0a]);
	{
		/* (the object the game stopped over, ds0: its last 60 frames before the picture stopped) */
		const unsigned ds0 = a->m->main.sr[3];
		if (ds0 >= 0xe030 && ds0 < 0xe8b0) {
			const unsigned sl = (ds0 - 0xe030) / 0x10;
			for (int k = frame - same - 400; k <= frame - same + 1; k++) {
				const uint8_t *q = ohist[(k + 512) % 512][sl];
				printf("  ds0 obj %04x at %d: scr %02x%02x:%02x%02x attack %02x hurt %02x kind %02x code %02x%02x\n", 0x300 + 0x100 * sl, k, q[3], q[2], q[1], q[0], q[4], q[5], q[6], q[9], q[8]);
			}
		}
	}
	for (int k = frame - same - 40; k <= frame - same + 2; k++)
		printf("  players at %d: %s | %s | %s | %s\n", k, hist[(k + 512) % 512][0], hist[(k + 512) % 512][1], hist[(k + 512) % 512][2], hist[(k + 512) % 512][3]);
	for (unsigned o = 0; o < 0xa000; o += 0x100) {
		const uint32_t code = r[o] | r[o + 1] << 8 | r[o + 2] << 16 | (uint32_t)r[o + 3] << 24;
		if (code == 0x10400f03u || !code) continue;
		char st[7];
		for (int k = 0; k < 6; k++) { const uint8_t c = r[o + 0xa + (k ^ 1)]; st[k] = c >= 32 && c < 127 ? (char)c : '.'; }
		st[6] = 0;
		printf("  task %04x code %04x:%04x %-6s kind %02x scr %04x:%04x x %d y %d z %d hp %d st %02x f39 %02x hurt %02x\n", o, code >> 16, code & 0xffff, st,
			r[o + 0x5a], r[o + 0x32] | r[o + 0x33] << 8, r[o + 0x30] | r[o + 0x31] << 8, (int16_t)(r[o + 0x22] | r[o + 0x23] << 8) - 96,
			(int16_t)(r[o + 0x26] | r[o + 0x27] << 8), (int16_t)(r[o + 0x2a] | r[o + 0x2b] << 8), r[o + 0x6e] | r[o + 0x6f] << 8, r[o + 0x4e], r[o + 0x39], r[o + 0x1c]);
	}
	{
		const uint16_t *rw = a->m->main.rw, *sr = a->m->main.sr;
		printf("  main cpu %04x:%04x  aw %04x cw %04x dw %04x bw %04x sp %04x bp %04x ix %04x iy %04x  ds1 %04x ss %04x ds0 %04x\n",
			sr[1], a->m->main.ip, rw[0], rw[1], rw[2], rw[3], rw[4], rw[5], rw[6], rw[7], sr[0], sr[2], sr[3]);
		/* (the stack: who called) */
		printf("  stack");
		for (int k = 0; k < 16; k++) printf(" %04x", r[(rw[4] + 2 * k) & 0xffff] | r[(rw[4] + 2 * k + 1) & 0xffff] << 8);
		printf("\n");
	}
	/* (what the board reads where each player's script is: the bytes from its start) */
	for (int p = 0; p < 4; p++) {
		const unsigned o = 0x8500u + 0x100u * (unsigned)p;
		const uint32_t lin = ((uint32_t)(r[o + 0x32] | r[o + 0x33] << 8) << 4) + (uint32_t)(r[o + 0x30] | r[o + 0x31] << 8);
		printf("  player %d script at %05x:", p, (unsigned)lin);
		for (int k = -8; k < 16; k++) { const uint32_t x = (lin + (uint32_t)k) & 0xfffff; const uint8_t *pg = a->m->bus.rpage[x >> 12]; printf(" %02x", pg ? pg[x & 0xfff] : 0); }
		printf("\n");
	}
	char path[1100];
	snprintf(path, sizeof(path), "%s/freeze_%d.ppm", dir ? dir : ".", frame);
	write_ppm(path, a->m->frame_rgb, M92_SCREEN_W, M92_SCREEN_H);
	fflush(stdout);
	return true;
}
static const char *demo_path;        /* --demo FILE: the game played from a list of steps (demo.c) */
bool app_bot_on(void) { return demo_path != NULL; }   /* (a test bot was given: no achievements in this run at all) */
static int headless_no_music;

/* a sprite definition of the game's drawn over the picture (read as the board's own drawing reads one: see
 * plus_art.c): its feet at the object's place (x across, y deep, z up), mirrored if `left`, in a palette
 * slot's colours, or as fire (each dot by how bright it is) */
typedef struct Canvas { uint32_t *px; int w, x0, scale; } Canvas;   /* a picture: how wide (at 1x), where the board's begins in it, and how large each dot */

static void draw_def(M92 *m, const Canvas *cv, unsigned defp, int x, int y, int z, bool left, unsigned slot, bool fire)
{
	const uint8_t *rom = m->rom;
	const uint32_t seg = (defp & 1) ? 0x70400u : 0x60400u;
	int n = rom[seg + defp];
	uint32_t e = seg + (defp & ~1u) + 2;
	const int sx = x - 96, sy = 376 - (y + z);   /* (where the board puts the object's feet) */
	if (n > 40) return;
	for (int i = 0; i < n; i++, e += 8) {
		const int yoff = (int16_t)(rom[e] | (rom[e + 1] << 8)), xoff = (int16_t)(rom[e + 2] | (rom[e + 3] << 8));
		const unsigned code = rom[e + 4] | (rom[e + 5] << 8), attr = rom[e + 6] | (rom[e + 7] << 8);
		const int rows = 1 << ((attr >> 1) & 3), cols = 1 << ((attr >> 3) & 3), fx = (attr >> 8) & 1, fy = (attr >> 9) & 1;
		for (int col = 0; col < cols; col++)
			for (int r = 0; r < rows; r++) {
				const uint8_t *t = m92_sprite_tile(m, (code + 8u * (unsigned)col + (unsigned)(fy ? r : rows - 1 - r)) & 0x7fff);
				const int tx = xoff + 16 * (fx ? cols - 1 - col : col), base = yoff + 16 * r;
				for (int py = 0; py < 16; py++)
					for (int px = 0; px < 16; px++) {
						const uint8_t pen = t[(fy ? 15 - py : py) * 16 + (fx ? 15 - px : px)];
						if (!pen) continue;
						const int X = left ? sx - 1 - (tx + px) : sx + tx + px, Y = sy - 1 - (base + 15 - py);
						if (X < -cv->x0 || X >= cv->w - cv->x0 || Y < 0 || Y >= M92_SCREEN_H) continue;
						const unsigned v = m->palette[(slot * 16 + pen) & 0x1fff];
						unsigned cr = (v & 31) << 3, cg = ((v >> 5) & 31) << 3, cb = ((v >> 10) & 31) << 3;
						if (fire) {
							const unsigned lum = (2 * cr + 5 * cg + cb) / 8;
							if (lum < 24) continue;   /* (its shadow: not on fire) */
							if (lum > 190) { cr = 255; cg = 240; cb = 150; }
							else if (lum > 120) { cr = 255; cg = 180; cb = 30; }
							else if (lum > 60) { cr = 240; cg = 96; cb = 16; }
							else { cr = 150; cg = 30; cb = 8; }
						}
						for (int yy = 0; yy < cv->scale; yy++)
							for (int xx = 0; xx < cv->scale; xx++)
								cv->px[(Y * cv->scale + yy) * cv->w * cv->scale + (X + cv->x0) * cv->scale + xx] = cr << 16 | cg << 8 | cb;
					}
			}
		if (cols > 1) { i += cols - 1; e += 8u * (unsigned)(cols - 1); }
	}
}

/* what the EX special attack puts on the picture (see plus_marks) */
static void super_effects(const App *a, const Canvas *cv)
{
	M92 *m = a->m;
	const int super = plus_super(m);
	static uint8_t was[0x100];   /* the objects there were before the super began (what comes after is its own) */
	static int16_t first_x[0x100];   /* where each of the super's own was first seen: those that never move (the after-images some leave) are left alone */
	static uint8_t seen[0x100], moved[0x100];
	static int lead = -1;        /* the first of them to come (Rufio's cart itself, before the after-images it leaves) */
	if (!super) lead = -1;
	if (!super)   /* (kept up to the frame before one begins: what the move brings on in its first frame is its own too) */
		for (int n = 0; n < 0x100; n++) {   /* (the things of that kind already there: the scenery) */
			const uint8_t *o = &m->ram[n * 0x100];
			was[n] = o[0] == 0xe2 && o[1] == 0x8f && o[2] == 0x40 && o[3] == 0x00 && o[0x5a] >= 0x40 && o[0x5a] < 0x50;
			seen[n] = moved[n] = 0;
		}
	if (super) {
		const int who = plus_super_player(m);
		const uint32_t pobj = 0x8500u + 0x100u * (unsigned)(who < 0 ? 0 : who);
		const int px = (int16_t)(m->ram[pobj + 0x22] | (m->ram[pobj + 0x23] << 8)), pch = m->ram[pobj + 0x5a];
		for (int n = 3; n < 0x84; n++) {
			const uint8_t *o = &m->ram[n * 0x100];
			if (was[n] || o[0] != 0xe2 || o[1] != 0x8f || o[2] != 0x40 || o[3] != 0x00 || o[0x5a] < 0x40 || o[0x5a] >= 0x50) continue;
			const uint32_t rec = ((uint32_t)(o[0x32] | (o[0x33] << 8)) << 4) + (o[0x30] | (o[0x31] << 8));
			if (rec + 0x40 >= 0x100000 || m->rom[rec] >= 0xeb || !m->rom[rec + 0xc] || m->rom[rec + 0xc] > 4) continue;   /* (not at a picture just now) */
			const int x = (int16_t)(o[0x22] | (o[0x23] << 8)), y = (int16_t)(o[0x26] | (o[0x27] << 8)), z = (int16_t)(o[0x2a] | (o[0x2b] << 8));
			const bool left = (o[0x16] & 2) != 0;
			const int dx = x - px, out = dx >= 0 ? 22 : -22;
			if (!seen[n]) { seen[n] = 1; first_x[n] = (int16_t)x; if (lead < 0) lead = n; }
			if (abs(x - first_x[n]) > 3) moved[n] = 1;
			if (!moved[n] || (pch == 1 && n != lead)) continue;
			/* (a picture is one or more lists of sprite definitions: all of them) */
			uint32_t q = rec + 0xe;
			for (int list = 0; list < m->rom[rec + 0xc]; list++) {
				const int count = m->rom[q];
				for (int i = 0; i < count && i < 6; i++) {
					const unsigned def = m->rom[q + 1 + 2 * i] | (m->rom[q + 2 + 2 * i] << 8);
					if (def < 0x100) continue;
					if (pch == 1) {
						/* Rufio's: fire behind the cart, the way it has come, and a second cart of fire the other way */
						for (int k = 3; k >= 1; k--)
							draw_def(m, cv, def, x + (left ? 11 * k : -11 * k), y, z + ((k * 5 + super) & 3), left, o[0x11], true);
						draw_def(m, cv, def, px - dx, y - 10, z, !left, o[0x11], true);
						continue;
					}
					draw_def(m, cv, def, px - dx, y - 10, z, !left, o[0x11], false);
					draw_def(m, cv, def, x + dx * 6 / 10 + out, y + 12, z, left, o[0x11], false);
					draw_def(m, cv, def, px - dx * 16 / 10 - out, y + 12, z, !left, o[0x11], false);
				}
				q += 1 + 2u * (unsigned)count;
			}
		}
		/* the picture shaken, as the blow falls */
		if (super < PLUS_SUPER_FRAMES - 10 && super > PLUS_SUPER_FRAMES - 44) {
			const int by = (super & 2) ? 2 : -2;
			const size_t row = (size_t)(cv->w * cv->scale), off = row * 2 * (size_t)cv->scale, n = row * (size_t)(M92_SCREEN_H * cv->scale) - off;
			if (by > 0) memmove(cv->px + off, cv->px, sizeof(uint32_t) * n);
			else memmove(cv->px, cv->px + off, sizeof(uint32_t) * n);
		}
	}
	if (super > PLUS_SUPER_FRAMES - 10)   /* as it begins: the picture goes white for a moment */
		for (int q = 0; q < cv->w * cv->scale * M92_SCREEN_H * cv->scale; q++) {
			const uint32_t c = cv->px[q];
			cv->px[q] = (((c >> 16) & 0xff) + 0xff) / 2 << 16 | (((c >> 8) & 0xff) + 0xff) / 2 << 8 | ((c & 0xff) + 0xff) / 2;
		}
}

void app_wide_effects(App *a, uint32_t *rgb, int scale)
{
	if (!shown_super) return;
	shown_super = false;
	const int pw = a->m->nv->pw;
	const Canvas cv = { rgb, pw, (pw - M92_SCREEN_W) / 2, scale };
	super_effects(a, &cv);
}

static void mark_dot(uint32_t *fb, int x, int y, uint32_t c, bool at_hud)
{
	if (x < 0 || x >= M92_SCREEN_W || y < 0 || y >= M92_SCREEN_H) return;
	fb[y * M92_SCREEN_W + x] = c;
	if (at_hud) hud_mask[y * M92_SCREEN_W + x] = 1;
}
/* the sign after the super bar: the S of the game's own letters, in the gold of the panel's "1P", or dimmed */
static void super_sign(M92 *m, uint32_t *fb, int x0, int y0, bool lit, bool at_hud)
{
	static const uint32_t gold[16] = { 0, 0, 0, 0, 0, 0, 0, 0x313194, 0x4242a5, 0x5252b5, 0x6363c6, 0xde9c00, 0xde9c00, 0xefce00, 0xffff00, 0xffffff };
	static const uint32_t dim[16] = { 0, 0, 0, 0, 0, 0, 0, 0x100808, 0x210000, 0x310000, 0x420000, 0x5252b5, 0x5252b5, 0x6363c6, 0x7b7bff, 0x9c9cff };
	const uint8_t *t = m92_tile(m, 'S');
	for (int y = 0; y < 8; y++)
		for (int x = 0; x < 8; x++)
			if (t[y * 8 + x] >= 7 && t[y * 8 + x] < 16) mark_dot(fb, x0 + x, y0 + y, (lit ? gold : dim)[t[y * 8 + x]], at_hud);
}
/* "READY" over a super bar: five letters of five dots, as wide as the bar, each edged in black to stand off the gold */
static void ready_text(uint32_t *fb, int x0, int y0, bool at_hud)
{
	static const uint8_t letters[5][7] = {   /* (rows, the left dot the highest of five bits) */
		{ 0x1e, 0x1b, 0x1b, 0x1e, 0x1c, 0x1e, 0x1b }, { 0x1f, 0x18, 0x18, 0x1e, 0x18, 0x18, 0x1f }, { 0x0e, 0x1b, 0x1b, 0x1f, 0x1b, 0x1b, 0x1b },
		{ 0x1e, 0x1b, 0x1b, 0x1b, 0x1b, 0x1b, 0x1e }, { 0x1b, 0x1b, 0x1b, 0x0e, 0x06, 0x06, 0x06 } };
	static const uint32_t ink[7] = { 0xffffff, 0xffffff, 0xffffff, 0xffff00, 0xffff00, 0xefce00, 0xefce00 };
	for (int pass = 0; pass < 2; pass++)
		for (int l = 0; l < 5; l++)
			for (int y = 0; y < 7; y++)
				for (int x = 0; x < 5; x++) {
					if (!((letters[l][y] >> (4 - x)) & 1)) continue;
					const int X = x0 + 6 * l + x, Y = y0 + y;
					if (pass) mark_dot(fb, X, Y, ink[y], at_hud);
					else for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) mark_dot(fb, X + i, Y + j, 0x210000, at_hud);
				}
}
/* Plus's own marks on the picture: each player's super bar (in the manner of the game's health bar, under
 * the player's panel, below its score: (ox + step * player, oy) is its left end), and the EX special attack: the
 * picture white for a moment as it begins, shaken, its name (about (cx, cy)), and more of whatever the
 * character's special attack brings on: each beaver, penguin or cart of the game's is drawn again to the
 * other side of the player and further out, and Rufio's cart trails fire. (All of it is drawn over the
 * finished picture: the game itself knows nothing of it. Its blows are Plus's, in plus.c.) */
static void plus_marks(const App *a, uint32_t *fb, int ox, int oy, int step, int cx, int cy, bool at_hud, bool wide_after)
{
	if (!a->m || !a->sess.plus.on || !a->sess.plus.moves) return;
	M92 *m = a->m;
	const int in = game_active_players(m);
	const int super = plus_super(m);
	/* the move's effects on the picture: on a wider picture they go right across it (app_wide_effects, once it is made) */
	shown_super = wide_after && m->nv && m->nv->pw > M92_SCREEN_W && m->renderer != M92_RENDER_BOARD;
	if (!shown_super) {
		const Canvas cv = { fb, M92_SCREEN_W, 0, 1 };
		super_effects(a, &cv);
	}
	/* the bars: as the health bar above them is drawn (a light edge, the fill dark, bright, white, bright, dark, a
	 * light edge, a shadow), in gold; full, it flashes */
	static const uint32_t gold[5] = { 0x944a00, 0xf7ad31, 0xffffff, 0xf7ad31, 0x944a00 };
	static const uint32_t none[5] = { 0x181842, 0x212152, 0x29295a, 0x212152, 0x181842 };
	enum { BAR_LEN = 30 };
	for (int p = 0; p < GAME_PLAYERS; p++) {
		if (!(in & (1 << p))) continue;
		/* Only where the game is showing that player's own health bar (not on the map between stages, nor
		 * while the picture fades). The super bar goes under the panel, below that health bar, wherever it is. */
		const int hud = hud_place(fb, p);
		if (hud < 0) continue;
		const int v = plus_bar(m, p), x0 = at_hud ? hud + 1 : ox + step * p;
		const int fill = v * BAR_LEN / PLUS_BAR_FULL;
		const bool full = v >= PLUS_BAR_FULL, lit = full && (m->ram[0x14] & 8);
		for (int y = 0; y < 8; y++)
			for (int x = -1; x <= BAR_LEN; x++) {
				const int X = x0 + x, Y = oy + y;
				if (X < 0 || X >= M92_SCREEN_W || Y < 0 || Y >= M92_SCREEN_H) continue;
				uint32_t c;
				if (y == 7) c = 0x313194;                                  /* the shadow under it */
				else if (x < 0 || x == BAR_LEN) c = y == 0 || y == 6 ? 0x313194 : 0x9cadff;   /* its ends */
				else if (y == 0 || y == 6) c = 0x9cadff;
				else c = x < fill ? (lit ? 0xffffff : gold[y - 1]) : none[y - 1];
				fb[Y * M92_SCREEN_W + X] = c;
				if (at_hud) hud_mask[Y * M92_SCREEN_W + X] = 1;   /* (with its player's half of the HUD, spread to the edges) */
			}
		if (!a->sess.plus.super) continue;   /* (a replay of before 0.7.0: the bar was the EX Special Attack's alone) */
		/* what the Super takes, marked on the bar */
		for (int y = 1; y < 6; y++) mark_dot(fb, x0 + PLUS_SUPER_COST * BAR_LEN / PLUS_BAR_FULL - 1, oy + y, v >= PLUS_SUPER_COST ? 0x944a00 : 0x9cadff, at_hud);
		/* the bar's sign, after it: the Super's S, lit when there is enough for one */
		super_sign(m, fb, x0 + BAR_LEN + 2, oy, v >= PLUS_SUPER_COST, at_hud);
		/* and when the EX Special Attack can be had (the bar full, and the health to begin it): READY, flashing over it */
		if (plus_ex_ready(m, p) && (m->ram[0x14] & 0x1f) < 0x14) ready_text(fb, x0 + 1, oy, at_hud);
	}
	if (super && (super > 40 || (super & 4))) {
		const char *t = "EX SPECIAL ATTACK";
		overlay_text(fb, M92_SCREEN_W, M92_SCREEN_H, cx - 3 * (int)strlen(t), cy, t, 0xffffff);
	}
}
static int video_follow;             /* --video-follow: the recording is a closer view (266x160) that keeps player 1 in its middle */
#define FOLLOW_W 266
#define FOLLOW_H 160
#define FOLLOW_Y 46
static const char *game_video;       /* --video FILE.mkv: the picture (and FILE.mkv.wav: the sound) of a headless run, or of a demo's recorded part */
static const char *headless_play;    /* --play-replay NAME */
static const char *export_mame;      /* --export-mame NAME (or all): the replay for MAME, in replays/mame */

/* the menus' music: the remix of the stage 1 boss tune (theme.c makes it from
 * the ROM set the first time, a little each frame, then keeps it in
 * title_music_cache.bin), or the original jig. True while the remix is still
 * being made (the sound board is in use) */
/* ---- what is taken from the ROM set, before the menus: the pictures, then the title music ---------------------- */
/* (the title music only when the menus play it: the pirate jig is the program's own, and the title theme's choice
 * is hidden for now) */
static bool want_title_music(const App *a) { return a->cfg.menu_theme == 0 && !a->cfg.menu_style; }
/* (Menu Style Retro: the game's own title tune and menu sounds instead) */
static bool want_game_sounds(const App *a) { return a->cfg.menu_style != 0; }

bool app_preparing(const App *a)
{
	return a->have_rom && a->m && (!art_done(a) || (want_title_music(a) && !title_music_done(a)) || (want_game_sounds(a) && !game_sounds_done(a)));
}

float app_prepare_progress(const App *a, const char **what)
{
	/* (by about how long each takes) */
	const float pictures = art_progress(a), music = want_game_sounds(a) ? game_sounds_progress(a) : title_music_progress(a);
	if (what) *what = pictures < 1.0f ? "The title screen's pictures" : want_game_sounds(a) ? "The game's title music" : "The title music";
	return want_title_music(a) || want_game_sounds(a) ? 0.55f * pictures + 0.45f * music : pictures;
}

/* most of a frame's time to it, the loading screen and the jig going on meanwhile */
static void prepare_step(App *a, double seconds)
{
	const Uint64 t0 = SDL_GetPerformanceCounter(), budget = (Uint64)((double)SDL_GetPerformanceFrequency() * seconds);
	if (!art_done(a)) {
		while (art_update(a, 1) && SDL_GetPerformanceCounter() - t0 < budget) {}
		if (!art_done(a)) return;
	}
	const Uint64 used = SDL_GetPerformanceCounter() - t0;
	if (used >= budget) return;
	const double left = (double)(budget - used) / (double)SDL_GetPerformanceFrequency();
	if (want_title_music(a)) title_music_step(a, left);
	else if (want_game_sounds(a)) game_sounds_step(a, left);
}

static bool menu_theme_update(App *a)
{
	bool want = a->have_rom && a->m && want_title_music(a);
	bool busy = want && title_music_update(a);
	if (!want) title_music_abort(a);
	music_use_remix(a->cfg.menu_theme == 0);   /* the jig meanwhile */
	/* Retro: the game's own tune and menu sounds (made when the board is free, a little a frame) */
	const bool game = a->have_rom && a->m && want_game_sounds(a);
	if (game && !busy && !art_busy()) busy = game_sounds_step(a, 0.004);
	else if (!game) game_sounds_abort(a);
	music_use_game(game && music_has_game());
	return busy;
}

/* --title-video FILE SECONDS: the title screen as it looks and sounds, drawn
 * frame by frame at 30 a second, or 60 with HOOK_VIDEO_FPS=60 (not in real time, so nothing is dropped) and
 * handed to ffmpeg with its sound (the music and the chickens). The pictures
 * and the music come from their caches, made first if need be. */
static int title_video(App *a, const char *path, double seconds)
{
	const int fps = getenv("HOOK_VIDEO_FPS") && atoi(getenv("HOOK_VIDEO_FPS")) == 60 ? 60 : 30;   /* (60: smoother, for the intro) */
	const int rate = 48000, per_frame = rate / fps;
	const int frames = (int)(seconds * fps);
	music_init(a->base_dir, rate);
	colors_keep_file();
	launcher_open(a, NULL);
	/* HOOK_UI_SCRIPT=file: keys pressed as it is recorded, a line each: "SECONDS KEY" (UP DOWN LEFT RIGHT ENTER
	 * ESC), "SECONDS KEY xN EVERY" (N times, EVERY seconds apart) or "SECONDS TYPE text": the menus worked by
	 * nobody, to show a page of them */
	static struct { double at; int key; char text[24]; } keys[2000];
	int nkeys = 0, next_key = 0;
	if (getenv("HOOK_UI_SCRIPT")) {
		FILE *sf = fopen(getenv("HOOK_UI_SCRIPT"), "r");
		char line[200];
		while (sf && fgets(line, sizeof(line), sf)) {
			double at = 0, every = 0.12;
			char name[32] = "", rest[64] = "";
			int times = 1;
			if (sscanf(line, "%lf %31s %63[^\n]", &at, name, rest) < 2) continue;
			const int key = !strcmp(name, "UP") ? SDLK_UP : !strcmp(name, "DOWN") ? SDLK_DOWN : !strcmp(name, "LEFT") ? SDLK_LEFT : !strcmp(name, "RIGHT") ? SDLK_RIGHT :
				!strcmp(name, "ENTER") ? SDLK_RETURN : !strcmp(name, "ESC") ? SDLK_ESCAPE : !strcmp(name, "BACKSPACE") ? SDLK_BACKSPACE : 0;
			if (!strcmp(name, "TYPE")) {
				if (nkeys < 2000) { keys[nkeys].at = at; keys[nkeys].key = 0; snprintf(keys[nkeys].text, sizeof(keys[nkeys].text), "%s", rest); nkeys++; }
				continue;
			}
			if (!key) continue;
			sscanf(rest, "x%d %lf", &times, &every);
			for (int k = 0; k < times && nkeys < 2000; k++) { keys[nkeys].at = at + k * every; keys[nkeys].key = key; keys[nkeys].text[0] = 0; nkeys++; }
		}
		if (sf) fclose(sf);
		/* (in the order of their times) */
		for (int i = 1; i < nkeys; i++)
			for (int j = i; j > 0 && keys[j].at < keys[j - 1].at; j--) { const double ta = keys[j].at; const int tk = keys[j].key; char tt[24]; memcpy(tt, keys[j].text, 24);
				keys[j].at = keys[j - 1].at; keys[j].key = keys[j - 1].key; memcpy(keys[j].text, keys[j - 1].text, 24);
				keys[j - 1].at = ta; keys[j - 1].key = tk; memcpy(keys[j - 1].text, tt, 24); }
	}
	while (art_update(a, 600)) {}
	if (!ui_get_art()) { fprintf(stderr, "no title pictures\n"); return 1; }
	chicken_sounds_update(a);
	while (title_music_update(a)) {}
	music_use_remix(true);
	if (!music_is_remix()) { fprintf(stderr, "no title music\n"); return 1; }
	music_start_now();
	char wav[1200], vid[1200], cmd[4000];
	snprintf(wav, sizeof(wav), "%s.wav", path);
	snprintf(vid, sizeof(vid), "%s.video.mkv", path);
	FILE *fw = fopen(wav, "wb");
	if (!fw) return 1;
	{
		uint8_t h[44] = { 'R', 'I', 'F', 'F' };
		uint32_t bytes = (uint32_t)frames * per_frame * 2, v32;
		uint16_t v16;
		v32 = 36 + bytes; memcpy(h + 4, &v32, 4);
		memcpy(h + 8, "WAVEfmt ", 8);
		v32 = 16; memcpy(h + 16, &v32, 4);
		v16 = 1; memcpy(h + 20, &v16, 2); memcpy(h + 22, &v16, 2);
		v32 = (uint32_t)rate; memcpy(h + 24, &v32, 4);
		v32 = (uint32_t)rate * 2; memcpy(h + 28, &v32, 4);
		v16 = 2; memcpy(h + 32, &v16, 2);
		v16 = 16; memcpy(h + 34, &v16, 2);
		memcpy(h + 36, "data", 4); memcpy(h + 40, &bytes, 4);
		fwrite(h, 1, 44, fw);
	}
	/* the pictures straight to ffmpeg (nearly lossless), the sound to the WAV; then the two together */
	snprintf(cmd, sizeof(cmd), "ffmpeg -hide_banner -loglevel error -y -f rawvideo -pix_fmt bgra -s %dx%d -r %d -i - "
		"-c:v libx264 -preset veryfast -crf 8 -pix_fmt yuv444p \"%s\"", UI_W, UI_H, fps, vid);
	/* debug, HOOK_DEBUG_FRAMES=dir,step: no video; every step-th picture at half size into dir, and what each cost to draw */
	char dbg_dir[600] = "";
	int dbg_step = 1;
	if (getenv("HOOK_DEBUG_FRAMES")) sscanf(getenv("HOOK_DEBUG_FRAMES"), "%599[^,],%d", dbg_dir, &dbg_step);
	FILE *ff = dbg_dir[0] ? NULL : _popen(cmd, "wb");
	if (!ff && !dbg_dir[0]) { fclose(fw); return 1; }
	UiCanvas *c = ui_canvas();
	ui_style(a);
	static float mono[48000];
	static int16_t pcm[48000];
	for (int f = 0; f < frames; f++) {
		double t = 1.0 + (double)f / fps;
		const Uint64 d0 = SDL_GetPerformanceCounter();
		if (nkeys && f < 4) intro_skip();   /* (the title's arrival begins with the first picture drawn) */
		for (; next_key < nkeys && keys[next_key].at <= (double)f / fps; next_key++) {
			SDL_Event e;
			memset(&e, 0, sizeof(e));
			if (keys[next_key].key) { e.type = SDL_KEYDOWN; e.key.keysym.sym = keys[next_key].key; }
			else { e.type = SDL_TEXTINPUT; snprintf(e.text.text, sizeof(e.text.text), "%s", keys[next_key].text); }
			launcher_event(a, &e);
		}
		launcher_draw(a, c, t);
		if (dbg_dir[0])
			printf("draw %.2f s: %.1f ms\n", (double)f / fps, 1000.0 * (double)(SDL_GetPerformanceCounter() - d0) / (double)SDL_GetPerformanceFrequency());
		/* half a second up from black at the start, two seconds down to it at the end */
		float k = 1.0f;
		if (f < fps / 2) k = (float)f / (fps / 2);
		if (frames - f < 2 * fps) k = (float)(frames - f) / (2 * fps);
		for (int i = 0; i < UI_W * UI_H; i++) {
			uint32_t p = c->px[i];
			if (k < 1.0f) p = (uint32_t)(((p >> 16) & 255) * k) << 16 | (uint32_t)(((p >> 8) & 255) * k) << 8 | (uint32_t)((p & 255) * k);
			c->px[i] = p | 0xff000000u;
		}
		if (ff) fwrite(c->px, 4, (size_t)UI_W * UI_H, ff);
		else if (f % (dbg_step > 0 ? dbg_step : 1) == 0) {
			static uint32_t half[(UI_W / 2) * (UI_H / 2)];
			char fp[700];
			for (int y = 0; y < UI_H / 2; y++)
				for (int x = 0; x < UI_W / 2; x++) half[y * (UI_W / 2) + x] = c->px[(y * 2) * UI_W + x * 2];
			snprintf(fp, sizeof(fp), "%s/f_%05d.ppm", dbg_dir, (int)(1000.0 * f / fps + 0.5));
			write_ppm(fp, half, UI_W / 2, UI_H / 2);
		}
		memset(mono, 0, sizeof(float) * per_frame);
		music_mix(mono, per_frame, 1.0f, 1.0f);
		float ka = frames - f < 2 * fps ? (float)(frames - f) / (2 * fps) : 1.0f;
		for (int i = 0; i < per_frame; i++) pcm[i] = (int16_t)(mono[i] * ka * 32767.0f);
		fwrite(pcm, 2, (size_t)per_frame, fw);
		if (f % (fps * 5) == 0) { printf("  %d s\n", f / fps); fflush(stdout); }
	}
	fclose(fw);
	int rc = ff ? _pclose(ff) : 1;
	if (rc == 0) {
		snprintf(cmd, sizeof(cmd), "ffmpeg -hide_banner -loglevel error -y -i \"%s\" -i \"%s\" -c:v copy -c:a flac \"%s\"", vid, wav, path);
		rc = system(cmd);
	}
	remove(wav);
	remove(vid);
	printf("title video: %.1f s to %s (ffmpeg %d)\n", frames / (double)fps, path, rc);
	return rc == 0 ? 0 : 1;
}

/* --jukebox-wav: a tune of the sound board alone (remixed like the title screen's) to a WAV */
static int jukebox_wav(App *a, const char *path, int seconds, int command)
{
	FILE *f = fopen(path, "wb");
	if (!f) return 1;
	const int rate = 48000;
	music_init(a->base_dir, rate);
	m92_reset(a->m);
	a->m->main_held = true;
	uint8_t hdr[44] = { 0 };
	fwrite(hdr, 1, 44, f);
	static float in[16384], out[16384];
	double pos = 0;
	uint32_t total = 0;
	float peak = 0, sum2 = 0;
	for (int fr = 0; fr < seconds * 60; fr++) {
		theme_jukebox_frame(a->m, fr, command);
		m92_run_frame(a->m);
		size_t n = m92_sound_take(a->snd, in, 16384);
		int o = 0;
		while ((size_t)pos < n && o < 16384) {
			size_t i = (size_t)pos;
			double fr2 = pos - (double)i;
			float s0 = in[i], s1 = i + 1 < n ? in[i + 1] : in[i];
			out[o++] = (float)(s0 + (s1 - s0) * fr2);
			pos += (double)M92_AUDIO_RATE / rate;
		}
		pos -= (double)n;
		if (pos < 0) pos = 0;
		for (int i = 0; i < o; i++) {
			int16_t v = (int16_t)(out[i] * 32767.0f);
			fwrite(&v, 2, 1, f);
			if (fabsf(out[i]) > peak) peak = fabsf(out[i]);
			sum2 += out[i] * out[i];
		}
		total += (uint32_t)o;
	}
	fseek(f, 0, SEEK_SET);
	uint32_t bytes = total * 2, v32;
	uint16_t v16;
	memcpy(hdr, "RIFF", 4); v32 = 36 + bytes; memcpy(hdr + 4, &v32, 4); memcpy(hdr + 8, "WAVEfmt ", 8);
	v32 = 16; memcpy(hdr + 16, &v32, 4); v16 = 1; memcpy(hdr + 20, &v16, 2); memcpy(hdr + 22, &v16, 2);
	v32 = rate; memcpy(hdr + 24, &v32, 4); v32 = rate * 2; memcpy(hdr + 28, &v32, 4); v16 = 2; memcpy(hdr + 32, &v16, 2);
	v16 = 16; memcpy(hdr + 34, &v16, 2); memcpy(hdr + 36, "data", 4); memcpy(hdr + 40, &bytes, 4);
	fwrite(hdr, 1, 44, f);
	fclose(f);
	printf("jukebox: tune %02x, %d s to %s (peak %.2f, rms %.3f)\n", command, seconds, path, peak, sqrtf(sum2 / (total ? total : 1)));
	return 0;
}

static void log_sound(M92 *m, uint8_t command)
{
	printf("sound %llu %02x\n", (unsigned long long)m->frame_number, command);
}

static void trace_sound(M92 *m, int kind, unsigned value, int64_t when)
{
	static const char *const what[] = { "", "reset held", "reset released", "answer" };
	printf("sound %llu +%lld %s %02x\n", (unsigned long long)m->frame_number, (long long)when, what[kind & 3], value);
}

static int debug_layers = -1;
/* --watch LO-HI[r] [--watch-from FRAME]: every write (r: and read) of work RAM there: the frame, where
 * the program was (exact only with --interp), the address, the byte before and after */
static uint32_t watch_lo, watch_hi;
static bool watch_reads;
static int watch_from, watch_frame;
static void on_watch(M92 *m, uint32_t addr, int write, uint8_t before, uint8_t now)
{
	if (watch_frame < watch_from) return;
	printf("%c %d %05x %05x %02x %02x\n", write ? 'W' : 'R', watch_frame, (unsigned)((m->main.own_sregs[1] << 4) + m->main.prev_ip) & 0xfffff, (unsigned)addr, before, now);
}
/* --poke ADDR=VAL[@FRAME]: a byte put into work RAM before every frame, or before that one */
typedef struct { uint32_t addr; uint8_t val; int frame; } Poke;
static Poke pokes[64];
static int npokes;
static int sprites_frame = -1;            /* --sprites FRAME DIR: every sprite on screen then, as images */
static const char *sprites_dir;

static void dump_sprites(App *a)
{
	M92 *m = a->m;
	char path[1200];
	snprintf(path, sizeof(path), "%s/sprites.txt", sprites_dir);
	FILE *list = fopen(path, "w");
	static uint32_t img[128 * 128];
	for (int offs = 0, k = 0; offs < 0x400; k++) {
		const uint16_t *e = &m->spriteram_buffer[offs];
		int numcols = 1 << ((e[0] >> 11) & 3), numrows = 1 << ((e[0] >> 9) & 3);
		offs += 4 * numcols;
		if (!e[1] && !(e[0] & 0x1ff)) continue;
		unsigned color = e[2] & 0x7f;
		m92_sprite_image(m, e[1], numcols, numrows, (e[2] >> 8) & 1, color, img);
		snprintf(path, sizeof(path), "%s/spr_%03d.ppm", sprites_dir, k);
		FILE *f = fopen(path, "wb");
		if (f) {
			fprintf(f, "P6\n%d %d\n255\n", 16 * numcols, 16 * numrows);
			for (int i = 0; i < 256 * numcols * numrows; i++) { uint8_t rgb[3] = { (uint8_t)(img[i] >> 16), (uint8_t)(img[i] >> 8), (uint8_t)img[i] }; fwrite(rgb, 3, 1, f); }
			fclose(f);
		}
		if (list) fprintf(list, "%03d code %04x color %02x size %dx%d x %d y %d flags %04x\n", k, e[1], color, numcols, numrows, e[3] & 0x1ff, e[0] & 0x1ff, e[2]);
	}
	if (list) {
		/* the sprite palettes as the palette device holds them (xBGR 555), 16 a line */
		for (int c = 0; c < 0x80; c++) {
			fprintf(list, "pal %02x", c);
			for (int k = 0; k < 16; k++) fprintf(list, " %04x", m->palette[c * 16 + k]);
			fputc(10, list);
		}
		fclose(list);
	}
}

static bool headless_practice;
/* HOOK_DEBUG_GROUND: each time the camera comes to rest somewhere new, the wide picture to a file (ground_SCENE_CAMERA.ppm) with
 * the game's map of the ground over it: where a player cannot stand, red; where only the enemies cannot, yellow */
static void debug_ground(App *a, int frame)
{
	static int was = -1, still;
	static bool done[16][256];
	const M92 *m = a->m;
	const int cam = (int16_t)(m->ram[0x64] | m->ram[0x65] << 8), scene = m->ram[0x2e] & 15;
	if (!game_in_stage(m) || !m->nv || !m->nv->margin) return;
	if (cam != was) { was = cam; still = 0; return; }
	if (++still != 90 || done[scene][(cam >> 4) & 255]) return;
	done[scene][(cam >> 4) & 255] = true;
	static uint32_t wide[NV_MAX_W * M92_SCREEN_H], shown[M92_SCREEN_W * M92_SCREEN_H];
	debug_shown(a, shown, 0);
	app_wide_picture(a, shown, wide);
	const int pw = m->nv->pw, mg = (pw - M92_SCREEN_W) / 2;
	const uint32_t seg = (uint32_t)(m->ram[0x3e] | m->ram[0x3f] << 8) << 4;
	for (int y = 64; y < 224; y++)
		for (int x = 0; x < pw; x++) {
			const int X = ng_wide_ground_x(scene, cam, x - mg + 96), Y = 376 - y;
			const unsigned bx = ((unsigned)(cam + X) >> 1 & 0xfc) + ((((unsigned)~Y >> 3) & 0x3f) << 8);
			const uint8_t *vp = &m->vram[(seg + bx + 2) & 0xfffe];   /* (kept in the playfield's attributes) */
			const unsigned v = vp[0] | vp[1] << 8;
			const uint32_t c = v & 0x2000 ? (v & 0x1000 ? 0 : 0xffff00) : 0xff0000;
			uint32_t *d = &wide[y * pw + x];
			if (c && ((x ^ y) & 1)) *d = c;
		}
	char path[1100];
	snprintf(path, sizeof(path), "%s/ground_%02d_%04d.ppm", dump_dir, scene, cam);
	write_ppm(path, wide, pw, M92_SCREEN_H);
	printf("ground %d scene %d cam %d lock %d back %d\n", frame, scene, cam, (int16_t)(m->ram[0xa5da] | m->ram[0xa5db] << 8), (int16_t)(m->ram[0x7e] | m->ram[0x7f] << 8));
}

/* HOOK_DEBUG_COMINGS: each enemy's first and last frame, and where it was then (its X; the arcade's picture is 96 to 415), and
 * the farthest each player has been: does anyone come or go in sight of a wider picture? */
static void debug_comings(const M92 *m, int frame)
{
	static struct { bool here; int x, type; } was[0x100];
	static GameActor act[GAME_MAX_ACTORS];
	bool now[0x100] = { false };
	const int n = game_in_stage(m) ? game_actors(m, act, GAME_MAX_ACTORS) : 0;
	const int cam = (int16_t)(m->ram[0x64] | m->ram[0x65] << 8);
	for (int i = 0; i < n; i++) {
		if (act[i].player >= 0) continue;
		const int s = (int)(act[i].obj >> 8) & 0xff;
		now[s] = true;
		if (!was[s].here) printf("in %d scene %d cam %d slot %d type %d x %d y %d z %d %s\n", frame, m->ram[0x2e], cam, s, act[i].type, act[i].x, act[i].y, act[i].z, act[i].state);
		else if (was[s].x - act[i].x > 40 || act[i].x - was[s].x > 40) printf("jump %d scene %d cam %d slot %d type %d x %d to %d %s\n", frame, m->ram[0x2e], cam, s, act[i].type, was[s].x, act[i].x, act[i].state);
		was[s].x = act[i].x;
		was[s].type = act[i].type;
	}
	for (int s = 0; s < 0x100; s++) {
		if (was[s].here && !now[s] && n) printf("out %d scene %d cam %d slot %d type %d x %d\n", frame, m->ram[0x2e], cam, s, was[s].type, was[s].x);
		was[s].here = now[s];
	}
}

static int run_headless(App *a, int frames, const char *dump)
{
	colors_keep_file();
	if (debug_layers >= 0) a->m->layer_mask = (uint32_t)debug_layers;
	if (watch_hi) m92_watch(a->m, watch_lo, watch_hi, watch_reads, on_watch);
	a->m->no_tunes = headless_no_music != 0;
	if (headless_practice) {
		if (widescreen_arg > 0) a->cfg.widescreen = widescreen_arg >= app_wide_margin(WIDE_16_9) ? WIDE_16_9 : WIDE_16_10;
		if (!practice_begin(a)) { fprintf(stderr, "practice: could not set up\n"); return 1; }
		if (getenv("HOOK_PRACTICE_VALIDATE")) { practice_validate(a); return 0; }
		if (getenv("HOOK_PRACTICE_COMBO")) practice_combo_select(a, atoi(getenv("HOOK_PRACTICE_COMBO")));   /* (tests: the combo tried) */
		if (getenv("HOOK_PRACTICE_RECTEST")) practice_record_toggle(a);   /* (tests: the demo below, recorded) */
		if (getenv("HOOK_PRACTICE_DEMO")) { practice_combo_select(a, atoi(getenv("HOOK_PRACTICE_DEMO"))); practice_demo_start(a); }
	} else {
		if (widescreen_arg > 0) { a->sess.plus.wide = (uint8_t)widescreen_arg; plus_today(&a->sess.plus); plus_clamp(&a->sess.plus); }   /* (and the game's rule with it) */
		if (no_slowdown_arg) a->sess.plus.no_slowdown = 1;
		if (a->sess.plus.on || a->sess.training || a->sess.plus.wide || a->sess.plus.no_slowdown) { plus_install(a->m, a->roms.maincpu, &a->sess.plus); m92_reset(a->m); }
	}
	hiscore_init(a);
	if (export_mame) {
		char why[96];
		int left = 0;
		if (!strcmp(export_mame, "all")) { const int n = mame_export_all(a, &left); printf("exported %d replays to %sreplays/mame (%d left out)\n", n, a->base_dir, left); return 0; }
		if (!mame_export(a, export_mame, why, sizeof(why))) { fprintf(stderr, "%s\n", why); return 1; }
		printf("exported %s to %sreplays/mame\n", export_mame, a->base_dir);
		return 0;
	}
	if (headless_play) {
		if (!replay_play(a, headless_play)) { fprintf(stderr, "cannot play %s\n", headless_play); return 1; }
	} else {
		replay_begin(a);
	}
	uint64_t t0 = SDL_GetPerformanceCounter();
	FILE *wav = wav_path ? fopen(wav_path, "wb") : NULL;
	uint32_t wav_samples = 0;
	if (wav) wav_header(wav, 0);
	FILE *vid = NULL, *vwav = NULL;
	uint32_t vwav_samples = 0;
	if (game_video) {
		char cmd[2400], wp[1200];
		snprintf(cmd, sizeof(cmd), "ffmpeg -hide_banner -loglevel error -y -f rawvideo -pix_fmt bgra -s %dx%d -r 60 -i - "
			"-c:v libx264 -preset veryfast -qp 0 -pix_fmt yuv444p \"%s\"", video_follow ? FOLLOW_W : M92_SCREEN_W, video_follow ? FOLLOW_H : M92_SCREEN_H, game_video);
		vid = _popen(cmd, "wb");
		snprintf(wp, sizeof(wp), "%s.wav", game_video);
		vwav = fopen(wp, "wb");
		if (vwav) wav_header(vwav, 0);
	}
	if (demo_path && !demo_load(demo_path)) { fprintf(stderr, "cannot read %s\n", demo_path); return 1; }
	/* (tests, HOOK_DEBUG_TAKEOVER=N: Play From Here at the replay's frame N; the --demo bot plays on from there) */
	const long takeover_at = getenv("HOOK_DEBUG_TAKEOVER") ? atol(getenv("HOOK_DEBUG_TAKEOVER")) : -1;
	for (int i = 0; i < frames; i++) {
		if (demo_path && demo_done()) break;
		if (headless_play && replay_playing() && (long)a->m->frame_number == takeover_at) replay_take_over(a);
		if (headless_play && replay_playing()) { /* inputs from the replay */ }
		else if (demo_path) demo_frame(a, i + 1);
		else if (script) script_apply(a, i + 1);
		else input_apply(a);
		replay_frame(a);
		watch_frame = i + 1;
		for (int k = 0; k < npokes; k++)
			if (pokes[k].frame < 0 || pokes[k].frame == i + 1) a->m->ram[pokes[k].addr & 0xffff] = pokes[k].val;
		if (widescreen_arg >= 0) app_wide_apply(a, widescreen_arg);
		app_game_frame(a);
		hiscore_update(a, false);
		if (getenv("HOOK_DEBUG_COMINGS")) debug_comings(a->m, i + 1);
		if (getenv("HOOK_DEBUG_GROUND")) debug_ground(a, i + 1);
		if (freeze_check(a, i + 1, dump_dir)) break;
		if (getenv("HOOK_TILE_LOG") && a->m->nv && a->m->nv->drawn_bands) {   /* debug: where on screen each changed tile is */
			static uint8_t prevv[0x10000];
			static int have;
			const NvFrame *f = &a->m->nv->frame;
			const NvRegs *r = &f->band[0].r;
			const uint8_t *v = f->vram[f->band[0].vram];
			if (have)
				for (int layer = 0; layer < 3; layer++) {
					const uint16_t ctl = r->pf_master_control[layer];
					if (ctl & 0x10) continue;
					const int wide = (ctl & 4) != 0, width = wide ? 1024 : 512, cols = wide ? 128 : 64;
					const int dx = wide ? 2 * layer - 256 : 2 * layer;
					const int xs = ((dx - (int)r->pf_control[layer][2]) % width + width) % width;
					const unsigned base = r->pf_vram_base[layer] * 2u;
					for (int t = 0; t < cols * 64; t++) {
						const unsigned o = (base + 4u * (unsigned)t) & 0xffff;
						if (!memcmp(&v[o], &prevv[o], 4)) continue;
						const int tx = (t % cols) * 8;
						int sx = ((tx + xs - M92_VIS_X0) % width + width) % width;   /* screen x of the tile's left edge */
						if (sx >= width - 256) sx -= width;
						printf("T %d %d %d %d %d\n", i + 1, layer, sx, (t / cols) * 8, (int)r->pf_control[layer][2]);
					}
				}
			memcpy(prevv, v, sizeof(prevv));
			have = 1;
		}
		if (getenv("HOOK_ACTOR_LOG")) {   /* debug: every object that runs the actors' code: slot, kind, x, depth, height, state */
			const uint8_t *r = a->m->ram;
			const uint32_t code = game_actor_code(a->m->rom);
			for (unsigned o = 0x300; o < 0x9000; o += 0x100) {
				if ((uint32_t)(r[o] | r[o + 1] << 8 | r[o + 2] << 16 | r[o + 3] << 24) != code) continue;
				char st[7];
				for (int k = 0; k < 6; k++) st[k] = (char)(r[o + 0xa + (k ^ 1)] >= 32 && r[o + 0xa + (k ^ 1)] < 127 ? r[o + 0xa + (k ^ 1)] : '.');
				st[6] = 0;
				printf("A %d %04x %d %d %d %d %s %d\n", i + 1, o, r[o + 0x5a] | r[o + 0x5b] << 8, (int16_t)(r[o + 0x22] | r[o + 0x23] << 8) - 96,
					(int16_t)(r[o + 0x26] | r[o + 0x27] << 8), (int16_t)(r[o + 0x2a] | r[o + 0x2b] << 8), st, r[0x64] | r[0x65] << 8);
			}
		}
		if (filter_arg > 0 || hires_text_arg) { int hw, hh; hires_picture(a, a->m->frame_rgb, filter_scale_arg ? filter_scale_arg : 4, &hw, &hh); }   /* (as a player would have it: its cost shows in the speed) */
		if (i + 1 == sprites_frame) dump_sprites(a);
		const int debug_show = getenv("HOOK_DEBUG_SHOW") ? atoi(getenv("HOOK_DEBUG_SHOW")) : 0;
		if (debug_show & GSHOW_HEALTH) { a->frames_run = (uint64_t)i + 1; foe_bar_track(a); }   /* (debug: Enemy Health) */
		for (int k = 0; k < ndump; k++)
			if (dump_list[k] == i + 1) {
				char path[1100];
				snprintf(path, sizeof(path), "%s/hook_%d.ppm", dump_dir, i + 1);
				if (practice_on()) {   /* (Practice: with its panels, as the game shows them) */
					static uint32_t shown[M92_SCREEN_W * M92_SCREEN_H];
					memcpy(shown, a->m->frame_rgb, sizeof(shown));
					if (app_show(a)) game_draw_overlay(a->m, shown, app_show(a));
					practice_art_draw(a, shown, NULL);
					write_ppm(path, shown, M92_SCREEN_W, M92_SCREEN_H);
				} else if (getenv("HOOK_DEBUG_SHOW")) {   /* debug: with the training overlay (its flags, as a number) */
					static uint32_t shown[M92_SCREEN_W * M92_SCREEN_H];
					debug_shown(a, shown, debug_show);
					write_ppm(path, shown, M92_SCREEN_W, M92_SCREEN_H);
				} else
				write_ppm(path, a->m->frame_rgb, M92_SCREEN_W, M92_SCREEN_H);
				if (a->m->nv && a->m->nv->margin && a->m->renderer != M92_RENDER_BOARD) {
					/* widescreen: the whole picture, the board's (as shown) in the middle */
					static uint32_t wide[NV_MAX_W * M92_SCREEN_H];
					const NvVideo *v = a->m->nv;
					static uint32_t shown[M92_SCREEN_W * M92_SCREEN_H];   /* (with what is drawn over it, as a player sees it) */
					debug_shown(a, shown, debug_show);
					app_wide_picture(a, shown, wide);
					snprintf(path, sizeof(path), "%s/hook_%d_wide.ppm", dump_dir, i + 1);
					write_ppm(path, wide, v->pw, M92_SCREEN_H);
				}
				if (filter_arg > 0 || hires_text_arg) {
					int hw, hh;
					const uint32_t *hi = hires_picture(a, NULL, filter_scale_arg ? filter_scale_arg : 4, &hw, &hh);
					snprintf(path, sizeof(path), "%s/hook_%d_hi.ppm", dump_dir, i + 1);
					if (hi) write_ppm(path, hi, hw, hh);
				}
				if (getenv("HOOK_NV_DUMP") && a->m->nv) {   /* debug (tools/edges.py): the native renderer's frame, as data */
					const NvFrame *f = &a->m->nv->frame;
					const int nb = a->m->nv->drawn_bands;   /* (the frame shown: reset for the next one, its bands still in place) */
					int nvr = 0;
					for (int b = 0; b < nb; b++) if (f->band[b].vram + 1 > nvr) nvr = f->band[b].vram + 1;
					snprintf(path, sizeof(path), "%s/nv_%d.json", dump_dir, i + 1);
					FILE *jf = fopen(path, "w");
					if (jf) {
						fprintf(jf, "{\"camera\": %d, \"scene\": %d, \"bands\": [", (int16_t)(a->m->ram[0x64] | (a->m->ram[0x65] << 8)), a->m->ram[0x2e]);
						for (int b = 0; b < nb; b++) {
							const NvRegs *r = &f->band[b].r;
							fprintf(jf, "%s\n {\"y0\": %d, \"y1\": %d, \"vram\": %d, \"base\": [%u, %u, %u], \"master\": [%u, %u, %u], \"videocontrol\": %u, \"mask\": %u, \"control\": [",
								b ? "," : "", f->band[b].y0, f->band[b].y1, f->band[b].vram, r->pf_vram_base[0], r->pf_vram_base[1], r->pf_vram_base[2],
								r->pf_master_control[0], r->pf_master_control[1], r->pf_master_control[2], r->videocontrol, r->layer_mask);
							for (int l = 0; l < 3; l++) fprintf(jf, "%s[%u, %u, %u, %u]", l ? ", " : "", r->pf_control[l][0], r->pf_control[l][1], r->pf_control[l][2], r->pf_control[l][3]);
							fprintf(jf, "]}");
						}
						fprintf(jf, "]}\n");
						fclose(jf);
					}
					for (int k2 = 0; k2 < nvr; k2++) {
						snprintf(path, sizeof(path), "%s/nv_%d_vram%d.bin", dump_dir, i + 1, k2);
						FILE *vf = fopen(path, "wb");
						if (vf) { fwrite(f->vram[k2], 1, sizeof(f->vram[k2]), vf); fclose(vf); }
					}
					snprintf(path, sizeof(path), "%s/tiles.bin", dump_dir);   /* (the tiles' pens, a byte each: made from the ROM, never kept) */
					FILE *tf = fopen(path, "rb");
					if (tf) fclose(tf);
					else if ((tf = fopen(path, "wb")) != NULL) { fwrite(m92_tile(a->m, 0), 64, 0x8000, tf); fclose(tf); }
				}
				if (getenv("HOOK_PF_DUMP")) {   /* debug: the three playfields, whole */
					static uint32_t pf[1024 * 512];
					for (int l = 0; l < 3; l++) {
						int w = m92_playfield_image(a->m, l, pf);
						snprintf(path, sizeof(path), "%s/pf%d_%d.ppm", dump_dir, l, i + 1);
						write_ppm(path, pf, w, 512);
					}
				}
				snprintf(path, sizeof(path), "%s/ram_%d.bin", dump_dir, i + 1);
				FILE *rf = fopen(path, "wb");
				if (rf) { fwrite(a->m->ram, 1, sizeof(a->m->ram), rf); fclose(rf); }
				snprintf(path, sizeof(path), "%s/pal_%d.bin", dump_dir, i + 1);   /* the palette (0x2000 words, xBGR 555) */
				rf = fopen(path, "wb");
				if (rf) { fwrite(a->m->palette, 2, 0x2000, rf); fclose(rf); }
				snprintf(path, sizeof(path), "%s/idx_%d.bin", dump_dir, i + 1);   /* each dot's palette entry (320x240 words) */
				rf = fopen(path, "wb");
				if (rf) { fwrite(a->m->frame_index, 2, M92_SCREEN_W * M92_SCREEN_H, rf); fclose(rf); }
			}
		/* the closer view's left edge: after player 1 (its object's place across the screen, less the 96 the sprites are drawn at), gently */
		static float follow_x = -1;
		if (video_follow) {
			float want = (float)((int16_t)(a->m->ram[0x8522] | (a->m->ram[0x8523] << 8)) - 96) - FOLLOW_W / 2.0f;
			if (want < 0) want = 0;
			if (want > M92_SCREEN_W - FOLLOW_W) want = (float)(M92_SCREEN_W - FOLLOW_W);
			follow_x = follow_x < 0 ? want : follow_x + (want - follow_x) * 0.12f;
		}
		const bool rec = vid && (!demo_path || demo_recording());
		if (rec) {
			/* the picture as a player would have it: with what Plus and the display options draw over it */
			static uint32_t shown[M92_SCREEN_W * M92_SCREEN_H];
			memcpy(shown, a->m->frame_rgb, sizeof(shown));
			if (getenv("HOOK_DEBUG_SHOW")) game_draw_overlay(a->m, shown, atoi(getenv("HOOK_DEBUG_SHOW")));
			int rn = 0, left = a->sess.plus.on ? plus_rally(a->m, &rn) : 0;
			if (left && (left > 40 || (left & 4))) {
				char t[32];
				snprintf(t, sizeof(t), "TEAM RALLY X%d", rn);
				if (video_follow) overlay_text(shown, M92_SCREEN_W, M92_SCREEN_H, (int)follow_x + (FOLLOW_W - 6 * (int)strlen(t)) / 2, FOLLOW_Y + 6, t, 0xffe040);
				else overlay_text(shown, M92_SCREEN_W, M92_SCREEN_H, (M92_SCREEN_W - 6 * (int)strlen(t)) / 2, 40, t, 0xffe040);
			}
			if (video_follow) plus_marks(a, shown, (int)follow_x + 6, FOLLOW_Y + 150, 70, (int)follow_x + FOLLOW_W / 2, FOLLOW_Y + 18, false, false);
			else plus_marks(a, shown, 25, PLUS_BAR_Y, 80, M92_SCREEN_W / 2, practice_on() ? 88 : 52, true, false);   /* (a video is 4:3 always) */
			colors_draw(a, shown);
			for (int q = 0; q < M92_SCREEN_W * M92_SCREEN_H; q++) shown[q] |= 0xff000000u;
			if (video_follow) {
				const int fx = (int)(follow_x + 0.5f);
				for (int y = 0; y < FOLLOW_H; y++) fwrite(&shown[(FOLLOW_Y + y) * M92_SCREEN_W + fx], 4, FOLLOW_W, vid);
			} else
			fwrite(shown, 4, M92_SCREEN_W * M92_SCREEN_H, vid);
			demo_recorded();
		}
		float tmp[4096];
		size_t n;
		while ((n = m92_sound_take(a->snd, tmp, 4096)) > 0) {
			if (!wav && !(rec && vwav)) continue;
			for (size_t k = 0; k < n; k++) {
				float v = tmp[k] * 32767.0f;
				int16_t s16 = (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
				if (wav) fwrite(&s16, 2, 1, wav);
				if (rec && vwav) fwrite(&s16, 2, 1, vwav);
			}
			if (wav) wav_samples += (uint32_t)n;
			if (rec && vwav) vwav_samples += (uint32_t)n;
		}
	}
	if (vid) _pclose(vid);
	if (vwav) { fseek(vwav, 0, SEEK_SET); wav_header(vwav, vwav_samples); fclose(vwav); }
	if (wav) { fseek(wav, 0, SEEK_SET); wav_header(wav, wav_samples); fclose(wav); }
	double secs = (double)(SDL_GetPerformanceCounter() - t0) / (double)SDL_GetPerformanceFrequency();
	printf("%d frames in %.2f s (%.0f fps); main: %llu cycles, %llu interpreted; sound: %llu cycles, %llu interpreted\n",
		frames, secs, frames / secs,
		(unsigned long long)a->m->main.total_cycles, (unsigned long long)a->m->main.interp_steps,
		(unsigned long long)a->snd->cpu.total_cycles, (unsigned long long)a->snd->cpu.interp_steps);
	if (dump) write_ppm(dump, a->m->frame_rgb, M92_SCREEN_W, M92_SCREEN_H);
	if (dump_mem) {
		FILE *f = fopen(dump_mem, "wb");
		if (f) {
			fwrite(a->m->ram, 1, sizeof(a->m->ram), f);
			fwrite(a->m->vram, 1, sizeof(a->m->vram), f);
			fwrite(a->m->spriteram, 1, sizeof(a->m->spriteram), f);
			fwrite(a->m->palette, 1, sizeof(a->m->palette), f);
			fwrite(a->m->mod, 1, sizeof(a->m->mod), f);
			fclose(f);
		}
	}
	if (headless_record) {
		char name[64];
		if (replay_save(a, name, sizeof(name))) printf("replay saved: replays/%s\n", name);
	}
	coverage_write(a);
	if (a->m->renderer == M92_RENDER_COMPARE && a->m->nv) {
		const NvVideo *v = a->m->nv;
		printf("renderer compare: %llu frames, %llu differ", (unsigned long long)v->frames_compared, (unsigned long long)v->frames_differing);
		if (v->frames_differing) printf(" (first: frame %llu; at most %u pixels)", (unsigned long long)v->first_differing, v->worst_pixels);
		printf("; up to %u bands a frame\n", v->most_bands);
		if (v->frames_differing || !v->frames_compared) return 3;
	}
	if (a->snd->cmp) {
		char line[512];
		m92_sound_compare_report(a->snd, line, sizeof(line));
		printf("%s\n", line);
		/* The two cannot agree to the last cycle: the board's program takes its interrupts an instruction or two
		 * late, and a command or a long tick within a few microseconds of a tick can fall to either side of it on
		 * each (in the attract, a frame in a thousand). A routine done wrong shows in most frames. */
		const M92SoundCompare *c = a->snd->cmp;
		if (!c->frames_checked || c->frames_differing * 100 > c->frames_checked ||
			c->ym_differing * 100 > c->ym_writes / 10 || c->ga_differing * 100 > c->ga_writes) return 3;
	}
	return 0;
}

int main(int argc, char **argv)
{
	App *a = &app;
	int headless = 0, frames = 600;
	const char *chip_dump = NULL, *video_path = NULL;
	double video_secs = 0;
	const char *juke_path = NULL, *title_path = NULL;
	int juke_secs = 60, juke_cmd = 0x0b;
	const char *dump = NULL;
	char ini[1100];
	settings_defaults(&a->cfg);
	SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
	if (SDL_Init(SDL_INIT_TIMER | SDL_INIT_EVENTS) != 0) {
		fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
		return 1;
	}
	find_base_dir(a);
	crash_install(a);
	path_join(ini, sizeof(ini), a->base_dir, "hook.ini");
	settings_load(&a->cfg, ini);
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--rom") && i + 1 < argc) { snprintf(a->cfg.rom_path, sizeof(a->cfg.rom_path), "%s", argv[++i]); rom_explicit = 1; }
		else if (!strcmp(argv[i], "--interp")) a->cfg.recompiled = 0;
		else if (!strcmp(argv[i], "--headless")) headless = 1;
		else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--dump") && i + 1 < argc) dump = argv[++i];
		else if (!strcmp(argv[i], "--dump-frames") && i + 1 < argc) {
			/* "first-last" or "a,b,c" */
			const char *spec = argv[++i];
			int lo, hi;
			if (sscanf(spec, "%d-%d", &lo, &hi) == 2) { for (int f = lo; f <= hi && ndump < 4096; f++) dump_list[ndump++] = f; }
			else for (const char *q = spec; *q && ndump < 4096; ) { dump_list[ndump++] = atoi(q); q = strchr(q, ','); if (!q) break; q++; }
		}
		else if (!strcmp(argv[i], "--dump-dir") && i + 1 < argc) dump_dir = argv[++i];
		else if (!strcmp(argv[i], "--dump-mem") && i + 1 < argc) dump_mem = argv[++i];
		else if (!strcmp(argv[i], "--wav") && i + 1 < argc) wav_path = argv[++i];
		else if (!strcmp(argv[i], "--sound-dir") && i + 1 < argc) sound_dir_arg = argv[++i];
		else if (!strcmp(argv[i], "--widescreen") && i + 1 < argc) widescreen_arg = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--no-slowdown")) no_slowdown_arg = 1;
		else if (!strcmp(argv[i], "--hires-text")) { a->cfg.hires_text = 1; hires_text_arg = 1; }
		else if (!strcmp(argv[i], "--inputs") && i + 1 < argc) load_script(argv[++i]);
		else if (!strcmp(argv[i], "--record")) headless_record = 1;
		else if (!strcmp(argv[i], "--demo") && i + 1 < argc) demo_path = argv[++i];
		else if (!strcmp(argv[i], "--video") && i + 1 < argc) game_video = argv[++i];
		else if (!strcmp(argv[i], "--video-follow")) video_follow = 1;
		else if (!strcmp(argv[i], "--no-music")) headless_no_music = 1;   /* the game's effects without its tunes (for a recording with other music) */
		else if (!strcmp(argv[i], "--jukebox-wav") && i + 1 < argc) {
			juke_path = argv[++i];
			if (i + 1 < argc && argv[i + 1][0] != '-') juke_secs = atoi(argv[++i]);
			if (i + 1 < argc && argv[i + 1][0] != '-') juke_cmd = (int)strtol(argv[++i], NULL, 16);
		}
		else if (!strcmp(argv[i], "--title-video") && i + 2 < argc) {   /* FILE.mkv SECONDS: the title screen, recorded */
			video_path = argv[++i];
			video_secs = atof(argv[++i]);
		}
		else if (!strcmp(argv[i], "--title-wav") && i + 1 < argc) {
			title_path = argv[++i];
		}
		else if (!strcmp(argv[i], "--sprites") && i + 2 < argc) { sprites_frame = atoi(argv[++i]); sprites_dir = argv[++i]; }
		else if (!strcmp(argv[i], "--renderer") && i + 1 < argc) {
			const char *r = argv[++i];
			renderer_arg = !strcmp(r, "board") ? M92_RENDER_BOARD : !strcmp(r, "native") ? M92_RENDER_NATIVE : !strcmp(r, "compare") ? M92_RENDER_COMPARE : -1;
			if (renderer_arg < 0) { fprintf(stderr, "--renderer: board, native or compare\n"); return 2; }
		}
		else if (!strcmp(argv[i], "--filter") && i + 1 < argc) {   /* off|sharp|soft [SCALE]: this run only; --dump-frames writes hook_N_hi.ppm too */
			const char *f = argv[++i];
			a->cfg.filter = !strcmp(f, "sharp") ? HIRES_SHARP : !strcmp(f, "soft") ? HIRES_SOFT : HIRES_OFF;
			filter_arg = a->cfg.filter;
			if (i + 1 < argc && argv[i + 1][0] >= '2' && argv[i + 1][0] <= '4' && !argv[i + 1][1]) filter_scale_arg = argv[++i][0] - '0';
		}
		else if (!strcmp(argv[i], "--sound") && i + 1 < argc) {
			const char *r = argv[++i];
			sound_arg = !strcmp(r, "board") ? M92_SOUND_BOARD : !strcmp(r, "native") ? M92_SOUND_NATIVE : !strcmp(r, "compare") ? M92_SOUND_COMPARE : -1;
			if (sound_arg < 0) { fprintf(stderr, "--sound: board, native or compare\n"); return 2; }
		}
		else if (!strcmp(argv[i], "--render-split") && i + 1 < argc) render_split_arg = atoi(argv[++i]);   /* tests: many bands a frame */
		else if (!strcmp(argv[i], "--layers") && i + 1 < argc) debug_layers = (int)strtol(argv[++i], NULL, 16);   /* bits 0-2 playfields, 3 sprites */
		else if (!strcmp(argv[i], "--chip-dump") && i + 1 < argc) {   /* FILE [SECONDS] [TUNE]: the chips' writes, as text */
			chip_dump = argv[++i];
			if (i + 1 < argc && argv[i + 1][0] != '-') juke_secs = atoi(argv[++i]);
			if (i + 1 < argc && argv[i + 1][0] != '-') juke_cmd = (int)strtol(argv[++i], NULL, 16);
		}
		else if (!strcmp(argv[i], "--watch") && i + 1 < argc) {
			unsigned lo = 0, hi = 0;
			const char *spec = argv[++i];
			if (sscanf(spec, "%x-%x", &lo, &hi) < 2) hi = lo;
			watch_lo = lo; watch_hi = hi; watch_reads = strchr(spec, 'r') != NULL;
		}
		else if (!strcmp(argv[i], "--watch-from") && i + 1 < argc) watch_from = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--poke") && i + 1 < argc && npokes < 64) {
			unsigned ad = 0, v = 0;
			int fr = -1;
			if (sscanf(argv[++i], "%x=%x@%d", &ad, &v, &fr) >= 2) { pokes[npokes].addr = ad; pokes[npokes].val = (uint8_t)v; pokes[npokes].frame = fr; npokes++; }
		}
		else if (!strcmp(argv[i], "--plus") && i + 1 < argc) {
			/* the Plus rules for a headless run: "turbo,health,damage,haste,power,moves,team,rush,random[,seed]" (numbers; the
			 * randomizer's bits as plus.h has them, its seed as the menus show it) */
			int v[9] = { 0 };
			char seed_text[16] = "";
			sscanf(argv[++i], "%d,%d,%d,%d,%d,%d,%d,%d,%d,%15s", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], seed_text);
			PlusRules *r = &a->sess.plus;
			memset(r, 0, sizeof(*r));
			r->on = 1; r->turbo = (uint8_t)v[0]; r->enemy_health = (uint8_t)v[1]; r->enemy_damage = (uint8_t)v[2]; r->enemy_haste = (uint8_t)v[3];
			r->player_power = (uint8_t)v[4]; r->moves = (uint8_t)v[5]; r->team = (uint8_t)v[6]; r->boss_rush = (uint8_t)v[7]; r->random = (uint8_t)(v[8] & ~RND_NEW_SEED);
			uint64_t seed = 0;
			if (seed_text[0] && !plus_seed_parse(seed_text, &seed)) { fprintf(stderr, "not a seed: %s\n", seed_text); return 1; }
			plus_set_seed(r, seed);
			plus_today(r);
			plus_clamp(r);
		}
		else if (!strcmp(argv[i], "--practice") && i + 1 < argc) {
			/* (headless, for tests: fighter,scene,moves) */
			PracticeSetup *p = &a->cfg.practice;
			sscanf(argv[++i], "%d,%d,%d", &p->character, &p->scene, &p->moves);
			headless_practice = true;
		}
		else if (!strcmp(argv[i], "--train")) { a->sess.training = true; a->cfg.train_health = a->cfg.train_lives = a->cfg.train_time = 1; }
		else if (!strcmp(argv[i], "--real-health")) a->cfg.train_health = 0;   /* (after --train: health is lost as in a game) */
		else if (!strcmp(argv[i], "--log-sound")) { m92_sound_log = log_sound; m92_sound_trace = trace_sound; }   /* each command to the sound board, its resets and answers */
		else if (!strcmp(argv[i], "--dsw") && i + 1 < argc) a->cfg.dsw = (int)strtol(argv[++i], NULL, 16) & 0xffff;   /* this run only */
		else if (!strcmp(argv[i], "--play-replay") && i + 1 < argc) headless_play = argv[++i];
		else if (!strcmp(argv[i], "--export-mame") && i + 1 < argc) export_mame = argv[++i];
		else if (!strcmp(argv[i], "--music-wav") && i + 1 < argc) {
			const char *out = argv[++i];
			int secs = i + 1 < argc && argv[i + 1][0] != '-' ? atoi(argv[++i]) : 70;
			music_init(a->base_dir, 48000);
			return music_render_wav(out, secs > 0 ? secs : 70) ? 0 : 1;
		}
	}
	a->np = (Netplay *)calloc(1, sizeof(Netplay));
	if (chip_dump) {
		if (!find_rom(a)) { fprintf(stderr, "%s%c", a->rom_error, 10); return 1; }
		ChipLog cl = { 0 };
		if (!chip_capture_begin(a, juke_cmd, juke_secs, &cl)) return 1;
		while (!chip_capture_step(a, 600)) {}
		FILE *f = fopen(chip_dump, "w");
		if (!f) return 1;
		for (int k = 0; k < cl.n; k++) fprintf(f, "%u %d %02x %02x%c", cl.ev[k].t, cl.ev[k].chip, cl.ev[k].reg, cl.ev[k].data, 10);
		fclose(f);
		printf("%d writes%c", cl.n, 10);
		return 0;
	}
	if (getenv("HOOK_SPRITE_SHEET")) {
		/* HOOK_SPRITE_SHEET=file.ppm,first,count,palette_rom: sprite codes first, first+4, ...
		 * as 2x2 tiles, in the 16 colours the program keeps at palette_rom (debugging) */
		char file[600];
		unsigned first = 0, count = 0, pal = 0;
		if (sscanf(getenv("HOOK_SPRITE_SHEET"), "%599[^,],%x,%u,%x", file, &first, &count, &pal) == 4 && find_rom(a)) {
			M92 *m = a->m;
			for (int k = 0; k < 16; k++) m92_palette_write(m, 0x7f0 + k, (uint16_t)(a->roms.maincpu[pal + 2 * k] | a->roms.maincpu[pal + 2 * k + 1] << 8), 0xffff);
			static uint32_t half[16 * 32], sheet[64 * 40 * 32 * 2];
			int W = 34 * 16, H = 34 * (int)((count + 15) / 16);
			for (int i = 0; i < W * H; i++) sheet[i] = 0x404040;
			for (unsigned n = 0; n < count; n++)
				for (int col = 0; col < 2; col++) {
					m92_sprite_image(m, first + 4 * n + 2u * col, 1, 2, 0, 0x7f, half);
					for (int y = 0; y < 32; y++)
						for (int x = 0; x < 16; x++) {
							uint32_t p = half[y * 16 + x];
							if (p >> 24) sheet[((n / 16) * 34 + y) * W + (n % 16) * 34 + col * 16 + x] = p;
						}
				}
			FILE *f = fopen(file, "wb");
			if (f) {
				fprintf(f, "P6\n%d %d\n255\n", W, H);
				for (int i = 0; i < W * H; i++) { uint8_t rgb[3] = { (uint8_t)(sheet[i] >> 16), (uint8_t)(sheet[i] >> 8), (uint8_t)sheet[i] }; fwrite(rgb, 3, 1, f); }
				fclose(f);
			}
		}
		return 0;
	}
	if (title_path) {
		if (!find_rom(a)) { fprintf(stderr, "%s%c", a->rom_error, 10); return 1; }
		return title_music_wav(a, title_path);
	}
	if (juke_path) {
		if (!find_rom(a)) { fprintf(stderr, "%s\n", a->rom_error); return 1; }
		return jukebox_wav(a, juke_path, juke_secs, juke_cmd);
	}
	if (headless) {
		if (!find_rom(a)) { fprintf(stderr, "%s\n", a->rom_error); return 1; }
		printf("ROM set: %s [%s] %s - %s (from %s)\n", a->roms.info.title, a->roms.info.set, a->roms.info.id_text, a->roms.info.words, a->cfg.rom_path);
		return run_headless(a, frames, dump);
	}

	if (SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
		fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
		return 1;
	}
	char db[1100];
	path_join(db, sizeof(db), a->base_dir, "gamecontrollerdb.txt");
	SDL_GameControllerAddMappingsFromFile(db);
	a->win = SDL_CreateWindow("Hook", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
		M92_SCREEN_W * a->cfg.scale, M92_SCREEN_H * a->cfg.scale, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
	a->ren = SDL_CreateRenderer(a->win, -1, SDL_RENDERER_ACCELERATED | (a->cfg.vsync ? SDL_RENDERER_PRESENTVSYNC : 0));
	if (!a->win || !a->ren) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
	recreate_texture(a);
	if (video_path) {
		if (!find_rom(a)) { fprintf(stderr, "%s%c", a->rom_error, 10); return 1; }
		ui_init(a->base_dir);
		return title_video(a, video_path, video_secs);
	}
	if (!ui_init(a->base_dir))
		fprintf(stderr, "the menu's fonts were not found: put the assets folder beside hook.exe\n");
	a->ui_tex = SDL_CreateTexture(a->ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, UI_W, UI_H);
	SDL_SetTextureBlendMode(a->ui_tex, SDL_BLENDMODE_BLEND);
	SDL_SetTextureScaleMode(a->ui_tex, SDL_ScaleModeLinear);
	apply_window_mode(a);

	find_rom(a);
	input_open_pads(a);
	audio_open(a);
	rewind_init(a);
	hiscore_init(a);
	a->mode = MODE_LAUNCHER;
	launcher_open(a, NULL);
	ra_init(a);
	if (demo_path) {
		/* (tests: the bot of demo.c plays in the window, from the board's reset, under the --plus rules, to be watched) */
		if (!a->m || !demo_load(demo_path)) { fprintf(stderr, "--demo: no ROM set, or cannot read %s\n", demo_path); return 1; }
		a->sess.training = false;
		a->sess.ra = false;
		app_start_local(a);
	}

	const double frame_secs = (double)m92_frame_attos() / 1e18;
	const double freq = (double)SDL_GetPerformanceFrequency();
	double next = (double)SDL_GetPerformanceCounter() / freq;
	double fps_t0 = next;
	int fps_frames = 0;
	a->running = true;
	while (a->running) {
		debug_keys();
		handle_events(a);
		loop_count++;
		bool push_audio = false;
		if (a->mode == MODE_LAUNCHER) {
			/* the title screen and its menus: the game waits until it is started */
			launcher_update(a);
			fps_frames++;
			if (a->mode == MODE_LAUNCHER) {
				chicken_sounds_update(a);
				if (app_preparing(a)) {
					/* the ROM set is new here: what is taken from it, before anything else */
					prepare_step(a, 0.014);
					music_use_remix(false);
				} else if (!menu_theme_update(a)) {
					/* the board is free: the pictures, about 5 ms a frame */
					const Uint64 t0 = SDL_GetPerformanceCounter(), budget = SDL_GetPerformanceFrequency() / 200;
					while (art_update(a, 1) && SDL_GetPerformanceCounter() - t0 < budget) {}
				}
			} else {
				title_music_abort(a);
				game_sounds_abort(a);
				art_abort(a);
			}
		} else if (a->mode == MODE_NETGAME) {
			bool shown = np_tick(a->np, a->menu_open ? 0 : input_player_bits(a, 0));
			/* turbo: now and then a second frame of the game to this one of the display */
			if (a->np->phase == NP_PLAYING && plus_frames(&a->sess.plus, a->tick++) > 1)
				shown |= np_tick(a->np, a->menu_open ? 0 : input_player_bits(a, 0));
			net_looks(a);
			if (a->np->phase == NP_ENDED) {
				char why[300];
				snprintf(why, sizeof(why), "THE ONLINE GAME ENDED: %s", a->np->end_reason);
				a->np->phase = NP_OFF;
				app_to_launcher(a, why);
			} else if (shown) {
				push_audio = true;
				fps_frames++;
			}
		} else {
			replay_bar_tick(a);
			int runs = 0;
			if (a->rewinding) {
				if (rewind_pop(a)) { runs = 1; replay_trim((uint32_t)a->m->frame_number); }
			} else if ((!a->paused && !a->menu_open) || a->step_frame) {
				runs = a->fast_forward ? 6 : a->step_frame ? 1 : plus_frames(&a->sess.plus, a->tick++);
			}
			a->step_frame = false;
			for (int i = 0; i < runs; i++) {
				if (demo_path && !a->sess.ra && !replay_playing() && !demo_done()) demo_frame(a, (int)a->m->frame_number + 1);   /* (tests: the bot) */
				else if (!replay_playing()) input_apply(a);
				replay_frame(a);   /* after a rewind the recording was trimmed to this frame */
				app_game_frame(a);
				if (demo_path) freeze_check(a, (int)a->m->frame_number, a->base_dir);   /* (HOOK_DEBUG_FREEZE: logged; the window goes on) */
				if (!a->rewinding) {
					hiscore_update(a, !replay_playing() && !replay_taken() && !a->sess.training);   /* (a replay taken over: its tables were the replay's) */
					rewind_push(a);
					replay_bar_after_frame(a);
				}
				a->frames_run++;
				fps_frames++;
				if (app_show(a) & GSHOW_HEALTH) foe_bar_track(a);   /* (Enemy Health: who hit whom) */
			}
			push_audio = runs && !a->fast_forward && !a->rewinding;
		}
		ra_update(a);
		/* the menus' music plays on the title screen only, and fades */
		music_set_playing(a->mode == MODE_LAUNCHER && a->cfg.music_volume > 0);
		if (push_audio) audio_push(a);
		else {
			if (a->snd) {
				float tmp[4096];
				while (m92_sound_take(a->snd, tmp, 4096) > 0) {}
			}
			audio_push_idle(a);
		}
		/* the pointer where it is useful */
		static int cursor = -1;
		int want_cursor = a->mode == MODE_LAUNCHER || a->menu_open || replay_bar_visible();
		if (want_cursor != cursor) { SDL_ShowCursor(want_cursor ? SDL_ENABLE : SDL_DISABLE); cursor = want_cursor; }
		/* (the loading screen: drawn ten times a second, the time between given to the unpacking) */
		if (!(a->mode == MODE_LAUNCHER && app_preparing(a) && loop_count % 6)) present(a);
		/* pacing: the board's own frame rate (60.01 Hz), audio queue as the guide */
		next += frame_secs;
		double now = (double)SDL_GetPerformanceCounter() / freq;
		if (now - next > 0.1 || next - now > 0.1) next = now;
		if (!a->fast_forward) {
			int q = audio_queued_ms(a);
			double wait = next - now;
			if (q > a->cfg.audio_latency_ms * 2 && a->mode != MODE_NETGAME) wait += 0.002;
			if (wait > 0.0015) SDL_Delay((Uint32)((wait - 0.001) * 1000));
			while ((double)SDL_GetPerformanceCounter() / freq < next - 0.0002) {}
		}
		if (now - fps_t0 >= 1.0) {
			a->fps = fps_frames / (now - fps_t0);
			fps_frames = 0;
			fps_t0 = now;
		}
	}
	if (a->np) np_leave(a->np);
	ra_shutdown();
	settings_save(&a->cfg, ini);
	coverage_write(a);
	audio_close(a);
	input_close_pads(a);
	SDL_Quit();
	return 0;
}
