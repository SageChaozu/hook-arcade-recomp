/*
 * launcher.c - the screens before the game: the ROM set (what it is, in
 * words people can compare), playing alone, settings, replays, and online
 * play by game code. Drawn on the high-resolution UI over the title scene;
 * the game itself does not run until it is started.
 */
#include "app.h"
#include "colors.h"
#include "ui.h"
#include "ra.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <math.h>

#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#include <SDL_syswm.h>
#endif

enum { L_MAIN, L_SETTINGS, L_ONLINE, L_HOST, L_JOIN_CODE, L_JOIN, L_ENDED, L_NEED_ROM, L_PLAY, L_PLUS, L_TRAINING, L_SCORES, L_COLORS, L_RANDOM, L_PRACTICE, L_RA, L_ARCADE, L_RAPOP };
/* the colour editor: the character, which of its sets, which of the sixteen colours, and whether a change to all
 * of them leaves the skin alone */
static int ed_ch, ed_set, ed_thing, ed_shade;   /* (ed_thing: the shirt, the hair ...; the one after the last: all of them) */
static int ed_from;                             /* the set the thing was last taken from */
enum { EC_CHAR, EC_SET, EC_NEW, EC_NAME, EC_THING, EC_FROM, EC_HUE, EC_BRIGHT, EC_SAT, EC_SHADE, EC_RED, EC_GREEN, EC_BLUE, EC_DELETE, EC_BACK, EC_ITEMS };
static const ColorThing *ed_what(void) { return colors_thing(ed_ch, ed_thing); }   /* (NULL: all) */
/* the one colour being changed: its place in the set, or -1 */
static int ed_at(void)
{
	const ColorThing *g = ed_what();
	if (!g) return -1;
	if (ed_shade >= g->n) ed_shade = g->n - 1;
	return g->at[ed_shade];
}
static int plus_from = L_PLAY;   /* where the Plus options were opened from */
static int scores_plus;          /* the scores page: 0 the arcade game's tables, 1 Plus */
static uint32_t auto_browse_at;   /* first run without a ROM set: open the file browser by itself */
static int lpage, lsel;
static char lmsg[256];
static uint32_t lmsg_until;
static bool editing;            /* typing into a text field */
static char edit_buf[72];
static int edit_target;         /* 0 name, 1 join code, 2 a friend's join-back code, 6 and 7 RetroAchievements' user name and password */
static char ra_name[64], ra_pass[72];   /* typed on the RetroAchievements page (the password only until it is sent) */

/* the RetroAchievements page's entries, as they are now (logged in or not) */
enum { RA_NAME, RA_PASS, RA_LOGIN, RA_LOGOUT, RA_ON, RA_POPOPTS, RA_BACK };
static int ra_items(int *ids)
{
	int n = 0;
	if (ra_logged_in()) ids[n++] = RA_LOGOUT;
	else { ids[n++] = RA_NAME; ids[n++] = RA_PASS; ids[n++] = RA_LOGIN; }
	ids[n++] = RA_ON; ids[n++] = RA_POPOPTS; ids[n++] = RA_BACK;
	return n;
}
static char ended_text[256];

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

static void flash(const char *m);

/* back to Practice's setup (from its pause menu) */
void launcher_open_practice(App *a)
{
	app_to_launcher(a, NULL);
	lpage = L_PRACTICE;
	lsel = PR_SETUP_ITEMS;
}

static void flash(const char *m)
{
	snprintf(lmsg, sizeof(lmsg), "%s", m);
	lmsg_until = SDL_GetTicks() + 3500;
}

/* ---- the buttons of each page ----------------------------------------------------------- */
static char val_name[48], val_delay[48], val_cabinet[32], val_port[48];
/* Ports to host on. The router opens the game's own by itself if it will (UPnP, NAT-PMP); where it will not, one
 * of these may already be let through: many routers come with the consoles' and the big games' ports forwarded
 * or easy to tick in their settings. Any other can be typed. */
static const struct { int port; const char *what; } host_ports[] = {
	{ NP_DEFAULT_PORT, "Hook's own" }, { 3074, "Xbox Live" }, { 27015, "Steam games" }, { 7777, "Terraria, Unreal" }, { 25565, "Minecraft" },
	{ 3478, "PlayStation" }, { 3659, "EA games" }, { 6112, "Battle.net" }, { 50000, "a high one" },
};
#define HOST_PORTS ((int)(sizeof(host_ports) / sizeof(host_ports[0])))
static const char *delay_text(App *a, char *out, size_t n)
{
	if (a->cfg.net_delay) snprintf(out, n, "%d frame%s", a->cfg.net_delay, a->cfg.net_delay > 1 ? "s" : "");
	else snprintf(out, n, "Auto");
	return out;
}

static int page_items(App *a, UiItem *it)
{
	Netplay *n = a->np;
	int k = 0;
	switch (lpage) {
	case L_MAIN:
		it[k++] = (UiItem){ "Play", NULL, a->have_rom };
		it[k++] = (UiItem){ "Play Online", NULL, a->have_rom };
		it[k++] = (UiItem){ "Training", NULL, a->have_rom };
		it[k++] = (UiItem){ "Practice", NULL, a->have_rom };
		it[k++] = (UiItem){ "High Scores", NULL, a->have_rom };
		it[k++] = (UiItem){ "Achievements", NULL, a->have_rom };
		it[k++] = (UiItem){ "Replays", NULL, a->have_rom };
		it[k++] = (UiItem){ "Colors", NULL, a->have_rom };
		it[k++] = (UiItem){ "Settings", NULL, true };
		it[k++] = (UiItem){ "Quit", NULL, true };
		break;
	case L_SETTINGS:
		it[k++] = (UiItem){ "Video", NULL, true };
		it[k++] = (UiItem){ "Audio & Music", NULL, true };
		it[k++] = (UiItem){ "Arcade Switches", NULL, true };
		it[k++] = (UiItem){ "Controls", NULL, true };
		it[k++] = (UiItem){ "RetroAchievements", NULL, true };
		it[k++] = (UiItem){ a->have_rom ? "Change ROM Set..." : "Choose ROM Set...", NULL, true };
		it[k++] = (UiItem){ "Back", NULL, true };
		break;
	case L_RA: {
		static char v_name[72], v_pass[72];
		int ids[8];
		const int n2 = ra_items(ids);
		if (editing && edit_target == 6) snprintf(v_name, sizeof(v_name), "%s%s", edit_buf, (SDL_GetTicks() / 400) & 1 ? "_" : " ");
		else snprintf(v_name, sizeof(v_name), "%s", ra_name[0] ? ra_name : "(type it)");
		if (editing && edit_target == 7) {
			size_t l = strlen(edit_buf);
			memset(v_pass, '*', l < 40 ? l : 40);
			v_pass[l < 40 ? l : 40] = 0;
			strcat(v_pass, (SDL_GetTicks() / 400) & 1 ? "_" : " ");
		} else if (ra_pass[0]) { size_t l = strlen(ra_pass); memset(v_pass, '*', l < 40 ? l : 40); v_pass[l < 40 ? l : 40] = 0; }
		else snprintf(v_pass, sizeof(v_pass), "(type it)");
		for (int i = 0; i < n2; i++)
			switch (ids[i]) {
			case RA_NAME: it[k++] = (UiItem){ "User Name", v_name, true }; break;
			case RA_PASS: it[k++] = (UiItem){ "Password", v_pass, true }; break;
			case RA_LOGIN: it[k++] = (UiItem){ "Log In", NULL, ra_name[0] && ra_pass[0] && !ra_busy() }; break;
			case RA_LOGOUT: it[k++] = (UiItem){ "Log Out", NULL, true }; break;
			case RA_ON: it[k++] = (UiItem){ "Achievements", a->cfg.ra_on ? "On" : "Off", true }; break;
			case RA_POPOPTS: it[k++] = (UiItem){ "Pop-Up Options", NULL, true }; break;
			default: it[k++] = (UiItem){ "Back", NULL, true }; break;
			}
		break;
	}
	case L_RAPOP: {
		static const char *places[RA_PLACES] = { "Bottom", "Bottom Left", "Bottom Right", "Top", "Top Left", "Top Right" };
		static const char *styles[RA_STYLES] = { "Classic", "Compact", "Badge Only" };
		static char v_time[24];
		snprintf(v_time, sizeof(v_time), "%d seconds", a->cfg.ra_time);
		it[k++] = (UiItem){ "Pop-Ups", a->cfg.ra_popups ? "On" : "Off (a line of text)", true };
		it[k++] = (UiItem){ "Place", places[a->cfg.ra_place % RA_PLACES], true };
		it[k++] = (UiItem){ "Style", styles[a->cfg.ra_style % RA_STYLES], true };
		it[k++] = (UiItem){ "Time on Screen", v_time, true };
		it[k++] = (UiItem){ "Unlock Sound", a->cfg.ra_sound ? "On" : "Off", true };
		it[k++] = (UiItem){ "Progress & Challenges", a->cfg.ra_indicators ? "On" : "Off", true };
		it[k++] = (UiItem){ "Show a Test Pop-Up", NULL, true };
		it[k++] = (UiItem){ "Back", NULL, true };
		break;
	}
	case L_ARCADE:
		it[k++] = (UiItem){ "With Achievements", NULL, true };
		it[k++] = (UiItem){ "Without Achievements", NULL, true };
		it[k++] = (UiItem){ "Back", NULL, true };
		break;
	case L_PLAY:
		it[k++] = (UiItem){ "Arcade", NULL, true };
		it[k++] = (UiItem){ "Plus", NULL, true };
		it[k++] = (UiItem){ "Plus Options", NULL, true };
		it[k++] = (UiItem){ "Back", NULL, true };
		break;
	case L_PLUS: {
		static char v_random[48];
		for (int o = 0; o < PLUS_OPTIONS; o++) it[k++] = (UiItem){ plus_option_name(o), plus_option_value(&a->cfg.plus, o), true };
		{ PlusRules pr; app_plus_rules(a, &pr); plus_random_summary(&pr, v_random, sizeof(v_random)); }
		it[k++] = (UiItem){ "Randomizer...", v_random, true };
		it[k++] = (UiItem){ "Back", NULL, true };
		break;
	}
	case L_RANDOM: {
		static char v_seed[24];
		it[k++] = (UiItem){ "Randomizer", a->cfg.randomizer_on ? "On" : "Off", true };
		for (int o = PLUS_RND_FIRST; o < PLUS_ALL_OPTIONS; o++) {
			const char *v = plus_option_value(&a->cfg.plus, o);
			if (o == PLUS_RND_SEED && editing && edit_target == 5) { snprintf(v_seed, sizeof(v_seed), "%s%s", edit_buf, (SDL_GetTicks() / 400) & 1 ? "_" : " "); v = v_seed; }
			it[k++] = (UiItem){ plus_option_name(o), v, true };
		}
		it[k++] = (UiItem){ "Back", NULL, true };
		break;
	}
	case L_PRACTICE:
		for (int o = 0; o < PR_SETUP_ITEMS; o++) it[k++] = (UiItem){ practice_item_name(o), practice_item_value(&a->cfg.practice, o), true };
		it[k++] = (UiItem){ "Start Practice", NULL, true };
		it[k++] = (UiItem){ "Back", NULL, true };
		break;
	case L_TRAINING:
		it[k++] = (UiItem){ "Rules", a->cfg.play_plus ? "Plus" : "Arcade", true };
		it[k++] = (UiItem){ "Start Training", NULL, true };
		it[k++] = (UiItem){ "Plus Options", NULL, true };
		it[k++] = (UiItem){ "Back", NULL, true };
		break;
	case L_COLORS: {
		static char v_set[48], v_name[24], v_part[24], v_shade[24], v_rgb[3][8];
		if (ed_set >= colors_count(ed_ch)) ed_set = 0;
		const ColorSet *cs = colors_at(ed_ch, ed_set);
		const bool mine = colors_is_custom(ed_ch, ed_set);
		snprintf(v_set, sizeof(v_set), "%s%s", cs ? cs->name : "?", mine ? "" : "  (built in)");
		if (editing && edit_target == 3) snprintf(v_name, sizeof(v_name), "%s%s", edit_buf, (SDL_GetTicks() / 400) & 1 ? "_" : " ");
		else snprintf(v_name, sizeof(v_name), "%s", cs ? cs->name : "");
		static char v_from[24];
		if (ed_thing > colors_things(ed_ch)) ed_thing = 0;
		const int at = ed_at();
		const bool one = mine && at >= 0;
		snprintf(v_part, sizeof(v_part), "%s", ed_what() ? ed_what()->name : "ALL BUT SKIN");
		snprintf(v_shade, sizeof(v_shade), at >= 0 ? "%d of %d" : "-", ed_shade + 1, at >= 0 ? ed_what()->n : 0);
		if (ed_from >= colors_count(ed_ch)) ed_from = 0;
		snprintf(v_from, sizeof(v_from), "%s", colors_at(ed_ch, ed_from) ? colors_at(ed_ch, ed_from)->name : "?");
		for (int i = 0; i < 3; i++) {
			if (at >= 0 && cs) snprintf(v_rgb[i], sizeof(v_rgb[i]), "%d", (cs->c[at] >> (5 * i)) & 31);
			else snprintf(v_rgb[i], sizeof(v_rgb[i]), "-");
		}
		it[k++] = (UiItem){ "Character", colors_character(ed_ch), true };
		it[k++] = (UiItem){ "Colours", v_set, true };
		it[k++] = (UiItem){ mine ? "Copy As A New Set" : "Make My Own From These", NULL, colors_count(ed_ch) < COLOR_SETS };
		it[k++] = (UiItem){ "Name", v_name, mine };
		it[k++] = (UiItem){ "Part", v_part, mine };
		it[k++] = (UiItem){ "Take It From", v_from, mine };
		it[k++] = (UiItem){ "Hue", "Turn", mine };
		it[k++] = (UiItem){ "Brightness", "Darker / Lighter", mine };
		it[k++] = (UiItem){ "Saturation", "Duller / Stronger", mine };
		it[k++] = (UiItem){ "One Shade", v_shade, one };
		it[k++] = (UiItem){ "Red", v_rgb[0], one };
		it[k++] = (UiItem){ "Green", v_rgb[1], one };
		it[k++] = (UiItem){ "Blue", v_rgb[2], one };
		it[k++] = (UiItem){ "Delete This Set", NULL, mine };
		it[k++] = (UiItem){ "Back", NULL, true };
		break;
	}
	case L_SCORES:
		it[k++] = (UiItem){ "Tables", scores_plus ? "Plus" : "Arcade", true };
		it[k++] = (UiItem){ "Back", NULL, true };
		break;
	case L_ONLINE:
		if (editing && edit_target == 0) snprintf(val_name, sizeof(val_name), "%s%s", edit_buf, (SDL_GetTicks() / 400) & 1 ? "_" : " ");
		else snprintf(val_name, sizeof(val_name), "%s", a->cfg.player_name);
		delay_text(a, val_delay, sizeof(val_delay));
		if (editing && edit_target == 4) snprintf(val_port, sizeof(val_port), "%s%s", edit_buf, (SDL_GetTicks() / 400) & 1 ? "_" : " ");
		else {
			snprintf(val_port, sizeof(val_port), "%d", a->cfg.net_port);
		}
		it[k++] = (UiItem){ "Your Name", val_name, true };
		it[k++] = (UiItem){ "Host a Game", NULL, true };
		it[k++] = (UiItem){ "Join with a Code", NULL, true };
		it[k++] = (UiItem){ "Input Delay", val_delay, true };
		it[k++] = (UiItem){ "Host Port", val_port, true };
		it[k++] = (UiItem){ "Back", NULL, true };
		break;
	case L_HOST:
		if (n->phase != NP_HOST_LOBBY) { it[k++] = (UiItem){ "Cancel", NULL, true }; break; }
		snprintf(val_cabinet, sizeof(val_cabinet), "%d players", n->max_players);
		it[k++] = (UiItem){ "Cabinet", val_cabinet, true };
		it[k++] = (UiItem){ "Rules", a->cfg.play_plus ? "Plus" : "Arcade", true };
		it[k++] = (UiItem){ "Plus Options", NULL, true };
		it[k++] = (UiItem){ "Arcade Switches", NULL, true };
		it[k++] = (UiItem){ "Start the Game", NULL, np_player_count(n) >= 2 };
		it[k++] = (UiItem){ "Add a Join-Back Code", NULL, true };
		it[k++] = (UiItem){ "Close the Game", NULL, true };
		break;
	case L_JOIN: it[k++] = (UiItem){ "Leave", NULL, true }; break;
	case L_ENDED: it[k++] = (UiItem){ "OK", NULL, true }; break;
	case L_NEED_ROM:
		it[k++] = (UiItem){ "Browse for the ROM Set...", NULL, true };
		it[k++] = (UiItem){ "Settings", NULL, true };
		it[k++] = (UiItem){ "Quit", NULL, true };
		break;
	default: it[k++] = (UiItem){ "Back", NULL, true }; break;
	}
	return k;
}

static int items_on(App *a)
{
	UiItem it[UI_MAX_ITEMS];
	return page_items(a, it);
}

/* ---- actions ---------------------------------------------------------------------------- */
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
	o.lpstrFilter = "Hook ROM set (hook.zip, hooku.zip, hookj.zip, or any file of an unzipped set)\0*.zip;*.rom;*.bin;*.ic*;*.*\0MAME zip\0*.zip\0All files\0*.*\0";
	o.lpstrFile = file;
	o.nMaxFile = sizeof(file);
	o.lpstrTitle = "Find your Hook ROM set: MAME's hook.zip, hooku.zip or hookj.zip (or a file in a folder of its unzipped ROMs)";
	o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
	if (GetOpenFileNameA(&o)) {
		if (app_load_rom(a, file)) { lpage = L_MAIN; lsel = 0; flash("ROM set found: you are ready to play"); sfx_select(); }
		else flash("That is not a Hook ROM set: see the reason on the screen");
	}
#else
	flash("Drop hook.zip on the window");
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
	if (!accept) { sfx_back(); if (edit_target == 7) memset(edit_buf, 0, sizeof(edit_buf)); return; }
	sfx_select();
	if (edit_target == 6) { snprintf(ra_name, sizeof(ra_name), "%s", edit_buf); return; }
	if (edit_target == 7) {
		/* the password: kept only until Log In sends it */
		snprintf(ra_pass, sizeof(ra_pass), "%s", edit_buf);
		memset(edit_buf, 0, sizeof(edit_buf));
		return;
	}
	if (edit_target == 0) {
		/* the name: letters, digits and a few signs */
		char clean[16];
		int n = 0;
		for (const char *p = edit_buf; *p && n < 15; p++)
			if (isalnum((unsigned char)*p) || *p == ' ' || *p == '-' || *p == '.') clean[n++] = (char)toupper((unsigned char)*p);
		clean[n] = 0;
		if (n) snprintf(a->cfg.player_name, sizeof(a->cfg.player_name), "%s", clean);
	} else if (edit_target == 4) {
		/* the port to host on: a number the system lets a program have */
		const int v = atoi(edit_buf);
		if (v >= 1024 && v <= 65535) a->cfg.net_port = v;
		else flash("A port is a number from 1024 to 65535");
	} else if (edit_target == 3) {
		/* a colour set's name */
		ColorSet *mine = colors_edit(ed_ch, ed_set);
		char clean[16];
		int n = 0;
		for (const char *p = edit_buf; *p && n < 12; p++)
			if (isalnum((unsigned char)*p) || *p == ' ' || *p == '-') clean[n++] = (char)toupper((unsigned char)*p);
		while (n && clean[n - 1] == ' ') n--;
		clean[n] = 0;
		if (mine && n) { snprintf(mine->name, sizeof(mine->name), "%s", clean); colors_save(a); }
	} else if (edit_target == 5) {
		/* a seed: to play an adventure again (a friend's, or one of your own) */
		uint64_t sd;
		if (plus_seed_parse(edit_buf, &sd)) {
			plus_set_seed(&a->cfg.plus, sd);
			if (a->cfg.plus.random & RND_NEW_SEED) {
				a->cfg.plus.random &= (uint8_t)~RND_NEW_SEED;   /* (or the next game would take another) */
				flash("Seed kept: New Seed Each Game is now Off");
			}
			if (!(a->cfg.plus.random & RND_ANY)) a->cfg.plus.random |= RND_ENEMIES | RND_BOSS | RND_ITEMS;
			a->cfg.randomizer_on = 1;   /* (a seed typed is an adventure to play) */
		} else if (edit_buf[0]) flash("A seed is seven letters and digits, like K7Q2-XM9");
	} else if (edit_target == 2) {
		if (edit_buf[0]) { if (np_add_friend_code(a->np, edit_buf)) flash("Sending to your friend: keep their join screen open"); else flash(a->np->status); }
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
	s.delay = (uint8_t)(a->cfg.net_delay ? a->cfg.net_delay : 2);
	/* a new adventure for this game, if the rules ask for one: everyone is sent its seed with the rules */
	{
		PlusRules pr;
		app_plus_rules(a, &pr);
		pr.on = a->cfg.play_plus ? 1 : 0;
		plus_begin_game(&pr);
		memcpy(a->cfg.plus.seed, pr.seed, sizeof(pr.seed));
	}
	np_init(a->np, &a->np->game, a->roms.info.id, a->cfg.player_name);
	np_set_rom_names(a->np, a->roms.info.title, a->roms.info.words);
	a->np->auto_delay = a->cfg.net_delay == 0;
	if (np_host(a->np, (uint16_t)a->cfg.net_port, 2, &s)) { lpage = L_HOST; lsel = 0; }
	else flash(a->np->status);
}

/* Practice: the game started and set up as chosen (a second or so, unseen) */
static void launcher_start_practice(App *a)
{
	if (practice_begin(a)) app_message(a, "PRACTICE   R OR COIN: RESET TRAINING   ESC: MENU");
	else { launcher_open_practice(a); flash("Practice could not be set up here: try another background"); sfx_back(); }
}

static void need_rom(void) { flash("Choose your ROM set first"); sfx_back(); }

static void activate(App *a, int dir)
{
	Netplay *n = a->np;
	UiItem it[UI_MAX_ITEMS];
	int count = page_items(a, it);
	if (lsel < count && !it[lsel].enabled && !dir) {
		if (lpage == L_MAIN) need_rom();
		else if (lpage == L_HOST) { flash("Waiting for at least one more player"); sfx_back(); }
		return;
	}
	if (!dir || (lsel < count && it[lsel].value)) sfx_select();
	switch (lpage) {
	case L_MAIN:
		if (dir) return;
		switch (lsel) {
		case 0: lpage = L_PLAY; lsel = a->cfg.play_plus ? 1 : 0; break;
		case 1: lpage = L_ONLINE; lsel = 0; break;
		case 2: lpage = L_TRAINING; lsel = 1; break;
		case 3: lpage = L_PRACTICE; lsel = PR_SETUP_ITEMS; break;
		case 4: lpage = L_SCORES; lsel = 0; scores_plus = a->cfg.play_plus; break;
		case 5:
			if (!ra_logged_in() && !SDL_getenv("HOOK_DEBUG_RA_GRID")) {   /* (debug: the page with made-up ones) */
				lpage = L_RA; lsel = 0;
				if (!ra_name[0]) snprintf(ra_name, sizeof(ra_name), "%s", a->cfg.ra_user);
				flash("Log in with your retroachievements.org account to see your achievements");
			} else menu_open_page(a, 5);
			break;
		case 6: menu_open_page(a, 4); break;
		case 7: lpage = L_COLORS; lsel = EC_SET; break;
		case 8: lpage = L_SETTINGS; lsel = 0; break;
		case 9: a->running = false; break;
		}
		break;
	case L_SETTINGS:
		if (dir) return;
		if (lsel < 4) menu_open_page(a, lsel);
		else if (lsel == 4) { lpage = L_RA; lsel = 0; if (!ra_name[0]) snprintf(ra_name, sizeof(ra_name), "%s", a->cfg.ra_user); }
		else if (lsel == 5) choose_rom_file(a);
		else { lpage = a->have_rom ? L_MAIN : L_NEED_ROM; lsel = a->have_rom ? 8 : 1; }
		break;
	case L_RA: {
		int ids[8];
		const int n2 = ra_items(ids);
		if (lsel >= n2) break;
		switch (ids[lsel]) {
		case RA_NAME: if (!dir) start_edit(6, ra_name); break;
		case RA_PASS: if (!dir) start_edit(7, ""); break;
		case RA_LOGIN:
			if (dir) break;
			ra_login(a, ra_name, ra_pass);
			memset(ra_pass, 0, sizeof(ra_pass));   /* (sent: not kept) */
			break;
		case RA_LOGOUT: if (!dir) { ra_logout(a); lsel = 0; flash("Logged out: the token was forgotten"); } break;
		case RA_ON: ra_enable(a, !a->cfg.ra_on); break;
		case RA_POPOPTS: if (!dir) { lpage = L_RAPOP; lsel = 0; } break;
		case RA_BACK: if (!dir) { lpage = L_SETTINGS; lsel = 4; } break;
		}
		break;
	}
	case L_PLAY:
		if (dir) return;
		switch (lsel) {
		case 0: lpage = L_ARCADE; lsel = ra_logged_in() && a->cfg.ra_on ? 0 : 1; break;
		case 1: a->cfg.play_plus = 1; app_start_session(a, true, false); break;
		case 2: plus_from = L_PLAY; lpage = L_PLUS; lsel = 0; break;
		case 3: lpage = L_MAIN; lsel = 0; break;
		}
		break;
	case L_RAPOP: {
		const int d = dir ? dir : 1;
		switch (lsel) {
		case 0: a->cfg.ra_popups = !a->cfg.ra_popups; break;
		case 1: a->cfg.ra_place = (a->cfg.ra_place + d + RA_PLACES) % RA_PLACES; ra_popup_test(a); break;
		case 2: a->cfg.ra_style = (a->cfg.ra_style + d + RA_STYLES) % RA_STYLES; ra_popup_test(a); break;
		case 3: {
			static const int secs[3] = { 3, 5, 8 };
			int i = a->cfg.ra_time <= 3 ? 0 : a->cfg.ra_time >= 8 ? 2 : 1;
			a->cfg.ra_time = secs[(i + d + 3) % 3];
			break;
		}
		case 4: a->cfg.ra_sound = !a->cfg.ra_sound; break;
		case 5: a->cfg.ra_indicators = !a->cfg.ra_indicators; break;
		case 6: if (!dir) ra_popup_test(a); break;
		case 7: if (!dir) { int ids[8]; const int n2 = ra_items(ids); lpage = L_RA; lsel = 0; for (int i = 0; i < n2; i++) if (ids[i] == RA_POPOPTS) lsel = i; } break;
		}
		break;
	}
	case L_ARCADE:
		if (dir) return;
		switch (lsel) {
		case 0:
			/* the arcade's game with the set's switches and none of the port's aids (Session.ra) */
			if (ra_busy()) { flash("Logging in to RetroAchievements: a moment"); break; }
			if (!ra_logged_in()) {
				lpage = L_RA; lsel = 0;
				if (!ra_name[0]) snprintf(ra_name, sizeof(ra_name), "%s", a->cfg.ra_user);
				flash("Log in with your retroachievements.org account first");
				break;
			}
			if (!a->cfg.ra_on) ra_enable(a, true);
			a->cfg.play_plus = 0;
			app_start_ra(a);
			break;
		case 1: a->cfg.play_plus = 0; app_start_session(a, false, false); break;
		case 2: lpage = L_PLAY; lsel = 0; break;
		}
		break;
	case L_PLUS:
		if (lsel < PLUS_OPTIONS) plus_option_step(&a->cfg.plus, lsel, dir);
		else if (lsel == PLUS_OPTIONS) { if (!dir) { lpage = L_RANDOM; lsel = 0; } }
		else if (!dir) { lpage = plus_from; lsel = 2; }
		break;
	case L_RANDOM: {
		if (lsel == 0) {
			/* the switch: off keeps the options and the seed for when it is on again */
			a->cfg.randomizer_on = !a->cfg.randomizer_on;
			if (a->cfg.randomizer_on && !(a->cfg.plus.random & RND_ANY)) a->cfg.plus.random |= RND_ENEMIES | RND_BOSS | RND_ITEMS;   /* (on with nothing to mix: the usual) */
			break;
		}
		const int o = PLUS_RND_FIRST + lsel - 1;
		if (o == PLUS_RND_SEED && !dir) {
			start_edit(5, "");
		} else if (o < PLUS_ALL_OPTIONS) {
			plus_option_step(&a->cfg.plus, o, dir);
			if (o == PLUS_RND_SEED) a->cfg.randomizer_on = 1;   /* (a seed chosen: an adventure to play) */
			if (o == PLUS_RND_SEED && (a->cfg.plus.random & RND_NEW_SEED)) {
				a->cfg.plus.random &= (uint8_t)~RND_NEW_SEED;   /* (a seed chosen is a seed to keep) */
				flash("New Seed Each Game is now Off: this seed is kept");
			}
		} else if (!dir) { lpage = L_PLUS; lsel = PLUS_OPTIONS; }
		break;
	}
	case L_PRACTICE:
		if (lsel < PR_SETUP_ITEMS) practice_item_step(&a->cfg.practice, lsel, dir ? dir : 1);
		else if (lsel == PR_SETUP_ITEMS) { if (!dir) launcher_start_practice(a); }
		else if (!dir) { lpage = L_MAIN; lsel = 3; }
		break;
	case L_TRAINING:
		switch (lsel) {
		case 0: a->cfg.play_plus = !a->cfg.play_plus; break;
		case 1: if (!dir) app_start_session(a, a->cfg.play_plus != 0, true); break;
		case 2: if (!dir) { plus_from = L_TRAINING; lpage = L_PLUS; lsel = 0; } break;
		case 3: if (!dir) { lpage = L_MAIN; lsel = 2; } break;
		}
		break;
	case L_COLORS: {
		const int d = dir ? dir : 1;
		ColorSet *mine = colors_edit(ed_ch, ed_set);
		if (!mine && lsel >= EC_NAME && lsel <= EC_DELETE) {
			flash("The built-in colours stay as they are: make your own from them");
			break;
		}
		switch (lsel) {
		case EC_CHAR: ed_ch = (ed_ch + d + COLOR_CHARS) % COLOR_CHARS; ed_set = ed_thing = ed_shade = ed_from = 0; break;
		case EC_SET: ed_set = (ed_set + d + colors_count(ed_ch)) % colors_count(ed_ch); break;
		case EC_NEW:
			if (dir) break;
			{
				const int made = colors_new(ed_ch, ed_set);
				if (made < 0) { flash("No room for another: delete one of this character's first"); break; }
				ed_set = made;
				lsel = EC_THING;
				ed_from = 0;
				colors_save(a);
				flash("A set of your own: change it as you like");
			}
			break;
		case EC_NAME: if (!dir) start_edit(3, mine->name); break;
		case EC_THING: { const int n = colors_things(ed_ch) + 1; ed_thing = (ed_thing + d + n) % n; ed_shade = 0; break; }
		case EC_FROM: {
			const ColorSet *from;
			ed_from = (ed_from + d + colors_count(ed_ch)) % colors_count(ed_ch);
			if (ed_from == ed_set) ed_from = (ed_from + d + colors_count(ed_ch)) % colors_count(ed_ch);
			if ((from = colors_at(ed_ch, ed_from)) != NULL) colors_borrow(mine, from, ed_ch, ed_what() ? ed_thing : -1);
			break;
		}
		case EC_HUE: case EC_BRIGHT: case EC_SAT: colors_shift(mine, ed_ch, ed_what() ? ed_thing : -1, lsel - EC_HUE, d); break;
		case EC_SHADE: if (ed_what()) ed_shade = (ed_shade + d + ed_what()->n) % ed_what()->n; break;
		case EC_RED: case EC_GREEN: case EC_BLUE: {
			const int sh = 5 * (lsel - EC_RED), at = ed_at();
			if (at < 0) { flash("Choose one part first: its shades are changed one by one"); break; }
			int v = ((mine->c[at] >> sh) & 31) + d;
			if (v < 0) v = 0;
			if (v > 31) v = 31;
			mine->c[at] = (uint16_t)((mine->c[at] & ~(31 << sh)) | (v << sh));
			break;
		}
		case EC_DELETE:
			if (dir) break;
			ed_set = colors_delete(ed_ch, ed_set);
			lsel = EC_SET;
			colors_save(a);
			break;
		case EC_BACK: if (!dir) { colors_save(a); lpage = L_MAIN; lsel = 7; } break;
		}
		break;
	}
	case L_SCORES:
		if (lsel == 0) scores_plus = !scores_plus;
		else if (!dir) { lpage = L_MAIN; lsel = 4; }
		break;
	case L_ONLINE:
		switch (lsel) {
		case 0: if (!dir) start_edit(0, a->cfg.player_name); break;
		case 1: if (!dir) host_game(a); break;
		case 2: if (!dir) start_edit(1, a->cfg.last_code); break;
		case 3: a->cfg.net_delay += dir ? dir : 1; if (a->cfg.net_delay > 4) a->cfg.net_delay = 0; if (a->cfg.net_delay < 0) a->cfg.net_delay = 4; break;
		case 4:
			if (!dir) { char now[16]; snprintf(now, sizeof(now), "%d", a->cfg.net_port); start_edit(4, now); break; }   /* (any port, typed) */
			{
				/* the next or the one before in the list (from one of your own: the list's first) */
				int at = -1;
				for (int i = 0; i < HOST_PORTS; i++) if (host_ports[i].port == a->cfg.net_port) at = i;
				a->cfg.net_port = host_ports[at < 0 ? 0 : (at + dir + HOST_PORTS) % HOST_PORTS].port;
			}
			break;
		case 5: if (!dir) { lpage = L_MAIN; lsel = 1; } break;
		}
		break;
	case L_HOST:
		if (n->phase != NP_HOST_LOBBY) { if (!dir) { np_leave(n); lpage = L_ONLINE; lsel = 1; } break; }
		switch (lsel) {
		case 0: {
			int want = n->max_players == 2 ? 4 : 2;
			np_set_cabinet(n, want);
			if (n->max_players != want) flash("Players 3 and 4 are in the game: it stays at 4");
			a->cfg.four_players = n->max_players == 4;
			break;
		}
		case 1: a->cfg.play_plus = !a->cfg.play_plus; break;
		case 2: if (!dir) { plus_from = L_HOST; lpage = L_PLUS; lsel = 0; } break;
		case 3: if (!dir) menu_open_page(a, 2); break;
		case 4:
			if (dir) break;
			n->set.dsw = (uint16_t)a->cfg.dsw;
			n->auto_delay = a->cfg.net_delay == 0;
			if (a->cfg.net_delay) n->set.delay = (uint8_t)a->cfg.net_delay;
			if (!np_start(n)) flash("Waiting for at least one more player");
			break;
		case 5: if (!dir) start_edit(2, ""); break;
		case 6: if (!dir) { np_leave(n); lpage = L_ONLINE; lsel = 1; } break;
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
	if (lpage != L_MAIN && lpage != L_NEED_ROM) sfx_back();
	switch (lpage) {
	case L_MAIN: break;
	case L_SETTINGS: lpage = a->have_rom ? L_MAIN : L_NEED_ROM; lsel = a->have_rom ? 8 : 1; break;
	case L_RA: memset(ra_pass, 0, sizeof(ra_pass)); lpage = L_SETTINGS; lsel = 4; break;
	case L_COLORS: colors_save(a); lpage = L_MAIN; lsel = 7; break;
	case L_PLAY: lpage = L_MAIN; lsel = 0; break;
	case L_ARCADE: lpage = L_PLAY; lsel = 0; break;
	case L_RAPOP: { int ids[8]; const int n2 = ra_items(ids); lpage = L_RA; lsel = 0; for (int i = 0; i < n2; i++) if (ids[i] == RA_POPOPTS) lsel = i; break; }
	case L_PLUS: lpage = plus_from; lsel = 2; break;
	case L_RANDOM: lpage = L_PLUS; lsel = PLUS_OPTIONS; break;
	case L_TRAINING: lpage = L_MAIN; lsel = 2; break;
	case L_SCORES: lpage = L_MAIN; lsel = 4; break;
	case L_PRACTICE: lpage = L_MAIN; lsel = 3; break;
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
		flash("Game code copied: paste it to your friends");
		sfx_select();
	} else if (lpage == L_JOIN && a->np->my_code[0]) {
		SDL_SetClipboardText(a->np->my_code);
		flash("Join-back code copied: send it to the host");
		sfx_select();
	}
}

static void move_sel(App *a, int d)
{
	int n = items_on(a);
	lsel = (lsel + n + d) % n;
	sfx_move();
}

bool launcher_event(App *a, const SDL_Event *e)
{
	/* the intro: a key, a button or a click skips it */
	if (intro_running()) {
		if (e->type == SDL_KEYDOWN || e->type == SDL_CONTROLLERBUTTONDOWN || e->type == SDL_MOUSEBUTTONDOWN) intro_skip();
		return e->type != SDL_KEYDOWN || (e->key.keysym.sym != SDLK_F11 && e->key.keysym.sym != SDLK_F12 && e->key.keysym.sym != SDLK_F4);
	}
	if (editing) {
		if (e->type == SDL_TEXTINPUT) {
			size_t l = strlen(edit_buf);
			int max = edit_target == 0 ? 15 : edit_target == 3 ? 12 : edit_target == 4 ? 5 : edit_target == 5 ? 8 : edit_target >= 6 ? 63 : 31;   /* names 15, a colour set's 12, a port 5, a seed 8, codes 31, RetroAchievements' 63 */
			const bool as_typed = edit_target >= 6;   /* (RetroAchievements' name and password: as typed) */
			for (const char *p = e->text.text; *p && (int)l < max; p++) edit_buf[l++] = as_typed ? *p : (char)toupper((unsigned char)*p);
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
						if (*p > ' ') edit_buf[l++] = edit_target >= 6 ? *p : (char)toupper((unsigned char)*p);
					edit_buf[l] = 0;
					SDL_free(clip);
				}
			}
			return true;
		}
		if (e->type == SDL_CONTROLLERBUTTONDOWN && e->cbutton.button == SDL_CONTROLLER_BUTTON_B) { finish_edit(a, false); return true; }
		if (e->type == SDL_MOUSEBUTTONDOWN && e->button.button == SDL_BUTTON_RIGHT) { finish_edit(a, false); return true; }
		return e->type == SDL_KEYUP || e->type == SDL_MOUSEBUTTONDOWN;
	}
	if (e->type == SDL_KEYDOWN) {
		switch (e->key.keysym.sym) {
		case SDLK_UP: move_sel(a, -1); return true;
		case SDLK_DOWN: move_sel(a, 1); return true;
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
		case SDL_CONTROLLER_BUTTON_DPAD_UP: move_sel(a, -1); return true;
		case SDL_CONTROLLER_BUTTON_DPAD_DOWN: move_sel(a, 1); return true;
		case SDL_CONTROLLER_BUTTON_DPAD_LEFT: activate(a, -1); return true;
		case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: activate(a, 1); return true;
		case SDL_CONTROLLER_BUTTON_A: case SDL_CONTROLLER_BUTTON_START: activate(a, 0); return true;
		case SDL_CONTROLLER_BUTTON_B: back(a); return true;
		case SDL_CONTROLLER_BUTTON_Y: copy_code(a); return true;
		}
		return true;
	}
	/* the mouse: point at a button, click it; the right button goes back */
	if (e->type == SDL_MOUSEMOTION) {
		int i = ui_hit(app_mouse_ui_x(e->motion.x), e->motion.y * UI_H / M92_SCREEN_H);
		if (i >= 0 && i != lsel && i < items_on(a)) { lsel = i; sfx_move(); }
		return true;
	}
	if (e->type == SDL_MOUSEBUTTONDOWN) {
		int x = app_mouse_ui_x(e->button.x), y = e->button.y * UI_H / M92_SCREEN_H;
		if (e->button.button == SDL_BUTTON_RIGHT) { back(a); return true; }
		if (e->button.button != SDL_BUTTON_LEFT) return true;
		int i = ui_hit(x, y);
		if (i >= 0 && i < items_on(a)) { lsel = i; activate(a, ui_hit_side(x, i)); }
		return true;
	}
	if (e->type == SDL_MOUSEWHEEL) {
		if (e->wheel.y) move_sel(a, e->wheel.y > 0 ? -1 : 1);
		return true;
	}
	return false;
}

void launcher_update(App *a)
{
	Netplay *n = a->np;
	/* a ROM set arrived some other way (dropped on the window) */
	if (lpage == L_NEED_ROM && a->have_rom) { lpage = L_MAIN; lsel = 0; }
	if (app_preparing(a)) { lpage = L_MAIN; lsel = 0; return; }   /* the loading screen: nothing else meanwhile */
	if (auto_browse_at && SDL_GetTicks() >= auto_browse_at && lpage == L_NEED_ROM && !a->menu_open) {
		auto_browse_at = 0;
		choose_rom_file(a);
	}
	if (lpage == L_HOST || lpage == L_JOIN || ((lpage == L_PLUS || lpage == L_RANDOM) && plus_from == L_HOST)) {
		if (n->host && n->phase == NP_HOST_LOBBY) {
			/* the rules the joiners are shown, and will play by */
			PlusRules pr;
			app_plus_rules(a, &pr);
			pr.on = a->cfg.play_plus ? 1 : 0;
			pr.wide = (uint8_t)app_wide_margin(a->cfg.widescreen);
			pr.no_slowdown = a->cfg.no_slowdown ? 1 : 0;
			plus_today(&pr);
			memcpy(n->set.plus, &pr, sizeof(n->set.plus));
		}
		np_tick(n, 0);
		if (n->phase == NP_PLAYING) {
			a->mode = MODE_NETGAME;
			PlusRules pr;
			memcpy(&pr, n->set.plus, sizeof(pr));
			if (pr.on && (pr.random & RND_ANY)) {
				char seed[10];
				plus_seed_text(plus_seed(&pr), seed);
				app_message(a, "ONLINE: YOU ARE PLAYER %d   SEED %s   ESC: MENU", n->my_slot + 1, seed);
			}
			else app_message(a, "ONLINE: YOU ARE PLAYER %d   ESC: MENU", n->my_slot + 1);
		} else if (n->phase == NP_ENDED) {
			snprintf(ended_text, sizeof(ended_text), "%s", n->end_reason);
			n->phase = NP_OFF;
			lpage = L_ENDED;
			lsel = 0;
		}
	}
	int count = items_on(a);
	if (lsel >= count) lsel = count - 1;
}

/* ---- drawing ---------------------------------------------------------------------------- */
#define COL_X 120
#define COL_W 520
#define BTN_H 70
#define BTN_GAP 8
#define INFO_X 720
#define INFO_W 490

#define P_MAIN "+:Arrows:Move|A:Enter:Select|B:Esc:Back"
#define P_SET "+:Arrows:Move|+:Left/Right:Change|A:Enter:Select|B:Esc:Back"

/* an info panel that scrolls by itself when its writing is longer than it (heading() and body() draw that much
 * higher; their y and what they return stay as laid out) */
static int info_off;
static void info_begin(const void *key, int band_y, int band_h, double t)
{
	info_off = ui_scroll_begin(key, band_y + 16, band_y + band_h - 16, t);
}
static void info_end(int y)
{
	ui_scroll_end(y - info_off, info_off);
	info_off = 0;
}

static int heading(UiCanvas *c, int x, int y, const char *s)
{
	char up[96];
	size_t i = 0;
	for (; s[i] && i < sizeof(up) - 1; i++) up[i] = (s[i] >= 'a' && s[i] <= 'z') ? (char)(s[i] - 32) : s[i];
	up[i] = 0;
	ui_text_ex(c, FONT_ARCADE, 36, x, y - info_off, up, UI_RGBA(255, 232, 160, 255), UI_RGBA(240, 160, 60, 255), UI_RGBA(40, 14, 4, 255), 3,
		UI_RGBA(0, 0, 0, 150));
	if (!ui_retro()) {
		/* (Modern: a gold line under it, fading out to the right) */
		const int lw = ui_text_width(FONT_ARCADE, 36, up) + 60;
		for (int i = 0; i < lw; i++) ui_fill_rect(c, x + i, y - info_off + 44, 1, 2, UI_RGBA(240, 190, 100, 200 - 200 * i / lw));
	}
	return y + (ui_retro() ? 34 : 52);   /* (Retro: the game's lines are closer) */
}

static int body(UiCanvas *c, int x, int y, int w, const char *s, uint32_t col)
{
	return ui_wrap(c, FONT_TEXT, 27, x, y - info_off, w, s, col) + info_off + 8;
}

static int players_list(App *a, UiCanvas *c, int x, int y)
{
	Netplay *n = a->np;
	char t[96];
	snprintf(t, sizeof(t), "Players %d of %d", np_player_count(n), n->max_players);
	y = heading(c, x, y, t);
	for (int s = 0; s < n->max_players; s++) {
		bool me = s == n->my_slot;
		if (me) ui_band(c, x - 20, y - 2, INFO_W - 20, 44, UI_RGBA(120, 30, 14, 150));
		snprintf(t, sizeof(t), "%dP", s + 1);
		static const uint32_t pc[4] = { UI_RGBA(255, 90, 80, 255), UI_RGBA(90, 160, 255, 255), UI_RGBA(110, 220, 110, 255), UI_RGBA(255, 210, 70, 255) };
		ui_text_ex(c, FONT_ARCADE, 34, x, y, t, pc[s], pc[s], UI_RGBA(20, 10, 6, 255), 3, 0);
		if (n->slot_used[s]) {
			snprintf(t, sizeof(t), "%s%s%s", n->slot_name[s], s == 0 ? "  (host)" : "", me ? "  (you)" : "");
			ui_text(c, FONT_TEXT_BOLD, 28, x + 70, y + 3, t, me ? UI_CREAM : UI_RGBA(220, 214, 230, 255));
		} else {
			ui_text(c, FONT_TEXT, 28, x + 70, y + 3, "waiting...", UI_RGBA(130, 124, 150, 255));
		}
		y += 48;
	}
	return y;
}

static void rom_line(App *a, UiCanvas *c, int y)
{
	char t[200];
	if (a->have_rom) {
		snprintf(t, sizeof(t), "%s  [%s]   -   %s   -   verified", a->roms.info.title, a->roms.info.set, a->roms.info.words);
		int w = ui_text_width(FONT_TEXT_BOLD, 26, t);
		ui_band(c, UI_W / 2 - w / 2 - 120, y - 6, w + 240, 44, UI_RGBA(0, 0, 10, 150));
		ui_text(c, FONT_TEXT_BOLD, 26, UI_W / 2 - w / 2, y, t, UI_RGBA(170, 235, 175, 255));
	}
}

static void code_box(UiCanvas *c, int x, int y, int w, const char *code)
{
	ui_band(c, x - 30, y, w + 60, 86, UI_RGBA(90, 26, 10, 200));
	ui_band(c, x - 30, y, w + 60, 3, UI_RGBA(255, 210, 120, 220));
	ui_band(c, x - 30, y + 83, w + 60, 3, UI_RGBA(255, 210, 120, 220));
	int tw = ui_text_width(FONT_ARCADE, 54, code);
	ui_text_ex(c, FONT_ARCADE, 54, x + (w - tw) / 2, y + 12, code, UI_RGBA(255, 250, 220, 255), UI_RGBA(255, 180, 50, 255),
		UI_RGBA(50, 14, 4, 255), 4, UI_RGBA(0, 0, 0, 160));
}

static const char *settings_help[] = {
	"Window size, fullscreen, sharp or smooth pixels, scanlines and the frame counter.",
	"How loud the game is, how loud this music is, and the sound's latency.",
	"The arcade's own switches: lives, difficulty, coins, demo sounds, two or four players.",
	"Choose each player's keys. Game pads work by themselves.",
	"Earn RetroAchievements in offline Arcade games: log in with your retroachievements.org account.",
	"Your own copy of the arcade game: MAME's hook.zip (World), hooku.zip (US) or hookj.zip (Japan).",
	"Back to the main menu.",
};

/* the scores page: the three best of each of the five, as the game keeps them */
static void draw_scores(App *a, UiCanvas *c, const UiArt *art)
{
	static const char *who[5] = { "Peter Pan", "Rufio", "Ace", "Pockets", "Thudbutt" };
	static const char *rank[3] = { "1ST", "2ND", "3RD" };
	uint8_t t[240];
	hiscore_read(a, scores_plus != 0, t);
	ui_band(c, 500, 176, UI_W - 560, 684, UI_RGBA(0, 0, 12, 170));
	for (int ch = 0; ch < 5; ch++) {
		int y = 196 + ch * 132;
		if (art && art->portrait[ch].px) ui_blit_scaled(c, &art->portrait[ch], 530, (float)y + 4, 1.6f, 255, false);
		ui_text_ex(c, FONT_ARCADE, 30, 640, y, who[ch], UI_RGBA(255, 232, 160, 255), UI_RGBA(240, 160, 60, 255), UI_RGBA(40, 14, 4, 255), 3, 0);
		for (int r = 0; r < 3; r++) {
			const uint8_t *e = &t[(ch * 3 + r) * 16];
			char s[48], name[4] = { 0 };
			for (int i = 0; i < 3; i++) name[i] = e[9 + i] >= 0x20 && e[9 + i] < 0x7f ? (char)e[9 + i] : ' ';
			int ry = y + 38 + r * 28;
			ui_text(c, FONT_TEXT_BOLD, 26, 640, ry, rank[r], r ? UI_DIM : UI_GOLD);
			snprintf(s, sizeof(s), "%u", (unsigned)hiscore_entry_score(e));
			ui_text(c, FONT_TEXT_BOLD, 26, 900 - ui_text_width(FONT_TEXT_BOLD, 26, s), ry, s, UI_CREAM);
			ui_text(c, FONT_TEXT_BOLD, 26, 950, ry, name, UI_CYAN);
		}
	}
}

static void draw_page(App *a, UiCanvas *c, double t);
static void draw_page_cb(void *ctx, UiCanvas *c, double t) { draw_page((App *)ctx, c, t); }

/* the loading screen: what is taken from the ROM set when it is first used, with a bar */
static void draw_preparing(App *a, UiCanvas *c, double t)
{
	const char *what = "";
	const float p = app_prepare_progress(a, &what);
	char s[96];
	ui_scene_draw(c, t, 130);
	ui_page_title(c, "Getting Ready", t);
	ui_band(c, 80, 250, UI_W - 160, 470, UI_RGBA(0, 0, 12, 170));
	int y = heading(c, 200, 280, "Unpacking your ROM set");
	y = body(c, 200, y, UI_W - 400, "The title screen's pictures are not part of this program: they are made from "
		"your own ROM set by playing the arcade game's attract mode, unseen. This happens once for each ROM set, and "
		"takes a few seconds; next time it is already done.", UI_CREAM);
	/* the bar */
	const int bx = 200, bw = UI_W - 400, by = y + 40, bh = 44;
	ui_round_rect(c, bx, by, bw, bh, 12, UI_RGBA(20, 14, 10, 230), UI_RGBA(36, 24, 14, 230), UI_GOLD, 3);
	const int fw = (int)((float)(bw - 12) * (p < 0 ? 0 : p > 1 ? 1 : p));
	if (fw > 16) ui_round_rect(c, bx + 6, by + 6, fw, bh - 12, 8, UI_RGBA(255, 214, 120, 255), UI_RGBA(214, 132, 40, 255), 0, 0);
	snprintf(s, sizeof(s), "%s...   %d%%", what, (int)(p * 100.0f));
	ui_text(c, FONT_TEXT, 28, (UI_W - ui_text_width(FONT_TEXT, 28, s)) / 2, by + bh + 22, s, UI_GOLD);
	ui_text(c, FONT_TEXT, 22, UI_W - 30 - ui_text_width(FONT_TEXT, 22, "v" HOOK_VERSION), 14, "v" HOOK_VERSION, UI_DIM);
	ui_prompts(c, "");
}

void launcher_draw(App *a, UiCanvas *c, double t)
{
	if (app_preparing(a)) { draw_preparing(a, c, t); return; }
	if (lpage == L_MAIN && intro_draw(c, t, draw_page_cb, a)) return;   /* the title's arrival */
	draw_page(a, c, t);
}

static void draw_page(App *a, UiCanvas *c, double t)
{
	Netplay *n = a->np;
	UiItem it[UI_MAX_ITEMS];
	int count = page_items(a, it);
	char s[256];
	int y;
	bool sub = lpage != L_MAIN && lpage != L_NEED_ROM;
	const UiArt *art = a->have_rom ? ui_get_art() : NULL;
	if (art && !art->logo.px) art = NULL;
	ui_scene_draw(c, t, sub ? 130 : 0);
	const char *prompts = P_MAIN;
	switch (lpage) {
	case L_MAIN:
		if (art) {
			/* Captain Hook's own hook, rising from the corner */
			if (art->hook.px && !intro_running()) {
				/* facing into the screen (the intro brings it here) */
				intro_hook_draw(c, &art->hook, t);
			}
			/* the game's logo, as big as fits above the menu */
			float ls = 250.0f / art->logo.h;
			if (ls * art->logo.w > 640) ls = 640.0f / art->logo.w;
			if (ls > 2.0f && ls < 2.4f) ls = 2.0f;   /* whole pixels when it is close */
			/* Retro: the list in its column at the left and the logo at the right, larger */
			if (ui_retro()) ls = 3.0f * art->logo.w > 600 ? 2.0f : 3.0f;
			float lx = ui_retro() ? 900 - art->logo.w * ls / 2 : UI_W / 2 - art->logo.w * ls / 2;
			const float ly = ui_retro() ? 60.0f : 12.0f;
			if (art->logo_shadow.px) ui_blit_scaled(c, &art->logo_shadow, lx - 8 * ls + 6, ly - 8 * ls + 10, ls, 255, true);
			ui_blit_scaled(c, &art->logo, lx, ly, ls, 255, ls != 2.0f && ls != 3.0f);
		} else {
			ui_logo(c, UI_W / 2, 10, 250, t);
		}
		if (ui_retro()) {
			const int sy = art ? 60 + (int)(art->logo.h * (3.0f * art->logo.w > 600 ? 2.0f : 3.0f)) + 30 : 300;
			ui_text(c, FONT_FANCY, 60, 900 - ui_text_width(FONT_FANCY, 60, "Recompiled for PC") / 2, sy, "Recompiled for PC", UI_GOLD);
			ui_text(c, FONT_FANCY, 60, 900 - ui_text_width(FONT_FANCY, 60, "Irem, 1992") / 2, sy + 44, "Irem, 1992", UI_CREAM);
			ui_menu(c, 110, 150, 400, 54, 6, it, count, lsel, t);
		} else {
			ui_text_ex(c, FONT_FANCY, 34, UI_W / 2 - ui_text_width(FONT_FANCY, 34, "Recompiled for PC   -   Irem, 1992") / 2, 280,
				"Recompiled for PC   -   Irem, 1992", UI_CREAM, UI_RGBA(230, 210, 170, 255), UI_RGBA(10, 6, 20, 200), 2, 0);
			ui_menu(c, UI_W / 2 - 260, 336, 520, 44, 2, it, count, lsel, t);   /* (its card between the words above and the set's line below) */
		}
		rom_line(a, c, 836);
		break;
	case L_NEED_ROM:
		ui_logo(c, UI_W / 2, 6, 200, t);
		ui_band(c, 80, 250, UI_W - 160, 330, UI_RGBA(0, 0, 12, 170));
		y = heading(c, 200, 272, "Welcome aboard, matey!");
		y = body(c, 200, y, UI_W - 400, "This needs your own copy of the arcade game: MAME's ROM set hook.zip "
			"(World version), hooku.zip (US) or hookj.zip (Japan; these two need hook.zip in the same folder). Find it "
			"with the browser, or drop it on this window. A folder of its unzipped ROMs works too: pick any file in it. "
			"It is only read, never changed, and remembered for next time.", UI_CREAM);
		if (a->rom_error[0]) body(c, 200, y + 2, UI_W - 400, a->rom_error, UI_RED);
		ui_menu(c, UI_W / 2 - 300, 610, 600, BTN_H, BTN_GAP, it, count, lsel, t);
		break;
	case L_SETTINGS:
		ui_page_title(c, "Settings", t);
		ui_menu(c, UI_W / 2 - 280, 196, 560, 62, 8, it, count, lsel, t);   /* (seven: shorter than the others, above the help) */
		ui_band(c, 140, 700, UI_W - 280, 100, UI_RGBA(0, 0, 12, 150));
		{
			const char *h = settings_help[lsel < 7 ? lsel : 6];
			int w = ui_text_width(FONT_TEXT, 28, h);
			if (w < UI_W - 360) ui_text(c, FONT_TEXT, 28, (UI_W - w) / 2, 734, h, UI_CREAM);
			else body(c, 200, 716, UI_W - 400, h, UI_CREAM);
		}
		break;
	case L_RA:
		ui_page_title(c, "RetroAchievements", t);
		ui_menu(c, COL_X, 230, COL_W, BTN_H, BTN_GAP + 2, it, count, lsel, t);
		ui_band(c, INFO_X - 40, 210, INFO_W + 80, 620, UI_RGBA(0, 0, 12, 160));
		info_begin("ra", 210, 620, t);
		y = heading(c, INFO_X, 232, ra_logged_in() ? "Logged in" : ra_busy() ? "Logging in" : "Not logged in");
		y = body(c, INFO_X, y, INFO_W - 20, ra_status(), ra_logged_in() ? UI_RGBA(190, 255, 190, 255) : UI_RGBA(255, 210, 160, 255));
		y = heading(c, INFO_X, y + 14, "Casual mode");
		y = body(c, INFO_X, y, INFO_W - 20, "Earn the achievements made for the arcade game on retroachievements.org: choose "
			"Play, Arcade, With RetroAchievements. The game is then played as the arcade's, with the switches the set was made with. "
			"Not online, nor in Plus, Training, Practice or replays. Hardcore is not offered: RetroAchievements does not allow it "
			"for recompilations.", UI_CREAM);
		y = heading(c, INFO_X, y + 14, "Your account");
		y = body(c, INFO_X, y, INFO_W - 20, "Your password is sent once, to log in, and never kept: only the login token is (in hook.ini). "
			"No account yet? Make one at retroachievements.org.", UI_CREAM);
		info_end(y);
		prompts = editing && edit_target >= 6 ? "A:Enter:Keep|X:Ctrl+V:Paste|B:Esc:Cancel" : P_SET;
		break;
	case L_RAPOP: {
		static const char *help[8] = {
			"On: a pop-up with the badge when you earn one. Off: a line of text over the game instead.",
			"Where the pop-ups show. The challenges and progress stay in a bottom corner.",
			"Classic: badge, title and description. Compact: a smaller bar. Badge Only: the badge and its points.",
			"How long each pop-up stays on the screen.",
			"A chime when you earn an achievement.",
			"The badge of a challenge you are attempting, and the count of one you are working on, small in a corner.",
			"Shows a pop-up as these options make it. Nothing is earned.",
			"Back.",
		};
		ui_page_title(c, "Pop-Up Options", t);
		ui_menu(c, UI_W / 2 - 380, 176, 760, 58, 6, it, count, lsel, t);
		ui_band(c, 140, 700, UI_W - 280, 90, UI_RGBA(0, 0, 12, 150));
		ui_wrap(c, FONT_TEXT, 28, 170, 720, UI_W - 340, help[lsel < 8 ? lsel : 7], UI_CREAM);
		prompts = P_SET;
		break;
	}
	case L_ARCADE:
		ui_page_title(c, "Arcade", t);
		ui_menu(c, COL_X, 250, COL_W, BTN_H, BTN_GAP + 6, it, count, lsel, t);
		ui_band(c, INFO_X - 40, 210, INFO_W + 80, 620, UI_RGBA(0, 0, 12, 160));
		info_begin("arcade", 210, 620, t);
		y = heading(c, INFO_X, 232, "With RetroAchievements");
		y = body(c, INFO_X, y, INFO_W - 20, "The arcade game as the achievements were made for it: 1 Coin 1 Credit, a 2-player "
			"cabinet, 2 lives, Normal difficulty. No hit boxes, enemy health, inputs, autofire, widescreen or No Slowdown in "
			"this game. Your own settings are kept for your other games. Save states and rewind still work (casual mode).", UI_CREAM);
		y = body(c, INFO_X, y + 6, INFO_W - 20, ra_logged_in() || ra_busy() ? ra_status() : "Not logged in: choosing it takes you to the login page first.",
			ra_logged_in() ? UI_RGBA(190, 255, 190, 255) : UI_RGBA(255, 210, 160, 255));
		y = heading(c, INFO_X, y + 14, "Without RetroAchievements");
		y = body(c, INFO_X, y, INFO_W - 20, "Your own Arcade Switches, display aids and widescreen. No achievements are earned.", UI_CREAM);
		info_end(y);
		prompts = P_MAIN;
		break;
	case L_PLAY:
	case L_TRAINING: {
		const bool train = lpage == L_TRAINING;
		ui_page_title(c, train ? "Training" : "Play", t);
		ui_menu(c, COL_X, 250, COL_W, BTN_H, BTN_GAP + 6, it, count, lsel, t);
		ui_band(c, INFO_X - 40, 210, INFO_W + 80, 560, UI_RGBA(0, 0, 12, 160));
		info_begin(train ? "train" : "play", 210, 560, t);
		if (train) {
			y = heading(c, INFO_X, 232, "The practice room");
			y = body(c, INFO_X, y, INFO_W - 20, "A game where your health, your lives and the clock are held (each can be let go in the pause menu), "
				"with the hit boxes, the enemies' health, your inputs and the game's state names to show. Save states, rewind, "
				"frame step (F8) and slow motion work as in any game. No scores are kept.", UI_CREAM);
		} else {
			y = heading(c, INFO_X, 232, "Arcade");
			y = body(c, INFO_X, y, INFO_W - 20, "The game exactly as it was in 1992.", UI_CREAM);
			y = heading(c, INFO_X, y + 14, "Plus");
			y = body(c, INFO_X, y, INFO_W - 20, "The same game with its rules changed: your choice of speed, tougher and quicker enemies, "
				"and more. Plus keeps its own high scores.", UI_CREAM);
		}
		y = heading(c, INFO_X, y + 14, "Plus is set to");
		{ PlusRules pr; app_plus_rules(a, &pr); plus_summary(&pr, s, sizeof(s)); }
		y = body(c, INFO_X, y, INFO_W - 20, s, UI_RGBA(190, 255, 190, 255));
		info_end(y);
		prompts = train ? P_SET : P_MAIN;
		break;
	}
	case L_PRACTICE:
		ui_page_title(c, "Practice", t);
		ui_menu(c, UI_W / 2 - 360, 160, 720, 54, 5, it, count, lsel, t);
		ui_band(c, 140, 790, UI_W - 280, 90, UI_RGBA(0, 0, 12, 150));
		ui_wrap(c, FONT_TEXT, 28, 170, 806, UI_W - 340, lsel < PR_SETUP_ITEMS ? practice_item_help(lsel) : lsel == PR_SETUP_ITEMS ?
			"Pick a combo from the pause menu: it lights up as you land it, and the game can show it. Reset Training (R, or Coin) puts you both back." :
			"Back.", UI_CREAM);
		prompts = P_SET;
		break;
	case L_PLUS:
		ui_page_title(c, "Plus Options", t);
		ui_menu(c, UI_W / 2 - 320, 176, 640, 58, 6, it, count, lsel, t);
		ui_band(c, 140, 770, UI_W - 280, 90, UI_RGBA(0, 0, 12, 150));
		{
			const char *h = lsel < PLUS_OPTIONS ? plus_option_help(lsel) : lsel == PLUS_OPTIONS ?
				"Mix up the adventure: who comes, how tough they are, and what lies about. A seed makes the same one again." :
				plus_from == L_HOST ? "Everyone in the game plays by these rules." : "Back.";
			ui_wrap(c, FONT_TEXT, 28, 170, 790, UI_W - 340, h, UI_CREAM);
		}
		prompts = P_SET;
		break;
	case L_RANDOM:
		ui_page_title(c, "Randomizer", t);
		ui_menu(c, UI_W / 2 - 380, 176, 760, 58, 6, it, count, lsel, t);
		ui_band(c, 140, 770, UI_W - 280, 90, UI_RGBA(0, 0, 12, 150));
		{
			const char *h = lsel == 0 ? "Off: games are played without the randomizer. The choices below and the seed are kept for when you turn it on again." :
				lsel - 1 + PLUS_RND_FIRST < PLUS_ALL_OPTIONS ? plus_option_help(lsel - 1 + PLUS_RND_FIRST) :
				plus_from == L_HOST ? "Everyone in the game plays this adventure." : "Back.";
			ui_wrap(c, FONT_TEXT, 28, 170, 790, UI_W - 340, h, UI_CREAM);
		}
		prompts = editing && edit_target == 5 ? "A:Enter:Use|X:Ctrl+V:Paste|B:Esc:Cancel" : P_SET;
		break;
	case L_COLORS: {
		ui_page_title(c, "Colors", t);
		ui_menu(c, 60, 154, 590, 39, 5, it, count, lsel, t);
		const ColorSet *cs = colors_at(ed_ch, ed_set);
		const bool mine = colors_is_custom(ed_ch, ed_set);
		const int px = 690, py = 158, pw = 540, ph = 668;
		ui_round_rect(c, px, py, pw, ph, 18, UI_RGBA(30, 34, 66, 235), UI_RGBA(14, 16, 36, 235), UI_RGBA(240, 200, 110, 255), 3);
		if (cs) {
			/* the shades of the part being changed, the one that is changed alone marked; of a built-in set, every part's middle one */
			const ColorThing *g = ed_what();
			const int n = mine && g ? g->n : colors_things(ed_ch);
			for (int k = 0; k < n; k++) {
				const ColorThing *q = colors_thing(ed_ch, k);
				const int sx = px + pw / 2 - n * 22 + k * 44, sy = py + 14, at = mine && g ? g->at[k] : q->at[q->n / 2];
				const bool on = mine && g && k == ed_shade && lsel >= EC_SHADE && lsel <= EC_BLUE;
				ui_fill_rect(c, sx - (on ? 4 : 1), sy - (on ? 4 : 1), 38 + (on ? 8 : 2), 34 + (on ? 8 : 2), on ? UI_GOLD : UI_RGBA(0, 0, 0, 255));
				ui_fill_rect(c, sx, sy, 38, 34, 0xff000000u | colors_rgb(cs->c[at]));
			}
			/* the character in them: standing, and three of its moves. The part (or the one shade) being chosen winks
			 * white, to show what it is */
			const bool winks = mine && ((int)(t * 3.0) & 1);
			const int wink = winks && lsel >= EC_SHADE && lsel <= EC_BLUE && ed_at() > 0 ? ed_at() : 0;
			const ColorThing *what = winks && lsel == EC_THING ? g : NULL;
			colors_draw_pose(a, c, ed_ch, 0, cs->c, px + 110, py + 400, 4, wink, what);
			colors_draw_pose(a, c, ed_ch, 1, cs->c, px + 290, py + 400, 3, wink, what);
			colors_draw_pose(a, c, ed_ch, 2, cs->c, px + 110, py + 640, 3, wink, what);
			colors_draw_pose(a, c, ed_ch, 3, cs->c, px + 400, py + 648, 2, wink, what);
			snprintf(s, sizeof(s), "%s  -  %s", colors_character(ed_ch), cs->name);
			ui_text(c, FONT_TEXT_BOLD, 26, px + pw / 2 - ui_text_width(FONT_TEXT_BOLD, 26, s) / 2, py + 62, s, UI_CREAM);
		}
		ui_band(c, 60, 838, UI_W - 120, 64, UI_RGBA(0, 0, 12, 150));
		{
			static const char *const help[EC_ITEMS] = {
				"Whose colours.", "The game's own, six costumes, and those you make.",
"A copy of the colours shown, yours to change.", "What your set is called.",
				"What to colour: it winks on the pictures. Or all of it but the skin.", "That part as another set has it: mix the costumes.",
				"Turn its colours round the wheel.", "Darker or lighter.", "Duller or stronger.",
				"To change a single shade of it: which one.", "How much red is in the shade (0 to 31, as the arcade board counts).", "How much green.", "How much blue.",
				"Throw this set away.", "Your sets are saved.",
			};
			const char *h = lsel < EC_ITEMS ? help[lsel] : "";
			ui_text(c, FONT_TEXT, 24, (UI_W - ui_text_width(FONT_TEXT, 24, h)) / 2, 858, h, UI_CREAM);
		}
		prompts = P_SET;
		break;
	}
	case L_SCORES:
		ui_page_title(c, "High Scores", t);
		ui_menu(c, 60, 250, 400, BTN_H, BTN_GAP + 6, it, count, lsel, t);
		draw_scores(a, c, art);
		prompts = P_SET;
		break;
	case L_ONLINE:
		ui_page_title(c, "Play Online", t);
		ui_menu(c, COL_X, 230, COL_W, BTN_H, BTN_GAP + 6, it, count, lsel, t);
		ui_band(c, INFO_X - 40, 210, INFO_W + 80, 600, UI_RGBA(0, 0, 12, 160));
		info_begin(lsel == 3 ? "online3" : lsel == 4 ? "online4" : "online", 210, 600, t);
		y = heading(c, INFO_X, 232, "No accounts, no server");
		y = body(c, INFO_X, y, INFO_W - 20, "Host: you get a game code to send your friends. Join: paste a friend's code. "
			"Your router is asked to open the way by itself, and friends on your own network are found too.", UI_CREAM);
		y = heading(c, INFO_X, y + 14, "Same game for all");
		y = body(c, INFO_X, y, INFO_W - 20, "Everyone needs the same ROM set. Compare these words:", UI_CREAM);
		ui_text_ex(c, FONT_ARCADE, 38, INFO_X, y + 2 - info_off, a->roms.info.words, UI_RGBA(190, 255, 190, 255), UI_RGBA(90, 210, 100, 255),
			UI_RGBA(6, 30, 10, 255), 3, 0);
		y += ui_retro() ? 34 : 52;
		if (lsel == 3) {
			y = heading(c, INFO_X, y + 4, "Input delay");
			y = body(c, INFO_X, y, INFO_W - 20, "How many frames your controls wait so that everyone's arrive in time. Auto picks it from the ping "
				"when the game starts: the lowest that keeps the picture steady.", UI_CREAM);
		} else if (lsel == 4) {
			const char *what = "your own";
			for (int i = 0; i < HOST_PORTS; i++) if (host_ports[i].port == a->cfg.net_port) what = host_ports[i].what;
			snprintf(s, sizeof(s), "Host port %d: %s", a->cfg.net_port, what);
			y = heading(c, INFO_X, y + 4, s);
			y = body(c, INFO_X, y, INFO_W - 20, "Your router is asked to open the port by itself, so most of the time there is nothing to do. "
				"If it will not, try one it may already let through (left and right), or type your own (Enter). "
				"If Windows asks about the firewall the first time you host, choose Allow.", UI_CREAM);
		}
		info_end(y);
		if (art) {
			/* the Lost Boys, as the character select shows them: in a row below the menu, whatever is chosen (they once
			 * stood over its foot, hiding Back and its cursor, and came and went with the choice) */
			int total = 0, tallest = 0, shown = 0;
			for (int i = 0; i < ART_PORTRAITS; i++)
				if (art->portrait[i].px) { total += art->portrait[i].w; if (art->portrait[i].h > tallest) tallest = art->portrait[i].h; shown++; }
			if (shown) {
				const int gap = 10;
				float scale = (float)(COL_W - gap * (shown - 1)) / (float)total;
				if (scale * (float)tallest > 104.0f) scale = 104.0f / (float)tallest;   /* (between Back and the prompts) */
				float px = (float)COL_X + ((float)COL_W - (float)total * scale - (float)(gap * (shown - 1))) / 2.0f;
				const float py = 884.0f - (float)tallest * scale;
				for (int i = 0; i < ART_PORTRAITS; i++) {
					const UiCanvas *p = &art->portrait[i];
					if (!p->px) continue;
					ui_blit_scaled(c, p, px, py, scale, 255, false);
					px += (float)p->w * scale + (float)gap;
				}
			}
		}
		if (editing && (edit_target == 0 || edit_target == 4)) prompts = "A:Enter:Keep|B:Esc:Cancel";
		else prompts = P_SET;
		break;
	case L_HOST:
		ui_page_title(c, "Hosting", t);
		ui_menu(c, COL_X, 200, COL_W, 66, 10, it, count, lsel, t);
		ui_band(c, INFO_X - 40, 200, INFO_W + 80, 640, UI_RGBA(0, 0, 12, 160));
		if (n->phase == NP_HOST_SETUP) {
			y = heading(c, INFO_X, 226, "Getting ready...");
			body(c, INFO_X, y, INFO_W - 20, n->status, UI_CREAM);
			break;
		}
		y = heading(c, INFO_X, 218, "Your game code");
		code_box(c, INFO_X, y, INFO_W - 20, n->code);
		y += 100;
		y = body(c, INFO_X, y, INFO_W - 20, n->status, n->upnp_ok || n->pmp_ok ? UI_GREEN : UI_RGBA(255, 220, 120, 255));
		if (n->nat_detail[0]) { ui_text(c, FONT_TEXT, 22, INFO_X, y, n->nat_detail, UI_DIM); y += 30; }
		{
			char d[32];
			if (a->cfg.net_delay) snprintf(s, sizeof(s), "Input delay: %s", delay_text(a, d, sizeof(d)));
			else if (np_player_count(n) > 1) snprintf(s, sizeof(s), "Input delay: Auto (%d frames at %d ms)", np_delay_for(np_ping(n), np_player_count(n)), np_ping(n));
			else snprintf(s, sizeof(s), "Input delay: Auto (by the ping, when the game starts)");
			ui_text(c, FONT_TEXT, 24, INFO_X, y + 2, s, UI_DIM);
			y += 34;
		}
		players_list(a, c, INFO_X, y + 4);
		prompts = "+:Arrows:Move|A:Enter:Select|Y:C:Copy Code|B:Esc:Close";
		break;
	case L_JOIN:
		ui_page_title(c, "Joining", t);
		ui_menu(c, COL_X, 230, COL_W, BTN_H, BTN_GAP, it, count, lsel, t);
		ui_band(c, INFO_X - 40, 200, INFO_W + 80, 640, UI_RGBA(0, 0, 12, 160));
		y = body(c, INFO_X, 226, INFO_W - 20, n->status, UI_CREAM);
		if (n->phase == NP_JOIN_LOBBY || n->phase == NP_STARTING) {
			bool same = !strcmp(n->host_rom_words, a->roms.info.words);
			y = heading(c, INFO_X, y + 6, "The host's ROM set");
			ui_text_ex(c, FONT_ARCADE, 36, INFO_X, y, n->host_rom_words, same ? UI_GREEN : UI_RED, same ? UI_GREEN : UI_RED,
				UI_RGBA(10, 10, 10, 255), 3, 0);
			y += 46;
			ui_text(c, FONT_TEXT_BOLD, 26, INFO_X, y, same ? "The same as yours" : "Different from yours!", same ? UI_GREEN : UI_RED);
			y += 40;
			snprintf(s, sizeof(s), "Cabinet: %d players", n->max_players);
			ui_text(c, FONT_TEXT, 26, INFO_X, y, s, UI_DIM);
			{
				/* the host's rules, as they stand */
				PlusRules pr;
				memcpy(&pr, n->set.plus, sizeof(pr));
				plus_clamp(&pr);
				plus_summary(&pr, s, sizeof(s));
				y = ui_wrap(c, FONT_TEXT, 24, INFO_X, y + 34, INFO_W - 20, s, UI_RGBA(190, 255, 190, 255)) - 34;
			}
			y = players_list(a, c, INFO_X, y + 44);
			ui_text(c, FONT_TEXT, 26, INFO_X, y + 6, "The host starts the game", UI_DIM);
		}
		if (n->phase == NP_JOINING && net_ms() - n->join_started > 4000 && n->my_code[0]) {
			y = heading(c, INFO_X, y + 10, "Not connecting?");
			y = body(c, INFO_X, y, INFO_W - 20, "Send the host this join-back code. They choose Add a Join-Back Code "
				"and type it. Keep this screen open.", UI_CREAM);
			code_box(c, INFO_X, y + 4, INFO_W - 20, n->my_code);
		}
		prompts = "A:Enter:Leave|Y:C:Copy Code";
		break;
	case L_ENDED:
		ui_page_title(c, "Online", t);
		ui_band(c, 80, 250, UI_W - 160, 300, UI_RGBA(0, 0, 12, 170));
		body(c, 200, 290, UI_W - 400, ended_text, UI_CREAM);
		ui_menu(c, UI_W / 2 - 200, 600, 400, BTN_H, BTN_GAP, it, count, lsel, t);
		prompts = "A:Enter:OK";
		break;
	}
	if (lpage == L_MAIN || lpage == L_NEED_ROM)
		ui_text(c, FONT_TEXT, 22, UI_W - 30 - ui_text_width(FONT_TEXT, 22, "v" HOOK_VERSION), 14, "v" HOOK_VERSION, UI_DIM);
	if (editing && (edit_target == 1 || edit_target == 2)) {
		/* the code entry over everything */
		ui_dim(c, 170);
		int by = 280;
		const char *title = edit_target == 2 ? "Join-back code" : "Enter the game code";
		int tw = ui_text_width(FONT_TITLE, 90, title);
		ui_text_ex(c, FONT_TITLE, 90, (UI_W - tw) / 2, by, title, UI_RGBA(255, 244, 196, 255), UI_RGBA(222, 138, 40, 255),
			UI_RGBA(48, 18, 6, 255), 4, UI_RGBA(0, 0, 0, 200));
		const char *hint = edit_target == 2 ? "Shown on your friend's join screen" : "Or an address, like 192.168.1.5";
		ui_text(c, FONT_TEXT, 28, (UI_W - ui_text_width(FONT_TEXT, 28, hint)) / 2, by + 120, hint, UI_DIM);
		snprintf(s, sizeof(s), "%s%s", edit_buf, (SDL_GetTicks() / 400) & 1 ? "_" : " ");
		code_box(c, 200, by + 180, UI_W - 400, s);
		prompts = "A:Enter:Join|X:Ctrl+V:Paste|B:Esc:Back";
		ui_hits_clear();
	}
	/* (after the intro: the first one past the logo). The chickens belong to the title theme (the Butcher's tune and
	 * its clucks); with the pirate jig the menus have none */
	if (!editing && !intro_running() && a->cfg.menu_theme == 0) ui_chickens(c, t);
	ui_prompts(c, prompts);
	if (lmsg[0] && SDL_GetTicks() < lmsg_until) ui_toast(c, lmsg, UI_RGBA(255, 226, 140, 255));
}
