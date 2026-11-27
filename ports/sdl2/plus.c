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
 *   desperation move, forward and special the roll a player comes back
 *   into the game with, each for the health the desperation move costs;
 *   special held with a full super bar is the super desperation. A script
 *   is started as the game starts one: its offset into the object's +0x30,
 *   and the picture timer and loop count cleared.
 * - The boss rush: of each stage only its last scene is played, the one its
 *   boss waits at the end of (while the map is shown, the number of the
 *   scene to come is changed to it); the pirates on the way there have a
 *   quarter of their health, the bosses half as much again.
 * - (Switched off for now, RALLY_ON.) The team move, the rally: two, three or four players who stand close
 *   and press attack and jump together within a fifth of a second of each
 *   other all go into their desperation moves at once, are given some health back, and for four
 *   seconds every hit of the players takes half as much again for each
 *   player beyond the first who joined.
 *
 * What Plus must remember from one frame to the next is kept in the board's
 * `mod` bytes, which are saved and restored with the rest of the machine
 * (save states, rewinding, and the rollbacks of an online game).
 */
#include "plus.h"
#include "game.h"
#include "plus_art.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

static uint8_t program[0x100000];   /* the private copy */

/* ---- the options --------------------------------------------------------------------------------- */
static const int choices[PLUS_OPTIONS] = { 4, 4, 3, 3, 4, 2, 2 };
static const int health_pct[4] = { 100, 150, 200, 300 };
static const int damage_pct[3] = { 100, 150, 200 };
static const int power_pct[4] = { 100, 125, 150, 75 };

static uint8_t *field(PlusRules *r, int option)
{
	switch (option) {
	case PLUS_TURBO: return &r->turbo;
	case PLUS_ENEMY_HEALTH: return &r->enemy_health;
	case PLUS_ENEMY_DAMAGE: return &r->enemy_damage;
	case PLUS_ENEMY_HASTE: return &r->enemy_haste;
	case PLUS_PLAYER_POWER: return &r->player_power;
	case PLUS_MOVES: return &r->moves;
	default: return &r->boss_rush;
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
}

void plus_clamp(PlusRules *r)
{
	r->on = r->on ? 1 : 0;
	for (int o = 0; o < PLUS_OPTIONS; o++) {
		uint8_t *f = field(r, o);
		if (*f >= choices[o]) *f = 0;
	}
	r->team = 0;   /* (the team move, the rally, is switched off for now: see plus_frame) */
	memset(r->reserved, 0, sizeof(r->reserved));
}

const char *plus_option_name(int option)
{
	static const char *names[PLUS_OPTIONS] = { "Game Speed", "Enemy Health", "Enemy Damage", "Enemy Haste", "Player Power", "New Moves", "Stages" };
	return names[option];
}

const char *plus_option_value(const PlusRules *r, int option)
{
	static const char *turbo[4] = { "Normal", "Turbo 1 (+12%)", "Turbo 2 (+25%)", "Turbo 3 (+50%)" };
	static const char *pct[4] = { "100%", "150%", "200%", "300%" };
	static const char *haste[3] = { "Normal", "Quick", "Relentless" };
	static const char *power[4] = { "100%", "125%", "150%", "75%" };
	const int v = *field((PlusRules *)r, option);
	switch (option) {
	case PLUS_TURBO: return turbo[v];
	case PLUS_ENEMY_HEALTH: return pct[v];
	case PLUS_ENEMY_DAMAGE: return pct[v];
	case PLUS_ENEMY_HASTE: return haste[v];
	case PLUS_PLAYER_POWER: return power[v];
	case PLUS_BOSS_RUSH: return v ? "Boss Rush" : "The Game's";
	default: return v ? "On" : "Off";
	}
}

const char *plus_option_help(int option)
{
	static const char *help[PLUS_OPTIONS] = {
		"The whole game runs faster: everyone moves, hits and reacts sooner.",
		"How much the pirates and the bosses can take.",
		"How much each of their hits takes from you.",
		"How long they stand about before they make their next move.",
		"How much each of your hits takes from them.",
		"Hold forward at the combo's end: three more hits and a launcher. Special: desperation; forward + Special: the roll; hold Special with a full bar: super.",
		"The game's own stages, or the bosses one after another.",
	};
	return help[option];
}

void plus_option_step(PlusRules *r, int option, int dir)
{
	uint8_t *f = field(r, option);
	*f = (uint8_t)((*f + (dir < 0 ? choices[option] - 1 : 1)) % choices[option]);
}

void plus_summary(const PlusRules *r, char *out, size_t n)
{
	if (!r->on) { snprintf(out, n, "Arcade: the game as it was"); return; }
	size_t k = (size_t)snprintf(out, n, "Plus");
	for (int o = 0; o < PLUS_OPTIONS && k < n; o++) {
		if (!*field((PlusRules *)r, o)) continue;
		if (o == PLUS_MOVES) k += (size_t)snprintf(out + k, n - k, ", new moves");
		else if (o == PLUS_BOSS_RUSH) k += (size_t)snprintf(out + k, n - k, ", boss rush");
		else if (o == PLUS_TURBO) k += (size_t)snprintf(out + k, n - k, ", turbo %d", r->turbo);
		else k += (size_t)snprintf(out + k, n - k, ", %s %s", plus_option_name(o), plus_option_value(r, o));
	}
}

/* ---- the program the rules make ------------------------------------------------------------------ */
static uint16_t rd16(const uint8_t *p, uint32_t a) { return (uint16_t)(p[a] | (p[a + 1] << 8)); }
static void wr16(uint8_t *p, uint32_t a, uint16_t v) { p[a] = (uint8_t)v; p[a + 1] = (uint8_t)(v >> 8); }
static uint32_t far_at(const uint8_t *p, uint32_t a) { return ((uint32_t)rd16(p, a + 2) << 4) + rd16(p, a); }

#define ENEMY_KINDS 37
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
static uint16_t thrown_seg[16], thrown_off[16];
static int n_thrown;
static void find_thrown(const uint8_t *rom)
{
	static const uint8_t calls[10] = { 0xfc, 0x86, 0xd8, 0x40, 0x00, 0xfc, 0x1b, 0xd8, 0x40, 0x00 };
	n_thrown = 0;
	for (uint32_t a = 0x40400; a + 10 < 0xc0000 && n_thrown < 16; a++) {
		if (memcmp(&rom[a], calls, 10)) continue;
		const uint32_t start = rom[a - 5] == 0xfe && rom[a - 4] == 0x44 && rom[a - 3] == 0 ? a - 5 : a;   /* (with the setting of its table for the air before them) */
		const uint32_t base = (start - 0x400) & 0xf0000;
		thrown_seg[n_thrown] = (uint16_t)((base >> 4) | 0x40);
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
			if (rd16(rom, e) == 0xc7b8 && rd16(rom, e + 2) == 0x0040 && rd16(rom, e + 4) >= 14) { heavy_script[ch] = rd16(rom, e + 12); break; }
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

void plus_install(M92 *m, const uint8_t *rom, const PlusRules *r)
{
	memset(m->mod, 0, sizeof(m->mod));
	if (!r->on) { plus_art_reset(); m92_set_program(m, rom); return; }
	memcpy(program, rom, sizeof(program));
	if (r->enemy_health) scale_enemy_health(program, rom, health_pct[r->enemy_health & 3]);
	if (r->boss_rush) rush_health(program, rom);
	plus_art_reset();
	if (r->moves) {
		const unsigned used = FREE_FROM;   /* (the game's combo is left as it is) */
		(void)extend_combos;
		find_special_scripts(rom);
		plus_art_build(m, program, rom, used, FREE_TO, heavy_script, flurry_script);
		(void)find_combo_steps;
		find_thrown(rom);
		if (getenv("HOOK_PLUS_DEBUG"))
			for (int ch = 0; ch < 5; ch++)
				fprintf(stderr, "plus: character %d: heavy %04x, flurry %04x, combo table %04x:%04x\n", ch, heavy_script[ch], flurry_script[ch],
					rd16(program, COMBO_TABLES + 4u * (unsigned)ch + 2), rd16(program, COMBO_TABLES + 4u * (unsigned)ch));
	}
	m92_set_program(m, program);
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
#define MOD_BUF 24              /* [24..27] frames the roll's press (special with the stick to a side) is still remembered */
#define MOD_BUFMOVE 28          /* [28..31] bit 4: it was to the right */
#define MOD_JUMP 36             /* [36..39] each player's jump button the frame before ([8..11]: the attack button) */
#define MOD_AGE 48              /* [48..51] frames since the player last stood or walked */
#define MOD_MINE 52             /* [52..55] frames one of our moves has been going (so that it is seen before it is cut short) */
#define MOD_BAR 60              /* [60..63] the super bar */
#define MOD_SUPER 64            /* [64..67] frames of a super desperation still to run */
#define MOD_BOTH 68             /* [68..71] frames attack and jump have been held together */
#define MOD_PAID 72             /* [72..75] the roll going on has taken its health */
#define MOD_CHAIN 76            /* [76..79] hits of the game's combo landed in the chain so far ([80..83]: one had landed the frame before; [84..87]: frames standing) */
#define MOD_LANDED 80
#define MOD_IDLE 84
#define MOD_FLY 0x60            /* [0x60..0x7f] enemies launched, to be carried across the screen: slot + 1, frames left, 1 if to the left, spare */
#define MOD_CBUF 0x8c           /* [0x8c..0x8f] frames a press of attack with forward held at the combo's last hit is still remembered */
#define MOD_HURT 0xa0            /* [0xa0..0xff] each enemy's own hurt box, as last seen when it could be hit (+1; by slot, 96 of them) */
#define MOD_ABUF 0x90           /* [0x90..0x93] frames a press of attack during our hits is still remembered */
#define FLY_SLOTS 8
#define FLY_FRAMES 64
#define FLY_SPEED 0x600         /* 256ths of a dot a frame */
#define HEAVY_WAIT 40
#define BUFFER_FRAMES 14
#define HOLD_FRAMES 14          /* special held this long into the desperation move, with the bar full: the super */
#define MOVE_COST 9             /* what the desperation move takes when it hits, and so the roll */
#define MOVE_FLOOR 3            /* ... but never to below this; at this or under, neither can be begun */
static const uint8_t seen_after[NEWMOVE_COUNT] = { 7, 10, 9, 255, 255 };   /* frames before one of our hits can be cut short: it has been shown */
#define SUPER_BLAST_AT 26        /* frames into the super desperation at which everyone on the screen is thrown */
#define SUPER_BLAST_DAMAGE 14
#define LOW_HEALTH 14           /* at or under this (of 50) the bar builds twice as fast */
#define RALLY_ON 0              /* the team move is switched off for now (as it stood it made little sense: each who joined only did a desperation move) */
#define RALLY_WINDOW 12
#define RALLY_FRAMES 240
#define RALLY_REACH_X 96
#define RALLY_REACH_Y 32

int plus_bar(const M92 *m, int player) { return player >= 0 && player < GAME_PLAYERS ? m->mod[MOD_BAR + player] : 0; }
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

int plus_rally(const M92 *m, int *players)
{
	if (players) *players = m->mod[MOD_RALLY_N];
	return m->mod[MOD_RALLY];
}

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
	memset(&m->ram[obj + 0x3a], 0, 6);   /* standing still */
}
/* an enemy thrown, as if `by` (a player's object) had picked it up and thrown it; false: not one that can be */
static bool launch(M92 *m, uint32_t obj, uint32_t by)
{
	const uint16_t seg = (uint16_t)(m->ram[obj + 0x32] | (m->ram[obj + 0x33] << 8)), off = (uint16_t)(m->ram[obj + 0x30] | (m->ram[obj + 0x31] << 8));
	int best = -1, nearest = 0x2000;
	for (int i = 0; i < n_thrown; i++) {
		const int d = abs((int)thrown_off[i] - (int)off);
		if (thrown_seg[i] == seg && d < nearest) { nearest = d; best = i; }   /* (its own kind's: the one among its scripts) */
	}
	if (best < 0) return false;
	m->ram[obj + 0x6a] = (uint8_t)by;
	m->ram[obj + 0x6b] = (uint8_t)(by >> 8);
	start_script(m, obj, thrown_off[best]);
	return true;
}
#define MOD_ENEMY 0x100
#define ACTOR_CODE_OFF 0x8fe2
#define ACTOR_CODE_SEG 0x0040

static inline uint16_t r16(const M92 *m, uint32_t a) { return (uint16_t)(m->ram[a & 0xffff] | (m->ram[(a + 1) & 0xffff] << 8)); }
static inline void w16(M92 *m, uint32_t a, uint16_t v) { m->ram[a & 0xffff] = (uint8_t)v; m->ram[(a + 1) & 0xffff] = (uint8_t)(v >> 8); }

void plus_frame(M92 *m, const PlusRules *r)
{
	if (!r->on) return;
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
	 *   the longer combo   forward held as attack is pressed at the combo's last hit before its ending: in
	 *                      place of the game's ending, S1 (a hop and a kick); attack again as that lands, S2
	 *                      (down on them from above); and again, S3, the launcher: who it hits is thrown
	 *                      across the screen, knocking over who is in the way
	 *   special            the game's desperation move, as ever: it takes health when it hits, and cannot
	 *                      be begun without health to spare
	 *   forward + special  the roll (the move a player comes back into the game with): the same price,
	 *                      the same rule; standing, or as any hit lands
	 *   special held       with the super bar full (it builds as hits land, twice as fast when health is
	 *                      low): the desperation move becomes the super desperation, and the bar is spent:
	 *                      everyone on the screen thrown outward, hits three times as hard while it lasts
	 *
	 * Presses are remembered for a moment (made a little before a hit lands, they still count), and the
	 * buttons are read as the board is given them this frame (the game reads them a frame later). */
	unsigned launching = 0, swinging = 0, gaining = 0, blasting = 0, striking = 0, late = 0;
	if (r->moves) {
		const int floor = (int16_t)r16(m, 0x74);
		for (int p = 0; p < GAME_PLAYERS; p++) {
			const uint8_t pad = (uint8_t)~((p < 2 ? m->in.p1_p2 : m->in.p3_p4) >> (8 * (p & 1)));   /* bit 0 right, 1 left, 2 down, 3 up, 6 jump, 7 attack */
			const bool a_held = (pad & 0x80) != 0, j_held = (pad & 0x40) != 0;
			const bool a_pressed = a_held && !m->mod[MOD_THIRD + p], j_pressed = j_held && !m->mod[MOD_JUMP + p];
			m->mod[MOD_THIRD + p] = a_held;
			m->mod[MOD_JUMP + p] = j_held;
			m->mod[MOD_BOTH + p] = (uint8_t)(a_held && j_held ? (m->mod[MOD_BOTH + p] < 255 ? m->mod[MOD_BOTH + p] + 1 : 255) : 0);
			if (m->mod[MOD_WAIT + p]) m->mod[MOD_WAIT + p]--;
			if (m->mod[MOD_PRESS + p]) m->mod[MOD_PRESS + p]--;
			if (!(in & (1 << p))) { m->mod[MOD_BUF + p] = m->mod[MOD_CBUF + p] = m->mod[MOD_ABUF + p] = m->mod[MOD_SUPER + p] = 0; continue; }
			const uint32_t obj = 0x8500u + 0x100u * (unsigned)p;
			const int state = m->ram[obj + 0x4e];
			m->mod[MOD_AGE + p] = (uint8_t)(state <= 1 ? 0 : (m->mod[MOD_AGE + p] < 255 ? m->mod[MOD_AGE + p] + 1 : 255));
			const bool fresh = state <= 1 || m->mod[MOD_AGE + p] <= 4;   /* standing, or only just not (the first of two buttons began something) */
			uint8_t *st = &m->ram[(0x8300 + 0x80 * p) & 0xffff];
			const int ch = m->ram[obj + 0x5a], health = (int8_t)st[0x39];
			const bool forward = (pad & ((m->ram[obj + 0x16] & 2) ? 2 : 1)) != 0;   /* the stick, the way the player faces */
			/* the super desperation: the desperation move is going, special has been held since it began, the bar is full */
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
				if (m->mod[MOD_SUPER + p] == PLUS_SUPER_FRAMES - SUPER_BLAST_AT) blasting |= 1u << p;
			}
			const bool can = ch <= 4 && health > 0 && (int16_t)r16(m, obj + 0x2a) == floor &&
				r16(m, obj + 0x32) == 0x3040 && !r16(m, obj + 0x40) && !m->ram[obj + 0x6d];   /* (not held, thrown or being hit) */
			const int mine = can ? plus_art_which(ch, r16(m, obj + 0x30)) : -1;
			m->mod[MOD_MINE + p] = (uint8_t)(mine < 0 ? 0 : (m->mod[MOD_MINE + p] < 255 ? m->mod[MOD_MINE + p] + 1 : 255));
			const bool landed = m->ram[obj + 0x59] != 0;
			const bool weak = mine < 0 && state >= 0xa0 && state <= 0xaf;   /* a hit of the game's combo */
			const bool ours = mine >= NEWMOVE_S1 && mine <= NEWMOVE_S3;
			const bool seen = ours && m->mod[MOD_MINE + p] >= seen_after[mine];
			const bool hit_of_ours = landed && (weak || seen);
			/* the roll takes its health as the desperation move does: when it hits, and never the last of it */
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
			if (landed && (mine == NEWMOVE_S3 || mine == NEWMOVE_ROLL)) launching |= 1u << p;
			if (mine == NEWMOVE_S3 && m->mod[MOD_MINE + p] >= 7 && m->mod[MOD_MINE + p] <= 14) swinging |= 1u << p;   /* the launcher's blow is out */
			{
				/* one of our blows is out (the frames its box is there): those in its way who are reeling can be hit by it */
				static const uint8_t from[NEWMOVE_COUNT] = { 1, 6, 5, 0, 255 }, to[NEWMOVE_COUNT] = { 8, 14, 14, 255, 0 };
				if (mine >= 0 && m->mod[MOD_MINE + p] >= from[mine] && m->mod[MOD_MINE + p] <= to[mine]) striking |= 1u << p;
				/* (its last frame, and it has not landed: see below) */
				if ((mine == NEWMOVE_S1 || mine == NEWMOVE_S2) && m->mod[MOD_MINE + p] == to[mine] && !landed) late |= 1u << p;
			}
			if (landed && state >= 0xa0 && mine != NEWMOVE_ROLL && !m->mod[MOD_SUPER + p]) gaining |= 1u << p;
			const bool both = a_held && j_held && (a_pressed || j_pressed);
			if (both && (pad & 3)) {
				m->mod[MOD_BUF + p] = BUFFER_FRAMES;
				m->mod[MOD_BUFMOVE + p] = pad & 1 ? 0x10 : 0;
			} else if (a_pressed && !j_held) {
				/* (forward and attack counts at the combo's last hit only: as it is out, or once it has landed) */
				if (forward && weak && m->mod[MOD_CHAIN + p] + (landed ? 0 : 1) >= need) m->mod[MOD_CBUF + p] = BUFFER_FRAMES;
				if (ours) m->mod[MOD_ABUF + p] = BUFFER_FRAMES;
			}
			if (both && fresh && !(pad & 3)) m->mod[MOD_PRESS + p] = RALLY_WINDOW;
			int move = -1;
			if (m->mod[MOD_BUF + p]) {
				m->mod[MOD_BUF + p]--;
				if (can && health > MOVE_FLOOR && (hit_of_ours || (fresh && !m->mod[MOD_WAIT + p]))) {
					if (!hit_of_ours) m->mod[MOD_WAIT + p] = HEAVY_WAIT;   /* (standing: a short wait before the next) */
					move = NEWMOVE_ROLL;
					m->mod[MOD_BUF + p] = 0;
				}
			}
			if (move < 0 && m->mod[MOD_CBUF + p]) {
				m->mod[MOD_CBUF + p]--;
				if (can && weak && landed && m->mod[MOD_CHAIN + p] >= need) { move = NEWMOVE_S1; m->mod[MOD_CBUF + p] = 0; }
			}
			if (move < 0 && m->mod[MOD_ABUF + p]) {
				m->mod[MOD_ABUF + p]--;
				if (can && ours && seen && landed && mine < NEWMOVE_S3) { move = mine + 1; m->mod[MOD_ABUF + p] = 0; }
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
					if (ch <= 4 && (spin || flurry_script[ch]) && (int8_t)st[0x39] > 0) start_script(m, obj, spin ? spin : flurry_script[ch]);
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
	const int power = power_pct[r->player_power & 3] + (m->mod[MOD_RALLY] ? 50 * (m->mod[MOD_RALLY_N] - 1) : 0) + (plus_super(m) ? 200 : 0);
	int dropped = 0;
	for (int s = 0; s < 0x80; s++) {
		const uint32_t obj = 0x0300u + 0x100u * (unsigned)s;
		uint8_t *slot = &m->mod[MOD_ENEMY + 2 * s];
		if (r16(m, obj) != ACTOR_CODE_OFF || r16(m, obj + 2) != ACTOR_CODE_SEG || m->ram[obj + 0x5a] >= ENEMY_KINDS) { slot[0] = slot[1] = 0; continue; }
		int now = (int16_t)r16(m, obj + 0x6e), before = (int16_t)(slot[0] | (slot[1] << 8));
		const bool hit = ready && now < before;
		if (hit && power != 100 && now > 0) {
			const int took = before - now, should = took * power / 100;
			now = before - (should < 1 ? 1 : should);
			if (now < 1) now = 1;
			w16(m, obj + 0x6e, (uint16_t)now);
		}
		if (hit) dropped += before - now > 40 ? 40 : before - now;
		bool reeling = false;
		{
			/* An enemy reeling from a hit cannot be hit again for a while (its hurt box is 0xfe then): the game's
			 * combo is timed to that. Ours comes sooner, so while one of our blows is out, those reeling in its
			 * way are given back the hurt box they had: the blow lands, and they reel afresh. */
			uint8_t *own = &m->mod[MOD_HURT + s % 96];
			const uint8_t hurt = m->ram[obj + 0x1c];
			reeling = hurt == 0xfe;
			if (hurt < 0xfe) *own = (uint8_t)(hurt + 1);
			else if (reeling && striking && now > 0)
				for (int p = 0; p < GAME_PLAYERS; p++) {
					if (!(striking & (1u << p))) continue;
					const uint32_t by = 0x8500u + 0x100u * (unsigned)p;
					const int dx = (int16_t)r16(m, obj + 0x22) - (int16_t)r16(m, by + 0x22), dy = (int16_t)r16(m, obj + 0x26) - (int16_t)r16(m, by + 0x26);
					const int ahead = (m->ram[by + 0x16] & 2) ? -dx : dx;
					if (ahead < -30 || ahead > 100 || abs(dy) > 18) continue;
					m->ram[obj + 0x1c] = *own ? (uint8_t)(*own - 1) : 0;
					if (late & (1u << p)) {
						/* (the blow has been out its whole time over one it should have hit, and each frame the
						 * enemy's next picture took the hurt box away again first: the hit is given all the same) */
						now = now > 5 ? now - 5 : 1;
						w16(m, obj + 0x6e, (uint16_t)now);
						m->ram[by + 0x59] = 0x0f;
					}
					break;
				}
		}
		if (blasting && now > 0) {
			/* the super desperation's blast: everyone on the screen, away from the player whose it is */
			for (int p = 0; p < GAME_PLAYERS; p++) {
				if (!(blasting & (1u << p))) continue;
				const uint32_t by = 0x8500u + 0x100u * (unsigned)p;
				const int ex = (int16_t)r16(m, obj + 0x22);
				if (ex < 88 || ex > 424) break;   /* (not on the screen) */
				now = now > SUPER_BLAST_DAMAGE ? now - SUPER_BLAST_DAMAGE : 1;
				w16(m, obj + 0x6e, (uint16_t)now);
				if (launch(m, obj, by))
					for (int k = 0; k < FLY_SLOTS; k++) {
						uint8_t *e = &m->mod[MOD_FLY + 4 * k];
						if (e[0] && e[0] != s + 1) continue;
						e[0] = (uint8_t)(s + 1);
						e[1] = FLY_FRAMES;
						e[2] = ex < (int16_t)r16(m, by + 0x22);
						break;
					}
				break;
			}
		}
		if (launching || swinging) {   /* (one the blow has finished is thrown all the same: it ends where it lands) */
			/* hit by the launcher (or the roll) of a player near it: thrown, by that player. So is one the
			 * launcher's blow reaches that is reeling from a hit before (those take no hit: their hurt box is 0xfe) */
			bool flying = false;
			for (int k = 0; k < FLY_SLOTS; k++) if (m->mod[MOD_FLY + 4 * k] == s + 1) flying = true;
			for (int p = 0; p < GAME_PLAYERS && !flying; p++) {
				const uint32_t by = 0x8500u + 0x100u * (unsigned)p;
				const bool left = (m->ram[by + 0x16] & 2) != 0;
				const int dx = (int16_t)r16(m, obj + 0x22) - (int16_t)r16(m, by + 0x22), dy = (int16_t)r16(m, obj + 0x26) - (int16_t)r16(m, by + 0x26);
				const int ahead = left ? -dx : dx;
				const bool struck = hit && (launching & (1u << p)) && abs(dx) <= 130 && abs(dy) <= 34;
				const bool reached = now > 0 && (swinging & (1u << p)) && reeling && ahead >= -16 && ahead <= 90 && abs(dy) <= 18;
				if (!struck && !reached) continue;
				if (launch(m, obj, by))
					for (int k = 0; k < FLY_SLOTS; k++) {
						uint8_t *e = &m->mod[MOD_FLY + 4 * k];
						if (e[0]) continue;
						e[0] = (uint8_t)(s + 1);
						e[1] = FLY_FRAMES;
						e[2] = left;   /* the way the player faces */
						break;
					}
				break;
			}
		}
		slot[0] = (uint8_t)now;
		slot[1] = (uint8_t)(now >> 8);
		if (r->enemy_haste && m->ram[obj + 0x47] > 1 && (r->enemy_haste >= 2 || odd)) m->ram[obj + 0x47]--;
	}
	/* those launched: while they are in the air, across the floor at our speed, the way the player faced (the
	 * throw's own is a short one, and the way it goes is the thrower's business) */
	for (int k = 0; k < FLY_SLOTS; k++) {
		uint8_t *e = &m->mod[MOD_FLY + 4 * k];
		if (!e[0]) continue;
		const uint32_t obj = 0x0300u + 0x100u * (unsigned)(e[0] - 1);
		const bool gone = r16(m, obj) != ACTOR_CODE_OFF || r16(m, obj + 2) != ACTOR_CODE_SEG;
		const bool landed = e[1] < FLY_FRAMES - 14 && (int16_t)r16(m, obj + 0x2a) <= (int16_t)r16(m, 0x74) + 6;
		if (gone || landed || !--e[1]) { e[0] = 0; continue; }
		w16(m, obj + 0x5e, (uint16_t)(e[2] ? -FLY_SPEED : FLY_SPEED));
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

double plus_speed(const PlusRules *r)
{
	static const double s[4] = { 1.0, 1.125, 1.25, 1.5 };
	return r->on ? s[r->turbo & 3] : 1.0;
}
