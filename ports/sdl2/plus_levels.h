/*
 * plus_levels.h - Plus: "New and Updated Levels". A scene of the game is made
 * longer: a new stretch is let into its map, and its lists (who arrives where,
 * where the screen stops until a fight is won) are written again with the new
 * stretch's own arrivals and stops in them.
 *
 * As everything in Plus it changes nothing of the program's code. The lists
 * are data the game reads from the program ROM: the longer ones are written
 * into free space of Plus's private copy, and the scenes' pointers to them
 * changed. The map's columns are read through pointers the game keeps in its
 * memory: those are set before each frame from where the screen is, which is
 * the same on every machine and after every loaded state.
 *
 * Nothing of the game's art or data is in this file or its source: a new
 * stretch is described as columns of the game's own map (as they are, mirrored,
 * or in other colours, a name board lettered over them), and is put together
 * from the user's ROM when a game begins.
 */
#ifndef HOOK_PLUS_LEVELS_H
#define HOOK_PLUS_LEVELS_H
#include <stdint.h>
#include <stdbool.h>
#include "m92/m92.h"

/* writes the longer scenes into `program` (Plus's copy of `rom`); false: this program is not the one the stretches
 * were made for (another set), and nothing was changed */
bool plus_levels_install(M92 *m, uint8_t *program, const uint8_t *rom);
void plus_levels_reset(void);          /* the game is to be played with its own scenes */
void plus_levels_frame(M92 *m);        /* before each frame of the game */
/* how much longer the scene is (dots), and where its new stretch begins (the screen's left edge); 0: as it was */
int plus_levels_more(int scene, int *from);

#endif
