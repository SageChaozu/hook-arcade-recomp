/*
 * widgets.c - the menu's pieces: lists on glass cards with a glowing pill for the chosen line, page
 * titles, the logo with its hook, and a list of buttons that remembers
 * where it was drawn so the mouse can point at it.
 */
#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the list's hit boxes, from the last draw ---------------------------------------- */
typedef struct { int x, y, w, h; bool value; } Box;
static Box boxes[UI_MAX_ITEMS];
static int nboxes;

int ui_hit(int x, int y)
{
	for (int i = 0; i < nboxes; i++)
		if (x >= boxes[i].x && x < boxes[i].x + boxes[i].w && y >= boxes[i].y && y < boxes[i].y + boxes[i].h) return i;
	return -1;
}

int ui_hit_side(int x, int index)
{
	if (index < 0 || index >= nboxes) return 0;
	const Box *b = &boxes[index];
	if (!b->value) return 0;
	int mid = b->x + b->w / 2;
	if (x < mid) return 0;
	return x < mid + b->w / 5 ? -1 : 1;
}

void ui_hits_clear(void) { nboxes = 0; }

/* ---- pieces -------------------------------------------------------------------------- */
/* Modern's card: smooth glass, its corners round, a soft shadow below, a fine gold rim and a fainter line inside it
 * (Retro's boxes are the game's tiles instead) */
void ui_card(UiCanvas *c, int x, int y, int w, int h)
{
	ui_glow_rect(c, x, y + 10, w, h, 20, 24, UI_RGBA(0, 0, 0, 130));
	ui_round_rect(c, x, y, w, h, 20, UI_RGBA(34, 22, 52, 228), UI_RGBA(12, 10, 28, 238), UI_RGBA(214, 170, 96, 170), 2);
	ui_round_rect(c, x + 6, y + 6, w - 12, h - 12, 15, 0, 0, UI_RGBA(255, 226, 160, 34), 1);
	/* (light along its top) */
	ui_fill_rect(c, x + 24, y + 3, w - 48, 1, UI_RGBA(255, 236, 190, 60));
}

void ui_panel(UiCanvas *c, int x, int y, int w, int h)
{
	if (ui_retro()) { ui_retro_box(c, x, y, w, h, UI_RGBA(8, 6, 32, 250)); return; }
	ui_glow_rect(c, x, y + 8, w, h, 18, 26, UI_RGBA(0, 0, 0, 120));
	ui_round_rect(c, x, y, w, h, 18, UI_RGBA(22, 20, 44, 215), UI_RGBA(10, 9, 24, 225), UI_RGBA(150, 120, 70, 200), 2);
	ui_round_rect(c, x + 5, y + 5, w - 10, h - 10, 14, 0, 0, UI_RGBA(240, 200, 110, 40), 1);
}

void ui_band(UiCanvas *c, int x, int y, int w, int h, uint32_t argb)
{
	if (ui_retro()) {
		/* square, as the game's own; a panel of writing in the players' flame frame */
		if (h >= 70 && w >= 240) ui_retro_box(c, x, y, w, h, UI_RGBA(8, 6, 32, 250));
		else ui_fill_rect(c, x, y, w, h, argb);
		return;
	}
	if (h >= 200 && w >= 300) { ui_card(c, x, y, w, h); return; }   /* (a panel of writing: a card) */
	float half = w / 2.0f;
	for (int xx = 0; xx < w; xx++) {
		float d = fabsf(xx - half) / half;
		float k = 1.0f - d * d * d * d;
		if (k <= 0) continue;
		uint32_t a = (uint32_t)((argb >> 24) * k);
		ui_fill_rect(c, x + xx, y, 1, h, (argb & 0xffffff) | (a << 24));
	}
}

void ui_triangle(UiCanvas *c, float x, float y, float size, int dir, uint32_t argb)
{
	/* filled, pointing left (-1) or right (+1); (x, y) is its tip */
	for (int yy = (int)(y - size); yy <= (int)(y + size); yy++) {
		float k = 1.0f - fabsf(yy + 0.5f - y) / size;
		if (k <= 0) continue;
		float len = size * 1.15f * k;
		/* the rows meet at the tip */
		float w = size * 1.15f;
		if (dir > 0) ui_fill_rect(c, (int)(x - w), yy, (int)(w - (w - len)), 1, argb);
		else ui_fill_rect(c, (int)(x + (w - len)), yy, (int)len, 1, argb);
	}
}

static void upper(char *d, size_t n, const char *s)
{
	size_t i = 0;
	for (; s[i] && i + 1 < n; i++) d[i] = (s[i] >= 'a' && s[i] <= 'z') ? (char)(s[i] - 32) : s[i];
	d[i] = 0;
}

#define OUTLINE_DARK UI_RGBA(34, 12, 6, 255)

/* Retro: one line of the list, as a column of the game's letters: the name at the left, a setting's value at the
 * right between arrows; the chosen one larger, in gold, moved in behind a pointer that blinks */
static int list_scale;   /* (a list being drawn) */

static void retro_button(UiCanvas *c, int x, int y, int w, int h, const char *label, const char *value, bool selected,
	bool enabled, double t)
{
	/* every line the same size (the arcade never makes its cursor's line bigger); the pointer blinks in a gutter of its
	 * own at the left, the names after it */
	const int s = RETRO_GRID;
	const float size = 20.0f;   /* (any size below a title's: RETRO_GRID) */
	const int gy = y + h / 2 - (int)(size * 0.56f);   /* (ui_text sets the letters' middle at 0.56 of the size down) */
	const bool blink = (int)(t * 2.5) % 2 == 0;
	if (selected) ui_fill_rect(c, x - 16, y + 2 * s, w + 32, h - 4 * s, UI_RGBA(88, 0, 0, 255));
	const uint32_t lab = !enabled ? UI_RGBA(140, 136, 150, 255) : selected ? UI_GOLD : UI_CREAM;
	if (selected && enabled && blink) ui_text(c, FONT_ARCADE, size, x, gy, ">", UI_GOLD);
	ui_text(c, FONT_ARCADE, size, x + 2 * 8 * s, gy, label, lab);
	if (!value) return;
	char v[100];
	snprintf(v, sizeof(v), selected && enabled ? "< %s >" : "%s  ", value);
	const int vw = ui_text_width(FONT_ARCADE, size, v);
	ui_text(c, FONT_ARCADE, size, x + w - vw, gy, v,
		!enabled ? UI_RGBA(140, 136, 150, 255) : selected ? UI_RGBA(120, 230, 255, 255) : UI_RGBA(110, 190, 240, 255));
}

/* one line of the list: big outlined letters, gold and larger when chosen */
/* Modern: the letters' size for a line, as large as the row allows (0.62 of its height) but small enough that the
 * name, a value and the chosen line's arrows all stay inside the pill (w + 48 wide, its round ends h across) */
static float modern_list_fs;   /* (a list being drawn: every line the size of the one that needs the smallest) */
static float modern_fit(int w, int h, const char *lab, const char *val)
{
	const float avail = w + 48 - h * 0.7f;
	for (float fs = h * 0.62f; fs > 14.0f; fs -= 1.0f) {
		const float tri = fs * 0.28f, lw = (float)ui_text_width(FONT_ARCADE, fs, lab);
		if (!val) { if (lw + 2 * (34 + tri * 1.2f) <= avail) return fs; continue; }
		const float vw = (float)ui_text_width(FONT_ARCADE, fs * 0.92f, val);
		/* (the name ends 24 left of the middle; the value starts 24 right of it, after an arrow, another after it) */
		if (lw + 24 <= avail / 2 && 24 + tri * 2.2f + vw + 12 + tri * 2.4f <= avail / 2) return fs;
	}
	return 14.0f;
}

void ui_button(UiCanvas *c, int x, int y, int w, int h, const char *label, const char *value, bool selected,
	bool enabled, double t)
{
	char lab[96], val[96];
	upper(lab, sizeof(lab), label);
	if (ui_retro()) { if (value) upper(val, sizeof(val), value); retro_button(c, x, y, w, h, lab, value ? val : NULL, selected, enabled, t); return; }
	if (value) upper(val, sizeof(val), value);
	float pulse = 0.5f + 0.5f * sinf((float)t * 5.0f);
	float fs = modern_list_fs > 0 ? modern_list_fs : modern_fit(w, h, lab, value ? val : NULL);
	(void)selected;
	int mid = x + w / 2;
	int ty = y + (int)((h - fs * 1.05f) / 2);
	if (selected) {
		/* a glowing pill under the chosen one, breathing a little */
		const int px = x - 24, pw = w + 48, r = (h - 4) / 2;
		ui_glow_rect(c, px, y + 2, pw, h - 4, r, 14, UI_RGBA(255, 150, 50, (int)(40 + 30 * pulse)));
		ui_round_rect(c, px, y + 2, pw, h - 4, r, UI_RGBA(150, 52, 18, 225), UI_RGBA(92, 24, 10, 235), UI_RGBA(255, 214, 130, 230), 2);
		ui_fill_rect(c, px + r, y + 5, pw - 2 * r, 1, UI_RGBA(255, 230, 180, 90));
	}
	uint32_t top, bot, line;
	int ow;
	/* the outline grows with the letters: too thick on small ones and it fills the gaps between them */
	ow = (int)(fs / 15.0f + 0.5f);
	if (ow < 2) ow = 2;
	if (!enabled) { top = UI_RGBA(150, 140, 140, 255); bot = UI_RGBA(105, 96, 96, 255); line = UI_RGBA(24, 16, 16, 220); }
	else if (selected) { top = UI_RGBA(255, 252, 226, 255); bot = UI_RGBA(255, 172, 40, 255); line = UI_RGBA(70, 18, 4, 255); }
	else { top = UI_RGBA(250, 242, 222, 255); bot = UI_RGBA(206, 190, 160, 255); line = OUTLINE_DARK; }
	float bob = selected ? 4.0f * sinf((float)t * 6.0f) : 0.0f;
	float tri = fs * 0.28f;
	uint32_t arrow = UI_RGBA(255, 214, 110, (int)(200 + 55 * pulse));
	if (!value) {
		int lw = ui_text_width(FONT_ARCADE, fs, lab);
		ui_text_ex(c, FONT_ARCADE, fs, mid - lw / 2, ty, lab, top, bot, line, ow, UI_RGBA(0, 0, 0, 150));
		if (selected && enabled) {
			ui_triangle(c, mid - lw / 2 - 26 - bob, y + h * 0.5f, tri, 1, arrow);
			ui_triangle(c, mid + lw / 2 + 26 + bob, y + h * 0.5f, tri, -1, arrow);
		}
		return;
	}
	/* a setting: the name to the left of the middle, its value to the right */
	int lw = ui_text_width(FONT_ARCADE, fs, lab);
	ui_text_ex(c, FONT_ARCADE, fs, mid - 24 - lw, ty, lab, top, bot, line, ow, UI_RGBA(0, 0, 0, 150));
	float vs = fs * 0.92f;
	int vw = ui_text_width(FONT_ARCADE, vs, val);
	int vx = mid + 24 + (selected ? (int)(tri * 2.2f) : 0);
	ui_text_ex(c, FONT_ARCADE, vs, vx, ty + (int)((fs - vs) * 0.6f), val,
		selected ? UI_RGBA(200, 240, 255, 255) : UI_RGBA(170, 220, 255, 255),
		selected ? UI_RGBA(80, 170, 255, 255) : UI_RGBA(100, 160, 220, 255), UI_RGBA(6, 16, 40, 255), ow, UI_RGBA(0, 0, 0, 150));
	if (selected && enabled) {
		ui_triangle(c, (float)(mid + 24), y + h * 0.5f, tri, -1, arrow);
		ui_triangle(c, vx + vw + 12 + tri * 1.15f, y + h * 0.5f, tri, 1, arrow);
	}
}

void ui_menu(UiCanvas *c, int x, int y, int w, int item_h, int gap, const UiItem *items, int n, int sel, double t)
{
	nboxes = 0;
	if (ui_retro() && n > 0) {
		/* the list in a column framed as the players' panels are, all its lines the size of the longest that fits */
		const int span = n * (item_h + gap) - gap;
		/* (within the room the page leaves either side of its list: a box beside it is not reached) */
		ui_retro_frame(c, x - 32, y - 12 * RETRO_GRID, w + 64, span + 22 * RETRO_GRID, RETRO_GRID, UI_RGBA(8, 6, 32, 235), false);
		list_scale = RETRO_GRID;
	} else if (n > 0) {
		/* Modern: the list on a card, the chosen line's pill inside it */
		const int span = n * (item_h + gap) - gap;
		ui_card(c, x - 40, y - 20, w + 80, span + 40);
		modern_list_fs = 99;
		for (int i = 0; i < n && i < UI_MAX_ITEMS; i++) {
			char lab[96], val[96];
			upper(lab, sizeof(lab), items[i].label);
			if (items[i].value) upper(val, sizeof(val), items[i].value);
			const float f = modern_fit(w, item_h, lab, items[i].value ? val : NULL);
			if (f < modern_list_fs) modern_list_fs = f;
		}   /* (inside the column the page gives it: an info card may be beside it) */
	}
	for (int i = 0; i < n && i < UI_MAX_ITEMS; i++) {
		int yy = y + i * (item_h + gap);
		boxes[nboxes++] = (Box){ x - 80, yy, w + 160, item_h, items[i].value != NULL };
		if (i != sel) ui_button(c, x, yy, w, item_h, items[i].label, items[i].value, false, items[i].enabled, t);
	}
	/* the chosen one last, over its neighbours */
	if (sel >= 0 && sel < n)
		ui_button(c, x, y + sel * (item_h + gap), w, item_h, items[sel].label, items[sel].value, true, items[sel].enabled, t);
	list_scale = 0;
	modern_list_fs = 0;
}

void ui_page_title(UiCanvas *c, const char *title, double t)
{
	if (ui_retro()) {
		/* the title in gold at the top left, on a plaque in the players' flame frame, the flames above its corners */
		(void)t;
		char up[64];
		upper(up, sizeof(up), title);
		const int s = 2 * RETRO_GRID, T = 8 * RETRO_GRID;
		const int tw = (int)strlen(up) * 8 * s;
		const int bw = ((tw + 4 * T) + T - 1) / T * T, bh = 8 * s + 3 * T;   /* (whole tiles) */
		const int bx = 36, by = 40;
		ui_retro_frame(c, bx, by, bw, bh, RETRO_GRID, UI_RGBA(8, 6, 32, 250), true);
		/* (in the middle of the inside: from the top's line, its flames' foot, to the bottom's) */
		ui_text(c, FONT_TITLE, 60.0f, bx + (bw - tw) / 2, by + (bh + 2 * RETRO_GRID) / 2 - (int)(60.0f * 0.56f), up, UI_GOLD);
		return;
	}
	float size = 118;
	int tw = ui_text_width(FONT_TITLE, size, title);
	int x = (UI_W - tw) / 2, y = 22;
	float shimmer = 0.5f + 0.5f * sinf((float)t * 1.3f);
	ui_glow(c, UI_W / 2.0f, y + size * 0.6f, size * 1.6f, UI_RGBA(255, 160, 60, (int)(30 + 25 * shimmer)));
	ui_text_ex(c, FONT_TITLE, size, x, y, title, UI_RGBA(255, 244, 196, 255), UI_RGBA(222, 138, 40, 255),
		UI_RGBA(48, 18, 6, 255), 5, UI_RGBA(0, 0, 0, 200));
	/* ornaments either side */
	float ly = y + size * 0.62f;
	ui_line(c, x - 40.0f, ly, x - 250.0f, ly, 3, UI_RGBA(240, 200, 110, 200));
	ui_line(c, x + tw + 40.0f, ly, x + tw + 250.0f, ly, 3, UI_RGBA(240, 200, 110, 200));
	ui_disc(c, x - 40.0f, ly, 7, UI_GOLD);
	ui_disc(c, x + tw + 40.0f, ly, 7, UI_GOLD);
	ui_disc(c, x - 258.0f, ly, 4, UI_GOLD);
	ui_disc(c, x + tw + 258.0f, ly, 4, UI_GOLD);
}

/* Captain Hook's hook: a steel hook curling up and over from a brass-banded
 * cuff (where his hand would be). (x, y) is the middle of the cuff's top; s = 1
 * is about 90 px tall. `argb` tints the steel. */
void ui_hook_icon(UiCanvas *c, float x, float y, float s, double t, uint32_t argb)
{
	float sway = 0.05f * sinf((float)t * 1.6f);
	/* the cuff: dark red velvet, brass bands */
	float cw = 30 * s, ch = 26 * s;
	ui_round_rect(c, (int)(x - cw / 2), (int)y, (int)cw, (int)ch, (int)(5 * s), UI_RGBA(120, 24, 26, 255), UI_RGBA(60, 10, 14, 255),
		UI_RGBA(20, 6, 6, 255), (int)(2 * s) > 0 ? (int)(2 * s) : 1);
	ui_round_rect(c, (int)(x - cw / 2 - 2 * s), (int)(y - 3 * s), (int)(cw + 4 * s), (int)(7 * s), (int)(3 * s),
		UI_RGBA(250, 214, 120, 255), UI_RGBA(170, 120, 40, 255), UI_RGBA(40, 24, 6, 255), 1);
	ui_round_rect(c, (int)(x - cw / 2 - 1 * s), (int)(y + ch - 6 * s), (int)(cw + 2 * s), (int)(6 * s), (int)(3 * s),
		UI_RGBA(230, 190, 100, 255), UI_RGBA(150, 100, 30, 255), UI_RGBA(40, 24, 6, 255), 1);
	/* the steel: a straight shank up, then round and over to the point */
	const uint32_t dark = UI_RGBA(20, 18, 28, 255);
	const float r = 15 * s;
	float sx = x, sy = y - 3 * s, top = y - 30 * s;
	float cx = x - r + sway * 8 * s, cy = top;
	float px[40], py[40], pw[40];
	int n = 0;
	for (int i = 0; i <= 6; i++) {   /* the shank */
		float u = i / 6.0f;
		px[n] = sx + (cx + r - sx) * u; py[n] = sy + (top - sy) * u; pw[n] = 7.5f * s; n++;
	}
	for (int i = 1; i <= 24; i++) {   /* the bend: from the right, over the top, down to the point */
		float u = i / 24.0f;
		float ang = -u * 3.75f;   /* screen angles: 0 right, negative up */
		px[n] = cx + r * cosf(ang); py[n] = cy + r * sinf(ang);
		pw[n] = 7.5f * s * (1.0f - 0.88f * u * u); n++;
	}
	for (int k = 0; k < 2; k++)   /* a dark edge, then the steel */
		for (int i = 1; i < n; i++)
			ui_line(c, px[i - 1], py[i - 1], px[i], py[i], k ? pw[i] : pw[i] + 3.0f * s, k ? argb : dark);
	/* the shine along it */
	for (int i = 2; i < n - 4; i++)
		ui_line(c, px[i - 1] - 1.4f * s, py[i - 1] - 1.0f * s, px[i] - 1.4f * s, py[i] - 1.0f * s, pw[i] * 0.28f,
			UI_RGBA(255, 255, 255, 120));
	ui_disc(c, px[n - 1], py[n - 1], 1.2f * s, UI_RGBA(255, 255, 255, 200));   /* the glint at the point */
}

void ui_logo(UiCanvas *c, int cx, int y, float size, double t)
{
	const char *title = "Hook";
	int tw = ui_text_width(FONT_TITLE, size, title);
	int x = cx - tw / 2;
	float shimmer = 0.5f + 0.5f * sinf((float)t * 1.3f);
	ui_glow(c, (float)cx, y + size * 0.55f, size * 1.4f, UI_RGBA(255, 170, 70, (int)(40 + 30 * shimmer)));
	ui_text_ex(c, FONT_TITLE, size, x, y, title, UI_RGBA(255, 244, 196, 255), UI_RGBA(222, 138, 40, 255),
		UI_RGBA(48, 18, 6, 255), (int)(size / 40) + 2, UI_RGBA(0, 0, 0, 200));
	/* a glint that runs along the letters */
	float gx = x + fmodf((float)t * 260.0f, (float)tw + 600.0f) - 300.0f;
	ui_glow(c, gx, y + size * 0.45f, size * 0.18f, UI_RGBA(255, 255, 240, 70));
	ui_hook_icon(c, (float)(x + tw + size * 0.16f), y + size * 0.5f, size / 128.0f, t, UI_RGBA(214, 220, 232, 255));
}

void ui_footer(UiCanvas *c, const char *text)
{
	ui_vgradient(c, 0, UI_H - 70, UI_W, 70, UI_RGBA(0, 0, 0, 0), UI_RGBA(0, 0, 10, 210));
	int tw = ui_text_width(FONT_TEXT_BOLD, 24, text);
	ui_text(c, FONT_TEXT_BOLD, 24, (UI_W - tw) / 2, UI_H - 44, text, UI_RGBA(210, 200, 220, 255));
}

/* "A:Enter:Select|B:Esc:Back|+:Arrows:Move": a pad badge, the key, what it does */
static int prompt_one(UiCanvas *c, int x, int y, const char *badge, const char *key, const char *what, bool draw)
{
	if (ui_retro()) {
		/* Retro: words only, in the game's letters: the key in gold, what it does in lilac */
		char k[40], up[64];
		upper(k, sizeof(k), key && *key ? key : badge[0] == '+' ? "Arrows" : badge);
		upper(up, sizeof(up), what);
		const int kw = ui_text_width(FONT_ARCADE, 20, k), sp = 8 * RETRO_GRID;
		if (draw) {
			ui_text(c, FONT_ARCADE, 20, x, y + 12, k, UI_GOLD);
			ui_text(c, FONT_ARCADE, 20, x + kw + sp, y + 12, up, UI_CREAM);
		}
		return kw + sp + ui_text_width(FONT_ARCADE, 20, up);
	}
	int x0 = x;
	const float r = 19;
	if (draw) {
		uint32_t col = UI_RGBA(90, 90, 110, 255);
		switch (badge[0]) {
		case 'A': col = UI_RGBA(70, 175, 80, 255); break;
		case 'B': col = UI_RGBA(210, 64, 54, 255); break;
		case 'X': col = UI_RGBA(60, 120, 220, 255); break;
		case 'Y': col = UI_RGBA(230, 180, 40, 255); break;
		}
		ui_disc(c, x + r, y + r, r + 2, UI_RGBA(10, 8, 16, 255));
		ui_disc(c, x + r, y + r, r, col);
		ui_disc(c, x + r - 4, y + r - 5, r * 0.55f, UI_RGBA(255, 255, 255, 50));
		if (badge[0] == '+') {
			/* the D-pad */
			ui_fill_rect(c, (int)(x + r - 4), (int)(y + 7), 8, 25, UI_RGBA(235, 235, 240, 255));
			ui_fill_rect(c, (int)(x + 7), (int)(y + r - 4), 25, 8, UI_RGBA(235, 235, 240, 255));
		} else {
			int bw = ui_text_width(FONT_ARCADE, 26, badge);
			ui_text_ex(c, FONT_ARCADE, 26, (int)(x + r) - bw / 2, y + 4, badge, UI_RGBA(255, 255, 255, 255), UI_RGBA(230, 230, 230, 255), 0, 0, 0);
		}
	}
	x += (int)(2 * r) + 8;
	if (key && *key) {
		int kw = ui_text_width(FONT_TEXT_BOLD, 20, key) + 18;
		if (draw) {
			ui_round_rect(c, x, y + 5, kw, 30, 7, UI_RGBA(230, 226, 236, 255), UI_RGBA(180, 176, 190, 255), UI_RGBA(20, 18, 30, 255), 2);
			ui_text_ex(c, FONT_TEXT_BOLD, 20, x + 9, y + 8, key, UI_RGBA(30, 26, 40, 255), UI_RGBA(30, 26, 40, 255), 0, 0, 0);
		}
		x += kw + 10;
	}
	char up[64];
	upper(up, sizeof(up), what);
	int ww = ui_text_width(FONT_ARCADE, 30, up);
	if (draw) ui_text_ex(c, FONT_ARCADE, 30, x, y + 3, up, UI_CREAM, UI_RGBA(220, 205, 175, 255), OUTLINE_DARK, 3, 0);
	x += ww;
	return x - x0;
}

void ui_prompts(UiCanvas *c, const char *spec)
{
	char buf[256];
	snprintf(buf, sizeof(buf), "%s", spec);
	char *part[8][3];
	int n = 0;
	for (char *p = buf; p && *p && n < 8; ) {
		char *bar = strchr(p, '|');
		if (bar) *bar = 0;
		char *c1 = strchr(p, ':'), *c2 = c1 ? strchr(c1 + 1, ':') : NULL;
		if (c1 && c2) { *c1 = 0; *c2 = 0; part[n][0] = p; part[n][1] = c1 + 1; part[n][2] = c2 + 1; n++; }
		p = bar ? bar + 1 : NULL;
	}
	const int gap = 46, y = UI_H - 58;
	int total = 0;
	for (int i = 0; i < n; i++) total += prompt_one(c, 0, y, part[i][0], part[i][1], part[i][2], false) + (i ? gap : 0);
	ui_vgradient(c, 0, UI_H - 86, UI_W, 86, UI_RGBA(0, 0, 0, 0), UI_RGBA(0, 0, 10, 220));
	int x = (UI_W - total) / 2;
	for (int i = 0; i < n; i++) x += prompt_one(c, x, y, part[i][0], part[i][1], part[i][2], true) + gap;
}

void ui_prompts_right(UiCanvas *c, const char *spec, int alpha)
{
	char buf[128];
	snprintf(buf, sizeof(buf), "%s", spec);
	char *c1 = strchr(buf, ':'), *c2 = c1 ? strchr(c1 + 1, ':') : NULL;
	if (!c1 || !c2 || alpha <= 0) return;
	*c1 = 0; *c2 = 0;
	/* drawn apart, then laid on with its alpha */
	static uint32_t px[520 * 64];
	UiCanvas tmp = { px, 520, 64 };
	memset(px, 0, sizeof(px));
	int w = prompt_one(&tmp, 0, 0, buf, c1 + 1, c2 + 1, false) + 36;
	if (w > tmp.w) w = tmp.w;
	ui_round_rect(&tmp, 0, 0, w, 56, 14, UI_RGBA(6, 4, 16, 190), UI_RGBA(6, 4, 16, 190), UI_RGBA(255, 210, 120, 120), 2);
	prompt_one(&tmp, 18, 8, buf, c1 + 1, c2 + 1, true);
	UiCanvas part = tmp;
	ui_blit_scaled(c, &part, (float)(UI_W - w - 24), (float)(UI_H - 56 - 24), 1.0f, alpha, false);
}

static int toast_bottom = UI_H - 100;   /* (where a message's box ends: higher while something is under it) */
void ui_toast_bottom(int y) { toast_bottom = y > 0 ? y : UI_H - 100; }

void ui_toast(UiCanvas *c, const char *text, uint32_t argb)
{
	if (ui_retro()) {
		const float size = ui_text_fit(FONT_TEXT_BOLD, 30, text, UI_W - 160);
		const int tw = ui_text_width(FONT_TEXT_BOLD, size, text), bw = tw + 2 * 40, bh = 76;
		const int bx = (UI_W - bw) / 2, by = toast_bottom - bh;
		ui_retro_frame(c, bx, by, bw, bh, RETRO_GRID, UI_RGBA(8, 6, 32, 250), false);
		ui_text(c, FONT_TEXT_BOLD, size, (UI_W - tw) / 2, by + bh / 2 - (int)(size * 0.56f), text, argb);
		return;
	}
	float size = 32;
	int tw = ui_text_width(FONT_TEXT_BOLD, size, text);
	int y = toast_bottom - 60;
	ui_band(c, UI_W / 2 - tw / 2 - 160, y, tw + 320, 58, UI_RGBA(90, 26, 10, 225));
	ui_band(c, UI_W / 2 - tw / 2 - 160, y, tw + 320, 3, UI_RGBA(255, 210, 120, 220));
	ui_band(c, UI_W / 2 - tw / 2 - 160, y + 55, tw + 320, 3, UI_RGBA(255, 210, 120, 220));
	ui_text_ex(c, FONT_TEXT_BOLD, size, UI_W / 2 - tw / 2, y + 9, text, argb, argb, UI_RGBA(30, 10, 4, 255), 2, 0);
}

/* ---- now and then the chickens get loose ------------------------------------------------ */
typedef struct { float x, y, vx, phase, hop, scale; bool fly; float crow_at, crow_t; } Chicken;
#define CROW_TIME 1.55f   /* a little longer than the game's cock-a-doodle-doo */
static Chicken flock[6];
static int flock_n;
static double next_run = -1, last_t;
static bool first_run = true;   /* the title's first: always one flapping past the logo */
static uint32_t chick_rng = 0x5eed1234u;
static float crand(void) { chick_rng ^= chick_rng << 13; chick_rng ^= chick_rng >> 17; chick_rng ^= chick_rng << 5; return (chick_rng & 0xffffff) / 16777216.0f; }

void ui_chickens(UiCanvas *c, double t)
{
	const UiArt *art = ui_get_art();
	if (!art || !art->chicken[0].px) return;
	double dt = last_t > 0 ? t - last_t : 0;
	if (dt > 0.1) dt = 0.1;
	last_t = t;
	if (next_run < 0) next_run = t + 1.2;   /* the first, as soon as the title is up */
	if (!flock_n && t >= next_run) {
		/* a flock: across the bottom, or one bird flapping over the top */
		bool right = crand() < 0.5f;
		bool fly = crand() < 0.25f;
		if (getenv("HOOK_VIDEO_CHICKENS")) fly = false;   /* the recording: runners (one of them crows) */
		if (first_run) { right = true; fly = true; }
		flock_n = fly ? 1 : 1 + (int)(crand() * 5);
		for (int i = 0; i < flock_n; i++) {
			Chicken *k = &flock[i];
			k->scale = 3.0f;
			k->vx = (right ? 1 : -1) * (380 + crand() * 160);
			k->x = right ? -120 - i * (70 + crand() * 60) : UI_W + 20 + i * (70 + crand() * 60);
			k->y = fly ? 120 + crand() * 160 : 760 + crand() * 50;
			if (first_run) { k->y = 95; k->vx = 470; }   /* across the logo's middle */
			k->phase = crand() * 3;
			k->hop = crand() * 6.28f;
			k->fly = fly;
			k->crow_at = -1;
			k->crow_t = -1;
		}
		/* now and then one of a running flock stops, hops up and crows, then runs on */
		if (!fly && (getenv("HOOK_DEBUG_CHICKENS") || getenv("HOOK_VIDEO_CHICKENS") || crand() < 0.45f)) {
			Chicken *k = &flock[(int)(crand() * flock_n)];
			k->crow_at = 380 + crand() * (UI_W - 860);
		}
		sfx_cluck(1.0f + crand() * 0.3f);
		const char *every = getenv("HOOK_VIDEO_CHICKENS");
		next_run = t + (every ? atof(every) : getenv("HOOK_DEBUG_CHICKENS") ? 4 : 25 + crand() * 30);
		first_run = false;
	}
	int alive = 0;
	for (int i = 0; i < flock_n; i++) {
		Chicken *k = &flock[i];
		if (k->crow_t < 0 && k->crow_at >= 0 && (k->vx > 0 ? k->x >= k->crow_at : k->x <= k->crow_at)) {
			k->crow_t = 0;
			k->crow_at = -1;
			sfx_crow();
		}
		bool crowing = k->crow_t >= 0;
		if (crowing) {
			k->crow_t += (float)dt;
			if (k->crow_t >= CROW_TIME) { k->crow_t = -1; crowing = false; }
		}
		if (!crowing) {
			k->x += k->vx * (float)dt;
			k->phase += (float)dt * (k->fly ? 16 : 11);
			k->hop += (float)dt * 9;
		}
		if ((k->vx > 0 && k->x > UI_W + 40) || (k->vx < 0 && k->x < -140)) continue;
		alive++;
		const UiCanvas *img = &art->chicken[crowing ? 0 : (int)k->phase % ART_CHICKENS];
		float hop = k->fly ? 30 * sinf(k->hop * 0.4f) : -fabsf(sinf(k->hop)) * 14;
		float scale = k->scale;
		if (crowing) {
			/* up it jumps, puffs itself up and shakes as it crows, then drops back down */
			float c2 = k->crow_t, up;
			if (c2 < 0.2f) up = sinf(c2 / 0.2f * 1.5708f);
			else if (c2 > CROW_TIME - 0.22f) up = sinf((CROW_TIME - c2) / 0.22f * 1.5708f);
			else up = 1.0f;
			hop = -64 * up + (c2 > 0.2f && c2 < CROW_TIME - 0.22f ? 3 * sinf(c2 * 46) : 0);
			scale = k->scale * (1.0f + 0.12f * up);
		}
		float y = k->y + hop - (scale - k->scale) * 32;
		/* a shadow on the ground */
		if (!k->fly) {
			for (int s = 0; s < 3; s++)
				ui_disc(c, k->x + 48 + (s - 1) * 14, k->y + 94, 12, UI_RGBA(0, 0, 0, 40));
		}
		if (k->vx > 0) {
			ui_blit_scaled(c, img, k->x, y, scale, 255, false);
		} else {
			/* facing left: the picture mirrored */
			static uint32_t flip[32 * 32];
			UiCanvas f = { flip, 32, 32 };
			for (int yy = 0; yy < 32; yy++)
				for (int xx = 0; xx < 32; xx++) flip[yy * 32 + xx] = img->px[yy * 32 + 31 - xx];
			ui_blit_scaled(c, &f, k->x, y, scale, 255, false);
		}
		if (!crowing && crand() < 0.004f) sfx_cluck(0.9f + crand() * 0.4f);   /* the odd cluck on the way */
		if (crowing) {
			/* little notes over its head while it sings */
			float c2 = k->crow_t;
			for (int q = 0; q < 3; q++) {
				float ph = c2 * 1.6f - q * 0.35f;
				if (ph < 0 || ph > 1 || c2 > CROW_TIME - 0.2f) continue;
				float nx = k->x + 48 + (k->vx > 0 ? 1 : -1) * (30 + 60 * ph) + 10 * sinf(ph * 9 + q);
				float ny = y - 10 - 90 * ph;
				int al = (int)(255 * (1 - ph));
				ui_disc(c, nx, ny, 7, UI_RGBA(255, 214, 90, al));
				ui_fill_rect(c, (int)nx + 5, (int)ny - 24, 3, 24, UI_RGBA(255, 214, 90, al));
			}
		}
	}
	if (!alive) flock_n = 0;
}
