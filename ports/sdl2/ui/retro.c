/*
 * retro.c - the menus in the game's own look (Menu Style: Retro). Nothing of
 * the game is in this program: the letters and the frame are tiles read from
 * the user's ROM set as it is loaded, and their colours are the HUD's, taken
 * with the title screen's pictures (art.c, UiArt.hud).
 *
 * The game's 8x8 font lies in the tiles in ASCII order (tile n is character
 * n, from the space at 32 to the tilde at 126). Its letters are shaded by pen:
 * 12 to 15 the face from its top to its middle and back, 7 to 10 a shadow on
 * their right and below. Played in the HUD's own palettes they are the "1P"
 * and "INSERT COIN" gold (0x1a) or the "CREDIT" lilac (0x19); any other
 * colour is shaded the same way.
 *
 * The frames are the character select's, in that screen's colours (read from
 * the program): the grey and beige one round the players' big portraits for
 * the menus' boxes, and the gold box it writes "MOVE STICK TO SELECT PLAYER."
 * in for page titles and achievements. Corners and edges that repeat make a
 * box of any size.
 */
#include "ui.h"
#include <string.h>

#define FONT_FIRST 32
#define FONT_N 96
static uint8_t font_pen[FONT_N][64];
/* the frame: the box round "MOVE STICK TO SELECT PLAYER." on the character select (its third playfield): a straight
 * gold line three pixels thick, its top corners cut; the bottom corners take two tiles each. Pens 0-2 are the screen's
 * green behind it (not drawn), 3 its inside, 11-14 the gold */
enum { F_TL, F_TOP, F_TR, F_LEFT, F_RIGHT, F_BL, F_BL2, F_BOT, F_BR2, F_BR, F_PIECES };
static uint8_t frame_pen[F_PIECES][64];
static const unsigned frame_tile[F_PIECES] = { 0x8ad, 0x865, 0x867, 0x8af, 0x868, 0x8b0, 0x8b1, 0x88e, 0x86a, 0x86b };
/* its colours: the program's sixteen for that screen (the same place in all three sets) */
#define FRAME_PALETTE 0x21ac3
static uint32_t frame_rgb[16];
static bool frame_rgb_ok;
/* the plain frame (everything but page titles and achievements): the grey and beige one round each player's big
 * portrait on the same screen, its corners rounded. Pens 0-5 are the screen behind it, 6-10 its inside, 11-15 the
 * frame. Its foot is hidden under the "PLAYER 1" plate in the game, so the bottom is its top turned over */
enum { P_TL, P_TL2, P_TOP, P_TR2, P_TR, P_LEFT, P_RIGHT, P_PIECES };
static uint8_t plain_pen[P_PIECES][64];
static const unsigned plain_tile[P_PIECES] = { 0x88f, 0x890, 0x86d, 0x872, 0x873, 0x89b, 0x878 };
#define PLAIN_PALETTE 0x21b63
static uint32_t plain_rgb[16];
static bool plain_rgb_ok;

static bool read_palette(const uint8_t *maincpu, unsigned at, uint32_t out[16])
{
	for (int p = 0; p < 16; p++) {
		/* (xBGR, five bits each, little-endian words) */
		const unsigned w = maincpu[at + 2 * p] | (maincpu[at + 2 * p + 1] << 8);
		const unsigned r = w & 31, g = (w >> 5) & 31, b = (w >> 10) & 31;
		out[p] = ((r << 3 | r >> 2) << 16) | ((g << 3 | g >> 2) << 8) | (b << 3 | b >> 2);
	}
	return (out[15] & 0xffffff) == 0xffffff;   /* (both end in white: a set laid out otherwise would not) */
}
static bool have_tiles, want;
static uint32_t tiles_id;

static void decode(const uint8_t *g, unsigned code, uint8_t *out)
{
	/* as the board's charlayout: four planes a quarter of the region apart, the first the highest bit */
	const unsigned q = 0x40000;
	for (unsigned y = 0; y < 8; y++) {
		const unsigned o = code * 8 + y;
		const uint8_t b3 = g[3 * q + o], b2 = g[2 * q + o], b1 = g[q + o], b0 = g[o];
		for (unsigned x = 0; x < 8; x++) {
			const unsigned bit = 7 - x;
			out[y * 8 + x] = (uint8_t)((((b3 >> bit) & 1) << 3) | (((b2 >> bit) & 1) << 2) | (((b1 >> bit) & 1) << 1) | ((b0 >> bit) & 1));
		}
	}
}

void ui_retro_source(const uint8_t *gfx1, const uint8_t *maincpu, uint32_t id)
{
	if (!gfx1) { have_tiles = false; return; }
	if (have_tiles && id == tiles_id) return;
	for (int i = 0; i < FONT_N; i++) decode(gfx1, FONT_FIRST + i, font_pen[i]);
	for (int i = 0; i < F_PIECES; i++) decode(gfx1, frame_tile[i], frame_pen[i]);
	for (int i = 0; i < P_PIECES; i++) decode(gfx1, plain_tile[i], plain_pen[i]);
	frame_rgb_ok = maincpu && read_palette(maincpu, FRAME_PALETTE, frame_rgb);
	plain_rgb_ok = maincpu && read_palette(maincpu, PLAIN_PALETTE, plain_rgb);
	/* (a set whose font is not where Hook's is: its "A" would be empty) */
	int lit = 0;
	for (int k = 0; k < 64; k++) lit += font_pen['A' - FONT_FIRST][k] != 0;
	have_tiles = lit > 8;
	tiles_id = id;
}

static struct { int x, y, w, h; uint32_t fill; bool on; } last_box;
void ui_set_retro(bool on) { want = on; last_box.on = false; }   /* (each frame: no box of writing yet) */

bool ui_retro(void)
{
	const UiArt *a = ui_get_art();
	return want && have_tiles && a && a->hud_ok;
}

/* Everything on one grid, as a game's screen is: RETRO_GRID canvas pixels to one of the font's or frame's pixels
 * (a page's title, or anything as large, twice that) */
int ui_retro_scale(float size)
{
	return size >= 56.0f ? 2 * RETRO_GRID : RETRO_GRID;
}

/* ---- colours ------------------------------------------------------------------------------ */
static uint32_t scale_rgb(uint32_t c, float k)
{
	int r = (int)(((c >> 16) & 255) * k), g = (int)(((c >> 8) & 255) * k), b = (int)((c & 255) * k);
	if (r > 255) r = 255;
	if (g > 255) g = 255;
	if (b > 255) b = 255;
	return (uint32_t)(r << 16 | g << 8 | b);
}

static uint32_t mix_rgb(uint32_t a, uint32_t b, float k)
{
	int r = (int)(((a >> 16) & 255) * (1 - k) + ((b >> 16) & 255) * k), g = (int)(((a >> 8) & 255) * (1 - k) + ((b >> 8) & 255) * k),
		bl = (int)((a & 255) * (1 - k) + (b & 255) * k);
	return (uint32_t)(r << 16 | g << 8 | bl);
}

/* the sixteen colours for writing in `argb` (alpha in each): the HUD's gold for golds, its lilac for whites and creams,
 * any other colour shaded as the game shades them */
static void ramp(uint32_t argb, uint32_t out[16])
{
	const UiArt *a = ui_get_art();
	const int r = (argb >> 16) & 255, g = (argb >> 8) & 255, b = argb & 255;
	const uint32_t al = argb & 0xff000000u;
	const uint32_t *hud = NULL;
	if (a && a->hud_ok) {
		if (r > 200 && g > 140 && g < 235 && b < 170) hud = &a->hud[16];            /* gold */
		else if (r > 195 && g > 195 && b > 175) hud = &a->hud[0];                    /* white, cream */
	}
	if (hud) {
		for (int p = 0; p < 16; p++) out[p] = al | hud[p];
		return;
	}
	const uint32_t c = argb & 0xffffff;
	for (int p = 0; p < 16; p++) out[p] = al | c;
	out[7] = al | scale_rgb(c, 0.16f);
	out[8] = al | scale_rgb(c, 0.22f);
	out[9] = al | scale_rgb(c, 0.28f);
	out[10] = al | scale_rgb(c, 0.34f);
	out[11] = al | scale_rgb(c, 0.6f);
	out[12] = al | scale_rgb(c, 0.74f);
	out[13] = al | scale_rgb(c, 0.87f);
	out[14] = al | c;
	out[15] = al | mix_rgb(c, 0xffffff, 0.45f);
}

/* ---- the font ------------------------------------------------------------------------------- */
static int glyph_of(char ch)
{
	unsigned char u = (unsigned char)ch;
	if (u >= 'a' && u <= 'z') u = (unsigned char)(u - 32);   /* (the game writes in capitals) */
	if (u < FONT_FIRST || u >= FONT_FIRST + FONT_N - 1) u = '?';
	return u - FONT_FIRST;
}

int ui_retro_text_width(float size, const char *s)
{
	return (int)strlen(s) * 8 * ui_retro_scale(size);
}

static void pens_block(UiCanvas *c, const uint8_t *pens, int x, int y, int s, const uint32_t *col, bool flip)
{
	for (int py = 0; py < 8; py++)
		for (int px = 0; px < 8; px++) {
			const uint8_t p = pens[py * 8 + (flip ? 7 - px : px)];
			if (p) ui_fill_rect(c, x + px * s, y + py * s, s, s, col[p]);
		}
}

int ui_retro_text(UiCanvas *c, float size, int x, int y, const char *s, uint32_t argb, uint32_t shadow)
{
	const int sc = ui_retro_scale(size);
	/* as high in its line as the drawn fonts' letters: their middle a little below half the size */
	const int gy = y + (int)(size * 0.56f) - 4 * sc;
	uint32_t col[16], dark[16];
	ramp(argb, col);
	const int sa = (int)((shadow >> 24) * ((argb >> 24) / 255.0f));
	for (int p = 0; p < 16; p++) dark[p] = (uint32_t)sa << 24;
	int gx = x;
	for (const char *p = s; *p; p++, gx += 8 * sc) {
		if (*p == ' ') continue;
		const uint8_t *pens = font_pen[glyph_of(*p)];
		if (sa) pens_block(c, pens, gx + sc, gy + sc, sc, dark, false);   /* a shadow a pixel down and to the right */
		pens_block(c, pens, gx, gy, sc, col, false);
	}
	return (int)strlen(s) * 8 * sc;
}

/* ---- the frame ------------------------------------------------------------------------------ */
static void piece_pens(UiCanvas *c, const uint8_t *pens, int x, int y, int s, const uint32_t *col, bool flip, bool turn, int clip_w, int clip_h)
{
	for (int py = 0; py < 8 && py * s < clip_h; py++)
		for (int px = 0; px < 8 && px * s < clip_w; px++) {
			const uint8_t p = pens[(turn ? 7 - py : py) * 8 + (flip ? 7 - px : px)];
			if (!(col[p] >> 24)) continue;
			int w = s, h = s;
			if (px * s + w > clip_w) w = clip_w - px * s;
			if (py * s + h > clip_h) h = clip_h - py * s;
			ui_fill_rect(c, x + px * s, y + py * s, w, h, col[p]);
		}
}

static void piece(UiCanvas *c, int k, int x, int y, int s, const uint32_t *col, bool flip, int clip_w, int clip_h)
{
	piece_pens(c, frame_pen[k], x, y, s, col, flip, false, clip_w, clip_h);
}

static void plain_frame(UiCanvas *c, int x, int y, int w, int h, int s, uint32_t fill)
{
	const UiArt *a = ui_get_art();
	uint32_t col[16];
	for (int p = 0; p < 16; p++) col[p] = 0xff000000u | (plain_rgb_ok ? plain_rgb[p] : a->hud[p]);
	for (int p = 0; p <= 5; p++) col[p] = 0;      /* (the screen behind it) */
	for (int p = 6; p <= 10; p++) col[p] = fill;  /* (its inside) */
	const int T = 8 * s;
	if (w < 4 * T) w = 4 * T;
	if (h < 2 * T) h = 2 * T;
	if (w > 2 * T && h > 2 * T) ui_fill_rect(c, x + T, y + T, w - 2 * T, h - 2 * T, fill);
	for (int xx = T; xx < w - T; xx += T) {
		const int cw = w - T - xx < T ? w - T - xx : T;
		const int k = xx == T ? P_TL2 : xx + T >= w - T && cw == T ? P_TR2 : P_TOP;
		piece_pens(c, plain_pen[k], x + xx, y, s, col, false, false, cw, T);
		piece_pens(c, plain_pen[k], x + xx, y + h - T, s, col, false, true, cw, T);
	}
	for (int yy = T; yy < h - T; yy += T) {
		const int ch = h - T - yy < T ? h - T - yy : T;
		piece_pens(c, plain_pen[P_LEFT], x, y + yy, s, col, false, false, T, ch);
		piece_pens(c, plain_pen[P_RIGHT], x + w - T, y + yy, s, col, false, false, T, ch);
	}
	piece_pens(c, plain_pen[P_TL], x, y, s, col, false, false, T, T);
	piece_pens(c, plain_pen[P_TR], x + w - T, y, s, col, false, false, T, T);
	piece_pens(c, plain_pen[P_TL], x, y + h - T, s, col, false, true, T, T);
	piece_pens(c, plain_pen[P_TR], x + w - T, y + h - T, s, col, false, true, T, T);
}

void ui_retro_frame(UiCanvas *c, int x, int y, int w, int h, int s, uint32_t fill, bool gold)
{
	const UiArt *a = ui_get_art();
	if (!have_tiles || !a || !a->hud_ok) { ui_fill_rect(c, x, y, w, h, fill); return; }
	if (!gold) { plain_frame(c, x, y, w, h, s, fill); return; }
	uint32_t col[16];
	for (int p = 0; p < 16; p++) col[p] = 0xff000000u | (frame_rgb_ok ? frame_rgb[p] : a->hud[16 + p]);
	col[0] = col[1] = col[2] = 0;   /* (the screen behind it) */
	col[3] = fill;                   /* (its inside: as asked, so it can let the picture show through) */
	const int T = 8 * s;
	if (w < 3 * T) w = 3 * T;
	if (h < 2 * T) h = 2 * T;
	/* the inside between the tiles, then the edges repeating, then the corners over their ends */
	if (w > 2 * T && h > 2 * T) ui_fill_rect(c, x + T, y + T, w - 2 * T, h - 2 * T, fill);
	for (int xx = T; xx < w - T; xx += T) {
		const int cw = w - T - xx < T ? w - T - xx : T;
		const bool by_left = xx == T, by_right = xx + T >= w - T;
		piece(c, F_TOP, x + xx, y, s, col, false, cw, T);
		piece(c, by_left ? F_BL2 : by_right && cw == T ? F_BR2 : F_BOT, x + xx, y + h - T, s, col, false, cw, T);
	}
	for (int yy = T; yy < h - T; yy += T) {
		const int ch = h - T - yy < T ? h - T - yy : T;
		piece(c, F_LEFT, x, y + yy, s, col, false, T, ch);
		piece(c, F_RIGHT, x + w - T, y + yy, s, col, false, T, ch);
	}
	piece(c, F_TL, x, y, s, col, false, T, T);
	piece(c, F_TR, x + w - T, y, s, col, false, T, T);
	piece(c, F_BL, x, y + h - T, s, col, false, T, T);
	piece(c, F_BR, x + w - T, y + h - T, s, col, false, T, T);
}

/* ---- boxes of writing that fit their writing ------------------------------------------------- */

void ui_retro_box(UiCanvas *c, int x, int y, int w, int h, uint32_t fill)
{
	ui_retro_frame(c, x, y, w, h, RETRO_GRID, fill, false);
	last_box.x = x; last_box.y = y; last_box.w = w; last_box.h = h; last_box.fill = fill; last_box.on = true;
}

int ui_retro_fit_box(UiCanvas *c, int x, int y, int need)
{
	/* writing that starts in the last box drawn: below its top's line, and the box made taller if the writing would run
	 * past its foot. Down, as far as the button prompts at the bottom (only what is below its old foot drawn again, so
	 * what is written in it stays); up as well only for writing at its top (a help box's one paragraph), the writing
	 * moved up with it */
	if (!last_box.on || x < last_box.x || x >= last_box.x + last_box.w || y < last_box.y || y >= last_box.y + last_box.h) return y;
	const int G = RETRO_GRID, T = 8 * G, head = 8 * G, foot_room = 8 * G, lowest = UI_H - 80;
	const bool at_top = y <= last_box.y + head + 4 * G;
	if (y < last_box.y + head) y = last_box.y + head;
	const int foot = last_box.y + last_box.h - foot_room;
	if (y + need <= foot) return y;
	int more = y + need - foot;
	int down = lowest - (last_box.y + last_box.h);
	if (down < 0) down = 0;
	if (down > more) down = more;
	if (down > 0) {
		const int old_foot = last_box.y + last_box.h;
		last_box.h += down;
		more -= down;
		ui_clip_rows(old_foot - T, last_box.y + last_box.h);
		ui_retro_frame(c, last_box.x, last_box.y, last_box.w, last_box.h, RETRO_GRID, last_box.fill, false);
		ui_clip_none();
	}
	if (more <= 0 || !at_top) return y;
	last_box.y -= more;
	last_box.h += more;
	ui_retro_frame(c, last_box.x, last_box.y, last_box.w, last_box.h, RETRO_GRID, last_box.fill, false);
	return y - more;
}
