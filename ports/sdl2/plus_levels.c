/*
 * plus_levels.c - Plus: longer scenes (see plus_levels.h).
 *
 * How the game keeps a scene (found by reading the program; all of it is data
 * or memory, none of it code):
 *
 *   the map       Two playfields: A (the floor and what stands on it) and B (the
 *                 far view, which moves 3 dots for A's 5). Each is a row of
 *                 columns in the program's segment BB00, a column being 8 words,
 *                 a word a block of 4 x 4 tiles (its segment; the low two bits
 *                 mirror it; a tile is a number and a word of colour set, mirror
 *                 bits and priority). As the screen moves, the next column is
 *                 written to video memory from a pointer in a record in work RAM
 *                 (A: E000:A5CE, B: E000:A5E6): +2 the pointer for the right
 *                 edge, +4 the scroll position at which the next is due, +8 and
 *                 +0xA the same for the left edge, +0xC how far the screen may
 *                 go, +0x10/+0x12/+0x14/+0x16 the game's own way of repeating.
 *   arrivals      2040:8528 + 4 * scene -> a list, by scroll position: 11 bytes
 *                 (x, x offset, depth, height and flags, a table in 5040 that
 *                 gives who it is by the players in the game and the rank, a
 *                 byte), or 12 with bit 15 of x set: one that comes some time
 *                 after the screen has stopped there (the last word says when).
 *                 Bit 15 of the flags: the screen does not move on while it lives.
 *   stops         2040:8568 + 4 * scene -> (how far the screen may go, a routine
 *                 called on getting there, a routine asked each frame whether to
 *                 go on to the next), 10 bytes each.
 *   most at once  2040:85A8 + 4 * scene -> (up to x, how many enemies at a time
 *                 for 1 to 4 players), 10 bytes each.
 *   back          2040:8508 + 2 * scene: from where the screen follows the
 *                 players back to the left as well.
 *   colours       The scene's tiles use colour sets 0 to 14 at most; 16 to 23
 *                 hold nothing a scene shows. A stretch may show its buildings
 *                 in other colours: its tiles then name sets 16 to 23, which are
 *                 made each frame from what sets 0 to 7 hold (so they fade as the
 *                 scene does).
 *
 * A longer scene is the game's own with a stretch let in before one of its
 * columns: what the lists say for positions past that point is moved on by the
 * stretch's length, and the stretch's own arrivals and stops are put between.
 * The stretch is laid out tile by tile from columns of the scene's own map (as
 * they are, mirrored, in the other colours), and what that makes that the game
 * has no block for is written as new blocks into free program ROM.
 */
#include "game.h"
#include "plus_levels.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAP_SEG 0xbb000u            /* the maps' segment (BB00) */
#define S2 0x20400u                 /* segment 2040: the scenes' tables */
#define T_BACK 0x8508u
#define T_ARRIVE 0x8528u
#define T_STOPS 0x8568u
#define T_MOST 0x85a8u
#define REC_A 0xa5ceu
#define REC_B 0xa5e6u
#define TIME 0x92f0u                /* the stage's time left (60 at most) */
/* free program ROM (0xFF in the game's): new columns (they must be in the maps' segment), new lists, new blocks */
#define COLS_FROM 0xbfb60u
#define COLS_TO 0xbfff0u
#define LISTS_SEG 0x5040u
#define LISTS_FROM 0x5ca00u
#define LISTS_TO 0x603f0u
static const uint32_t block_area[2][2] = { { 0x4c440u, 0x503c0u }, { 0x2c080u, 0x303c0u } };
#define TILE_FIRST 0x3b0u           /* playfield tiles the game leaves empty (0x3A9 to 0x3FF) */
#define TILE_LAST 0x3ffu
#define OTHER_SETS 16               /* the other colours of sets 0 to 7 are sets 16 to 23 */
/* a byte of Plus's own memory (M92.mod) for the time given at the stretches' stops, and whose scene it is */
#define MOD_GIVEN 32
#define MOD_SCENE 33

/* routines of the game's that a stop names (segment 0040) */
#define R_NOTHING 0xb7abu           /* on getting there: nothing */
#define R_WON 0xb7acu               /* go on when nobody who must be beaten is left, and nobody is still to come */

/* an arrival; x is counted from where the stretch begins. timed: it comes `when` after the screen has stopped at x
 * (bits 8-12 of `when`: 0 half a second, 1 0.8, 2 1, 3 1.5, 4 2, 5 2.5, 6 3, 7 4, 8 5 seconds...) */
typedef struct { uint16_t x; int16_t dx; uint16_t y, z; uint16_t who; uint8_t k; uint8_t timed; uint16_t when; } Arrive;
#define B_GAMES 0xfe
#define B_SAME 0xff
#define MUST 0xc000u                /* (z) it must be beaten for the screen to move on, and counts among those on the screen */
#define RIGHT 448                   /* (dx) from past the screen's right edge, or its left */
#define LEFT 64
typedef struct { uint16_t x; uint16_t reach, check; uint8_t time; } Stop;   /* time: given to the players when it is won */

/* how the stretch is laid out (tiles are 8 dots; a column is 4 tiles wide and 32 high) */
enum { O_COLS, O_BACK, O_COPY, O_UNMIRROR, O_SIGN };
typedef struct { uint8_t op; int16_t a, b, c, d, e, f, g, h; } Op;
/* O_COLS      stretch columns a.. are the scene's columns b.. (c of them); d: in the other colours
 * O_BACK      the same seen in a mirror: the scene's columns b, b - 1, ... (c of them); d as above
 * O_COPY      to tile (a, b) of the stretch: f x g tiles from tile (d, e) of the scene's column c; h: in the other colours
 * O_UNMIRROR  the f x g tiles at (a, b), put the right way round again (a sign in a mirrored column)
 * O_SIGN      a name board at dot (a, b) of the stretch, with text c, in pens d (the board), e (the letters), f (its edge) */
/* a hue (degrees, lo to hi, of at least `sat` percent) painted another: its saturation and brightness times these percent */
typedef struct { int16_t lo, hi, sat, to, sat_pct, val_pct; } Hue;

typedef struct {
	uint8_t scene;
	uint16_t map_a, cols_a;         /* A's map and its columns */
	uint16_t map_b;                 /* B's map */
	uint8_t loop_b;                 /* B repeats after this many columns; or (0): */
	uint8_t cut_b, more_b;          /* ... B has this many more columns before column cut_b (the first ones again); or
	                                 * cut_b B_GAMES: B is left to the game (it repeats by itself, or is not used);
	                                 * B_SAME: B is a second layer of the same place, and is given A's stretch too */
	uint16_t cut;                   /* the stretch goes in before this column of A */
	uint8_t ncols;
	uint8_t floor_row;              /* the block rows from here down are the floor */
	uint8_t plain, period;          /* columns of the scene with nothing on the floor: the floor repeats after `period` */
	int8_t edge_row;                /* the block row the floor's far edge is in (mirrored columns have theirs put right), or -1 */
	const Op *ops; int nops;
	const Hue *hues; int nhues;
	const Arrive *arrive; int narrive;   /* (none: the scene's own enemies come again, and two fights: see own_arrivals) */
	const Stop *stops; int nstops;
	uint16_t most[4];               /* how many enemies at a time in the stretch, for 1 to 4 players (0: as the scene has it) */
	uint32_t sign;                  /* what A's map must hash to: the program this was made for */
} Stretch;

static const char *const texts[] = { "NO CLOCKS" };

/* ---- the street of the pirate town (the first scene) ----------------------------------------------------
 * Past the first ship that is a lodging house, where the fence gives a view of the town: a second ship pulled up on
 * the wharf, bows at both ends, painted blue under a sand-coloured awning, with the rooms, the door and the broken
 * window of the first. Its name board says NO CLOCKS (the Captain cannot bear their ticking). */
static const Op street_ops[] = {
	{ O_COLS, 0, 24, 3 }, { O_COLS, 3, 23, 1 },                       /* the fence goes on */
	{ O_BACK, 4, 19, 4, 1 },                                          /* a bow, seen from the other side */
	{ O_COLS, 8, 12, 4, 1 },                                          /* the door */
	{ O_COLS, 12, 0, 4, 1 },                                          /* rooms */
	{ O_COLS, 16, 8, 4, 1 },                                          /* the broken window, the gun */
	{ O_COLS, 20, 16, 4, 1 },                                         /* the other bow */
	{ O_COLS, 24, 20, 4 }, { O_COLS, 28, 24, 3 }, { O_COLS, 31, 23, 1 },   /* the fence again */
	{ O_COPY, 24, 8, 12, 0, 8, 4, 4, 1 }, { O_COPY, 28, 8, 12, 0, 8, 4, 4, 1 },   /* plain planks where the mirrored bow had the first ship's name */
	{ O_UNMIRROR, 20, 5, 0, 0, 0, 2, 5 },                             /* its hanging sign reads the right way */
	{ O_COPY, 80, 8, 12, 0, 8, 4, 4, 1 }, { O_COPY, 84, 8, 12, 0, 8, 4, 4, 1 },   /* and on the other bow, planks for the new name */
	{ O_SIGN, 80 * 8 + 3, 8 * 8 + 10, 0, 8, 1, 3 },
};
static const Hue street_hues[] = {
	{ 340, 12, 45, 205, 85, 95 },     /* the red planks: blue */
	{ 200, 240, 30, 356, 100, 100 },  /* what was blue on them (the name boards): red */
	{ 60, 150, 15, 42, 120, 105 },    /* the green awning and door: sand */
};
static const Arrive street_arrive[] = {
	{ 16, 488, 128, 0, 0x32c0, 0, 0, 0 },                 /* a mast in front */
	{ 32, RIGHT, 200, MUST, 0x0000, 4, 0, 0 },
	{ 80, RIGHT, 176, MUST, 0x0020, 7, 0, 0 },
	{ 144, LEFT, 216, MUST, 0x0020, 0, 0, 0 },
	{ 176, RIGHT, 240, 0, 0x0900, 0, 0, 0 },              /* a barrel */
	{ 256, RIGHT, 192, MUST, 0x2220, 7, 0, 0 },
	{ 288, LEFT, 184, MUST, 0x2240, 0, 0, 0 },
	{ 336, 496, 328, 0, 0x32a0, 0, 0, 0 },                /* washing on a line */
	/* at the blue ship's door */
	{ 384, RIGHT, 208, MUST, 0x0000, 0, 1, 0x0000 },
	{ 384, LEFT, 184, MUST, 0x0020, 0, 1, 0x0100 },
	{ 384, RIGHT, 232, MUST, 0x0020, 0, 1, 0x0200 },
	{ 384, LEFT, 216, MUST, 0x2260, 0, 1, 0x0300 },
	{ 384, RIGHT, 176, MUST, 0x0980, 0, 1, 0x0400 },
	{ 384, 384, 200, 0, 0x3460, 0, 1, 0x0700 },           /* something to eat, later */
	{ 464, RIGHT, 200, MUST, 0x0000, 6, 0, 0 },
	{ 512, LEFT, 224, MUST, 0x0020, 0, 0, 0 },
	{ 560, RIGHT, 240, 0, 0x08e0, 0, 0, 0 },              /* a barrel */
	{ 576, 488, 128, 0, 0x32c0, 0, 0, 0 },                /* a mast */
	{ 624, RIGHT, 184, MUST, 0x2280, 7, 0, 0 },
	{ 672, RIGHT, 240, 0x8000 | 24, 0x00e0, 5, 0, 0 },
	{ 736, LEFT, 200, MUST, 0x2240, 0, 0, 0 },
	/* at its other bow */
	{ 800, LEFT, 176, MUST, 0x0000, 0, 1, 0x0000 },
	{ 800, RIGHT, 216, MUST, 0x0020, 0, 1, 0x0000 },
	{ 800, RIGHT, 192, MUST, 0x0000, 0, 1, 0x0200 },
	{ 800, LEFT, 232, MUST, 0x0020, 0, 1, 0x0300 },
	{ 800, RIGHT, 168, MUST, 0x2260, 0, 1, 0x0400 },
	{ 800, LEFT, 200, MUST, 0x0940, 0, 1, 0x0500 },
	{ 880, RIGHT, 208, MUST, 0x0020, 4, 0, 0 },
	{ 944, RIGHT, 184, MUST, 0x0000, 7, 0, 0 },
};
static const Stop street_stops[] = { { 384, R_NOTHING, R_WON, 14 }, { 800, R_NOTHING, R_WON, 14 } };

/* ---- the tavern (the second scene) ----------------------------------------------------------------------
 * More of the long room before the bar: its shelves, windows and hearths again, in another order. (B, the sea in
 * the windows, is 19 columns longer for A's 32: a fifth of a column out at the dock, which nobody can see.) */
static const Op tavern_ops[] = {
	{ O_COLS, 0, 0, 4 }, { O_COLS, 4, 8, 4 }, { O_COLS, 8, 20, 4 }, { O_COLS, 12, 0, 4 },
	{ O_COLS, 16, 12, 4 }, { O_COLS, 20, 16, 4 }, { O_COLS, 24, 8, 4 }, { O_COLS, 28, 0, 4 },
};
static const Arrive tavern_arrive[] = {
	{ 32, RIGHT, 216, 64, 0x1780, 0, 0, 0 },              /* pans hanging */
	{ 48, RIGHT, 208, MUST, 0x02e0, 0, 0, 0 },
	{ 96, RIGHT, 176, MUST, 0x02e0, 0, 0, 0 },
	{ 128, LEFT, 224, MUST, 0x02e0, 0, 0, 0 },
	{ 176, RIGHT, 136, 0, 0x02a0, 0, 0, 0 },              /* a barrel */
	{ 208, RIGHT, 204, 0, 0x0a00, 0, 0, 0 },              /* a stove */
	{ 256, RIGHT, 192, MUST, 0x0060, 6, 0, 0 },
	{ 288, LEFT, 168, MUST, 0x02e0, 0, 0, 0 },
	{ 352, LEFT, 224, MUST, 0x02e0, 0, 1, 0x0000 },
	{ 352, RIGHT, 184, MUST, 0x0060, 0, 1, 0x0100 },
	{ 352, RIGHT, 216, MUST, 0x02e0, 0, 1, 0x0200 },
	{ 352, LEFT, 176, MUST, 0x0a60, 0, 1, 0x0300 },
	{ 352, RIGHT, 200, MUST, 0x0a80, 0, 1, 0x0400 },
	{ 400, RIGHT, 232, 64, 0x1780, 0, 0, 0 },
	{ 432, RIGHT, 208, MUST, 0x02e0, 0, 0, 0 },
	{ 480, LEFT, 184, MUST, 0x02e0, 0, 0, 0 },
	{ 528, RIGHT, 240, 0, 0x3500, 0, 0, 0 },              /* something to eat */
	{ 560, RIGHT, 176, MUST, 0x0060, 6, 0, 0 },
	{ 592, RIGHT, 232, 0, 0x0340, 0, 0, 0 },              /* a barrel */
	{ 624, LEFT, 216, MUST, 0x02e0, 0, 0, 0 },
	{ 656, RIGHT, 204, 0, 0x0a00, 0, 0, 0 },              /* a stove */
	{ 688, RIGHT, 164, 0x8000, 0x1c60, 4, 0, 0 },         /* one who waits where he stands: before the stop, so that he is on the screen */
	{ 720, RIGHT, 192, MUST, 0x22a0, 4, 0, 0 },
	{ 768, RIGHT, 208, MUST, 0x02e0, 0, 1, 0x0000 },
	{ 768, LEFT, 184, MUST, 0x02e0, 0, 1, 0x0000 },
	{ 768, RIGHT, 168, MUST, 0x0060, 0, 1, 0x0200 },
	{ 768, LEFT, 224, MUST, 0x0a60, 0, 1, 0x0300 },
	{ 768, LEFT, 200, MUST, 0x0a80, 0, 1, 0x0400 },
	{ 832, RIGHT, 216, 64, 0x1780, 0, 0, 0 },
	{ 864, RIGHT, 200, MUST, 0x02e0, 0, 0, 0 },
	{ 912, LEFT, 176, MUST, 0x02e0, 0, 0, 0 },
	{ 976, RIGHT, 224, MUST, 0x0060, 6, 0, 0 },
};
static const Stop tavern_stops[] = { { 352, R_NOTHING, R_WON, 14 }, { 768, R_NOTHING, R_WON, 14 } };

/* ---- the later stages ------------------------------------------------------------------------------------
 * Where a scene's map comes round to the same column again after sixteen, those sixteen are let in again (twice):
 * more of the same palisade, cave or deck, joined without a seam. Who comes there is who comes in the scene. */
static const Op again_2[] = { { O_COLS, 0, 7, 16 }, { O_COLS, 16, 7, 16 } };
static const Op again_3[] = { { O_COLS, 0, 7, 16 }, { O_COLS, 16, 7, 16 } };   /* (the forest: the ground is the same there, and the join is inside a tree like the one it leaves) */
static const Op again_5[] = { { O_COLS, 0, 1, 16 }, { O_COLS, 16, 1, 16 } };
static const Op again_7[] = { { O_COLS, 0, 8, 16 }, { O_COLS, 16, 8, 16 } };
static const Op again_10[] = { { O_COLS, 0, 14, 16 }, { O_COLS, 16, 14, 16 } };

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define WHOLE 8, 1, 1, -1          /* (whole columns of the scene: no floor of its own to keep in step) */
static const Stretch stretches[] = {
	{ 0, 0x05a8, 44, 0x0868, 25, 0, 0, 24, 32, 5, 20, 4, 4, street_ops, N(street_ops), street_hues, N(street_hues),
	  street_arrive, N(street_arrive), street_stops, N(street_stops), { 3, 3, 4, 4 }, 0xf2b24f69u },
	{ 1, 0x0a28, 52, 0x0d68, 0, 13, 19, 16, 32, 5, 0, 2, -1, tavern_ops, N(tavern_ops), NULL, 0,
	  tavern_arrive, N(tavern_arrive), tavern_stops, N(tavern_stops), { 3, 3, 3, 4 }, 0x0cb4d5e1u },
	{ 2, 0x1008, 42, 0x12c8, 0, B_GAMES, 0, 23, 32, WHOLE, again_2, N(again_2), NULL, 0, NULL, 0, NULL, 0, { 0 }, 0x06e46bf0u },
	{ 3, 0x1498, 62, 0x18d8, 0, B_GAMES, 0, 23, 32, WHOLE, again_3, N(again_3), NULL, 0, NULL, 0, NULL, 0, { 0 }, 0xdae39810u },
	{ 5, 0x1f98, 42, 0, 0, B_GAMES, 0, 17, 32, WHOLE, again_5, N(again_5), NULL, 0, NULL, 0, NULL, 0, { 0 }, 0xb242d8c2u },
	{ 7, 0x2958, 62, 0x2d98, 0, B_SAME, 0, 24, 32, WHOLE, again_7, N(again_7), NULL, 0, NULL, 0, NULL, 0, { 0 }, 0xf1a85b6du },
	{ 10, 0x4420, 54, 0, 0, B_GAMES, 0, 30, 32, WHOLE, again_10, N(again_10), NULL, 0, NULL, 0, NULL, 0, { 0 }, 0x544e836bu },
};
#define STRETCHES N(stretches)
#define MOST_COLS 48

/* ---- what was built ------------------------------------------------------------------------------------- */
static bool built;
static uint16_t new_col[STRETCHES][MOST_COLS];   /* each column's place in the maps' segment */
static int16_t from_col[STRETCHES][MOST_COLS];   /* the scene's column it is a copy of (-1: none) */
static uint8_t stop_n[STRETCHES];                /* the stretch's stops, as written (where, and the time each gives) */
static uint16_t stop_x[STRETCHES][4];
static uint8_t stop_time[STRETCHES][4];

static uint16_t rd16(const uint8_t *p, uint32_t a) { return (uint16_t)(p[a] | (p[a + 1] << 8)); }
static void wr16(uint8_t *p, uint32_t a, uint16_t v) { p[a] = (uint8_t)v; p[a + 1] = (uint8_t)(v >> 8); }
static uint32_t far_at(const uint8_t *p, uint32_t a) { return ((uint32_t)rd16(p, a + 2) << 4) + rd16(p, a); }
static bool is_free(const uint8_t *rom, uint32_t from, uint32_t to)
{
	for (uint32_t a = from; a < to; a++) if (rom[a] != 0xff) return false;
	return true;
}
static uint32_t hash(const uint8_t *p, uint32_t n)
{
	uint32_t h = 2166136261u;
	for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
	return h;
}

void plus_levels_reset(void) { built = false; }

int plus_levels_more(int scene, int *from)
{
	if (built)
		for (int i = 0; i < STRETCHES; i++)
			if (stretches[i].scene == scene) {
				if (from) *from = 32 * stretches[i].cut - 320;
				return 32 * stretches[i].ncols;
			}
	if (from) *from = 0;
	return 0;
}

/* ---- laying a stretch out ------------------------------------------------------------------------------- */
typedef struct { uint16_t code, attr; uint8_t other; } Tile;
static Tile cv[32][4 * MOST_COLS];
static uint8_t floor_tile[0x8000 / 8];      /* the tiles the floor is made of */
static unsigned tile_next;
static int block_in;                        /* which of the areas for blocks is being filled */
static uint32_t block_at;
static uint16_t made[512];                  /* the blocks made, for using one twice */
static int nmade;

static unsigned tile_no(Tile t) { return (unsigned)(t.code + ((t.attr & 0x8000u) << 1)) & 0x7fff; }
/* tile (x, y) of the block a map word names (x, y 0-3) */
static Tile block_tile(const uint8_t *p, uint16_t w, int x, int y)
{
	Tile t;
	uint16_t flip = 0;
	if (w & 1) { x = 3 - x; flip ^= 0x200; }
	if (w & 2) { y = 3 - y; flip ^= 0x400; }
	const uint32_t a = ((uint32_t)(w & 0xfffc) << 4) + 16u * (unsigned)y + 4u * (unsigned)x;
	t.code = rd16(p, a);
	t.attr = (uint16_t)(rd16(p, a + 2) ^ flip);
	t.other = 0;
	return t;
}
/* tile (x, y) of a column of the scene's map (x 0-3, y 0-31) */
static Tile scene_tile(const uint8_t *rom, const Stretch *s, int col, int x, int y)
{
	return block_tile(rom, rd16(rom, MAP_SEG + s->map_a + 16u * (unsigned)col + 2u * (unsigned)(y / 4)), x, y % 4);
}
static int plain_col(const Stretch *s, int i) { return s->plain + (s->cut + i) % s->period; }

static const uint8_t font[][8] = {   /* 5 x 7, the letters the boards use */
	{ 'N', 0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11 }, { 'O', 0x0e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e },
	{ 'C', 0x0e, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0e }, { 'L', 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1f },
	{ 'K', 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 }, { 'S', 0x0f, 0x10, 0x10, 0x0e, 0x01, 0x01, 0x1e },
};

/* a name board over the tiles that are there: each tile it touches becomes a new tile of the same colours */
static bool put_sign(M92 *m, int ncols, int px, int py, const char *text, int board, int ink, int edge)
{
	const int n = (int)strlen(text), w = 6 * n - 1 + 6, h = 11;
	static uint8_t art[16][160];   /* 0: not the board's */
	if (w > 160) return false;
	memset(art, 0, sizeof(art));
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) art[y][x] = (uint8_t)((x == 0 || y == 0 || x == w - 1 || y == h - 1) ? edge : board);
	for (int i = 0; i < n; i++)
		for (int f = 0; f < N(font); f++)
			if (font[f][0] == (uint8_t)text[i])
				for (int y = 0; y < 7; y++)
					for (int x = 0; x < 5; x++)
						if (font[f][1 + y] & (0x10 >> x)) art[2 + y][3 + 6 * i + x] = (uint8_t)ink;
	for (int ty = py / 8; ty <= (py + h - 1) / 8; ty++)
		for (int tx = px / 8; tx <= (px + w - 1) / 8; tx++) {
			if (ty >= 32 || tx >= 4 * ncols || tile_next > TILE_LAST) return false;
			Tile *t = &cv[ty][tx];
			const uint8_t *src = m92_tile(m, tile_no(*t));
			uint8_t pens[64];
			for (int y = 0; y < 8; y++)
				for (int x = 0; x < 8; x++) {
					pens[y * 8 + x] = src[((t->attr & 0x400) ? 7 - y : y) * 8 + ((t->attr & 0x200) ? 7 - x : x)];
					const int ax = tx * 8 + x - px, ay = ty * 8 + y - py;
					if (ax >= 0 && ax < w && ay >= 0 && ay < h) pens[y * 8 + x] = art[ay][ax];
				}
			m92_tile_put(m, tile_next, pens);
			t->code = (uint16_t)tile_next++;
			t->attr &= (uint16_t)~(0x8000u | 0x200u | 0x400u);
		}
	return true;
}

static bool lay_out(M92 *m, const uint8_t *rom, const Stretch *s)
{
	const int W = 4 * s->ncols, top = 4 * s->floor_row;
	/* to begin with: the plain floor all along */
	for (int i = 0; i < s->ncols; i++)
		for (int y = 0; y < 32; y++)
			for (int x = 0; x < 4; x++) cv[y][4 * i + x] = scene_tile(rom, s, plain_col(s, i), x, y);
	for (int k = 0; k < s->nops; k++) {
		const Op *o = &s->ops[k];
		switch (o->op) {
		case O_COLS: case O_BACK:
			for (int j = 0; j < o->c; j++) {
				const int i = o->a + j, col = o->op == O_BACK ? o->b - j : o->b + j;
				if (i < 0 || i >= s->ncols || col < 0 || col >= s->cols_a) return false;
				for (int y = 0; y < top; y++)
					for (int x = 0; x < 4; x++) {
						Tile t = scene_tile(rom, s, col, o->op == O_BACK ? 3 - x : x, y);
						if (o->op == O_BACK) t.attr ^= 0x200;
						t.other = (uint8_t)(o->d != 0);
						cv[y][4 * i + x] = t;
					}
			}
			break;
		case O_COPY:
			for (int y = 0; y < o->g; y++)
				for (int x = 0; x < o->f; x++) {
					const int dx = o->a + x, dy = o->b + y, sx = o->d + x;
					if (dx < 0 || dx >= W || dy < 0 || dy >= 32 || o->e + y >= 32) return false;
					cv[dy][dx] = scene_tile(rom, s, o->c + sx / 4, sx % 4, o->e + y);
					cv[dy][dx].other = (uint8_t)(o->h != 0);
				}
			break;
		case O_UNMIRROR:
			for (int y = o->b; y < o->b + o->g && y < 32; y++)
				for (int x = 0; x < o->f / 2 + o->f % 2; x++) {
					const int l = o->a + x, r = o->a + o->f - 1 - x;
					if (l < 0 || r >= W) return false;
					Tile tl = cv[y][l], tr = cv[y][r];
					tl.attr ^= 0x200;
					if (l != r) tr.attr ^= 0x200;
					cv[y][l] = l == r ? tl : tr;
					cv[y][r] = tl;
				}
			break;
		default: break;   /* (the boards go on last: see below) */
		}
	}
	/* The floor's far edge is drawn in the same blocks as the foot of what stands on it. Where a column was
	 * mirrored its boards run the wrong way: a floor tile there gives way to the floor's own at that place. */
	if (s->edge_row >= 0)
		for (int i = 0; i < s->ncols; i++)
			for (int y = 4 * s->edge_row; y < 4 * s->edge_row + 4; y++)
				for (int x = 0; x < 4; x++) {
					Tile *t = &cv[y][4 * i + x];
					if (!(t->attr & 0x200)) continue;
					const Tile f = scene_tile(rom, s, plain_col(s, i), x, y);
					const unsigned a = tile_no(*t), b = tile_no(f);
					if ((floor_tile[a >> 3] & (1 << (a & 7))) && (floor_tile[b >> 3] & (1 << (b & 7)))) *t = f;
				}
	for (int k = 0; k < s->nops; k++) {
		const Op *o = &s->ops[k];
		if (o->op == O_SIGN && !put_sign(m, s->ncols, o->a, o->b, texts[o->c], o->d, o->e, o->f)) return false;
	}
	return true;
}

/* the map word for the block at column i, block row r of what was laid out: the game's own block if it has it */
static bool block_word(uint8_t *program, const uint8_t *rom, const Stretch *s, int i, int r, uint16_t *word)
{
	Tile want[16];
	bool other = false;
	for (int y = 0; y < 4; y++)
		for (int x = 0; x < 4; x++) {
			Tile t = cv[4 * r + y][4 * i + x];
			if (t.other && (t.attr & 0x7f) < 8) { t.attr = (uint16_t)(t.attr + OTHER_SETS); other = true; }
			want[4 * y + x] = t;
		}
	if (!other)
		for (int c = 0; c < s->cols_a; c++)
			for (int q = 0; q < 8; q++) {
				const uint16_t w = rd16(rom, MAP_SEG + s->map_a + 16u * (unsigned)c + 2u * (unsigned)q);
				for (int mirror = 0; mirror < 2; mirror++) {
					bool same = true;
					for (int k = 0; k < 16 && same; k++) {
						const Tile t = block_tile(rom, (uint16_t)(w ^ mirror), k & 3, k >> 2);
						same = t.code == want[k].code && t.attr == want[k].attr;
					}
					if (same) { *word = (uint16_t)(w ^ mirror); return true; }
				}
			}
	for (int j = 0; j < nmade; j++) {
		bool same = true;
		for (int k = 0; k < 16 && same; k++) {
			const Tile t = block_tile(program, made[j], k & 3, k >> 2);
			same = t.code == want[k].code && t.attr == want[k].attr;
		}
		if (same) { *word = made[j]; return true; }
	}
	if (block_at + 64 > block_area[block_in][1]) {
		if (block_in) return false;
		block_in = 1;
		block_at = block_area[1][0];
	}
	if (nmade >= N(made)) return false;
	for (int k = 0; k < 16; k++) {
		wr16(program, block_at + 4u * (unsigned)k, want[k].code);
		wr16(program, block_at + 4u * (unsigned)k + 2, want[k].attr);
	}
	*word = (uint16_t)(block_at >> 4);
	made[nmade++] = *word;
	block_at += 64;
	return true;
}

/* A stretch with no arrivals of its own: the scene's enemies come again. Those of the scene's list that walk on from
 * an edge of the screen and must be beaten are taken in turn, one every 64 dots, from the side they come from in the
 * scene. At three eighths and three quarters of the way the screen stops for four who come some time after: these are
 * taken from those the scene itself brings on at its stops (some kinds wait where they arrive until the screen moves
 * on, and at a stop would wait for ever: the scene's own choice for a stop is one that does not). Who comes at the
 * scene's last position (its boss and his company) is left out of both. */
static Arrive own[72];
static Stop own_stops[2];
static int own_arrivals(const uint8_t *rom, const Stretch *s, int *nstops)
{
	uint32_t walk[48], timed[24];
	int nw = 0, nt = 0, n = 0, last = 0;
	const int length = 32 * s->ncols, hold[2] = { (length * 3 / 8) & ~15, (length * 3 / 4) & ~15 };
	const uint32_t list = far_at(rom, S2 + T_ARRIVE + 4u * s->scene);
	for (uint32_t a = list; rd16(rom, a) != 0xffff; a += (rd16(rom, a) & 0x8000) ? 12 : 11)
		if ((rd16(rom, a) & 0x7fff) > last) last = rd16(rom, a) & 0x7fff;
	for (uint32_t a = list; rd16(rom, a) != 0xffff; a += (rd16(rom, a) & 0x8000) ? 12 : 11) {
		const int dx = (int16_t)rd16(rom, a + 2);
		if ((rd16(rom, a) & 0x7fff) >= last || !(rd16(rom, a + 6) & 0x8000) || (rd16(rom, a + 6) & 0x1ff) || !(dx >= 416 || (dx >= 32 && dx <= 96))) continue;
		if (rd16(rom, a) & 0x8000) { if (nt < N(timed)) timed[nt++] = a; }
		else if (nw < N(walk)) walk[nw++] = a;
	}
	*nstops = 0;
	if (nw < 2) return 0;
	if (nt >= 2) {
		for (int k = 0; k < 2; k++) { own_stops[k].x = (uint16_t)hold[k]; own_stops[k].reach = R_NOTHING; own_stops[k].check = R_WON; own_stops[k].time = 12; }
		*nstops = 2;
	}
	int turn = 3, turn_t = 1;
	for (int x = 32, h = 0; x < length - 16 && n < N(own) - 6; x += 64) {
		while (*nstops && h < 2 && hold[h] <= x) {
			for (int j = 0; j < 4; j++) {
				const uint32_t a = timed[turn_t++ * 3 % nt];
				own[n++] = (Arrive){ (uint16_t)hold[h], (int16_t)rd16(rom, a + 2), rd16(rom, a + 4), rd16(rom, a + 6), rd16(rom, a + 8), 0, 1, (uint16_t)(j << 8) };
			}
			h++;
		}
		if (*nstops && x >= hold[0] - 48 && x <= hold[0] + 16) continue;   /* (room before a fight) */
		if (*nstops && x >= hold[1] - 48 && x <= hold[1] + 16) continue;
		const uint32_t a = walk[turn++ * 5 % nw];
		own[n++] = (Arrive){ (uint16_t)x, (int16_t)rd16(rom, a + 2), rd16(rom, a + 4), rd16(rom, a + 6), rd16(rom, a + 8), rom[a + 10], 0, 0 };
	}
	return n;
}

bool plus_levels_install(M92 *m, uint8_t *program, const uint8_t *rom)
{
	built = false;
	const bool say = getenv("HOOK_LEVELS_DEBUG") != NULL;
	if (!is_free(rom, COLS_FROM, COLS_TO) || !is_free(rom, LISTS_FROM, LISTS_TO)) return false;
	for (int a = 0; a < 2; a++) if (!is_free(rom, block_area[a][0], block_area[a][1])) return false;
	for (int i = 0; i < STRETCHES; i++) {
		const Stretch *s = &stretches[i];
		const uint32_t h = hash(rom + MAP_SEG + s->map_a, 16u * s->cols_a);
		if (say) fprintf(stderr, "levels: scene %d map hash %08x\n", s->scene, (unsigned)h);
		if (s->sign && h != s->sign) return false;
		/* Sixteen columns at a time: video memory is that wide, and the game writes some things straight into it at
		 * a fixed place (the tavern's wall as it breaks). A stretch of whole widths leaves all that where it was. */
		if (s->ncols > MOST_COLS || s->ncols % 16) return false;
	}
	for (unsigned t = TILE_FIRST; t <= TILE_LAST; t++) {   /* (the tiles for the boards are empty in this set) */
		const uint8_t *p = m92_tile(m, t);
		for (int k = 0; k < 64; k++) if (p[k]) return false;
	}
	uint32_t col_at = COLS_FROM, list_at = LISTS_FROM;
	tile_next = TILE_FIRST;
	block_in = 0;
	block_at = block_area[0][0];
	nmade = 0;
	for (int i = 0; i < STRETCHES; i++) {
		const Stretch *s = &stretches[i];
		const uint16_t cut_x = (uint16_t)(32 * s->cut - 320), more = (uint16_t)(32 * s->ncols);
		const Arrive *arrive = s->arrive;
		const Stop *stops = s->stops;
		int narrive = s->narrive, nstops = s->nstops;
		if (!arrive) { arrive = own; stops = own_stops; narrive = own_arrivals(rom, s, &nstops); }
		stop_n[i] = (uint8_t)(nstops > 4 ? 4 : nstops);
		for (int k = 0; k < stop_n[i]; k++) { stop_x[i][k] = stops[k].x; stop_time[i][k] = stops[k].time; }
		/* the tiles of the floor: what the plain columns have from the floor's rows down, and the lower three
		 * quarters of the row its far edge is in */
		memset(floor_tile, 0, sizeof(floor_tile));
		for (int c = s->plain; c < s->plain + s->period; c++)
			for (int y = s->edge_row >= 0 ? 4 * s->edge_row + 1 : 4 * s->floor_row; y < 28; y++)
				for (int x = 0; x < 4; x++) {
					const unsigned t = tile_no(scene_tile(rom, s, c, x, y));
					floor_tile[t >> 3] |= (uint8_t)(1 << (t & 7));
				}
		if (!lay_out(m, rom, s)) return false;
		for (int c = 0; c < s->ncols; c++) {
			uint16_t w[8];
			for (int r = 0; r < 8; r++) if (!block_word(program, rom, s, c, r, &w[r])) return false;
			/* a column the game has as it stands needs nothing new */
			int same = -1;
			for (int g = 0; g < s->cols_a && same < 0; g++) {
				same = g;
				for (int r = 0; r < 8; r++) if (rd16(rom, MAP_SEG + s->map_a + 16u * (unsigned)g + 2u * (unsigned)r) != w[r]) { same = -1; break; }
			}
			from_col[i][c] = (int16_t)same;
			if (same >= 0) { new_col[i][c] = (uint16_t)(s->map_a + 16 * same); continue; }
			if (col_at + 16 > COLS_TO) return false;
			for (int r = 0; r < 8; r++) wr16(program, col_at + 2u * (unsigned)r, w[r]);
			new_col[i][c] = (uint16_t)(col_at - MAP_SEG);
			col_at += 16;
		}
		/* the arrivals: the game's, those past the cut moved on, and the stretch's own between */
		{
			uint32_t src = far_at(rom, S2 + T_ARRIVE + 4u * s->scene);
			const uint32_t begin = list_at;
			int next = 0;   /* the stretch's arrivals written so far */
			for (;;) {
				const uint16_t x = rd16(rom, src);
				const unsigned len = x == 0xffff ? 0 : (x & 0x8000) ? 12 : 11;
				const uint16_t at = x == 0xffff ? 0xffff : (uint16_t)(x & 0x7fff);
				/* the stretch's that come before this one */
				while (next < narrive && (at == 0xffff || at >= cut_x)) {
					const Arrive *a = &arrive[next];
					if (list_at + 14 > LISTS_TO) return false;
					wr16(program, list_at, (uint16_t)((cut_x + a->x) | (a->timed ? 0x8000 : 0)));
					wr16(program, list_at + 2, (uint16_t)a->dx);
					wr16(program, list_at + 4, a->y);
					wr16(program, list_at + 6, a->z);
					wr16(program, list_at + 8, a->who);
					if (a->timed) { wr16(program, list_at + 10, a->when); list_at += 12; }
					else { program[list_at + 10] = a->k; list_at += 11; }
					next++;
				}
				if (!len) break;
				if (list_at + len + 2 > LISTS_TO) return false;
				memcpy(program + list_at, rom + src, len);
				if (at >= cut_x) wr16(program, list_at, (uint16_t)((at + more) | (x & 0x8000)));
				list_at += len;
				src += len;
			}
			wr16(program, list_at, 0xffff);
			list_at += 2;
			wr16(program, S2 + T_ARRIVE + 4u * s->scene, (uint16_t)(begin - ((uint32_t)LISTS_SEG << 4)));
			wr16(program, S2 + T_ARRIVE + 4u * s->scene + 2, LISTS_SEG);
		}
		/* the stops */
		{
			uint32_t src = far_at(rom, S2 + T_STOPS + 4u * s->scene);
			const uint32_t begin = list_at;
			int next = 0;
			for (;;) {
				const uint16_t x = rd16(rom, src);
				while (next < nstops && (x == 0xffff || x >= cut_x)) {
					if (list_at + 12 > LISTS_TO) return false;
					wr16(program, list_at, (uint16_t)(cut_x + stops[next].x));
					wr16(program, list_at + 2, game_routine(rom, stops[next].reach)); wr16(program, list_at + 4, 0x0040);
					wr16(program, list_at + 6, game_routine(rom, stops[next].check)); wr16(program, list_at + 8, 0x0040);
					list_at += 10;
					next++;
				}
				if (x == 0xffff) break;
				if (list_at + 12 > LISTS_TO) return false;
				memcpy(program + list_at, rom + src, 10);
				if (x >= cut_x) wr16(program, list_at, (uint16_t)(x + more));
				list_at += 10;
				src += 10;
			}
			wr16(program, list_at, 0xffff);
			list_at += 2;
			wr16(program, S2 + T_STOPS + 4u * s->scene, (uint16_t)(begin - ((uint32_t)LISTS_SEG << 4)));
			wr16(program, S2 + T_STOPS + 4u * s->scene + 2, LISTS_SEG);
		}
		/* how many at a time: the game's up to the cut, the stretch's own, the game's after */
		{
			uint32_t src = far_at(rom, S2 + T_MOST + 4u * s->scene);
			const uint32_t begin = list_at;
			bool put = false;
			for (;;) {
				const uint16_t x = rd16(rom, src);
				if (!put && (x == 0xffff || x >= cut_x)) {
					if (list_at + 22 > LISTS_TO) return false;
					if (x != 0xffff && cut_x) {   /* (the game's own numbers up to the cut) */
						memcpy(program + list_at, rom + src, 10);
						wr16(program, list_at, cut_x);
						list_at += 10;
					}
					wr16(program, list_at, (uint16_t)(cut_x + more));
					for (int p = 0; p < 4; p++)
						wr16(program, list_at + 2 + 2u * (unsigned)p, s->most[0] ? s->most[p] : x != 0xffff ? rd16(rom, src + 2 + 2u * (unsigned)p) : 3);
					list_at += 10;
					put = true;
				}
				if (x == 0xffff) break;
				if (list_at + 12 > LISTS_TO) return false;
				memcpy(program + list_at, rom + src, 10);
				if (x >= cut_x) wr16(program, list_at, (uint16_t)(x + more));
				list_at += 10;
				src += 10;
			}
			wr16(program, list_at, 0xffff);
			list_at += 2;
			wr16(program, S2 + T_MOST + 4u * s->scene, (uint16_t)(begin - ((uint32_t)LISTS_SEG << 4)));
			wr16(program, S2 + T_MOST + 4u * s->scene + 2, LISTS_SEG);
		}
		{
			const uint16_t back = rd16(rom, S2 + T_BACK + 2u * s->scene);
			if (back != 0xffff && back >= cut_x) wr16(program, S2 + T_BACK + 2u * s->scene, (uint16_t)(back + more));
		}
		if (say) fprintf(stderr, "levels: scene %d: %d arrivals, %d stops\n", s->scene, narrive, nstops);
		if (say) fprintf(stderr, "levels: scene %d: %d columns more from column %d (x %d); lists to %05x, columns to %05x, %d new blocks, tiles to %03x\n",
			s->scene, s->ncols, s->cut, cut_x, (unsigned)list_at, (unsigned)col_at, nmade, tile_next);
	}
	built = true;
	return true;
}

/* ---- between frames ------------------------------------------------------------------------------------- */
/* the place in the maps' segment of column v of the longer A */
static uint16_t column_a(const Stretch *s, int i, int v)
{
	if (v < 0) v = 0;
	if (v < s->cut) return (uint16_t)(s->map_a + 16 * v);
	if (v < s->cut + s->ncols) return new_col[i][v - s->cut];
	return (uint16_t)(s->map_a + 16 * (v - s->ncols));
}

/* a colour (xBGR 555) with the stretch's hues painted over */
static uint16_t other_colour(uint16_t v, const Hue *hues, int n)
{
	const int r = v & 31, g = (v >> 5) & 31, b = (v >> 10) & 31;
	const int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b), d = mx - mn;
	if (!d) return v;
	int h = mx == r ? 60 * (g - b) / d : mx == g ? 120 + 60 * (b - r) / d : 240 + 60 * (r - g) / d;
	if (h < 0) h += 360;
	const int sat = 100 * d / mx;
	for (int i = 0; i < n; i++) {
		const Hue *u = &hues[i];
		if (!(u->lo <= u->hi ? (h >= u->lo && h <= u->hi) : (h >= u->lo || h <= u->hi)) || sat < u->sat) continue;
		int s2 = sat * u->sat_pct / 100, val = mx * u->val_pct / 100;
		if (s2 > 100) s2 = 100;
		if (val > 31) val = 31;
		const int c = val * s2 / 100, x = c * (60 - abs(u->to % 120 - 60)) / 60, base = val - c;
		int nr, ng, nb;
		switch (u->to / 60 % 6) {
		case 0: nr = c; ng = x; nb = 0; break;
		case 1: nr = x; ng = c; nb = 0; break;
		case 2: nr = 0; ng = c; nb = x; break;
		case 3: nr = 0; ng = x; nb = c; break;
		case 4: nr = x; ng = 0; nb = c; break;
		default: nr = c; ng = 0; nb = x; break;
		}
		return (uint16_t)((v & 0x8000) | (nr + base) | ((ng + base) << 5) | ((nb + base) << 10));
	}
	return v;
}

void plus_levels_frame(M92 *m)
{
	if (!built) return;
	uint8_t *ram = m->ram;
	const unsigned scene = rd16(ram, 0x2e);
	for (int i = 0; i < STRETCHES; i++) {
		const Stretch *s = &stretches[i];
		if (s->scene != scene) continue;
		/* The scene is being played (its task is one of the "STGE.."), and A's record is set up: eight rows. (What
		 * else the record holds is no sign of whose it is: not every scene writes all of it.) */
		if (memcmp(&ram[0x0a], "TSEG", 4) || rd16(ram, REC_A + 0xe) != 8) continue;
		{
			const int right = (int16_t)rd16(ram, REC_A + 4), left = (int16_t)rd16(ram, REC_A + 0xa);
			/* the game steps a pointer on by a column and writes what is there: so one short of the column due */
			wr16(ram, REC_A + 2, (uint16_t)(column_a(s, i, 16 + right / 32) - 16));
			wr16(ram, REC_A + 8, (uint16_t)(column_a(s, i, 1 + (left < 0 ? -1 : left / 32)) + 16));
		}
		if (s->map_b && rd16(ram, REC_B + 0xe) == 8) {
			const int right = (int16_t)rd16(ram, REC_B + 4);
			int v = 12 + right / 32;
			wr16(ram, REC_B + 0xc, 0x7fff);    /* B goes as far as A takes it */
			if (s->cut_b != B_GAMES) {
				if (s->loop_b) v %= s->loop_b;
				else if (s->cut_b == B_SAME) {
					/* the same columns as A has there */
					if (v >= s->cut + s->ncols) v -= s->ncols;
					else if (v >= s->cut) v = from_col[i][v - s->cut] >= 0 ? from_col[i][v - s->cut] : s->cut;
				}
				else if (v >= s->cut_b + s->more_b) v -= s->more_b;
				else if (v >= s->cut_b) v = (v - s->cut_b) % s->cut_b;
				wr16(ram, REC_B + 2, (uint16_t)(s->map_b + 16 * v - 16));
				wr16(ram, REC_B + 0x10, 0x4000);   /* (the game's own repeating: never) */
			}
		}
		/* the other colours, from what the scene's own are just now */
		if (s->nhues) {
			const unsigned bank = (unsigned)(m->videocontrol << 9) & 0xc00;
			for (int k = 0; k < 8 * 16; k++)
				m->paletteram[(OTHER_SETS * 16 + k) | bank] = (k & 15) ? other_colour(m->paletteram[k | bank], s->hues, s->nhues) : m->paletteram[k | bank];
		}
		/* a fight won at one of the stretch's stops gives time: the stage is longer than its clock was made for */
		{
			const unsigned limit = rd16(ram, REC_A + 0xc), cut_x = 32u * s->cut - 320;
			uint8_t given = m->mod[MOD_SCENE] == scene + 1 ? m->mod[MOD_GIVEN] : 0, now = 0;
			for (int k = 0; k < stop_n[i]; k++)
				if (limit > cut_x + stop_x[i][k]) {
					now |= (uint8_t)(1 << k);
					if (!(given & (1 << k))) {
						const unsigned t = ram[TIME] + stop_time[i][k];
						ram[TIME] = (uint8_t)(t > 60 ? 60 : t);
					}
				}
			m->mod[MOD_GIVEN] = now;
			m->mod[MOD_SCENE] = (uint8_t)(scene + 1);
		}
	}
}
