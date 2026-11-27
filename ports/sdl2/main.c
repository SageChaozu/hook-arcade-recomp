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
#include "ui.h"
#include "theme.h"
#include "art.h"
#include "cpu/v33.h"
#include "cpu/v35.h"
#include "hook_sound_decrypt.h"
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

static App app;
static unsigned long loop_count;   /* display frames since the start (debug hooks) */

/* HOOK_DEBUG_KEYS="frame:key,frame:key": press keys at those display frames
 * (with HOOK_DEBUG_SHOT, a way to look at the screens without a person) */
static void debug_keys(void)
{
	static const char *spec;
	static int init;
	if (!init) {
		/* a copy: on Windows SDL_getenv answers in one shared buffer */
		static char copy[1024];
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
static uint32_t scan_buf[M92_SCREEN_W * M92_SCREEN_H * 2];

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
		SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(a->m->frame_rgb, M92_SCREEN_W, M92_SCREEN_H, 32,
			M92_SCREEN_W * 4, SDL_PIXELFORMAT_ARGB8888);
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
	if (replay_playing()) {
		replay_stop(a);
		hiscore_init(a);   /* the player's own tables again */
	}
	m92_reset(a->m);
	hiscore_reset(a);
	rewind_clear(a);
	replay_begin(a);
}

static void hard_reset(App *a)
{
	app_reset(a);
	app_message(a, "RESET");
}

static void apply_window_mode(App *a)
{
	SDL_SetWindowFullscreen(a->win, a->cfg.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
	if (!a->cfg.fullscreen)
		SDL_SetWindowSize(a->win, M92_SCREEN_W * a->cfg.scale, M92_SCREEN_H * a->cfg.scale);
	SDL_RenderSetIntegerScale(a->ren, a->cfg.integer_scale ? SDL_TRUE : SDL_FALSE);
}

static void recreate_texture(App *a)
{
	if (a->tex) SDL_DestroyTexture(a->tex);
	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, a->cfg.smooth ? "linear" : "nearest");
	int h = a->cfg.scanlines ? M92_SCREEN_H * 2 : M92_SCREEN_H;
	a->tex = SDL_CreateTexture(a->ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, M92_SCREEN_W, h);
	SDL_RenderSetLogicalSize(a->ren, M92_SCREEN_W, M92_SCREEN_H);
}

/* the textures of this frame to the renderer: the game, then the UI over it */
static void draw_layers(App *a, bool game, bool ui)
{
	SDL_SetRenderDrawColor(a->ren, 0, 0, 0, 255);
	SDL_RenderClear(a->ren);
	if (game) SDL_RenderCopy(a->ren, a->tex, NULL, NULL);
	if (ui) SDL_RenderCopy(a->ren, a->ui_tex, NULL, NULL);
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
	SDL_RenderSetLogicalSize(a->ren, M92_SCREEN_W, M92_SCREEN_H);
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

static void present(App *a)
{
	const double t = SDL_GetTicks() / 1000.0;
	UiCanvas *c = ui_canvas();
	const bool launcher = a->mode == MODE_LAUNCHER;
	const bool toast = a->message[0] && SDL_GetTicks() < a->message_until;
	bool ui = false;
	/* the high-resolution layer: the launcher, the menu, messages */
	if (launcher) {
		if (a->menu_open) { ui_scene_draw(c, t, 120); menu_draw(a, c, t); }
		else launcher_draw(a, c, t);
		if (toast && a->menu_open) ui_toast(c, a->message, UI_RGBA(255, 226, 140, 255));
		ui = true;
	} else if (a->menu_open || toast) {
		ui_clear(c, 0);
		if (a->menu_open) menu_draw(a, c, t);
		if (toast) ui_toast(c, a->message, UI_RGBA(255, 226, 140, 255));
		ui = true;
	}
	if (ui) SDL_UpdateTexture(a->ui_tex, NULL, c->px, UI_W * 4);
	if (launcher) {
		/* the game is not running: only the title screen and its menus */
		draw_layers(a, false, true);
		debug_shot(a, false, true);
		SDL_RenderPresent(a->ren);
		return;
	}
	if (a->m) memcpy(screen_buf, a->m->frame_rgb, sizeof(screen_buf));
	else memset(screen_buf, 0, sizeof(screen_buf));
	if (a->mode == MODE_NETGAME) {
		char t2[48];
		snprintf(t2, sizeof(t2), "%dP  %dMS", a->np->my_slot + 1, np_ping(a->np));
		overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, M92_SCREEN_W - 6 * (int)strlen(t2) - 2, M92_SCREEN_H - 10, t2, 0x80ff80);
		if (a->np->desynced)
			overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, 2, 12, "OUT OF SYNC WITH THE OTHERS: LEAVE AND HOST AGAIN", 0xff6060);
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
	const uint32_t *src = screen_buf;
	int h = M92_SCREEN_H;
	if (a->cfg.scanlines) {
		unsigned k = (unsigned)(256 - a->cfg.scanlines * 256 / 100);
		for (int y = 0; y < M92_SCREEN_H; y++) {
			const uint32_t *row = &screen_buf[y * M92_SCREEN_W];
			uint32_t *d0 = &scan_buf[(2 * y) * M92_SCREEN_W], *d1 = d0 + M92_SCREEN_W;
			for (int x = 0; x < M92_SCREEN_W; x++) {
				uint32_t p = row[x];
				d0[x] = p;
				d1[x] = ((((p >> 16) & 0xff) * k >> 8) << 16) | ((((p >> 8) & 0xff) * k >> 8) << 8) | ((p & 0xff) * k >> 8);
			}
		}
		src = scan_buf;
		h *= 2;
	}
	SDL_UpdateTexture(a->tex, NULL, src, M92_SCREEN_W * 4);
	draw_layers(a, true, ui);
	debug_shot(a, true, ui);
	SDL_RenderPresent(a->ren);
	(void)h;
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
		case SDLK_F11: a->cfg.fullscreen = !a->cfg.fullscreen; apply_window_mode(a); break;
		case SDLK_F12: save_screenshot(a); break;
		case SDLK_F1: case SDLK_p: case SDLK_F3: case SDLK_F5: case SDLK_F7: case SDLK_F8:
			app_message(a, "NOT DURING AN ONLINE GAME"); break;
		default: break;
		}
		return;
	}
	switch (k) {
	case SDLK_ESCAPE: menu_open(a); break;
	case SDLK_F1: a->paused = !a->paused; break;
	case SDLK_p: a->paused = !a->paused; break;
	case SDLK_F3: hard_reset(a); break;
	case SDLK_F4: a->cfg.show_fps = !a->cfg.show_fps; break;
	case SDLK_F5: if (state_save_slot(a, a->state_slot)) app_message(a, "SAVED STATE %d", a->state_slot); break;
	case SDLK_F7: if (state_load_slot(a, a->state_slot)) { replay_invalidate(); app_message(a, "LOADED STATE %d", a->state_slot); } else app_message(a, "NO STATE %d", a->state_slot); break;
	case SDLK_F6: a->state_slot = (a->state_slot + (shift ? 9 : 1)) % 10; app_message(a, "STATE SLOT %d", a->state_slot); break;
	case SDLK_F8: a->step_frame = true; a->paused = true; break;
	case SDLK_F11: a->cfg.fullscreen = !a->cfg.fullscreen; apply_window_mode(a); break;
	case SDLK_F12: save_screenshot(a); break;
	default: break;
	}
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
	if (!menus_up(a)) { nav_button = -1; return; }
	if (SDL_GetTicks() < nav_next) return;
	nav_next = SDL_GetTicks() + 110;
	nav_press(nav_button % 100, nav_pad);
}

static void handle_events(App *a)
{
	SDL_Event e;
	nav_repeat(a);
	while (SDL_PollEvent(&e)) {
		if (e.type == SDL_CONTROLLERAXISMOTION) nav_stick(a, &e);
		if (e.type == SDL_CONTROLLERBUTTONDOWN && menus_up(a) && e.cbutton.button >= SDL_CONTROLLER_BUTTON_DPAD_UP &&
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
		if (e.type == SDL_DROPFILE) {
			char path[1024];
			snprintf(path, sizeof(path), "%s", e.drop.file);
			SDL_free(e.drop.file);
			if (a->mode == MODE_LAUNCHER) app_load_rom(a, path);
			else app_message(a, "GO BACK TO THE MAIN MENU TO CHANGE THE ROM SET");
			continue;
		}
		input_handle_device_event(a, &e);
		if (a->menu_open && menu_event(a, &e))
			continue;
		if (a->mode == MODE_LAUNCHER && !a->menu_open && launcher_event(a, &e))
			continue;
		if (e.type == SDL_KEYDOWN && !e.key.repeat) {
			if (e.key.keysym.sym == SDLK_RETURN && (e.key.keysym.mod & KMOD_ALT)) {
				a->cfg.fullscreen = !a->cfg.fullscreen;
				apply_window_mode(a);
			} else {
				hotkey(a, e.key.keysym.sym, (e.key.keysym.mod & KMOD_SHIFT) != 0);
			}
		}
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
static void net_save(void *ctx, uint8_t *out) { m92_state_save(((App *)ctx)->m, out); }
static void net_load(void *ctx, const uint8_t *in) { m92_state_load(((App *)ctx)->m, in); }

static void net_run(void *ctx, const uint8_t inputs[NP_MAX_PLAYERS], bool presented)
{
	App *a = (App *)ctx;
	input_to_board(a->m, inputs);
	m92_run_frame(a->m);
	a->frames_run++;
	if (!presented) {
		/* a frame run again after a correction: its sound was heard already */
		float tmp[4096];
		while (m92_sound_take(a->snd, tmp, 4096) > 0) {}
	}
}

static void net_start(void *ctx, const NpSettings *s)
{
	App *a = (App *)ctx;
	if (replay_playing()) replay_stop(a);
	replay_invalidate();
	m92_reset(a->m);
	rewind_clear(a);
	/* the host's DIP switches and cabinet, the same for everyone (no saved high scores online) */
	a->m->in.dsw = (uint16_t)((s->dsw & ~0x0200) | (s->four_players ? 0 : 0x0200));
}

static void create_machine(App *a)
{
	a->m = (M92 *)calloc(1, sizeof(M92));
	a->snd = m92_sound_create(a->m, a->roms.soundcpu, a->roms.samples, hook_sound_decryption_table);
	a->m->snd = a->snd;
	m92_init(a->m, a->roms.maincpu, a->roms.gfx1, a->roms.gfx2);
	a->m->snd = a->snd;
	v33_use_recompiled = a->cfg.recompiled;
	v35_use_recompiled = a->cfg.recompiled;
	coverage_install(a);
	m92_reset(a->m);
	NpGame g = { a, m92_state_size(), net_save, net_load, net_run, net_start };
	np_init(a->np, &g, a->roms.info.id, a->cfg.player_name);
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
		m92_video_invalidate_gfx();
		m92_reset(a->m);
		a->np->rom_crc = a->roms.info.id;
		np_set_rom_names(a->np, a->roms.info.title, a->roms.info.words);
	}
	a->have_rom = true;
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
	app_reset(a);
	a->mode = MODE_GAME;
	app_message(a, "5: COIN   1: START   ESC: MENU");
}

static int dump_list[4096], ndump;
static const char *dump_dir = ".";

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
static const char *headless_play;    /* --play-replay NAME */

/* the menus' music: the remix of the stage 1 boss tune (theme.c makes it from
 * the ROM set the first time, a little each frame, then keeps it in
 * title_music_cache.bin), or the original jig. True while the remix is still
 * being made (the sound board is in use) */
static bool menu_theme_update(App *a)
{
	bool want = a->have_rom && a->m && a->cfg.menu_theme == 0;
	bool busy = want && title_music_update(a);
	if (!want) title_music_abort(a);
	music_use_remix(want);   /* the jig meanwhile */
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
	launcher_open(a, NULL);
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
	static float mono[48000];
	static int16_t pcm[48000];
	for (int f = 0; f < frames; f++) {
		double t = 1.0 + (double)f / fps;
		const Uint64 d0 = SDL_GetPerformanceCounter();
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

static int debug_layers = -1;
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

static int run_headless(App *a, int frames, const char *dump)
{
	if (debug_layers >= 0) a->m->layer_mask = (uint32_t)debug_layers;
	hiscore_init(a);
	if (headless_play) {
		if (!replay_play(a, headless_play)) { fprintf(stderr, "cannot play %s\n", headless_play); return 1; }
	} else {
		replay_begin(a);
	}
	uint64_t t0 = SDL_GetPerformanceCounter();
	FILE *wav = wav_path ? fopen(wav_path, "wb") : NULL;
	uint32_t wav_samples = 0;
	if (wav) wav_header(wav, 0);
	for (int i = 0; i < frames; i++) {
		if (headless_play) { /* inputs from the replay */ }
		else if (script) script_apply(a, i + 1);
		else input_apply(a);
		replay_frame(a);
		m92_run_frame(a->m);
		hiscore_update(a, false);
		if (i + 1 == sprites_frame) dump_sprites(a);
		for (int k = 0; k < ndump; k++)
			if (dump_list[k] == i + 1) {
				char path[1100];
				snprintf(path, sizeof(path), "%s/hook_%d.ppm", dump_dir, i + 1);
				write_ppm(path, a->m->frame_rgb, M92_SCREEN_W, M92_SCREEN_H);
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
			}
		float tmp[4096];
		size_t n;
		while ((n = m92_sound_take(a->snd, tmp, 4096)) > 0) {
			if (!wav) continue;
			for (size_t k = 0; k < n; k++) {
				float v = tmp[k] * 32767.0f;
				int16_t s16 = (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
				fwrite(&s16, 2, 1, wav);
			}
			wav_samples += (uint32_t)n;
		}
	}
	if (wav) { fseek(wav, 0, SEEK_SET); wav_header(wav, wav_samples); fclose(wav); }
	double secs = (double)(SDL_GetPerformanceCounter() - t0) / (double)SDL_GetPerformanceFrequency();
	printf("%d frames in %.2f s (%.0f fps); main: %llu cycles, %llu interpreted; sound: %llu cycles, %llu interpreted\n",
		frames, secs, frames / secs,
		(unsigned long long)a->m->main.total_cycles, (unsigned long long)a->m->main.interp_steps,
		(unsigned long long)a->snd->cpu.total_cycles, (unsigned long long)a->snd->cpu.interp_steps);
	if (dump) write_ppm(dump, a->m->frame_rgb, M92_SCREEN_W, M92_SCREEN_H);
	if (headless_record) {
		char name[64];
		if (replay_save(a, name, sizeof(name))) printf("replay saved: replays/%s\n", name);
	}
	coverage_write(a);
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
		else if (!strcmp(argv[i], "--wav") && i + 1 < argc) wav_path = argv[++i];
		else if (!strcmp(argv[i], "--inputs") && i + 1 < argc) load_script(argv[++i]);
		else if (!strcmp(argv[i], "--record")) headless_record = 1;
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
		else if (!strcmp(argv[i], "--layers") && i + 1 < argc) debug_layers = (int)strtol(argv[++i], NULL, 16);   /* bits 0-2 playfields, 3 sprites */
		else if (!strcmp(argv[i], "--chip-dump") && i + 1 < argc) {   /* FILE [SECONDS] [TUNE]: the chips' writes, as text */
			chip_dump = argv[++i];
			if (i + 1 < argc && argv[i + 1][0] != '-') juke_secs = atoi(argv[++i]);
			if (i + 1 < argc && argv[i + 1][0] != '-') juke_cmd = (int)strtol(argv[++i], NULL, 16);
		}
		else if (!strcmp(argv[i], "--log-sound")) m92_sound_log = log_sound;   /* each command to the sound board */
		else if (!strcmp(argv[i], "--dsw") && i + 1 < argc) a->cfg.dsw = (int)strtol(argv[++i], NULL, 16) & 0xffff;   /* this run only */
		else if (!strcmp(argv[i], "--play-replay") && i + 1 < argc) headless_play = argv[++i];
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
				if (!menu_theme_update(a)) {
					/* the board is free: the pictures, about 5 ms a frame */
					const Uint64 t0 = SDL_GetPerformanceCounter(), budget = SDL_GetPerformanceFrequency() / 200;
					while (art_update(a, 1) && SDL_GetPerformanceCounter() - t0 < budget) {}
				}
			} else {
				title_music_abort(a);
				art_abort(a);
			}
		} else if (a->mode == MODE_NETGAME) {
			bool shown = np_tick(a->np, a->menu_open ? 0 : input_player_bits(a, 0));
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
			int runs = 0;
			if (a->rewinding) {
				if (rewind_pop(a)) { runs = 1; replay_trim((uint32_t)a->m->frame_number); }
			} else if ((!a->paused && !a->menu_open) || a->step_frame) {
				runs = a->fast_forward ? 6 : 1;
			}
			a->step_frame = false;
			for (int i = 0; i < runs; i++) {
				if (!replay_playing()) input_apply(a);
				replay_frame(a);   /* after a rewind the recording was trimmed to this frame */
				m92_run_frame(a->m);
				if (!a->rewinding) {
					hiscore_update(a, !replay_playing());
					rewind_push(a);
				}
				a->frames_run++;
				fps_frames++;
			}
			push_audio = runs && !a->fast_forward && !a->rewinding;
		}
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
		int want_cursor = a->mode == MODE_LAUNCHER || a->menu_open;
		if (want_cursor != cursor) { SDL_ShowCursor(want_cursor ? SDL_ENABLE : SDL_DISABLE); cursor = want_cursor; }
		present(a);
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
	settings_save(&a->cfg, ini);
	coverage_write(a);
	audio_close(a);
	input_close_pads(a);
	SDL_Quit();
	return 0;
}
