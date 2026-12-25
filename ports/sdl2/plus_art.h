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
 *   U1-U3  the aerial route (up held): a rising blow that takes who it hits up with it, blows in the air, and
 *          one that drives them down into the floor
 *   D1-D3  the grounded route (down held): a sweep that takes their feet away, a blow on them where they lie,
 *          and one that lifts them off the floor again
 *   ROLL   special (attack and jump) with the stick to a side: the move a player comes back into the game with
 *   CLEAR  the character's special attack (no picture of ours: the game's script)
 *   SUPER  the third button: each character's own, paid from the super bar: four blows for half of it
 *   SUPER8 the same button with the bar full: eight, for all of it
 * The nine hits are three routes of three steps: a move's route is its number / 3, its step its number % 3. */
enum { NEWMOVE_S1, NEWMOVE_S2, NEWMOVE_S3, NEWMOVE_U1, NEWMOVE_U2, NEWMOVE_U3, NEWMOVE_D1, NEWMOVE_D2, NEWMOVE_D3,
       NEWMOVE_ROLL, NEWMOVE_CLEAR, NEWMOVE_SUPER, NEWMOVE_SUPER8, NEWMOVE_COUNT };
#define NEWMOVE_HITS 9             /* the first nine: the hits */
enum { ROUTE_RUSH, ROUTE_AIR, ROUTE_GROUND };

/* The new scripts are not in the players' script segment (it has no room): they are in a copy of it made in free
 * program ROM, the same in every byte the players use, with the new scripts where the copy would hold those of
 * things that are not players. A player's object names this segment while a new script runs. The copy is in the
 * private program at C0000, which the board is told to read there in place of its mirror of the first 64 KB. */
#define PLUS_ART_SEG 0xc000u       /* (the board's 64 KB at C0000: see m92_set_program_extra) */
#define PLUS_ART_FROM 0xc100u      /* offsets in it at or over this are ours */

/* when a move's blow is out, in frames since it began: its box from `from` to `to`; the next hit may begin from
 * `seen` on (once this one has landed) and no later than `until`; of several blows the last comes from `last` on */
typedef struct { uint8_t from, to, seen, until, last; } PlusMoveTime;
const PlusMoveTime *plus_art_time(int character, int move);
#define PLUS_ART_FIRST_ATTACK 48   /* the new boxes' numbers in each of the five's lists of attacks, from this on */
#define PLUS_ART_SUPER_ATTACK 51   /* ... and that of the one whose box is the whole screen */

unsigned plus_art_build(M92 *m, uint8_t *p, const uint8_t *rom, unsigned at, unsigned limit, const uint16_t heavy[5], const uint16_t flurry[5], bool super);
uint16_t plus_art_script(int character, int move);   /* the offset of a move's script, 0 if it could not be made */
int plus_art_which(int character, unsigned script);  /* which of them a script offset is inside (-1: none of them) */
void plus_art_reset(void);                           /* the board's graphics as the ROM set has them again */

#endif
