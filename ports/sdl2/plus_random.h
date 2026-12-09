/*
 * plus_random.h - Plus: the randomizer. A seed (32 bits, in the rules) makes
 * the adventure: who comes in each group of pirates and how many kinds make up
 * a group, who joins a boss fight, how tough each one is, what lies about to be
 * picked up, and each scene's weather or time of day. Where enemies come, when,
 * and how many are the game's own, so the stages play as they were made to.
 *
 * All but the colours is done to the private copy of the program (the tables
 * the game reads: see plus.h), the same way on every machine, so it plays back
 * in replays and online. The colours are put on the finished picture only.
 */
#ifndef HOOK_PLUS_RANDOM_H
#define HOOK_PLUS_RANDOM_H
#include "plus.h"

/* the program the rules make: `program` is the private copy, `rom` the game's own */
void plus_random_install(uint8_t *program, const uint8_t *rom, const PlusRules *r);
/* after a frame of the game is drawn: the scenery in the scene's colours (the picture only) */
void plus_random_picture(M92 *m, const PlusRules *r);
/* for tests and the debug log: what was changed (arrivals of enemies, of helpers, of items) */
void plus_random_counts(int *enemies, int *helpers, int *items);

#endif
