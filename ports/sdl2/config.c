/* config.c - hook.ini: settings and key bindings */
#include "app.h"

/* the window's sizes: 4x (1280x960) and up, as the menus are laid out at 1280x960 */
static const int window_scales[] = { 4, 5, 6, 8 };
int window_scale_snap(int v)
{
	int best = window_scales[0];
	for (unsigned i = 0; i < sizeof(window_scales) / sizeof(window_scales[0]); i++)
		if (v >= window_scales[i]) best = window_scales[i];
	return v == 7 ? 8 : best;
}
int window_scale_next(int v, int dir)
{
	const int n = (int)(sizeof(window_scales) / sizeof(window_scales[0]));
	int k = 0;
	for (int i = 0; i < n; i++) if (window_scales[i] == window_scale_snap(v)) k = i;
	k = (k + (dir < 0 ? n - 1 : 1)) % n;
	return window_scales[k];
}
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ("special": the Super button, by the name it had when settings were first saved) */
static const char *btn_names[BTN_COUNT] = { "up", "down", "left", "right", "attack", "jump", "start", "coin", "special", "menu", "reset", "save_state", "load_state" };

void settings_defaults(Settings *s)
{
	memset(s, 0, sizeof(*s));
	s->scale = 4;
	s->menu_style = 1;   /* (Retro) */
	s->renderer = 1;   /* (M92_RENDER_NATIVE) */
	s->sound_driver = 1;
	s->replace_volume = 40;
	s->hud_edges = 1;
	s->integer_scale = 1;
	s->vsync = 1;
	s->volume = 80;
	s->music_volume = 70;
	s->menu_theme = 1;   /* the pirate jig (0: the title theme on the game's chips) */
	s->dsw = 0xffbf;          /* MAME's defaults for hook: 2 lives, normal, any button to start, demo sounds on */
	s->four_players = 0;
	s->rewind_seconds = 10;
	s->audio_latency_ms = 60;
	s->recompiled = 1;
	snprintf(s->player_name, sizeof(s->player_name), "PLAYER");
	s->ra_on = 1;
	s->ra_popups = 1;
	s->ra_place = RA_PLACE_BOTTOM;
	s->ra_style = RA_STYLE_CLASSIC;
	s->ra_time = 5;
	s->ra_sound = 1;
	s->ra_indicators = 1;
	s->net_port = NP_DEFAULT_PORT;
	s->net_delay = 0;   /* (chosen by the ping when the match starts) */
	plus_defaults(&s->plus);
	s->randomizer_on = 1;
	s->train_health = s->train_lives = s->train_time = 1;
	practice_defaults(&s->practice);
	SDL_Scancode p1[BTN_COUNT] = { SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT,
		SDL_SCANCODE_Z, SDL_SCANCODE_X, SDL_SCANCODE_1, SDL_SCANCODE_5, SDL_SCANCODE_C };
	SDL_Scancode p2[BTN_COUNT] = { SDL_SCANCODE_I, SDL_SCANCODE_K, SDL_SCANCODE_J, SDL_SCANCODE_L,
		SDL_SCANCODE_U, SDL_SCANCODE_O, SDL_SCANCODE_2, SDL_SCANCODE_6, SDL_SCANCODE_P };
	SDL_Scancode p3[BTN_COUNT] = { SDL_SCANCODE_KP_8, SDL_SCANCODE_KP_5, SDL_SCANCODE_KP_4, SDL_SCANCODE_KP_6,
		SDL_SCANCODE_KP_7, SDL_SCANCODE_KP_9, SDL_SCANCODE_3, SDL_SCANCODE_7, SDL_SCANCODE_KP_PLUS };
	SDL_Scancode p4[BTN_COUNT] = { SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN,
		SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_4, SDL_SCANCODE_8, SDL_SCANCODE_UNKNOWN };
	memcpy(s->keys[0], p1, sizeof(p1));
	memcpy(s->keys[1], p2, sizeof(p2));
	memcpy(s->keys[2], p3, sizeof(p3));
	memcpy(s->keys[3], p4, sizeof(p4));
	s->keys[0][BTN_RESET] = SDL_SCANCODE_R;
	for (int p = 0; p < 4; p++) input_pad_defaults(s->pad[p]);
}

static void trim(char *t)
{
	size_t n = strlen(t);
	while (n && (t[n - 1] == '\n' || t[n - 1] == '\r' || t[n - 1] == ' ')) t[--n] = 0;
}

void settings_load(Settings *s, const char *path)
{
	FILE *f = fopen(path, "r");
	if (!f) return;
	char line[1200];
	while (fgets(line, sizeof(line), f)) {
		trim(line);
		if (!line[0] || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;
		char *eq = strchr(line, '=');
		if (!eq) continue;
		*eq = 0;
		char *k = line, *v = eq + 1;
		trim(k);
		while (*v == ' ') v++;
		int iv = (int)strtol(v, NULL, 0);
		if (!strcmp(k, "scale")) s->scale = window_scale_snap(iv);
		else if (!strcmp(k, "fullscreen")) s->fullscreen = iv;
		else if (!strcmp(k, "integer_scale")) s->integer_scale = iv;
		else if (!strcmp(k, "smooth")) s->smooth = iv;
		else if (!strcmp(k, "scanlines")) s->scanlines = iv < 0 ? 0 : (iv > 100 ? 100 : iv);
		else if (!strcmp(k, "vsync")) s->vsync = iv;
		else if (!strcmp(k, "volume")) s->volume = iv < 0 ? 0 : (iv > 100 ? 100 : iv);
		else if (!strcmp(k, "show_fps")) s->show_fps = iv;
		else if (!strcmp(k, "menu_style")) s->menu_style = iv ? 1 : 0;
		else if (!strcmp(k, "renderer")) s->renderer = iv ? 1 : 0;
		else if (!strcmp(k, "sound_driver")) s->sound_driver = iv ? 1 : 0;
		else if (!strcmp(k, "music_pack")) snprintf(s->music_pack, sizeof(s->music_pack), "%.63s", v);
		else if (!strcmp(k, "replace_volume")) s->replace_volume = iv < 0 ? 0 : (iv > 200 ? 200 : iv);
		else if (!strcmp(k, "filter")) s->filter = iv < 0 || iv >= HIRES_COUNT ? 0 : iv;
		else if (!strcmp(k, "widescreen")) s->widescreen = iv < 0 || iv >= WIDE_COUNT ? 0 : iv;
		else if (!strcmp(k, "hud_edges")) s->hud_edges = iv ? 1 : 0;
		else if (!strcmp(k, "hires_text")) s->hires_text = iv ? 1 : 0;
		else if (!strcmp(k, "no_slowdown")) s->no_slowdown = iv ? 1 : 0;
		else if (!strcmp(k, "filter_scale")) s->filter_scale = iv < 2 ? 0 : (iv > 4 ? 4 : iv);
		else if (!strcmp(k, "menu_theme")) s->menu_theme = 1;   /* (the title theme waits for an unlock: the jig for now, whatever was saved) */
		else if (!strcmp(k, "music_volume")) s->music_volume = iv < 0 ? 0 : (iv > 100 ? 100 : iv);
		else if (!strcmp(k, "dsw")) s->dsw = iv & 0xffff;
		else if (!strcmp(k, "four_players")) s->four_players = iv;
		else if (!strcmp(k, "autofire")) s->autofire = iv;
		else if (!strcmp(k, "rewind_seconds")) s->rewind_seconds = iv < 0 ? 0 : (iv > 60 ? 60 : iv);
		else if (!strcmp(k, "audio_latency_ms")) s->audio_latency_ms = iv < 20 ? 20 : (iv > 250 ? 250 : iv);
		else if (!strcmp(k, "recompiled")) s->recompiled = iv;
		else if (!strcmp(k, "rom")) snprintf(s->rom_path, sizeof(s->rom_path), "%s", v);
		else if (!strcmp(k, "name")) snprintf(s->player_name, sizeof(s->player_name), "%.15s", v);
		else if (!strcmp(k, "ra_on")) s->ra_on = iv ? 1 : 0;
		else if (!strcmp(k, "ra_popups")) s->ra_popups = iv ? 1 : 0;
		else if (!strcmp(k, "ra_place")) s->ra_place = iv >= 0 && iv < RA_PLACES ? iv : RA_PLACE_BOTTOM;
		else if (!strcmp(k, "ra_style")) s->ra_style = iv >= 0 && iv < RA_STYLES ? iv : RA_STYLE_CLASSIC;
		else if (!strcmp(k, "ra_time")) s->ra_time = iv <= 3 ? 3 : iv >= 8 ? 8 : 5;
		else if (!strcmp(k, "ra_sound")) s->ra_sound = iv ? 1 : 0;
		else if (!strcmp(k, "ra_indicators")) s->ra_indicators = iv ? 1 : 0;
		else if (!strcmp(k, "ra_user")) snprintf(s->ra_user, sizeof(s->ra_user), "%.63s", v);
		else if (!strcmp(k, "ra_token")) snprintf(s->ra_token, sizeof(s->ra_token), "%.63s", v);
		else if (!strcmp(k, "net_port")) s->net_port = iv > 0 && iv < 65536 ? iv : NP_DEFAULT_PORT;
		else if (!strcmp(k, "net_delay")) s->net_delay = iv < 0 ? 0 : (iv > 4 ? 4 : iv);
		else if (!strcmp(k, "last_code")) snprintf(s->last_code, sizeof(s->last_code), "%.31s", v);
		else if (!strcmp(k, "play_plus")) s->play_plus = iv ? 1 : 0;
		else if (!strcmp(k, "show")) s->show = iv & 15;
		else if (!strcmp(k, "train_health")) s->train_health = iv ? 1 : 0;
		else if (!strcmp(k, "train_lives")) s->train_lives = iv ? 1 : 0;
		else if (!strcmp(k, "train_time")) s->train_time = iv ? 1 : 0;
		else if (!strcmp(k, "train_calm")) s->train_calm = iv ? 1 : 0;
		else if (!strcmp(k, "train_dummies")) s->train_dummies = iv ? 1 : 0;
		else if (!strcmp(k, "practice")) {
			PracticeSetup *p = &s->practice;
			int pv[10] = { 0 };
			const int got = sscanf(v, "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", &pv[0], &pv[1], &pv[2], &pv[3], &pv[4], &pv[5], &pv[6], &pv[7], &pv[8], &pv[9]);
			if (got == 10) { pv[2] = pv[6]; pv[3] = pv[7]; pv[4] = pv[8]; pv[5] = pv[9]; }   /* (the first version's: with who to fight) */
			if (got == 6 || got == 10) {
				p->character = (pv[0] < 0 ? 0 : pv[0]) % 5; p->scene = practice_scene(pv[1] & 15); p->inputs = !!pv[3]; p->bar = !!pv[4];
				p->combo = pv[5] < -1 ? -1 : pv[5];
				if (!pv[2]) p->combo = 0;   /* (from when the arcade's moves alone could be practised: another list) */
			}
		}
		else if (!strcmp(k, "randomizer")) s->plus.random = (uint8_t)iv;
		else if (!strcmp(k, "randomizer_on")) s->randomizer_on = iv ? 1 : 0;
		else if (!strcmp(k, "seed")) { uint64_t sd; if (plus_seed_parse(v, &sd)) plus_set_seed(&s->plus, sd); }
		else if (!strcmp(k, "plus")) {
			int p[9] = { 0 };   /* (the ninth, in files from before the randomizer: the new levels, gone) */
			if (sscanf(v, "%d,%d,%d,%d,%d,%d,%d,%d,%d", &p[0], &p[1], &p[2], &p[3], &p[4], &p[5], &p[6], &p[7], &p[8]) >= 8) {
				s->plus.turbo = (uint8_t)p[0]; s->plus.enemy_health = (uint8_t)p[1]; s->plus.enemy_damage = (uint8_t)p[2]; s->plus.enemy_haste = (uint8_t)p[3];
				s->plus.player_power = (uint8_t)p[4]; s->plus.moves = (uint8_t)p[5]; s->plus.team = (uint8_t)p[6]; s->plus.boss_rush = (uint8_t)p[7];
				s->plus.on = 1;
				plus_clamp(&s->plus);
			}
		}
		else if (k[0] == 'p' && k[1] >= '1' && k[1] <= '4' && !strncmp(k + 2, "_pad_", 5)) {
			for (int b = 0; b < BTN_COUNT; b++)
				if (!strcmp(k + 7, btn_names[b])) s->pad[k[1] - '1'][b] = input_pad_from_ini(v);
		}
		else if (!strncmp(k, "p", 1) && k[1] >= '1' && k[1] <= '4' && k[2] == '_') {
			for (int b = 0; b < BTN_COUNT; b++)
				if (!strcmp(k + 3, btn_names[b])) {
					SDL_Scancode sc = SDL_GetScancodeFromName(v);
					s->keys[k[1] - '1'][b] = sc;
				}
		}
	}
	fclose(f);
}

void settings_save(const Settings *s, const char *path)
{
	FILE *f = fopen(path, "w");
	if (!f) return;
	fprintf(f, "# Hook recompiled - settings (written on exit)\n[video]\n");
	fprintf(f, "# the window, as times the arcade's 320x240: 4, 5, 6 or 8 (smaller would not show the menus whole)\n");
	fprintf(f, "scale = %d\nfullscreen = %d\ninteger_scale = %d\nsmooth = %d\nscanlines = %d\nvsync = %d\nshow_fps = %d\n",
		s->scale, s->fullscreen, s->integer_scale, s->smooth, s->scanlines, s->vsync, s->show_fps);
	fprintf(f, "# 0: the board's sound CPU running its program (the reference); 1: the sound driver in native code (F10 switches)\nsound_driver = %d\n", s->sound_driver);
	fprintf(f, "# the native driver: a folder in packs/ played in place of the game's music, effects and samples (none: empty); its volume, percent\nmusic_pack = %s\nreplace_volume = %d\n", s->music_pack, s->replace_volume);
	fprintf(f, "# 0: the board's renderer (the video chips imitated, the reference); 1: the native renderer (F9 switches)\nrenderer = %d\n", s->renderer);
	fprintf(f, "# the native renderer at a higher resolution: 0 off (the arcade's pixels), 1 sharp edges, 2 soft edges; filter_scale 2-4, or 0: as the window needs\n"
		"filter = %d\nfilter_scale = %d\n", s->filter, s->filter_scale);
	fprintf(f, "# widescreen (native renderer): 0 off, the arcade's 4:3; 1 16:10; 2 16:9. Enemies then come from further out:\n"
		"# a game's own rule, taken when it starts (kept in its replay, and the host's online)\nwidescreen = %d\n", s->widescreen);
	fprintf(f, "# widescreen: 1 the players' panels at the picture's edges, 0 where the arcade has them\nhud_edges = %d\n", s->hud_edges);
	fprintf(f, "# the menus: 0 Modern (their own fonts and panels), 1 Retro (the game's own font, frame and colours)\nmenu_style = %d\n", s->menu_style);
	fprintf(f, "# native renderer: 1 the HUD and the text at a higher resolution, smoothed (the rest as the filter has it)\nhires_text = %d\n", s->hires_text);
	fprintf(f, "# 1: the game's processor fast enough that it never slows down (a game's own rule, as widescreen's)\nno_slowdown = %d\n", s->no_slowdown);
	fprintf(f, "[audio]\nvolume = %d\nmusic_volume = %d\nmenu_theme = %d\naudio_latency_ms = %d\n", s->volume, s->music_volume, s->menu_theme, s->audio_latency_ms);
	fprintf(f, "[game]\n# the DIP switches as the board's port 0x04 reads them (MAME's defaults: 0xffbf)\n");
	fprintf(f, "dsw = 0x%04x\nfour_players = %d\nautofire = %d\nrewind_seconds = %d\nrecompiled = %d\n",
		s->dsw, s->four_players, s->autofire, s->rewind_seconds, s->recompiled);
	{
		char seed[10];
		plus_seed_text(plus_seed(&s->plus), seed);
		fprintf(f, "# Plus's randomizer: bits 1 enemies, 2 boss helpers, 4 strength, 8 pick-ups, 32/64 kinds in a\n"
			"# group (0: 1 to 3 at random), 128 a new seed each game; and the seed (the last one played); its switch (0: off, the rest kept)\nrandomizer = %d\nseed = %s\nrandomizer_on = %d\n",
			s->plus.random, seed, s->randomizer_on);
	}
	fprintf(f, "# Plus: speed, enemy health, enemy damage, enemy haste, player power, new moves, team moves, boss rush\n");
	fprintf(f, "plus = %d,%d,%d,%d,%d,%d,%d,%d\nplay_plus = %d\nshow = %d\ntrain_health = %d\ntrain_lives = %d\ntrain_time = %d\ntrain_calm = %d\ntrain_dummies = %d\n",
		s->plus.turbo, s->plus.enemy_health, s->plus.enemy_damage, s->plus.enemy_haste, s->plus.player_power, s->plus.moves, s->plus.team, s->plus.boss_rush,
		s->play_plus, s->show, s->train_health, s->train_lives, s->train_time, s->train_calm, s->train_dummies);
	{
		const PracticeSetup *p = &s->practice;
		fprintf(f, "# Practice: fighter, background, moves, inputs, bar, combo\npractice = %d,%d,1,%d,%d,%d\n",   /* (1: Plus's moves, always) */
			p->character, p->scene, p->inputs, p->bar, p->combo);
	}
	fprintf(f, "# RetroAchievements (casual, offline Arcade games): the account's login token, never its password\n"
		"ra_on = %d\nra_popups = %d\nra_place = %d\nra_style = %d\nra_time = %d\nra_sound = %d\nra_indicators = %d\nra_user = %s\nra_token = %s\n",
		s->ra_on, s->ra_popups, s->ra_place, s->ra_style, s->ra_time, s->ra_sound, s->ra_indicators, s->ra_user, s->ra_token);
	fprintf(f, "rom = %s\n[online]\nname = %s\nnet_port = %d\nnet_delay = %d\nlast_code = %s\n[keys]\n",
		s->rom_path, s->player_name, s->net_port, s->net_delay, s->last_code);
	for (int p = 0; p < 4; p++)
		for (int b = 0; b < BTN_COUNT; b++)
			fprintf(f, "p%d_%s = %s\n", p + 1, btn_names[b], s->keys[p][b] ? SDL_GetScancodeName(s->keys[p][b]) : "");
	fprintf(f, "[pads]\n# SDL's names: a b x y back guide start leftstick rightstick leftshoulder rightshoulder dpup dpdown dpleft dpright\n"
		"# misc1 paddle1-4 touchpad lefttrigger righttrigger; several with commas, or nothing. The left stick always moves.\n");
	for (int p = 0; p < 4; p++)
		for (int b = 0; b < BTN_COUNT; b++) {
			char t[256];
			input_pad_to_ini(s->pad[p][b], t, sizeof(t));
			fprintf(f, "p%d_pad_%s = %s\n", p + 1, btn_names[b], t);
		}
	fclose(f);
}
