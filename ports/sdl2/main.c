/*
 * main.c - Hook (Irem, 1992) recompiled: the SDL2 frontend.
 *
 *   hook [--rom PATH] [--interp] [--headless --frames N [--dump FILE.ppm]]
 *
 * The board (runtime/m92) runs the recompiled main and sound programs; this
 * file owns the window, the frame pacing and the hotkeys.
 */
#include "app.h"
#include "cpu/v33.h"
#include "cpu/v35.h"
#include "hook_sound_decrypt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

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
	if (!init) { init = 1; spec = SDL_getenv("HOOK_DEBUG_KEYS"); }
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

static void present(App *a)
{
	if (a->m) memcpy(screen_buf, a->m->frame_rgb, sizeof(screen_buf));
	else memset(screen_buf, 0, sizeof(screen_buf));
	if (a->mode == MODE_LAUNCHER) launcher_draw(a, screen_buf, M92_SCREEN_W, M92_SCREEN_H);
	if (a->mode == MODE_NETGAME) {
		char t[48];
		snprintf(t, sizeof(t), "%dP  %dMS", a->np->my_slot + 1, np_ping(a->np));
		overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, M92_SCREEN_W - 6 * (int)strlen(t) - 2, M92_SCREEN_H - 10, t, 0x80ff80);
		if (a->np->desynced)
			overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, 2, 12, "OUT OF SYNC WITH THE OTHERS: LEAVE AND HOST AGAIN", 0xff6060);
	}
	if (a->cfg.show_fps) {
		char t[32];
		snprintf(t, sizeof(t), "%2.0f FPS", a->fps);
		overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, 2, 2, t, 0xffffff);
	}
	if (a->fast_forward) overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, M92_SCREEN_W - 26, 2, ">>", 0xffff40);
	if (a->rewinding) overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, M92_SCREEN_W - 26, 2, "<<", 0x40ffff);
	if (replay_playing() && ((SDL_GetTicks() / 500) & 1)) overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, 2, M92_SCREEN_H - 20, "REPLAY", 0xff6060);
	if (a->paused && !a->menu_open) overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, 136, 112, "PAUSED", 0xffffff);
	if (a->message[0] && SDL_GetTicks() < a->message_until)
		overlay_text(screen_buf, M92_SCREEN_W, M92_SCREEN_H, 2, M92_SCREEN_H - 10, a->message, 0xffffff);
	if (a->menu_open) menu_draw(a, screen_buf, M92_SCREEN_W, M92_SCREEN_H);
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
	SDL_SetRenderDrawColor(a->ren, 0, 0, 0, 255);
	SDL_RenderClear(a->ren);
	SDL_RenderCopy(a->ren, a->tex, NULL, NULL);
	/* HOOK_DEBUG_SHOT=frame: what the renderer drew, read back, as debug_shot.bmp */
	static long shot_at = -2;
	if (shot_at == -2) { const char *e = SDL_getenv("HOOK_DEBUG_SHOT"); shot_at = e ? atol(e) : -1; }
	if (shot_at >= 0 && (long)loop_count >= shot_at) {
		int ow, oh;
		SDL_GetRendererOutputSize(a->ren, &ow, &oh);
		/* read the whole output: without the logical size, the viewport is the window */
		/* draw this frame's picture again over the whole output and read it back */
		SDL_RenderSetLogicalSize(a->ren, 0, 0);
		SDL_RenderSetViewport(a->ren, NULL);
		SDL_RenderClear(a->ren);
		SDL_RenderCopy(a->ren, a->tex, NULL, NULL);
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
	}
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

static void handle_events(App *a)
{
	SDL_Event e;
	while (SDL_PollEvent(&e)) {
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
		m92_reset(a->m);   /* the attract mode behind the menus */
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

static int run_headless(App *a, int frames, const char *dump)
{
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
		for (int k = 0; k < ndump; k++)
			if (dump_list[k] == i + 1) {
				char path[1100];
				snprintf(path, sizeof(path), "%s/hook_%d.ppm", dump_dir, i + 1);
				write_ppm(path, a->m->frame_rgb, M92_SCREEN_W, M92_SCREEN_H);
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
		else if (!strcmp(argv[i], "--play-replay") && i + 1 < argc) headless_play = argv[++i];
	}
	a->np = (Netplay *)calloc(1, sizeof(Netplay));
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
			launcher_update(a);
			if (a->mode == MODE_LAUNCHER && a->m) {
				/* the attract mode behind the menus, silent */
				uint8_t idle[4] = { 0, 0, 0, 0 };
				input_to_board(a->m, idle);
				a->m->in.dsw = (uint16_t)a->cfg.dsw;
				m92_run_frame(a->m);
				fps_frames++;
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
			} else if (!a->paused || a->step_frame) {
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
		if (push_audio) audio_push(a);
		else if (a->snd) {
			float tmp[4096];
			while (m92_sound_take(a->snd, tmp, 4096) > 0) {}
		}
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
