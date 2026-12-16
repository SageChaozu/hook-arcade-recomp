/*
 * art.c - the title screen's pictures, taken from the user's own ROM set: the
 * board plays its attract mode with nobody watching, and at chosen frames
 * the video draws only some of its layers: the game's logo without its text,
 * Captain Hook's hook as it slashes the logo (the whole of its picture, lace
 * cuff and all, from the playfield it is drawn on), the stages' backgrounds
 * without the score bar or anyone in them, and the Lost Boys' portraits from
 * the character select. Then a game is begun, as far as its map of Neverland.
 * Like the menu's music, none of it is in this program; it is made from the
 * ROM set at run time and kept in art_cache.bin.
 */
#include "app.h"
#include "art.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* what to take, and when: frames after a reset of the board, with no one at the controls */
typedef struct { int frame; uint32_t layers; int kind; int index; int crop_y1; } Shot;
enum { K_BG, K_LOGO, K_HOOK, K_PORTRAIT };
static const Shot shots[] = {
	{ 2700, 0xe, K_LOGO, 0, 240 },        /* the logo: playfields 2-3 and the sprites, not the text */
	{ 3260, 0xf, K_HOOK, 0, 240 },        /* the hook: the top playfield, all of it (the screen shows a part) */
	{ 3600, 0x2, K_PORTRAIT, 0, 120 },    /* Peter Pan */
	{ 3900, 0x2, K_PORTRAIT, 1, 120 },    /* Rufio */
	{ 4200, 0x2, K_PORTRAIT, 2, 120 },    /* Ace */
	{ 4500, 0x2, K_PORTRAIT, 3, 120 },    /* Pockets */
	{ 4800, 0x2, K_PORTRAIT, 4, 120 },    /* Thudbutt */
	{ 5400, 0x6, K_BG, 0, 240 },          /* the docks */
	{ 6600, 0x6, K_BG, 1, 240 },          /* the jungle */
	{ 9300, 0x6, K_BG, 2, 240 },          /* in the ship */
	{ 10500, 0x6, K_BG, 3, 240 },         /* on deck */
};
#define NSHOTS ((int)(sizeof(shots) / sizeof(shots[0])))
/* The US and Japanese versions' attract modes run the same scenes on other times (the US one opens with the story,
 * Japan's shows the portraits first): how much later each picture is there (frames; matched to World's pictures:
 * the US ones exactly, the Japanese ones but for their own colours) */
static const int us_later[NSHOTS] = { 510, 508, 510, 510, 510, 510, 510, 508, 508, 1014, 1020 };
static const int japan_later[NSHOTS] = { -420, -360, -420, -420, -420, -420, -420, -156, -366, -354, -360 };
static const int *later;   /* the version being taken from: one of those, or NULL (World) */
static int shot_frame(int i) { return shots[i].frame + (later ? later[i] : 0); }
#define LAST_FRAME shot_frame(NSHOTS - 1)
/* then, from a reset: a coin at 600, start at 640, the button from 720 (Peter
 * Pan is chosen), and at 900 the map of Neverland the game opens on */
#define MAP_FRAME (later == japan_later ? 980 : 900)   /* (Japan's select screen runs longer) */

static UiArt art;
/* The Butcher's chickens and the Butcher (for the title theme, whose choice is hidden, and the chicken dance, kept
 * aside): not made for now. 1 makes them again */
#define MAKE_CHICKENS 0

static int frame = -1, next_shot;
static bool ready;
static uint32_t art_rom;
static uint32_t failed_rom;   /* the ROM set whose pictures could not be made (not tried again: the menus do without) */

static void free_img(UiCanvas *c) { free(c->px); c->px = NULL; c->w = c->h = 0; }

static void free_art(void)
{
	for (int i = 0; i < ART_BGS; i++) free_img(&art.bg[i]);
	free_img(&art.logo);
	free_img(&art.hook);
	free_img(&art.map);
	free_img(&art.logo_shadow);
	for (int i = 0; i < ART_PORTRAITS; i++) free_img(&art.portrait[i]);
	for (int i = 0; i < ART_CHICKENS; i++) free_img(&art.chicken[i]);
	for (int i = 0; i < ART_POSES; i++) free_img(&art.pose[i]);
	for (int i = 0; i < ART_BUTCHERS; i++) free_img(&art.butcher[i]);
	memset(art.hud, 0, sizeof(art.hud));
	art.hud_ok = false;
	ready = false;
}

/* the board's picture: opaque, or cut out (what no layer drew is clear) and cropped to what was drawn */
static void take(M92 *m, const Shot *s)
{
	UiCanvas *dst = s->kind == K_BG ? &art.bg[s->index] : s->kind == K_LOGO ? &art.logo : s->kind == K_HOOK ? &art.hook : &art.portrait[s->index];
	free_img(dst);
	const int W = M92_SCREEN_W, H = M92_SCREEN_H;
	if (s->kind == K_HOOK) {
		/* its playfield, whole: cropped to what is drawn there */
		static uint32_t pf[1024 * 512];
		const int pw = m92_playfield_image(m, 0, pf);
		int x0 = pw, y0 = 512, x1 = -1, y1 = -1;
		for (int y = 0; y < 512; y++)
			for (int x = 0; x < pw; x++)
				if (pf[y * pw + x] >> 24) {
					if (x < x0) x0 = x;
					if (x > x1) x1 = x;
					if (y < y0) y0 = y;
					if (y > y1) y1 = y;
				}
		if (x1 < 0) return;
		dst->w = x1 - x0 + 1;
		dst->h = y1 - y0 + 1;
		dst->px = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)dst->w * dst->h);
		for (int y = 0; y < dst->h; y++) memcpy(&dst->px[y * dst->w], &pf[(y0 + y) * pw + x0], sizeof(uint32_t) * (size_t)dst->w);
		return;
	}
	if (s->kind == K_BG) {
		dst->px = (uint32_t *)malloc(sizeof(uint32_t) * W * H);
		dst->w = W;
		dst->h = H;
		for (int i = 0; i < W * H; i++) dst->px[i] = m->frame_rgb[i] | 0xff000000u;
		return;
	}
	int x0 = W, y0 = H, x1 = -1, y1 = -1;
	for (int y = 0; y < s->crop_y1 && y < H; y++)
		for (int x = 0; x < W; x++)
			if (m->frame_index[y * W + x]) {
				if (x < x0) x0 = x;
				if (x > x1) x1 = x;
				if (y < y0) y0 = y;
				if (y > y1) y1 = y;
			}
	if (x1 < 0) return;
	dst->w = x1 - x0 + 1;
	dst->h = y1 - y0 + 1;
	dst->px = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)dst->w * dst->h);
	for (int y = 0; y < dst->h; y++)
		for (int x = 0; x < dst->w; x++) {
			int i = (y0 + y) * W + x0 + x;
			dst->px[y * dst->w + x] = m->frame_index[i] ? (m->frame_rgb[i] | 0xff000000u) : 0;
		}
}

/* the logo was drawn for a black screen: its ragged edges carry black. What is
 * black and touches the outside becomes clear, the edge is softened, and a
 * shadow is made to set it on the stages */
static void clean_logo(void)
{
	UiCanvas *l = &art.logo;
	if (!l->px) return;
	const int w = l->w, h = l->h;
	uint8_t *seen = (uint8_t *)calloc((size_t)w * h, 1);
	int *stack = (int *)malloc(sizeof(int) * ((size_t)w * h * 4 + 2 * ((size_t)w + h)));
	int sp = 0;
#define DARK(p) (!((p) >> 24) || ((((p) >> 16) & 255) < 56 && (((p) >> 8) & 255) < 56 && ((p) & 255) < 56))
	for (int x = 0; x < w; x++) { stack[sp++] = x; stack[sp++] = (h - 1) * w + x; }
	for (int y = 0; y < h; y++) { stack[sp++] = y * w; stack[sp++] = y * w + w - 1; }
	while (sp) {
		int i = stack[--sp];
		if (seen[i] || !DARK(l->px[i])) continue;
		seen[i] = 1;
		l->px[i] = 0;
		int x = i % w, y = i / w;
		if (x > 0) stack[sp++] = i - 1;
		if (x < w - 1) stack[sp++] = i + 1;
		if (y > 0) stack[sp++] = i - w;
		if (y < h - 1) stack[sp++] = i + w;
	}
#undef DARK
	/* the screen's edges cut it straight: tear it all round, a little singed */
	{
		uint32_t seed = 0x7a11c0deu;
		float prof[4][1024];
		for (int e = 0; e < 4; e++) {
			float v = 0, target = 0;
			for (int i = 0; i < 1024; i++) {
				if (i % 5 == 0) { seed = seed * 1664525u + 1013904223u; target = 2.0f + 7.0f * ((seed >> 8) & 0xffff) / 65536.0f; }
				v += (target - v) * 0.35f;
				seed = seed * 1664525u + 1013904223u;
				prof[e][i] = v + 1.5f * (((seed >> 8) & 0xff) / 255.0f - 0.5f);
			}
		}
		for (int y = 0; y < h; y++)
			for (int x = 0; x < w; x++) {
				uint32_t *p = &l->px[y * w + x];
				if (!(*p >> 24)) continue;
				float d = fminf(fminf(y - prof[0][x & 1023], (h - 1 - y) - prof[1][x & 1023]),
					fminf(x - prof[2][y & 1023], (w - 1 - x) - prof[3][y & 1023]));
				if (d < 0) { *p = 0; continue; }
				if (d < 5) {
					/* singed: browner toward the tear */
					float k = 1.0f - d / 5.0f;
					int r = (int)(((*p >> 16) & 255) * (1 - 0.55f * k) + 60 * 0.55f * k);
					int g = (int)(((*p >> 8) & 255) * (1 - 0.65f * k) + 30 * 0.65f * k);
					int b = (int)((*p & 255) * (1 - 0.7f * k) + 10 * 0.7f * k);
					*p = (*p & 0xff000000u) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
				}
			}
	}
	/* the edge: half-clear where it meets the outside */
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			int i = y * w + x;
			if (!(l->px[i] >> 24)) continue;
			int clear = (x == 0 || !(l->px[i - 1] >> 24)) + (x == w - 1 || !(l->px[i + 1] >> 24)) +
				(y == 0 || !(l->px[i - w] >> 24)) + (y == h - 1 || !(l->px[i + w] >> 24));
			if (clear) seen[i] = 2;
		}
	for (int i = 0; i < w * h; i++) if (seen[i] == 2) l->px[i] = (l->px[i] & 0xffffff) | 0xb0000000u;
	free(stack);
	free(seen);
	/* the shadow: the shape, blurred */
	const int pad = 8, sw = w + 2 * pad, sh = h + 2 * pad;
	float *a = (float *)calloc((size_t)sw * sh, sizeof(float)), *b = (float *)calloc((size_t)sw * sh, sizeof(float));
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) a[(y + pad) * sw + x + pad] = (l->px[y * w + x] >> 24) / 255.0f;
	for (int pass = 0; pass < 3; pass++) {
		for (int y = 0; y < sh; y++)
			for (int x = 0; x < sw; x++) {
				float s = 0; int n = 0;
				for (int d = -3; d <= 3; d++) { int q = x + d; if (q >= 0 && q < sw) { s += a[y * sw + q]; n++; } }
				b[y * sw + x] = s / n;
			}
		for (int y = 0; y < sh; y++)
			for (int x = 0; x < sw; x++) {
				float s = 0; int n = 0;
				for (int d = -3; d <= 3; d++) { int q = y + d; if (q >= 0 && q < sh) { s += b[q * sw + x]; n++; } }
				a[y * sw + x] = s / n;
			}
	}
	free_img(&art.logo_shadow);
	art.logo_shadow.w = sw;
	art.logo_shadow.h = sh;
	art.logo_shadow.px = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)sw * sh);
	for (int i = 0; i < sw * sh; i++) art.logo_shadow.px[i] = ((uint32_t)(a[i] * 200.0f) << 24) | 0x060410u;
	free(a);
	free(b);
}

/* the Butcher's chickens: two columns of the sprite list each, three steps of
 * their run. Their 16 colours are where the program keeps them (it copies them
 * to palette 0x2a for the fight); they are put there just to draw them */
#define CHICKEN_PALETTE_ROM 0x25ba3
static void make_chickens(App *a)
{
	M92 *m = a->m;
	static const unsigned codes[ART_CHICKENS] = { 0x5c6, 0x5ca, 0x5ce };
	uint32_t half[16 * 32];
	const uint8_t *src = a->roms.maincpu + CHICKEN_PALETTE_ROM;
	uint16_t saved[16];
	for (int k = 0; k < 16; k++) {
		saved[k] = m->palette[0x2a0 + k];
		m92_palette_write(m, 0x2a0 + k, (uint16_t)(src[2 * k] | src[2 * k + 1] << 8), 0xffff);
	}
	for (int k = 0; k < ART_CHICKENS; k++) {
		UiCanvas *c = &art.chicken[k];
		free_img(c);
		c->w = 32;
		c->h = 32;
		c->px = (uint32_t *)calloc(32 * 32, sizeof(uint32_t));
		for (int col = 0; col < 2; col++) {
			m92_sprite_image(m, codes[k] + 2u * col, 1, 2, 0, 0x2a, half);
			for (int y = 0; y < 32; y++)
				for (int x = 0; x < 16; x++) c->px[y * 32 + col * 16 + x] = half[y * 16 + x];
		}
	}
	/* all seven pictures: three standing, four running */
	for (int k = 0; k < ART_POSES; k++) {
		static const unsigned pose_codes[ART_POSES] = { 0x5ba, 0x5be, 0x5c2, 0x5c6, 0x5ca, 0x5ce, 0x5d2 };
		UiCanvas *c = &art.pose[k];
		free_img(c);
		c->w = 32;
		c->h = 32;
		c->px = (uint32_t *)calloc(32 * 32, sizeof(uint32_t));
		for (int col = 0; col < 2; col++) {
			m92_sprite_image(m, pose_codes[k] + 2u * col, 1, 2, 0, 0x2a, half);
			for (int y = 0; y < 32; y++)
				for (int x = 0; x < 16; x++) c->px[y * 32 + col * 16 + x] = half[y * 16 + x];
		}
	}
	for (int k = 0; k < 16; k++) m92_palette_write(m, 0x2a0 + k, saved[k], 0xffff);
}

/* the Butcher, put together from the pieces of the sprite list that make him
 * up in the fight (each a column of 16x16 tiles: code, rows, its place, mirrored
 * or not), in the 16 colours the program keeps for him */
#define BUTCHER_PALETTE_ROM 0x25bc3
typedef struct { uint16_t code; uint8_t rows; int16_t x, y; uint8_t flip; } Piece;
static const Piece butcher_stand[] = {
	{ 0x07d0, 8, 295, 211, 0 }, { 0x07d8, 8, 279, 211, 0 }, { 0x07cc, 4, 263, 211, 0 }, { 0x07e0, 4, 311, 211, 0 },
	{ 0x07ca, 2, 311, 275, 0 }, { 0x07e4, 2, 263, 275, 0 }, { 0x07e6, 2, 327, 255, 0 }, { 0x07e8, 4, 343, 255, 0 },
	{ 0x07ec, 2, 247, 244, 0 }, { 0x0fff, 1, 240, 253, 0 }, { 0x068c, 1, 247, 276, 0 },
};
static const Piece butcher_jump[] = {
	{ 0x12d0, 2, 387, 305, 1 }, { 0x12d4, 4, 371, 273, 1 }, { 0x12d8, 4, 355, 289, 1 }, { 0x12dc, 4, 339, 297, 1 },
	{ 0x12e0, 4, 307, 297, 1 }, { 0x12d2, 2, 307, 265, 1 }, { 0x12e4, 4, 323, 265, 1 }, { 0x12e8, 2, 339, 265, 1 },
	{ 0x12ea, 2, 355, 257, 1 }, { 0x12cf, 1, 371, 257, 1 }, { 0x12ec, 1, 387, 289, 1 }, { 0x070b, 1, 387, 210, 1 },
	{ 0x070c, 1, 371, 210, 1 }, { 0x070d, 1, 355, 210, 1 }, { 0x070e, 1, 339, 210, 1 }, { 0x070f, 1, 323, 210, 1 },
	{ 0x0710, 1, 307, 210, 1 },
};

static void make_butcher(App *a, UiCanvas *c, const Piece *p, int n)
{
	M92 *m = a->m;
	const uint8_t *src = a->roms.maincpu + BUTCHER_PALETTE_ROM;
	uint16_t saved[16];
	for (int k = 0; k < 16; k++) {
		saved[k] = m->palette[0x260 + k];
		m92_palette_write(m, 0x260 + k, (uint16_t)(src[2 * k] | src[2 * k + 1] << 8), 0xffff);
	}
	/* where the board puts each piece (as m92_video.c's draw_sprites): its top-left */
	int x0 = 9999, y0 = 9999, x1 = -9999, y1 = -9999;
	for (int i = 0; i < n; i++) {
		int x = (p[i].x - 16) & 0x1ff, y = 384 - 16 - p[i].y - (p[i].rows - 1) * 16;
		if (x < x0) x0 = x;
		if (y < y0) y0 = y;
		if (x + 16 > x1) x1 = x + 16;
		if (y + 16 * p[i].rows > y1) y1 = y + 16 * p[i].rows;
	}
	free_img(c);
	c->w = x1 - x0;
	c->h = y1 - y0;
	c->px = (uint32_t *)calloc((size_t)c->w * c->h, sizeof(uint32_t));
	static uint32_t col[16 * 16 * 8];
	/* the list's first piece is on top: draw from the last */
	for (int i = n - 1; i >= 0; i--) {
		int x = ((p[i].x - 16) & 0x1ff) - x0, y = 384 - 16 - p[i].y - (p[i].rows - 1) * 16 - y0;
		m92_sprite_image(m, p[i].code, 1, p[i].rows, p[i].flip, 0x26, col);
		for (int yy = 0; yy < 16 * p[i].rows; yy++)
			for (int xx = 0; xx < 16; xx++) {
				uint32_t v = col[yy * 16 + xx];
				if (v >> 24) c->px[(y + yy) * c->w + x + xx] = v;
			}
	}
	for (int k = 0; k < 16; k++) m92_palette_write(m, 0x260 + k, saved[k], 0xffff);
}

/* ---- the cache ------------------------------------------------------------------------------ */
#define ART_MAGIC 0x36545248u   /* "HRT6": with the HUD's colours */

static void put_img(FILE *f, const UiCanvas *c)
{
	int32_t wh[2] = { c->w, c->h };
	fwrite(wh, sizeof(wh), 1, f);
	if (c->px) fwrite(c->px, 4, (size_t)c->w * c->h, f);
}

static bool get_img(FILE *f, UiCanvas *c)
{
	int32_t wh[2];
	if (fread(wh, sizeof(wh), 1, f) != 1 || wh[0] < 0 || wh[1] < 0 || wh[0] > 1024 || wh[1] > 1024) return false;
	c->w = wh[0];
	c->h = wh[1];
	if (!c->w || !c->h) { c->px = NULL; return true; }
	c->px = (uint32_t *)malloc(4 * (size_t)c->w * c->h);
	return fread(c->px, 4, (size_t)c->w * c->h, f) == (size_t)c->w * c->h;
}

static void cache_path(App *a, char *out, size_t n) { snprintf(out, n, "%sart_cache.bin", a->base_dir); }

static void save_cache(App *a)
{
	char p[1100];
	cache_path(a, p, sizeof(p));
	FILE *f = fopen(p, "wb");
	if (!f) return;
	uint32_t hdr[2] = { ART_MAGIC, a->roms.info.id };
	fwrite(hdr, sizeof(hdr), 1, f);
	for (int i = 0; i < ART_BGS; i++) put_img(f, &art.bg[i]);
	put_img(f, &art.logo);
	put_img(f, &art.hook);
	put_img(f, &art.map);
	put_img(f, &art.logo_shadow);
	for (int i = 0; i < ART_PORTRAITS; i++) put_img(f, &art.portrait[i]);
	for (int i = 0; i < ART_CHICKENS; i++) put_img(f, &art.chicken[i]);
	for (int i = 0; i < ART_POSES; i++) put_img(f, &art.pose[i]);
	for (int i = 0; i < ART_BUTCHERS; i++) put_img(f, &art.butcher[i]);
	fwrite(art.hud, sizeof(art.hud), 1, f);
	fclose(f);
}

static bool load_cache(App *a)
{
	char p[1100];
	cache_path(a, p, sizeof(p));
	FILE *f = fopen(p, "rb");
	if (!f) return false;
	uint32_t hdr[2];
	bool ok = fread(hdr, sizeof(hdr), 1, f) == 1 && hdr[0] == ART_MAGIC && hdr[1] == a->roms.info.id;
	for (int i = 0; ok && i < ART_BGS; i++) ok = get_img(f, &art.bg[i]);
	ok = ok && get_img(f, &art.logo) && get_img(f, &art.hook) && get_img(f, &art.map) && get_img(f, &art.logo_shadow);
	for (int i = 0; ok && i < ART_PORTRAITS; i++) ok = get_img(f, &art.portrait[i]);
	for (int i = 0; ok && i < ART_CHICKENS; i++) ok = get_img(f, &art.chicken[i]);
	for (int i = 0; ok && i < ART_POSES; i++) ok = get_img(f, &art.pose[i]);
	for (int i = 0; ok && i < ART_BUTCHERS; i++) ok = get_img(f, &art.butcher[i]);
	ok = ok && fread(art.hud, sizeof(art.hud), 1, f) == 1;
	art.hud_ok = ok && (art.hud[16 + 15] & 0xffffff);
	fclose(f);
	if (!ok) free_art();
	return ok;
}

/* ---- a little each frame -------------------------------------------------------------------- */
bool art_busy(void) { return frame >= 0; }

void art_abort(App *a)
{
	if (frame < 0) return;
	frame = -1;
	if (a->m) { a->m->layer_mask = 0xf; m92_reset(a->m); }
}

bool art_update(App *a, int frames_per_call)
{
	if (!a->have_rom || !a->m) return false;
	if (ready && art_rom == a->roms.info.id) return false;
	if (frame < 0 && failed_rom == a->roms.info.id) return false;
	if (frame < 0) {
		free_art();
		ui_set_art(NULL);
		if (load_cache(a)) {
			ready = true;
			art_rom = a->roms.info.id;
			ui_set_art(&art);
			return false;
		}
		m92_reset(a->m);
		a->m->in.dsw = 0xffbf;   /* MAME's defaults: the attract mode's timing does not depend on the user's */
		a->m->in.p1_p2 = a->m->in.p3_p4 = 0xffff;   /* nobody at the controls */
		a->m->in.coins = 0x7f;
		a->m->in.dsw3 = 0xff;
		later = !strcmp(a->roms.info.set, "hooku") ? us_later : !strcmp(a->roms.info.set, "hookj") ? japan_later : NULL;
		frame = 0;
		next_shot = 0;
	}
	float sink[4096];
	for (int k = 0; k < frames_per_call && frame <= LAST_FRAME; k++, frame++) {
		const Shot *s = next_shot < NSHOTS && shot_frame(next_shot) == frame ? &shots[next_shot] : NULL;
		a->m->layer_mask = s ? s->layers : 0xf;
		a->m->no_draw = !s;   /* (only the frames taken are drawn: drawing is most of a frame's work, and the game cannot tell) */
		m92_run_frame(a->m);
		a->m->no_draw = false;
		while (m92_sound_take(a->snd, sink, 4096) > 0) {}
		if (s) {
			take(a->m, s);
			if (s->kind == K_LOGO) clean_logo();
			if (s->kind == K_BG && s->index == 0) {
				/* the HUD's colours, as the demo game shows it: its writing (palette 0x19) and the players' frames (0x1a) */
				for (int p = 0; p < 32; p++) art.hud[p] = a->m->pen_rgb[0x190 + p] & 0xffffff;
				art.hud_ok = (art.hud[16 + 15] & 0xffffff) != 0;
			}
			if (MAKE_CHICKENS && s->kind == K_BG && s->index == 0) {
				make_chickens(a);
				make_butcher(a, &art.butcher[0], butcher_stand, (int)(sizeof(butcher_stand) / sizeof(Piece)));
				make_butcher(a, &art.butcher[1], butcher_jump, (int)(sizeof(butcher_jump) / sizeof(Piece)));
			}
			next_shot++;
		}
	}
	a->m->layer_mask = 0xf;
	if (frame <= LAST_FRAME) return true;
	/* the map: a game begun, with nobody else at the controls */
	for (int k = 0; k < frames_per_call && frame <= LAST_FRAME + MAP_FRAME; k++, frame++) {
		const int f = frame - LAST_FRAME;   /* 1: the first frame after the reset */
		if (f == 1) m92_reset(a->m);
		a->m->in.coins = (uint16_t)(f >= 600 && f < 608 ? 0x7b : f >= 640 && f < 648 ? 0x7e : 0x7f);
		a->m->in.p1_p2 = (uint16_t)(f >= 720 && (f - 720) % 40 < 8 ? 0xff7f : 0xffff);
		a->m->no_draw = f != MAP_FRAME;
		m92_run_frame(a->m);
		a->m->no_draw = false;
		while (m92_sound_take(a->snd, sink, 4096) > 0) {}
		if (f == MAP_FRAME) {
			free_img(&art.map);
			art.map.w = M92_SCREEN_W;
			art.map.h = M92_SCREEN_H;
			art.map.px = (uint32_t *)malloc(sizeof(uint32_t) * M92_SCREEN_W * M92_SCREEN_H);
			for (int i = 0; i < M92_SCREEN_W * M92_SCREEN_H; i++) art.map.px[i] = a->m->frame_rgb[i] | 0xff000000u;
		}
	}
	if (frame <= LAST_FRAME + MAP_FRAME) return true;
	frame = -1;
	a->m->in.coins = 0x7f;
	a->m->in.p1_p2 = 0xffff;
	m92_reset(a->m);
	ready = art.logo.px && art.bg[0].px;
	art_rom = a->roms.info.id;
	if (ready) { save_cache(a); ui_set_art(&art); }
	else failed_rom = art_rom;
	return false;
}

/* for the loading screen: whether the pictures of the ROM set in use are there (or cannot be made), and how far along */
bool art_done(const App *a) { return !a->have_rom || (ready && art_rom == a->roms.info.id) || (frame < 0 && failed_rom == a->roms.info.id); }
float art_progress(const App *a)
{
	if (art_done(a)) return 1.0f;
	return frame < 0 ? 0.0f : (float)frame / (float)(LAST_FRAME + MAP_FRAME + 1);
}

const UiArt *art_get(void) { return ready ? &art : NULL; }
