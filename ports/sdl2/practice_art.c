/*
 * practice_art.c - Practice's panels, drawn into the game's own picture (see practice.h, PracticeView).
 *
 * Everything is drawn the way the game draws its own HUD, in its pixels and colours:
 *  - the lettering is the game's own 8x8 font, read at run time from the loaded tile graphics (the font sits at
 *    tile code = ASCII; its pens c-f are the letter, lit brightest in the middle row, and 7-a its shadow down and
 *    to the right), coloured through ramps taken from the HUD's palettes (gold: "1P"; lavender: the lives and
 *    score; the health bar's green) or made the same way;
 *  - the icons (stick arrows, a dot for the stick at rest, a tick) are drawn here as letter shapes and lit and
 *    shadowed the way the font's letters are, so they sit with the letters;
 *  - the name and the session's progress sit in a box of the HUD's own between the 1P and 2P boxes, built at run
 *    time from the same tiles as theirs (the flames along the top, the sides, the bottom), its name ("PRACTICE",
 *    "ALL CLEAR") in the flames where theirs says "1P";
 *  - the other boxes are built as the health bar is: a light edge (0x9cadff), the fill, a light edge, a shadow
 *    (0x313194) under it; what is behind the inputs is darkened by a dither, as the board has no see-through colours.
 * Nothing of the ROM's is kept in this file: only where to find it.
 *
 * Where (320x240):
 *  - the PRACTICE box: x 84-235, rows 0-39 (as high as the 1P and 2P boxes): the combo's name (two lines of 17
 *    letters at most), and under it a bar of one segment per combo of the list (green: landed this session; gold:
 *    the one being tried) with "3/11";
 *  - the steps: a row of boxes from row 41 (12 high), centred on x 160 as far as the inputs let them, a pointer
 *    under the one to do next; under them (row 56) that step's name, or "COMBO!" (twice as big, rows 56-71) and
 *    the combo the game goes on to (row 74), or "DROPPED" and the step;
 *  - the inputs: a column at the left, x 1-48, from row 39 (12 rows of 9), lower by a row of letters under the
 *    "DEMO" / "REC" tags (row 41); all of it 10 rows lower when Plus's EX bar is under the 1P box.
 * (With the top taken by a game for four's boxes, the name and the bar go under the HUD, and the steps under them.)
 */
#include "practice.h"
#include "app.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>

#define W M92_SCREEN_W
#define H M92_SCREEN_H

/* ---- colours ------------------------------------------------------------------------------------------------ */
/* a ramp: the colour of each of the font's pens (0: clear); 7-a the shadow, c-f the letter */
typedef struct { uint32_t pen[16]; } Ramp;
#define RAMP(s7, s8, s9, sa, c, d, e, f) { { 0, 0, 0, 0, 0, 0, 0, s7, s8, s9, sa, c, c, d, e, f } }
static const Ramp GOLD = RAMP(0x313194, 0x4242a5, 0x5252b5, 0x6363c6, 0xde9c00, 0xefce00, 0xffff00, 0xffffff);   /* "1P" */
static const Ramp LAV = RAMP(0x210000, 0x420000, 0x630000, 0x840000, 0x9c9cff, 0xbdbdff, 0xdedeff, 0xffffff);    /* the score */
static const Ramp DIM = RAMP(0x100808, 0x210000, 0x310000, 0x420000, 0x5252b5, 0x6363c6, 0x7b7bff, 0x9c9cff);
static const Ramp GREEN = RAMP(0x002100, 0x003100, 0x004200, 0x005200, 0x008400, 0x63a500, 0x7bff00, 0xffffff);
static const Ramp FIRE = RAMP(0x210000, 0x420000, 0x630000, 0x840000, 0x940000, 0xf78c00, 0xffde00, 0xffffff);  /* the frames' flames */
static const Ramp RED = RAMP(0x100000, 0x210000, 0x310000, 0x420000, 0xc60000, 0xff3131, 0xff7b7b, 0xffffff);

#define EDGE 0x9cadff
#define SHADOW 0x313194
#define NAVY0 0x181842
#define NAVY2 0x29295a

static uint32_t *fbuf;
static uint8_t *mbuf, side;   /* on a wider picture: in its middle, or (the inputs) at its left edge */
static void put(int x, int y, uint32_t c)
{
	if (x < 0 || x >= W || y < 0 || y >= H) return;
	fbuf[y * W + x] = c;
	if (mbuf) mbuf[y * W + x] = side;
}
static void fill(int x, int y, int w, int h, uint32_t c) { for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) put(x + i, y + j, c); }
/* half the dots darkened (the board has no see-through colours: a dither) */
static void shade(int x, int y, int w, int h, uint32_t c) { for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) if (((x + i) ^ (y + j)) & 1) put(x + i, y + j, c); }

/* ---- the game's letters, and icons made like them ------------------------------------------------------------- */
static M92 *gm;
static bool font_ok;
static int glyph_pen(unsigned ch, int x, int y)
{
	if (ch < 0x20 || ch > 0x7e || !font_ok) return 0;
	return m92_tile(gm, ch)[y * 8 + x];
}
/* the font's own light: each row of a letter its pen (c top, f the middle, c the bottom), each row of the shadow its */
static const uint8_t body_row[8] = { 0xc, 0xd, 0xe, 0xf, 0xe, 0xd, 0xc, 0xc };
static const uint8_t shadow_row[8] = { 0x7, 0x7, 0x8, 0x9, 0xa, 0x9, 0x8, 0x7 };

/* an icon: 7 rows of 7 ('#' the shape), lit and shadowed as a letter */
typedef const char *Icon[7];
static const Icon IC_R = { "...#...", "...##..", "######.", "#######", "######.", "...##..", "...#..." };
static const Icon IC_L = { "...#...", "..##...", ".######", "#######", ".######", "..##...", "...#..." };
static const Icon IC_U = { "...#...", "..###..", ".#####.", "#######", "..###..", "..###..", "..###.." };
static const Icon IC_D = { "..###..", "..###..", "..###..", "#######", ".#####.", "..###..", "...#..." };
static const Icon IC_UR = { ".######", "..#####", "...####", "..#####", ".###.##", "###...#", ".#....." };
static const Icon IC_UL = { "######.", "#####..", "####...", "#####..", "##.###.", "#...###", ".....#." };
static const Icon IC_DR = { ".#.....", "###...#", ".###.##", "..#####", "...####", "..#####", ".######" };
static const Icon IC_DL = { ".....#.", "#...###", "##.###.", "#####..", "####...", "#####..", "######." };
static const Icon IC_N = { ".......", ".......", "..###..", "..###..", "..###..", ".......", "......." };
static const Icon IC_TICK = { "......#", ".....##", "#...###", "##.###.", "#####..", ".###...", "..#...." };
static const Icon IC_X = { "##...##", "###.###", ".#####.", "..###..", ".#####.", "###.###", "##...##" };
static const Icon IC_DOT = { ".......", "..###..", ".#####.", ".#####.", ".#####.", "..###..", "......." };

static bool icon_at(const Icon ic, int x, int y) { return x >= 0 && x < 7 && y >= 0 && y < 7 && ic[y][x] == '#'; }
static void draw_icon(int x0, int y0, const Icon ic, const Ramp *r)
{
	for (int y = 0; y < 8; y++)
		for (int x = 0; x < 8; x++) {
			if (icon_at(ic, x, y)) put(x0 + x, y0 + y, r->pen[body_row[y]]);
			else if (icon_at(ic, x - 1, y - 1)) put(x0 + x, y0 + y, r->pen[shadow_row[y]]);
		}
}
/* a letter of the game's font; big: each dot doubled (as the game's own big lettering is built) */
void overlay_text(uint32_t *fb, int w, int h, int x, int y, const char *s, uint32_t color);
static void draw_char(int x0, int y0, char ch, const Ramp *r, int big)
{
	if (!font_ok) {   /* (a ROM set without the font where it should be: the program's own little letters) */
		const char t[2] = { ch, 0 };
		overlay_text(fbuf, W, H, x0, y0, t, r->pen[0xe]);
		return;
	}
	const int s = big ? 2 : 1;
	for (int y = 0; y < 8; y++)
		for (int x = 0; x < 8; x++) {
			const int p = glyph_pen((unsigned char)ch, x, y);
			if (p) fill(x0 + x * s, y0 + y * s, s, s, r->pen[p]);
		}
}
/* a letter at any whole size (the countdown's numbers) */
static void draw_char_n(int x0, int y0, char ch, const Ramp *r, int scale)
{
	if (!font_ok) { const char t[2] = { ch, 0 }; overlay_text(fbuf, W, H, x0, y0, t, r->pen[0xe]); return; }
	for (int y = 0; y < 8; y++)
		for (int x = 0; x < 8; x++) {
			const int p = glyph_pen((unsigned char)ch, x, y);
			if (p) fill(x0 + x * scale, y0 + y * scale, scale, scale, r->pen[p]);
		}
}
static int text_w(const char *s, int big) { return (int)strlen(s) * 8 * (big ? 2 : 1); }
static void draw_text(int x, int y, const char *s, const Ramp *r, int big)
{
	for (; *s; s++, x += 8 * (big ? 2 : 1)) draw_char(x, y, (char)toupper((unsigned char)*s), r, big);
}
static void draw_text_c(int cx, int y, const char *s, const Ramp *r, int big) { draw_text(cx - text_w(s, big) / 2, y, s, r, big); }

/* ---- the stick and buttons ---------------------------------------------------------------------------------- */
enum { K_R = 0x01, K_L = 0x02, K_D = 0x04, K_U = 0x08, K_S = 0x10, K_J = 0x40, K_A = 0x80 };
static const char *const *stick_icon(uint8_t b)
{
	const bool r = b & K_R, l = b & K_L, u = b & K_U, d = b & K_D;
	if (u && r) return IC_UR;
	if (u && l) return IC_UL;
	if (d && r) return IC_DR;
	if (d && l) return IC_DL;
	if (u) return IC_U;
	if (d) return IC_D;
	if (r) return IC_R;
	if (l) return IC_L;
	return NULL;
}

/* the inputs: newest at the top; how long each was held, the stick, the buttons */
static void draw_inputs(const PracticeView *v, int x, int y, int rows)
{
	const int n = v->nhist < rows ? v->nhist : rows;
	if (n > 0) {   /* behind them: half the dots darkened, in a light edge */
		const int bx = x - 2, by = y - 2, bw = 47, bh = 9 * n + 3;   /* (as many rows as there are) */
		shade(bx + 1, by + 1, bw - 2, bh - 2, NAVY0);
		fill(bx, by, bw, 1, EDGE); fill(bx, by + bh - 1, bw, 1, EDGE);
		fill(bx, by + 1, 1, bh - 2, EDGE); fill(bx + bw - 1, by + 1, 1, bh - 2, EDGE);
		fill(bx + 1, by + bh, bw, 1, SHADOW); fill(bx + bw, by + 1, 1, bh, SHADOW);
	}
	for (int i = 0; i < v->nhist && i < rows; i++, y += 9) {
		const uint8_t b = v->hist[i].bits;
		const Ramp *num = i == 0 ? &GOLD : &LAV;
		char t[4];
		snprintf(t, sizeof(t), "%2d", v->hist[i].frames > 99 ? 99 : v->hist[i].frames);
		draw_text(x, y, t, num, 0);
		const char *const *st = stick_icon(b);
		draw_icon(x + 18, y, st ? st : IC_N, st ? &LAV : &DIM);
		if (b & K_A) draw_char(x + 27, y, 'A', &FIRE, 0);
		if (b & K_J) draw_char(x + 35, y, 'J', &GOLD, 0);
		if (b & K_S) draw_char(x + (b & K_A ? 35 : 27), y, 'S', &GREEN, 0);   /* (the Super button: room for two letters) */
	}
}

/* ---- the combo's steps --------------------------------------------------------------------------------------- */
/* a step's keys as icons: F B U D, A, J, ~ held */
static int step_icons(const PracticeView *v, int i, int x, int y, bool draw, const Ramp *only)
{
	int n = 0;
	const char *k = v->step[i].keys;
	/* the stick first, as one arrow (forward the way the player faces: drawn to the right) */
	uint8_t b = 0;
	for (const char *p = k; *p; p++) b |= *p == 'F' ? K_R : *p == 'B' ? K_L : *p == 'U' ? K_U : *p == 'D' ? K_D : 0;
	const char *const *st = stick_icon(b);
	if (st) { if (draw) draw_icon(x + 8 * n, y, st, only ? only : &LAV); n++; }
	if (strchr(k, 'A')) { if (draw) draw_char(x + 8 * n, y, 'A', only ? only : &FIRE, 0); n++; }
	if (strchr(k, 'J')) { if (draw) draw_char(x + 8 * n, y, 'J', only ? only : &GOLD, 0); n++; }
	if (strchr(k, 'S')) { if (draw) draw_char(x + 8 * n, y, 'S', only ? only : &GREEN, 0); n++; }
	if (v->step[i].hold) { if (draw) draw_char(x + 8 * n, y, '~', only ? only : &LAV, 0); n++; }
	if (!n) { if (draw) draw_icon(x, y, IC_N, only ? only : &DIM); n = 1; }
	return n;
}
enum { CELL_H = 12 };
static int cell_w(const PracticeView *v, int i) { return 8 * step_icons(v, i, 0, 0, false, NULL) + 3; }

/* a box as the health bar is built: light edge, fill, light edge, shadow under */
static void box(int x, int y, int w, int h, uint32_t edge, uint32_t f0, uint32_t f1)
{
	fill(x, y, w, 1, edge);
	fill(x, y + h - 2, w, 1, edge);
	fill(x, y + 1, 1, h - 3, edge);
	fill(x + w - 1, y + 1, 1, h - 3, edge);
	for (int j = 1; j < h - 2; j++) for (int i = 1; i < w - 1; i++) put(x + i, y + j, ((x + i) ^ (y + j)) & 1 ? f1 : f0);
	fill(x + 1, y + h - 1, w, 1, SHADOW);
	fill(x + w, y + 1, 1, h - 1, SHADOW);
}

/* the steps in a row between x left and right (as many as there is room for, around the one to do next);
 * returns the middle of the row */
static int draw_steps(const PracticeView *v, int left, int right, int y, int frame)
{
	const int n = v->nsteps, more = v->landed > 0 && !v->recording ? 26 : 0;   /* (room for "x3" after them) */
	int gap = 4, s0 = 0, s1 = n;
	int total = 0;
	for (int i = 0; i < n; i++) total += cell_w(v, i) + (i ? gap : 0);
	if (total + more > right - left) {   /* closer together; then only some of them */
		gap = 2;
		total = 0;
		for (int i = 0; i < n; i++) total += cell_w(v, i) + (i ? gap : 0);
		const int room = right - left - more - 8;
		if (total > room) {
			const int at = v->recording ? n - 1 : v->jstep < n ? v->jstep : n - 1;
			s0 = s1 = at;
			total = 0;
			for (bool grew = true; grew;) {   /* (one more each side in turn, while they fit) */
				grew = false;
				if (s1 < n && total + cell_w(v, s1) + gap <= room) { total += cell_w(v, s1) + gap; s1++; grew = true; }
				if (s0 > 0 && total + cell_w(v, s0 - 1) + gap <= room) { s0--; total += cell_w(v, s0) + gap; grew = true; }
			}
			total -= gap;
		}
	}
	int cx = 160;
	if (cx - total / 2 < left) cx = left + total / 2;
	if (cx + (total + 1) / 2 + more > right) cx = right - more - (total + 1) / 2;
	int x = cx - total / 2;
	if (s0 > 0) for (int k = 0; k < 3; k++) put(x - 3 - 2 * k, y + 5, EDGE);   /* (more before) */
	for (int i = s0; i < s1; i++) {
		const int w = cell_w(v, i);
		const bool done = v->flash_combo > 0 || i < v->jstep;
		const bool next = !done && i == v->jstep && !v->recording;
		const bool dropped = v->flash_drop > 0 && i == v->dropped_at;
		uint32_t edge = EDGE, f0 = NAVY0, f1 = NAVY2;
		if (done) { f0 = 0x004200; f1 = 0x006b00; }
		if (next) edge = (frame & 8) ? 0xffffff : 0xf7ad31;
		if (dropped) { f0 = 0x420000; f1 = 0x840000; edge = (frame & 4) ? 0xff3131 : EDGE; }
		box(x, y, w, CELL_H, edge, f0, f1);
		step_icons(v, i, x + 2, y + 2, true, dropped ? &LAV : done ? &GREEN : next || v->recording ? NULL : &DIM);
		if (next) {   /* under it, a pointer */
			const int px = x + w / 2;
			const uint32_t pc = (frame & 8) ? 0xffffff : 0xf7ad31;
			put(px, y + CELL_H, pc); fill(px - 1, y + CELL_H + 1, 3, 1, pc); put(px + 2, y + CELL_H + 1, SHADOW); put(px + 1, y + CELL_H, SHADOW);
		}
		if (dropped && (frame & 8)) draw_icon(x + (w - 7) / 2, y + 2, IC_X, &RED);
		if (i + 1 < s1 && gap >= 4) {   /* the way on: a little arrow */
			const int ax = x + w + 1, ay = y + 3;
			put(ax, ay, EDGE); put(ax, ay + 1, EDGE); put(ax + 1, ay + 1, EDGE); put(ax, ay + 2, EDGE); put(ax + 1, ay + 2, EDGE); put(ax + 2, ay + 2, 0xffffff);
			put(ax, ay + 3, EDGE); put(ax + 1, ay + 3, EDGE); put(ax, ay + 4, EDGE);
		}
		x += w + gap;
	}
	if (s1 < n) for (int k = 0; k < 3; k++) put(x + 1 + 2 * k, y + 5, EDGE);   /* (more after) */
	if (more) {   /* landed so many times: "x3" */
		char t[8];
		snprintf(t, sizeof(t), "%d", v->landed > 99 ? 99 : v->landed);
		const int tx = x + (s1 < n ? 6 : 0) + 1;
		draw_char(tx, y + 2, 'x', &GOLD, 0);
		draw_text(tx + 8, y + 2, t, &GOLD, 0);
	}
	return cx;
}

/* ---- the HUD's own box, as the 1P and 2P boxes are built --------------------------------------------------- */
/* their tiles (the playfield the HUD is drawn on): the flames along the top (a corner, then pieces), the sides
 * (three rows), the bottom (a corner, eight pieces, a corner); the right half is the left mirrored */
static const uint32_t HUD_PAL[16] = { 0, 0x000000, 0x940000, 0xf78c00, 0x006b00, 0x7bbd7b, 0x9cadff, 0x313194,
	0x4242a5, 0x5252b5, 0x6363c6, 0xce6b00, 0xde9c00, 0xefce00, 0xffff00, 0xffffff };   /* the HUD's colours */
static void draw_tile(int x0, int y0, unsigned code, bool flipx)
{
	const uint8_t *t = m92_tile(gm, code);
	for (int y = 0; y < 8; y++)
		for (int x = 0; x < 8; x++) {
			const uint8_t p = t[y * 8 + (flipx ? 7 - x : x)];
			if (p) put(x0 + x, y0 + y, HUD_PAL[p]);
		}
}
/* a box of cols x 5 tiles at (x, y), its name (the HUD's "1P") in the flames along the top */
static void hud_box(int x, int y, int cols, const char *label, const Ramp *lr)
{
	static const unsigned top_l[] = { 0x830, 0x831, 0x832, 0xc03, 0xc04, 0x831, 0x830, 0x832 };
	const int L = (int)strlen(label), lstart = (cols - L) / 2;
	for (int c = 0; c < cols; c++) {
		const int X = x + 8 * c;
		/* the top: flames but where the name is */
		if (c < lstart || c >= lstart + L) {
			const bool right = c >= lstart + L;
			const int k = right ? cols - 1 - c : c;   /* (from its own end) */
			draw_tile(X, y, k == 0 ? 0x82f : top_l[(k - 1) % 8], right);
		}
		/* the sides and the bottom */
		if (c == 0) { draw_tile(X, y + 8, 0x330, false); draw_tile(X, y + 16, 0x33a, false); draw_tile(X, y + 24, 0x344, false); draw_tile(X, y + 32, 0x34e, false); }
		else if (c == cols - 1) { draw_tile(X, y + 8, 0x339, false); draw_tile(X, y + 16, 0x343, false); draw_tile(X, y + 24, 0x34d, false); draw_tile(X, y + 32, 0x357, false); }
		else draw_tile(X, y + 32, 0x34f + (unsigned)((c - 1) % 8), false);
	}
	draw_text(x + 8 * lstart, y, label, lr, 0);
}

/* ---- the name and the session's progress ------------------------------------------------------------------- */
/* the name in up to two lines of n letters (broken at a space) */
static int wrap(const char *s, int n, char l1[40], char l2[40])
{
	const int len = (int)strlen(s);
	l1[0] = l2[0] = 0;
	if (len <= n) { snprintf(l1, 40, "%s", s); return 1; }
	int cut = n;
	while (cut > 0 && s[cut] != ' ') cut--;
	if (cut == 0) cut = n;
	snprintf(l1, 40, "%.*s", cut, s);
	const char *r = s + cut;
	while (*r == ' ') r++;
	if ((int)strlen(r) <= n) snprintf(l2, 40, "%s", r);
	else snprintf(l2, 40, "%.*s.", n - 1, r);
	return 2;
}

/* the combo the game goes on to after this one is landed (as practice.c chooses it: the next along not yet
 * landed, or, all landed, simply the next); -1 when it stays */
static int next_combo(const PracticeView *v)
{
	/* (practice.c's choice, given in the view) */
	return v->next_index >= 0 && v->next_index < v->list_n && v->next_index != v->list_cur ? v->next_index : -1;
}

/* the list as a bar in the manner of the health bar: a segment for each combo, those landed lit green as the
 * health is, the one being tried picked out in gold (and, as one is landed, the one coming next) */
static void draw_progress(const PracticeView *v, int x, int y, int w, int frame)
{
	const int n = v->list_n;
	if (n <= 0) return;
	static const uint32_t green[5] = { 0x006b00, 0x7bbd7b, 0xffffff, 0x7bbd7b, 0x006b00 };   /* the health bar's */
	static const uint32_t gold[5] = { 0x944a00, 0xf7ad31, 0xffffff, 0xf7ad31, 0x944a00 };    /* the super bar's */
	static const uint32_t none[5] = { 0x181842, 0x212152, 0x29295a, 0x212152, 0x181842 };
	const int seg = (w - 1) / n, bw = seg * n + 1;
	for (int yy = 0; yy < 8; yy++)
		for (int xx = -1; xx <= bw; xx++) {
			const int X = x + xx, Y = y + yy;
			uint32_t c;
			if (yy == 7) c = SHADOW;
			else if (xx < 0 || xx == bw) c = yy == 0 || yy == 6 ? SHADOW : EDGE;
			else if (yy == 0 || yy == 6) c = EDGE;
			else if (xx % seg == 0) c = EDGE;   /* between segments */
			else {
				const int k = xx / seg;
				const int nx = v->flash_combo > 0 ? next_combo(v) : -1;
				const bool cur = nx >= 0 ? k == nx : k == v->list_cur, done = k < n && v->list[k].done && !(nx >= 0 && k == nx);
				const bool lit = k == v->list_cur && done && v->flash_combo > 0 && (frame & 4);
				if (lit) c = 0xffffff;
				else if (done) c = green[yy - 1];
				else if (cur) c = (frame & 16) ? gold[yy - 1] : none[yy - 1];
				else c = none[yy - 1];
			}
			put(X, Y, c);
		}
}

/* the name and the progress in a box of the HUD's own between the 1P and 2P boxes (inside: 17 letters by three
 * rows); or, the top taken (a game for four), the same without the box under the HUD */
static void draw_top(const PracticeView *v, int x0, int x1, int y, bool in_box, int frame)
{
	const int cx = (x0 + x1) / 2, chars = (x1 - x0) / 8;
	char l1[40], l2[40];
	const char *name = v->combo_name ? v->combo_name : "";
	const bool cur_done = v->list_cur >= 0 && v->list_cur < v->list_n && v->list[v->list_cur].done && !v->recording;
	if (in_box) {
		const bool all = v->list_n > 0 && v->list_done >= v->list_n && !v->recording;
		hud_box(x0 - 8, y - 8, chars + 2, all ? "ALL CLEAR" : "PRACTICE", &GOLD);
	}
	const int lines = wrap(name, chars, l1, l2);
	const Ramp *nr = v->recording ? &RED : &LAV;
	if (lines == 1) draw_text_c(cx, y + 4, l1, nr, 0);
	else { draw_text_c(cx, y - 1, l1, nr, 0); draw_text_c(cx, y + 7, l2, nr, 0); }   /* (a dot clear of the bar) */
	/* the progress: the bar, and how many of how many (a tick when the combo shown has been landed) */
	if (v->list_n > 0 && !v->recording) {
		char t[12];
		snprintf(t, sizeof(t), "%d/%d", v->list_done, v->list_n);
		const int tw = text_w(t, 0);
		int bw = (x1 - x0) - tw - 14;
		if (bw > 112) bw = 112;   /* (without the box: not too long) */
		bw = (bw - 1) / v->list_n * v->list_n + 1;   /* (as long as its segments make it) */
		const int bx = cx - (bw + 14 + tw) / 2;
		draw_progress(v, bx, y + 16, bw, frame);
		const int tx = bx + bw + 14;
		if (cur_done) draw_icon(tx - 11, y + 16, IC_TICK, &GREEN);
		draw_text(tx, y + 16, t, v->list_done >= v->list_n ? &GREEN : &LAV, 0);
	}
}

/* is the top of the screen between the 1P and 2P boxes free (no tiles of the HUD there: a game for four puts
 * more boxes there)? */
static uint16_t vw(const M92 *m, unsigned word) { word &= 0x7fff; return (uint16_t)(m->vram[word * 2] | (m->vram[word * 2 + 1] << 8)); }
static bool top_free(const M92 *m)
{
	const uint16_t ctl = m->pf_master_control[0];
	if (ctl & 0x10) return true;
	const int wide = (ctl & 0x04) != 0, width = wide ? 1024 : 512, cols = wide ? 128 : 64, dx = wide ? -256 : 0;
	for (int sy = 0; sy < 40; sy += 4) {
		const int y = sy + M92_VIS_Y0;
		int yscroll = -128 - (int)m->pf_control[0][0];
		yscroll = ((yscroll % 512) + 512) % 512;
		const int ty = ((y - yscroll) % 512 + 512) % 512;
		const int rs = (ctl & 0x40) ? vw(m, 0xf400 / 2 + (unsigned)ty) : m->pf_control[0][2];
		int xscroll = ((dx - rs) % width + width) % width;
		for (int sx = 92; sx < 228; sx += 8) {
			const int tx = ((sx + M92_VIS_X0 - xscroll) % width + width) % width;
			const unsigned w0 = 2u * (unsigned)((ty >> 3) * cols + (tx >> 3)) + m->pf_vram_base[0];
			const uint16_t at = vw(m, w0 + 1);
			if (((vw(m, w0) + ((at & 0x8000u) << 1)) & 0x7fff) != 0) return false;
		}
	}
	return true;
}


/* ---- all of it ---------------------------------------------------------------------------------------------- */
void practice_art_draw(const struct App *a, uint32_t *fb, uint8_t *mask)
{
	PracticeView v;
	practice_view(a, &v);
	if (!v.active || !a->m) return;
	fbuf = fb;
	mbuf = mask;
	gm = a->m;
	/* the font is there (a letter with its light and shadow pens) */
	font_ok = false;
	{
		const uint8_t *t = m92_tile(gm, 'A');
		int lit = 0, dark = 0;
		for (int i = 0; i < 64; i++) { lit += t[i] >= 0xc; dark += t[i] >= 7 && t[i] <= 0xa; }
		font_ok = lit > 8 && dark > 2;
	}
	const int frame = (int)gm->frame_number;
	const bool top = font_ok && top_free(gm);   /* (no font where it should be: no box tiles either) */

	/* the tags: the game playing the combo itself, or the player recording one */
	side = HUD_LEFT;
	const bool bar = a->sess.plus.on && a->sess.plus.moves;   /* (the EX bar is there, under the 1P box: what follows goes below it) */
	int ly = bar ? 51 : 41;
	if (v.demo) { if (frame & 16) draw_text(3, ly, "DEMO", &GOLD, 0); ly += 10; }
	if (v.recording) { if (frame & 16) draw_icon(3, ly, IC_DOT, &RED); draw_text(12, ly, "REC", &RED, 0); ly += 10; }
	if (v.demo || v.recording) ly++;
	if (v.show_inputs) draw_inputs(&v, 3, ly, 12);
	side = HUD_MIDDLE;

	/* before play begins, or a demo: 3, 2, 1, four times the size of the letters, on the floor in front of them (clear of both) */
	if (v.countdown > 0) {
		const int n = (v.countdown - 1) / PV_COUNT_STEP + 1, into = PV_COUNT_STEP - 1 - (v.countdown - 1) % PV_COUNT_STEP;
		const int scale = into < 4 ? 6 - into / 2 : 4;   /* (each comes in a little larger, and settles) */
		draw_char_n(W / 2 - 4 * scale, 188 - 4 * scale, (char)('0' + n), n == 1 ? &FIRE : &GOLD, scale);
	}

	if (v.have_combo) {
		const int left = v.show_inputs ? 50 : 4;
		int sy = 41;
		if (top) draw_top(&v, 92, 228, 8, true, frame);
		else { draw_top(&v, 183 - 96, 183 + 96, 41, false, frame); sy = 68; }
		const int cx = draw_steps(&v, left, 316, sy, frame);
		/* under the steps: the step to do next, or the flash */
		const int ny = sy + CELL_H + 3;
		if (v.flash_combo > 0) {
			if (v.flash_combo > 60 || (v.flash_combo & 4)) draw_text_c(cx, ny, "COMBO!", &GOLD, 1);
			const int nx = next_combo(&v);
			if (nx >= 0 && v.flash_combo <= 60 && v.list[nx].name) {   /* where the game goes on to */
				char t[64];
				snprintf(t, sizeof(t), "NEXT %s", v.list[nx].name);
				if (strlen(t) > 30) t[30] = 0;
				draw_text_c(cx, ny + 18, t, &LAV, 0);
			}
		} else if (v.flash_drop > 0) {
			const int d = v.dropped_at >= 0 && v.dropped_at < v.nsteps ? v.dropped_at : 0;
			const char *l = v.step[d].label ? v.step[d].label : "";
			/* why, in red, and at which step: "MISSED Second Hit", "TOO LATE Special", "WRONG BUTTON Rush" */
			const char *why = v.drop_why ? v.drop_why : "DROPPED";
			const int ww = text_w(why, 0) + 8;
			const int x = cx - (ww + text_w(l, 0)) / 2;
			draw_text(x, ny, why, &RED, 0);
			draw_text(x + ww, ny, l, &LAV, 0);
		} else if (v.recording) {
			const char *l = v.nsteps ? v.step[v.nsteps - 1].label : NULL;
			draw_text_c(cx, ny, l ? l : "", &LAV, 0);
		} else if (v.jstep < v.nsteps && v.step[v.jstep].label) {
			draw_text_c(cx, ny, v.step[v.jstep].label, &LAV, 0);
		}
	}
}
