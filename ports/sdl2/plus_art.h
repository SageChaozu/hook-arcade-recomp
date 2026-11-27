/* plus_art.h - Plus's new moves: pictures, boxes and scripts made when a game begins (plus_art.c) */
#ifndef HOOK_PLUS_ART_H
#define HOOK_PLUS_ART_H
#include <stdint.h>
#include <stdbool.h>
#include "m92/m92.h"

/* Plus's moves (the game's own combo is untouched; see plus.c for how these are reached):
 *   S1     the combo's other ending (forward held at its last hit): a hop and a kick, made of the jumping attack
 *   S2     attack again: up and down on them, made of the diving attack
 *   S3     and again, the launcher: the character's lunging strike, wound up and swung through; who it hits
 *          is thrown across the screen (plus.c)
 *   ROLL   special (attack and jump) with the stick to a side: the move a player comes back into the game with
 *   CLEAR  the character's desperation move (no picture of ours: the game's script) */
enum { NEWMOVE_S1, NEWMOVE_S2, NEWMOVE_S3, NEWMOVE_ROLL, NEWMOVE_CLEAR, NEWMOVE_COUNT };
#define PLUS_ART_SUPER_ATTACK 67   /* the index, in each of the five's lists of attacks, of one whose box is the whole screen */

unsigned plus_art_build(M92 *m, uint8_t *p, const uint8_t *rom, unsigned at, unsigned limit, const uint16_t heavy[5], const uint16_t flurry[5]);
uint16_t plus_art_script(int character, int move);   /* the offset of a move's script, 0 if it could not be made */
int plus_art_which(int character, unsigned script);  /* which of them a script offset is inside (-1: none of them) */
void plus_art_reset(void);                           /* the board's graphics as the ROM set has them again */

#endif
