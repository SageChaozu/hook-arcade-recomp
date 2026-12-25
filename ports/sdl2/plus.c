/*
 * plus.c - "Plus": the game's rules changed (see plus.h, and game.c for what
 * the game keeps where).
 *
 * What is done where:
 * - The enemies' health: the table the game takes it from (2040:81E4, four
 *   words to a kind) is scaled in the private copy of the program ROM.
 * - What hits take, either way: seen between frames as health that went
 *   down, and more (or less) is taken then. This never takes the last of
 *   it: the game itself decides who falls, on its own next hit.
 * - The enemies' haste: the count they wait on before they decide what to do
 *   next (their +0x47) is run down faster.
 * - Turbo: more frames of the game are run to each frame of the display.
 * - The new moves. The game's fighters are driven by scripts in the program
 *   ROM (segment 3040 for the players): lists of pictures and commands, and
 *   tables that say which script follows which. A player's combo is such a
 *   table (far pointers at 2040:7D04, one for each of the five): for each
 *   step, the script that comes next if the button is pressed again in
 *   time. Longer combos: copies of the middle steps' scripts, numbered as
 *   two more steps, are written into the free space at the end of segment
 *   3040, and a new table sends the combo through them before its ending.
 *   The moves (their pictures, boxes and scripts are made by plus_art.c;
 *   how they are reached is in plus_frame), in the manner of Streets of
 *   Rage 2, the game's combo left as it is: forward held at the combo's
 *   last hit turns its ending into three hits of ours, the last a launcher
 *   that throws who it hits across the screen (the enemy is put into the
 *   script the game has for one that a player has thrown); special is the
 *   special attack, forward and special the roll a player comes back
 *   into the game with, each for the health the special attack costs;
 *   special held with a full super bar is the EX special attack. A script
 *   is started as the game starts one: its offset into the object's +0x30,
 *   and the picture timer and loop count cleared.
 * - The boss rush: of each stage only its last scene is played, the one its
 *   boss waits at the end of (while the map is shown, the number of the
 *   scene to come is changed to it); the pirates on the way there have a
 *   quarter of their health, the bosses half as much again.
 * - (Switched off for now, RALLY_ON.) The team move, the rally: two, three or four players who stand close
 *   and press attack and jump together within a fifth of a second of each
 *   other all go into their special attacks at once, are given some health back, and for four
 *   seconds every hit of the players takes half as much again for each
 *   player beyond the first who joined.
 *
 * What Plus must remember from one frame to the next is kept in the board's
 * `mod` bytes, which are saved and restored with the rest of the machine
 * (save states, rewinding, and the rollbacks of an online game).
 */
#include "plus.h"
#include "native/ng_wide.h"
#include "game.h"
#include "plus_art.h"
#include "plus_random.h"
#include <ctype.h>
#include <time.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

static uint8_t program[0x100000];   /* the private copy */
void (*plus_install_hook)(uint8_t *program, const uint8_t *rom);

/* ---- the options --------------------------------------------------------------------------------- */
static const int choices[PLUS_ALL_OPTIONS] = { 4, 4, 3, 3, 4, 2, 2, /* the randomizer's: */ 2, 4, 2, 2, 2, 2, 1 };
static const int health_pct[4] = { 100, 150, 200, 300 };
static const int damage_pct[3] = { 100, 150, 200 };
static const int power_pct[4] = { 100, 125, 150, 75 };

static int rnd_bit(int option)
{
	switch (option) {
	case PLUS_RND_ENEMIES: return RND_ENEMIES;
	case PLUS_RND_BOSS: return RND_BOSS;
	case PLUS_RND_STRENGTH: return RND_STRENGTH;
	case PLUS_RND_ITEMS: return RND_ITEMS;
	case PLUS_RND_NEW: return RND_NEW_SEED;
	default: return 0;
	}
}

static int opt_get(const PlusRules *r, int option)
{
	switch (option) {
	case PLUS_TURBO: return r->turbo;
	case PLUS_ENEMY_HEALTH: return r->enemy_health;
	case PLUS_ENEMY_DAMAGE: return r->enemy_damage;
	case PLUS_ENEMY_HASTE: return r->enemy_haste;
	case PLUS_PLAYER_POWER: return r->player_power;
	case PLUS_MOVES: return r->moves;
	case PLUS_BOSS_RUSH: return r->boss_rush;
	case PLUS_RND_TYPES: return (r->random & RND_TYPES) >> RND_TYPES_SHIFT;
	case PLUS_RND_SEED: return 0;
	default: return (r->random & rnd_bit(option)) != 0;
	}
}

static void opt_set(PlusRules *r, int option, int v)
{
	switch (option) {
	case PLUS_TURBO: r->turbo = (uint8_t)v; break;
	case PLUS_ENEMY_HEALTH: r->enemy_health = (uint8_t)v; break;
	case PLUS_ENEMY_DAMAGE: r->enemy_damage = (uint8_t)v; break;
	case PLUS_ENEMY_HASTE: r->enemy_haste = (uint8_t)v; break;
	case PLUS_PLAYER_POWER: r->player_power = (uint8_t)v; break;
	case PLUS_MOVES: r->moves = (uint8_t)v; break;
	case PLUS_BOSS_RUSH: r->boss_rush = (uint8_t)v; break;
	case PLUS_RND_TYPES: r->random = (uint8_t)((r->random & ~RND_TYPES) | ((v << RND_TYPES_SHIFT) & RND_TYPES)); break;
	case PLUS_RND_SEED: break;
	default: r->random = (uint8_t)(v ? r->random | rnd_bit(option) : r->random & ~rnd_bit(option)); break;
	}
}

void plus_defaults(PlusRules *r)
{
	memset(r, 0, sizeof(*r));
	r->on = 1;
	r->turbo = 1;
	r->enemy_health = 1;
	r->enemy_haste = 1;
	r->moves = 1;
	r->team = 0;
	/* the randomizer: off until asked for, but ready to mix everything up with a new seed each game */
	r->random = RND_NEW_SEED;
	plus_new_seed(r);
}

void plus_clamp(PlusRules *r)
{
	r->on = r->on ? 1 : 0;
	for (int o = 0; o < PLUS_RND_FIRST; o++)
		if (opt_get(r, o) >= choices[o]) opt_set(r, o, 0);
	r->team = 0;   /* (the team move, the rally, is switched off for now: see plus_frame) */
	if (r->wide > NG_WIDE_MOST) r->wide = NG_WIDE_MOST;
	if (!r->wide) r->wide_full = 0;
	r->prompt = r->on && r->moves && r->prompt ? 1 : 0;
	r->super = r->on && r->moves && r->super ? 1 : 0;
	r->random &= (uint8_t)~RND_UNUSED;   /* (settings saved when the scenery colours were an option) */
	r->seed[4] &= 7;
}

void plus_today(PlusRules *r)
{
	r->wide_full = r->wide ? 1 : 0;
	r->prompt = r->super = r->on && r->moves ? 1 : 0;
}

const char *plus_option_name(int option)
{
	static const char *names[PLUS_ALL_OPTIONS] = { "Game Speed", "Enemy Health", "Enemy Damage", "Enemy Haste", "Player Power", "New Moves", "Stages",
		"Mix Up the Enemies", "Kinds in a Group", "Mix Up Boss Helpers", "Mix Up Enemy Strength", "Mix Up Pick-Ups",
		"New Seed Each Game", "Seed" };
	return names[option];
}

const char *plus_option_value(const PlusRules *r, int option)
{
	static const char *turbo[4] = { "Normal", "Turbo 1 (+12%)", "Turbo 2 (+25%)", "Turbo 3 (+50%)" };
	static const char *pct[4] = { "100%", "150%", "200%", "300%" };
	static const char *haste[3] = { "Normal", "Quick", "Relentless" };
	static const char *power[4] = { "100%", "125%", "150%", "75%" };
	static const char *kinds[4] = { "1 to 3, at Random", "1", "Up to 2", "Up to 3" };
	static char seed[10];
	const int v = opt_get(r, option);
	switch (option) {
	case PLUS_TURBO: return turbo[v];
	case PLUS_ENEMY_HEALTH: return pct[v];
	case PLUS_ENEMY_DAMAGE: return pct[v];
	case PLUS_ENEMY_HASTE: return haste[v];
	case PLUS_PLAYER_POWER: return power[v];
	case PLUS_BOSS_RUSH: return v ? "Boss Rush" : "The Game's";
	case PLUS_RND_TYPES: return kinds[v & 3];
	case PLUS_RND_SEED: plus_seed_text(plus_seed(r), seed); return seed;
	default: return v ? "On" : "Off";
	}
}

const char *plus_option_help(int option)
{
	static const char *help[PLUS_ALL_OPTIONS] = {
		"The whole game runs faster: everyone moves, hits and reacts sooner.",
		"How much the pirates and the bosses can take.",
		"How much each of their hits takes from you.",
		"How long they stand about before they make their next move.",
		"How much each of your hits takes from them.",
		"Hold forward at the combo's end: three more hits and a launcher. Special: the Special Attack; forward + Special: the roll; hold Special with a full bar: the EX Special Attack.",
		"The game's own stages, or the bosses one after another.",
		"Each group of pirates that comes is made of other kinds: where, when and how many are the game's own.",
		"How many different kinds of pirate make up one group.",
		"The pirates who join in a boss fight are other kinds.",
		"Each pirate is any of its kind's three strengths, not the one the game put there.",
		"The food and the treasure lying about are other things.",
		"On: every game is a new adventure, with its seed shown as it starts. Off: the seed below is kept, to play an adventure again.",
		"The same seed makes the same adventure. Enter: type a friend's seed. Left/Right: a new one.",
	};
	return help[option];
}

void plus_option_step(PlusRules *r, int option, int dir)
{
	if (option == PLUS_RND_SEED) { plus_new_seed(r); return; }
	const int v = opt_get(r, option);
	opt_set(r, option, (v + (dir < 0 ? choices[option] - 1 : 1)) % choices[option]);
}

void plus_summary(const PlusRules *r, char *out, size_t n)
{
	if (!r->on) {
		if (!r->wide && !r->no_slowdown) snprintf(out, n, "Arcade: the game as it was");
		else snprintf(out, n, "Arcade%s%s", r->wide ? ", widescreen (enemies come from further out)" : "", r->no_slowdown ? ", no slowdown" : "");
		return;
	}
	size_t k = (size_t)snprintf(out, n, "Plus%s%s", r->wide ? ", widescreen" : "", r->no_slowdown ? ", no slowdown" : "");
	for (int o = 0; o < PLUS_OPTIONS && k < n; o++) {
		if (!opt_get(r, o)) continue;
		if (o == PLUS_MOVES) k += (size_t)snprintf(out + k, n - k, ", new moves");
		else if (o == PLUS_BOSS_RUSH) k += (size_t)snprintf(out + k, n - k, ", boss rush");
		else if (o == PLUS_TURBO) k += (size_t)snprintf(out + k, n - k, ", turbo %d", r->turbo);
		else k += (size_t)snprintf(out + k, n - k, ", %s %s", plus_option_name(o), plus_option_value(r, o));
	}
	if ((r->random & RND_ANY) && k < n) {
		char seed[10];
		plus_seed_text(plus_seed(r), seed);
		snprintf(out + k, n - k, ", randomizer (seed %s)", seed);
	}
}

void plus_random_summary(const PlusRules *r, char *out, size_t n)
{
	char seed[10];
	plus_seed_text(plus_seed(r), seed);
	if (!(r->random & RND_ANY)) snprintf(out, n, "Off");
	else if (r->random & RND_NEW_SEED) snprintf(out, n, "On, a new seed each game");
	else snprintf(out, n, "On, seed %s", seed);
}

/* ---- the seed -------------------------------------------------------------------------------------- */
/* 35 bits as seven letters and digits from 32 that cannot be taken for one another (no I, L, O or U): any seven are a seed */
static const char seed_letters[33] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

uint64_t plus_seed(const PlusRules *r)
{
	uint64_t s = 0;
	for (int i = 4; i >= 0; i--) s = (s << 8) | r->seed[i];
	return s & 0x7ffffffffull;
}

void plus_set_seed(PlusRules *r, uint64_t seed)
{
	seed &= 0x7ffffffffull;
	for (int i = 0; i < 5; i++) r->seed[i] = (uint8_t)(seed >> (8 * i));
}

void plus_new_seed(PlusRules *r)
{
	/* (only the menus and the start of a game ask: what the time is then is as good as any) */
	static uint32_t x;
	x += (uint32_t)time(NULL) * 2654435761u + (uint32_t)clock() * 40503u + 0x9e3779b9u;
	uint32_t z = x;
	z = (z ^ (z >> 16)) * 0x7feb352du;
	z = (z ^ (z >> 15)) * 0x846ca68bu;
	plus_set_seed(r, ((uint64_t)(z ^ (z >> 16)) << 3) ^ (x & 7));
}

void plus_seed_text(uint64_t seed, char out[10])
{
	char d[7];
	for (int i = 6; i >= 0; i--) { d[i] = seed_letters[seed & 31]; seed >>= 5; }
	snprintf(out, 10, "%.4s-%.3s", d, d + 4);
}

bool plus_seed_parse(const char *text, uint64_t *seed)
{
	uint64_t v = 0;
	int n = 0;
	for (const char *p = text; *p; p++) {
		char c = (char)toupper((unsigned char)*p);
		if (c == '-' || c == ' ') continue;
		if (c == 'O') c = '0';
		if (c == 'I' || c == 'L') c = '1';
		if (c == 'U') c = 'V';
		const char *q = strchr(seed_letters, c);
		if (!q || !c) return false;
		v = v * 32 + (uint64_t)(q - seed_letters);
		n++;
	}
	if (n != 7) return false;
	*seed = v;
	return true;
}

void plus_begin_game(PlusRules *r)
{
	if (r->on && (r->random & RND_ANY) && (r->random & RND_NEW_SEED)) plus_new_seed(r);
}

/* ---- the program the rules make ------------------------------------------------------------------ */
static uint16_t rd16(const uint8_t *p, uint32_t a) { return (uint16_t)(p[a] | (p[a + 1] << 8)); }
static void wr16(uint8_t *p, uint32_t a, uint16_t v) { p[a] = (uint8_t)v; p[a + 1] = (uint8_t)(v >> 8); }
static uint32_t far_at(const uint8_t *p, uint32_t a) { return ((uint32_t)rd16(p, a + 2) << 4) + rd16(p, a); }

#define ENEMY_KINDS 37
#define FIRST_ODD 18              /* from this kind to the bosses: figures that are part of a scene, that no blow throws */
#define FIRST_BOSS 27
#define HEALTH_LISTS (0x20400u + 0x81e4u)

static void scale_enemy_health(uint8_t *p, const uint8_t *rom, int pct)
{
	/* kinds share lists: each list once */
	uint32_t done[ENEMY_KINDS];
	int ndone = 0;
	for (int k = 0; k < ENEMY_KINDS; k++) {
		uint32_t list = far_at(rom, HEALTH_LISTS + 4u * (unsigned)k);
		bool seen = false;
		for (int i = 0; i < ndone; i++) if (done[i] == list) seen = true;
		if (seen || list + 8 > 0xc0000) continue;
		done[ndone++] = list;
		for (int i = 0; i < 4; i++) {
			int v = (int16_t)rd16(rom, list + 2u * (unsigned)i);
			if (v <= 0 || v > 2000) continue;   /* (not a health: some kinds have none) */
			v = v * pct / 100;
			wr16(p, list + 2u * (unsigned)i, (uint16_t)(v > 32000 ? 32000 : v));
		}
	}
}

/* ---- the scripts ----------------------------------------------------------------------------------- */
#define PLAYER_SEG 0x30400u
#define COMBO_TABLES (0x20400u + 0x7d04u)
#define REQUEST_LISTS (0x20400u + 0x7d2cu)     /* far pointers: a list of scripts for each character; its fourth is standing */
#define FREE_FROM 0xedc0u                      /* segment 3040's free space (0xFF to its end) */
#define FREE_TO 0xfff0u
static const int combo_last[5] = { 2, 3, 2, 2, 2 };   /* the step whose list holds the combo's endings */

/* the length of a script's command or picture at `a` (linear); 0: not one */
static unsigned script_item(const uint8_t *p, uint32_t a)
{
	static const uint8_t len[21] = { 2, 7, 5, 5, 5, 5, 4, 5, 4, 5, 8, 7, 3, 7, 3, 2, 7, 5, 4, 5, 7 };   /* EB .. FF */
	uint8_t op = p[a];
	if (op >= 0xeb) return len[op - 0xeb];
	if (op >= 5) return 0;
	unsigned n = p[a + 0xc], q = 0xe;
	if (!n) return q + 1;
	for (unsigned i = 0; i < n; i++) q += 1 + 2u * p[a + q];
	for (unsigned i = 0; i < n; i++) q += 1 + p[a + q];
	return q > 400 ? 0 : q;
}

/* a script copied to `to` (offsets in the players' segment), up to and with its
 * closing jump; its combo step number set to `step`. Returns the bytes used, 0 if it would not do */
static unsigned copy_script(uint8_t *p, unsigned from, unsigned to, unsigned room, uint8_t step)
{
	unsigned n = 0;
	bool stepped = false;
	for (;;) {
		const uint32_t a = PLAYER_SEG + from + n;
		unsigned k = script_item(p, a);
		if (!k || n + k > room) return 0;
		memcpy(&p[PLAYER_SEG + to + n], &p[a], k);
		uint8_t *c = &p[PLAYER_SEG + to + n];
		if (c[0] == 0xfd && c[1] == 0x56 && c[2] == 0) { c[3] = step; stepped = true; }
		/* loops and branches back into the script: into the copy */
		if (c[0] == 0xff && rd16(c, 1) != 0xffff) {
			unsigned t = rd16(c, 3);
			if (t >= from && t < from + n + k) wr16(c, 3, (uint16_t)(t - from + to));
		}
		if (c[0] == 0xf6 || c[0] == 0xf5) {
			unsigned t = rd16(c, 4);
			if (t >= from && t < from + n + k) wr16(c, 4, (uint16_t)(t - from + to));
		}
		n += k;
		if (c[0] == 0xff && rd16(c, 1) == 0xffff) break;
		if (n > 0x300) return 0;
	}
	return stepped ? n : 0;
}

/* longer combos: two more steps before the ending, for each of the five */
static unsigned extend_combos(uint8_t *p, const uint8_t *rom)
{
	unsigned at = FREE_FROM;
	for (int ch = 0; ch < 5; ch++) {
		const int last = combo_last[ch];
		const uint32_t table = far_at(rom, COMBO_TABLES + 4u * (unsigned)ch);
		if (table < PLAYER_SEG || table >= PLAYER_SEG + 0x10000 || last < 2) continue;
		/* the two steps before the ending, and the scripts they lead to */
		unsigned src[2];
		bool ok = true;
		for (int i = 0; i < 2; i++) {
			const unsigned list = rd16(rom, table + 2u * (unsigned)(last - 2 + i));
			if (rom[PLAYER_SEG + list] == 0xff) ok = false;
			src[i] = rd16(rom, PLAYER_SEG + list + 1);
		}
		if (!ok) continue;
		const unsigned start = at;
		unsigned copy[2];
		for (int i = 0; i < 2 && ok; i++) {
			copy[i] = at;
			unsigned n = copy_script(p, src[i], at, FREE_TO - at, (uint8_t)(last + 1 + i));
			if (!n) ok = false;
			at += n;
		}
		/* the two new steps' lists (the next script, at any pace of the button), and the new table */
		if (ok && at + 8 + 2u * (unsigned)(last + 3) < FREE_TO) {
			unsigned lists[2];
			for (int i = 0; i < 2; i++) {
				lists[i] = at;
				p[PLAYER_SEG + at] = 60;
				wr16(p, PLAYER_SEG + at + 1, (uint16_t)copy[i]);
				p[PLAYER_SEG + at + 3] = 0xff;
				at += 4;
			}
			const unsigned tab = at;
			for (int s = 0; s < last; s++) { wr16(p, PLAYER_SEG + at, rd16(rom, table + 2u * (unsigned)s)); at += 2; }
			wr16(p, PLAYER_SEG + at, (uint16_t)lists[0]); at += 2;
			wr16(p, PLAYER_SEG + at, (uint16_t)lists[1]); at += 2;
			wr16(p, PLAYER_SEG + at, rd16(rom, table + 2u * (unsigned)last)); at += 2;
			wr16(p, COMBO_TABLES + 4u * (unsigned)ch, (uint16_t)tab);
			wr16(p, COMBO_TABLES + 4u * (unsigned)ch + 2, 0x3040);
		} else {
			memset(&p[PLAYER_SEG + start], 0xff, at - start);   /* (not this one: as it was) */
			at = start;
		}
	}
	return at;
}

/* the game's combo, step by step (the script a press of attack at an easy pace leads to), for a weak hit
 * taken up after a strong one */
static uint16_t combo_step[5][3];
static void find_combo_steps(const uint8_t *p)
{
	memset(combo_step, 0, sizeof(combo_step));
	for (int ch = 0; ch < 5; ch++) {
		const uint32_t table = far_at(p, COMBO_TABLES + 4u * (unsigned)ch);
		if (table < PLAYER_SEG || table >= PLAYER_SEG + 0x10000) continue;
		for (int step = 0; step < 3; step++) {
			uint32_t e = PLAYER_SEG + rd16(p, table + 2u * (unsigned)step);
			for (int k = 0; k < 8 && p[e] != 0xff; k++, e += 3) combo_step[ch][step] = rd16(p, e + 1);   /* (the last of the list: the slowest pace) */
		}
	}
}

/* Thrown: each kind of enemy that can be picked up has a script for being thrown (it flies, knocks over
 * who it meets, lands). They are found by what they all begin with: two calls that take the throw from
 * the one who threw (whose object the thrown one's +0x6a names). */
static uint16_t thrown_seg[16], thrown_off[16], thrown_flight[16], thrown_table[16];
static int n_thrown;
static void find_thrown(const uint8_t *rom)
{
	/* call 0040:D886, call 0040:D81B (World's places) */
	const uint16_t r1 = game_routine(rom, 0xd886), r2 = game_routine(rom, 0xd81b), r3 = game_routine(rom, 0xd8a8);
	const uint8_t calls[10] = { 0xfc, (uint8_t)r1, (uint8_t)(r1 >> 8), 0x40, 0x00, 0xfc, (uint8_t)r2, (uint8_t)(r2 >> 8), 0x40, 0x00 };
	n_thrown = 0;
	for (uint32_t a = 0x40400; a + 10 < 0xc0000 && n_thrown < 16; a++) {
		if (memcmp(&rom[a], calls, 10)) continue;
		const uint32_t start = rom[a - 5] == 0xfe && rom[a - 4] == 0x44 && rom[a - 3] == 0 ? a - 5 : a;   /* (with the setting of its table for the air before them) */
		const uint32_t base = (start - 0x400) & 0xf0000;
		thrown_seg[n_thrown] = (uint16_t)((base >> 4) | 0x40);
		/* (the script waits in the thrower's hands, then calls for its speeds and flies: where the flight begins,
		 * and the table of what can happen in the air that the script sets at its start) */
		const uint8_t let_go[5] = { 0xfc, (uint8_t)r3, (uint8_t)(r3 >> 8), 0x40, 0x00 };   /* call 0040:D8A8 */
		thrown_flight[n_thrown] = 0;
		for (uint32_t b = a + 10; b < a + 0x60; b++)
			if (!memcmp(&rom[b], let_go, 5)) { thrown_flight[n_thrown] = (uint16_t)(b + 5 - 0x400 - base); break; }
		thrown_table[n_thrown] = start != a ? rd16(rom, a - 2) : 0;
		thrown_off[n_thrown++] = (uint16_t)(start - 0x400 - base);
	}
}

/* two scripts of each of the five that the moves are built round (offsets in segment 3040; 0: none) */
static uint16_t heavy_script[5], flurry_script[5];

static void find_special_scripts(const uint8_t *rom)
{
	for (int ch = 0; ch < 5; ch++) {
		heavy_script[ch] = flurry_script[ch] = 0;
		/* the flurry: the first ending in the combo's last list (the one for the fastest presses) */
		const uint32_t table = far_at(rom, COMBO_TABLES + 4u * (unsigned)ch);
		if (table >= PLAYER_SEG && table < PLAYER_SEG + 0x10000) {
			const unsigned list = rd16(rom, table + 2u * (unsigned)combo_last[ch]);
			if (rom[PLAYER_SEG + list] != 0xff && rom[PLAYER_SEG + list] < 60) flurry_script[ch] = rd16(rom, PLAYER_SEG + list + 1);
		}
		/* the heavy strike: in the standing script's table of what follows, the attack's fourth choice */
		const uint32_t req = far_at(rom, REQUEST_LISTS + 4u * (unsigned)ch);
		if (req < PLAYER_SEG || req >= PLAYER_SEG + 0x10000) continue;
		const unsigned stand = rd16(rom, req + 6);
		unsigned tt = 0;
		for (unsigned a = stand, n = 0; n < 6; n++) {
			unsigned k = script_item(rom, PLAYER_SEG + a);
			if (!k) break;
			if (rom[PLAYER_SEG + a] == 0xfe && rd16(rom, PLAYER_SEG + a + 1) == 0x44) { tt = rd16(rom, PLAYER_SEG + a + 3); break; }
			a += k;
		}
		if (!tt) continue;
		for (uint32_t e = PLAYER_SEG + tt + 2; rd16(rom, e) != 0xffff && e < PLAYER_SEG + 0xfff0; e += rd16(rom, e + 4)) {
			if (rd16(rom, e + 4) < 6) break;
			if (rd16(rom, e) == game_routine(rom, 0xc7b8) && rd16(rom, e + 2) == 0x0040 && rd16(rom, e + 4) >= 14) { heavy_script[ch] = rd16(rom, e + 12); break; }
		}
	}
}

/* the boss rush: on the program as it stands (the enemies' health may have been scaled already) */
static void rush_health(uint8_t *p, const uint8_t *rom)
{
	uint32_t done[ENEMY_KINDS];
	int ndone = 0;
	for (int k = ENEMY_KINDS - 1; k >= 0; k--) {   /* (a list shared by a boss and others counts as the boss's) */
		uint32_t list = far_at(rom, HEALTH_LISTS + 4u * (unsigned)k);
		bool seen = false;
		for (int i = 0; i < ndone; i++) if (done[i] == list) seen = true;
		if (seen || list + 8 > 0xc0000) continue;
		done[ndone++] = list;
		for (int i = 0; i < 4; i++) {
			int v = (int16_t)rd16(p, list + 2u * (unsigned)i);
			if ((int16_t)rd16(rom, list + 2u * (unsigned)i) <= 0 || v <= 0 || v > 32000) continue;
			v = k >= FIRST_BOSS ? v * 3 / 2 : (v + 3) / 4;
			wr16(p, list + 2u * (unsigned)i, (uint16_t)(v > 32000 ? 32000 : v));
		}
	}
}

/* widescreen, in the private program: the arrivals, and with today's rule the limits at the edges */
static void install_wide(const PlusRules *r)
{
	const int moved = ng_wide_arrivals(program, r->wide, r->wide_full);
	if (moved < 0) fprintf(stderr, "widescreen: the arrivals were not found in this program\n");
	const int limits = r->wide_full ? ng_wide_limits(program, r->wide) : 0;
	if (limits < 0) fprintf(stderr, "widescreen: the limits were not found in this program\n");
	if (getenv("HOOK_PLUS_DEBUG")) fprintf(stderr, "widescreen: %d arrivals and %d limits moved %d dots out\n", moved, limits, r->wide);
}

/* The game writes the player's name under the panel for a moment each time that player comes in: at the start, after a
 * life is lost, and at every new scene. (So does the arcade board. It was taken for a fault, and with a panel for each
 * of four it is in the way.) In the private program the five names are blanks, so the game does the same work in the same
 * time and nothing shows. Found by the names themselves: they are used for nothing else. */
static void hide_names(void)
{
	static const char names[] = "PETERPAN\xffRUFIO   \xff" "ACE     \xffPOCKETS \xffTHUDBUTT\xff";
	for (uint32_t a = 0x20000; a + sizeof(names) < 0x30000; a++)
		if (!memcmp(&program[a], names, sizeof(names) - 1)) {
			for (unsigned k = 0; k < sizeof(names) - 1; k++) if (program[a + k] != 0xff) program[a + k] = ' ';
			return;
		}
}

void plus_install(M92 *m, const uint8_t *rom, const PlusRules *r)
{
	memset(m->mod, 0, sizeof(m->mod));
	m92_set_main_speed(m, r->no_slowdown ? PLUS_NO_SLOWDOWN_SPEED : 1);
	{   /* widescreen: the actors that come in at the edges, on their first run */
		const uint32_t entry = game_actor_code(rom);
		ng_wide_hook(m, ((entry >> 16) << 4) + (entry & 0xffff), r->wide, r->wide_full);
	}
	if (!r->on) {
		plus_art_reset();
		m92_set_sound_clock(m, 1, 1);
		memcpy(program, rom, sizeof(program));
		hide_names();
		if (r->wide) install_wide(r);
		m92_set_program(m, program);
		return;
	}
	{
		/* Turbo is more of the game's frames to a second. The sound board is not to go faster with it (its music
		 * would be quicker and higher): its clock is slowed against the main board's by as much as the game is
		 * quickened, so against the listener's it runs as it always did. */
		static const uint8_t slow[4][2] = { { 1, 1 }, { 8, 9 }, { 4, 5 }, { 2, 3 } };
		m92_set_sound_clock(m, slow[r->turbo & 3][0], slow[r->turbo & 3][1]);
	}
	memcpy(program, rom, sizeof(program));
	if (r->enemy_health) scale_enemy_health(program, rom, health_pct[r->enemy_health & 3]);
	if (r->boss_rush) rush_health(program, rom);
	plus_art_reset();
	if (r->moves) {
		const unsigned used = FREE_FROM;   /* (the game's combo is left as it is) */
		(void)extend_combos;
		find_special_scripts(rom);
		plus_art_build(m, program, rom, used, FREE_TO, heavy_script, flurry_script, r->super);
		(void)find_combo_steps;
		find_thrown(rom);
		/* One the game has thrown cannot be hit while it flies: the pictures of its flight say they have no
		 * hurt box, and the game does not look further. Here they say what a picture of one reeling from a
		 * hit says (0xfe: to be hit by a blow that has not landed yet), so that who is in the air can be
		 * fought there: the hits are the game's own, with its spark and its sound. */
		for (int i = 0; i < n_thrown; i++) {
			if (!thrown_flight[i]) continue;
			uint32_t a = (((uint32_t)thrown_seg[i]) << 4) + thrown_flight[i];
			for (int k = 0; k < 6 && program[a] < 0x60; k++) {   /* its pictures, up to what follows them */
				unsigned n = program[a + 0xc], q = 0xe;
				if (!n) q++;
				else {
					for (unsigned j = 0; j < n; j++) q += 1 + 2u * program[a + q];
					for (unsigned j = 0; j < n; j++) q += 1 + program[a + q];
				}
				if (q > 200) break;
				if (program[a + 9] == 0xff && (program[a + 7] & 0x20)) program[a + 9] = 0xfe;
				a += q;
			}
		}
		if (getenv("HOOK_PLUS_DEBUG"))
			for (int ch = 0; ch < 5; ch++)
				fprintf(stderr, "plus: character %d: heavy %04x, flurry %04x, combo table %04x:%04x\n", ch, heavy_script[ch], flurry_script[ch],
					rd16(program, COMBO_TABLES + 4u * (unsigned)ch + 2), rd16(program, COMBO_TABLES + 4u * (unsigned)ch));
	}
	if (r->random & RND_ANY) plus_random_install(program, rom, r);
	if (r->wide) install_wide(r);
	hide_names();
	if (plus_install_hook) plus_install_hook(program, rom);   /* (practice: the scene's arrivals) */
	m92_set_program(m, program);
	if (r->moves) m92_set_program_extra(m, program + ((uint32_t)PLUS_ART_SEG << 4));   /* (the new scripts: see plus_art.h) */
}

/* ---- between frames ------------------------------------------------------------------------------ */
/* the board's mod bytes: [0] 1 once the healths below are those of the frame
 * before; [4..7] the players'; [0x100..0x1FF] the enemies', a word to each object */
#define MOD_READY 0
#define MOD_PLAYER 4
#define MOD_THIRD 8             /* [8..11] each player's attack button the frame before */
#define MOD_WAIT 12             /* [12..15] frames until each may use the heavy strike again */
#define MOD_PRESS 16            /* [16..19] frames left in which each one's press can still join a rally */
#define MOD_RALLY 20            /* frames of rally left */
#define MOD_RALLY_N 21          /* how many players began it */
#define MOD_FLOOR 22            /* [22..23] how high the floor was the frame before */
#define MOD_BUF 24              /* [24..27] frames the roll's press (special with the stick to a side) is still remembered */
#define MOD_BUFMOVE 28          /* [28..31] bit 4: it was to the right */
#define MOD_SHELD 32            /* [32..35] each player's Super button the frame before */
#define MOD_SBUF 56             /* [56..59] frames its press is still remembered */
#define MOD_JUMP 36             /* [36..39] each player's jump button the frame before ([8..11]: the attack button) */
#define MOD_AGE 48              /* [48..51] frames since the player last stood or walked */
#define MOD_MINE 52             /* [52..55] frames one of our moves has been going (so that it is seen before it is cut short) */
#define MOD_BAR 60              /* [60..63] the super bar */
#define MOD_SUPER 64            /* [64..67] frames of a EX special attack still to run */
#define MOD_BOTH 68             /* [68..71] frames attack and jump have been held together */
#define MOD_PAID 72             /* [72..75] the roll going on has taken its health */
#define MOD_CHAIN 76            /* [76..79] hits of the game's combo landed in the chain so far ([80..83]: one had landed the frame before; [84..87]: frames standing) */
#define MOD_LANDED 80
#define MOD_IDLE 84
#define MOD_ROUTE 0x58          /* [0x58..0x5b] the route the remembered press asked for (3: the one being fought) */
#define MOD_USED 0x5c           /* [0x5c..0x5f] a bit for each route the chain has been through */
#define MOD_FLY 0x60            /* [0x60..0x7f] enemies in the air by our doing: slot + 1; frames left; bit 0 to the left, bits 1-2 how
                                 * (0 thrown across the screen, 1 up: held in the air by our own rise and fall, 2 down: on the floor and
                                 * still to be hit, 3 spent: falling, and not to be hit until it stands), bits 4-5 whose; its height in half dots (up) */
#define MOD_LINK 0x88           /* [0x88..0x8b] frames after one of our hits is over in which the next can still follow it; [0x9c..0x9f]: which it was, + 1 */
#define MOD_LINKMOVE 0x9c
#define LINK_FRAMES 9
#define MOD_JVZ 0x80            /* [0x80..0x87] ... its speed upward, half dots a frame */
#define MOD_JVX 0x94            /* [0x94..0x9b] ... and along, quarter dots a frame, the way the player faced */
#define MOD_CBUF 0x8c           /* [0x8c..0x8f] frames a press of attack with forward held at the combo's last hit is still remembered */
#define MOD_HURT 0xa0            /* [0xa0..0xff] each enemy's own hurt box, as last seen when it could be hit (+1; by slot, 96 of them) */
#define MOD_ABUF 0x90           /* [0x90..0x93] frames a press of attack during our hits is still remembered */
#define FLY_SLOTS 8
#define FLY_FRAMES 64
#define FLY_SPEED 0x600         /* 256ths of a dot a frame */
#define HEAVY_WAIT 40
#define BUFFER_FRAMES 14
#define HOLD_FRAMES 14          /* special held this long into the special attack, with the bar full: the super */
#define MOVE_COST 9             /* what the special attack takes when it hits, and so the roll */
#define MOVE_FLOOR 3            /* ... but never to below this; at this or under, neither can be begun */
#define JUG_UP 1
#define JUG_DOWN 2
#define JUG_SPENT 3             /* let go of for good: it falls, and cannot be hit until it is on its feet again */
#define JUG_MOST 10             /* the hits one can be kept up by before it is let go of */
#define MOD_JCOUNT 0x28         /* [0x28..0x2f] ... and how many it has had */
#define JUG_FRAMES 150          /* the longest one is kept in the air */
#define JUG_FLOOR_FRAMES 64     /* how long one on the floor can still be hit */
#define JUG_REACH 32            /* in the air, it is kept this far ahead of who is fighting it there */
#define JUG_REACH_NOW 42        /* ... by today's rules: more than BODY_GAP, or the player would be pushed back from it all the way */
#define SUPER_BLAST_DAMAGE 24     /* what the blast takes from everyone on the screen: more than twice what a special attack's blow takes (7 to 10) */
/* ... and by today's rules (PlusRules.super): the same for the five, however many blows each one's special attack has. The
 * blast does nearly all of it, to those near the player twice what it does across the screen; each blow a little */
#define EX_BLAST_NEAR 54
#define EX_BLAST_DAMAGE 26
#define EX_NEAR 150               /* dots */
#define EX_POCKETS 8              /* less for Pockets, whose first blow, of 10, lands before the EX begins */
#define EX_BLOW 2
/* what each blow of the Super takes: with half the bar four blows, as much together as the special attack; with all of it eight.
 * [][0] any blow, [][1] the last, which throws them */
static const uint8_t super_blow[2][2] = { { 2, 4 }, { 6, 10 } };   /* (the Super Combo, 10; the Hyper Combo, 52: a little under the EX) */
#define IS_SUPER(move) ((move) == NEWMOVE_SUPER || (move) == NEWMOVE_SUPER8)
#define DRAW_TO 30              /* one of our hits draws the player on to this far from who is ahead */
#define DRAW_STEP 2             /* ... by at most this many dots a frame, for its first frames */
#define DRAW_FRAMES 10
#define BODY_GAP 36             /* today's moves: who is ahead is kept at least this far off, for the blade to have room */
#define BODY_GAP_ON 14          /* ... but nearer by the hit that comes down on one lying on the floor */
#define BODY_STEP 3             /* dots a frame, at most */
#define LOW_HEALTH 14           /* at or under this (of 50) the bar builds twice as fast */
#define RALLY_ON 0              /* the team move is switched off for now (as it stood it made little sense: each who joined only did a special attack) */
#define RALLY_WINDOW 12
#define RALLY_FRAMES 240
#define RALLY_REACH_X 96
#define RALLY_REACH_Y 32

int plus_bar(const M92 *m, int player) { return player >= 0 && player < GAME_PLAYERS ? m->mod[MOD_BAR + player] : 0; }
void plus_bar_set(M92 *m, int player, int to) { if (player >= 0 && player < GAME_PLAYERS) m->mod[MOD_BAR + player] = (uint8_t)(to > PLUS_BAR_FULL ? PLUS_BAR_FULL : to < 0 ? 0 : to); }
void plus_bar_fill(M92 *m, int player) { plus_bar_set(m, player, PLUS_BAR_FULL); }
bool plus_ex_ready(const M92 *m, int player)
{
	return plus_bar(m, player) >= PLUS_BAR_FULL && !m->mod[MOD_SUPER + player] && (int8_t)m->ram[(0x8300 + 0x80 * player + 0x39) & 0xffff] > MOVE_FLOOR;
}
int plus_super(const M92 *m)
{
	int most = 0;
	for (int p = 0; p < GAME_PLAYERS; p++) if (m->mod[MOD_SUPER + p] > most) most = m->mod[MOD_SUPER + p];
	return most;
}
int plus_super_player(const M92 *m)
{
	int who = -1, most = 0;
	for (int p = 0; p < GAME_PLAYERS; p++) if (m->mod[MOD_SUPER + p] > most) { most = m->mod[MOD_SUPER + p]; who = p; }
	return who;
}

/* how many frames a player's Hyper Combo has been going (0: it is not) */
int plus_hyper(const M92 *m, int player)
{
	const uint32_t obj = 0x8500u + 0x100u * (unsigned)player;
	if ((m->ram[obj + 0x32] | m->ram[obj + 0x33] << 8) != PLUS_ART_SEG || m->ram[obj + 0x5a] > 4) return 0;
	return plus_art_which(m->ram[obj + 0x5a], (unsigned)(m->ram[obj + 0x30] | m->ram[obj + 0x31] << 8)) == NEWMOVE_SUPER8 ? m->mod[MOD_MINE + player] + 1 : 0;
}

int plus_rally(const M92 *m, int *players)
{
	if (players) *players = m->mod[MOD_RALLY_N];
	return m->mod[MOD_RALLY];
}

/* The board's frame ends where the time for it runs out, and when the game is slow that is often in the middle
 * of its work on the objects. Is it half way through this one (its data segment is the object's)? Then a script
 * begun now is not safe: the game goes on from where it was, and its interpreter, between a command and the
 * next, adds the command's length to the place in the script, ours by then, which then begins a few bytes in.
 * (The board is the same on every machine: online and in replays everyone sees the same.) */
static bool obj_busy(const M92 *m, uint32_t obj)
{
	return m->main.sr[3] == (uint16_t)(0xe000u + ((obj & 0xffffu) >> 4));
}

/* The same, seen through the calls: while the game works on an object its data segment is now and then another for a
 * moment, the object's own on the stack (or, at 0040:A754, in DX) */
static bool obj_in_work(const M92 *m, uint32_t obj)
{
	const uint16_t seg = (uint16_t)(0xe000u + ((obj & 0xffffu) >> 4));
	if (m->main.sr[3] == seg || m->main.rw[2] == seg) return true;
	for (uint32_t a = m->main.rw[4]; a < 0xffff; a++) if ((m->ram[a] | m->ram[a + 1] << 8) == seg) return true;
	return false;
}

/* The extra moves as they were before 0.6.2, freezes and all: only while a replay made then plays (replay.c), so that
 * it plays back as it was played. Never in a game being played. */
static bool legacy;
void plus_set_legacy(bool on) { legacy = on; }
#define BUSY(m, obj) (!legacy && obj_busy(m, obj))

static void start_script(M92 *m, uint32_t obj, uint16_t script)
{
	m->ram[obj + 0x30] = (uint8_t)script;
	m->ram[obj + 0x31] = (uint8_t)(script >> 8);
	m->ram[obj + 0x36] = m->ram[obj + 0x37] = 0;
	m->ram[obj + 0x38] = 0xff;
	/* (the game sets bit 0 of +0x79 when it changes script in the middle of a frame, so that the frame's
	 * scroll and floor movement are not applied twice; between frames they are still to come, and with the
	 * bit set a shaking floor would leave the player above it: falling, and the move lost) */
	m->ram[obj + 0x79] &= (uint8_t)~1;
	/* (and bit 3 of +0x78: the game's own note that a native routine has changed the script. One of the script's
	 * calls of a native routine (commands FC and F8) can leave the object waiting inside it, to go on the next
	 * frame where the interpreter steps over the call: it adds the call's length, 5 or 7, to the script's place,
	 * unless this bit is set. Without it, a script begun between frames while the object was waiting so (the
	 * lunge, some of the enemies' moves) began 5 bytes in, in the middle of a record: wrong pictures, a hit box
	 * that is no box, and the game's own trap for that (0040:A5F3) stopped it for good. The interpreter clears
	 * the bit as it begins, so when nothing was waiting it does nothing) */
	if (!legacy) m->ram[obj + 0x78] |= 8;
	memset(&m->ram[obj + 0x3a], 0, 6);   /* standing still */
}
/* an enemy thrown, as if `by` (a player's object) had picked it up and thrown it; false: not one that can be.
 * now: from where it is and at once (the script from where its flight begins), going up at `vz` */
static bool launch(M92 *m, uint32_t obj, uint32_t by, bool now, int vz)
{
	/* (never a boss: the game never lets one be picked up. A thrown script is found by being near the enemy's
	 * own, and the stage 3 bosses' scripts are near one of the pirates': thrown so, a boss went on into the
	 * pirate's getting up, in its own colours, to a blow (attack 10) its own list of attacks does not have, and
	 * the game stopped for good at its trap for a box that is no box) */
	if (!legacy && (m->ram[obj + 0x5a] >= FIRST_BOSS || obj_busy(m, obj))) return false;
	const uint16_t seg = (uint16_t)(m->ram[obj + 0x32] | (m->ram[obj + 0x33] << 8)), off = (uint16_t)(m->ram[obj + 0x30] | (m->ram[obj + 0x31] << 8));
	int best = -1, nearest = 0x2000;
	for (int i = 0; i < n_thrown; i++) {
		const int d = abs((int)thrown_off[i] - (int)off);
		if (thrown_seg[i] == seg && d < nearest) { nearest = d; best = i; }   /* (its own kind's: the one among its scripts) */
	}
	if (best < 0) return false;
	if (now && !thrown_flight[best]) now = false;
	m->ram[obj + 0x6a] = (uint8_t)by;
	m->ram[obj + 0x6b] = (uint8_t)(by >> 8);
	start_script(m, obj, now ? thrown_flight[best] : thrown_off[best]);
	if (now) {
		if (thrown_table[best]) { m->ram[obj + 0x44] = (uint8_t)thrown_table[best]; m->ram[obj + 0x45] = (uint8_t)(thrown_table[best] >> 8); }
		m->ram[obj + 0x70] = m->ram[obj + 0x71] = 0;
		m->ram[obj + 0x4c] = (uint8_t)vz;
		m->ram[obj + 0x4d] = (uint8_t)(vz >> 8);
		m->ram[obj + 0x5e] = m->ram[obj + 0x5f] = 0;
		m->ram[obj + 0x9f] = 0;   /* (the game's note that it has come down on the floor: not of this flight) */
		/* (it lands going the way it faces: the way the thrower faces, and so away) */
		m->ram[obj + 0x16] = (uint8_t)((m->ram[obj + 0x16] & ~2) | (m->ram[by + 0x16] & 2));
	}
	return true;
}
#define MOD_ENEMY 0x100
#define M92_MAIN_ROM_SIZE 0x100000u   /* (the main program region m->rom points at: 1 MB) */
#define ACTOR_CODE_OFF game_routine(m->rom, GAME_ACTOR_CODE)
#define ACTOR_CODE_SEG 0x0040

static inline uint16_t r16(const M92 *m, uint32_t a) { return (uint16_t)(m->ram[a & 0xffff] | (m->ram[(a + 1) & 0xffff] << 8)); }
static inline void w16(M92 *m, uint32_t a, uint16_t v) { m->ram[a & 0xffff] = (uint8_t)v; m->ram[(a + 1) & 0xffff] = (uint8_t)(v >> 8); }

/* An enemy: an object that runs the actors' code with an enemy's kind, and with a script of the enemies'. The kind
 * alone is not enough: the players' afterimages, rings and the like run the actors' code too, with kind 0, and
 * their scripts are the players' (segment 3040, or Plus's copy of it) */
static bool is_enemy(const M92 *m, uint32_t obj)
{
	if (r16(m, obj) != ACTOR_CODE_OFF || r16(m, obj + 2) != ACTOR_CODE_SEG || m->ram[(obj + 0x5a) & 0xffff] >= ENEMY_KINDS) return false;
	if (legacy) return true;   /* (before 0.6.2: the kind alone) */
	const uint16_t seg = r16(m, obj + 0x32);
	return seg != 0x3040 && seg != PLUS_ART_SEG && seg != 0x2040;
}

/* Is hurt box `h` one the game can use for this enemy? As the game finds it (0040:DE72): a list for its kind (far
 * pointers at 2040:7B4C, by +0x7a), the box's place at the list's word h*4, the box in the enemy's script segment;
 * a box with no width or depth stops the game for good (its own trap at 0040:A5F3) */
static bool hurt_ok(const M92 *m, uint32_t obj, int h)
{
	const uint8_t *rom = m->rom;
	const uint32_t at = 0x20400u + 0x7b4cu + 4u * m->ram[(obj + 0x7a) & 0xffff];
	if (at + 4 > M92_MAIN_ROM_SIZE) return false;
	const uint32_t list = ((uint32_t)(rom[at + 2] | rom[at + 3] << 8) << 4) + (uint32_t)(rom[at] | rom[at + 1] << 8) + 4u * (unsigned)h;
	if (list + 2 > M92_MAIN_ROM_SIZE) return false;
	const uint32_t box = ((uint32_t)r16(m, obj + 0x32) << 4) + (uint32_t)(rom[list] | rom[list + 1] << 8);
	if (box + 12 > M92_MAIN_ROM_SIZE) return false;
	const int16_t w = (int16_t)(rom[box + 2] | rom[box + 3] << 8), d = (int16_t)(rom[box + 6] | rom[box + 7] << 8);
	return w >= 0 && d > 0;
}

/* those in the air by our doing (see MOD_FLY): the entry of an enemy's slot, or one for it; -1: none */
static int jug_of(const M92 *m, int s)
{
	for (int k = 0; k < FLY_SLOTS; k++) if (m->mod[MOD_FLY + 4 * k] == s + 1) return k;
	return -1;
}
static int jug_for(M92 *m, int s)
{
	int k = jug_of(m, s);
	for (int i = 0; i < FLY_SLOTS && k < 0; i++) if (!m->mod[MOD_FLY + 4 * i]) k = i;
	return k;
}
/* thrown across the screen, the way `left` says */
static bool fly(M92 *m, int s, uint32_t obj, uint32_t by, bool left)
{
	const int k = jug_for(m, s);
	if (k < 0) return false;
	const int h = (int16_t)r16(m, obj + 0x2a) - (int16_t)r16(m, 0x74);
	if (!launch(m, obj, by, true, 0x480)) return false;
	if (h < 10) w16(m, obj + 0x2a, (uint16_t)((int16_t)r16(m, 0x74) + 10));
	uint8_t *e = &m->mod[MOD_FLY + 4 * k];
	e[0] = (uint8_t)(s + 1);
	e[1] = FLY_FRAMES;
	e[2] = left ? 1 : 0;
	e[3] = 0;
	return true;
}
/* let go of for good: thrown down (or, from the floor, a little up) and along; it lands as the game lands one
 * thrown, and until it is on its feet it is not to be hit */
static void spike(M92 *m, int s, uint32_t obj, int p, bool left)
{
	const int k = jug_for(m, s);
	const int h = (int16_t)r16(m, obj + 0x2a) - (int16_t)r16(m, 0x74);
	if (!launch(m, obj, 0x8500u + 0x100u * (unsigned)p, true, h > 12 ? -0x900 : 0x280)) return;
	w16(m, obj + 0x5e, (uint16_t)(left ? -0x180 : 0x180));
	if (k < 0) return;
	uint8_t *e = &m->mod[MOD_FLY + 4 * k];
	e[0] = (uint8_t)(s + 1);
	e[1] = 240;
	e[2] = (uint8_t)((left ? 1 : 0) | (JUG_SPENT << 1) | (p << 4));
	e[3] = 0;
}
/* put up in the air (or kept there), to rise and fall by our own count: `vz` half dots a frame up, `vx`
 * quarter dots a frame along. counted: one of the hits it can be kept up by (after the last of them it is
 * let go of instead) */
static void pop(M92 *m, int s, uint32_t obj, int p, bool left, int vz, int vx, bool counted)
{
	const int had = jug_of(m, s), k = jug_for(m, s);
	if (k < 0) return;
	if (had < 0) m->mod[MOD_JCOUNT + k] = 0;
	if (counted && m->mod[MOD_JCOUNT + k] >= JUG_MOST) { spike(m, s, obj, p, left); return; }
	int h = 2 * ((int16_t)r16(m, obj + 0x2a) - (int16_t)r16(m, 0x74));
	if (!launch(m, obj, 0x8500u + 0x100u * (unsigned)p, true, 0x66)) return;
	if (h < 2) h = 2;
	if (h > 240) h = 240;
	uint8_t *e = &m->mod[MOD_FLY + 4 * k];
	e[0] = (uint8_t)(s + 1);
	e[1] = JUG_FRAMES;
	e[2] = (uint8_t)((left ? 1 : 0) | (JUG_UP << 1) | (p << 4));
	e[3] = (uint8_t)h;
	m->mod[MOD_JVZ + k] = (uint8_t)(int8_t)vz;
	m->mod[MOD_JVX + k] = (uint8_t)(int8_t)vx;
	if (counted) m->mod[MOD_JCOUNT + k]++;
}

static void plus_work(M92 *m, const PlusRules *r);

/* is the blow of a player's Super that is out now its last? */
static bool last_blow(const M92 *m, int p, int move)
{
	return m->mod[MOD_MINE + p] >= plus_art_time(m->ram[(0x855a + 0x100 * p) & 0xffff] % 5, move)->last;
}

/* The board's frame often ends in the middle of the game's work on a player, and in a fight it can do so frame after
 * frame: a move that waited for one that did not came late, or after its chance was gone (0.6.2, 0.6.3). So when it is
 * at one of the players now, what Plus does is done a few lines on, as soon as the game has finished with them. (By
 * line 200 at the latest: the game reads the buttons at the end of the picture.) */
static PlusRules held_rules;
static bool plus_line(M92 *m)
{
	if (m->scanline < 200)
		for (int p = 0; p < GAME_PLAYERS; p++) if (obj_in_work(m, 0x8500u + 0x100u * (unsigned)p)) return false;
	m->line_call = NULL;
	plus_work(m, &held_rules);
	return true;
}

void plus_frame(M92 *m, const PlusRules *r)
{
	m->line_call = NULL;
	if (!r->on) return;
	if (!r->prompt) { plus_work(m, r); return; }
	held_rules = *r;
	if (!plus_line(m)) m->line_call = plus_line;
}

static void plus_work(M92 *m, const PlusRules *r)
{
	const int edge = r->wide_full ? r->wide : 0;   /* (the picture wider by this at either side) */
	if (r->boss_rush && game_running(m) && !memcmp(&m->ram[0x0a], "TSRAET", 6)) {
		/* the map before a stage ("STARTE"): the scene to come is the stage's last */
		static const uint8_t last_of[15] = { 1, 1, 3, 3, 6, 6, 6, 8, 8, 11, 11, 11, 14, 14, 14 };
		if (m->ram[0x2e] < 15 && !m->ram[0x2f]) m->ram[0x2e] = last_of[m->ram[0x2e]];
	}
	const int in = game_active_players(m);
	if (!in) { m->mod[MOD_READY] = 0; return; }
	const bool ready = m->mod[MOD_READY] != 0;
	/* the players: what the enemies' hits took, and more */
	for (int p = 0; p < GAME_PLAYERS; p++) {
		uint8_t *st = &m->ram[(0x8300 + 0x80 * p) & 0xffff];
		int now = (int8_t)st[0x39], before = (int8_t)m->mod[MOD_PLAYER + p];
		if (ready && (in & (1 << p)) && r->enemy_damage && now > 0 && now < before) {
			int more = (before - now) * (damage_pct[r->enemy_damage % 3] - 100) / 100;
			now -= more;
			if (now < 1) now = 1;
			st[0x39] = (uint8_t)now;
		}
		m->mod[MOD_PLAYER + p] = (uint8_t)now;
	}
	/* The moves, in the manner of Streets of Rage 2: attack, jump, and special (which is the game's attack
	 * and jump together, and the port's third button). The game's combo is untouched. What Plus adds:
	 *
	 *   three routes       out of the combo, of three hits each, by how the stick is held as attack is pressed at
	 *                      the combo's last hit before its ending and at each hit after:
	 *                        forward, the rush: S1 (a hop and a kick), S2 (down on them from above), S3, the
	 *                          launcher: who it hits is thrown across the screen, knocking over who is in the way
	 *                        up, the air: U1 (a rising blow: who it hits goes up, and the player with them), U2
	 *                          (blows in the air), U3 (down into the floor)
	 *                        down, the ground: D1 (a sweep: off their feet), D2 (a blow on them where they
	 *                          lie), D3 (a lift: up off the floor again)
	 *                      A press with the stick another way begins a route the chain has not been through
	 *                      yet; once in the air it is the air route to its end. Who is put in the air or on
	 *                      the floor by these can be fought there (see MOD_FLY), ten hits at the most.
	 *   special            the game's special attack, as ever: it takes health when it hits, and cannot
	 *                      be begun without health to spare
	 *   forward + special  the roll (the move a player comes back into the game with): the same price,
	 *                      the same rule; standing, or as any hit lands
	 *   super              the third button (PlusRules.super; before, it was attack and jump at once): the character's
	 *                      own Super, of four blows for half the super bar, or eight for all of it when it is full;
	 *                      no health
	 *   special held       with the super bar full (it builds as hits land, twice as fast when health is
	 *                      low): the special attack becomes the EX special attack, and the bar is spent:
	 *                      everyone on the screen thrown outward and hurt (more than twice what the
	 *                      special attack's blow takes), and hits three times as hard while it lasts; who
	 *                      that finishes is thrown and done for as it lands
	 *
	 * Presses are remembered for a moment (made a little before a hit lands, they still count), and the
	 * buttons are read as the board is given them this frame (the game reads them a frame later). */
	unsigned swinging = 0, gaining = 0, blasting = 0, striking = 0, late = 0, ending = 0;
	int doing[GAME_PLAYERS], done[GAME_PLAYERS];   /* each player's move of ours now; and the one whose blow has landed */
	for (int p = 0; p < GAME_PLAYERS; p++) doing[p] = done[p] = -1;
	if (r->moves) {
		const int floor = (int16_t)r16(m, 0x74);
		/* When the ground shakes (a belly flop, a boss's stamp) the floor moves and the players follow a frame later: one as high
		 * as it was before stands on it just the same. (Taken for one in the air, the move lost count of its blows at every
		 * shake: the Hyper Combo's last was not known for the last, and presses were lost.) */
		const int floor_was = r->super ? (int16_t)(m->mod[MOD_FLOOR] | m->mod[MOD_FLOOR + 1] << 8) : floor;
		m->mod[MOD_FLOOR] = (uint8_t)floor; m->mod[MOD_FLOOR + 1] = (uint8_t)(floor >> 8);
		for (int p = 0; p < GAME_PLAYERS; p++) {
			const uint8_t pad = (uint8_t)~((p < 2 ? m->in.p1_p2 : m->in.p3_p4) >> (8 * (p & 1)));   /* bit 0 right, 1 left, 2 down, 3 up, 6 jump, 7 attack */
			const bool a_held = (pad & 0x80) != 0, j_held = (pad & 0x40) != 0;
			const bool a_pressed = a_held && !m->mod[MOD_THIRD + p], j_pressed = j_held && !m->mod[MOD_JUMP + p];
			m->mod[MOD_THIRD + p] = a_held;
			m->mod[MOD_JUMP + p] = j_held;
			m->mod[MOD_BOTH + p] = (uint8_t)(a_held && j_held ? (m->mod[MOD_BOTH + p] < 255 ? m->mod[MOD_BOTH + p] + 1 : 255) : 0);
			if (m->mod[MOD_WAIT + p]) m->mod[MOD_WAIT + p]--;
			if (m->mod[MOD_PRESS + p]) m->mod[MOD_PRESS + p]--;
			const uint32_t obj = 0x8500u + 0x100u * (unsigned)p;
			/* (the game has given the player a script of its own while one of ours ran: it names scripts by their
			 * offset alone, and what it reads at that offset in our copy of the segment is its own script; the
			 * object is given the game's segment again) */
			if (r16(m, obj + 0x32) == PLUS_ART_SEG && r16(m, obj + 0x30) < PLUS_ART_FROM) w16(m, obj + 0x32, 0x3040);
			if (!(in & (1 << p))) { m->mod[MOD_BUF + p] = m->mod[MOD_CBUF + p] = m->mod[MOD_ABUF + p] = m->mod[MOD_SUPER + p] = m->mod[MOD_SBUF + p] = 0; continue; }
			const int height = (int16_t)r16(m, obj + 0x2a);
			const bool grounded = height == floor || height == floor_was;
			const int state = m->ram[obj + 0x4e];
			m->mod[MOD_AGE + p] = (uint8_t)(state <= 1 ? 0 : (m->mod[MOD_AGE + p] < 255 ? m->mod[MOD_AGE + p] + 1 : 255));
			const bool fresh = state <= 1 || m->mod[MOD_AGE + p] <= 4;   /* standing, or only just not (the first of two buttons began something) */
			uint8_t *st = &m->ram[(0x8300 + 0x80 * p) & 0xffff];
			const int ch = m->ram[obj + 0x5a], health = (int8_t)st[0x39];
			const bool forward = (pad & ((m->ram[obj + 0x16] & 2) ? 2 : 1)) != 0;   /* the stick, the way the player faces */
			/* the EX special attack: the special attack is going, special has been held since it began, the bar is full */
			if (!m->mod[MOD_SUPER + p] && state == 0xb4 && m->mod[MOD_BAR + p] >= PLUS_BAR_FULL &&
				m->mod[MOD_AGE + p] >= HOLD_FRAMES && m->mod[MOD_AGE + p] <= HOLD_FRAMES + 16 && m->mod[MOD_BOTH + p] >= HOLD_FRAMES) {
				m->mod[MOD_BAR + p] = 0;
				m->mod[MOD_SUPER + p] = PLUS_SUPER_FRAMES;
			}
			/* while it lasts its blows are at the whole screen; a moment in, everyone on the screen is thrown
			 * outward (below, with the enemies) */
			if (m->mod[MOD_SUPER + p]) {
				m->mod[MOD_SUPER + p]--;
				if (state == 0xb4 && m->ram[obj + 0x1d]) m->ram[obj + 0x1d] = PLUS_ART_SUPER_ATTACK;
				if (m->mod[MOD_SUPER + p] == PLUS_SUPER_FRAMES - EX_BLAST_AT) blasting |= 1u << p;
			}
			const bool in_ours = r16(m, obj + 0x32) == PLUS_ART_SEG;
			const bool can = ch <= 4 && health > 0 && grounded &&
				(in_ours || r16(m, obj + 0x32) == 0x3040) && !r16(m, obj + 0x40) && !m->ram[obj + 0x6d];   /* (not held, thrown or being hit) */
			const int mine = can && in_ours ? plus_art_which(ch, r16(m, obj + 0x30)) : -1;
			const PlusMoveTime *when = plus_art_time(ch, mine);
			const bool up = (pad & 8) != 0, down = (pad & 4) != 0;
			m->mod[MOD_MINE + p] = (uint8_t)(mine < 0 ? 0 : (m->mod[MOD_MINE + p] < 255 ? m->mod[MOD_MINE + p] + 1 : 255));
			const bool landed = m->ram[obj + 0x59] != 0;
			const bool weak = mine < 0 && state >= 0xa0 && state <= 0xaf;   /* a hit of the game's combo */
			const bool ours = mine >= 0 && mine < NEWMOVE_HITS;
			const bool seen = ours && m->mod[MOD_MINE + p] >= when->seen;
			doing[p] = mine;
			/* the Hyper Combo cannot be stopped: the game's own count of frames in which nothing can hit or hold the player
			 * (+0x96) is kept from running out while it goes */
			if (mine == NEWMOVE_SUPER8) { w16(m, obj + 0x96, 8); m->ram[obj + 0x39] |= 8; }
			/* The last blow of either knocks down. The pirates are thrown (see below); one the game never lets be thrown, a
			 * boss, falls as the game has it fall: by the state the blow is done in, and this is a jump attack's. */
			if (IS_SUPER(mine) && last_blow(m, p, mine)) m->ram[obj + 0x4e] = 0xb0;
			if (IS_SUPER(mine) && last_blow(m, p, mine) && m->mod[MOD_MINE + p] + 2 >= when->to && m->mod[MOD_MINE + p] <= when->to) ending |= 1u << p;
			if (landed && mine >= 0) done[p] = mine;
			/* a hit of ours on the floor that has landed can be followed for a moment after it is over, too
			 * (from the air there is no following: the player has come down) */
			if (ours && landed && mine / 3 != ROUTE_AIR) { m->mod[MOD_LINK + p] = LINK_FRAMES; m->mod[MOD_LINKMOVE + p] = (uint8_t)(mine + 1); }
			else if (m->mod[MOD_LINK + p] && (ours || state > 1 || --m->mod[MOD_LINK + p] == 0)) m->mod[MOD_LINK + p] = 0;
			const int last = ours ? mine : m->mod[MOD_LINK + p] && can ? m->mod[MOD_LINKMOVE + p] - 1 : -1;
			const bool hit_of_ours = landed && (weak || seen);
			/* the roll takes its health as the special attack does: when it hits, and never the last of it */
			if (mine == NEWMOVE_ROLL && landed && !m->mod[MOD_PAID + p]) {
				m->mod[MOD_PAID + p] = 1;
				const int left = health - MOVE_COST < MOVE_FLOOR ? MOVE_FLOOR : health - MOVE_COST;
				if (left < health) { st[0x39] = (uint8_t)left; m->mod[MOD_PLAYER + p] = st[0x39]; }
			}
			/* how far the game's combo has come: its hits landed since the player last stood a while */
			m->mod[MOD_IDLE + p] = (uint8_t)(state <= 1 ? (m->mod[MOD_IDLE + p] < 255 ? m->mod[MOD_IDLE + p] + 1 : 255) : 0);
			if (m->mod[MOD_IDLE + p] >= 30) m->mod[MOD_CHAIN + p] = 0;
			if (weak && landed && !m->mod[MOD_LANDED + p] && m->mod[MOD_CHAIN + p] < 9) m->mod[MOD_CHAIN + p]++;
			m->mod[MOD_LANDED + p] = weak && landed;
			const int need = ch <= 4 ? combo_last[ch] + 1 : 99;   /* the hit before the game's ending */
			if (mine == NEWMOVE_S3 && m->mod[MOD_MINE + p] >= when->from + 2 && m->mod[MOD_MINE + p] <= when->to) swinging |= 1u << p;   /* the launcher's blow is out */
			/* one of our blows is out (the frames its box is there): those in its way who are reeling, in the air or
			 * on the floor by our doing can be hit by it */
			if (mine >= 0 && m->mod[MOD_MINE + p] >= when->from && m->mod[MOD_MINE + p] <= when->to) striking |= 1u << p;
			/* (its last frame, and it has not landed: see below) */
			if (ours && mine != NEWMOVE_S3 && m->mod[MOD_MINE + p] == when->to && !landed) late |= 1u << p;
			if (landed && state >= 0xa0 && mine != NEWMOVE_ROLL && !IS_SUPER(mine) && !m->mod[MOD_SUPER + p]) gaining |= 1u << p;
			const bool both = a_held && j_held && (a_pressed || j_pressed);
			/* (on the floor only: in the air attack and jump are the game's, the special just before landing) */
			if (both && (pad & 3) && grounded) {
				m->mod[MOD_BUF + p] = BUFFER_FRAMES;
				m->mod[MOD_BUFMOVE + p] = pad & 1 ? 0x10 : 0;
			} else if (a_pressed && !j_held) {
				/* the way the stick is held says which route: up the aerial, down the grounded, forward the rush */
				const int route = up ? ROUTE_AIR : down ? ROUTE_GROUND : forward ? ROUTE_RUSH : 3;
				/* (at the combo's last hit only: as it is out, or once it has landed) */
				if (route != 3 && weak && m->mod[MOD_CHAIN + p] + (landed ? 0 : 1) >= need) { m->mod[MOD_CBUF + p] = BUFFER_FRAMES; m->mod[MOD_ROUTE + p] = (uint8_t)route; }
				if (last >= 0) { m->mod[MOD_ABUF + p] = BUFFER_FRAMES; m->mod[MOD_ROUTE + p] = (uint8_t)route; }
			}
			if (both && fresh && !(pad & 3)) m->mod[MOD_PRESS + p] = RALLY_WINDOW;
			/* The Super, on its own button: with half the bar to pay for it (the long one, with all of it), from standing, or as any hit lands (one of the
			 * combo's, a route's). It is not the special attack: it takes no health. */
			const bool s_held = r->super && (m->in.coins & PLUS_THIRD_BIT(p)) != 0;
			if (s_held && !m->mod[MOD_SHELD + p] && m->mod[MOD_BAR + p] >= PLUS_SUPER_COST) m->mod[MOD_SBUF + p] = BUFFER_FRAMES;
			m->mod[MOD_SHELD + p] = s_held;
			int move = -1;
			const bool safe = !BUSY(m, obj);   /* (else the move waits a frame: what was pressed is kept) */
			if (m->mod[MOD_SBUF + p]) {
				m->mod[MOD_SBUF + p]--;
				if (safe && can && !m->mod[MOD_SUPER + p] && m->mod[MOD_BAR + p] >= PLUS_SUPER_COST && plus_art_script(ch, NEWMOVE_SUPER) &&
					!IS_SUPER(mine) && (hit_of_ours || state <= 1)) {
					const bool whole = m->mod[MOD_BAR + p] >= PLUS_BAR_FULL && plus_art_script(ch, NEWMOVE_SUPER8);
					m->mod[MOD_BAR + p] = (uint8_t)(whole ? 0 : m->mod[MOD_BAR + p] - PLUS_SUPER_COST);
					m->mod[MOD_SBUF + p] = m->mod[MOD_BUF + p] = m->mod[MOD_CBUF + p] = m->mod[MOD_ABUF + p] = 0;
					move = whole ? NEWMOVE_SUPER8 : NEWMOVE_SUPER;
				}
			}
			if (move < 0 && m->mod[MOD_BUF + p]) {
				m->mod[MOD_BUF + p]--;
				if (safe && can && health > MOVE_FLOOR && (hit_of_ours || (fresh && !m->mod[MOD_WAIT + p]))) {
					if (!hit_of_ours) m->mod[MOD_WAIT + p] = HEAVY_WAIT;   /* (standing: a short wait before the next) */
					move = NEWMOVE_ROLL;
					m->mod[MOD_BUF + p] = 0;
				}
			}
			if (move < 0 && m->mod[MOD_CBUF + p]) {
				m->mod[MOD_CBUF + p]--;
				if (safe && can && weak && landed && m->mod[MOD_CHAIN + p] >= need && m->mod[MOD_ROUTE + p] < 3 && plus_art_script(ch, 3 * m->mod[MOD_ROUTE + p])) {
					move = 3 * m->mod[MOD_ROUTE + p];
					m->mod[MOD_USED + p] = (uint8_t)(1u << m->mod[MOD_ROUTE + p]);
					m->mod[MOD_CBUF + p] = 0;
				}
			}
			if (move < 0 && m->mod[MOD_ABUF + p]) {
				m->mod[MOD_ABUF + p]--;
				if (safe && can && (ours ? seen && landed && m->mod[MOD_MINE + p] <= when->until : last >= 0)) {
					/* The next hit: the route's next step; or, with the stick another way, the first step of a route
					 * the chain has not been through yet. (Once in the air it is the aerial route to its end.) */
					const int now_on = last / 3, step = last % 3;
					int want = m->mod[MOD_ROUTE + p] < 3 ? m->mod[MOD_ROUTE + p] : now_on, next = -1;
					if (now_on == ROUTE_AIR) want = ROUTE_AIR;
					if (want != now_on && !(m->mod[MOD_USED + p] & (1u << want))) next = 3 * want;
					else if (step < 2) next = last + 1;
					if (next >= 0 && plus_art_script(ch, next)) {
						move = next;
						m->mod[MOD_LINK + p] = 0;
						m->mod[MOD_USED + p] |= (uint8_t)(1u << (next / 3));
						m->mod[MOD_ABUF + p] = 0;
					}
				}
			}
			/* The roll asked for but not yet to be had (the hit it is to follow has not landed): the game is not
			 * shown the jump button meanwhile, or it would begin the special attack on attack and jump. */
			if (move < 0 && m->mod[MOD_BUF + p] && j_held) {
				if (p < 2) m->in.p1_p2 |= (uint16_t)(0x40 << (8 * p));
				else m->in.p3_p4 |= (uint16_t)(0x40 << (8 * (p - 2)));
			}
			/* One of our hits, in its first frames: the player is drawn on toward who is ahead (a few dots a frame,
			 * no nearer than arm's length, and into their depth), so that the hit that follows the last finds
			 * them where the last one left them. */
			if ((ours && m->mod[MOD_MINE + p] <= DRAW_FRAMES) || IS_SUPER(mine)) {   /* (the Super, all through: a combo in itself) */
				const bool left = (m->ram[obj + 0x16] & 2) != 0;
				const int px = (int16_t)r16(m, obj + 0x22), py = (int16_t)r16(m, obj + 0x26);
				int best = 9999, bdy = 0;
				for (int s = 0; s < 0x80; s++) {
					const uint32_t e = 0x0300u + 0x100u * (unsigned)s;
					if (!is_enemy(m, e) || (int16_t)r16(m, e + 0x6e) <= 0) continue;
					const int dx = (int16_t)r16(m, e + 0x22) - px, dy = (int16_t)r16(m, e + 0x26) - py;
					const int ahead = left ? -dx : dx;
					if (ahead <= 0 || ahead > 130 || abs(dy) > 24) continue;
					if (ahead < best) { best = ahead; bdy = dy; }
				}
				if (best < 9999) {
					int step = best - (r->super ? (mine == NEWMOVE_D2 ? BODY_GAP_ON : BODY_GAP) : DRAW_TO);
					if (step > DRAW_STEP) step = DRAW_STEP;
					if (step > 0) {
						int nx = px + (left ? -step : step);
						if (nx < 104 - edge) nx = 104 - edge;
						if (nx > 408 + edge) nx = 408 + edge;
						w16(m, obj + 0x22, (uint16_t)nx);
					}
					if (bdy) w16(m, obj + 0x26, (uint16_t)(py + (bdy > 0 ? 1 : -1)));
				}
			}
			/* And nobody walks through who they are fighting: one just hit is knocked back to where the strike reaches; one not
			 * hit yet, or too big to be moved, stops the player. */
			if (r->super && (ours || IS_SUPER(mine))) {
				const bool left = (m->ram[obj + 0x16] & 2) != 0;
				const int gap = mine == NEWMOVE_D2 ? BODY_GAP_ON : BODY_GAP;
				const bool in_air = ours && mine / 3 == ROUTE_AIR;   /* (the fight in the air goes forward, slowly, and never back) */
				const int px = (int16_t)r16(m, obj + 0x22), py = (int16_t)r16(m, obj + 0x26);
				int best = gap;
				uint32_t who = 0;
				for (int s = 0; s < 0x80; s++) {
					const uint32_t e = 0x0300u + 0x100u * (unsigned)s;
					if (!is_enemy(m, e) || (int16_t)r16(m, e + 0x6e) <= 0 || abs((int16_t)r16(m, e + 0x26) - py) > 16) continue;
					const int dx = (int16_t)r16(m, e + 0x22) - px, ahead = left ? -dx : dx;
					if (ahead > -12 && ahead < best) { best = ahead; who = e; }
				}
				if (who) {
					int step = gap - best;
					if (step > BODY_STEP) step = BODY_STEP;
					const bool boss = m->ram[who + 0x5a] >= FIRST_BOSS;
					if (in_air && boss) step = 0;
					const bool his = (landed || in_air) && !boss;
					const uint32_t o = his ? who : obj;
					const int x = (int16_t)r16(m, o + 0x22), nx = x + ((left != his) ? step : -step);
					if (nx >= 104 - edge && nx <= 408 + edge) w16(m, o + 0x22, (uint16_t)nx);
					else if (his) w16(m, obj + 0x22, (uint16_t)(px + (left ? step : -step)));   /* (his back to the edge of the screen) */
				} else if (in_air && !(m->mod[MOD_MINE + p] & 3)) {
					const int nx = px + (left ? -1 : 1);
					if (nx >= 104 - edge && nx <= 408 + edge) w16(m, obj + 0x22, (uint16_t)nx);
				}
			}
			const uint16_t script = move >= 0 ? plus_art_script(ch, move) : 0;
			if (!script) continue;
			if (move == NEWMOVE_ROLL) {
				/* the way the stick pointed */
				if (m->mod[MOD_BUFMOVE + p] & 0x10) m->ram[obj + 0x16] &= (uint8_t)~2;
				else m->ram[obj + 0x16] |= 2;
				m->mod[MOD_PAID + p] = 0;
			}
			m->mod[MOD_MINE + p] = 0;
			m->mod[MOD_AGE + p] = 0;
			m->ram[obj + 0x59] = 0;   /* (what the hit before landed is not this one's) */
			start_script(m, obj, script);
			w16(m, obj + 0x32, PLUS_ART_SEG);   /* (ours are in the copy of the segment: see plus_art.h) */
			/* (As it begins nothing gets in first. The Hyper Combo stays so to its end: see above. And the state is the
			 * move's own from now: with that of one who stands, a player against an enemy took hold of it in that very
			 * frame, and the bar was gone without a move.) */
			if (IS_SUPER(move)) { w16(m, obj + 0x96, move == NEWMOVE_SUPER8 ? 8 : 2); m->ram[obj + 0x39] |= 8; m->ram[obj + 0x4e] = 0xa4; }
			doing[p] = move;
			done[p] = -1;
		}
		/* the rally: those whose presses are still fresh and who stand close to another of them */
		if (m->mod[MOD_RALLY]) m->mod[MOD_RALLY]--;
		if (RALLY_ON && r->team && !m->mod[MOD_RALLY]) {
			int who = 0, n = 0;
			for (int p = 0; p < GAME_PLAYERS; p++) {
				if (!(in & (1 << p)) || !m->mod[MOD_PRESS + p]) continue;
				const uint32_t a = 0x8500u + 0x100u * (unsigned)p;
				for (int q = 0; q < GAME_PLAYERS; q++) {
					if (q == p || !(in & (1 << q)) || !m->mod[MOD_PRESS + q]) continue;
					const uint32_t b = 0x8500u + 0x100u * (unsigned)q;
					int dx = (int16_t)r16(m, a + 0x22) - (int16_t)r16(m, b + 0x22), dy = (int16_t)r16(m, a + 0x26) - (int16_t)r16(m, b + 0x26);
					if (dx < 0) dx = -dx;
					if (dy < 0) dy = -dy;
					if (dx <= RALLY_REACH_X && dy <= RALLY_REACH_Y) { who |= 1 << p; break; }
				}
			}
			for (int p = 0; p < GAME_PLAYERS; p++) n += (who >> p) & 1;
			if (n >= 2) {
				for (int p = 0; p < GAME_PLAYERS; p++) {
					if (!(who & (1 << p))) continue;
					const uint32_t obj = 0x8500u + 0x100u * (unsigned)p;
					uint8_t *st = &m->ram[(0x8300 + 0x80 * p) & 0xffff];
					const int ch = m->ram[obj + 0x5a];
					m->mod[MOD_PRESS + p] = 0;
					const uint16_t spin = ch <= 4 ? plus_art_script(ch, NEWMOVE_CLEAR) : 0;
					if (ch <= 4 && (spin || flurry_script[ch]) && (int8_t)st[0x39] > 0 && !BUSY(m, obj)) start_script(m, obj, spin ? spin : flurry_script[ch]);
					int hp = (int8_t)st[0x39] + 4 * (n - 1);
					if ((int8_t)st[0x39] > 0) st[0x39] = (uint8_t)(hp > 0x32 ? 0x32 : hp);
					m->mod[MOD_PLAYER + p] = st[0x39];   /* (not a hit: nothing more is taken for it below) */
				}
				m->mod[MOD_RALLY] = RALLY_FRAMES;
				m->mod[MOD_RALLY_N] = (uint8_t)n;
			}
		}
	}
	/* the enemies: what the players' hits took, and more or less; their haste; and those the launcher has hit */
	const bool odd = (m->ram[0x14] & 1) != 0;   /* the game's own count of frames */
	const int power = power_pct[r->player_power & 3] + (m->mod[MOD_RALLY] ? 50 * (m->mod[MOD_RALLY_N] - 1) : 0) + (plus_super(m) ? (r->super ? 0 : 200) : 0);
	int dropped = 0;
	for (int s = 0; s < 0x80; s++) {
		const uint32_t obj = 0x0300u + 0x100u * (unsigned)s;
		uint8_t *slot = &m->mod[MOD_ENEMY + 2 * s];
		if (!is_enemy(m, obj)) {
			slot[0] = slot[1] = 0;
			if (s < 96 && !legacy) m->mod[MOD_HURT + s] = 0;   /* (what the slot's next one has is its own) */
			continue;
		}
		int now = (int16_t)r16(m, obj + 0x6e), before = (int16_t)(slot[0] | (slot[1] << 8));
		const bool hit = ready && now < before;
		int by_super = -1;   /* whose Super has hit it */
		for (int p = 0; p < GAME_PLAYERS && hit && r->super; p++)
			if (IS_SUPER(done[p])) {
				const uint32_t by = 0x8500u + 0x100u * (unsigned)p;
				if (abs((int16_t)r16(m, obj + 0x22) - (int16_t)r16(m, by + 0x22)) <= 150 && abs((int16_t)r16(m, obj + 0x26) - (int16_t)r16(m, by + 0x26)) <= 40) by_super = p;
			}
		const int flew = jug_of(m, s);
		/* (one the last blow has sent flying runs into the others on its way: that is the game's own small hit, not the blow again) */
		if (by_super >= 0 && flew >= 0 && !((m->mod[MOD_FLY + 4 * flew + 2] >> 1) & 3) && last_blow(m, by_super, done[by_super])) by_super = -1;
		/* a blow of the EX (or of what it brings on), and not another's, nor one the player strikes once it is over */
		bool by_ex = hit && r->super && by_super < 0 && plus_super(m) > 0;
		for (int p = 0; p < GAME_PLAYERS && by_ex; p++) {
			const uint32_t by = 0x8500u + 0x100u * (unsigned)p;
			if (m->ram[by + 0x59] && !(p == plus_super_player(m) && m->ram[by + 0x4e] == 0xb4) &&
				abs((int16_t)r16(m, obj + 0x22) - (int16_t)r16(m, by + 0x22)) <= 130 && abs((int16_t)r16(m, obj + 0x26) - (int16_t)r16(m, by + 0x26)) <= 34) by_ex = false;
		}
		if (hit && (power != 100 || by_super >= 0 || by_ex) && now > 0) {
			const int took = before - now, should = (by_super >= 0 ? super_blow[done[by_super] == NEWMOVE_SUPER8][last_blow(m, by_super, done[by_super])] : by_ex ? EX_BLOW : took) * power / 100;
			now = before - (should < 1 ? 1 : should);
			if (now < 1) {
				/* More than it had left. The game has already begun its reeling from a blow it lived through, so
				 * it is left the last of its health for the next blow to take; but a blow of the super
				 * special attack throws it across the screen, to be finished as it lands. */
				const int sp = by_super >= 0 ? by_super : plus_super_player(m);
				now = sp >= 0 && fly(m, s, obj, 0x8500u + 0x100u * (unsigned)sp, (int16_t)r16(m, obj + 0x22) < (int16_t)r16(m, 0x8522u + 0x100u * (unsigned)sp)) ? 0 : 1;
			}
			w16(m, obj + 0x6e, (uint16_t)now);
		}
		if (hit) dropped += before - now > 40 ? 40 : before - now;
		const int jug = jug_of(m, s);   /* (now: what it has just been finished by may have thrown it) */
		const int how = jug >= 0 ? (m->mod[MOD_FLY + 4 * jug + 2] >> 1) & 3 : 0;   /* JUG_UP, JUG_DOWN: in the air or on the floor by our doing */
		const uint8_t hurt = m->ram[obj + 0x1c];
		const bool reeling = hurt == 0xfe;
		int forced = -1;
		{
			/* An enemy reeling from a hit cannot be hit again for a while (its hurt box is 0xfe then): the game's
			 * combo is timed to that. Ours comes sooner, so while one of our blows is out, those reeling in its
			 * way are given back the hurt box they had: the blow lands, and they reel afresh. So are those we
			 * have put in the air or on the floor (the game's thrown have no hurt box, and lying they are marked
			 * as not to be hit): that is what makes them something to fight. */
			/* (remembered for the first 96 slots only: there is no room for more, and one slot's must never be
			 * taken for another's: a hurt box of another kind's list can stop the game; see hurt_ok) */
			static uint8_t none;
			none = 0;
			uint8_t *own = legacy ? &m->mod[MOD_HURT + s % 96] : s < 96 ? &m->mod[MOD_HURT + s] : &none;
			const bool ours_up = how == JUG_UP || how == JUG_DOWN;
			/* (one the game's own hits have knocked into the air: falling, with no hurt box, in a script of its own) */
			const bool falling = !how && jug < 0 && hurt == 0xff && (m->ram[obj + 0x39] & 0x20) && (int16_t)r16(m, obj + 0x2a) > (int16_t)r16(m, 0x74) + 2;
			if (hurt < 0xfe && !how && !(m->ram[obj + 0x39] & 0x28)) *own = (uint8_t)(hurt + 1);
			else if ((reeling || ours_up || falling) && how != JUG_SPENT && striking && now > 0)
				for (int p = 0; p < GAME_PLAYERS; p++) {
					if (!(striking & (1u << p))) continue;
					const uint32_t by = 0x8500u + 0x100u * (unsigned)p;
					const int dx = (int16_t)r16(m, obj + 0x22) - (int16_t)r16(m, by + 0x22), dy = (int16_t)r16(m, obj + 0x26) - (int16_t)r16(m, by + 0x26);
					const int ahead = (m->ram[by + 0x16] & 2) ? -dx : dx;
					if (ahead < -30 || ahead > 100 || abs(dy) > (how ? 24 : 18)) continue;
					if ((how == JUG_DOWN || falling) && done[p] < 0 && doing[p] >= 0 && doing[p] < NEWMOVE_HITS) {
						/* On the floor it cannot be hit (each of its pictures there says so afresh). As the blow
						 * comes it is taken a dot off the floor again, as one in the air: and so can be. And one
						 * the game's own combo has sent falling is caught as it falls: the longer combo goes on. */
						pop(m, s, obj, p, (m->ram[by + 0x16] & 2) != 0, 3, 0, false);
						break;
					}
					if (falling) continue;
					if (hurt >= 0xfe && legacy) m->ram[obj + 0x1c] = *own ? (uint8_t)(*own - 1) : 0;
					else if (hurt >= 0xfe) {
						const int h = *own && hurt_ok(m, obj, *own - 1) ? *own - 1 : 0;
						if (!hurt_ok(m, obj, h)) break;   /* (none it can use: it is not hit) */
						m->ram[obj + 0x1c] = (uint8_t)h;
					}
					if (how) {
						/* (lying, it is marked as not to be hit; and for a moment after a hit in the air the game
						 * counts it as out of reach: +0x96, and +0x2e the blinking kind) */
						m->ram[obj + 0x39] &= (uint8_t)~0x08;
						w16(m, obj + 0x96, 0);
						w16(m, obj + 0x2e, 0);
					}
					if (late & (1u << p)) {
						/* (the blow has been out its whole time over one it should have hit, and each frame the
						 * enemy's next picture took the hurt box away again first: the hit is given all the same) */
						const int took = 5 * power / 100;
						now = now > took ? now - took : 1;
						w16(m, obj + 0x6e, (uint16_t)now);
						m->ram[by + 0x59] = 0x0f;
						done[p] = doing[p];
						dropped += took;
						forced = p;
					}
					break;
				}
		}
		if (blasting && now > 0) {
			/* the EX special attack's blast: everyone on the screen, away from the player whose it is */
			for (int p = 0; p < GAME_PLAYERS; p++) {
				if (!(blasting & (1u << p))) continue;
				const uint32_t by = 0x8500u + 0x100u * (unsigned)p;
				const int ex = (int16_t)r16(m, obj + 0x22);
				/* (not on the screen; but one the special attack itself has just knocked off it does not get away) */
				const int off = r->super && (m->ram[obj + 0x39] & 0x20) ? 80 : 0;
				if (ex < 88 - edge - off || ex > 424 + edge + off) break;
				/* (one it would finish is finished as it lands, as the game finishes one thrown; one that cannot be
				 * thrown, a boss, is left the last of its health for a blow to take) */
				const bool thrown = fly(m, s, obj, by, ex < (int16_t)r16(m, by + 0x22));
				const int blast = (!r->super ? SUPER_BLAST_DAMAGE : abs(ex - (int16_t)r16(m, by + 0x22)) <= EX_NEAR ? EX_BLAST_NEAR - (m->ram[by + 0x5a] == 3 ? EX_POCKETS : 0) : EX_BLAST_DAMAGE) * power_pct[r->player_power & 3] / 100;
				now = now > blast ? now - blast : thrown ? 0 : 1;
				w16(m, obj + 0x6e, (uint16_t)now);
				break;
			}
		}
		/* What one of our blows does to who it has just hit (the hit itself is the game's: what it took, its
		 * spark, its sound). Those the game can throw are put into its own "thrown" script, and then:
		 *   the launcher, the roll    across the screen
		 *   the rising blow           up, with the player
		 *   a blow in the air         up a little again
		 *   the blow down             into the floor
		 *   the sweep                 off their feet, where they stand
		 *   the blow on the floor     a bounce
		 *   the lift                  up off the floor and a little away
		 * and any other of our hits on one already in the air keeps it there a little longer. */
		if (hit || forced >= 0) {
			int who = forced;
			for (int p = 0; p < GAME_PLAYERS && who < 0; p++) {
				if (done[p] < 0) continue;
				const uint32_t by = 0x8500u + 0x100u * (unsigned)p;
				const int dx = (int16_t)r16(m, obj + 0x22) - (int16_t)r16(m, by + 0x22), dy = (int16_t)r16(m, obj + 0x26) - (int16_t)r16(m, by + 0x26);
				if (abs(dx) <= 130 && abs(dy) <= 34) who = p;
			}
			if (who >= 0) {
				const uint32_t by = 0x8500u + 0x100u * (unsigned)who;
				const bool left = (m->ram[by + 0x16] & 2) != 0;
				const bool flying = (jug >= 0 && !how) || how == JUG_SPENT;
				switch (done[who]) {
				case NEWMOVE_SUPER: case NEWMOVE_SUPER8: if (now > 0 && !last_blow(m, who, done[who])) { if (how) pop(m, s, obj, who, left, 7, 0, true); break; }   /* (its last blow is the one that throws them) */
				/* fall through */
				case NEWMOVE_S3: case NEWMOVE_ROLL: if (how != JUG_SPENT) fly(m, s, obj, by, left); break;   /* (again, if it flew already: the hit took it out of its flight) */
				case NEWMOVE_S1: if (how) pop(m, s, obj, who, left, 9, 0, true); break;
				case NEWMOVE_S2: if (how) pop(m, s, obj, who, left, 7, 0, true); break;
				case NEWMOVE_U1: if (!flying) pop(m, s, obj, who, left, 16, 0, true); break;
				case NEWMOVE_U2: if (!flying) pop(m, s, obj, who, left, how == JUG_UP ? 8 : 14, 0, true); break;
				case NEWMOVE_U3: if (!flying) spike(m, s, obj, who, left); break;
				case NEWMOVE_D1: if (!flying) pop(m, s, obj, who, left, 6, 2, true); break;
				case NEWMOVE_D2: if (!flying) pop(m, s, obj, who, left, 7, 1, true); break;
				case NEWMOVE_D3: if (!flying) pop(m, s, obj, who, left, 12, 4, true); break;
				default: break;
				}
			} else if (hit && jug >= 0 && !how) {
				/* (one thrown across the screen, hit on its way by something else: the game has it now) */
				m->mod[MOD_FLY + 4 * jug] = 0;
			} else if (hit && how == JUG_UP) {
				/* (a hit that is not one of ours, on one we have in the air: the game's own jab, another player's
				 * blow. The game has begun its fall; it is ours still, kept up a little, and the hit counted) */
				const int p = (m->mod[MOD_FLY + 4 * jug + 2] >> 4) & 3;
				pop(m, s, obj, p, (m->mod[MOD_FLY + 4 * jug + 2] & 1) != 0, 6, 0, true);
			}
		}
		if (swinging && reeling && now > 0 && jug < 0)
			/* one the launcher's blow reaches that is reeling from a hit before (those take no hit: their hurt box
			 * is 0xfe) is thrown all the same */
			for (int p = 0; p < GAME_PLAYERS; p++) {
				if (!(swinging & (1u << p))) continue;
				const uint32_t by = 0x8500u + 0x100u * (unsigned)p;
				const bool left = (m->ram[by + 0x16] & 2) != 0;
				const int dx = (int16_t)r16(m, obj + 0x22) - (int16_t)r16(m, by + 0x22), dy = (int16_t)r16(m, obj + 0x26) - (int16_t)r16(m, by + 0x26);
				const int ahead = left ? -dx : dx;
				if (ahead < -16 || ahead > 90 || abs(dy) > 18) continue;
				fly(m, s, obj, by, left);
				break;
			}
		/* The last blow of a Super leaves nobody in front of it standing: one that has shaken off the blow before and steps away
		 * (no blow can hit it for that moment), or that guards, is thrown as it ends all the same. */
		for (int p = 0; p < GAME_PLAYERS && now > 0 && ending && m->ram[obj + 0x5a] < FIRST_ODD && jug_of(m, s) < 0; p++) {
			if (!(ending & (1u << p))) continue;
			const uint32_t by = 0x8500u + 0x100u * (unsigned)p;
			const bool left = (m->ram[by + 0x16] & 2) != 0;
			const int dx = (int16_t)r16(m, obj + 0x22) - (int16_t)r16(m, by + 0x22), ahead = left ? -dx : dx;
			if (ahead < -10 || ahead > 80 || abs((int16_t)r16(m, obj + 0x26) - (int16_t)r16(m, by + 0x26)) > 18) continue;
			if (!fly(m, s, obj, by, left)) continue;
			const int took = super_blow[doing[p] == NEWMOVE_SUPER8][1] * power / 100;
			now = now > took ? now - took : 0;
			w16(m, obj + 0x6e, (uint16_t)now);
			dropped += took;
			break;
		}
		/* one in front of a player's Super stays for it: come to between two of its blows, it only stands (its count to its next
		 * move is kept from running out) */
		for (int p = 0; p < GAME_PLAYERS && now > 0 && m->ram[obj + 0x5a] < FIRST_BOSS; p++) {
			const uint32_t by = 0x8500u + 0x100u * (unsigned)p;
			if (!IS_SUPER(doing[p]) || last_blow(m, p, doing[p])) continue;
			const int dx = (int16_t)r16(m, obj + 0x22) - (int16_t)r16(m, by + 0x22), ahead = (m->ram[by + 0x16] & 2) ? -dx : dx;
			if (ahead > -10 && ahead < 70 && abs((int16_t)r16(m, obj + 0x26) - (int16_t)r16(m, by + 0x26)) <= 16 && m->ram[obj + 0x47] < 8) m->ram[obj + 0x47] = 8;
		}
		slot[0] = (uint8_t)now;
		slot[1] = (uint8_t)(now >> 8);
		if (r->enemy_haste && m->ram[obj + 0x47] > 1 && (r->enemy_haste >= 2 || odd)) m->ram[obj + 0x47]--;
	}
	/* those in the air by our doing. Thrown across the screen: across the floor at our speed, the way the player
	 * faced (the throw's own is a short one, and the way it goes is the thrower's business). Up: where our own
	 * count of its rise and fall puts it (the game's is held still), and while the player who put it there is
	 * fighting in the air, in front of that player; when it comes down it is let go, and the game lands it. Down:
	 * nothing but the count of how long it can still be hit. */
	{
		const int floor = (int16_t)r16(m, 0x74);
		for (int k = 0; k < FLY_SLOTS; k++) {
			uint8_t *e = &m->mod[MOD_FLY + 4 * k];
			if (!e[0]) continue;
			const uint32_t obj = 0x0300u + 0x100u * (unsigned)(e[0] - 1);
			const int how = (e[2] >> 1) & 3;
			const bool gone = r16(m, obj) != ACTOR_CODE_OFF || r16(m, obj + 2) != ACTOR_CODE_SEG;
			if (gone) { e[0] = 0; continue; }
			if (!how) {
				const bool landed = e[1] < FLY_FRAMES - 14 && (int16_t)r16(m, obj + 0x2a) <= floor + 6;
				if (landed || !--e[1]) { e[0] = 0; continue; }
				w16(m, obj + 0x5e, (uint16_t)((e[2] & 1) ? -FLY_SPEED : FLY_SPEED));
			} else if (how == JUG_UP) {
				const int p = (e[2] >> 4) & 3;
				const uint32_t by = 0x8500u + 0x100u * (unsigned)p;
				int vz = (int8_t)m->mod[MOD_JVZ + k], h = e[3] + vz, x = (int16_t)r16(m, obj + 0x22), y = (int16_t)r16(m, obj + 0x26);
				if (--vz < -20) vz = -20;
				if (doing[p] >= NEWMOVE_U1 && doing[p] <= NEWMOVE_U3) {
					const int reach = r->super ? JUG_REACH_NOW : JUG_REACH;
					const int tx = (int16_t)r16(m, by + 0x22) + ((m->ram[by + 0x16] & 2) ? -reach : reach), ty = (int16_t)r16(m, by + 0x26);
					x += tx > x + 3 ? 3 : tx < x - 3 ? -3 : tx - x;
					y += ty > y ? 1 : ty < y ? -1 : 0;
					if (h < 60 && vz < 0 && doing[p] != NEWMOVE_U3) { h = 60; vz = 0; }   /* (it does not sink under the fight, */
					if (h > 116 && vz > 0) vz = 0;                                          /*  nor rise out of it) */
				} else {
					const int vx = (int8_t)m->mod[MOD_JVX + k], step = (vx + (int)(m->ram[0x14] & 3)) >> 2;   /* (quarter dots: the odd ones by the frame) */
					x += (e[2] & 1) ? -step : step;
					if (h > 150 && vz > 0) vz = 0;   /* (hit after hit from below, it goes no higher than this) */
				}
				if (x < 96 - edge) x = 96 - edge;
				if (x > 416 + edge) x = 416 + edge;
				w16(m, obj + 0x22, (uint16_t)x);
				w16(m, obj + 0x26, (uint16_t)y);
				w16(m, obj + 0x5e, 0);
				if (h <= 0 || !--e[1]) {
					/* down: on the floor's edge and falling, for the game to land */
					w16(m, obj + 0x2a, (uint16_t)(floor + (h > 0 ? h / 2 : 1)));
					w16(m, obj + 0x4c, (uint16_t)-0x100);
					e[2] = (uint8_t)((e[2] & ~6) | (JUG_DOWN << 1));
					e[1] = JUG_FLOOR_FRAMES;
					continue;
				}
				if (h > 250) h = 250;
				e[3] = (uint8_t)h;
				m->mod[MOD_JVZ + k] = (uint8_t)(int8_t)vz;
				w16(m, obj + 0x2a, (uint16_t)(floor + h / 2));
				w16(m, obj + 0x4c, 0x66);   /* (what the game takes off each frame: it stays where it is put) */
			} else if (how == JUG_SPENT) {
				if (!--e[1] || (e[1] < 230 && m->ram[obj + 0x1c] < 0xfe && !(m->ram[obj + 0x39] & 0x28))) { e[0] = 0; continue; }   /* (time is up, or it is on its feet) */
				w16(m, obj + 0x96, 2);   /* (the game's own count of frames in which nothing can hit it) */
			} else {
				if (!--e[1] || (m->ram[obj + 0x1c] < 0xfe && !(m->ram[obj + 0x39] & 0x28))) { e[0] = 0; continue; }   /* (time is up, or it is on its feet) */
				/* (the game bounces one it has landed as high as a thrown one: here it has only been tripped) */
				if ((int16_t)r16(m, obj + 0x4c) > 0x1c0) w16(m, obj + 0x4c, 0x1c0);
			}
		}
	}
	/* the super bar: for what the hits took this frame, to each player whose hit has just landed */
	if (r->moves && dropped)
		for (int p = 0; p < GAME_PLAYERS; p++) {
			if (!(gaining & (1u << p))) continue;
			const int low = (int8_t)m->ram[(0x8300 + 0x80 * p + 0x39) & 0xffff] <= LOW_HEALTH;
			int bar = m->mod[MOD_BAR + p] + (dropped + 3) / 2 * (low ? 2 : 1);
			m->mod[MOD_BAR + p] = (uint8_t)(bar > PLUS_BAR_FULL ? PLUS_BAR_FULL : bar);
		}
	m->mod[MOD_READY] = 1;
}

/* ---- turbo ---------------------------------------------------------------------------------------- */
int plus_frames(const PlusRules *r, uint32_t tick)
{
	if (!r->on) return 1;
	switch (r->turbo) {
	case 1: return tick % 8 == 7 ? 2 : 1;    /* 9 to 8 */
	case 2: return tick % 4 == 3 ? 2 : 1;    /* 5 to 4 */
	case 3: return tick % 2 == 1 ? 2 : 1;    /* 3 to 2 */
	default: return 1;
	}
}

/* (how much faster the game goes; its sound does not: see plus_install) */
double plus_speed(const PlusRules *r)
{
	static const double s[4] = { 1.0, 1.125, 1.25, 1.5 };
	return r->on ? s[r->turbo & 3] : 1.0;
}
