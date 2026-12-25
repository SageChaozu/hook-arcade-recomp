/*
 * practice.c - Practice: a training room (see practice.h).
 */
#include "practice.h"
#include "app.h"
#include "game.h"
#include "plus.h"
#include "ui/ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the game's data (see plus_random.c) ------------------------------------------------------------ */
#define S2 0x20400u                 /* segment 2040: the scenes' tables */
#define T_ARRIVE 0x8528u            /* + 4 * scene: the far pointer (in 5040) to the scene's arrivals */
#define WHO_SEG 0x50400u            /* segment 5040: who tables and records */
#define LIST_AT 0x60380u            /* the practice list: the last of the free room in 5040 (the randomizer's tables end
                                     * well before; practice and the randomizer are never on together) */
#define LIST_MAX 6
#define MOST_AT (LIST_AT + 11 * LIST_MAX + 2 + 6)   /* the most at once, after it */
#define T_MOST 0x85a8u              /* + 4 * scene: the far pointer (in 5040) to how many may be on the screen at once */
#define SCENES 16
#define SETTLE 60                   /* frames for the dummy to come to a stop */
#define PLACED 90                   /* and to stand still where they are put */
#define KIND_BOSS 27
#define KINDS 37
#define ENEMY_KINDS 37

static uint16_t rd16(const uint8_t *p, uint32_t a) { return (uint16_t)(p[a] | (p[a + 1] << 8)); }
static void wr16(uint8_t *p, uint32_t a, uint16_t v) { p[a] = (uint8_t)v; p[a + 1] = (uint8_t)(v >> 8); }
static uint32_t far_at(const uint8_t *p, uint32_t a) { return ((uint32_t)rd16(p, a + 2) << 4) + rd16(p, a); }
static uint16_t r16(const M92 *m, uint32_t a) { return (uint16_t)(m->ram[a & 0xffff] | (m->ram[(a + 1) & 0xffff] << 8)); }
static void w16(M92 *m, uint32_t a, uint16_t v) { m->ram[a & 0xffff] = (uint8_t)v; m->ram[(a + 1) & 0xffff] = (uint8_t)(v >> 8); }

/* what kind a record brings (-1: it does not say): its script begins FD 5A 00 kind, after names and other sets */
static int kind_of(const uint8_t *p, uint16_t rec)
{
	const uint32_t r = WHO_SEG + rec;
	if (r + 8 > 0x100000) return -1;
	uint32_t a = far_at(p, r);
	for (int i = 0; i < 32 && a + 8 < 0x100000; i++) {
		if (p[a] == 0xfb) a += 7;
		else if (p[a] == 0xfd && p[a + 1] == 0x5a && p[a + 2] == 0) return p[a + 3];
		else if (p[a] == 0xfd) a += 4;
		else if (p[a] == 0xfe) a += 5;
		else return -1;
	}
	return -1;
}

static void trial_reset(void);
static void mine_load(const App *a);
static void landed_count_reset(void);
static int ndone;                      /* (combos landed this session: see the trial) */
static bool demo_on, rec_on;
static int shown_needs_bar;             /* the combo tried has the EX Special Attack, or a Super, in it: how full the super bar must be */
static int needs_bar(const char *match) { return !strcmp(match, "EX") || !strcmp(match, "SUPER8") ? PLUS_BAR_FULL : !strcmp(match, "SUPER") ? PLUS_SUPER_COST : 0; }   /* (how much of it) */
static int countdown;                   /* "3, 2, 1" before play begins, or a demo: frames left */
static bool demo_next;                  /* (it is the demo's) */

/* ---- the setup ---------------------------------------------------------------------------------------- */
static const char *characters[5] = { "Peter Pan", "Rufio", "Ace", "Pockets", "Thudbutt" };
static const char *scene_names[SCENES] = {
	"Pirate Town", "The Tavern", "The Harbour", "The Jungle", "The Cave", "The Ship's Deck", "The Mast",
	"The Palm Forest", "The Frozen Sea", "The Grand Hall", "The Gallery", "Hook's Cabin", "The Crocodile Clock",
	"The Waterfront", "The Shipyard", "The Hold" };
/* The scenes to practise in: those whose floor is open from one side of the picture to the other where practice stops, at any
 * width. (Left out: the Harbour, its fence in front of the fighters; the Cave, a ledge; the Mast, the Grand Hall, Hook's
 * Cabin and the Crocodile Clock, which begin at a wall.) */
static const uint8_t open_scenes[] = { 0, 1, 3, 5, 7, 8, 10, 13, 14, 15 };
#define OPEN_SCENES ((int)sizeof(open_scenes))
static int open_index(int scene)
{
	for (int i = 0; i < OPEN_SCENES; i++) if (open_scenes[i] == scene) return i;
	return -1;
}
int practice_scene(int scene) { return open_index(scene) >= 0 ? scene : 5; }

/* The training dummy: a robed pirate (the third sort's first rank). He waits standing, where the first sort
 * crouches now and then, and can be thrown, where the fourth cannot; every preset combo lands on him. */
#define DUMMY_KIND 6

void practice_defaults(PracticeSetup *s)
{
	memset(s, 0, sizeof(*s));
	s->scene = 5;
	s->moves = 1;
	s->inputs = 1;
	s->combo = 0;
}

const char *practice_item_name(int item)
{
	static const char *names[PR_SETUP_ITEMS] = { "Fighter", "Background", "Moves", "Show Inputs", "Super Bar" };
	return names[item];
}

const char *practice_item_value(const PracticeSetup *s, int item)
{
	switch (item) {
	case PR_CHARACTER: return characters[s->character % 5];
	case PR_SCENE: return scene_names[s->scene % SCENES];
	case PR_MOVES: return s->moves ? "Plus" : "Arcade";
	case PR_INPUTS: return s->inputs ? "On" : "Off";
	case PR_BAR: return s->bar ? "Always Full" : "Normal";
	}
	return "";
}

const char *practice_item_help(int item)
{
	static const char *help[PR_SETUP_ITEMS] = {
		"Who you play as.",
		"Where you practise: the game's scenes with an open floor. You face a training dummy who stands still, never attacks and cannot be beaten.",
		"The arcade's moves, or Plus's (the combo routes, the roll, the Super and Hyper Combos, the EX Special Attack).",
		"The buttons you press, newest at the top, with how many frames each was held.",
		"With Plus's moves: the super bar is kept full, for the Hyper Combo and the EX Special Attack.",
	};
	return help[item];
}

void practice_item_step(PracticeSetup *s, int item, int dir)
{
	const int d = dir < 0 ? -1 : 1;
	switch (item) {
	case PR_CHARACTER: s->character = (s->character + 5 + d) % 5; s->combo = 0; break;
	case PR_SCENE: s->scene = open_scenes[(open_index(practice_scene(s->scene)) + OPEN_SCENES + d) % OPEN_SCENES]; break;
	case PR_MOVES: s->moves = !s->moves; s->combo = 0; break;
	case PR_INPUTS: s->inputs = !s->inputs; break;
	case PR_BAR: s->bar = !s->bar; break;
	}
}

/* ---- the mode's state --------------------------------------------------------------------------------- */
static bool active;
static bool settling;                         /* (setting up: the opponents come in as they do) */
static bool holding;                          /* the game is under way: what practice holds is held */
static int spawn[LIST_MAX], nspawn;           /* the kinds that come */
static uint8_t *snap;                         /* the moment kept */
static size_t snap_size;
static PracticeSetup cur;                     /* the setup being played */

bool practice_on(void) { return active; }

/* the kinds a setup brings: the dummy */
static void choose_kinds(void)
{
	nspawn = 1;
	spawn[0] = DUMMY_KIND;
}

/* The scene's arrivals written over: those chosen, each as the game itself brings one of its kind somewhere (an
 * arrival of the game's own, copied: how it comes, its depth, the record), all at the scene's start, to be beaten.
 * The same list for every scene (the game is begun at the chosen one). */
void practice_install(uint8_t *program, const uint8_t *rom)
{
	if (!active || !nspawn) return;
	static uint32_t sample[KINDS];
	memset(sample, 0, sizeof(sample));
	for (int s = 0; s < SCENES; s++) {
		uint32_t a = far_at(rom, S2 + T_ARRIVE + 4u * (unsigned)s);
		if (a < 0x20000 || a >= 0xff000) continue;
		for (int n = 0; n < 400 && rd16(rom, a) != 0xffff; n++) {
			const bool timed = (rd16(rom, a) & 0x8000) != 0;
			const uint16_t r = rd16(rom, WHO_SEG + rd16(rom, a + 8));
			const int k = r == 0xffff ? -1 : kind_of(rom, r);
			const int16_t dx = (int16_t)rd16(rom, a + 2);
			/* (a pirate is best taken from one walking in from the edge on the floor: that suits any place) */
			const bool walker = !timed && (dx == 64 || dx == 448) && !(rd16(rom, a + 6) & 0x3fff);
			if (k >= 0 && k < KINDS && (!sample[k] || (k < KIND_BOSS && walker && !(rd16(rom, sample[k] + 6) == 0xc000)))) sample[k] = a;
			a += timed ? 12 : 11;
		}
	}
	uint32_t at = LIST_AT;
	for (int i = 0; i < nspawn; i++) {
		const int k = spawn[i];
		if (!sample[k]) continue;
		memcpy(&program[at], &rom[sample[k]], 11);
		wr16(program, at, 16);                                                /* at the start (the screen moves on a little) */
		wr16(program, at + 6, (uint16_t)(rd16(program, at + 6) | 0xc000));   /* to be beaten, and counted */
		at += 11;
	}
	wr16(program, at, 0xffff);
	/* and how many may be on the screen at once (the scene's own say three or so): all of them, from the start
	 * (a list of: up to where, then how many for one to four players) */
	const uint32_t most = MOST_AT;
	wr16(program, most, 0x7fff);
	for (int k = 0; k < 4; k++) wr16(program, most + 2 + 2u * (unsigned)k, LIST_MAX);
	wr16(program, most + 10, 0xffff);
	for (int s = 0; s < SCENES; s++) {
		wr16(program, S2 + T_ARRIVE + 4u * (unsigned)s, (uint16_t)(LIST_AT - WHO_SEG));
		wr16(program, S2 + T_ARRIVE + 4u * (unsigned)s + 2, 0x5040);
		wr16(program, S2 + T_MOST + 4u * (unsigned)s, (uint16_t)(most - WHO_SEG));
		wr16(program, S2 + T_MOST + 4u * (unsigned)s + 2, 0x5040);
	}
}

/* the opponents now: those of the enemies' kinds, alive */
static int opponents(const M92 *m, GameActor *out, int max)
{
	static GameActor act[GAME_MAX_ACTORS];
	const int n = game_actors(m, act, GAME_MAX_ACTORS);
	int k = 0;
	for (int i = 0; i < n && k < max; i++)
		if (act[i].player < 0 && act[i].type - 5 < ENEMY_KINDS && act[i].health > 0) out[k++] = act[i];
	return k;
}

/* where everyone stands: the player left of the middle, the opponents ahead, facing them */
static void place(M92 *m)
{
	static const int at[LIST_MAX][2] = { { 0, 0 }, { 34, -22 }, { 34, 22 }, { 70, 0 }, { 70, -30 }, { 70, 30 } };
	const uint32_t me = 0x8500;
	const int px = 200, py = 200;
	w16(m, me + 0x22, (uint16_t)px);
	w16(m, me + 0x26, (uint16_t)py);
	m->ram[me + 0x16] &= (uint8_t)~2;   /* facing right */
	GameActor op[LIST_MAX];
	const int n = opponents(m, op, LIST_MAX);
	for (int i = 0; i < n; i++) {
		const int x = px + 46 + at[i][0], y = py + at[i][1];
		const uint32_t o = op[i].obj & 0xffff;
		w16(m, o + 0x22, (uint16_t)(x > 400 ? 400 : x));
		w16(m, o + 0x26, (uint16_t)y);
		memset(&m->ram[o + 0x3a], 0, 6);   /* standing still */
		m->ram[o + 0x16] |= 2;              /* facing left, at the player */
	}
}

/* Standing still. A pirate counts down the frames to his next move (+0x47) and does nothing else meanwhile but
 * stand: the count held, he never walks, turns or attacks. Hit, he answers as ever (flinches, falls, is thrown,
 * gets up), and then stands again. (Emptying the table each enemy decides from, +0x44, as bosses would need, leaves
 * him going over whatever he did last, an attack too.) */
static void freeze(M92 *m)
{
	GameActor op[LIST_MAX];
	const int n = opponents(m, op, LIST_MAX);
	for (int i = 0; i < n; i++) m->ram[(uint16_t)(op[i].obj + 0x47)] = 60;
}

/* Back in reach. Thrown or knocked away he stays where he lands, maybe off the screen (the screen shows x 96 to
 * 416): once he has lain or stood there a while, unhit, and the player is at rest, he is put back in front of
 * them, facing them. */
#define BACK_AFTER 150
static uint16_t lane;                       /* how deep in the picture both stand: practice is on one lane (0: they are still being put there) */
static uint16_t lock_scroll;
static int snap_put_x = -1, snap_put_y;    /* where the screen stands (RAM 64), as practice began */
static int still_for, still_x, still_y;
static int put_x = -1, put_y;   /* where he was last put (by practice): not moved from there, the player walked away */
static uint16_t still_hit;

static bool player_resting(const M92 *m);

static void bring_back(const App *a)
{
	M92 *m = a->m;
	GameActor op[LIST_MAX];
	if (opponents(m, op, LIST_MAX) < 1) return;
	const uint32_t o = op[0].obj & 0xffff;
	const uint16_t hit = r16(m, o + 0x58);   /* (the last hit he took, by its serial) */
	if (op[0].z == 0 && op[0].x == still_x && op[0].y == still_y && hit == still_hit) still_for++;
	else still_for = 0;
	still_x = op[0].x; still_y = op[0].y; still_hit = hit;
	const int px = (int16_t)r16(m, 0x8500 + 0x22), py = (int16_t)r16(m, 0x8500 + 0x26);
	const int dx = op[0].x - px, dy = op[0].y - py;
	const int edge = app_wide_margin(a->cfg.widescreen);   /* (the picture wider by this at either side) */
	const bool off = op[0].x < 112 - edge || op[0].x > 400 + edge, moved = op[0].x != put_x || op[0].y != put_y;
	const bool away = off || (moved && (dx > 110 || dx < -110 || dy > 48 || dy < -48));
	if (still_for < BACK_AFTER || !away || !player_resting(m)) return;
	int side = (m->ram[0x8500 + 0x16] & 2) ? -1 : 1;   /* (where the player faces, if there is room) */
	if (px + side * 46 < 112 - edge || px + side * 46 > 400 + edge) side = -side;
	const int x = px + side * 46;
	w16(m, o + 0x22, (uint16_t)x);
	w16(m, o + 0x26, (uint16_t)py);
	memset(&m->ram[o + 0x3a], 0, 6);
	if (side > 0) m->ram[o + 0x16] |= 2; else m->ram[o + 0x16] &= (uint8_t)~2;   /* facing the player */
	still_for = 0;
	put_x = x; put_y = py;
}

/* every frame: what practice holds (the player's health, lives and time; a dummy who cannot be beaten and stands
 * still) */
static void hold(App *a)
{
	M92 *m = a->m;
	GameTraining t = { true, true, true, settling, true };
	game_training_apply(m, &t);
	freeze(m);
	if (!settling) {
		/* The screen kept where it is: the game scrolls to follow the players but no further than its limits on
		 * either side (RAM A5DA the furthest right, 7E the furthest left, as it sets them for a fight that must be
		 * won first); both are the place practice began at, so the scene never moves on. */
		w16(m, 0xa5da, lock_scroll);
		w16(m, 0x7e, lock_scroll);
		bring_back(a);
		/* one lane: nobody nearer or further back than where they began (up and down only choose moves: see practice_input) */
		GameActor op[LIST_MAX];
		if (lane) {
			w16(m, 0x8500 + 0x26, lane);
			if (opponents(m, op, LIST_MAX) > 0) w16(m, (op[0].obj & 0xffff) + 0x26, lane);
		}
	}
	if (cur.moves && cur.bar) plus_bar_fill(m, 0);
	/* a combo with the EX Special Attack or a Super in it: the super bar as full as that takes, again once it has been spent
	 * (half for the Super of four blows: full, it would be the long one). The bar is the player's own for every other. */
	if (cur.moves && shown_needs_bar && !plus_super(m)) plus_bar_set(m, 0, shown_needs_bar);
}

/* the game begun and set up, unseen: a coin, start, the character, the scene; walked on until the opponents come;
 * everyone put in place; and that moment kept */
static void drain_sound(App *a);

static bool set_up(App *a)
{
	M92 *m = a->m;
	m->no_draw = true;
	lane = 0;
	int phase = 0, waiting = 0, choosing = 0, walked = 0, settled = 0, placed = 0;
	bool ok = false;
	for (int frame = 1; frame < 8000 && !ok; frame++) {
		uint8_t p0 = 0;
		uint16_t coins = 0x7f;
		/* (the map before the first stage, "STARTE": the scene to come is the one chosen) */
		if (!memcmp(&m->ram[0x0a], "TSRAET", 6) && m->ram[0x2e] == 0 && !m->ram[0x2f]) m->ram[0x2e] = (uint8_t)cur.scene;
		if (phase == 0) {
			/* a coin, start, a button; on the choice of character ("PSEL"), the cursor to the right, the button (twice: the
			 * second for the choice of colours, when there is one) */
			if (frame >= 600 && frame < 608) coins &= ~0x04;
			if (frame >= 640 && frame < 648) coins &= ~0x01;
			if (!memcmp(&m->ram[0x0a], "ESML", 4) && (++waiting % 40) >= 30) p0 |= 0x80;   /* ("press any button") */
			if (!memcmp(&m->ram[0x0a], "SPLE", 4)) {
				const int t = ++choosing - 30;
				for (int k = 0; k < cur.character; k++)
					if (t >= 16 * k && t < 16 * k + 6) p0 |= 0x01;
				if ((t >= 16 * cur.character + 16 && t < 16 * cur.character + 24) || (t >= 16 * cur.character + 66 && t < 16 * cur.character + 74)) p0 |= 0x80;
			}
			if (!memcmp(&m->ram[0x0a], "TSEG", 4) && (game_active_players(m) & 1)) phase = 1;
		} else if (phase == 1) {
			/* on to the right until they have all come */
			GameActor op[LIST_MAX];
			if (opponents(m, op, LIST_MAX) >= nspawn || ++walked > 400) phase = 2;
			else p0 |= 0x01;
		} else if (phase == 2) {
			/* they come in as they do (a boss's entrance, a pirate sitting up), their hits passing through: then on */
			GameActor op[LIST_MAX];
			const int k = opponents(m, op, LIST_MAX);
			bool down = true;   /* (all of them on the floor: not still up a wall or in the air) */
			for (int i = 0; i < k; i++) if (op[i].z != 0) down = false;
			if (++settled >= SETTLE && (down || settled >= 3 * SETTLE)) phase = 3;
		} else {
			/* put in place and held there a moment, deciding nothing, so that what they were doing is over */
			place(m);
			/* (and the player on their feet, at rest: not held, thrown or lying down) */
			const bool rest = m->ram[0x8500 + 0x4e] <= 1 && r16(m, 0x8500 + 0x2a) == r16(m, 0x74);
			if (++placed >= PLACED && (rest || placed > 8 * PLACED)) ok = true;
		}
		m->in.p1_p2 = (uint16_t)((uint8_t)~p0 | 0xff00);
		m->in.p3_p4 = 0xffff;
		m->in.coins = coins;
		holding = phase >= 1;
		settling = phase < 3;
		app_game_frame(a);
	}
	m->no_draw = false;
	drain_sound(a);
	if (!ok) return false;
	snap_size = m92_state_size();
	free(snap);
	snap = (uint8_t *)malloc(snap_size);
	if (!snap) return false;
	lock_scroll = r16(m, 0x64);
	lane = r16(m, 0x8500 + 0x26);
	{
		GameActor op[LIST_MAX];
		if (opponents(m, op, LIST_MAX) > 0) { snap_put_x = op[0].x; snap_put_y = op[0].y; }
	}
	put_x = snap_put_x; put_y = snap_put_y;
	m92_state_save(m, snap);
	return true;
}

bool practice_begin(App *a)
{
	a->cfg.practice.scene = practice_scene(a->cfg.practice.scene);   /* (settings from when every scene was offered) */
	cur = a->cfg.practice;
	mine_load(a);
	choose_kinds();
	active = true;
	holding = false;
	plus_install_hook = practice_install;
	/* the rules: the arcade's, or with Plus's moves, and nothing else of Plus (its speed, its enemies) */
	PlusRules r;
	plus_defaults(&r);
	r.turbo = 0; r.enemy_health = 0; r.enemy_damage = 0; r.enemy_haste = 0; r.player_power = 0; r.boss_rush = 0;
	r.random = 0; r.team = 0;
	r.moves = (uint8_t)(cur.moves ? 1 : 0);
	r.on = 1;
	r.wide = (uint8_t)app_wide_margin(a->cfg.widescreen);   /* (the game's limits at the edges out with the picture) */
	plus_today(&r);
	a->sess.plus = r;
	a->sess.training = true;
	a->sess.ra = false;
	if (replay_playing()) replay_stop(a);
	hiscore_init(a);
	app_reset(a);
	if (!set_up(a)) { practice_end(a); return false; }
	rewind_clear(a);
	a->mode = MODE_GAME;
	landed_count_reset();
	ndone = 0;   /* (progress is the session's) */
	practice_combo_select(a, cur.combo < practice_combo_count(a) ? cur.combo : -1);
	demo_next = false;
	countdown = 3 * PV_COUNT_STEP;   /* ("3, 2, 1", and then it is the player's) */
	return true;
}

void practice_end(App *a)
{
	(void)a;
	active = false;
	nspawn = 0;
	plus_install_hook = NULL;
}

void practice_reset(App *a)
{
	if (!active || !snap) return;
	m92_state_load(a->m, snap);
	put_x = snap_put_x; put_y = snap_put_y; still_for = 0;
	rewind_clear(a);
	trial_reset();
}


/* ---- the player as the game has them ------------------------------------------------------------------ */
#define ME 0x8500u
enum { K_R = 0x01, K_L = 0x02, K_D = 0x04, K_U = 0x08, K_S = 0x10, K_J = 0x40, K_A = 0x80 };   /* (K_S: the Super button; the board has it elsewhere, see pad_bits) */

/* the player's controls as one byte, and back: the Super button is not on the board's own port for them */
static uint8_t pad_bits(const M92 *m) { return (uint8_t)(((uint8_t)~m->in.p1_p2 & 0xcf) | (m->in.coins & PLUS_THIRD_BIT(0) ? K_S : 0)); }
static void pad_set(M92 *m, uint8_t b)
{
	m->in.p1_p2 = (uint16_t)((m->in.p1_p2 & 0xff00) | (uint8_t)~(b & 0xcf));
	m->in.coins = (uint16_t)((m->in.coins & ~PLUS_THIRD_BIT(0)) | (b & K_S ? PLUS_THIRD_BIT(0) : 0));
}

static bool facing_left(const M92 *m) { return (m->ram[ME + 0x16] & 2) != 0; }
static bool on_floor(const M92 *m) { return r16(m, ME + 0x2a) == r16(m, 0x74); }
static uint16_t attack_serial(const M92 *m) { return r16(m, ME + 0x54); }   /* (one more for each attack begun: the same move again too) */

/* the player's state, as a move's name to match: "LEN1" of "P1LEN1" (the game's own moves are named for
 * the character), or Plus's whole name ("STRNG1", "AIR 1"), without spaces at the end */
static void my_state(const M92 *m, char out[8])
{
	char t[7];
	for (int i = 0; i < 6; i++) { char ch = (char)m->ram[(ME + 0x0a + (i ^ 1)) & 0xffff]; t[i] = ch >= 32 && ch < 127 ? ch : ' '; }
	t[6] = 0;
	const char *from = t[0] == 'P' && t[1] >= '1' && t[1] <= '5' ? t + 2 : t;
	snprintf(out, 8, "%s", from);
	/* Holding someone (walked into), a blow while holding, and the throw: by the player's state (+0x4e), as the names are
	 * not the same for all five: most go on walking by name while they hold, and Thudbutt throws under no name at all */
	const uint8_t doing = m->ram[ME + 0x4e];
	if (doing == 0x04) snprintf(out, 8, "%s", !strcmp(out, "LEN2") || !strcmp(out, "LKAT") ? "KNEE" : "LOCK");
	else if (doing == 0xd0) snprintf(out, 8, "NAGE");
	for (int n = (int)strlen(out); n > 0 && out[n - 1] == ' '; n--) out[n - 1] = 0;
}

/* not a move: standing, walking, jumping, landing (and nothing at all) */
static bool resting(const char *st)
{
	static const char *rest[] = { "_KAM", "_KIH", "_MOV", "_JMP", "JMPI", "JEND", "DEN2", "" };
	for (size_t i = 0; i < sizeof(rest) / sizeof(rest[0]); i++) if (!strcmp(st, rest[i])) return true;
	return false;
}

static bool player_resting(const M92 *m)
{
	char st[8];
	my_state(m, st);
	return resting(st) && on_floor(m);
}

/* keys as written in a combo ("FA": forward and attack) and as the game is given them, the way the player faces */
static uint8_t keys_bits(const char *k, bool left)
{
	uint8_t b = 0;
	for (; *k; k++)
		switch (*k) {
		case 'F': b |= left ? K_L : K_R; break;
		case 'B': b |= left ? K_R : K_L; break;
		case 'U': b |= K_U; break;
		case 'D': b |= K_D; break;
		case 'A': b |= K_A; break;
		case 'J': b |= K_J; break;
		case 'S': b |= K_S; break;
		}
	return b;
}
static void bits_keys(uint8_t b, bool left, char out[8])
{
	int n = 0;
	if (b & (left ? K_L : K_R)) out[n++] = 'F';
	if (b & (left ? K_R : K_L)) out[n++] = 'B';
	if (b & K_U) out[n++] = 'U';
	if (b & K_D) out[n++] = 'D';
	if (b & K_A) out[n++] = 'A';
	if (b & K_J) out[n++] = 'J';
	if (b & K_S) out[n++] = 'S';
	out[n] = 0;
}

/* ---- combos ------------------------------------------------------------------------------------------- */
#define MAX_STEPS 16
#define MAX_MINE 24
typedef struct { char keys[6]; char match[32]; uint8_t hold; } CStep;   /* match: names with '/' between; "" a press alone */
typedef struct { char name[48]; int n; CStep step[MAX_STEPS]; int character, moves; bool mine; } Combo;

/* The presets, for everyone: "name|keys:match,keys:match..." (keys: F B U D A J, S the Super; a ~ after them: held, as for
 * the EX Special Attack). The landing special is each character's own (JAT3, Pockets' JUDA, Thudbutt's DEND). */
#define FINISH "TOD1/TDO1/TODO/TDO2/TOD2"
#define ALL 0x1f
#define NOT_RUFIO 0x1d
#define RUFIO 0x02
/* (Rufio's combo has one hit more: his third comes twice, and a route begins at the second of them) */
#define HITS "A:SUB1,A:LEN1,A:LEN2"
#define HITS_R "A:SUB1,A:LEN1,A:LEN2,A:LEN2"
static const struct { uint8_t plus, who; const char *text; } presets[] = {
	{ 0, NOT_RUFIO, "Four-Hit Combo|" HITS ",A:" FINISH },
	{ 0, RUFIO, "Five-Hit Combo|" HITS_R ",A:" FINISH },
	/* (not the dives in: the dive knocks him out of reach of the rest; and some only for those whose Special or EX
	 * Special Attack comes soon enough, the second blow having landed, to catch him before he is free again) */
	{ 0, 0x0d, "Two Hits into a Special|A:SUB1,A:LEN1,AJ:KAIH" },
	{ 1, NOT_RUFIO, "Rush Route|" HITS ",FA:STRNG1,A:STRNG2,A:LAUNCH" },
	{ 1, NOT_RUFIO, "Air Route|" HITS ",UA:AIR 1,A:AIR 2,A:AIR 3" },
	{ 1, NOT_RUFIO, "Ground Route|" HITS ",DA:LOW 1,A:LOW 2,A:LOW 3" },
	{ 1, NOT_RUFIO, "Rush into Ground|" HITS ",FA:STRNG1,A:STRNG2,DA:LOW 1,A:LOW 2,A:LOW 3" },
	{ 1, NOT_RUFIO, "Ground into Air|" HITS ",DA:LOW 1,A:LOW 2,UA:AIR 1,A:AIR 2,A:AIR 3" },
	{ 1, RUFIO, "Rush Route|" HITS_R ",FA:STRNG1,A:STRNG2,A:LAUNCH" },
	{ 1, RUFIO, "Air Route|" HITS_R ",UA:AIR 1,A:AIR 2,A:AIR 3" },
	{ 1, RUFIO, "Ground Route|" HITS_R ",DA:LOW 1,A:LOW 2,A:LOW 3" },
	{ 1, RUFIO, "Rush into Ground|" HITS_R ",FA:STRNG1,A:STRNG2,DA:LOW 1,A:LOW 2,A:LOW 3" },
	{ 1, RUFIO, "Ground into Air|" HITS_R ",DA:LOW 1,A:LOW 2,UA:AIR 1,A:AIR 2,A:AIR 3" },
	{ 1, ALL, "Two Hits into a Roll|A:SUB1,A:LEN1,FAJ:ROLL" },
	{ 1, ALL, "Two Hits into a Super Combo|A:SUB1,A:LEN1,S:SUPER" },
	{ 1, ALL, "Two Hits into a Hyper Combo|A:SUB1,A:LEN1,S:SUPER8" },
	{ 1, 0x05, "Two Hits into an EX Special Attack|A:SUB1,A:LEN1,AJ~:EX" },
};
#define NPRESETS ((int)(sizeof(presets) / sizeof(presets[0])))
static bool preset_here(int k) { return (presets[k].who >> cur.character & 1) && (!presets[k].plus || cur.moves); }

static Combo mine[MAX_MINE];   /* the player's own, of every character and move set */
static int nmine;
static bool mine_loaded;
static char mine_path[1100];

static bool parse_combo(const char *text, Combo *c)
{
	memset(c, 0, sizeof(*c));
	const char *bar = strchr(text, '|');
	if (!bar || bar - text >= (int)sizeof(c->name)) return false;
	memcpy(c->name, text, (size_t)(bar - text));
	const char *q = bar + 1;
	while (*q && c->n < MAX_STEPS) {
		CStep *st = &c->step[c->n];
		const char *colon = strchr(q, ':');
		if (!colon) return false;
		int k = 0;
		for (const char *r = q; r < colon && k < 5; r++) {
			if (*r == '~') st->hold = 40;
			else st->keys[k++] = *r;
		}
		const char *end = strchr(colon + 1, ',');
		if (!end) end = colon + 1 + strlen(colon + 1);
		const size_t len = (size_t)(end - colon - 1);
		if (len >= sizeof(st->match)) return false;
		memcpy(st->match, colon + 1, len);
		st->match[len] = 0;
		/* (a line's end) */
		for (int n = (int)strlen(st->match); n > 0 && (st->match[n - 1] == '\n' || st->match[n - 1] == '\r'); n--) st->match[n - 1] = 0;
		c->n++;
		q = *end ? end + 1 : end;
	}
	return c->n > 0;
}

static void combo_text(const Combo *c, char *out, size_t n)
{
	size_t at = (size_t)snprintf(out, n, "%s|", c->name);
	for (int i = 0; i < c->n && at < n; i++)
		at += (size_t)snprintf(out + at, n - at, "%s%s%s:%s", i ? "," : "", c->step[i].keys, c->step[i].hold ? "~" : "", c->step[i].match);
}

static void mine_load(const App *a)
{
	if (mine_loaded) return;
	mine_loaded = true;
	snprintf(mine_path, sizeof(mine_path), "%spractice.cfg", a->base_dir);
	FILE *f = fopen(mine_path, "r");
	if (!f) return;
	char line[1024];
	while (fgets(line, sizeof(line), f) && nmine < MAX_MINE) {
		int ch, mv, off = 0;
		if (line[0] == '#' || sscanf(line, "combo = %d %d %n", &ch, &mv, &off) < 2 || !off) continue;
		Combo c;
		if (!parse_combo(line + off, &c)) continue;
		c.character = ch % 5; c.moves = mv ? 1 : 0; c.mine = true;
		mine[nmine++] = c;
	}
	fclose(f);
}

static void mine_save(void)
{
	FILE *f = fopen(mine_path, "w");
	if (!f) return;
	fprintf(f, "# Practice: combos recorded by the player. combo = character (0-4) moves (0 arcade, 1 Plus) name|keys:move,...\n");
	for (int i = 0; i < nmine; i++) {
		char t[900];
		combo_text(&mine[i], t, sizeof(t));
		fprintf(f, "combo = %d %d %s\n", mine[i].character, mine[i].moves, t);
	}
	fclose(f);
}

/* the list for the setup being played: the arcade's, Plus's (with Plus's moves), the player's own */
static int list_index(int i, int *preset, int *own)
{
	*own = *preset = -1;
	for (int k = 0; k < NPRESETS; k++) if (preset_here(k) && i-- == 0) { *preset = k; return 1; }
	for (int k = 0; k < nmine; k++)
		if (mine[k].character == cur.character && mine[k].moves == (cur.moves ? 1 : 0) && i-- == 0) { *own = k; return 1; }
	return 0;
}

int practice_combo_count(const App *a)
{
	(void)a;
	int n = 0;
	for (int k = 0; k < NPRESETS; k++) if (preset_here(k)) n++;
	for (int k = 0; k < nmine; k++) if (mine[k].character == cur.character && mine[k].moves == (cur.moves ? 1 : 0)) n++;
	return n;
}

/* how full the super bar must be for a combo */
static int combo_bar(const Combo *c)
{
	int most = 0;
	for (int k = 0; k < c->n; k++) if (needs_bar(c->step[k].match) > most) most = needs_bar(c->step[k].match);
	return most;
}

static bool combo_get(int i, Combo *out)
{
	int pre, own;
	if (i < 0 || !list_index(i, &pre, &own)) return false;
	if (own >= 0) { *out = mine[own]; return true; }
	return parse_combo(presets[pre].text, out);
}

const char *practice_combo_name(const App *a, int i)
{
	static Combo c;
	(void)a;
	if (i < 0) return "None";
	return combo_get(i, &c) ? c.name : "None";
}

/* ---- the trial: the combo shown, lighting up step by step ---------------------------------------------- */
static Combo shown;
static bool have_shown;
#define JGRACE 3
#define PRACTICE_LANDED_SOUND 0x30   /* a combo landed: the game's own chime, the one a coin makes */
typedef struct {
	int jstep;                     /* steps begun */
	bool hit[MAX_STEPS];           /* those of them that connected */
	int begun_at[MAX_STEPS];
	int t, since, idle_for, neutral_for;
	bool started;                  /* the first blow has connected */
	char last_state[8];
	uint16_t serial_was, hs_was;
	int hp_was;
	uint8_t last_bits;
	bool have_dummy;
	/* the player's last press: its buttons (A, J: both, if the second came within 2 frames), the stick then, how
	 * long ago (-1: none), and whether a step has been begun by it already */
	uint8_t press_btn, press_dir;
	int press_age;
	bool press_used;
	/* a move begun from a press that is not the next step: judged 2 frames on (the second button of a pair may
	 * not have come yet), as a new try if it is the first step, or else as the wrong button */
	int wrong_at, wrong_step;
	bool wrong_first;
	int why;                       /* (why the last drop) */
} Judge;
enum { JW_NONE, JW_MISSED, JW_LATE, JW_WRONG };
enum { J_RUN, J_LANDED, J_DROPPED };

static Judge J;   /* the player's tries */

static void jreset(Judge *j)
{
	j->jstep = 0;
	memset(j->hit, 0, sizeof(j->hit));
	j->since = j->idle_for = j->neutral_for = 0;
	j->started = false;
	j->wrong_at = -1;
}
static void jinit(Judge *j) { memset(j, 0, sizeof(*j)); j->press_age = -1; jreset(j); }

static int landed_count;        /* times landed whole */
static int flash_done, flash_drop;   /* frames left of "COMBO!" and of "DROPPED" */
static int dropped_at;          /* (the step it was dropped at, to show) */
static int dropped_why;         /* (and why: JW_...) */
static bool advance;            /* landed: on to the next combo once "COMBO!" has shown */
#define MAX_DONE 64
static char done_names[MAX_DONE][48];   /* the combos landed this session (by name: the player's own come and go) */

static bool done_has(const char *name)
{
	for (int k = 0; k < ndone; k++) if (!strcmp(done_names[k], name)) return true;
	return false;
}
static void done_add(const char *name)
{
	if (done_has(name) || ndone >= MAX_DONE) return;
	snprintf(done_names[ndone++], sizeof(done_names[0]), "%s", name);
}
static uint8_t last_bits;        /* (the inputs of the frame before) */

static bool name_matches(const char *list, const char *st, const M92 *m, bool entered)
{
	if (!strcmp(list, "EX")) return plus_super(m) >= PLUS_SUPER_FRAMES - 1 && plus_super_player(m) == 0;
	if (!entered || !st[0]) return false;
	if (!strcmp(list, "*")) return !resting(st);   /* (any move: for tests) */
	char t[32];
	snprintf(t, sizeof(t), "%s", list);
	for (char *tok = strtok(t, "/"); tok; tok = strtok(NULL, "/"))
		if (!strcmp(tok, st)) return true;
	return false;
}

void practice_combo_select(App *a, int i)
{
	cur.combo = i;
	a->cfg.practice.combo = i;
	have_shown = combo_get(i, &shown);
	shown_needs_bar = have_shown ? combo_bar(&shown) : 0;
	jinit(&J);
	landed_count = flash_done = flash_drop = 0;
	advance = false;
}

bool practice_combo_done(const App *a, int i)
{
	Combo c;
	(void)a;
	return i >= 0 && combo_get(i, &c) && done_has(c.name);
}

int practice_combos_done(const App *a)
{
	int n = 0;
	for (int i = 0; i < practice_combo_count(a); i++) n += practice_combo_done(a, i);
	return n;
}

/* the next to try: the next one along not yet landed (or, all landed, simply the next) */
static int next_combo(const App *a)
{
	const int n = practice_combo_count(a);
	if (n <= 0) return -1;
	for (int k = 1; k <= n; k++) {
		const int i = (cur.combo + k + n) % n;
		if (!practice_combo_done(a, i)) return i;
	}
	return (cur.combo + 1 + n) % n;
}

/* The judge. As in today's fighting games, a combo counts when the right buttons are pressed and every blow
 * connects, with the dummy given no moment free between them; and nothing is timed against a clock of its own:
 * each step is judged from the one before.
 * - A step that is a plain blow ("A") is begun when a new move begins (the player's state name changes) within 4
 *   frames of a press of A, if that move is one of the chain's blows, with the stick as the step asks (none
 *   for a step with no direction). Whatever move the game makes of it counts: Pockets' second jab, pressed a
 *   little late, is another jab than the chain's, and still a blow. Any other step (a special, a route's move, a
 *   roll, the EX Special Attack) is begun only when that move itself comes out. The move named counts too,
 *   however it came, and again by the attack serial at +0x54 for the same move twice (a serial alone is not
 *   put down to a press: some moves, Plus's AIR 2 among them, swing twice by themselves). A jump step is its keys alone; the EX Special Attack is Plus's own sign of it.
 * - Every step that is an attack must then connect: the dummy's health going down (+0x6e: blows, specials, Plus's
 *   moves and throws all take some), before the next step has been under way for JGRACE frames, or the player
 *   being back at rest without it. If not, it MISSED. (The dummy, held idle, never blocks; a blow that does no
 *   harm is a miss.)
 * - From the first blow that connects, the dummy must not get back to standing (his hurt byte, +0x1c, is 0 only
 *   standing at rest: 0xfe reeling, 0xff in the air or down, 2 landing and lying) before the last one lands: if
 *   he does, the next step came TOO LATE. Too long doing nothing is too late as well.
 * - A press that begins another move than the next step's begins the combo again if it is the first step's, or is
 *   the WRONG BUTTON. Moves that follow on by themselves (no press of their own) are left alone.
 * The combo is landed when the last step's blow connects. The same judge, with its state, follows the demo's
 * search (see search_from), so the demo only shows combos that are combos. */
static bool needs_hit(const CStep *st) { return st->match[0] != 0 && !(!strcmp(st->match, "LOCK") && !strchr(st->keys, 'A')); }   /* (not a jump, nor taking hold) */

/* the first step begun that has not connected (or the steps begun, if all have) */
static int first_unhit(const Judge *j, const Combo *c)
{
	for (int k = 0; k < j->jstep; k++) if (needs_hit(&c->step[k]) && !j->hit[k]) return k;
	return j->jstep;
}

static int jdrop(Judge *j, int why, int at, int *drop_at)
{
	*drop_at = at;
	jreset(j);
	j->why = why;
	return J_DROPPED;
}

/* the last press is the step's: its buttons, and its stick (exactly none, for a step with none) */
static bool press_is(const Judge *j, const CStep *st, bool left, bool renamed)
{
	if (!renamed || j->press_age < 0 || j->press_age > 4 || j->press_used) return false;
	const uint8_t need = keys_bits(st->keys, left), nb = need & (K_A | K_J | K_S), nd = need & 0x0f;
	if (!nb || (j->press_btn & nb) != nb) return false;
	return nd ? (j->press_dir & nd) == nd : j->press_dir == 0;
}

/* a plain blow of the chain, one jab or another (SUB1-3, LEN1-2): any of them is the step "A" */
static bool plain_blow(const char *st) { return !strncmp(st, "SUB", 3) || !strncmp(st, "LEN", 3); }

static bool step_begun(const Judge *j, const CStep *st, const char *now, const M92 *m, bool entered, bool renamed, uint8_t bits, uint8_t pressed)
{
	if (!st->match[0]) {
		const uint8_t need = keys_bits(st->keys, facing_left(m));
		return (bits & need) == need && (pressed & need);
	}
	if (!strcmp(st->match, "EX")) return name_matches("EX", now, m, true);
	if (!entered || resting(now)) return false;
	if (name_matches(st->match, now, m, true)) return true;
	/* the buttons alone only for a plain blow: a special, a route's move, a roll must itself come out */
	return !strcmp(st->keys, "A") && plain_blow(now) && press_is(j, st, facing_left(m), renamed);
}

static int jfeed(Judge *j, const Combo *c, const M92 *m, uint8_t bits, int *drop_at)
{
	char st[8];
	my_state(m, st);
	const uint16_t serial = attack_serial(m);
	const bool renamed = strcmp(st, j->last_state) != 0, entered = renamed || serial != j->serial_was;
	const uint8_t pressed = (uint8_t)(bits & ~j->last_bits);
	j->serial_was = serial;
	snprintf(j->last_state, sizeof(j->last_state), "%s", st);
	j->last_bits = bits;
	j->t++;
	/* the press */
	if (pressed & (K_A | K_J | K_S)) {
		if (j->press_age >= 0 && j->press_age <= 2 && !j->press_used) j->press_btn |= pressed & (K_A | K_J | K_S);
		else { j->press_btn = pressed & (K_A | K_J | K_S); j->press_used = false; j->press_age = 0; }
		j->press_dir = bits & 0x0f;
	} else if (j->press_age >= 0) j->press_age++;
	/* the dummy: hit this frame (his health down, or the serial of the last blow he took changed), standing */
	bool hit = false, standing = false;
	GameActor op[LIST_MAX];
	if (opponents(m, op, LIST_MAX) > 0) {
		const uint32_t d = op[0].obj & 0xffff;
		const int hp = (int16_t)r16(m, d + 0x6e);
		const uint16_t hs = r16(m, d + 0x58);
		if (j->have_dummy) hit = hp < j->hp_was || hs != j->hs_was;
		j->hp_was = hp; j->hs_was = hs; j->have_dummy = true;
		standing = m->ram[d + 0x1c] == 0 && op[0].z == 0;
	}
	if (!c || c->n <= 0) return J_RUN;
	j->since++;
	j->idle_for = (resting(st) && on_floor(m)) ? j->idle_for + 1 : 0;
	if (hit && j->jstep > 0) {
		const int k = first_unhit(j, c);
		if (k < j->jstep) j->hit[k] = true;
		j->started = true;
		j->since = 0;
	}
	if (j->jstep > 0 && first_unhit(j, c) == j->jstep && j->jstep == c->n) { jreset(j); return J_LANDED; }
	/* the dummy free again before the end: the step not yet connected came too late */
	j->neutral_for = j->started && standing ? j->neutral_for + 1 : 0;
	if (j->jstep > 0 && j->neutral_for >= 2) return jdrop(j, JW_LATE, first_unhit(j, c), drop_at);
	/* a blow that did not connect: the next step well under way, or the player back at rest */
	for (int k = 0; k + 1 < j->jstep; k++)
		if (needs_hit(&c->step[k]) && !j->hit[k] && j->t - j->begun_at[k + 1] > JGRACE) return jdrop(j, JW_MISSED, k, drop_at);
	if (j->jstep > 0 && first_unhit(j, c) < j->jstep && j->idle_for > 6) return jdrop(j, JW_MISSED, first_unhit(j, c), drop_at);
	/* the next step */
	if (j->jstep < c->n && step_begun(j, &c->step[j->jstep], st, m, entered, renamed, bits, pressed)) {
		if (j->press_age >= 0 && j->press_age <= 4) j->press_used = true;
		j->begun_at[j->jstep] = j->t;
		j->hit[j->jstep] = false;
		j->jstep++;
		j->since = j->idle_for = 0;
		j->wrong_at = -1;
		return J_RUN;
	}
	/* a move begun from a press, not the next step's: judged 2 frames on */
	const bool from_press = renamed && !resting(st) && j->press_age >= 0 && j->press_age <= 4 && !j->press_used;
	const bool to_ex = j->jstep < c->n && !strcmp(c->step[j->jstep].match, "EX") && !strcmp(st, "KAIH");   /* (Plus's EX Special Attack begins as the Special Attack) */
	if (j->jstep > 0 && from_press && !to_ex && j->wrong_at < 0) {
		j->wrong_at = j->t;
		j->wrong_step = j->jstep;
		j->wrong_first = step_begun(j, &c->step[0], st, m, true, true, bits, pressed);
	}
	if (j->wrong_at >= 0 && j->jstep == 0) j->wrong_at = -1;
	if (j->wrong_at >= 0 && j->t - j->wrong_at >= 2) {
		const int when = j->wrong_at;
		if (j->wrong_first || step_begun(j, &c->step[0], st, m, true, true, bits, pressed)) {
			jreset(j);
			j->press_used = true;
			j->begun_at[0] = when;
			j->jstep = 1;
			return J_RUN;
		}
		return jdrop(j, JW_WRONG, j->wrong_step, drop_at);
	}
	if (j->jstep > 0 && (j->idle_for > 24 || j->since > 150)) return jdrop(j, JW_LATE, first_unhit(j, c), drop_at);
	return J_RUN;
}

static void judge(const M92 *m, uint8_t bits)
{
	if (flash_done) flash_done--;
	if (flash_drop) flash_drop--;
	int at = 0, had = 0, have = 0;
	for (int k = 0; k < J.jstep; k++) had += J.hit[k];
	const int r = jfeed(&J, have_shown ? &shown : NULL, m, bits, &at);
	/* a note for each step that lands, each higher than the last (the demo's too: it is the rhythm to learn) */
	for (int k = 0; k < J.jstep; k++) have += J.hit[k];
	if (!rec_on && (r == J_LANDED || have > had)) sfx_step(r == J_LANDED ? had : have - 1);
	if (r == J_LANDED) {
		landed_count++; flash_done = 90;
		m92_sound_command((M92 *)m, PRACTICE_LANDED_SOUND);
		if (!demo_on && !rec_on) { done_add(shown.name); advance = true; }   /* (the demo's landing is not the player's) */
	} else if (r == J_DROPPED) { dropped_at = at; dropped_why = J.why; flash_drop = 60; }
}

/* ---- the inputs, as they came ------------------------------------------------------------------------- */
#define HISTORY 24
static struct { uint8_t bits; int frames; } hist[HISTORY];   /* [0] the newest */
static int nhist;

static void history_add(uint8_t bits)
{
	bits &= K_R | K_L | K_D | K_U | K_A | K_J | K_S;
	if (nhist && hist[0].bits == bits) { if (hist[0].frames < 99) hist[0].frames++; return; }
	memmove(&hist[1], &hist[0], sizeof(hist[0]) * (HISTORY - 1));
	hist[0].bits = bits;
	hist[0].frames = 1;
	if (nhist < HISTORY) nhist++;
}

/* ---- the demo: the frames each press must come on, found from the moment kept ----------------------------- */
#define MAX_TL 2400
static uint8_t tl[MAX_TL];      /* what the player presses, frame by frame, from the moment kept */
static int ntl, tl_pos;
static bool searching;
static int demo_for = -2;   /* the combo the timeline is for */
static int demo_reached;        /* steps the search found */

/* one frame of the game, unseen, with these inputs */
static void step_frame(App *a, uint8_t bits, int bar)
{
	M92 *m = a->m;
	m->in.p1_p2 = m->in.p3_p4 = 0xffff;
	m->in.coins = 0x7f;
	pad_set(m, bits);
	if (bar) plus_bar_set(m, 0, bar);
	app_game_frame(a);
}

static void drain_sound(App *a)
{
	if (!a->snd) return;
	float tmp[4096];
	while (m92_sound_take(a->snd, tmp, 4096) > 0) {}
}

/* From the moment kept: `walk` frames towards them first, then each step at the first frame it works on, as the
 * judge sees it: begun, and (JGRACE frames on) the blow before it connected; the last, connected */
static int search_from(App *a, const Combo *c, int walk, uint8_t *base, int bar)
{
	M92 *m = a->m;
	m92_state_load(m, snap);
	put_x = snap_put_x; put_y = snap_put_y; still_for = 0;
	Judge jb, jj;
	jinit(&jb);
	int at;
	ntl = 0;
	for (int i = 0; i < 6 && ntl < MAX_TL; i++) { step_frame(a, 0, bar); jfeed(&jb, NULL, m, 0, &at); tl[ntl++] = 0; }
	const uint8_t fwd = keys_bits("F", facing_left(m));
	for (int i = 0; i < walk && ntl < MAX_TL; i++) { step_frame(a, fwd, bar); jfeed(&jb, NULL, m, fwd, &at); tl[ntl++] = fwd; }
	m92_state_save(m, base);
	demo_reached = 0;
	for (int s = 0; s < c->n; s++) {
		const CStep *st = &c->step[s];
		const int hold = st->hold ? st->hold : 2;
		const bool last = s == c->n - 1;
		bool found = false, hopeless = false;
		for (int d = 0; d <= 50 && !found && !hopeless; d++) {
			/* base: d frames of nothing after the last step; from it, the press and what follows */
			m92_state_load(m, base);
			jj = jb;
			const uint8_t press = keys_bits(st->keys, facing_left(m));
			int k = 0, after = -1;
			bool ok = false;
			uint8_t seq[128];
			for (; k < 120 && !ok; k++) {
				const uint8_t in = k < hold ? press : 0;
				seq[k] = in;
				step_frame(a, in, bar);
				const int r = jfeed(&jj, c, m, in, &at);
				if (r == J_DROPPED) break;
				if (last) ok = r == J_LANDED;
				else {
					if (after < 0 && jj.jstep > s) after = 0;
					else if (after >= 0) after++;
					ok = after >= JGRACE + 1;
				}
				char now[8];
				my_state(m, now);
				if (!ok && jj.jstep <= s && k >= hold + 8 && resting(now) && on_floor(m) && st->match[0] && strcmp(st->match, "EX")) break;   /* (it did not take) */
			}
			if (ok && ntl + k < MAX_TL) {
				found = true;
				memcpy(&tl[ntl], seq, (size_t)k);
				ntl += k;
				m92_state_save(m, base);
				jb = jj;
				demo_reached = s + 1;
			} else {
				/* one frame later (unless waiting has let the combo go: the dummy free again) */
				m92_state_load(m, base);
				step_frame(a, 0, bar);
				if (jfeed(&jb, c, m, 0, &at) == J_DROPPED) hopeless = true;
				if (ntl < MAX_TL) tl[ntl++] = 0;
				m92_state_save(m, base);
			}
		}
		if (!found) break;
	}
	return demo_reached;
}

static bool search(App *a, const Combo *c)
{
	M92 *m = a->m;
	uint8_t *base = (uint8_t *)malloc(snap_size);
	static uint8_t best_tl[MAX_TL];
	if (!base || !snap) { free(base); return false; }
	const int bar = combo_bar(c);
	searching = true;
	m->no_draw = true;
	/* from where they stand; failing that, a few steps nearer (an arm is shorter, or the one in front wider) */
	int best = -1, best_n = 0;
	for (int walk = 0; walk <= 36; walk += 6) {
		const int got = search_from(a, c, walk, base, bar);
		if (got > best) { best = got; best_n = ntl; memcpy(best_tl, tl, (size_t)ntl); }
		if (got == c->n) break;
	}
	ntl = best_n;
	memcpy(tl, best_tl, (size_t)ntl);
	demo_reached = best;
	/* and a moment after, to see it end */
	for (int i = 0; i < 60 && ntl < MAX_TL; i++) tl[ntl++] = 0;
	m->no_draw = false;
	searching = false;
	free(base);
	drain_sound(a);
	return demo_reached == c->n;
}

bool practice_demo_start(App *a)
{
	if (!active || !have_shown) return false;
	if (demo_for != cur.combo) {
		/* (the ones that stand still are the ones it is meant for: they are made to, for the search too) */
		search(a, &shown);
		demo_for = cur.combo;
	}
	practice_reset(a);
	demo_next = true;
	countdown = 3 * PV_COUNT_STEP;   /* (both back where they start, and still, while "3, 2, 1" shows: then it plays) */
	return demo_reached == shown.n;
}
bool practice_demo_running(void) { return demo_on || (countdown > 0 && demo_next); }
int practice_demo_found(void) { return demo_reached; }

/* ---- recording one's own ------------------------------------------------------------------------------- */
static Combo rec;
static int rec_quiet, rec_jump;
static uint8_t rec_press;       /* the last press not yet taken by a move: the stick and buttons then */
static int rec_press_age = -1;  /* frames since (-1: none) */
static bool rec_press_left;     /* the way the player faced then */
static int rec_last_age = 99;   /* frames since the last step */
static bool rec_soft;           /* the last step was the same move begun again: what comes next may be what it was */

bool practice_recording(void) { return rec_on; }

static void record_finish(App *a)
{
	rec_on = false;
	if (!rec.n) { app_message(a, "NOTHING WAS RECORDED"); return; }
	if (nmine >= MAX_MINE) { app_message(a, "TOO MANY COMBOS OF YOUR OWN: DELETE ONE FIRST"); return; }
	int k = 1;
	for (int i = 0; i < nmine; i++) if (mine[i].character == cur.character && mine[i].moves == (cur.moves ? 1 : 0)) k++;
	snprintf(rec.name, sizeof(rec.name), "My Combo %d", k);
	rec.character = cur.character; rec.moves = cur.moves ? 1 : 0; rec.mine = true;
	mine[nmine++] = rec;
	mine_save();
	practice_combo_select(a, practice_combo_count(a) - 1);
	demo_for = -2;
	app_message(a, "SAVED AS %s (%d STEPS)", rec.name, rec.n);
}

void practice_record_toggle(App *a)
{
	if (!active) return;
	if (rec_on) { record_finish(a); return; }
	practice_reset(a);
	demo_on = false;
	memset(&rec, 0, sizeof(rec));
	rec_press_age = -1;
	rec_last_age = 99;
	rec_quiet = rec_jump = 0;
	rec_on = true;
	app_message(a, "RECORDING: DO YOUR COMBO (IT STOPS WHEN YOU REST)");
}

/* A press is kept until a move takes it (the game holds a press made during a move for the next); a move that
 * takes over from the last within a few frames, with no press of its own, is what that press made (the special
 * attack shows the first hit for a frame; Plus's roll and EX Special Attack begin as the special attack). */
static void record_frame(App *a, uint8_t bits)
{
	M92 *m = a->m;
	char st[8];
	my_state(m, st);
	static char was[8];
	static uint16_t serial_was;
	const bool renamed = strcmp(st, was) != 0, entered = renamed || attack_serial(m) != serial_was;
	serial_was = attack_serial(m);
	snprintf(was, sizeof(was), "%s", st);
	const uint8_t pressed = (uint8_t)(bits & ~last_bits & (K_A | K_J | K_S));
	if (pressed) { rec_press = (uint8_t)(bits | pressed); rec_press_age = 0; rec_press_left = facing_left(m); }
	else if (rec_press_age >= 0 && ++rec_press_age > 40) rec_press_age = -1;
	if (rec_last_age < 99) rec_last_age++;
	const bool ex = plus_super(m) >= PLUS_SUPER_FRAMES - 1 && plus_super_player(m) == 0;
	if (ex && rec.n && strcmp(rec.step[rec.n - 1].match, "EX") && rec_last_age <= 8) {
		snprintf(rec.step[rec.n - 1].match, sizeof(rec.step[0].match), "EX");
		rec.step[rec.n - 1].hold = 40;
	}
	if (entered && !resting(st)) {
		if (rec_jump && rec.n < MAX_STEPS - 1) {
			/* (a move in the air begun before the jump was written down: the jump first) */
			CStep *sj = &rec.step[rec.n++];
			snprintf(sj->keys, sizeof(sj->keys), "J");
			sj->match[0] = 0;
			rec_jump = 0;
		}
		if (rec_press_age >= 0 && rec.n < MAX_STEPS) {
			/* a move begun by a press: a step (the press as made: the stick then, and the buttons) */
			CStep *sp = &rec.step[rec.n++];
			bits_keys(rec_press, rec_press_left, sp->keys);
			snprintf(sp->match, sizeof(sp->match), "%s", ex ? "EX" : st);
			sp->hold = ex ? 40 : 0;
			rec_soft = !renamed;   /* (the same move again: or one of its hits, as the next press waits for its end) */
			rec_press_age = -1;
			rec_last_age = 0;
			rec_jump = 0;
			rec_quiet = 0;
			return;
		}
		if (rec.n && renamed && (rec_last_age <= 6 || rec_soft) && rec.step[rec.n - 1].match[0] && strcmp(rec.step[rec.n - 1].match, "EX")) {
			snprintf(rec.step[rec.n - 1].match, sizeof(rec.step[0].match), "%s", st);
			rec_soft = false;
			return;
		}
	}
	/* a jump: jump pressed on the floor, and in the air a moment later with no move begun */
	if ((pressed & K_J) && !(bits & K_A) && on_floor(m)) rec_jump = 5;
	else if (rec_jump && --rec_jump == 0 && !on_floor(m) && rec.n < MAX_STEPS) {
		CStep *sp = &rec.step[rec.n++];
		snprintf(sp->keys, sizeof(sp->keys), "J");
		sp->match[0] = 0;
		rec_press_age = -1;
		rec_last_age = 99;
		rec_quiet = 0;
	}
	if (rec.n && resting(st) && on_floor(m) && ++rec_quiet > 75) record_finish(a);
}

bool practice_combo_delete(App *a)
{
	int pre, own;
	if (cur.combo < 0 || !list_index(cur.combo, &pre, &own) || own < 0) return false;
	memmove(&mine[own], &mine[own + 1], sizeof(mine[0]) * (size_t)(nmine - own - 1));
	nmine--;
	mine_save();
	practice_combo_select(a, cur.combo - 1);
	demo_for = -2;
	return true;
}

bool practice_combo_is_mine(void)
{
	int pre, own;
	return cur.combo >= 0 && list_index(cur.combo, &pre, &own) && own >= 0;
}

PracticeSetup *practice_current(void) { return &cur; }
static void landed_count_reset(void) { landed_count = 0; demo_for = -2; rec_on = false; nhist = 0; }

/* back at the moment kept: the trial from its start; no demo; a recording from its start */
static void trial_reset(void)
{
	demo_on = demo_next = false;
	countdown = 0;
	jreset(&J);
	flash_drop = 0;
	if (rec_on) { memset(&rec, 0, sizeof(rec)); rec_quiet = rec_jump = 0; rec_press_age = -1; rec_last_age = 99; }
}

/* ---- each frame --------------------------------------------------------------------------------------- */
static bool coin_was;
static uint8_t pressed_now;     /* the player's controls as they are held, before any is kept from the game */

void practice_input(App *a)
{
	if (!active || !holding) return;
	M92 *m = a->m;
	if (!searching) {
		/* Coin: Reset Training (practice has no use for credits) */
		const bool coin = !(m->in.coins & 0x04);
		m->in.coins |= 0x0f;
		if (coin && !coin_was) { coin_was = true; practice_reset(a); }
		coin_was = coin;
		if (countdown > 0) {
			pad_set(m, 0);   /* (nobody moves) */
			if (--countdown == 0 && demo_next) {
				/* from the very moment kept, as the demo was found from it */
				practice_reset(a);
				tl_pos = 0;
				demo_on = true;
			}
		}
		if (demo_on) {
			const uint8_t b = tl_pos < ntl ? tl[tl_pos] : 0;
			pad_set(m, b);
			if (++tl_pos >= ntl) demo_on = false;
			if (combo_bar(&shown)) plus_bar_set(m, 0, combo_bar(&shown));
		}
		/* one lane: up and down with no button do not walk; with one, or in a move, they are the move's */
		pressed_now = pad_bits(m);
		if (!(pressed_now & (K_A | K_J | K_S)) && player_resting(m)) pad_set(m, pressed_now & (uint8_t)~(K_U | K_D));
	}
}

void practice_before(App *a)
{
	if (!active || !holding) return;
	hold(a);
}

/* No clock in practice (it is held anyway; there is nothing to hurry for): the TIME label and its bar taken off
 * the screen. They are the only thing on that row of the top playfield (screen rows 225-232; CREDIT is on the row
 * under it), with the bamboo band of the playfield behind showing through where they were. The game writes them
 * again as it likes; they are cleared after every frame, before it is drawn. */
static void hide_timer(M92 *m)
{
	const uint16_t ctl = m->pf_master_control[0];
	if (ctl & 0x10) return;   /* (the layer is off) */
	const int wide = (ctl & 0x04) != 0, width = wide ? 1024 : 512, cols = wide ? 128 : 64, dx = wide ? -256 : 0;
	const int y = 228 + M92_VIS_Y0;
	int yscroll = -128 - (int)m->pf_control[0][0];
	yscroll = ((yscroll % 512) + 512) % 512;
	const int ty = ((y - yscroll) % 512 + 512) % 512;
	const unsigned row = (ctl & 0x40) ? (unsigned)(m->vram[(0xf400 / 2 + (unsigned)ty) * 2] | (m->vram[(0xf400 / 2 + (unsigned)ty) * 2 + 1] << 8)) : m->pf_control[0][2];
	const int xscroll = ((dx - (int)row) % width + width) % width;
	for (int sx = 4; sx < 320; sx += 4) {
		const int tx = ((sx + M92_VIS_X0 - xscroll) % width + width) % width;
		const unsigned w0 = (2u * (unsigned)((ty >> 3) * cols + (tx >> 3)) + m->pf_vram_base[0]) & 0x7fff;
		memset(&m->vram[w0 * 2], 0, 4);   /* (the tile and its attributes: nothing) */
	}
}

void practice_after(App *a)
{
	if (!active || !holding || searching) return;
	M92 *m = a->m;
	hide_timer(m);
	const uint8_t bits = pressed_now;
	history_add(bits);
	if (rec_on) record_frame(a, bits);
	judge(m, bits);
	last_bits = bits;
	if (advance && !flash_done) { advance = false; practice_combo_select(a, next_combo(a)); }
}

/* ---- over the game ------------------------------------------------------------------------------------- */
static const char *move_label(const char *match);

void practice_view(const App *a, PracticeView *v)
{
	static Combo names[PV_LIST];   /* (the names given out stay good until the next call) */
	memset(v, 0, sizeof(*v));
	v->active = active && holding && !settling;
	if (!v->active) return;
	v->show_inputs = cur.inputs != 0;
	v->nhist = nhist < PV_HISTORY ? nhist : PV_HISTORY;
	for (int i = 0; i < v->nhist; i++) { v->hist[i].bits = hist[i].bits; v->hist[i].frames = hist[i].frames; }
	const Combo *show = rec_on ? &rec : have_shown ? &shown : NULL;
	if (show) {
		v->have_combo = true;
		v->combo_name = rec_on ? "Recording" : show->name;
		v->nsteps = show->n < PV_STEPS ? show->n : PV_STEPS;
		for (int i = 0; i < v->nsteps; i++) {
			snprintf(v->step[i].keys, sizeof(v->step[i].keys), "%s", show->step[i].keys);
			v->step[i].label = !strcmp(show->step[i].match, "LOCK") && strchr(show->step[i].keys, 'A') ? "Hit" : move_label(show->step[i].match);
			v->step[i].hold = show->step[i].hold != 0;
		}
	}
	v->jstep = rec_on ? 0 : J.jstep;
	v->landed = landed_count;
	v->flash_combo = flash_done;
	v->flash_drop = (have_shown && !demo_on) ? flash_drop : 0;
	v->dropped_at = dropped_at;
	v->drop_why = dropped_why == JW_MISSED ? "MISSED" : dropped_why == JW_WRONG ? "WRONG BUTTON" : "TOO LATE";
	v->demo = practice_demo_running();
	v->countdown = countdown;
	v->recording = rec_on;
	const int n = practice_combo_count(a);
	v->list_n = n < PV_LIST ? n : PV_LIST;
	v->list_cur = cur.combo;
	for (int i = 0; i < v->list_n; i++) {
		if (!combo_get(i, &names[i])) names[i].name[0] = 0;
		v->list[i].name = names[i].name;
		v->list[i].done = done_has(names[i].name);
		v->list_done += v->list[i].done;
	}
	v->bar_full = cur.moves && cur.bar;
	v->next_index = advance ? next_combo(a) : -1;
}

static const char *move_label(const char *match)
{
	static const struct { const char *name, *label; } names[] = {
		{ "SUB1", "Hit 1" }, { "LEN1", "Hit 2" }, { "LEN2", "Hit 3" }, { FINISH, "Finisher" }, { "TOD1", "Finisher" },
		{ "TDO1", "Finisher" }, { "TODO", "Finisher" }, { "TDO2", "Finisher" }, { "TOD2", "Finisher" }, { "NAGE", "Throw" }, { "LOCK", "Grab" }, { "KNEE", "Hit" },
		{ "JAT1", "Jump Attack" }, { "JAT2", "Diving Attack" }, { "JAT3/JUDA/DEND", "Landing Special" }, { "JAT3", "Landing Special" },
		{ "JUDA", "Landing Special" }, { "DEND", "Landing Special" }, { "KAIH", "Special Attack" }, { "STRNG1", "Rush 1" },
		{ "STRNG2", "Rush 2" }, { "LAUNCH", "Launcher" }, { "AIR 1", "Air 1" }, { "AIR 2", "Air 2" }, { "AIR 3", "Air 3" },
		{ "LOW 1", "Ground 1" }, { "LOW 2", "Ground 2" }, { "LOW 3", "Ground 3" }, { "ROLL", "Roll" }, { "EX", "EX Special Attack" }, { "SUPER", "Super Combo" }, { "SUPER8", "Hyper Combo" },
		{ "", "Jump" },
	};
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) if (!strcmp(names[i].name, match)) return names[i].label;
	return match;
}


/* (tests: each combo of the list worked out from the moment kept, as the demo would) */
/* (tests: HOOK_PRACTICE_WINDOW=1 with HOOK_PRACTICE_VALIDATE) how many frames early or late each press of the demo
 * can come, it and every press after it moved together, and the combo still land; and whether it lands with each
 * press held 5 frames, as people press */
static bool replay_lands(App *a, const Combo *c, const uint8_t *in, int n, int bar)
{
	M92 *m = a->m;
	m92_state_load(m, snap);
	put_x = snap_put_x; put_y = snap_put_y; still_for = 0;
	Judge jj; jinit(&jj);
	int at;
	for (int i = 0; i < n; i++) {
		step_frame(a, in[i], bar);
		const int rr = jfeed(&jj, c, m, in[i], &at);
		if (rr == J_LANDED) return true;
	}
	return false;
}
static void windows(App *a, const Combo *c)
{
	static uint8_t base[MAX_TL], t2[MAX_TL];
	const int n = ntl;
	memcpy(base, tl, (size_t)n);
	const int bar = combo_bar(c);
	searching = true; a->m->no_draw = true;
	int rs[64], re[64], nr = 0;
	for (int i = 0; i < n && nr < 64; ) {
		if (!base[i]) { i++; continue; }
		int j = i; while (j < n && base[j] == base[i]) j++;
		rs[nr] = i; re[nr] = j; nr++; i = j;
	}
	printf("   replay %s;", replay_lands(a, c, base, n, bar) ? "lands" : "FAILS");
	for (int i = 0; i < n; i++) t2[i] = base[i];
	for (int r = 0; r < nr; r++) for (int k = re[r]; k < re[r] + 3 && k < n && (r + 1 >= nr || k < rs[r + 1] - 1); k++) t2[k] = base[rs[r]];
	printf(" held 5: %s\n", replay_lands(a, c, t2, n, bar) ? "lands" : "FAILS");
	for (int r = 0; r < nr; r++) {
		int lo = 0, hi = 0;
		for (int dir = -1; dir <= 1; dir += 2)
			for (int d = 1; d <= 20; d++) {
				memset(t2, 0, (size_t)n);
				for (int q = 0; q < r; q++) for (int k = rs[q]; k < re[q]; k++) t2[k] = base[k];
				bool okp = true;
				for (int q = r; q < nr && okp; q++) for (int k = rs[q]; k < re[q]; k++) { const int kk = k + dir * d; if (kk < 0 || kk >= n) { okp = false; break; } t2[kk] = base[k]; }
				if (!okp || !replay_lands(a, c, t2, n, bar)) break;
				if (dir < 0) lo = d; else hi = d;
			}
		printf("   press %d (%02x at %d): %d early .. %d late\n", r, base[rs[r]], rs[r], lo, hi);
	}
	a->m->no_draw = false; searching = false;
}

void practice_validate(App *a)
{
	const int n = practice_combo_count(a);
	for (int i = 0; i < n; i++) {
		Combo c;
		if (!combo_get(i, &c)) continue;
		const bool ok = search(a, &c);
		printf("combo %2d %-22s %s  %d of %d steps, %d frames\n", i, c.name, ok ? "ok  " : "FAIL", demo_reached, c.n, ntl);
		if (ok && getenv("HOOK_PRACTICE_WINDOW")) windows(a, &c);
	}
}
