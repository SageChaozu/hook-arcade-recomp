/* app.h - the SDL2 port of Hook: shared state of the frontend modules */
#ifndef HOOK_APP_H
#define HOOK_APP_H

#include <SDL.h>
#include <stdint.h>
#include <stdbool.h>
#include "m92/m92.h"
#include "m92/m92_sound.h"
#include "rom/romset.h"
#include "net/netplay.h"
#include "plus.h"
#include "game.h"
#include "practice.h"

#define HOOK_VERSION "0.7.0"   /* keep in step with project() in CMakeLists.txt */

/* what the window is showing */
enum { MODE_LAUNCHER, MODE_GAME, MODE_NETGAME };

/* logical buttons of one player */
enum { BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT, BTN_ATTACK, BTN_JUMP, BTN_START, BTN_COIN, BTN_SPECIAL, BTN_MENU, BTN_RESET, BTN_SAVE, BTN_LOAD, BTN_COUNT };   /* (special: Plus games; it is attack and jump pressed together. menu: opens the
                                                                 * menu, never given to the game; Esc, Guide and Start+Back always do too. reset: Practice's
                                                                 * Reset Training, never given to the game either) */

typedef struct Settings {
	int scale;              /* window scale (1-6) */
	int fullscreen;         /* 0 window, 1 desktop fullscreen */
	int integer_scale;
	int smooth;             /* bilinear filtering */
	int scanlines;          /* 0 off, 1-100 strength */
	int vsync;
	int volume;             /* 0-100 */
	int music_volume;       /* 0-100: the menus' music */
	int menu_theme;         /* 0: the title theme played by the game's sound chips (instruments from the ROM set), 1: the original jig */
	int show_fps;
	int menu_style;         /* 0 Modern: the menus' own fonts and panels; 1 Retro: the game's font, frame and colours (from the ROM set) */
	int renderer;           /* M92_RENDER_BOARD (the video chips imitated) or M92_RENDER_NATIVE (frames drawn whole) */
	int sound_driver;       /* 1: the sound driver in native code (runtime/native/ns_sound.c, the default); 0: the board's sound CPU */
	char music_pack[64];    /* the folder in packs/ the native driver plays in place of the game's music, effects and samples ("": none) */
	int replace_volume;     /* the pack's loudness, percent (40: about the board's own level for music mastered to full scale) */
	int filter;             /* HIRES_*: the picture at a higher resolution (native renderer only); 0, the arcade's pixels */
	int hires_text;         /* 1: the HUD and the text (playfield 0) at the higher resolution, smoothed, whatever the filter */
	int filter_scale;       /* 2-4: how many times the size; 0: as the window needs (up to 4) */
	int widescreen;         /* WIDE_*: the picture wider than the arcade's (native renderer), and the enemies coming from further out */
	int no_slowdown;        /* 1: the main CPU fast enough that the game never slows down (a rule of the game: PlusRules.no_slowdown) */
	int hud_edges;          /* widescreen: the players' panels at the picture's edges (1, the default) or where the arcade has them */
	int dsw;                /* the DIP switches (port 0x04) */
	int four_players;       /* cabinet: 4 players (SW2:2 off) */
	int autofire;           /* the attack button repeats while held */
	int rewind_seconds;
	int audio_latency_ms;
	int recompiled;         /* 0: interpreter only (for comparison) */
	SDL_Scancode keys[4][BTN_COUNT];
	uint32_t pad[4][BTN_COUNT];   /* the pad's buttons for each: bit n = SDL_GameControllerButton n, PADB_LT/RT the triggers */
	char rom_path[1024];
	char player_name[16];   /* shown to the others online */
	int net_port;           /* the UDP port to host on */
	int net_delay;          /* frames of input delay online (1-4), or 0: chosen by the ping when the match starts */
	char last_code[32];     /* the last game code joined */
	PlusRules plus;         /* the Plus rules as last set */
	int play_plus;          /* the rules last played with: 0 arcade, 1 Plus */
	int randomizer_on;      /* the randomizer's switch: off plays without it, its options and seed kept for when it is on again */
	int show;               /* GSHOW_*: boxes, enemy health, inputs, states over the picture */
	int train_health, train_lives, train_time, train_calm, train_dummies;   /* training: what is held; untouchable; enemies that cannot be beaten */
	PracticeSetup practice; /* Practice: what was last practised */
	int ra_on;              /* RetroAchievements: 1 earned in offline Arcade games (casual), 0 off */
	int ra_popups;          /* 1: a pop-up with the badge when one is earned; 0: a line of text */
	int ra_place;           /* RA_PLACE_*: where the pop-ups show */
	int ra_style;           /* RA_STYLE_*: how they look */
	int ra_time;            /* seconds each is shown (3, 5 or 8) */
	int ra_sound;           /* 1: a chime with an unlock */
	int ra_indicators;      /* 1: the challenge being attempted and counted progress, small in a corner */
	char ra_user[64];       /* the RetroAchievements account, and its login token (never the password) */
	char ra_token[64];
} Settings;

/* the game being played: its rules, and whether it is a training game (held health, no scores kept) */
typedef struct Session {
	PlusRules plus;
	bool training;
	bool ra;                /* a RetroAchievements game (Play > Arcade > With RetroAchievements): played as the arcade was, with
	                         * the switches the set was made with (RA_DSW), whatever the settings say; no display aids, autofire,
	                         * widescreen or No Slowdown. The settings themselves are left as they were */
} Session;

typedef struct App {
	Settings cfg;
	RomSet roms;
	M92 *m;
	M92Sound *snd;
	SDL_Window *win;
	SDL_Renderer *ren;
	SDL_Texture *tex;
	SDL_Texture *ui_tex;    /* the menus, 1280x960 over the picture */
	SDL_AudioDeviceID audio;
	int audio_rate;
	bool running, paused, step_frame, fast_forward, rewinding, menu_open;
	int state_slot;
	char base_dir[1024];     /* where the program's files live (writable) */
	char message[128];
	uint32_t message_until;
	double fps;
	uint64_t frames_run;
	SDL_GameController *pads[4];
	int mode;
	bool have_rom;
	char rom_error[512];
	Netplay *np;
	Session sess;
	uint32_t tick;          /* display frames, for the turbo's extra ones */
	double audio_speed;     /* how much faster the game is played (turbo); its sound keeps its own speed */
} App;

enum { RA_PLACE_BOTTOM, RA_PLACE_BOTTOM_LEFT, RA_PLACE_BOTTOM_RIGHT, RA_PLACE_TOP, RA_PLACE_TOP_LEFT, RA_PLACE_TOP_RIGHT, RA_PLACES };
enum { RA_STYLE_CLASSIC, RA_STYLE_COMPACT, RA_STYLE_BADGE, RA_STYLES };

/* the arcade switches a RetroAchievements game is played with: MAME's (and FinalBurn Neo's) defaults, as the set was made
 * with: 1 coin 1 credit, a 2-player cabinet, 2 lives, normal difficulty */
#define RA_DSW 0xffbf
/* the switches the board is given: the settings', or RA_DSW in a RetroAchievements game (the cabinet bit included) */
static inline uint16_t app_dsw(const App *a)
{
	if (a->sess.ra) return RA_DSW;
	return (uint16_t)(a->cfg.four_players ? (a->cfg.dsw & ~0x0200) : (a->cfg.dsw | 0x0200));
}

/* main.c */
void app_reset(App *a);   /* the board, high scores, rewind and recording */
void app_to_launcher(App *a, const char *message);
void app_leave_online(App *a);
void app_start_local(App *a);                       /* with the rules in a->sess */
/* What is taken from the ROM set when it is first used (the title screen's pictures, the title music): the loading
 * screen is shown, and nothing can be chosen, until it is all there. WHAT: the part being made now */
bool app_preparing(const App *a);
float app_prepare_progress(const App *a, const char **what);
void app_start_session(App *a, bool plus, bool training);
void app_start_ra(App *a);   /* an Arcade game with RetroAchievements (see Session.ra) */
void app_game_frame(App *a);                        /* one frame of the game under the session's rules */
bool app_load_rom(App *a, const char *path);

/* launcher.c */
void launcher_open(App *a, const char *message);
void launcher_open_practice(App *a);   /* Practice's setup page */
bool launcher_event(App *a, const SDL_Event *e);
void launcher_update(App *a);
struct UiCanvas;
void launcher_draw(App *a, struct UiCanvas *c, double t);

/* config.c */
void settings_defaults(Settings *s);
int window_scale_snap(int v);           /* the nearest of the window's sizes: 4, 5, 6, 8 */
int window_scale_next(int v, int dir);  /* the next of them, round */
void settings_load(Settings *s, const char *path);
void settings_save(const Settings *s, const char *path);

/* input.c */
#define PADB_LT (1u << 24)   /* (the triggers, in Settings.pad) */
#define PADB_RT (1u << 25)
void input_pad_defaults(uint32_t pad[BTN_COUNT]);
uint32_t input_pad_held(SDL_GameController *gc);   /* the buttons held now, as Settings.pad bits */
bool input_menu_event(App *a, const SDL_Event *e);   /* a key or pad button bound to Menu, pressed */
bool input_button_event(App *a, const SDL_Event *e, int button);   /* the same for another of those not the game's */
void input_pad_label(uint32_t mask, char *out, size_t n);         /* "A/X", "RB", "LT" */
void input_pad_to_ini(uint32_t mask, char *out, size_t n);        /* "a,x", "lefttrigger" */
uint32_t input_pad_from_ini(const char *s);
void input_open_pads(App *a);
void input_close_pads(App *a);
void input_handle_device_event(App *a, const SDL_Event *e);
void input_apply(App *a);   /* sets a->m->in from the keyboard and pads */
uint8_t input_player_bits(App *a, int player);   /* one player's controls as NPB_* bits */
void input_to_board(M92 *m, const uint8_t players[4]);   /* NPB_* bits of all four to the ports */

/* audio.c */
bool audio_open(App *a);
void audio_close(App *a);
void audio_push(App *a);      /* moves the frame's samples to the device */
void audio_push_idle(App *a); /* no game sound this frame: the menus' music and sounds */
int audio_queued_ms(App *a);

/* states.c */
bool state_save_slot(App *a, int slot);
bool state_load_slot(App *a, int slot);
const char *state_load_error(void);   /* why the last load failed, for the message ("NO STATE 3") */
void rewind_init(App *a);
void rewind_push(App *a);
bool rewind_pop(App *a);
int rewind_count(void);
bool app_bot_on(void);   /* --demo: the test bot of demo.c was given (no achievements in that run) */   /* states kept to rewind to; -1: rewinding is off */
void rewind_clear(App *a);

/* overlay.c */
void overlay_text(uint32_t *fb, int w, int h, int x, int y, const char *s, uint32_t color);
void app_message(App *a, const char *fmt, ...);
void app_window_size(App *a);                            /* main.c: the window at the chosen scale of the picture shown now */
/* the display aids (GSHOW_*: hit boxes, enemy health, inputs, state names) as they are shown now: in any game (Training,
 * Practice, Arcade, Plus, online, replays). Drawn on this screen only: the game is not changed */
/* the Plus rules the settings give a game: the randomizer's switch applied (off: none of its mixing) */
void app_plus_rules(const App *a, PlusRules *out);
int app_show(const App *a);
void app_renderer_toggle(App *a);   /* board <-> native (F9, the Video menu) */
void app_sound_toggle(App *a);      /* the sound board <-> the native sound driver (F10, the Audio menu) */
void app_music_pack_next(App *a, int dir);   /* the next music pack in packs/ (or none) */

/* widescreen: the dots added to each side of the arcade's 320 (0: none); 384 (16:10) and 426 (16:9) wide in all */
enum { WIDE_OFF, WIDE_16_10, WIDE_16_9, WIDE_COUNT };
#define MENU_DIM_ALPHA 165   /* how dark the game's picture is behind the in-game menu (its margins too) */
static inline int app_wide_margin(int widescreen) { return widescreen == WIDE_16_10 ? 32 : widescreen == WIDE_16_9 ? 53 : 0; }
extern const char *const wide_names[WIDE_COUNT];
int app_view_w(const App *a);
int app_mouse_ui_x(int x);      /* a mouse x (the renderer's logical units) in the menus' 1280: the 4:3 middle of a wider picture */   /* the game's picture's width as it is shown now: 320, or wider */
void app_wide_apply(App *a, int margin);   /* the renderer's margin (and HUD) for the frames to come */
/* widescreen: the picture `rgb` (pw x 240) from the renderer's wide frame, the board's picture as shown (`shown`, 320
 * wide: what was drawn over it kept) in the middle */
void app_wide_picture(App *a, const uint32_t *shown, uint32_t *rgb);
/* where a dot the frontend drew over the board's picture at (x, y) goes in the wider picture: x + margin, or, in the HUD's
 * rows while it is spread to the edges, with its half of the HUD (the super bar under its player's health bar) */
int app_wide_x(const App *a, int x, int y);
/* a dot drawn over the board's picture, on a wider one: as the board's own there (0), out with its half of the HUD, in the
 * middle whatever the row, at the left edge. (Marked ones are drawn even where they are the colour the board's picture had:
 * the wider one's HUD has moved from behind them.) */
enum { HUD_SPREAD = 1, HUD_MIDDLE, HUD_LEFT };
bool app_wide_marked(int x, int y);
/* the hit boxes, over the wider picture (`scale` dots to one) */
void app_wide_boxes(App *a, uint32_t *rgb, int scale);
void app_wide_effects(App *a, uint32_t *rgb, int scale);   /* the EX Special Attack's, on the wide picture, before what is drawn over it */

/* the picture at a higher resolution (hires.c), from the native renderer's planes */
enum { HIRES_OFF, HIRES_SHARP, HIRES_SOFT, HIRES_COUNT };
extern const char *const hires_names[HIRES_COUNT];
/* this frame at `scale` (2-4) times the size, with what was drawn over it at 1x (`shown`: the 320x240 picture as
 * presented, overlays and all; or NULL) laid on as blocks; NULL when the filter and High-Res HUD & Text are off, or
 * there is nothing to scale */
const uint32_t *hires_picture(App *a, const uint32_t *shown, int scale, int *w, int *h);
void menu_open(App *a);
bool menu_event(App *a, const SDL_Event *e);   /* true if consumed */
bool menu_binding(void);   /* waiting for a new key or pad button */
void menu_draw(App *a, struct UiCanvas *c, double t);   /* over a game (dimmed) or the launcher */
void menu_open_page(App *a, int which);   /* 0 video, 1 audio, 2 game settings, 3 controls, 4 replays, 5 achievements */

/* hiscore.c */
void hiscore_init(App *a);
void hiscore_reset(App *a);
void hiscore_update(App *a, bool allow_save);
void hiscore_read(App *a, bool plus, uint8_t out[240]);   /* 15 entries of 16 bytes: three for each of the five characters */
uint32_t hiscore_entry_score(const uint8_t *e);

/* replay.c */
void replay_begin(App *a);
void replay_invalidate(void);
bool replay_recording(void);
bool replay_playing(void);
void replay_trim(uint32_t frame);
void replay_frame(App *a);
bool replay_save(App *a, char *name_out, size_t n);
int replay_list(App *a, char names[][64], int max);
bool replay_play(App *a, const char *name);
const char *replay_play_error(void);  /* why the last replay_play failed */
void replay_stop(App *a);
bool replay_take_over(App *a);        /* the player plays on from here: the replay stops, the recording goes on */
bool replay_taken(void);              /* this game was taken over from a replay (its high scores are not the player's) */
uint32_t replay_length(void);         /* the replay playing: its frames */
bool replay_ended(void);              /* ...and it has come to its end (it waits there, paused) */
unsigned replay_generation(void);     /* one more each time a replay starts */
/* replay_bar.c: the controls over a replay */
bool replay_bar_event(App *a, const SDL_Event *e);   /* true: it was the controls' */
void replay_bar_tick(App *a);         /* before the frames of a window frame: its modes, a jump under way */
void replay_bar_after_frame(App *a);  /* after each frame of the game played back */
bool replay_bar_visible(void);
#define REPLAY_BAR_TOP 744                   /* (its top, in the menus' 1280 x 960: messages go above it) */
void replay_bar_draw(App *a, struct UiCanvas *c, double t);
typedef struct { uint32_t frame; uint16_t p1_p2, coins, p3_p4; } ReplayEvent;   /* the inputs from this frame on */
typedef struct ReplayFile {
	uint32_t frames;
	uint16_t dsw;
	uint8_t four, has_hi, hi[240];
	PlusRules plus;
	bool colors;            /* players took colours of their own */
	char set[13];           /* "hook", "hooku", "hookj" */
	int count;
	ReplayEvent *ev;        /* (malloc'd: free it) */
} ReplayFile;
bool replay_read(const char *path, ReplayFile *r);
/* mame_export.c: the arcade game's replays as MAME input recordings and Lua scripts, in replays/mame */
int mame_export_all(App *a, int *left_out);
bool mame_export(App *a, const char *name, char *why, size_t n);

/* demo.c: the game played from a list of steps, for recordings */
bool demo_load(const char *path);
void demo_frame(App *a, int frame);
bool demo_done(void);
bool demo_recording(void);
bool demo_calm(void);
bool demo_dummies(void);
void demo_recorded(void);

/* crash.c */
void crash_install(App *a);

/* coverage.c */
void coverage_install(App *a);
void coverage_write(App *a);

#endif
