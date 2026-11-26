/*
 * launcher.c - the screens before the game: the ROM set (what it is, in
 * words people can compare), playing alone, settings, replays, and online
 * play by game code. The attract mode runs dimmed behind it.
 */
#include "app.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>

#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#include <SDL_syswm.h>
#endif

void overlay_text_scaled(uint32_t *fb, int w, int h, int x, int y, const char *s, uint32_t color, int scale);

enum { L_MAIN, L_SETTINGS, L_ONLINE, L_HOST, L_JOIN_CODE, L_JOIN, L_ENDED, L_NEED_ROM };
static uint32_t auto_browse_at;   /* first run without a ROM set: open the file browser by itself */
static int lpage, lsel;
static char lmsg[256];
static uint32_t lmsg_until;
static bool editing;            /* typing into a text field */
static char edit_buf[40];
static int edit_target;         /* 0 name, 1 join code */
static char ended_text[256];

#define WHITE 0xffffff
#define GREY 0x9090a0
#define YELLOW 0xffff40
#define GREEN 0x60ff60
#define RED 0xff7070
#define CYAN 0x60e0ff

void launcher_open(App *a, const char *message)
{
	lpage = a->have_rom ? L_MAIN : L_NEED_ROM;
	lsel = 0;
	editing = false;
	SDL_StopTextInput();
	auto_browse_at = 0;
	if (!a->have_rom && !(message && message[0]) && !SDL_getenv("HOOK_DEBUG_SHOT"))
		auto_browse_at = SDL_GetTicks() + 500;   /* once the window is up */
	if (message && message[0]) {
		snprintf(ended_text, sizeof(ended_text), "%s", message);
		lpage = L_ENDED;
	}
}

static void flash(const char *m)
{
	snprintf(lmsg, sizeof(lmsg), "%s", m);
	lmsg_until = SDL_GetTicks() + 3000;
}

/* text wrapped at `cols` characters on word boundaries; returns the y after it */
static int wrap(uint32_t *fb, int w, int h, int x, int y, int cols, const char *text, uint32_t color)
{
	const char *p = text;
	while (*p) {
		int n = (int)strlen(p);
		if (n > cols) {
			n = cols;
			while (n > 0 && p[n] != ' ') n--;
			if (n == 0) n = cols;
		}
		char line[64];
		snprintf(line, sizeof(line), "%.*s", n, p);
		overlay_text(fb, w, h, x, y, line, color);
		y += 10;
		p += n;
		while (*p == ' ') p++;
	}
	return y;
}

static int item(uint32_t *fb, int w, int h, int y, int idx, const char *label, const char *value, bool enabled)
{
	char t[64];
	if (value) snprintf(t, sizeof(t), "%-20s %s", label, value);
	else snprintf(t, sizeof(t), "%s", label);
	uint32_t c = !enabled ? 0x606070 : (idx == lsel ? YELLOW : WHITE);
	overlay_text(fb, w, h, 34, y, t, c);
	if (idx == lsel) overlay_text(fb, w, h, 24, y, ">", YELLOW);
	return y + 12;
}

static int items_on(App *a)
{
	switch (lpage) {
	case L_MAIN: return 6;
	case L_SETTINGS: return 5;
	case L_ONLINE: return 5;
	case L_HOST: return a->np && a->np->phase == NP_HOST_LOBBY ? 5 : 1;
	case L_JOIN: return 1;
	case L_ENDED: return 1;
	case L_NEED_ROM: return 3;
	}
	return 1;
}

static void choose_rom_file(App *a)
{
#ifdef _WIN32
	char file[1024] = "";
	OPENFILENAMEA o;
	memset(&o, 0, sizeof(o));
	o.lStructSize = sizeof(o);
	SDL_SysWMinfo wm;
	SDL_VERSION(&wm.version);
	if (a->win && SDL_GetWindowWMInfo(a->win, &wm)) o.hwndOwner = wm.info.win.window;
	o.lpstrFilter = "Hook ROM set (hook.zip, or any file of an unzipped set)\0*.zip;*.rom;*.bin;*.ic*;*.*\0MAME zip\0*.zip\0All files\0*.*\0";
	o.lpstrFile = file;
	o.nMaxFile = sizeof(file);
	o.lpstrTitle = "Find your Hook ROM set: MAME's hook.zip (or a file in a folder of its unzipped ROMs)";
	o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
	if (GetOpenFileNameA(&o)) {
		if (app_load_rom(a, file)) { lpage = L_MAIN; lsel = 0; flash("ROM SET FOUND: YOU ARE READY TO PLAY"); }
		else flash("THAT IS NOT A HOOK ROM SET: SEE THE REASON ABOVE");
	}
#else
	flash("DROP HOOK.ZIP ON THE WINDOW");
	(void)a;
#endif
}

static void start_edit(int target, const char *initial)
{
	editing = true;
	edit_target = target;
	snprintf(edit_buf, sizeof(edit_buf), "%s", initial);
	SDL_StartTextInput();
}

static void finish_edit(App *a, bool accept)
{
	editing = false;
	SDL_StopTextInput();
	if (!accept) return;
	if (edit_target == 0) {
		/* the name: letters, digits and a few signs */
		char clean[16];
		int n = 0;
		for (const char *p = edit_buf; *p && n < 15; p++)
			if (isalnum((unsigned char)*p) || *p == ' ' || *p == '-' || *p == '.') clean[n++] = (char)toupper((unsigned char)*p);
		clean[n] = 0;
		if (n) snprintf(a->cfg.player_name, sizeof(a->cfg.player_name), "%s", clean);
	} else if (edit_target == 2) {
		if (edit_buf[0]) { if (np_add_friend_code(a->np, edit_buf)) flash("SENDING TO YOUR FRIEND: KEEP THEIR JOIN SCREEN OPEN"); else flash(a->np->status); }
	} else {
		if (!edit_buf[0]) return;
		snprintf(a->cfg.last_code, sizeof(a->cfg.last_code), "%.31s", edit_buf);
		np_init(a->np, &a->np->game, a->roms.info.id, a->cfg.player_name);
		np_set_rom_names(a->np, a->roms.info.title, a->roms.info.words);
		if (np_join(a->np, edit_buf)) { lpage = L_JOIN; lsel = 0; }
		else flash(a->np->status);
	}
}

static void host_game(App *a)
{
	NpSettings s;
	s.dsw = (uint16_t)a->cfg.dsw;
	s.four_players = 0;
	s.delay = (uint8_t)a->cfg.net_delay;
	np_init(a->np, &a->np->game, a->roms.info.id, a->cfg.player_name);
	np_set_rom_names(a->np, a->roms.info.title, a->roms.info.words);
	if (np_host(a->np, (uint16_t)a->cfg.net_port, 2, &s)) { lpage = L_HOST; lsel = 0; }
	else flash(a->np->status);
}

static void activate(App *a, int dir)
{
	Netplay *n = a->np;
	switch (lpage) {
	case L_MAIN:
		if (dir) return;
		switch (lsel) {
		case 0: if (a->have_rom) app_start_local(a); else flash("CHOOSE YOUR ROM SET FIRST"); break;
		case 1: if (a->have_rom) { lpage = L_ONLINE; lsel = 0; } else flash("CHOOSE YOUR ROM SET FIRST"); break;
		case 2: choose_rom_file(a); break;
		case 3: lpage = L_SETTINGS; lsel = 0; break;
		case 4: if (a->have_rom) menu_open_page(a, 4); else flash("CHOOSE YOUR ROM SET FIRST"); break;
		case 5: a->running = false; break;
		}
		break;
	case L_SETTINGS:
		if (dir) return;
		if (lsel < 4) menu_open_page(a, lsel);
		else { lpage = a->have_rom ? L_MAIN : L_NEED_ROM; lsel = a->have_rom ? 3 : 1; }
		break;
	case L_ONLINE:
		switch (lsel) {
		case 0: if (!dir) start_edit(0, a->cfg.player_name); break;
		case 1: if (!dir) host_game(a); break;
		case 2: if (!dir) start_edit(1, a->cfg.last_code); break;
		case 3: a->cfg.net_delay += dir ? dir : 1; if (a->cfg.net_delay > 4) a->cfg.net_delay = 1; if (a->cfg.net_delay < 1) a->cfg.net_delay = 4; break;
		case 4: if (!dir) { lpage = L_MAIN; lsel = 1; } break;
		}
		break;
	case L_HOST:
		if (n->phase != NP_HOST_LOBBY) { if (!dir) { np_leave(n); lpage = L_ONLINE; lsel = 1; } break; }
		switch (lsel) {
		case 0: {
			int want = n->max_players == 2 ? 4 : 2;
			np_set_cabinet(n, want);
			if (n->max_players != want) flash("PLAYERS 3 AND 4 ARE IN THE GAME: STAYS AT 4");
			a->cfg.four_players = n->max_players == 4;
			break;
		}
		case 1: if (!dir) menu_open_page(a, 2); break;
		case 2:
			if (dir) break;
			n->set.dsw = (uint16_t)a->cfg.dsw;
			n->set.delay = (uint8_t)a->cfg.net_delay;
			if (!np_start(n)) flash("WAITING FOR AT LEAST ONE MORE PLAYER");
			break;
		case 3: if (!dir) start_edit(2, ""); break;
		case 4: if (!dir) { np_leave(n); lpage = L_ONLINE; lsel = 1; } break;
		}
		break;
	case L_JOIN:
		if (!dir) { np_leave(n); lpage = L_ONLINE; lsel = 2; }
		break;
	case L_ENDED:
		if (!dir) { lpage = a->have_rom ? L_ONLINE : L_NEED_ROM; lsel = 0; }
		break;
	case L_NEED_ROM:
		if (dir) break;
		if (lsel == 0) choose_rom_file(a);
		else if (lsel == 1) { lpage = L_SETTINGS; lsel = 0; }
		else a->running = false;
		break;
	}
}

static void back(App *a)
{
	switch (lpage) {
	case L_MAIN: break;
	case L_SETTINGS: lpage = a->have_rom ? L_MAIN : L_NEED_ROM; lsel = a->have_rom ? 3 : 1; break;
	case L_ONLINE: lpage = L_MAIN; lsel = 1; break;
	case L_HOST: np_leave(a->np); lpage = L_ONLINE; lsel = 1; break;
	case L_JOIN: np_leave(a->np); lpage = L_ONLINE; lsel = 2; break;
	case L_JOIN_CODE: lpage = L_ONLINE; break;
	case L_ENDED: lpage = L_ONLINE; lsel = 0; break;
	}
}

static void copy_code(App *a)
{
	if (lpage == L_HOST && a->np->code[0]) {
		SDL_SetClipboardText(a->np->code);
		flash("GAME CODE COPIED: PASTE IT TO YOUR FRIENDS");
	} else if (lpage == L_JOIN && a->np->my_code[0]) {
		SDL_SetClipboardText(a->np->my_code);
		flash("JOIN-BACK CODE COPIED: SEND IT TO THE HOST");
	}
}

bool launcher_event(App *a, const SDL_Event *e)
{
	if (editing) {
		if (e->type == SDL_TEXTINPUT) {
			size_t l = strlen(edit_buf);
			int max = edit_target == 0 ? 15 : 31;   /* names 15, codes 31 */
			for (const char *p = e->text.text; *p && (int)l < max; p++) edit_buf[l++] = (char)toupper((unsigned char)*p);
			edit_buf[l] = 0;
			return true;
		}
		if (e->type == SDL_KEYDOWN) {
			SDL_Keycode k = e->key.keysym.sym;
			if (k == SDLK_BACKSPACE) { size_t l = strlen(edit_buf); if (l) edit_buf[l - 1] = 0; }
			else if (k == SDLK_RETURN || k == SDLK_KP_ENTER) finish_edit(a, true);
			else if (k == SDLK_ESCAPE) finish_edit(a, false);
			else if (k == SDLK_v && (e->key.keysym.mod & KMOD_CTRL)) {
				char *clip = SDL_GetClipboardText();
				if (clip) {
					size_t l = strlen(edit_buf);
					for (const char *p = clip; *p && l < sizeof(edit_buf) - 1; p++)
						if (*p > ' ') edit_buf[l++] = (char)toupper((unsigned char)*p);
					edit_buf[l] = 0;
					SDL_free(clip);
				}
			}
			return true;
		}
		if (e->type == SDL_CONTROLLERBUTTONDOWN && e->cbutton.button == SDL_CONTROLLER_BUTTON_B) { finish_edit(a, false); return true; }
		return e->type == SDL_KEYUP;
	}
	int n = items_on(a);
	if (e->type == SDL_KEYDOWN) {
		switch (e->key.keysym.sym) {
		case SDLK_UP: lsel = (lsel + n - 1) % n; return true;
		case SDLK_DOWN: lsel = (lsel + 1) % n; return true;
		case SDLK_LEFT: activate(a, -1); return true;
		case SDLK_RIGHT: activate(a, 1); return true;
		case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_z: activate(a, 0); return true;
		case SDLK_ESCAPE: case SDLK_x: case SDLK_BACKSPACE: back(a); return true;
		case SDLK_c: copy_code(a); return true;
		case SDLK_F11: case SDLK_F12: case SDLK_F4: return false;   /* the global hotkeys */
		default: return true;
		}
	}
	if (e->type == SDL_CONTROLLERBUTTONDOWN) {
		switch (e->cbutton.button) {
		case SDL_CONTROLLER_BUTTON_DPAD_UP: lsel = (lsel + n - 1) % n; return true;
		case SDL_CONTROLLER_BUTTON_DPAD_DOWN: lsel = (lsel + 1) % n; return true;
		case SDL_CONTROLLER_BUTTON_DPAD_LEFT: activate(a, -1); return true;
		case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: activate(a, 1); return true;
		case SDL_CONTROLLER_BUTTON_A: case SDL_CONTROLLER_BUTTON_START: activate(a, 0); return true;
		case SDL_CONTROLLER_BUTTON_B: back(a); return true;
		case SDL_CONTROLLER_BUTTON_Y: copy_code(a); return true;
		}
		return true;
	}
	return false;
}

void launcher_update(App *a)
{
	Netplay *n = a->np;
	/* a ROM set arrived some other way (dropped on the window) */
	if (lpage == L_NEED_ROM && a->have_rom) { lpage = L_MAIN; lsel = 0; }
	if (auto_browse_at && SDL_GetTicks() >= auto_browse_at && lpage == L_NEED_ROM && !a->menu_open) {
		auto_browse_at = 0;
		choose_rom_file(a);
	}
	if (lpage == L_HOST || lpage == L_JOIN) {
		np_tick(n, 0);
		if (n->phase == NP_PLAYING) {
			a->mode = MODE_NETGAME;
			app_message(a, "ONLINE: YOU ARE PLAYER %d   ESC: MENU", n->my_slot + 1);
		} else if (n->phase == NP_ENDED) {
			snprintf(ended_text, sizeof(ended_text), "%s", n->end_reason);
			n->phase = NP_OFF;
			lpage = L_ENDED;
			lsel = 0;
		}
	}
}

static void players_list(App *a, uint32_t *fb, int w, int h, int y)
{
	Netplay *n = a->np;
	char t[64];
	snprintf(t, sizeof(t), "PLAYERS %d OF %d", np_player_count(n), n->max_players);
	overlay_text(fb, w, h, 24, y, t, CYAN);
	y += 11;
	for (int s = 0; s < n->max_players; s++) {
		if (n->slot_used[s]) {
			snprintf(t, sizeof(t), "%dP  %-15s%s%s", s + 1, n->slot_name[s], s == 0 ? " (HOST)" : "", s == n->my_slot ? " (YOU)" : "");
			overlay_text(fb, w, h, 30, y, t, s == n->my_slot ? YELLOW : WHITE);
		} else {
			snprintf(t, sizeof(t), "%dP  WAITING...", s + 1);
			overlay_text(fb, w, h, 30, y, t, 0x606070);
		}
		y += 10;
	}
}

static void rom_box(App *a, uint32_t *fb, int w, int h, int y)
{
	char t[96];
	if (a->have_rom) {
		snprintf(t, sizeof(t), "ROM SET: %s  [%s]", a->roms.info.title, a->roms.info.set);
		overlay_text(fb, w, h, 24, y, t, WHITE);
		snprintf(t, sizeof(t), "CHECK WORDS: %s", a->roms.info.words);
		overlay_text(fb, w, h, 24, y + 10, t, GREEN);
		snprintf(t, sizeof(t), "ID %s  - VERIFIED", a->roms.info.id_text);
		overlay_text(fb, w, h, 24, y + 20, t, GREY);
	} else {
		overlay_text(fb, w, h, 24, y, "NO ROM SET YET: DROP HOOK.ZIP ON THIS WINDOW", YELLOW);
		if (a->rom_error[0]) wrap(fb, w, h, 24, y + 12, 46, a->rom_error, RED);
	}
}

void launcher_draw(App *a, uint32_t *fb, int w, int h)
{
	/* the attract mode, dimmed */
	for (int i = 0; i < w * h; i++) {
		uint32_t p = fb[i];
		fb[i] = ((p >> 2) & 0x3f3f3f) + 0x0a0610;
	}
	Netplay *n = a->np;
	char t[96];
	int y;
	switch (lpage) {
	case L_MAIN:
		overlay_text_scaled(fb, w, h, 24, 12, "HOOK", 0xffd040, 4);
		overlay_text(fb, w, h, 150, 30, "RECOMPILED " HOOK_VERSION, WHITE);
		overlay_text(fb, w, h, 150, 40, "IREM 1992 - NATIVE PORT", GREY);
		rom_box(a, fb, w, h, 58);
		y = 120;
		y = item(fb, w, h, y, 0, "PLAY", NULL, a->have_rom);
		y = item(fb, w, h, y, 1, "PLAY ONLINE", NULL, a->have_rom);
		y = item(fb, w, h, y, 2, a->have_rom ? "CHANGE ROM SET..." : "CHOOSE ROM SET...", NULL, true);
		y = item(fb, w, h, y, 3, "SETTINGS", NULL, true);
		y = item(fb, w, h, y, 4, "REPLAYS", NULL, a->have_rom);
		y = item(fb, w, h, y, 5, "QUIT", NULL, true);
		overlay_text(fb, w, h, 24, 222, "ARROWS / PAD: MOVE   ENTER / A: CHOOSE", GREY);
		break;
	case L_SETTINGS:
		overlay_text_scaled(fb, w, h, 24, 14, "SETTINGS", GREEN, 2);
		y = 50;
		y = item(fb, w, h, y, 0, "VIDEO", NULL, true);
		y = item(fb, w, h, y, 1, "AUDIO", NULL, true);
		y = item(fb, w, h, y, 2, "GAME (LIVES, DIFFICULTY, COINS)", NULL, true);
		y = item(fb, w, h, y, 3, "CONTROLS", NULL, true);
		y = item(fb, w, h, y, 4, "BACK", NULL, true);
		break;
	case L_ONLINE: {
		overlay_text_scaled(fb, w, h, 24, 14, "PLAY ONLINE", GREEN, 2);
		y = 44;
		y = item(fb, w, h, y, 0, "YOUR NAME", editing && edit_target == 0 ? edit_buf : a->cfg.player_name, true);
		y = item(fb, w, h, y, 1, "HOST A GAME", NULL, true);
		y = item(fb, w, h, y, 2, "JOIN WITH A GAME CODE", NULL, true);
		snprintf(t, sizeof(t), "< %d FRAME%s >", a->cfg.net_delay, a->cfg.net_delay > 1 ? "S" : "");
		y = item(fb, w, h, y, 3, "INPUT DELAY", t, true);
		y = item(fb, w, h, y, 4, "BACK", NULL, true);
		y += 8;
		y = wrap(fb, w, h, 24, y, 46, "HOST: YOU GET A GAME CODE TO SEND YOUR FRIENDS. JOIN: PASTE A FRIEND'S CODE. "
			"NO ACCOUNTS AND NO SERVER: THE CODE TELLS THE GAME WHERE THE HOST IS, AND YOUR ROUTER IS ASKED TO OPEN "
			"THE WAY BY ITSELF. FRIENDS ON YOUR OWN NETWORK ARE FOUND TOO.", GREY);
		y += 4;
		snprintf(t, sizeof(t), "EVERYONE NEEDS THE SAME ROM SET: %s", a->roms.info.words);
		wrap(fb, w, h, 24, y, 46, t, GREEN);
		if (editing && edit_target == 0) overlay_text(fb, w, h, 24, 222, "TYPE YOUR NAME, ENTER TO KEEP, ESC TO CANCEL", YELLOW);
		break;
	}
	case L_HOST:
		overlay_text_scaled(fb, w, h, 24, 10, "HOSTING", GREEN, 2);
		if (n->phase == NP_HOST_SETUP) {
			overlay_text(fb, w, h, 24, 50, "GETTING READY...", WHITE);
			wrap(fb, w, h, 24, 64, 46, n->status, GREY);
			item(fb, w, h, 200, 0, "CANCEL", NULL, true);
			break;
		}
		overlay_text(fb, w, h, 24, 34, "GAME CODE (C / PAD Y: COPY)", GREY);
		overlay_text_scaled(fb, w, h, 24, 46, n->code, YELLOW, 2);
		y = wrap(fb, w, h, 24, 66, 46, n->status, n->upnp_ok ? GREEN : YELLOW);
		players_list(a, fb, w, h, y + 4);
		y = 134;
		y = item(fb, w, h, y, 0, "CABINET", n->max_players == 4 ? "< 4 PLAYERS >" : "< 2 PLAYERS >", true);
		y = item(fb, w, h, y, 1, "GAME SETTINGS", NULL, true);
		y = item(fb, w, h, y, 2, "START THE GAME", NULL, np_player_count(n) >= 2);
		y = item(fb, w, h, y, 3, "ADD A FRIEND'S JOIN-BACK CODE", NULL, true);
		y = item(fb, w, h, y, 4, "CLOSE THE GAME", NULL, true);
		snprintf(t, sizeof(t), "ROM: %s - %s", a->roms.info.title, a->roms.info.words);
		wrap(fb, w, h, 24, 204, 46, t, GREY);
		break;
	case L_JOIN:
		overlay_text_scaled(fb, w, h, 24, 10, "JOINING", GREEN, 2);
		wrap(fb, w, h, 24, 36, 46, n->status, WHITE);
		if (n->phase == NP_JOIN_LOBBY || n->phase == NP_STARTING) {
			bool same = !strcmp(n->host_rom_words, a->roms.info.words);
			snprintf(t, sizeof(t), "HOST'S ROM: %s %s", n->host_rom_words, same ? "- SAME AS YOURS" : "");
			overlay_text(fb, w, h, 24, 60, t, same ? GREEN : RED);
			snprintf(t, sizeof(t), "CABINET: %d PLAYERS", n->max_players);
			overlay_text(fb, w, h, 24, 72, t, GREY);
			players_list(a, fb, w, h, 88);
			overlay_text(fb, w, h, 24, 150, "THE HOST STARTS THE GAME", GREY);
		}
		if (n->phase == NP_JOINING && net_ms() - n->join_started > 4000 && n->my_code[0]) {
			overlay_text(fb, w, h, 24, 100, "NOT CONNECTING? SEND THE HOST THIS CODE:", YELLOW);
			overlay_text_scaled(fb, w, h, 24, 112, n->my_code, YELLOW, 2);
			wrap(fb, w, h, 24, 134, 46, "THEY CHOOSE ADD A FRIEND'S JOIN-BACK CODE AND TYPE IT. KEEP THIS SCREEN OPEN. "
				"(C OR PAD Y COPIES IT)", GREY);
		}
		item(fb, w, h, 200, 0, "LEAVE", NULL, true);
		break;
	case L_NEED_ROM:
		overlay_text_scaled(fb, w, h, 24, 12, "HOOK", 0xffd040, 4);
		overlay_text(fb, w, h, 150, 30, "RECOMPILED " HOOK_VERSION, WHITE);
		overlay_text(fb, w, h, 24, 56, "WELCOME! THIS NEEDS YOUR OWN COPY OF THE GAME:", WHITE);
		y = wrap(fb, w, h, 24, 70, 46, "MAME'S ROM SET HOOK.ZIP (HOOK, WORLD VERSION). "
			"FIND IT WITH THE BROWSER, OR DROP IT ON THIS WINDOW. A FOLDER OF ITS UNZIPPED ROMS WORKS TOO: "
			"PICK ANY FILE IN IT. IT IS ONLY READ, NEVER CHANGED, AND REMEMBERED FOR NEXT TIME.", GREY);
		if (a->rom_error[0]) y = wrap(fb, w, h, 24, y + 6, 46, a->rom_error, RED);
		y = y + 10 > 150 ? y + 10 : 150;
		y = item(fb, w, h, y, 0, "BROWSE FOR THE ROM SET...", NULL, true);
		y = item(fb, w, h, y, 1, "SETTINGS", NULL, true);
		y = item(fb, w, h, y, 2, "QUIT", NULL, true);
		overlay_text(fb, w, h, 24, 222, "ENTER / A: CHOOSE    OR DROP HOOK.ZIP HERE", GREY);
		break;
	case L_ENDED:
		overlay_text_scaled(fb, w, h, 24, 14, "ONLINE", GREEN, 2);
		wrap(fb, w, h, 24, 50, 46, ended_text, WHITE);
		item(fb, w, h, 200, 0, "OK", NULL, true);
		break;
	}
	if (editing && (edit_target == 1 || edit_target == 2)) {
		/* the code entry box over everything */
		for (int yy = 80; yy < 160; yy++)
			for (int xx = 16; xx < w - 16; xx++) fb[yy * w + xx] = 0x101828;
		overlay_text(fb, w, h, 24, 88, edit_target == 2 ? "ENTER YOUR FRIEND'S JOIN-BACK CODE" : "ENTER THE GAME CODE", WHITE);
		overlay_text(fb, w, h, 24, 98, edit_target == 2 ? "(SHOWN ON THEIR JOIN SCREEN)" : "(OR AN ADDRESS, LIKE 192.168.1.5)", GREY);
		snprintf(t, sizeof(t), "%s%s", edit_buf, (SDL_GetTicks() / 400) & 1 ? "_" : " ");
		overlay_text_scaled(fb, w, h, 24, 114, t, YELLOW, 2);
		overlay_text(fb, w, h, 24, 140, "CTRL+V: PASTE   ENTER: JOIN   ESC: BACK", GREY);
	}
	if (lmsg[0] && SDL_GetTicks() < lmsg_until)
		overlay_text(fb, w, h, 8, 230, lmsg, YELLOW);
}
