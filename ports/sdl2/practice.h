/*
 * practice.h - Practice: a training room in the manner of today's fighting
 * games. The player picks a fighter and a background (any scene of the game),
 * and faces a training dummy: one pirate who stands idle, never attacks, and
 * takes every hit. The game is started and set up by itself (coin, start, the
 * character, the scene; the two put in place), and that moment is kept: RESET
 * TRAINING goes back to it.
 *
 * Over the game: the inputs as they are pressed (a list, newest at the top,
 * with how long each was held), and a combo to try, its steps lighting up as
 * they land. The game can show a combo itself: from the kept moment it finds
 * the frames each press must come on (trying them at full speed, unseen) and
 * plays them. Combos are a list per character (the arcade's moves and, with
 * the Plus moves, the routes), and the player can record more of their own.
 *
 * Who comes is the scene's list of arrivals, written over in Plus's private
 * copy of the program (see plus_random.c for how the game says who comes):
 * nothing of the game's own changes, and the arcade's moves are the arcade's.
 */
#ifndef HOOK_PRACTICE_H
#define HOOK_PRACTICE_H
#include <stdbool.h>
#include <stdint.h>

/* what to practise, as the setup page chooses it (kept in the settings) */
enum { PR_CHARACTER, PR_SCENE, PR_MOVES, PR_INPUTS, PR_BAR, PR_SETUP_ITEMS };
typedef struct PracticeSetup {
	int character;      /* 0-4: Peter Pan, Rufio, Ace, Pockets, Thudbutt */
	int scene;          /* the background: 0-15 */
	int moves;          /* 0 the arcade's, 1 Plus's */
	int inputs;         /* show the inputs */
	int bar;            /* Plus's super bar kept full */
	int combo;          /* the combo shown, per the character's list (-1 none) */
} PracticeSetup;

struct App;
struct UiCanvas;
void practice_defaults(PracticeSetup *s);
int practice_scene(int scene);   /* the scene, or if practice does not offer it, one it does */
const char *practice_item_name(int item);
const char *practice_item_value(const PracticeSetup *s, int item);
const char *practice_item_help(int item);
void practice_item_step(PracticeSetup *s, int item, int dir);

/* the mode: begin (the game started and set up from the settings), leave */
bool practice_begin(struct App *a);
void practice_end(struct App *a);
bool practice_on(void);
void practice_reset(struct App *a);                 /* RESET TRAINING: back to the moment kept */
/* each frame of the game: before it (the inputs as given: the demo's, a recording's, Back for the reset) and after */
void practice_input(struct App *a);    /* the inputs: the demo's; Coin is Reset Training */
void practice_before(struct App *a);
void practice_after(struct App *a);
/* the program: the scene's arrivals written over (called by plus_install while practice is on) */
void practice_install(uint8_t *program, const uint8_t *rom);

/* combos: the character's list, the one shown, the demo, recording */
int practice_combo_count(const struct App *a);
const char *practice_combo_name(const struct App *a, int i);
void practice_combo_select(struct App *a, int i);
bool practice_combo_done(const struct App *a, int i);   /* landed this session (a combo landed moves on to the next) */
int practice_combos_done(const struct App *a);
bool practice_demo_start(struct App *a);
bool practice_demo_running(void);
void practice_record_toggle(struct App *a);
bool practice_recording(void);
bool practice_combo_delete(struct App *a);   /* the shown combo, if it is one of the player's */

int practice_demo_found(void);               /* steps of the combo the demo found a way through */
bool practice_combo_is_mine(void);
PracticeSetup *practice_current(void);       /* the setup being played (the pause menu changes it) */

/* What practice has to show, for whoever draws it (practice_art.c draws it into the game's own picture). Keys
 * are as a combo writes them: F forward, B back, U up, D down (the stick, forward being the way the player
 * faces), A attack, J jump, S Super; "" with no label is nothing pressed. */
#define PV_HISTORY 18
#define PV_STEPS 16
#define PV_LIST 32
#define PV_COUNT_STEP 40                  /* frames each number of the countdown shows */
typedef struct PracticeView {
	bool active;                      /* practice is on (nothing else here means anything otherwise) */
	/* the inputs, newest first: the stick and buttons as raw bits (0x01 right, 0x02 left, 0x04 down, 0x08 up,
	 * 0x40 jump, 0x80 attack, 0x10 Super: right/left as on the screen, not forward/back) and how many frames each was held
	 * (99 at most) */
	bool show_inputs;
	int nhist;
	struct { uint8_t bits; int frames; } hist[PV_HISTORY];
	/* the combo being tried (or, recording, the steps recorded so far) */
	bool have_combo;
	const char *combo_name;           /* "Four-Hit Combo" */
	int nsteps;
	struct { char keys[8]; const char *label; bool hold; } step[PV_STEPS];   /* label: "Hit 1", "Finisher", "Jump" */
	int jstep;                        /* steps landed so far, in this try: step[jstep] is the one to do next */
	int landed;                       /* times this combo has been landed whole since it was chosen */
	int flash_combo;                  /* frames left of "COMBO!" (90 at the landing): every step shows as done */
	int flash_drop, dropped_at;       /* frames left of "DROPPED", and at which step (0-based) */
	bool demo, recording;             /* the game is playing the combo itself / the player is recording one */
	const char *drop_why;             /* why it was dropped: "MISSED", "TOO LATE", "WRONG BUTTON" */
	int countdown;                    /* before play begins, or a demo: frames left of "3, 2, 1" (PV_COUNT_STEP each), 0 none */
	/* the session's progress: the character's whole list, in order, and which have been landed this session */
	int list_n, list_cur;             /* how many combos, which is being tried (-1 none) */
	int list_done;                    /* how many landed */
	int next_index;                   /* just landed: the combo that comes up next, as "COMBO!" ends (-1: none) */
	struct { const char *name; bool done; } list[PV_LIST];
	int bar_full;                     /* (Plus: the super bar is being kept full) */
} PracticeView;
void practice_view(const struct App *a, PracticeView *v);
/* practice_art.c: the panels drawn into the game's picture (320x240, 0x00RRGGBB), after the game's own HUD */
/* (`mask`, 320x240, may be NULL: where each dot drawn goes on a wider picture, HUD_*) */
void practice_art_draw(const struct App *a, uint32_t *fb, uint8_t *mask);

void practice_validate(struct App *a);       /* (tests) */

#endif
