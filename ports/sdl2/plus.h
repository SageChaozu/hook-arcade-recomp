/*
 * plus.h - "Plus": the same game with its rules changed. Nothing of the
 * program's code is altered: Plus works on a private copy of the program ROM
 * (the tables and scripts the game reads) and on the game's memory between
 * frames, the same way on every machine, so it plays back in replays and
 * online as the arcade game does.
 */
#ifndef HOOK_PLUS_H
#define HOOK_PLUS_H
#include <stdint.h>
#include <stdbool.h>
#include "m92/m92.h"

/* the rules of a game: 16 bytes, kept in replays and sent to everyone online */
typedef struct PlusRules {
	uint8_t on;             /* 0: the arcade game as it was (the rest is ignored) */
	uint8_t turbo;          /* the whole game's speed: 0 normal, 1-3 faster */
	uint8_t enemy_health;   /* 0 as in the arcade, 1-3 more */
	uint8_t enemy_damage;   /* what their hits take: 0 as in the arcade, 1-2 more */
	uint8_t enemy_haste;    /* how soon they make up their minds: 0 as in the arcade, 1-2 sooner */
	uint8_t player_power;   /* what the players' hits take: 0 as in the arcade, 1-2 more, 3 less */
	uint8_t moves : 3;      /* 1: the new moves and longer combos */
	uint8_t super : 1;      /* 1 (0.7.0): the third button is the Super, a move of its own paid from the super bar, and the EX Special
	                         * Attack does a third more (0: the button is attack and jump at once, for the replays made so) */
	uint8_t prompt : 4;     /* 1 (0.7.0): a new move begins in the frame it is due, however busy the board is (0: it waits for a frame
	                         * that ends elsewhere than in the player's own work, for the replays made so) */
	uint8_t team;           /* 1: team moves */
	uint8_t boss_rush;      /* 1: the boss rush instead of the game's stages */
	uint8_t random;         /* the randomizer: RND_* bits (none: off; see plus_random.h) */
	uint8_t seed[5];        /* its seed, 35 bits, low byte first: the same seed makes the same adventure */
	uint8_t wide : 6;       /* widescreen: the arrivals from beyond the edges come this many dots further out (0: where the game
	                         * puts them; up to NG_WIDE_MOST). Kept even when `on` is 0: it is not one of Plus's rules */
	uint8_t no_slowdown : 1;   /* 1: the main CPU fast enough that the game never drops a frame (PLUS_NO_SLOWDOWN_SPEED
	                         * times the board's). Kept even when `on` is 0, as `wide` (the same byte: old replays have it 0) */
	uint8_t wide_full : 1;     /* 1 (0.7.0): the game's own limits at the edges are moved out with the picture, so the arrivals come from
	                         * wholly outside it and the players can walk all of it (0: as before, for the replays made then) */
} PlusRules;
/* (16 bytes in replays and in the online settings) */
typedef char plus_rules_size_check[sizeof(PlusRules) == 16 ? 1 : -1];
#define PLUS_NO_SLOWDOWN_SPEED 8

/* the randomizer's bits */
#define RND_ENEMIES  0x01   /* who comes: the pirates' kinds mixed up */
#define RND_BOSS     0x02   /* who comes with the bosses */
#define RND_STRENGTH 0x04   /* how tough each is: any of its kind's three, not the one the game put there */
#define RND_ITEMS    0x08   /* what lies about to be picked up */
#define RND_UNUSED   0x10   /* (was the scenery's colours, taken out: kept clear) */
#define RND_TYPES    0x60   /* how many kinds in a group: (bits 5-6) 0 one to three at random, or 1, 2, 3 at most */
#define RND_TYPES_SHIFT 5
#define RND_NEW_SEED 0x80   /* a new seed for each game (for the menus: a game is always played with the seed it has) */
#define RND_ANY (RND_ENEMIES | RND_BOSS | RND_STRENGTH | RND_ITEMS)

/* the options, as the menus show them: the Plus page's, then the randomizer page's */
enum { PLUS_TURBO, PLUS_ENEMY_HEALTH, PLUS_ENEMY_DAMAGE, PLUS_ENEMY_HASTE, PLUS_PLAYER_POWER, PLUS_MOVES, PLUS_BOSS_RUSH, PLUS_OPTIONS,
	PLUS_RND_ENEMIES = PLUS_OPTIONS, PLUS_RND_TYPES, PLUS_RND_BOSS, PLUS_RND_STRENGTH, PLUS_RND_ITEMS, PLUS_RND_NEW, PLUS_RND_SEED,
	PLUS_ALL_OPTIONS };   /* (the team move is switched off for now: its place in the rules is kept, at 0) */
#define PLUS_RND_FIRST PLUS_RND_ENEMIES

/* set by Practice while it is on: more written into the private program as it is made */
extern void (*plus_install_hook)(uint8_t *program, const uint8_t *rom);

uint64_t plus_seed(const PlusRules *r);
void plus_set_seed(PlusRules *r, uint64_t seed);
void plus_today(PlusRules *r);                               /* a game begun now: by today's ways of the port, not those old replays keep */
void plus_new_seed(PlusRules *r);                            /* a seed nobody chose */
void plus_seed_text(uint64_t seed, char out[10]);            /* "K7Q2-XM9": what to tell a friend */
bool plus_seed_parse(const char *text, uint64_t *seed);      /* the same back (any case; O for 0, I and L for 1; the dash optional) */
void plus_begin_game(PlusRules *r);                          /* a game is starting with these rules: a new seed if they ask for one */

void plus_defaults(PlusRules *r);
void plus_clamp(PlusRules *r);                               /* whatever came from a file or the net, made valid */
const char *plus_option_name(int option);
const char *plus_option_value(const PlusRules *r, int option);
const char *plus_option_help(int option);
void plus_option_step(PlusRules *r, int option, int dir);    /* the next or the previous choice */
void plus_summary(const PlusRules *r, char *out, size_t n);  /* "Turbo 2, enemy health 150%..." */
void plus_random_summary(const PlusRules *r, char *out, size_t n);   /* "Off", or "On, seed K7Q2-XM9" */

/* before a game: the board reads the program these rules make of `rom` (1 MB) */
void plus_install(M92 *m, const uint8_t *rom, const PlusRules *r);
/* before each frame of the game */
void plus_frame(M92 *m, const PlusRules *r);
void plus_set_legacy(bool on);   /* the extra moves as before 0.6.2 (their freezes too): for replays made then (replay.c) */
/* how many frames of the game to run on this tick of the display (1, sometimes 2: turbo) */
int plus_frames(const PlusRules *r, uint32_t tick);
double plus_speed(const PlusRules *r);                       /* 1.0, or the turbo's rate */
/* a team rally is on: how many players began it, and the frames it has left (0: none) */
int plus_rally(const M92 *m, int *players);
/* the super bar of a player: 0 to PLUS_BAR_FULL, built by landing hits */
#define PLUS_BAR_FULL 96
#define PLUS_BAR_Y 40   /* its top row on the picture: under the player's panel (8 rows with its shadow; Enemy Health goes below it) */
int plus_bar(const M92 *m, int player);
void plus_bar_set(M92 *m, int player, int to);
void plus_bar_fill(M92 *m, int player);   /* (for the scripted player and tests: the bar as if it had been built) */
int plus_hyper(const M92 *m, int player);   /* frames a player's Hyper Combo has been going (0: it is not) */
int plus_super(const M92 *m);          /* frames of a EX special attack still to run (0: none); PLUS_SUPER_FRAMES as it begins */
int plus_super_player(const M92 *m);   /* whose (0-3; -1: none) */
#define PLUS_SUPER_FRAMES 150
#define EX_BLAST_AT 26             /* frames into it at which everyone on the screen is thrown */
#define PLUS_SUPER_COST 48             /* what the Super takes of the bar: half of it (full, all of it, for the long one) */
#define PLUS_THIRD_BIT(p) (0x1000u << (p))   /* the third button in M92Inputs.coins (set: pressed), kept in replays with the rest of that
                                        * word. (On the board they pull bits of a port that nothing in the game looks at) */
bool plus_ex_ready(const M92 *m, int player);   /* the bar is full and there is the health to begin the special attack: the EX one can be had */

#endif
