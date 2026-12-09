/*
 * intro.c - how the title screen arrives: the game's own map of Neverland, gone
 * brown with age, fills the screen while the rooster crows; on the music's
 * first brass call Captain Hook's arm swings in from the right and his hook
 * slashes it, and back again the other way, and on the second call it stabs at you. Where the hook
 * touches the paper it catches fire: the cuts smoulder, and with the stab the
 * map tears apart and burns away to the title and its menu, and the hook
 * slides down into its corner. Any key or click skips it.
 *
 * The map and the hook (with its cup and lace cuff) are the game's own (art.c
 * takes them from the ROM set). The paper, its burning and the flames are
 * worked at the game's size, 320x240, four screen dots to each of its own, so
 * they look of a piece with it, and cost little. The arm turns about an elbow
 * kept off the screen, so it is never seen to end. Its moments follow the
 * title theme as it plays (138 beats a minute), or the clock.
 */
#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI_F 3.14159265f
#define BEAT_S (60.0 / 138.0)
#define T0_S (2000.0 / 55930.0)
/* when things happen, in seconds from the music's start */
#define RISE0  0.55                       /* the arm comes up at the right */
#define SLASH1 (T0_S + 4.0 * BEAT_S)      /* the first brass call */
#define SLASH2 (T0_S + 5.5 * BEAT_S)      /* its last note */
#define STAB   (T0_S + 8.0 * BEAT_S)      /* the second call */
#define SLIDE0 (STAB + 0.12)
#define SLIDE1 (STAB + 1.25)
#define DONE   (STAB + 1.65)
#define SLASH_LEN 0.2

static float ease(float t) { t = fmaxf(0, fminf(1, t)); return t * t * (3 - 2 * t); }
static float ease_out(float t) { t = fmaxf(0, fminf(1, t)); return 1 - (1 - t) * (1 - t); }
static float lerpf(float a, float b, float t) { return a + (b - a) * t; }

static float hash2(int x, int y)
{
	uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
	h = (h ^ (h >> 13)) * 1274126177u;
	return ((h ^ (h >> 16)) & 0xffff) / 65535.0f;
}
static float vnoise(float x, float y)
{
	int xi = (int)floorf(x), yi = (int)floorf(y);
	float fx = x - xi, fy = y - yi;
	fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
	float a = hash2(xi, yi), b = hash2(xi + 1, yi), c = hash2(xi, yi + 1), d = hash2(xi + 1, yi + 1);
	return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}
static float fbm(float x, float y) { return vnoise(x, y) * 0.55f + vnoise(x * 2.1f, y * 2.1f) * 0.28f + vnoise(x * 4.3f, y * 4.3f) * 0.17f; }

/* ---- the arm --------------------------------------------------------------------------------------- */
/* in the hook's picture (267 wide, its point to the right): the elbow it turns
 * about, a little below where the picture ends, and the point */
#define PIC_W 267.0f
#define ELBOW_X 85.0f
#define ELBOW_Y 376.0f
#define POINT_X 257.0f
#define POINT_Y 79.0f
#define REACH 343.21f     /* from the one to the other */
#define BASE_ANG 59.92f   /* the way the point lies from the elbow in the picture: degrees, 0 right, 90 up */

/* the elbow on the screen; the way the point lies from it; the size; mirrored (the point then to the left) */
typedef struct { float ex, ey, ang, s; bool flip; } Pose;

static Pose pose_tip(float tx, float ty, float ang, float s, bool flip)
{
	const float a = ang * PI_F / 180;
	return (Pose){ tx - s * REACH * cosf(a), ty + s * REACH * sinf(a), ang, s, flip };
}

static int arm_end_seen;   /* debug: dots of the picture's last line drawn (the arm's end must stay off the screen) */

static void span_clip(float a0, float da, float lim, float *lo, float *hi)
{
	if (fabsf(da) < 1e-7f) { if (a0 < 0 || a0 >= lim) *hi = *lo - 1; return; }
	float t0 = -a0 / da, t1 = (lim - a0) / da;
	if (t0 > t1) { float q = t0; t0 = t1; t1 = q; }
	if (t0 > *lo) *lo = t0;
	if (t1 < *hi) *hi = t1;
}

static void arm_draw(UiCanvas *c, const UiCanvas *h, Pose p, int alpha)
{
	if (!h->px || p.s <= 0 || alpha <= 0) return;
	const float k = h->w / PIC_W, ex0 = ELBOW_X * k, ey0 = ELBOW_Y * k, s = p.s / k;
	const float d = (p.ang - (p.flip ? 180 - BASE_ANG : BASE_ANG)) * PI_F / 180, cs = cosf(d), sn = sinf(d);
	/* where its corners come: the part of the screen to go over */
	float bx0 = 1e9f, by0 = 1e9f, bx1 = -1e9f, by1 = -1e9f;
	for (int q = 0; q < 4; q++) {
		float vx = ((q & 1 ? h->w : 0) - ex0) * (p.flip ? -1 : 1), vy = (q & 2 ? h->h : 0) - ey0;
		float X = p.ex + s * (vx * cs + vy * sn), Y = p.ey + s * (-vx * sn + vy * cs);
		if (X < bx0) bx0 = X;
		if (X > bx1) bx1 = X;
		if (Y < by0) by0 = Y;
		if (Y > by1) by1 = Y;
	}
	int x0 = (int)floorf(bx0), x1 = (int)ceilf(bx1) + 1, y0 = (int)floorf(by0), y1 = (int)ceilf(by1) + 1;
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > c->w) x1 = c->w;
	if (y1 > c->h) y1 = c->h;
	if (x1 <= x0) return;
	const float du = (p.flip ? -cs : cs) / s, dv = sn / s;
	for (int y = y0; y < y1; y++) {
		/* back to the picture: undo the size and the turn; along the line it is a straight walk */
		const float fx = (x0 + 0.5f - p.ex) / s, fy = (y + 0.5f - p.ey) / s;
		const float vx = fx * cs - fy * sn, vy = fx * sn + fy * cs;
		const float u0 = ex0 + (p.flip ? -vx : vx), v0 = ey0 + vy;
		float lo = 0, hi = (float)(x1 - x0 - 1);
		span_clip(u0, du, (float)h->w, &lo, &hi);
		span_clip(v0, dv, (float)h->h, &lo, &hi);
		int a = (int)ceilf(lo), b = (int)floorf(hi);
		if (b < a) continue;
		float u = u0 + du * a, v = v0 + dv * a;
		uint32_t *dst = &c->px[y * c->w + x0 + a];
		for (int x = a; x <= b; x++, u += du, v += dv, dst++) {
			const int iu = (int)u, iv = (int)v;
			if ((unsigned)iu >= (unsigned)h->w || (unsigned)iv >= (unsigned)h->h) continue;
			const uint32_t q = h->px[iv * h->w + iu];
			if (!(q >> 24)) continue;
			if (iv == h->h - 1) arm_end_seen++;
			if (alpha >= 255) *dst = q | 0xff000000u;
			else ui_blend(c, x0 + x, y, (q & 0xffffff) | ((uint32_t)alpha << 24));
		}
	}
}

/* where the hook rests: the bottom right corner, its point into the screen */
static Pose rest_pose(const UiCanvas *hook, double t)
{
	const float s = 2.0f, bob = 6.0f * sinf((float)t * 1.1f);
	const float left = UI_W - 304.0f, top = 356.0f + bob;   /* of the mirrored picture */
	(void)hook;
	return (Pose){ left + s * (PIC_W - ELBOW_X), top + s * ELBOW_Y, 180 - BASE_ANG, s, true };
}

void intro_hook_draw(UiCanvas *c, const UiCanvas *hook, double t) { arm_draw(c, hook, rest_pose(hook, t), 255); }

/* the two cuts: each an arc the point draws as the arm turns about its elbow.
 * Both run from edge to edge of the screen and cross in its middle */
#define MARK_X 640.0f
#define MARK_Y 480.0f
typedef struct { float cx, cy, a0, a1; double t0; bool flip; } Cut;
static const Cut cuts[2] = {
	{ 1430, 1340, 96.5f, 162.5f, SLASH1, true },      /* from the right edge down to the bottom */
	{ 480, 1680, 115.0f, 46.0f, SLASH2, false },      /* backhand: from the left edge across to the right */
};
static float cut_radius(int k) { return hypotf(cuts[k].cx - MARK_X, cuts[k].cy - MARK_Y); }

/* the arm at a moment; false: not on the screen */
static bool arm_at(double t, const UiCanvas *hook, double now, Pose *p)
{
	const float s1 = cut_radius(0) / REACH, s2 = cut_radius(1) / REACH;
	const Cut *c1 = &cuts[0], *c2 = &cuts[1];
	if (t < RISE0) return false;
	if (t < SLASH1 + SLASH_LEN + 0.15) {
		/* up at the right, the hook held high; drawn back; then round and down, and on off the bottom */
		float a, ex = c1->cx, ey = c1->cy;
		if (t < SLASH1 - 0.2) {
			float u = ease_out((float)((t - RISE0) / 0.5));
			a = 99 + 1.2f * sinf((float)(t - RISE0) * 5);
			ex -= 300;
			ey += lerpf(760, 60, u) + 5 * sinf((float)(t - RISE0) * 3.3f);
		} else if (t < SLASH1 - 0.06) {
			float u = ease((float)((t - (SLASH1 - 0.2)) / 0.14));
			a = lerpf(99, c1->a0 - 8, u);
			ex += lerpf(-300, -50, u);
			ey += lerpf(60, 90, u);
		} else if (t < SLASH1) {
			float u = (float)((t - (SLASH1 - 0.06)) / 0.06);
			a = lerpf(c1->a0 - 8, c1->a0, u);
			ex += lerpf(-50, 0, u);
			ey += lerpf(90, 0, u);
		} else a = c1->a0 + (c1->a1 - c1->a0) * (float)((t - SLASH1) / SLASH_LEN);
		*p = (Pose){ ex, ey, a, s1, true };
		return true;
	}
	const double w0 = SLASH2 - 0.3;
	if (t < w0) return false;
	if (t < SLASH2 + SLASH_LEN + 0.22) {
		/* the hand comes back low at the left, cocked; then across and up to the right, and on, down off the bottom */
		float a, out = 0;
		if (t < SLASH2 - 0.06) { float u = ease_out((float)((t - w0) / 0.24)); a = lerpf(c2->a0 + 22, c2->a0 + 5, u); out = 420 * (1 - u); }
		else if (t < SLASH2) a = lerpf(c2->a0 + 5, c2->a0, (float)((t - (SLASH2 - 0.06)) / 0.06));
		else {
			a = c2->a0 + (c2->a1 - c2->a0) * (float)((t - SLASH2) / SLASH_LEN);   /* and on, past the right edge */
			float after = (float)((t - SLASH2 - SLASH_LEN) / 0.22);
			if (after > 0) out = 900 * after * after;
		}
		*p = (Pose){ c2->cx, c2->cy + out, a, s2, c2->flip };
		return true;
	}
	const double s0 = STAB - 0.3;
	if (t < s0) return false;
	const Pose rest = rest_pose(hook, now);
	if (t < STAB) {
		/* the stab: from the corner at the middle, and at you */
		float u = powf((float)((t - s0) / 0.3), 2.4f);
		*p = pose_tip(lerpf(1310, MARK_X, u), lerpf(1010, MARK_Y, u), 127, lerpf(2.2f, 4.0f, u), true);
	} else if (t < SLIDE0) {
		*p = pose_tip(MARK_X, MARK_Y, 127, 4.0f, true);
	} else if (t < SLIDE1) {
		/* drawn back, and down to its corner */
		float u = (float)((t - SLIDE0) / (SLIDE1 - SLIDE0)), e = ease(u);
		float ra = rest.ang * PI_F / 180, rtx = rest.ex + rest.s * REACH * cosf(ra), rty = rest.ey - rest.s * REACH * sinf(ra);
		*p = pose_tip(lerpf(MARK_X, rtx, e), lerpf(MARK_Y, rty, e), lerpf(127, rest.ang, e) + 7 * sinf(PI_F * u) * (1 - u),
			lerpf(4.0f, rest.s, ease_out(u)), true);
	} else *p = rest;
	return true;
}

/* ---- the paper ------------------------------------------------------------------------------------- */
#define LW 320
#define LH 240
#define CELL (UI_W / LW)
#define NCELL (LW * LH)
#define NSRC 4            /* where it burns from: the two cuts, the stab's hole, its edges */

static uint32_t paper[NCELL];        /* the map, in sepia */
static float dn[NSRC][NCELL];        /* how far from each (cells), made ragged */
static float tau[2][NCELL];          /* when the hook's point passes: the cuts */
static uint8_t piece[NCELL];         /* which of the four parts the cuts make */
static float piece_dir[4][2];        /* the way each is thrown */
static const uint32_t *paper_from;

static uint32_t ramp(float l)
{
	static const float stops[5][4] = { { 0, 46, 24, 10 }, { 70, 110, 66, 30 }, { 140, 176, 126, 66 }, { 200, 222, 190, 128 }, { 255, 246, 228, 180 } };
	for (int i = 0; i < 4; i++)
		if (l <= stops[i + 1][0]) {
			float k = (l - stops[i][0]) / (stops[i + 1][0] - stops[i][0]);
			return UI_RGBA((int)lerpf(stops[i][1], stops[i + 1][1], k), (int)lerpf(stops[i][2], stops[i + 1][2], k), (int)lerpf(stops[i][3], stops[i + 1][3], k), 255);
		}
	return UI_RGBA(246, 228, 180, 255);
}

static void ink(int x, int y, uint32_t v) { if (x >= 0 && y >= 0 && x < LW && y < LH) paper[y * LW + x] = v; }

static void make_paper(const UiCanvas *map)
{
	paper_from = map->px;
	/* the map in brown ink on old paper: its light and dark kept, a breath of its colours, stains, grain */
	for (int y = 0; y < LH; y++)
		for (int x = 0; x < LW; x++) {
			uint32_t p = map->px[(y * map->h / LH) * map->w + x * map->w / LW];
			int r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
			uint32_t v = ramp(0.30f * r + 0.59f * g + 0.11f * b);
			float st = fbm(x * 0.045f + 40, y * 0.045f + 9);
			float k = 1 - (st > 0.62f ? 0.14f : st > 0.55f ? 0.07f : 0), gr = (hash2(x, y) - 0.5f) * 8;
			int o[3] = { (v >> 16) & 255, (v >> 8) & 255, v & 255 }, in[3] = { r, g, b };
			for (int j = 0; j < 3; j++) {
				o[j] = (int)((o[j] * 0.92f + in[j] * 0.08f) * k + gr);
				o[j] = o[j] < 0 ? 0 : o[j] > 255 ? 255 : o[j];
			}
			paper[y * LW + x] = UI_RGBA(o[0], o[1], o[2], 255);
		}
	/* what makes it a pirate's: a dotted way in from the ship, and a red X */
	{
		const uint32_t dots = UI_RGBA(122, 34, 20, 255), red = UI_RGBA(176, 30, 22, 255), dark = UI_RGBA(96, 16, 12, 255);
		for (int i = 2; i <= 30; i++) {
			if (i % 2) continue;
			float t = i / 32.0f, u = 1 - t;
			int x = (int)(u * u * 62 + 2 * u * t * 118 + t * t * 196), y = (int)(u * u * 152 + 2 * u * t * 196 + t * t * 138);
			ink(x, y, dots); ink(x + 1, y, dots);
		}
		for (int i = -4; i <= 4; i++)
			for (int w = 0; w < 2; w++) {
				ink(196 + i + w, 132 + i, w ? dark : red);
				ink(196 - i + w, 132 + i, w ? dark : red);
			}
	}
	/* the fire's fields: how far each dot of the paper is from each place it starts, and when */
	int n[4] = { 0 };
	float sum[4][2] = { { 0 } };
	for (int y = 0; y < LH; y++)
		for (int x = 0; x < LW; x++) {
			const int i = y * LW + x;
			const float X = (x + 0.5f) * CELL, Y = (y + 0.5f) * CELL;
			int id = 0;
			for (int k = 0; k < 2; k++) {
				const Cut *c = &cuts[k];
				const float R = cut_radius(k), dx = X - c->cx, dy = Y - c->cy, rho = sqrtf(dx * dx + dy * dy);
				float phi = atan2f(-dy, dx) * 180 / PI_F;
				if (phi < 0) phi += 360;
				float along = (phi - c->a0) / (c->a1 - c->a0);
				along = along < 0 ? 0 : along > 1 ? 1 : along;
				const float d = fabsf(rho - R) / CELL;
				const float nz = (fbm(x * 0.11f + k * 17.0f, y * 0.11f + 5) - 0.5f) * 2;
				dn[k][i] = d + nz * (1.3f + 0.10f * d);
				tau[k][i] = (float)(c->t0 + SLASH_LEN * along);
				if (rho < R) id |= 1 << k;
			}
			{
				const float dx = (X - MARK_X) / CELL, dy = (Y - MARK_Y) / CELL, d = sqrtf(dx * dx + dy * dy);
				dn[2][i] = d * (0.8f + 0.4f * vnoise(atan2f(dy, dx) * 2.5f + 4, 1.5f));
				float e = (float)(x < LW - 1 - x ? x : LW - 1 - x), ey = (float)(y < LH - 1 - y ? y : LH - 1 - y);
				if (ey < e) e = ey;
				const float nz = (fbm(x * 0.09f + 70, y * 0.09f + 31) - 0.5f) * 2;
				dn[3][i] = e + 9 + nz * (1.3f + 0.10f * e);
			}
			piece[i] = (uint8_t)id;
			n[id]++; sum[id][0] += x; sum[id][1] += y;
		}
	for (int p = 0; p < 4; p++) {
		float dx = n[p] ? sum[p][0] / n[p] - MARK_X / CELL : 0, dy = n[p] ? sum[p][1] / n[p] - MARK_Y / CELL : 0, d = sqrtf(dx * dx + dy * dy) + 0.001f;
		piece_dir[p][0] = dx / d;
		piece_dir[p][1] = dy / d;
	}
}

/* the burning at a moment */
typedef struct { float t, far, hole, band; bool on[NSRC]; bool fierce; } Burn;

static Burn burn_now(double t)
{
	Burn b = { (float)t, 0, 0, 0.55f, { t >= SLASH1, t >= SLASH2, t >= STAB, t >= STAB }, t >= STAB };
	if (t >= STAB) {
		float u = (float)(t - STAB);
		b.far = 95 * powf(u, 1.8f);            /* it takes the lot in about a second */
		b.hole = 13 * fminf(1, u / 0.07f);
		b.band = 0.55f + 1.45f * fminf(1, u / 0.3f);
	}
	return b;
}

/* how far a dot of the paper is from the fire: below 0 it is gone */
static inline float burn_at(const Burn *b, int i)
{
	float m = 1e9f;
	for (int k = 0; k < 2; k++) {
		if (!b->on[k]) continue;
		const float u = b->t - tau[k][i];
		if (u < 0) continue;
		/* the cut itself, opening; then it smoulders, slowly wider */
		const float v = dn[k][i] - (0.5f + (u < 0.05f ? u * 14 : 0.7f) + 0.35f * u);
		if (v < m) m = v;
	}
	if (b->on[2]) { const float v = dn[2][i] - b->hole; if (v < m) m = v; }
	if (b->on[3]) { const float v = dn[3][i]; if (v < m) m = v; }
	return m - b->far;
}

/* ---- the flames: heat rising and cooling over the game's dots ------------------------------------- */
#define HEAT_MAX 63
static uint8_t heat[NCELL + 2 * LW], fuel[NCELL];   /* (two lines below the screen, always cold) */
static uint32_t rng = 0x9e3779b9u;
static inline uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

/* eight steps of colour, as the game would draw a flame: smoke red to white */
static const uint32_t fire_pal[8] = {
	UI_RGBA(120, 18, 8, 96), UI_RGBA(156, 26, 8, 176), UI_RGBA(204, 46, 10, 232), UI_RGBA(234, 94, 12, 255),
	UI_RGBA(250, 142, 24, 255), UI_RGBA(255, 190, 48, 255), UI_RGBA(255, 232, 100, 255), UI_RGBA(255, 255, 214, 255),
};

/* one step: each dot takes the heat of those under it, mixed, less a little; what burns feeds it */
static void fire_step(void)
{
	for (int y = 0; y < LH; y++) {
		uint8_t *row = &heat[y * LW];
		const uint8_t *b1 = row + LW, *b2 = row + 2 * LW;
		for (int x = 0; x < LW; x++) {
			const int xl = x ? x - 1 : 0, xr = x < LW - 1 ? x + 1 : x;
			int h = (b1[xl] + b1[x] + b1[xr] + b2[x]) >> 2;
			const int cool = 1 + (int)(rnd() & 3);
			h = h > cool ? h - cool : 0;
			if (fuel[y * LW + x] > h) h = fuel[y * LW + x];
			row[x] = (uint8_t)h;
		}
	}
}

static inline void cell_fill(UiCanvas *c, int x, int y, uint32_t v)
{
	uint32_t *d = &c->px[y * CELL * UI_W + x * CELL];
	for (int r = 0; r < CELL; r++, d += UI_W) { d[0] = v; d[1] = v; d[2] = v; d[3] = v; }
}

static inline uint32_t mix(uint32_t under, uint32_t over, int a)   /* over at a/256 */
{
	const uint32_t rb = (((under & 0xff00ff) * (256 - a) + (over & 0xff00ff) * a) >> 8) & 0xff00ff;
	const uint32_t g = (((under & 0x00ff00) * (256 - a) + (over & 0x00ff00) * a) >> 8) & 0x00ff00;
	return 0xff000000u | rb | g;
}

static void fire_draw(UiCanvas *c)
{
	for (int y = 0; y < LH; y++)
		for (int x = 0; x < LW; x++) {
			const int h = heat[y * LW + x];
			if (h < 4) continue;
			const uint32_t v = fire_pal[h >> 3];
			const int a = (int)(v >> 24);
			if (a >= 255) cell_fill(c, x, y, v);
			else cell_fill(c, x, y, mix(c->px[y * CELL * UI_W + x * CELL], v, a + (a >> 7)));
		}
}

/* the paper over the page: whole, cut and smouldering, then torn in four and burning away */
static void draw_paper(UiCanvas *c, double t, int tick, float fade, float flash, int shake_x, int shake_y)
{
	const Burn b = burn_now(t);
	const bool burning = b.on[0];
	int off[4][2] = { { 0 } };
	int pieces = 1;
	if (t >= STAB) {
		/* torn: the four parts jump apart, and drift */
		const float u = (float)(t - STAB), amt = 3 * (1 - expf(-14 * u)) + 7 * u;
		pieces = 4;
		for (int p = 0; p < 4; p++) {
			off[p][0] = (int)lroundf(piece_dir[p][0] * amt) + shake_x;
			off[p][1] = (int)lroundf(piece_dir[p][1] * amt) + shake_y;
		}
	}
	memset(fuel, 0, sizeof(fuel));
	const int fl = tick / 3;
	const float bd = b.band;
	for (int y = 0; y < LH; y++)
		for (int x = 0; x < LW; x++) {
			for (int p = 0; p < pieces; p++) {
				int i = y * LW + x;
				if (pieces > 1) {
					const int sx = x - off[p][0], sy = y - off[p][1];
					if ((unsigned)sx >= LW || (unsigned)sy >= LH) continue;
					i = sy * LW + sx;
					if (piece[i] != p) continue;
				}
				uint32_t v = paper[i];
				if (burning) {
					float m = burn_at(&b, i);
					if (m < 0) continue;   /* burnt through: the page shows */
					if (m < 9 * bd) {
						m += (hash2(i + fl * 57, fl * 131) - 0.5f) * 0.8f;   /* it flickers */
						if (m < 1.7f * bd) {
							/* alight: it feeds the flames, here more and there less (so they stand in tongues) */
							const float hot = hash2(x / 2 + (tick / 5) * 31, y / 2 + (tick / 5) * 17);
							v = m < 0.8f * bd ? UI_RGBA(255, 246, 192, 255) : UI_RGBA(255, 150, 30, 255);
							fuel[y * LW + x] = (uint8_t)(b.fierce ? (hot > 0.55f ? 63 : 30 + (int)(hot * 30)) : hot > 0.8f ? 30 : 12);
						}
						else if (m < 2.7f * bd) v = UI_RGBA(190, 50, 16, 255);
						else if (m < 4.6f * bd) v = UI_RGBA(38, 20, 10, 255);
						else v = mix(v, UI_RGBA(60, 34, 16, 255), (int)(190 * (1 - (m - 4.6f * bd) / (4.4f * bd))));
					}
				}
				if (flash > 0) v = mix(v, UI_RGBA(255, 244, 214, 255), (int)(flash * 200));
				if (fade < 1) v = mix(UI_RGBA(0, 0, 0, 255), v, (int)(fade * 256));
				cell_fill(c, x, y, v);
				break;
			}
		}
}

/* the sweep behind the hook's point as it cuts: a bright crescent along the arc */
static void draw_sweep(UiCanvas *c, double t)
{
	static uint32_t stamp[NCELL], stamp_now;
	for (int k = 0; k < 2; k++) {
		const Cut *cu = &cuts[k];
		const double since = t - cu->t0;
		if (since < 0 || since > SLASH_LEN + 0.12) continue;
		const float span = cu->a1 - cu->a0, dir = span > 0 ? 1.0f : -1.0f, tail = 34;
		const float head = cu->a0 + span * (float)(since / SLASH_LEN);   /* (on past the edge when it is done: it fades there) */
		const float R = cut_radius(k) / CELL, cx = cu->cx / CELL, cy = cu->cy / CELL;
		stamp_now++;
		for (float back = 0; back < tail; back += 0.1f) {
			const float phi = head - dir * back;
			if ((phi - cu->a0) * dir < -2 || (phi - cu->a1) * dir > 2) continue;
			const float g = 1 - back / tail, w = 0.6f + 3.2f * g * g, a = phi * PI_F / 180;
			for (float r = -w; r <= w; r += 0.5f) {
				const int x = (int)(cx + (R + r) * cosf(a)), y = (int)(cy - (R + r) * sinf(a));
				if ((unsigned)x >= LW || (unsigned)y >= LH || stamp[y * LW + x] == stamp_now) continue;
				stamp[y * LW + x] = stamp_now;
				const uint32_t col = fabsf(r) < w * 0.5f ? UI_RGBA(255, 255, 236, 255) : UI_RGBA(255, 214, 120, 255);
				cell_fill(c, x, y, mix(c->px[y * CELL * UI_W + x * CELL], col, (int)(250 * g)));
			}
		}
	}
}

/* ---- the intro, as a whole ---------------------------------------------------------------------- */
static int state;          /* 0 not yet, 1 playing, 2 done */
static double start;
static int last_tick;

bool intro_running(void) { return state == 1; }
void intro_skip(void) { if (state == 1) state = 2; }

/* the frame: the page (drawn by draw_page), the map over it, the fire, the hook; true while it goes on */
bool intro_draw(UiCanvas *c, double now, void (*draw_page)(void *ctx, UiCanvas *c, double t), void *ctx)
{
	const UiArt *art = ui_get_art();
	if (state == 0) {
		if (!art || !art->hook.px || !art->logo.px || !art->map.px) return false;
		state = 1;
		start = now;
		memset(heat, 0, sizeof(heat));
		last_tick = 0;
		draw_page(ctx, c, now);   /* (once now: what it makes ready the first time would be a hitch at the first cut) */
	}
	if (state != 1) return false;
	if (!art || !art->map.px || !art->hook.px) { state = 2; return false; }
	if (paper_from != art->map.px) make_paper(&art->map);
	/* its time: the music's, if the title theme is playing from its start; else the clock */
	double tc = now - start, tm = music_remix_time();
	double t = tm >= 0 && fabs(tm - tc) < 1.0 ? tm : tc;   /* (the music, when it began with the title) */
	const char *dbg = getenv("HOOK_DEBUG_INTRO_T");   /* held at a moment, to look at it */
	if (dbg) t = atof(dbg);
	if (t >= DONE) { state = 2; return false; }
	/* until the first cut the map hides the page: no need to draw it */
	if (t >= SLASH1) draw_page(ctx, c, now);
	int tick = (int)(t * 60), steps = tick - last_tick;
	if (dbg) steps = 1;
	if (steps < 0 || steps > 30) steps = 1;   /* (the clock was changed) */
	if (steps > 3) steps = 3;
	last_tick = tick;
	int shx = 0, shy = 0;
	float flash = 0;
	if (t >= STAB && t < STAB + 0.3) {
		float k = (float)(1 - (t - STAB) / 0.3);
		shx = (int)lroundf(3 * k * sinf((float)t * 90));
		shy = (int)lroundf(2 * k * cosf((float)t * 77));
		flash = fmaxf(0, 1 - (float)(t - STAB) / 0.12f);
	}
	draw_paper(c, t, tick, t < 0.25 ? (float)(t / 0.25) : 1.0f, flash, shx, shy);
	for (int k = 0; k < steps; k++) fire_step();
	fire_draw(c);
	draw_sweep(c, t);
	Pose p;
	if (arm_at(t, &art->hook, now, &p)) {
		arm_end_seen = 0;
		arm_draw(c, &art->hook, p, 255);
		if (arm_end_seen && getenv("HOOK_DEBUG_INTRO")) fprintf(stderr, "intro: the arm's end shows at %.2f s (%d dots)\n", t, arm_end_seen);
	}
	return true;
}
