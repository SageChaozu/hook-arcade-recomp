/*
 * colors.h - the players' colours.
 *
 * Each of the five characters is drawn with sixteen colours, and each player
 * has its own sixteen in the board's palette (the game copies the character's
 * there). A colour set is another sixteen for a character: the game's own,
 * a few made of them when the ROM set is loaded (the game has no second set
 * of its own: it never lets two players take one character), and those the
 * player makes in the editor (kept in colors.cfg beside the program).
 *
 * A set is put on by the port, not by the game: once a frame is drawn, the
 * dots that came from a player's sixteen palette entries are given the set's
 * colours instead (and follow the game's fades and flashes of those entries).
 * Nothing of the game's memory is touched, so it is the same in every mode,
 * and a game played with colours is the same game without them.
 *
 * The set is chosen after the character: on the game's own select screen the
 * button that would take the character opens the choice of its colours first
 * (left and right, the button again to take it). That happens between the
 * controls and the game: the game, a replay and the other side of a net game
 * only see the button come a little later. Which colours each player took is
 * sent to the others in a net game and kept in a replay.
 */
#ifndef HOOK_COLORS_H
#define HOOK_COLORS_H
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>

struct App;
struct UiCanvas;

#define COLOR_CHARS 5
#define COLOR_BUILT_IN 7        /* the game's own and six made of it */
#define COLOR_CUSTOMS 8         /* a character's own sets, at the most */
#define COLOR_SETS (COLOR_BUILT_IN + COLOR_CUSTOMS)
#define COLOR_PARTS 4           /* the parts of a figure with sixteen colours each (color_parts.h) */
#define COLOR_N (16 * COLOR_PARTS)
#define COLOR_POSES 4           /* pictures of a character the editor shows */

typedef struct ColorSet {
	char name[16];
	uint16_t c[COLOR_N];        /* as the board has them: xBBBBBGGGGGRRRRR; sixteen for each part, whose [0] is not drawn */
} ColorSet;

void colors_init(struct App *a);                 /* a ROM set is loaded: the built-in sets, and the player's from colors.cfg */
void colors_save(struct App *a);
void colors_keep_file(void);                     /* (a headless run: colors.cfg is read, never written) */
const char *colors_character(int ch);            /* "PETER PAN" ... */

/* a character's sets, in the order they are offered: the built-in ones, then the player's */
int colors_count(int ch);
const ColorSet *colors_at(int ch, int index);    /* NULL: none */
bool colors_is_custom(int ch, int index);
ColorSet *colors_edit(int ch, int index);        /* a custom set, to change (NULL: a built-in one) */
int colors_new(int ch, int from_index);          /* a copy of a set as a new custom one: its index, or -1 (no room) */
int colors_delete(int ch, int index);            /* a custom set gone: the index to show next */
/* the things on a character that can be coloured, by name (the shirt, the boots, the hair ...): each some of a set's colours, dark
 * to light */
typedef struct ColorThing { char name[12]; uint8_t n, at[15]; } ColorThing;   /* at: places in ColorSet.c */
int colors_things(int ch);
const ColorThing *colors_thing(int ch, int thing);   /* NULL: none */
/* one thing's colours (thing -1: all but the skin) turned in hue, brightened or made more vivid by a step */
void colors_shift(ColorSet *s, int ch, int thing, int what, int dir);   /* what: 0 hue, 1 brightness, 2 saturation */
/* one thing (-1: all) as another set has it */
void colors_borrow(ColorSet *s, const ColorSet *from, int ch, int thing);

/* ---- in a game ---- */
void colors_session(struct App *a);                                   /* a game begins: nobody has colours yet */
void colors_player(struct App *a, int seat, int ch, const uint16_t c[COLOR_N]);   /* a player's colours from now on (c NULL: the game's own) */
bool colors_player_get(int seat, int *ch, uint16_t c[COLOR_N]);            /* false: the game's own */
void colors_lut(uint32_t *lut);   /* the seats' own colours over a palette (0x2000 entries of 0x00RRGGBB), as this frame wears them */
void colors_frame(struct App *a);                                     /* once a frame of the game has been drawn */
/* the controls of a seat this frame (bits as the board's: right 1, left 2, down 4, up 8, jump 0x40, attack 0x80,
 * set = pressed), and what the game is to be given of them: on the select screen the choice of colours takes them */
uint8_t colors_controls(struct App *a, int seat, uint8_t pressed);
void colors_draw(struct App *a, uint32_t *fb);                        /* the choice, over the game's picture (320x240) */
bool colors_choosing(int seat);
/* a replay: what was chosen and when */
void colors_replay_write(FILE *f);
void colors_replay_read(FILE *f);            /* (at the end of the file: nothing there is no colours) */
void colors_replay_clear(void);
void colors_replay_trim(uint32_t frame);     /* a replay taken over: its colours from that frame on dropped */
void colors_replay_back(void);               /* a replay went back: its colours again from the start */

/* ---- for the editor ---- */
/* a character's picture `pose` (0 standing ...) in a set's colours, drawn `scale` times its size with its feet at
 * (x, y) on a canvas; blink: a colour (its place in the set) shown white instead, to find what it is the colour of;
 * all of a thing's, if `thing` is not NULL */
void colors_draw_pose(struct App *a, struct UiCanvas *c, int ch, int pose, const uint16_t col[COLOR_N], int x, int y, int scale, int blink, const ColorThing *thing);
uint32_t colors_rgb(uint16_t v);             /* 0x00RRGGBB */

#endif
