/*
 * overlay.c - small text over the game's picture (a 5x7 font), and the
 * options menu on the high-resolution UI: states, reset, video, audio, the
 * game's DIP switches and key bindings.
 */
#include "app.h"
#include "../../runtime/native/ns_replace.h"
#include "ui.h"
#include "ra.h"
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
enum { PAGE_MAIN, PAGE_VIDEO, PAGE_AUDIO, PAGE_GAME, PAGE_CONTROLS, PAGE_BIND, PAGE_REPLAYS, PAGE_TRAIN, PAGE_PRACTICE, PAGE_STATES, PAGE_ACH };
static int page, sel, bind_player, bind_button;
static bool from_launcher;   /* a settings page opened from the launcher: back closes the menu */

enum { MI_RESUME, MI_SAVE, MI_LOAD, MI_SLOT, MI_REPLAYS, MI_VIDEO, MI_AUDIO, MI_GAME, MI_CONTROLS, MI_RESET,
	MI_LAUNCHER, MI_LEAVE, MI_QUIT, MI_TRAIN, MI_PRESET, MI_PCOMBO, MI_PDEMO, MI_PRECORD, MI_PDELETE, MI_POPTS, MI_PSETUP, MI_STATES, MI_ACH };

static int main_items(App *a, int *ids)
{
	int n = 0;
	if (a->mode == MODE_NETGAME) {
		/* online: the game keeps running behind the menu; no states, rewind or resets (Display: drawn for this player only) */
		ids[n++] = MI_RESUME; ids[n++] = MI_TRAIN;
		if (ra_logged_in()) ids[n++] = MI_ACH;
		ids[n++] = MI_VIDEO; ids[n++] = MI_AUDIO; ids[n++] = MI_CONTROLS;
		ids[n++] = MI_LEAVE; ids[n++] = MI_QUIT;
		return n;
	}
	if (practice_on()) {
		/* Practice: its own; no save states or replays (Reset Training is its save state) */
		ids[n++] = MI_RESUME; ids[n++] = MI_PRESET; ids[n++] = MI_PCOMBO; ids[n++] = MI_PDEMO; ids[n++] = MI_PRECORD;
		if (practice_combo_is_mine()) ids[n++] = MI_PDELETE;
		ids[n++] = MI_POPTS; ids[n++] = MI_VIDEO; ids[n++] = MI_AUDIO; ids[n++] = MI_CONTROLS; ids[n++] = MI_PSETUP; ids[n++] = MI_QUIT;
		return n;
	}
	/* (Training & Display: the aids and Training's rules in a Training game, else Display: the aids;
	 * the save states and the replays each a page of their own) */
	/* (a RetroAchievements game: no display aids, and the arcade switches are the set's, so neither page) */
	const bool ra = a->sess.ra && a->mode == MODE_GAME;
	ids[n++] = MI_RESUME;
	if (!ra) ids[n++] = MI_TRAIN;
	if (ra_logged_in()) ids[n++] = MI_ACH;   /* (to look at in any game; earned only in a RetroAchievements one) */
	ids[n++] = MI_STATES; ids[n++] = MI_REPLAYS;
	ids[n++] = MI_VIDEO; ids[n++] = MI_AUDIO;
	if (!ra) ids[n++] = MI_GAME;
	ids[n++] = MI_CONTROLS; ids[n++] = MI_RESET;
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
static const char *btn_label[BTN_COUNT] = { "UP", "DOWN", "LEFT", "RIGHT", "ATTACK", "JUMP", "START", "COIN", "SUPER", "MENU", "RESET", "SAVE", "LOAD" };

static int choice_index(const Choice *c, int n, int mask, int dsw)
{
	for (int i = 0; i < n; i++) if ((dsw & mask) == c[i].value) return i;
	return 0;
}

static int page_items(App *a, UiItem *it, const char **title, const char **help);

/* the settings pages' entries, as their lists have them */
static int listed_items(void)
{
	UiItem it[UI_MAX_ITEMS];
	const char *title, *help;
	return page_items(menu_app, it, &title, &help);
}

static int items_on_page(void)
{
	switch (page) {
	case PAGE_MAIN: { int ids[16]; return main_items(menu_app, ids); }
	case PAGE_REPLAYS: return 3 + rep_count;
	case PAGE_VIDEO: case PAGE_AUDIO: case PAGE_GAME: return listed_items();
	case PAGE_CONTROLS: return 5;
	case PAGE_BIND: return BTN_COUNT + 2;
	case PAGE_TRAIN: return menu_app->sess.training && menu_app->mode == MODE_GAME ? 10 : 5;
	case PAGE_PRACTICE: return 6;
	case PAGE_STATES: return 4;
	case PAGE_ACH: return 1;   /* (the grid keeps its own place: ra_grid_event) */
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
	static const int pages[] = { PAGE_VIDEO, PAGE_AUDIO, PAGE_GAME, PAGE_CONTROLS, PAGE_REPLAYS, PAGE_ACH };
	menu_open(a);
	from_launcher = true;
	page = pages[which];
	sel = 0;
	if (page == PAGE_REPLAYS) rep_count = replay_list(a, rep_names, 12);
	if (page == PAGE_ACH) ra_list_open();
}

static void menu_close(App *a) { a->menu_open = false; bind_button = -1; from_launcher = false; }

bool menu_binding(void) { return menu_app && menu_app->menu_open && page == PAGE_BIND && bind_button >= 0; }

/* a pad's button or trigger, pressed while waiting: it becomes the button's only pad binding */
static void bind_pad(App *a, uint32_t mask)
{
	a->cfg.pad[bind_player][bind_button] = mask;
	bind_button = -1;
	sfx_select();
}

static void go_main(App *a)
{
	if (from_launcher) { menu_close(a); return; }
	/* back on the entry that opened the page */
	static const struct { int page, item; } opened_by[] = { { PAGE_STATES, MI_STATES }, { PAGE_REPLAYS, MI_REPLAYS }, { PAGE_TRAIN, MI_TRAIN },
		{ PAGE_VIDEO, MI_VIDEO }, { PAGE_AUDIO, MI_AUDIO }, { PAGE_GAME, MI_GAME }, { PAGE_CONTROLS, MI_CONTROLS }, { PAGE_PRACTICE, MI_POPTS }, { PAGE_ACH, MI_ACH } };
	int want = -1;
	for (size_t i = 0; i < sizeof(opened_by) / sizeof(opened_by[0]); i++) if (opened_by[i].page == page) want = opened_by[i].item;
	page = PAGE_MAIN;
	sel = 0;
	int ids[16];
	const int n = main_items(a, ids);
	for (int i = 0; i < n; i++) if (ids[i] == want) sel = i;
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
	sfx_select();
	switch (page) {
	case PAGE_MAIN: {
		int ids[16];
		int n = main_items(a, ids);
		if (sel >= n) break;
		switch (ids[sel]) {
		case MI_RESUME: if (!dir) menu_close(a); break;
		case MI_STATES: if (!dir) { page = PAGE_STATES; sel = 0; } break;
		case MI_ACH: if (!dir) { page = PAGE_ACH; sel = 0; ra_list_open(); } break;
		case MI_REPLAYS: if (!dir) { page = PAGE_REPLAYS; sel = 0; rep_count = replay_list(a, rep_names, 12); } break;
		case MI_TRAIN: if (!dir) { page = PAGE_TRAIN; sel = 0; } break;
		case MI_VIDEO: if (!dir) { page = PAGE_VIDEO; sel = 0; } break;
		case MI_AUDIO: if (!dir) { page = PAGE_AUDIO; sel = 0; } break;
		case MI_GAME: if (!dir) { page = PAGE_GAME; sel = 0; } break;
		case MI_CONTROLS: if (!dir) { page = PAGE_CONTROLS; sel = 0; } break;
		case MI_RESET: if (!dir) { app_reset(a); app_message(a, "RESET"); menu_close(a); } break;
		case MI_LAUNCHER: if (!dir) { menu_close(a); app_to_launcher(a, NULL); } break;
		case MI_LEAVE: if (!dir) { menu_close(a); app_leave_online(a); } break;
		case MI_QUIT: if (!dir) a->running = false; break;
		case MI_PRESET: if (!dir) { practice_reset(a); menu_close(a); } break;
		case MI_PCOMBO: {
			const int n2 = practice_combo_count(a), c = practice_current()->combo;
			practice_combo_select(a, ((c + 1 + (dir ? dir : 1)) % (n2 + 1) + n2 + 1) % (n2 + 1) - 1);   /* (-1: none) */
			break;
		}
		case MI_PDEMO:
			if (!dir) {
				if (practice_current()->combo < 0) { app_message(a, "CHOOSE A COMBO FIRST"); break; }
				menu_close(a);
				if (!practice_demo_start(a)) app_message(a, "THE DEMO GETS AS FAR AS STEP %d", practice_demo_found());
			}
			break;
		case MI_PRECORD: if (!dir) { menu_close(a); practice_record_toggle(a); } break;
		case MI_PDELETE: if (!dir && practice_combo_delete(a)) { app_message(a, "COMBO DELETED"); sel = 0; } break;
		case MI_POPTS: if (!dir) { page = PAGE_PRACTICE; sel = 0; } break;
		case MI_PSETUP: if (!dir) { menu_close(a); launcher_open_practice(a); } break;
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
				else app_message(a, "%s", replay_play_error());
			}
		} else if (sel == rep_count + 1) {
			if (dir) break;
			int left = 0;
			const int n = mame_export_all(a, &left);
			if (!n && !left) app_message(a, "NO REPLAYS TO EXPORT: SAVE ONE FIRST");
			else if (left) app_message(a, "EXPORTED %d TO REPLAYS/MAME (%d PLUS, WIDESCREEN OR NO-SLOWDOWN GAME%s LEFT OUT)", n, left, left == 1 ? "" : "S");
			else app_message(a, "EXPORTED %d TO REPLAYS/MAME", n);
		} else if (!dir) { go_main(a); }
		break;
	case PAGE_VIDEO:
		switch (sel) {
		case 0: s->scale = window_scale_next(s->scale, dir ? dir : 1);
			app_window_size(a); break;   /* (the picture's width: wider in widescreen) */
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
		case 5: app_renderer_toggle(a); break;
		case 6: s->filter = (s->filter + (dir < 0 ? HIRES_COUNT - 1 : 1)) % HIRES_COUNT; break;
		case 7: {   /* Auto, 2x, 3x, 4x */
			static const int order[4] = { 0, 2, 3, 4 };
			int k = 0;
			while (k < 3 && order[k] != s->filter_scale) k++;
			s->filter_scale = order[(k + (dir < 0 ? 3 : 1)) % 4];
			break;
		}
		case 8: s->widescreen = (s->widescreen + (dir < 0 ? WIDE_COUNT - 1 : 1)) % WIDE_COUNT;
			if (a->sess.ra && a->mode == MODE_GAME) app_message(a, "4:3 IN A RETROACHIEVEMENTS GAME: FROM THE NEXT OTHER GAME ON");
			else if (a->mode != MODE_LAUNCHER && !s->widescreen != !a->sess.plus.wide)
				app_message(a, s->widescreen ? "ENEMIES COME FROM FURTHER OUT FROM THE NEXT GAME ON" : "ENEMIES COME FROM THE ARCADE'S PLACES FROM THE NEXT GAME ON");
			break;
		case 9: s->hud_edges = !s->hud_edges; break;
		case 10: s->hires_text = !s->hires_text; break;
		case 11: s->show_fps = !s->show_fps; break;
		case 12: s->menu_style = !s->menu_style; break;
		case 13: if (!dir) { go_main(a); } break;
		}
		break;
	case PAGE_AUDIO:
		switch (sel) {
		case 0: s->volume += (dir ? dir : 1) * 10; if (s->volume > 100) s->volume = 0; if (s->volume < 0) s->volume = 100; break;
		case 1: s->music_volume += (dir ? dir : 1) * 10; if (s->music_volume > 100) s->music_volume = 0; if (s->music_volume < 0) s->music_volume = 100; break;
		/* (the menu theme: not offered for now, see config.c) */
		case 2: s->audio_latency_ms += (dir ? dir : 1) * 20; if (s->audio_latency_ms > 200) s->audio_latency_ms = 40; if (s->audio_latency_ms < 40) s->audio_latency_ms = 200; break;
		case 3: app_sound_toggle(a); break;
		case 4: app_music_pack_next(a, dir); break;
		case 5: if (!dir) { go_main(a); } break;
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
		case 8: s->no_slowdown = !s->no_slowdown;
			if (a->mode != MODE_LAUNCHER && !s->no_slowdown != !a->sess.plus.no_slowdown) app_message(a, "FROM THE NEXT GAME ON");
			break;
		case 9: if (!dir) { go_main(a); } break;
		}
		break;
	case PAGE_STATES:
		switch (sel) {
		case 0: if (!dir && state_save_slot(a, a->state_slot)) { app_message(a, "SAVED STATE %d", a->state_slot); menu_close(a); } break;
		case 1: if (!dir) { if (state_load_slot(a, a->state_slot)) { replay_invalidate(); app_message(a, "LOADED STATE %d", a->state_slot); menu_close(a); } else app_message(a, "%s", state_load_error()); } break;
		case 2: a->state_slot = (a->state_slot + (dir ? dir : 1) + 10) % 10; break;
		default: if (!dir) go_main(a); break;
		}
		break;
	case PAGE_ACH:
		(void)dir;
		break;
	case PAGE_PRACTICE: {
		PracticeSetup *p = practice_current();
		switch (sel) {
		case 0: p->inputs = !p->inputs; s->practice.inputs = p->inputs; break;
		case 1: if (p->moves) { p->bar = !p->bar; s->practice.bar = p->bar; } break;
		case 2: s->show ^= GSHOW_BOXES; break;
		case 3: s->show ^= GSHOW_STATE; break;
		default: if (!dir) go_main(a); break;
		}
		break;
	}
	case PAGE_TRAIN: {
		const bool train = a->sess.training && a->mode == MODE_GAME;
		if (!train && sel >= 4) { if (!dir) go_main(a); }   /* (Display: the four aids, back) */
		else if (sel < 4) s->show ^= 1 << sel;   /* GSHOW_BOXES, _HEALTH, _INPUTS, _STATE in this order */
		else if (train && sel == 4) s->train_health = !s->train_health;
		else if (train && sel == 5) s->train_lives = !s->train_lives;
		else if (train && sel == 6) s->train_time = !s->train_time;
		else if (train && sel == 7) s->train_calm = !s->train_calm;
		else if (train && sel == 8) s->train_dummies = !s->train_dummies;
		else if (!dir) go_main(a);
		break;
	}
	case PAGE_CONTROLS:
		if (sel < 4) {
			if (!dir) { page = PAGE_BIND; bind_player = sel; sel = 0; bind_button = -1; }
			else {
				/* Left/Right: this player's controller goes to the next (or previous) of the connected pads, then
				 * "Keyboard"; the player who had that pad gets this player's old one. The selection stays put. */
				SDL_GameController *opt[5];
				int n = 0, cur = 0;
				bool none = false;
				for (int p = 0; p < 4; p++) {
					if (a->pads[p]) opt[n++] = a->pads[p];
					else none = true;
				}
				/* in a fixed order (the order the pads were connected in), not the players' (which this changes) */
				for (int i = 1; i < n; i++)
					for (int j = i; j > 0 && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(opt[j - 1])) >
					                             SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(opt[j])); j--) {
						SDL_GameController *t = opt[j];
						opt[j] = opt[j - 1];
						opt[j - 1] = t;
					}
				if (none) opt[n++] = NULL;
				for (int i = 0; i < n; i++)
					if (opt[i] == a->pads[sel]) cur = i;
				if (n > 1) {
					SDL_GameController *want = opt[(cur + (dir > 0 ? 1 : n - 1)) % n];
					for (int o = 0; o < 4; o++)
						if (o != sel && a->pads[o] == want) {
							a->pads[o] = a->pads[sel];
							a->pads[sel] = want;
							break;
						}
				}
			}
		}
		else if (!dir) { go_main(a); }
		break;
	case PAGE_BIND:
		if (sel < BTN_COUNT) {
			if (!dir) bind_button = sel;
			else if (dir < 0) s->keys[bind_player][sel] = SDL_SCANCODE_UNKNOWN;   /* Left: no key */
			else s->pad[bind_player][sel] = 0;                                    /* Right: no pad button */
		}
		else if (sel == BTN_COUNT) {
			if (!dir) {
				/* this player's keys and pad buttons as they first were */
				Settings d;
				settings_defaults(&d);
				memcpy(s->keys[bind_player], d.keys[bind_player], sizeof(s->keys[bind_player]));
				memcpy(s->pad[bind_player], d.pad[bind_player], sizeof(s->pad[bind_player]));
			}
		}
		else if (!dir) { page = PAGE_CONTROLS; sel = bind_player; }
		break;
	}
}

static void menu_back(App *a)
{
	sfx_back();
	if (page == PAGE_MAIN) menu_close(a);
	else if (page == PAGE_BIND) { page = PAGE_CONTROLS; sel = bind_player; }
	else if (page == PAGE_REPLAYS) { go_main(a); }
	else { go_main(a); }
}

static void menu_move(int d)
{
	int n = items_on_page();
	sel = (sel + n + d) % n;
	sfx_move();
}

bool menu_event(App *a, const SDL_Event *e)
{
	menu_app = a;
	if (page == PAGE_ACH) {
		/* the Achievements page's grid moves by itself (up and down by rows, the filters above) */
		if (e->type == SDL_KEYDOWN && (e->key.keysym.scancode == SDL_SCANCODE_F11 || e->key.keysym.scancode == SDL_SCANCODE_F12)) return false;
		if (e->type == SDL_KEYDOWN || e->type == SDL_CONTROLLERBUTTONDOWN || e->type == SDL_MOUSEMOTION || e->type == SDL_MOUSEBUTTONDOWN || e->type == SDL_MOUSEWHEEL) {
			if (ra_grid_event(a, e)) menu_back(a);
			return true;
		}
	}
	if (e->type == SDL_KEYDOWN) {
		SDL_Scancode sc = e->key.keysym.scancode;
		if (page == PAGE_BIND && bind_button >= 0) {
			if (sc != SDL_SCANCODE_ESCAPE) a->cfg.keys[bind_player][bind_button] = sc;
			bind_button = -1;
			sfx_select();
			return true;
		}
		switch (sc) {
		case SDL_SCANCODE_UP: menu_move(-1); return true;
		case SDL_SCANCODE_DOWN: menu_move(1); return true;
		case SDL_SCANCODE_LEFT: menu_act(a, -1); return true;
		case SDL_SCANCODE_RIGHT: menu_act(a, 1); return true;
		case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_Z: menu_act(a, 0); return true;
		case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_X: menu_back(a); return true;
		case SDL_SCANCODE_F11: case SDL_SCANCODE_F12: return false;
		default: return true;
		}
	}
	if (menu_binding()) {
		/* waiting for the new button: any pad button or trigger is it (Guide: keep the old one) */
		if (e->type == SDL_CONTROLLERBUTTONDOWN) {
			if (e->cbutton.button == SDL_CONTROLLER_BUTTON_GUIDE) { bind_button = -1; sfx_back(); }
			else if (e->cbutton.button < 24) bind_pad(a, 1u << e->cbutton.button);
			return true;
		}
		if (e->type == SDL_CONTROLLERAXISMOTION) {
			if (e->caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT && e->caxis.value > 20000) bind_pad(a, PADB_LT);
			else if (e->caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT && e->caxis.value > 20000) bind_pad(a, PADB_RT);
			return true;
		}
		if (e->type == SDL_CONTROLLERBUTTONUP) return true;
	}
	if (e->type == SDL_CONTROLLERBUTTONDOWN) {
		switch (e->cbutton.button) {
		case SDL_CONTROLLER_BUTTON_DPAD_UP: menu_move(-1); return true;
		case SDL_CONTROLLER_BUTTON_DPAD_DOWN: menu_move(1); return true;
		case SDL_CONTROLLER_BUTTON_DPAD_LEFT: menu_act(a, -1); return true;
		case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: menu_act(a, 1); return true;
		case SDL_CONTROLLER_BUTTON_A: menu_act(a, 0); return true;
		case SDL_CONTROLLER_BUTTON_B: case SDL_CONTROLLER_BUTTON_GUIDE: case SDL_CONTROLLER_BUTTON_START: menu_back(a); return true;
		}
		return true;
	}
	if (e->type == SDL_MOUSEMOTION) {
		if (page == PAGE_BIND && bind_button >= 0) return true;
		int i = ui_hit(app_mouse_ui_x(e->motion.x), e->motion.y * UI_H / M92_SCREEN_H);
		if (i >= 0 && i != sel && i < items_on_page()) { sel = i; sfx_move(); }
		return true;
	}
	if (e->type == SDL_MOUSEBUTTONDOWN) {
		int x = app_mouse_ui_x(e->button.x), y = e->button.y * UI_H / M92_SCREEN_H;
		if (page == PAGE_BIND && bind_button >= 0) { bind_button = -1; return true; }
		if (e->button.button == SDL_BUTTON_RIGHT) { menu_back(a); return true; }
		if (e->button.button != SDL_BUTTON_LEFT) return true;
		int i = ui_hit(x, y);
		/* (on the controls page a click is always "change this one": its sides would clear the key or pad button) */
		if (i >= 0 && i < items_on_page()) { sel = i; menu_act(a, page == PAGE_BIND ? 0 : ui_hit_side(x, i)); }
		return true;
	}
	if (e->type == SDL_MOUSEWHEEL) {
		if (e->wheel.y) menu_move(e->wheel.y > 0 ? -1 : 1);
		return true;
	}
	return e->type == SDL_KEYUP || e->type == SDL_TEXTINPUT || e->type == SDL_MOUSEBUTTONUP;
}

/* ---- drawing ---------------------------------------------------------------------------- */
static const char *mi_text[] = { "Resume", "Save State", "Load State", "State Slot", "Replays", "Video",
	"Audio & Music", "Arcade Switches", "Controls", "Reset the Game", "Main Menu", "Leave the Online Game", "Quit", "Display",
	"Reset Training", "Combo", "Demo the Combo", "Record a Combo", "Delete This Combo", "Practice Options", "Back to Setup", "Save States",
	"Achievements" };
static char vals[UI_MAX_ITEMS][64];
static char rep_text[12][40];

static const char *on_off(int v) { return v ? "On" : "Off"; }

static const char *page_help_audio(const Settings *s)
{
	(void)s;
	return "Lower latency answers faster; raise it if the sound crackles.   Sound Driver: F10 switches between the "
		"sound board (its CPU and chips imitated) and the native driver (the board's program as native code).   "
		"Music Pack: with the native driver, a folder in packs/ plays in place of the game's music, effects and samples "
		"(what it has no file for stays the original).";
}

static int page_items(App *a, UiItem *it, const char **title, const char **help)
{
	Settings *s = &a->cfg;
	int k = 0;
	*help = NULL;
#define ITEM(l, v) (it[k] = (UiItem){ (l), (v), true }, k++)
#define VAL(...) (snprintf(vals[k], sizeof(vals[k]), __VA_ARGS__), vals[k])
	switch (page) {
	case PAGE_MAIN: {
		*title = a->mode == MODE_NETGAME ? "Online Game" : "Paused";
		int ids[16];
		int n = main_items(a, ids);
		for (int i = 0; i < n; i++) {
			if (ids[i] == MI_SLOT) ITEM(mi_text[ids[i]], VAL("%d", a->state_slot));
			else if (ids[i] == MI_TRAIN && a->sess.training && a->mode == MODE_GAME) ITEM("Training & Display", NULL);
			else if (ids[i] == MI_PCOMBO) ITEM(mi_text[ids[i]], VAL("%s%s", practice_combo_name(a, practice_current()->combo), practice_combo_done(a, practice_current()->combo) ? "  (Done)" : ""));
			else if (ids[i] == MI_PRECORD && practice_recording()) ITEM("Stop Recording", NULL);
			else ITEM(mi_text[ids[i]], NULL);
		}
		*help = a->mode == MODE_NETGAME ? "The game keeps running for the others while this menu is open."
			: "F5 save   F7 load   F6 slot   F3 reset   Tab fast   Backspace rewind   F11 fullscreen   F12 screenshot";
		if (practice_on()) {
			*title = "Practice";
			*help = "R, Coin or F3: Reset Training   Left/Right on Combo: choose one   F8: a frame at a time   F11 fullscreen";
		}
		if (a->sess.plus.on && (a->sess.plus.random & RND_ANY)) {
			/* the adventure's seed: to play it again, or give it to a friend */
			static char h[200], seed[10];
			plus_seed_text(plus_seed(&a->sess.plus), seed);
			snprintf(h, sizeof(h), "Randomizer seed: %s   (Plus Options > Randomizer > Seed: to play this adventure again)    %s", seed,
				a->mode == MODE_NETGAME ? "The game keeps running for the others." : "F5 save   F7 load   F3 reset");
			*help = h;
		}
		break;
	}
	case PAGE_VIDEO:
		*title = "Video";
		ITEM("Window Scale", VAL("%dx", s->scale));
		ITEM("Fullscreen", on_off(s->fullscreen));
		ITEM("Integer Scaling", on_off(s->integer_scale));
		ITEM("Smooth Filter", on_off(s->smooth));
		ITEM("Scanlines", s->scanlines ? VAL("%d%%", s->scanlines) : "Off");
		ITEM("Renderer", s->renderer ? "Native" : "Board");
		ITEM("Filter", s->filter && !s->renderer ? "Native Only" : hires_names[s->filter]);
		ITEM("Filter Scale", s->filter_scale ? VAL("%dx", s->filter_scale) : "Auto");
		ITEM("Widescreen", s->widescreen && !s->renderer ? "Native Only" : wide_names[s->widescreen]);
		ITEM("HUD at the Edges", on_off(s->hud_edges));
		ITEM("High-Res HUD & Text", s->hires_text && !s->renderer ? "Native Only" : on_off(s->hires_text));
		ITEM("Show FPS", on_off(s->show_fps));
		ITEM("Menu Style", s->menu_style ? "Retro" : "Modern");
		ITEM("Back", NULL);
		*help = sel == 12 ? "Menu Style: Modern, the menus' own lettering and panels; Retro, the game's own font, its select screen's "
			"frames and its HUD's colours, taken from your ROM set (the achievements' pop-ups too)." : sel == 10 ? "High-Res HUD & Text: the players' panels and the game's writing drawn at the window's resolution, their "
			"edges made smooth, while the rest keeps the filter's look (with the filter off, the arcade's own pixels)." : sel == 9 ? "Widescreen: the players' panels at the picture's edges (On), or where the arcade has them." : sel == 8 ? "Widescreen: more of each scene to the sides, drawn by the native renderer. Enemies then come in from "
			"further out (from the next game on: it is kept in the game's replay, and online the host's is played)."
			: "Renderer: F9 switches between the board's and the native one.   Filter: the native renderer's picture "
			"at a higher resolution, its pixel art's edges made smooth. Off is the arcade's own pixels.";
		break;
	case PAGE_AUDIO:
		*title = "Audio & Music";
		ITEM("Volume", VAL("%d%%", s->volume));
		ITEM("Menu Music", s->music_volume ? VAL("%d%%", s->music_volume) : "Off");
		ITEM("Latency", VAL("%d ms", s->audio_latency_ms));
		ITEM("Sound Driver", s->sound_driver ? "Native" : "Board");
		ITEM("Music Pack", !s->music_pack[0] ? "None" : a->snd && a->snd->repl ? a->snd->repl->name : "(no files)");
		ITEM("Back", NULL);
		*help = page_help_audio(s);
		break;
	case PAGE_GAME:
		*title = "Arcade Switches";
		ITEM("Lives", lives_c[choice_index(lives_c, 4, 3, s->dsw)].label);
		ITEM("Difficulty", diff_c[choice_index(diff_c, 4, 0xc, s->dsw)].label);
		ITEM("Any Button Starts", (s->dsw & 0x20) ? "Yes" : "No");
		ITEM("Demo Sounds", on_off(!(s->dsw & 0x40)));
		ITEM("Cabinet", s->four_players ? "4 players" : "2 players");
		ITEM("Coin Slots", (s->dsw & 0x400) ? "Common" : "Separate");
		ITEM("Coinage", coin_c[choice_index(coin_c, 6, 0xf000, s->dsw)].label);
		ITEM("Autofire", on_off(s->autofire));
		ITEM("No Slowdown", on_off(s->no_slowdown));
		ITEM("Back", NULL);
		*help = sel == 8 ? "No Slowdown: the game's processor made fast enough that it never slows down when the screen "
			"is busy. A rule of the game, from the next game on: kept in its replay, and online the host's is played."
			: "The arcade's DIP switches. Some changes apply after a reset.";
		break;
	case PAGE_STATES:
		*title = "Save States";
		ITEM("Save State", NULL);
		ITEM("Load State", NULL);
		ITEM("State Slot", VAL("%d", a->state_slot));
		ITEM("Back", NULL);
		*help = sel == 2 ? "Left/Right: one of ten slots. F6 does the same in the game."
			: "F5 saves and F7 loads the chosen slot in the game too. Loading a state ends the game's recording.";
		break;
	case PAGE_PRACTICE: {
		const PracticeSetup *p = practice_current();
		*title = "Practice Options";
		ITEM("Show Inputs", on_off(p->inputs));
		ITEM("Super Bar", p->moves ? (p->bar ? "Always Full" : "Normal") : "(Plus moves only)");
		ITEM("Hit Boxes", on_off(s->show & GSHOW_BOXES));
		ITEM("State Names", on_off(s->show & GSHOW_STATE));
		ITEM("Back", NULL);
		static const char *ph[5] = {
			"The buttons you press, newest at the top, with how many frames each was held.",
			"With Plus's moves: the super bar is kept full, for the Super and the EX Special Attack.",
			"Blue and green: where a player or an enemy can be hit. Red: what is hitting.",
			"The game's own name for what each one is doing.", "" };
		*help = ph[sel < 5 ? sel : 4];
		break;
	}
	case PAGE_TRAIN: {
		const bool train = a->sess.training && a->mode == MODE_GAME;
		*title = train ? "Training" : "Display";
		ITEM("Hit Boxes", on_off(s->show & GSHOW_BOXES));
		ITEM("Enemy Health", on_off(s->show & GSHOW_HEALTH));
		ITEM("Inputs", on_off(s->show & GSHOW_INPUTS));
		ITEM("State Names", on_off(s->show & GSHOW_STATE));
		if (train) {
			ITEM("Infinite Health", on_off(s->train_health));
			ITEM("Infinite Lives", on_off(s->train_lives));
			ITEM("Stop the Clock", on_off(s->train_time));
			ITEM("Untouchable", on_off(s->train_calm));
			ITEM("Training Dummies", on_off(s->train_dummies));
		}
		ITEM("Back", NULL);
		static const char *th[10] = {
			"Blue and green: where a player or an enemy can be hit. Red: what is hitting. The flat boxes are their place on the floor. F2 switches them.",
			"The enemy you hit last: its face and a life bar under your part of the HUD, for five seconds after the hit.",
			"Each player's stick and buttons as the game read them, frame by frame.",
			"The game's own name for what each one is doing (P1_MOV, T1_SIT...).",
			"Your health is topped up before every frame.", "You never run out of lives.", "The stage's clock does not run down.",
			"The enemies' hits pass through you: nothing interrupts what you are practising.",
			"The enemies cannot be beaten: practise on the same ones as long as you like (the stage waits).", "",
		};
		*help = th[sel < 4 ? sel : train && sel < 9 ? sel : 9];
		if (!train && sel < 4) *help = sel == 0 ? "Where players and enemies can be hit (blue, green) and what is hitting (red). Only on your screen: online, the others don't see them. F2 switches them."
			: sel == 1 ? "The enemy you hit last: its face and a life bar under your part of the HUD. Only on your screen: online, the others don't see it."
			: sel == 2 ? "Each player's stick and buttons as the game read them. Only on your screen."
			: "The game's own name for what each one is doing (P1_MOV, T1_SIT...). Only on your screen.";
		if (!train && sel >= 4) *help = "These change nothing in the game.";
		break;
	}
	case PAGE_CONTROLS:
		*title = "Controls";
		for (int p = 0; p < 4; p++) {
			static const char *pl[4] = { "Player 1", "Player 2", "Player 3", "Player 4" };
			ITEM(pl[p], a->pads[p] ? VAL("%.26s", SDL_GameControllerName(a->pads[p]) ? SDL_GameControllerName(a->pads[p]) : "Controller") : "Keyboard");
		}
		ITEM("Back", NULL);
		*help = "Enter: change a player's keys and pad buttons. Left/Right: the keyboard or which controller this player uses. Start and Back together, or Guide, opens this menu.";
		break;
	case PAGE_BIND: {
		static char t[32];
		snprintf(t, sizeof(t), "Player %d Controls", bind_player + 1);
		*title = t;
		static const char *bl[BTN_COUNT] = { "Up", "Down", "Left", "Right", "Attack", "Jump", "Start", "Coin", "Super (Plus)", "Open the Menu", "Reset Training (Practice)", "Save State", "Load State" };
		for (int b = 0; b < BTN_COUNT; b++) {
			SDL_Scancode sc = s->keys[bind_player][b];
			char pl[64];
			input_pad_label(s->pad[bind_player][b], pl, sizeof(pl));
			ITEM(bl[b], bind_button == b ? "press a key or pad button..." :
				VAL("%s  |  %s", sc ? SDL_GetScancodeName(sc) : "-", pl[0] ? pl : "-"));
		}
		ITEM("Defaults", NULL);
		ITEM("Back", NULL);
		/* which pad is this player's, and what it holds now (to see which is which, and what a button is called) */
		static char hb[320];
		SDL_GameController *gc = a->pads[bind_player];
		char held[96];
		input_pad_label(input_pad_held(gc), held, sizeof(held));
		if (gc) snprintf(hb, sizeof(hb), "Plays on: %.30s (the pad buttons)  -  held now: %s.  Enter: change  -  Left: clear the key  -  Right: clear the pad button",
			SDL_GameControllerName(gc) ? SDL_GameControllerName(gc) : "a pad", held[0] ? held : "nothing");
		else snprintf(hb, sizeof(hb), "Plays on: the keyboard (the keys; pick a controller on the Controls page).  Enter: change  -  Left: clear the key  -  Right: clear the pad button");
		/* the row chosen shares its key or a pad button with another: say so (a pad press meant to move on, taken
		 * as the new button, is easily done) */
		if (bind_button < 0 && sel < BTN_COUNT) {
			for (int o = 0; o < BTN_COUNT; o++) {
				if (o == sel) continue;
				const uint32_t both = s->pad[bind_player][sel] & s->pad[bind_player][o];
				const bool same_key = s->keys[bind_player][sel] && s->keys[bind_player][sel] == s->keys[bind_player][o];
				if (!both && !same_key) continue;
				char nm[64];
				input_pad_label(both, nm, sizeof(nm));
				snprintf(hb, sizeof(hb), "Note: %s is also %s. Enter: change it  -  Defaults: put back this player's controls",
					both ? nm : SDL_GetScancodeName(s->keys[bind_player][sel]), bl[o]);
				break;
			}
		}
		*help = bind_button >= 0 ? "Press the new key or pad button. Esc or Guide: keep the old one." : hb;
		break;
	}
	case PAGE_REPLAYS:
		*title = "Replays";
		ITEM(replay_playing() ? "Stop the Replay" : "Save This Game", NULL);
		for (int i = 0; i < rep_count; i++) {
			/* hook_YYYYMMDD_HHMMSS.rep -> YYYY-MM-DD HH:MM:SS */
			const char *n = rep_names[i];
			if (strlen(n) >= 20) snprintf(rep_text[i], sizeof(rep_text[i]), "%.4s-%.2s-%.2s  %.2s:%.2s:%.2s", n + 5, n + 9, n + 11, n + 14, n + 16, n + 18);
			else snprintf(rep_text[i], sizeof(rep_text[i]), "%.30s", n);
			ITEM(rep_text[i], NULL);
		}
		ITEM("Export for MAME", NULL);
		ITEM("Back", NULL);
		*help = sel == rep_count + 1 ? "Arcade replays as MAME input recordings and Lua scripts, in the replays/mame folder (its README says how)."
			: "Games are recorded from the start (not after a state is loaded). Choose one to watch it.";
		break;
	}
#undef ITEM
#undef VAL
	return k;
}

void menu_draw(App *a, UiCanvas *c, double t)
{
	menu_app = a;
	if (page == PAGE_ACH) {
		/* RetroAchievements: the set's achievements, earned first, with their badges */
		ui_dim(c, MENU_DIM_ALPHA + 40);
		ui_page_title(c, "Achievements", t);
		ui_hits_clear();
		ra_list_draw(a, c, sel, t);
		ui_prompts(c, "+:Arrows:Move|LB:Q/E:Filter|B:Esc:Back");
		return;
	}
	UiItem it[UI_MAX_ITEMS];
	const char *title = "", *help = NULL;
	int n = page_items(a, it, &title, &help);
	if (sel >= n) sel = n - 1;
	ui_dim(c, from_launcher || a->mode == MODE_LAUNCHER ? 40 : MENU_DIM_ALPHA);
	ui_page_title(c, title, t);
	/* as big as the page allows between the title and the help */
	int top = 190, bottom = help ? 770 : 840;
	if (ui_retro()) { top = 170; bottom = help ? 720 : 840; }   /* (Retro: closer lines, so the help can have four of them below) */
	int step = (bottom - top) / (n > 0 ? n : 1);
	if (step > 84) step = 84;
	int ih = step - 8;
	int y = top + ((bottom - top) - step * n) / 2;
	ui_menu(c, UI_W / 2 - 300, y, 600, ih, 8, it, n, sel, t);
	if (help) {
		ui_band(c, 100, 784, UI_W - 200, 80, UI_RGBA(0, 0, 12, 150));
		int w = ui_text_width(FONT_TEXT, 24, help);
		if (w < UI_W - 300) ui_text(c, FONT_TEXT, 24, (UI_W - w) / 2, 810, help, UI_RGBA(205, 198, 220, 255));
		else ui_wrap(c, FONT_TEXT, 24, 170, 792, UI_W - 340, help, UI_RGBA(205, 198, 220, 255));
	}
	if (page == PAGE_BIND && bind_button >= 0) ui_prompts(c, "A:Any key or button:Bind|B:Esc:Keep the old one");
	else if (page == PAGE_BIND) ui_prompts(c, "+:Arrows:Move|A:Enter:Change|B:Esc:Back");
	else if (page == PAGE_MAIN && !from_launcher) ui_prompts(c, "+:Arrows:Move|A:Enter:Select|B:Esc:Resume");
	else ui_prompts(c, "+:Arrows:Move|+:Left/Right:Change|A:Enter:Select|B:Esc:Back");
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
