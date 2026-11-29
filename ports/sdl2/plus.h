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
	uint8_t moves;          /* 1: the new moves and longer combos */
	uint8_t team;           /* 1: team moves */
	uint8_t boss_rush;      /* 1: the boss rush instead of the game's stages */
	uint8_t levels;         /* 1: new and updated levels (longer scenes: see plus_levels.h) */
	uint8_t reserved[6];
} PlusRules;

enum { PLUS_TURBO, PLUS_ENEMY_HEALTH, PLUS_ENEMY_DAMAGE, PLUS_ENEMY_HASTE, PLUS_PLAYER_POWER, PLUS_MOVES, PLUS_LEVELS, PLUS_BOSS_RUSH, PLUS_OPTIONS };   /* (the team move is switched off for now: its place in the rules is kept, at 0) */

void plus_defaults(PlusRules *r);
void plus_clamp(PlusRules *r);                               /* whatever came from a file or the net, made valid */
const char *plus_option_name(int option);
const char *plus_option_value(const PlusRules *r, int option);
const char *plus_option_help(int option);
void plus_option_step(PlusRules *r, int option, int dir);    /* the next or the previous choice */
void plus_summary(const PlusRules *r, char *out, size_t n);  /* "Turbo 2, enemy health 150%..." */

/* before a game: the board reads the program these rules make of `rom` (1 MB) */
void plus_install(M92 *m, const uint8_t *rom, const PlusRules *r);
/* before each frame of the game */
void plus_frame(M92 *m, const PlusRules *r);
/* how many frames of the game to run on this tick of the display (1, sometimes 2: turbo) */
int plus_frames(const PlusRules *r, uint32_t tick);
double plus_speed(const PlusRules *r);                       /* 1.0, or the turbo's rate */
/* a team rally is on: how many players began it, and the frames it has left (0: none) */
int plus_rally(const M92 *m, int *players);
/* the super bar of a player: 0 to PLUS_BAR_FULL, built by landing hits */
#define PLUS_BAR_FULL 96
int plus_bar(const M92 *m, int player);
void plus_bar_fill(M92 *m, int player);   /* (for the scripted player and tests: the bar as if it had been built) */
int plus_super(const M92 *m);          /* frames of a EX special attack still to run (0: none); PLUS_SUPER_FRAMES as it begins */
int plus_super_player(const M92 *m);   /* whose (0-3; -1: none) */
#define PLUS_SUPER_FRAMES 150

#endif
