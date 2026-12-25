/*
 * color_parts.h - which part of a character each dot is of.
 *
 * The board draws a character with sixteen colours, and some of them serve the shirt and the trousers and the face alike,
 * so no other sixteen can make a costume of them. For the players' own colours (colors.h) each dot of a character's
 * pictures is of one of four parts, and each part has sixteen colours of its own:
 *
 *            part 0                              1                                  2                        3
 *   Peter    skin, hair, dagger, shadow          tunic, belt                        trousers                 boots
 *   Rufio    skin, hair, blades                  vest, pads, scarf, tassels         trousers                 boots
 *   Ace      skin, hair, mace, gloves, shoes     tail coat, sleeves, scarf          trousers                 hat, feather
 *   Pockets  skin, knife, outlines, shadow       waistcoat, shirt                   overalls, belt, patches  cap, shoes
 *   Thudbutt skin, cudgel, hair, black           shirt, scarf, collar               trousers                 cap, boots
 *
 * The parts are known from rules and boxes (color_parts_data.h; no drawing of the game's is in it), laid over the ROM set's
 * own pictures as it is loaded. Two pictures that share a tile agree about it, so they are kept by tile.
 */
#ifndef HOOK_COLOR_PARTS_H
#define HOOK_COLOR_PARTS_H
#include "m92/m92.h"

void color_parts_init(M92 *m, const uint8_t *rom);     /* a ROM set is loaded */
const uint8_t *color_parts(unsigned tile);             /* the parts of a tile's 256 dots, as the tile lies in the ROM; NULL: all of part 0 */
const uint8_t *const *color_parts_table(void);         /* ...of all 0x8000 */
void color_parts_put(unsigned tile, const uint8_t part[256]);   /* a tile made here (plus_art.c) */
int color_part_most(int ch, int pen);                  /* the part most of a character's dots of that pen are of */

#endif
