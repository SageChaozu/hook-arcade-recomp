/*
 * scene.c - the title backdrop: an original, procedurally drawn moonlit
 * Neverland night (sky, stars, moon, clouds, an island of rock and palms
 * with moonlit edges, a pirate ship on the swell, the moon's path on the
 * sea, and a fairy trailing gold dust). The still parts are drawn once; the
 * rest moves each frame. A picture in assets/title.png replaces it.
 */
#include "ui.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define HORIZON 640
#define MOON_X 1075.0f
#define MOON_Y 190.0f
#define MOON_R 108.0f

static uint32_t still[UI_W * UI_H];
static uint8_t land[UI_W * UI_H];      /* 1 where the island hides the sky */
static bool built, custom;
static UiCanvas custom_img;

typedef struct { float x, y, b, phase, speed; } Star;
static Star stars[420];
typedef struct { float x, y, vx, vy, life; } Dust;
static Dust dust[400];
static int dust_next;

static uint32_t rng = 0x2468ace1u;
static float frand(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (float)(rng & 0xffffff) / 16777216.0f; }

/* ---- filled polygons with 4x4 supersampled edges ------------------------------------ */
static void poly(UiCanvas *c, const float *pts, int n, uint32_t argb, uint8_t *mask)
{
	float miny = 1e9f, maxy = -1e9f, minx = 1e9f, maxx = -1e9f;
	for (int i = 0; i < n; i++) {
		if (pts[i * 2 + 1] < miny) miny = pts[i * 2 + 1];
		if (pts[i * 2 + 1] > maxy) maxy = pts[i * 2 + 1];
		if (pts[i * 2] < minx) minx = pts[i * 2];
		if (pts[i * 2] > maxx) maxx = pts[i * 2];
	}
	int y0 = (int)miny < 0 ? 0 : (int)miny, y1 = (int)maxy + 1 > c->h ? c->h : (int)maxy + 1;
	int x0 = (int)minx < 0 ? 0 : (int)minx, x1 = (int)maxx + 1 > c->w ? c->w : (int)maxx + 1;
	int span = x1 - x0;
	if (span <= 0) return;
	static float cov[UI_W + 2];
	for (int y = y0; y < y1; y++) {
		memset(cov, 0, sizeof(float) * (size_t)(span + 1));
		for (int sub = 0; sub < 4; sub++) {
			float sy = y + (sub + 0.5f) / 4.0f;
			float xs[64];
			int nx = 0;
			for (int i = 0, j = n - 1; i < n; j = i++) {
				float ay = pts[i * 2 + 1], by = pts[j * 2 + 1];
				if ((ay > sy) != (by > sy) && nx < 64) {
					float ax = pts[i * 2], bx = pts[j * 2];
					xs[nx++] = ax + (sy - ay) * (bx - ax) / (by - ay);
				}
			}
			for (int a = 0; a < nx; a++)
				for (int b = a + 1; b < nx; b++)
					if (xs[b] < xs[a]) { float t = xs[a]; xs[a] = xs[b]; xs[b] = t; }
			for (int k = 0; k + 1 < nx; k += 2) {
				for (int ss = 0; ss < 4; ss++) {
					float off = (ss + 0.5f) / 4.0f;
					float l = xs[k] - off, r = xs[k + 1] - off;
					int xl = (int)ceilf(l), xr = (int)floorf(r);
					if (xl < x0) xl = x0;
					if (xr >= x1) xr = x1 - 1;
					for (int x = xl; x <= xr; x++) cov[x - x0] += 1.0f / 16.0f;
				}
			}
		}
		for (int x = x0; x < x1; x++) {
			float k = cov[x - x0];
			if (k <= 0) continue;
			if (k > 1) k = 1;
			uint32_t a = (uint32_t)((argb >> 24) * k);
			ui_blend(c, x, y, (argb & 0xffffff) | (a << 24));
			if (mask && k > 0.5f) mask[y * c->w + x] = 1;
		}
	}
}

static void palm(UiCanvas *c, float x, float y, float h, float lean, uint32_t col)
{
	/* a curved trunk and a crown of drooping fronds */
	float px = x, py = y;
	for (int i = 1; i <= 12; i++) {
		float t = i / 12.0f;
		float nx = x + lean * h * t * t, ny = y - h * t;
		ui_line(c, px, py, nx, ny, 9.0f - 4.0f * t, col);
		for (int k = -4; k <= 4; k++) land[((int)ny < 0 ? 0 : (int)ny) * UI_W + ((int)nx + k < 0 ? 0 : ((int)nx + k >= UI_W ? UI_W - 1 : (int)nx + k))] = 1;
		px = nx; py = ny;
	}
	for (int f = 0; f < 8; f++) {
		float ang = -2.85f + f * 0.4f + (f > 3 ? 0.35f : 0.0f);
		float len = h * (0.5f + 0.1f * (f & 1));
		float droop = len * (0.35f + 0.4f * fabsf(cosf(ang)));
		/* the spine, then the leaf around it: widest a third of the way out */
		float sx[13], sy[13];
		for (int k = 0; k <= 12; k++) {
			float t = k / 12.0f;
			sx[k] = px + cosf(ang) * len * t;
			sy[k] = py + sinf(ang) * len * t + droop * t * t;
		}
		float pts[52];
		int n = 0;
		for (int k = 0; k <= 12; k++) {
			int a = k < 12 ? k : 11, b = k < 12 ? k + 1 : 12;
			float dx = sx[b] - sx[a], dy = sy[b] - sy[a], l = sqrtf(dx * dx + dy * dy) + 1e-6f;
			float t = k / 12.0f, w = h * 0.075f * sinf(3.14159f * powf(t, 0.7f));
			pts[n++] = sx[k] - dy / l * w;
			pts[n++] = sy[k] + dx / l * w;
		}
		for (int k = 12; k >= 0; k--) {
			int a = k < 12 ? k : 11, b = k < 12 ? k + 1 : 12;
			float dx = sx[b] - sx[a], dy = sy[b] - sy[a], l = sqrtf(dx * dx + dy * dy) + 1e-6f;
			float t = k / 12.0f, w = h * 0.075f * sinf(3.14159f * powf(t, 0.7f));
			pts[n++] = sx[k] + dy / l * w;
			pts[n++] = sy[k] - dx / l * w;
		}
		poly(c, pts, n / 2, col, land);
	}
}

static void build_still(void)
{
	UiCanvas c = { still, UI_W, UI_H };
	memset(land, 0, sizeof(land));
	/* sky */
	for (int y = 0; y < HORIZON; y++) {
		float t = (float)y / HORIZON;
		uint32_t col;
		if (t < 0.6f) {
			float k = t / 0.6f;
			col = UI_RGBA((int)(7 + 21 * k), (int)(10 + 16 * k), (int)(36 + 40 * k), 255);
		} else {
			float k = (t - 0.6f) / 0.4f;
			col = UI_RGBA((int)(28 + 52 * k), (int)(26 + 22 * k), (int)(76 + 34 * k), 255);
		}
		for (int x = 0; x < UI_W; x++) still[y * UI_W + x] = col;
	}
	/* stars */
	for (int i = 0; i < 420; i++) {
		Star *s = &stars[i];
		s->x = frand() * UI_W;
		s->y = frand() * frand() * (HORIZON - 40);
		s->b = 0.25f + 0.75f * frand() * frand();
		s->phase = frand() * 6.283f;
		s->speed = 0.6f + 2.5f * frand();
		ui_disc(&c, s->x, s->y, 0.5f + 1.1f * s->b, UI_RGBA(255, 250, 235, (int)(140 * s->b)));
	}
	/* the moon and its halo */
	ui_glow(&c, MOON_X, MOON_Y, 480, UI_RGBA(255, 214, 160, 70));
	ui_glow(&c, MOON_X, MOON_Y, 200, UI_RGBA(255, 236, 190, 110));
	ui_disc(&c, MOON_X, MOON_Y, MOON_R, UI_RGBA(255, 246, 218, 255));
	ui_disc(&c, MOON_X - 18, MOON_Y - 8, MOON_R - 6, UI_RGBA(255, 252, 238, 120));
	static const float craters[][3] = { { -38, -30, 16 }, { 22, 28, 22 }, { 40, -40, 10 }, { -12, 46, 12 }, { -54, 18, 9 }, { 58, 6, 7 } };
	for (int i = 0; i < 6; i++)
		ui_disc(&c, MOON_X + craters[i][0], MOON_Y + craters[i][1], craters[i][2], UI_RGBA(205, 190, 160, 70));
	/* clouds drifting across the moon */
	for (int i = 0; i < 46; i++) {
		float cx = 480 + frand() * 780, cy = 150 + frand() * 260;
		float w = 60 + frand() * 140;
		for (int k = -3; k <= 3; k++)
			ui_glow(&c, cx + k * w * 0.35f, cy + (frand() - 0.5f) * 12, w * 0.55f, UI_RGBA(120, 100, 160, 16));
	}
	/* the horizon's glow */
	for (int y = HORIZON - 70; y < HORIZON; y++)
		ui_fill_rect(&c, 0, y, UI_W, 1, UI_RGBA(200, 120, 150, (int)(40.0f * (y - (HORIZON - 70)) / 70.0f)));
	/* sea */
	for (int y = HORIZON; y < UI_H; y++) {
		float k = (float)(y - HORIZON) / (UI_H - HORIZON);
		ui_fill_rect(&c, 0, y, UI_W, 1, UI_RGBA((int)(30 - 24 * k), (int)(28 - 22 * k), (int)(78 - 52 * k), 255));
	}
	/* a far island */
	static const float far_isle[] = { 700, HORIZON, 760, HORIZON - 20, 800, HORIZON - 28, 850, HORIZON - 16, 905, HORIZON - 22, 960, HORIZON };
	poly(&c, far_isle, 6, UI_RGBA(40, 30, 70, 255), NULL);
	/* the main island: cliffs and a peak, then palms */
	static const float isle[] = {
		0, HORIZON + 40, 0, 260, 40, 250, 90, 300, 130, 280, 175, 330, 230, 300, 260, 360, 320, 400,
		355, 380, 400, 450, 470, 500, 520, 560, 585, 600, 640, HORIZON + 6, 700, HORIZON + 40 };
	const uint32_t rock = UI_RGBA(16, 11, 30, 255);
	poly(&c, isle, (int)(sizeof(isle) / sizeof(isle[0]) / 2), rock, land);
	/* a skull-shaped rock on the cliff face: two hollow eyes catching no light */
	ui_disc(&c, 150, 420, 22, UI_RGBA(6, 4, 14, 255));
	ui_disc(&c, 215, 420, 22, UI_RGBA(6, 4, 14, 255));
	static const float nose[] = { 182, 448, 172, 472, 192, 472 };
	poly(&c, nose, 3, UI_RGBA(6, 4, 14, 255), NULL);
	palm(&c, 300, 405, 170, 0.35f, rock);
	palm(&c, 390, 455, 140, 0.55f, rock);
	palm(&c, 220, 330, 120, -0.25f, rock);
	/* moonlight on the island's right-hand edges */
	for (int y = 1; y < UI_H - 1; y++)
		for (int x = 1; x < UI_W - 4; x++) {
			if (!land[y * UI_W + x]) continue;
			int lit = 0;
			for (int k = 1; k <= 3; k++) if (!land[y * UI_W + x + k] && !land[(y - 1) * UI_W + x + k]) { lit = 4 - k; break; }
			if (lit) ui_blend(&c, x, y, UI_RGBA(190, 170, 230, 40 * lit));
		}
	/* the island's reflection in the sea */
	for (int y = HORIZON + 4; y < UI_H; y++) {
		int src = HORIZON - (y - HORIZON) / 1;
		if (src < 0) break;
		for (int x = 0; x < 700; x++)
			if (land[src * UI_W + x]) ui_blend(&c, x, y, UI_RGBA(8, 6, 20, 110));
	}
	/* a vignette */
	for (int y = 0; y < UI_H; y++)
		for (int x = 0; x < UI_W; x++) {
			float dx = (x - UI_W / 2.0f) / (UI_W / 2.0f), dy = (y - UI_H / 2.0f) / (UI_H / 2.0f);
			float d = dx * dx * 0.7f + dy * dy;
			if (d > 0.45f) ui_blend(&c, x, y, UI_RGBA(0, 0, 8, (int)fminf(200.0f, (d - 0.45f) * 220.0f)));
		}
	built = true;
}

static void ship(UiCanvas *c, float x, float y, float s)
{
	const uint32_t dark = UI_RGBA(12, 9, 24, 255);
	float hull[] = { x - 90 * s, y - 14 * s, x + 96 * s, y - 20 * s, x + 74 * s, y + 6 * s, x - 70 * s, y + 6 * s, x - 98 * s, y - 30 * s };
	poly(c, hull, 5, dark, NULL);
	static const float mast_x[3] = { -52, 4, 58 }, mast_h[3] = { 120, 150, 110 };
	for (int m = 0; m < 3; m++) {
		float mx = x + mast_x[m] * s;
		ui_line(c, mx, y - 14 * s, mx, y - mast_h[m] * s, 3.0f * s, dark);
		for (int sl = 0; sl < 2; sl++) {
			float top = y - (mast_h[m] - 12 - sl * 46) * s, bot = top + 38 * s;
			float w = (34 - sl * 4) * s;
			float sail[] = { mx - w, top, mx + w, top, mx + w * 1.08f, bot, mx - w * 1.08f, bot };
			poly(c, sail, 4, UI_RGBA(50, 42, 72, 255), NULL);
			/* the moon lights the sails' right edges */
			ui_line(c, mx + w, top, mx + w * 1.08f, bot, 2.0f * s, UI_RGBA(210, 190, 230, 90));
		}
		float flag[] = { mx, y - mast_h[m] * s, mx + 18 * s, y - (mast_h[m] - 5) * s, mx, y - (mast_h[m] - 10) * s };
		poly(c, flag, 3, dark, NULL);
	}
	ui_line(c, x + 96 * s, y - 20 * s, x + 150 * s, y - 52 * s, 2.0f * s, dark);   /* the bowsprit */
}

static const UiArt *g_art;
static double art_since = -1;

void ui_set_art(const UiArt *art) { g_art = art; art_since = -1; }
const UiArt *ui_get_art(void) { return g_art; }

/* one stage, 4.4 times its size, drifting slowly from side to side */
static void stage(UiCanvas *c, const UiCanvas *img, double t, int which, int alpha)
{
	if (!img->px) return;
	const float scale = 4.4f;
	float span = img->w * scale - c->w, vspan = img->h * scale - c->h;
	float u = 0.5f + 0.5f * sinf((float)t * 0.045f + which * 1.7f);
	ui_blit_scaled(c, img, -span * u, -vspan * 0.5f, scale, alpha, false);
}

/* the game's look: the picture at the board's 320x240, each pixel 4x4, with
 * the colour levels of 16-bit backgrounds and ordered dithering in the gradients */
static void pixelate(UiCanvas *c)
{
	static const int bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
	for (int by = 0; by < UI_H / 4; by++)
		for (int bx = 0; bx < UI_W / 4; bx++) {
			uint32_t *p = &c->px[by * 4 * UI_W + bx * 4];
			int r = 0, g = 0, b = 0;
			for (int y = 0; y < 4; y++)
				for (int x = 0; x < 4; x++) {
					uint32_t q = p[y * UI_W + x];
					r += (q >> 16) & 255; g += (q >> 8) & 255; b += q & 255;
				}
			/* 16 levels a channel, the threshold moving with the pixel's place in a 4x4 pattern */
			int d = bayer[by & 3][bx & 3] - 8;   /* -8..7 */
			int lv[3] = { r / 16, g / 16, b / 16 };
			for (int k = 0; k < 3; k++) {
				int v = lv[k] + d;
				v = v < 0 ? 0 : (v > 255 ? 255 : v);
				v = (v / 17) * 17;
				lv[k] = v;
			}
			uint32_t out = 0xff000000u | ((uint32_t)lv[0] << 16) | ((uint32_t)lv[1] << 8) | (uint32_t)lv[2];
			for (int y = 0; y < 4; y++)
				for (int x = 0; x < 4; x++) p[y * UI_W + x] = out;
		}
}

/* the drawn night: Neverland's sky, the ship on the swell, Tinker Bell's trail */
static void night_scene(UiCanvas *c, double t)
{
	if (!built) build_still();
	memcpy(c->px, still, sizeof(still));
	/* stars twinkle */
	for (int i = 0; i < 420; i += 3) {
		Star *s = &stars[i];
		if (land[(int)s->y * UI_W + (int)s->x]) continue;
		float tw = 0.5f + 0.5f * sinf((float)t * s->speed + s->phase);
		if (tw > 0.75f) ui_disc(c, s->x, s->y, 0.8f + 1.4f * s->b * tw, UI_RGBA(255, 252, 240, (int)(180 * s->b * tw)));
	}
	/* the moon's path on the water */
	for (int y = HORIZON + 3; y < UI_H; y += 2) {
		float k = (float)(y - HORIZON) / (UI_H - HORIZON);
		float half = 26 + 190 * k;
		for (int seg = 0; seg < 4; seg++) {
			uint32_t hsh = (uint32_t)y * 2654435761u ^ (uint32_t)seg * 40503u;
			hsh ^= hsh >> 15; hsh *= 2246822519u; hsh ^= hsh >> 13;
			float r1 = (hsh & 0xffff) / 65536.0f, r2 = (hsh >> 16) / 65536.0f;
			/* each glint sits still-ish and blinks; more of them near the middle */
			float off = (r1 - 0.5f) * (r1 - 0.5f) * 4.0f * (r1 < 0.5f ? -1.0f : 1.0f);
			float cx = MOON_X + off * half + sinf((float)t * 0.8f + r2 * 30.0f) * 6.0f * (1 + k);
			float blink = 0.5f + 0.5f * sinf((float)t * (1.5f + 2.5f * r2) + r1 * 40.0f);
			if (blink < 0.35f) continue;
			float w = (4 + 26 * k) * (0.4f + 0.6f * r2);
			int a = (int)(140 * blink * (1.0f - fabsf(off) * 0.6f) * (1 - k * 0.5f));
			ui_fill_rect(c, (int)(cx - w), y, (int)(2 * w), 2, UI_RGBA(255, 230, 175, a));
		}
	}
	/* the ship rides the swell */
	float bob = sinf((float)t * 0.9f) * 3.0f;
	ship(c, 985, HORIZON + 8 + bob, 0.72f);
	/* a fairy's flight, trailing gold dust */
	float fx = 640 + 470 * sinf((float)t * 0.23f), fy = 300 + 150 * sinf((float)t * 0.41f + 1.3f);
	for (int k = 0; k < 3; k++) {
		Dust *d = &dust[dust_next++ % 400];
		d->x = fx + (frand() - 0.5f) * 8;
		d->y = fy + (frand() - 0.5f) * 8;
		d->vx = (frand() - 0.5f) * 0.6f;
		d->vy = 0.3f + frand() * 0.6f;
		d->life = 1.0f;
	}
	for (int i = 0; i < 400; i++) {
		Dust *d = &dust[i];
		if (d->life <= 0) continue;
		d->x += d->vx;
		d->y += d->vy;
		d->life -= 0.012f;
		float tw = 0.6f + 0.4f * sinf((float)t * 9 + i);
		ui_disc(c, d->x, d->y, 1.2f + 1.2f * d->life, UI_RGBA(255, 222, 120, (int)(220 * d->life * tw)));
	}
	ui_glow(c, fx, fy, 70, UI_RGBA(255, 230, 140, 120));
	ui_glow(c, fx, fy, 22, UI_RGBA(255, 250, 220, 230));
	ui_disc(c, fx, fy, 4, UI_RGBA(255, 255, 245, 255));
	pixelate(c);
}

/* the title screen's backdrop goes round: the drawn night first, then the
 * game's own stages (once art.c has them), each about 13 s, one fading into
 * the next */
static void draw_slot(UiCanvas *c, int slot, double t, int alpha)
{
	if (slot > 0) { stage(c, &g_art->bg[slot - 1], t, slot - 1, alpha); return; }
	if (alpha >= 255) { night_scene(c, t); return; }
	static uint32_t tmp_px[UI_W * UI_H];
	UiCanvas tmp = { tmp_px, UI_W, UI_H };
	night_scene(&tmp, t);
	ui_blit_scaled(c, &tmp, 0, 0, 1.0f, alpha, false);
}

void ui_scene_draw(UiCanvas *c, double t, int darken)
{
	static int tried;
	if (!tried) {
		tried = 1;
		char path[1200];
		if (ui_find_asset("title.png", path, sizeof(path)) || ui_find_asset("title.jpg", path, sizeof(path)))
			custom = ui_image_load(path, &custom_img);
	}
	int n = 0;
	if (g_art) for (int i = 0; i < ART_BGS; i++) if (g_art->bg[i].px) n++;
	if (custom) {
		ui_image_cover(c, &custom_img);
	} else if (!n) {
		night_scene(c, t);
	} else {
		const double hold = 13.0, fade = 2.5;
		if (art_since < 0) art_since = t;
		double local = t - art_since;
		int slots = n + 1;
		int cur = (int)(local / hold) % slots, nxt = (cur + 1) % slots;
		double into = fmod(local, hold);
		draw_slot(c, cur, t, 255);
		float stage_w = cur ? 1.0f : 0.0f;   /* how much of the picture is a stage (they need darkening) */
		if (into > hold - fade) {
			float k = (float)((into - (hold - fade)) / fade);
			draw_slot(c, nxt, t, (int)(255 * k));
			stage_w = stage_w * (1 - k) + (nxt ? k : 0.0f);
		}
		if (stage_w > 0) {
			/* the menus need a little darkness over the stages: more at the top and bottom */
			ui_dim(c, (int)(95 * stage_w));
			ui_vgradient(c, 0, 0, c->w, 300, UI_RGBA(4, 4, 14, (int)(150 * stage_w)), UI_RGBA(4, 4, 14, 0));
			ui_vgradient(c, 0, c->h - 320, c->w, 320, UI_RGBA(4, 4, 14, 0), UI_RGBA(4, 4, 14, (int)(190 * stage_w)));
		}
	}
	if (darken > 0) ui_dim(c, darken);
}
