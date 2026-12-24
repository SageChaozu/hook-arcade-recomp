/*
 * game.h - what the game keeps where: the players, the enemies, their health
 * and the boxes they hit and are hit by. Found by watching the program run
 * (nothing here is taken from its code): see game.c.
 */
#ifndef HOOK_GAME_H
#define HOOK_GAME_H
#include <stdint.h>
#include <stdbool.h>
#include "m92/m92.h"

#define GAME_PLAYERS 4
#define GAME_MAX_ACTORS 96

/* someone on the screen who can hit or be hit */
typedef struct GameActor {
	uint32_t obj;          /* its object in work RAM (linear) */
	uint32_t status;       /* its status record (health), or 0 */
	int player;            /* 0-3, or -1: not a player */
	int type;              /* 0-4 the five Lost Boys, 5 and up the others */
	int x, y, z;           /* across the screen (the board's dots), depth (bigger is further up), height off the floor */
	bool left;             /* facing left */
	int health;
	int hurt, attack;      /* indexes of its boxes just now (0xff / 0: none) */
	char state[8];         /* the game's own name for what it is doing: "P1_MOV" */
} GameActor;

/* a box on the screen, in the picture's dots (320x240): floor: its footprint on the ground */
typedef struct GameBox { int x0, y0, x1, y1; } GameBox;

/* The three versions of the game (World, US, Japan) keep things in the same places, but for these: the Japanese
 * program is laid out differently, so some of its routines are elsewhere, and its high score tables are 10 bytes
 * further on. A version is told by its program (the ROM given, or the board's). */
typedef enum { GAME_WORLD, GAME_JAPAN } GameLayout;   /* (the US version is laid out as World's) */
GameLayout game_layout(const uint8_t *rom);
/* where one of the game's routines in segment 0040 is in this program, given where it is in World's */
uint16_t game_routine(const uint8_t *rom, uint16_t world_offset);
#define GAME_ACTOR_CODE 0x8fe2u      /* (World's) the script player every actor runs: 0040:8FE2 */
uint32_t game_actor_code(const uint8_t *rom);   /* it as seg:off (segment in the high word) */
uint16_t game_hiscore_ram(const uint8_t *rom);  /* the high score tables' offset in work RAM */

bool game_running(const M92 *m);                    /* the game proper is up (not the board's memory test at power-on) */
bool game_in_play(const M92 *m);                    /* someone is playing (not the attract mode) */
bool game_stage_up(const M92 *m);                   /* a stage is being played: the root task is the stage's ("STGE11"...), not the
                                                     * stage clear, the map between stages, the title or the select screen */
bool game_in_stage(const M92 *m);                   /* both: someone is playing a stage */
int game_active_players(const M92 *m);              /* bit n: player n+1 is in */
int game_actors(const M92 *m, GameActor *out, int max);
/* an actor's boxes on the screen; false: it has none of that kind just now */
bool game_hurt_box(const M92 *m, const GameActor *a, GameBox *body, GameBox *floor);
bool game_attack_box(const M92 *m, const GameActor *a, GameBox *body, GameBox *floor, int *damage);

/* what the training options show, over the picture (320x240, 0x00RRGGBB) */
enum { GSHOW_BOXES = 1, GSHOW_HEALTH = 2, GSHOW_INPUTS = 4, GSHOW_STATE = 8 };
void game_draw_overlay(const M92 *m, uint32_t *fb, int show);
/* the hit boxes alone, over a picture of another width: `w` dots wide, the board's picture `xoff` dots in, each dot `scale` big
 * (widescreen: they go on into the margins, where the 320 dots above end) */
void game_draw_boxes(const M92 *m, uint32_t *fb, int w, int xoff, int scale);

/* training: held before every frame while someone plays */
typedef struct GameTraining {
	bool health;           /* the players' health stays full */
	bool lives;            /* and their lives */
	bool time;             /* the stage's clock stands still */
	bool calm;             /* the enemies' hits never land: nothing interrupts what is being practised */
	bool dummies;          /* the enemies cannot be beaten: their health is topped up (and so the stage never moves on) */
} GameTraining;
void game_training_apply(M92 *m, const GameTraining *t);

#endif
