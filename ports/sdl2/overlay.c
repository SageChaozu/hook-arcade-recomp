/*
 * overlay.c - text over the picture (a 5x7 font) and the options menu:
 * states, reset, video, audio, the game's DIP switches and key bindings.
 */
#include "app.h"
#include <stdio.h>
#include <string.h>

/* 5x7 font, ASCII 0x20-0x5F, column-major, bit 0 at the top (the classic glcdfont) */
static const uint8_t font5x7[64][5] = {
	{0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x5F,0x00,0x00},{0x00,0x07,0x00,0x07,0x00},{0x14,0x7F,0x14,0x7F,0x14},
	{0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,0x08,0x64,0x62},{0x36,0x49,0x56,0x20,0x50},{0x00,0x08,0x07,0x03,0x00},
	{0x00,0x1C,0x22,0x41,0x00},{0x00,0x41,0x22,0x1C,0x00},{0x2A,0x1C,0x7F,0x1C,0x2A},{0x08,0x08,0x3E,0x08,0x08},
	{0x00,0x80,0x70,0x30,0x00},{0x08,0x08,0x08,0x08,0x08},{0x00,0x00,0x60,0x60,0x00},{0x20,0x10,0x08,0x04,0x02},
	{0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x72,0x49,0x49,0x49,0x46},{0x21,0x41,0x49,0x4D,0x33},
	{0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x31},{0x41,0x21,0x11,0x09,0x07},
	{0x36,0x49,0x49,0x49,0x36},{0x46,0x49,0x49,0x29,0x1E},{0x00,0x00,0x14,0x00,0x00},{0x00,0x40,0x34,0x00,0x00},
	{0x00,0x08,0x14,0x22,0x41},{0x14,0x14,0x14,0x14,0x14},{0x00,0x41,0x22,0x14,0x08},{0x02,0x01,0x59,0x09,0x06},
	{0x3E,0x41,0x5D,0x59,0x4E},{0x7C,0x12,0x11,0x12,0x7C},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
	{0x7F,0x41,0x41,0x41,0x3E},{0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},{0x3E,0x41,0x41,0x51,0x73},
	{0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},{0x7F,0x08,0x14,0x22,0x41},
	{0x7F,0x40,0x40,0x40,0x40},{0x7F,0x02,0x1C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
	{0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},{0x26,0x49,0x49,0x49,0x32},
	{0x03,0x01,0x7F,0x01,0x03},{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},
	{0x63,0x14,0x08,0x14,0x63},{0x03,0x04,0x78,0x04,0x03},{0x61,0x59,0x49,0x4D,0x43},{0x00,0x7F,0x41,0x41,0x41},
	{0x02,0x04,0x08,0x10,0x20},{0x00,0x41,0x41,0x41,0x7F},{0x04,0x02,0x01,0x02,0x04},{0x40,0x40,0x40,0x40,0x40},
};

void overlay_text(uint32_t *fb, int w, int h, int x, int y, const char *s, uint32_t color)
{
	for (; *s; s++, x += 6) {
		int c = (unsigned char)*s;
		if (c >= 'a' && c <= 'z') c -= 32;
		if (c < 0x20 || c > 0x5f) c = '?';
		const uint8_t *g = font5x7[c - 0x20];
		for (int cx = 0; cx < 5; cx++)
			for (int cy = 0; cy < 8; cy++) {
				int px = x + cx, py = y + cy;
				if (px < 0 || py < 0 || px >= w || py >= h) continue;
				if ((g[cx] >> cy) & 1) fb[py * w + px] = color;
				else if (px + 1 < w && py + 1 < h && cx < 4 && ((g[cx + 1] >> cy) & 0)) fb[py * w + px] = 0;
			}
		/* a one-pixel shadow for legibility */
		for (int cx = 0; cx < 5; cx++)
			for (int cy = 0; cy < 7; cy++)
				if ((g[cx] >> cy) & 1) {
					int px = x + cx + 1, py = y + cy + 1;
					if (px < w && py < h && !((cx + 1 < 5) && ((g[cx + 1] >> (cy + 1)) & 1))) {
						uint32_t *p = &fb[py * w + px];
						if (*p != color) *p = 0;
					}
				}
	}
}

/* ---- the menu ---------------------------------------------------------------------- */
enum { PAGE_MAIN, PAGE_VIDEO, PAGE_AUDIO, PAGE_GAME, PAGE_CONTROLS, PAGE_BIND, PAGE_REPLAYS };
static int page, sel, bind_player, bind_button;
static bool from_launcher;   /* a settings page opened from the launcher: back closes the menu */

enum { MI_RESUME, MI_SAVE, MI_LOAD, MI_SLOT, MI_REPLAYS, MI_VIDEO, MI_AUDIO, MI_GAME, MI_CONTROLS, MI_RESET,
	MI_LAUNCHER, MI_LEAVE, MI_QUIT };
static const char *mi_label[] = { "RESUME", "SAVE STATE", "LOAD STATE", "STATE SLOT", "REPLAYS", "VIDEO", "AUDIO",
	"GAME SETTINGS", "CONTROLS", "RESET THE GAME", "MAIN MENU", "LEAVE THE ONLINE GAME", "QUIT" };

static int main_items(App *a, int *ids)
{
	int n = 0;
	if (a->mode == MODE_NETGAME) {
		/* online: the game keeps running behind the menu; no states, rewind or resets */
		ids[n++] = MI_RESUME; ids[n++] = MI_VIDEO; ids[n++] = MI_AUDIO; ids[n++] = MI_CONTROLS;
		ids[n++] = MI_LEAVE; ids[n++] = MI_QUIT;
		return n;
	}
	ids[n++] = MI_RESUME; ids[n++] = MI_SAVE; ids[n++] = MI_LOAD; ids[n++] = MI_SLOT; ids[n++] = MI_REPLAYS;
	ids[n++] = MI_VIDEO; ids[n++] = MI_AUDIO; ids[n++] = MI_GAME; ids[n++] = MI_CONTROLS; ids[n++] = MI_RESET;
	ids[n++] = MI_LAUNCHER; ids[n++] = MI_QUIT;
	return n;
}

static App *menu_app;
static char rep_names[12][64];
static int rep_count;

typedef struct { const char *label; int value; } Choice;
static const Choice lives_c[] = { {"1", 0x0000}, {"2", 0x0003}, {"3", 0x0002}, {"4", 0x0001} };
static const Choice diff_c[] = { {"VERY EASY", 0x0000}, {"EASY", 0x0008}, {"NORMAL", 0x000c}, {"HARD", 0x0004} };
static const Choice coin_c[] = { {"1 COIN 1 CREDIT", 0xf000}, {"2 COINS 1 CREDIT", 0xe000}, {"3 COINS 1 CREDIT", 0xd000},
	{"1 COIN 2 CREDITS", 0x9000}, {"1 COIN 3 CREDITS", 0x8000}, {"FREE PLAY", 0x0000} };
static const char *btn_label[BTN_COUNT] = { "UP", "DOWN", "LEFT", "RIGHT", "ATTACK", "JUMP", "START", "COIN" };

static int choice_index(const Choice *c, int n, int mask, int dsw)
{
	for (int i = 0; i < n; i++) if ((dsw & mask) == c[i].value) return i;
	return 0;
}

static int items_on_page(void)
{
	switch (page) {
	case PAGE_MAIN: { int ids[16]; return main_items(menu_app, ids); }
	case PAGE_REPLAYS: return 2 + rep_count;
	case PAGE_VIDEO: return 7;
	case PAGE_AUDIO: return 3;
	case PAGE_GAME: return 9;
	case PAGE_CONTROLS: return 5;
	case PAGE_BIND: return BTN_COUNT + 1;
	}
	return 1;
}

void menu_open(App *a)
{
	menu_app = a;
	a->menu_open = true;
	from_launcher = false;
	page = PAGE_MAIN;
	sel = 0;
}

/* the launcher's settings: 0 video, 1 audio, 2 game, 3 controls, 4 replays */
void menu_open_page(App *a, int which)
{
	static const int pages[] = { PAGE_VIDEO, PAGE_AUDIO, PAGE_GAME, PAGE_CONTROLS, PAGE_REPLAYS };
	menu_open(a);
	from_launcher = true;
	page = pages[which];
	sel = 0;
	if (page == PAGE_REPLAYS) rep_count = replay_list(a, rep_names, 12);
}

static void menu_close(App *a) { a->menu_open = false; bind_button = -1; from_launcher = false; }

static void go_main(App *a)
{
	if (from_launcher) { menu_close(a); return; }
	page = PAGE_MAIN;
	sel = 0;
}

static void cycle_choice(App *a, const Choice *c, int n, int mask, int dir)
{
	int i = (choice_index(c, n, mask, a->cfg.dsw) + dir + n) % n;
	a->cfg.dsw = (a->cfg.dsw & ~mask) | c[i].value;
}

/* dir: 0 = activate, -1 / +1 = left / right */
static void menu_act(App *a, int dir)
{
	Settings *s = &a->cfg;
	switch (page) {
	case PAGE_MAIN: {
		int ids[16];
		int n = main_items(a, ids);
		if (sel >= n) break;
		switch (ids[sel]) {
		case MI_RESUME: if (!dir) menu_close(a); break;
		case MI_SAVE: if (!dir && state_save_slot(a, a->state_slot)) { app_message(a, "SAVED STATE %d", a->state_slot); menu_close(a); } break;
		case MI_LOAD: if (!dir) { if (state_load_slot(a, a->state_slot)) { replay_invalidate(); app_message(a, "LOADED STATE %d", a->state_slot); menu_close(a); } else app_message(a, "NO STATE %d", a->state_slot); } break;
		case MI_SLOT: a->state_slot = (a->state_slot + (dir ? dir : 1) + 10) % 10; break;
		case MI_REPLAYS: if (!dir) { page = PAGE_REPLAYS; sel = 0; rep_count = replay_list(a, rep_names, 12); } break;
		case MI_VIDEO: if (!dir) { page = PAGE_VIDEO; sel = 0; } break;
		case MI_AUDIO: if (!dir) { page = PAGE_AUDIO; sel = 0; } break;
		case MI_GAME: if (!dir) { page = PAGE_GAME; sel = 0; } break;
		case MI_CONTROLS: if (!dir) { page = PAGE_CONTROLS; sel = 0; } break;
		case MI_RESET: if (!dir) { app_reset(a); app_message(a, "RESET"); menu_close(a); } break;
		case MI_LAUNCHER: if (!dir) { menu_close(a); app_to_launcher(a, NULL); } break;
		case MI_LEAVE: if (!dir) { menu_close(a); app_leave_online(a); } break;
		case MI_QUIT: if (!dir) a->running = false; break;
		}
		break;
	}
	case PAGE_REPLAYS:
		if (sel == 0) {
			if (dir) break;
			if (replay_playing()) { app_reset(a); menu_close(a); break; }
			if (a->mode != MODE_GAME) { app_message(a, "PLAY A GAME FIRST: IT IS RECORDED AS YOU PLAY"); break; }
			char name[64];
			if (replay_save(a, name, sizeof(name))) { app_message(a, "SAVED %s", name); rep_count = replay_list(a, rep_names, 12); }
			else app_message(a, "NO RECORDING (A STATE WAS LOADED)");
		} else if (sel <= rep_count) {
			if (!dir) {
				if (replay_play(a, rep_names[sel - 1])) { app_message(a, "PLAYING %s", rep_names[sel - 1]); menu_close(a); a->mode = MODE_GAME; }
				else app_message(a, "CANNOT READ %s", rep_names[sel - 1]);
			}
		} else if (!dir) { go_main(a); }
		break;
	case PAGE_VIDEO:
		switch (sel) {
		case 0: s->scale = s->scale + (dir ? dir : 1); if (s->scale < 1) s->scale = 6; if (s->scale > 6) s->scale = 1;
			if (!s->fullscreen) SDL_SetWindowSize(a->win, M92_SCREEN_W * s->scale, M92_SCREEN_H * s->scale); break;
		case 1: s->fullscreen = !s->fullscreen; SDL_SetWindowFullscreen(a->win, s->fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0); break;
		case 2: s->integer_scale = !s->integer_scale; SDL_RenderSetIntegerScale(a->ren, s->integer_scale ? SDL_TRUE : SDL_FALSE); break;
		case 3: s->smooth = !s->smooth; SDL_SetTextureScaleMode(a->tex, s->smooth ? SDL_ScaleModeLinear : SDL_ScaleModeNearest); break;
		case 4: {
			int old = s->scanlines;
			s->scanlines += (dir ? dir : 1) * 25; if (s->scanlines > 100) s->scanlines = 0; if (s->scanlines < 0) s->scanlines = 100;
			if ((old == 0) != (s->scanlines == 0)) {
				SDL_DestroyTexture(a->tex);
				a->tex = SDL_CreateTexture(a->ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, M92_SCREEN_W, s->scanlines ? M92_SCREEN_H * 2 : M92_SCREEN_H);
				SDL_SetTextureScaleMode(a->tex, s->smooth ? SDL_ScaleModeLinear : SDL_ScaleModeNearest);
			}
			break;
		}
		case 5: s->show_fps = !s->show_fps; break;
		case 6: if (!dir) { go_main(a); } break;
		}
		break;
	case PAGE_AUDIO:
		switch (sel) {
		case 0: s->volume += (dir ? dir : 1) * 10; if (s->volume > 100) s->volume = 0; if (s->volume < 0) s->volume = 100; break;
		case 1: s->audio_latency_ms += (dir ? dir : 1) * 20; if (s->audio_latency_ms > 200) s->audio_latency_ms = 40; if (s->audio_latency_ms < 40) s->audio_latency_ms = 200; break;
		case 2: if (!dir) { go_main(a); } break;
		}
		break;
	case PAGE_GAME:
		switch (sel) {
		case 0: cycle_choice(a, lives_c, 4, 0x0003, dir ? dir : 1); break;
		case 1: cycle_choice(a, diff_c, 4, 0x000c, dir ? dir : 1); break;
		case 2: s->dsw ^= 0x0020; break;   /* any button to start */
		case 3: s->dsw ^= 0x0040; break;   /* demo sounds */
		case 4: s->four_players = !s->four_players; break;
		case 5: s->dsw ^= 0x0400; break;   /* coin slots */
		case 6: s->dsw |= 0x0800; cycle_choice(a, coin_c, 6, 0xf000, dir ? dir : 1); break;
		case 7: s->autofire = !s->autofire; break;
		case 8: if (!dir) { go_main(a); } break;
		}
		break;
	case PAGE_CONTROLS:
		if (sel < 4) { if (!dir) { page = PAGE_BIND; bind_player = sel; sel = 0; bind_button = -1; } }
		else if (!dir) { go_main(a); }
		break;
	case PAGE_BIND:
		if (sel < BTN_COUNT) { if (!dir) bind_button = sel; else if (dir < 0) s->keys[bind_player][sel] = SDL_SCANCODE_UNKNOWN; }
		else if (!dir) { page = PAGE_CONTROLS; sel = bind_player; }
		break;
	}
}

static void menu_back(App *a)
{
	if (page == PAGE_MAIN) menu_close(a);
	else if (page == PAGE_BIND) { page = PAGE_CONTROLS; sel = bind_player; }
	else if (page == PAGE_REPLAYS) { go_main(a); }
	else { go_main(a); }
}

bool menu_event(App *a, const SDL_Event *e)
{
	menu_app = a;
	if (e->type == SDL_KEYDOWN) {
		SDL_Scancode sc = e->key.keysym.scancode;
		if (page == PAGE_BIND && bind_button >= 0) {
			if (sc != SDL_SCANCODE_ESCAPE) a->cfg.keys[bind_player][bind_button] = sc;
			bind_button = -1;
			return true;
		}
		switch (sc) {
		case SDL_SCANCODE_UP: sel = (sel + items_on_page() - 1) % items_on_page(); return true;
		case SDL_SCANCODE_DOWN: sel = (sel + 1) % items_on_page(); return true;
		case SDL_SCANCODE_LEFT: menu_act(a, -1); return true;
		case SDL_SCANCODE_RIGHT: menu_act(a, 1); return true;
		case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_Z: menu_act(a, 0); return true;
		case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_X: menu_back(a); return true;
		default: return true;
		}
	}
	if (e->type == SDL_CONTROLLERBUTTONDOWN) {
		switch (e->cbutton.button) {
		case SDL_CONTROLLER_BUTTON_DPAD_UP: sel = (sel + items_on_page() - 1) % items_on_page(); return true;
		case SDL_CONTROLLER_BUTTON_DPAD_DOWN: sel = (sel + 1) % items_on_page(); return true;
		case SDL_CONTROLLER_BUTTON_DPAD_LEFT: menu_act(a, -1); return true;
		case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: menu_act(a, 1); return true;
		case SDL_CONTROLLER_BUTTON_A: menu_act(a, 0); return true;
		case SDL_CONTROLLER_BUTTON_B: case SDL_CONTROLLER_BUTTON_GUIDE: case SDL_CONTROLLER_BUTTON_START: menu_back(a); return true;
		}
		return true;
	}
	return e->type == SDL_KEYUP || e->type == SDL_TEXTINPUT;
}

static void line(uint32_t *fb, int w, int h, int y, int idx, const char *label, const char *value)
{
	char t[64];
	if (value) snprintf(t, sizeof(t), "%-18s %s", label, value);
	else snprintf(t, sizeof(t), "%s", label);
	overlay_text(fb, w, h, 40, y, t, idx == sel ? 0xffff40 : 0xd0d0d0);
	if (idx == sel) overlay_text(fb, w, h, 30, y, ">", 0xffff40);
}

void menu_draw(App *a, uint32_t *fb, int w, int h)
{
	menu_app = a;
	for (int i = 0; i < w * h; i++) {
		uint32_t p = fb[i];
		fb[i] = ((p >> 2) & 0x3f3f3f) + 0x080808;
	}
	char v[48];
	Settings *s = &a->cfg;
	int y = 30;
	switch (page) {
	case PAGE_MAIN:
		overlay_text(fb, w, h, 40, 14, a->mode == MODE_NETGAME ? "ONLINE GAME (STILL RUNNING)" : "HOOK RECOMPILED " HOOK_VERSION, 0x60ff60);
		{
			int ids[16];
			int n = main_items(a, ids);
			for (int i = 0; i < n; i++) {
				if (ids[i] == MI_SLOT) { snprintf(v, sizeof(v), "< %d >", a->state_slot); line(fb, w, h, y, i, mi_label[ids[i]], v); }
				else line(fb, w, h, y, i, mi_label[ids[i]], NULL);
				y += 12;
			}
			y += 6;
			if (a->mode == MODE_NETGAME) break;
		}
		overlay_text(fb, w, h, 20, y, "F5 SAVE  F7 LOAD  F6 SLOT  F3 RESET", 0x909090); y += 10;
		overlay_text(fb, w, h, 20, y, "TAB FAST  BACKSPACE REWIND  F8 STEP", 0x909090); y += 10;
		overlay_text(fb, w, h, 20, y, "P PAUSE  F11 FULLSCREEN  F12 SHOT", 0x909090); y += 10;
		overlay_text(fb, w, h, 20, y, "F2 TEST MODE  9 SERVICE COIN", 0x909090);
		break;
	case PAGE_VIDEO:
		overlay_text(fb, w, h, 40, 14, "VIDEO", 0x60ff60);
		snprintf(v, sizeof(v), "< %dX >", s->scale); line(fb, w, h, y, 0, "WINDOW SCALE", v); y += 12;
		line(fb, w, h, y, 1, "FULLSCREEN", s->fullscreen ? "ON" : "OFF"); y += 12;
		line(fb, w, h, y, 2, "INTEGER SCALING", s->integer_scale ? "ON" : "OFF"); y += 12;
		line(fb, w, h, y, 3, "SMOOTH FILTER", s->smooth ? "ON" : "OFF"); y += 12;
		snprintf(v, sizeof(v), "< %d%% >", s->scanlines); line(fb, w, h, y, 4, "SCANLINES", s->scanlines ? v : "OFF"); y += 12;
		line(fb, w, h, y, 5, "SHOW FPS", s->show_fps ? "ON" : "OFF"); y += 12;
		line(fb, w, h, y, 6, "BACK", NULL);
		break;
	case PAGE_AUDIO:
		overlay_text(fb, w, h, 40, 14, "AUDIO", 0x60ff60);
		snprintf(v, sizeof(v), "< %d%% >", s->volume); line(fb, w, h, y, 0, "VOLUME", v); y += 12;
		snprintf(v, sizeof(v), "< %d MS >", s->audio_latency_ms); line(fb, w, h, y, 1, "LATENCY", v); y += 12;
		line(fb, w, h, y, 2, "BACK", NULL);
		break;
	case PAGE_GAME:
		overlay_text(fb, w, h, 40, 14, "GAME SETTINGS (DIP SWITCHES)", 0x60ff60);
		line(fb, w, h, y, 0, "LIVES", lives_c[choice_index(lives_c, 4, 3, s->dsw)].label); y += 12;
		line(fb, w, h, y, 1, "DIFFICULTY", diff_c[choice_index(diff_c, 4, 0xc, s->dsw)].label); y += 12;
		line(fb, w, h, y, 2, "ANY BUTTON STARTS", (s->dsw & 0x20) ? "YES" : "NO"); y += 12;
		line(fb, w, h, y, 3, "DEMO SOUNDS", (s->dsw & 0x40) ? "OFF" : "ON"); y += 12;
		line(fb, w, h, y, 4, "CABINET", s->four_players ? "4 PLAYERS" : "2 PLAYERS"); y += 12;
		line(fb, w, h, y, 5, "COIN SLOTS", (s->dsw & 0x400) ? "COMMON" : "SEPARATE"); y += 12;
		line(fb, w, h, y, 6, "COINAGE", coin_c[choice_index(coin_c, 6, 0xf000, s->dsw)].label); y += 12;
		line(fb, w, h, y, 7, "AUTOFIRE (PORT)", s->autofire ? "ON" : "OFF"); y += 12;
		line(fb, w, h, y, 8, "BACK", NULL); y += 20;
		overlay_text(fb, w, h, 20, y, "SOME CHANGES APPLY AFTER A RESET", 0x909090);
		break;
	case PAGE_CONTROLS:
		overlay_text(fb, w, h, 40, 14, "CONTROLS (KEYBOARD)", 0x60ff60);
		for (int p = 0; p < 4; p++) {
			snprintf(v, sizeof(v), "PLAYER %d", p + 1);
			line(fb, w, h, y, p, v, a->pads[p] ? "+ PAD" : NULL); y += 12;
		}
		line(fb, w, h, y, 4, "BACK", NULL); y += 20;
		overlay_text(fb, w, h, 20, y, "PADS: STICK/DPAD, A ATTACK, B JUMP", 0x909090); y += 10;
		overlay_text(fb, w, h, 20, y, "START, BACK COIN, GUIDE MENU", 0x909090);
		break;
	case PAGE_REPLAYS:
		overlay_text(fb, w, h, 40, 14, "REPLAYS", 0x60ff60);
		line(fb, w, h, y, 0, replay_playing() ? "STOP THE REPLAY" : "SAVE THIS GAME", NULL); y += 14;
		for (int i = 0; i < rep_count; i++) {
			/* hook_YYYYMMDD_HHMMSS.rep -> YYYY-MM-DD HH:MM:SS */
			const char *n = rep_names[i];
			char t[40];
			if (strlen(n) >= 20) snprintf(t, sizeof(t), "%.4s-%.2s-%.2s %.2s:%.2s:%.2s", n + 5, n + 9, n + 11, n + 14, n + 16, n + 18);
			else snprintf(t, sizeof(t), "%.30s", n);
			line(fb, w, h, y, 1 + i, t, NULL); y += 11;
		}
		line(fb, w, h, y, 1 + rep_count, "BACK", NULL); y += 16;
		overlay_text(fb, w, h, 20, y, "GAMES ARE RECORDED FROM THE RESET", 0x909090); y += 10;
		overlay_text(fb, w, h, 20, y, "(NOT AFTER A STATE IS LOADED)", 0x909090);
		break;
	case PAGE_BIND:
		snprintf(v, sizeof(v), "PLAYER %d KEYS", bind_player + 1);
		overlay_text(fb, w, h, 40, 14, v, 0x60ff60);
		for (int b = 0; b < BTN_COUNT; b++) {
			SDL_Scancode sc = s->keys[bind_player][b];
			const char *name = (bind_button == b) ? "PRESS A KEY" : (sc ? SDL_GetScancodeName(sc) : "-");
			line(fb, w, h, y, b, btn_label[b], name); y += 12;
		}
		line(fb, w, h, y, BTN_COUNT, "BACK", NULL); y += 20;
		overlay_text(fb, w, h, 20, y, "ENTER: BIND  LEFT: CLEAR", 0x909090);
		break;
	}
}

/* text at 2x, 3x...: titles and game codes */
void overlay_text_scaled(uint32_t *fb, int w, int h, int x, int y, const char *s, uint32_t color, int scale)
{
	for (; *s; s++, x += 6 * scale) {
		int c = (unsigned char)*s;
		if (c >= 'a' && c <= 'z') c -= 32;
		if (c < 0x20 || c > 0x5f) c = '?';
		const uint8_t *g = font5x7[c - 0x20];
		for (int cx = 0; cx < 5; cx++)
			for (int cy = 0; cy < 8; cy++) {
				if (!((g[cx] >> cy) & 1)) continue;
				for (int dy = 0; dy < scale; dy++)
					for (int dx = 0; dx < scale; dx++) {
						int px = x + cx * scale + dx, py = y + cy * scale + dy;
						if (px >= 0 && py >= 0 && px < w && py < h) fb[py * w + px] = color;
						/* a shadow */
						if (px + scale < w && py + scale < h && !((cx + 1 < 5) && ((g[cx + 1] >> cy) & 1)))
							if (fb[(py + scale) * w + px + scale] != color) fb[(py + scale) * w + px + scale] = 0;
					}
			}
	}
}
