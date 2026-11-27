/*
 * dance.c - the title screen's secret: the Chicken Crew dancing to the title
 * theme on the docks (click the game's logo three times; Esc, or B on a pad,
 * goes back). The choreography is a friend's GIF's (made in Python with the
 * game's chicken sprites, each tinted and named after someone), set to the
 * music beat by beat: the crew drops in on the opening's brass calls, dances
 * the theme, takes spotlight solos through the bridge while the rest peck on
 * the chickens' clucks, has a disco, and runs from the Butcher, until Desmaku
 * lands on his head for the last crow. The pictures (the docks, the chickens,
 * the Butcher) are the game's own, taken from the ROM set by art.c.
 *
 * Positions are in the GIF's scene, 1080x810 (the game's 320x240 at 3.375);
 * a camera takes part of it to the 1280x960 canvas. Times are in beats of the
 * title theme (138 a minute), from its first.
 */
#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SW 1080.0f
#define SH 810.0f
#define BEAT_S (60.0 / 138.0)
#define T0_S (2000.0 / 55930.0)           /* the theme's first beat, seconds into it */
#define LOOP_S ((2000.0 + 28 * 16 * 55930.0 * 60.0 / 138.0 / 4.0) / 55930.0)   /* where it goes round */
#define END_B 112.0                        /* the landing on the Butcher: the theme's last beat */

/* ---- the crew --------------------------------------------------------------------------------- */
enum { EX_NONE, EX_CROWN, EX_EARS };
typedef struct { const char *name; uint8_t r, g, b; float hl, scale, hx, hy; int extra; } Crew;
static const Crew crew[] = {
	{ "Desmaku", 255, 196, 50, .55f, 2.95f, 540, 790, EX_CROWN },
	{ "Reights", 60, 200, 170, .50f, 2.20f, 135, 560, EX_NONE },
	{ "Gotham Beauty", 95, 65, 145, .30f, 2.50f, 160, 715, EX_NONE },
	{ "RF", 70, 110, 255, .45f, 2.20f, 330, 560, EX_NONE },
	{ "Snuggle Tiem Kitty", 255, 170, 210, .62f, 2.15f, 342, 718, EX_EARS },
	{ "Juno", 185, 135, 255, .50f, 2.20f, 535, 560, EX_NONE },
	{ "Samsonite", 190, 135, 85, .40f, 2.20f, 740, 560, EX_NONE },
	{ "Skati", 90, 205, 255, .50f, 2.50f, 732, 715, EX_NONE },
	{ "Sage Chaozu", 140, 185, 125, .45f, 2.20f, 935, 560, EX_NONE },
	{ "UberMitchy", 255, 105, 55, .45f, 2.50f, 910, 715, EX_NONE },
};
#define NCREW ((int)(sizeof(crew) / sizeof(crew[0])))
#define LEADER 0
#define KITTY 4

static const char *CROWN[] = {
	"..o...o...o..", ".oYo.oYo.oYo.", ".oYYoYYYoYYo.", ".oYYYYYYYYYo.", ".oYRYYBYYRYo.", ".oSSSSSSSSSo.", "..ooooooooo..",
};
static const char *EAR_L[] = { "o......", "oo.....", "oPo....", "oPPo...", "oPIPo..", "oPIIPo.", "oPIIIPo", "oPPPPPo" };
static const char *HEART[] = { ".XX.XX.", "XWXXXXX", "XXXXXXX", ".XXXXX.", "..XXX..", "...X..." };
static const char *NOTE[] = { "...XXX", "...X.X", "...X.X", "...X..", ".XXX..", "XXXX..", ".XX..." };
static const uint32_t note_col[4] = { 0xfffff078u, 0xff8ce6ffu, 0xffff96dcu, 0xffaaff96u };

static uint32_t pattern_col(char ch)
{
	switch (ch) {
	case 'o': return UI_RGBA(80, 40, 10, 255);
	case 'Y': return UI_RGBA(255, 214, 50, 255);
	case 'S': return UI_RGBA(205, 140, 20, 255);
	case 'R': return UI_RGBA(230, 30, 50, 255);
	case 'B': return UI_RGBA(70, 140, 255, 255);
	}
	return 0;
}

/* ---- their pictures: the game's seven chicken poses, twice the size (the GIF's
 * pixels), facing left, tinted, with the crown and the ears ---------------------------------- */
static UiCanvas frames[NCREW][ART_POSES];
static const UiArt *frames_from;

static void put(UiCanvas *c, int x, int y, uint32_t v) { if (x >= 0 && y >= 0 && x < c->w && y < c->h) c->px[y * c->w + x] = v; }

static void make_frames(const UiArt *art)
{
	for (int i = 0; i < NCREW; i++)
		for (int f = 0; f < ART_POSES; f++) { free(frames[i][f].px); frames[i][f].px = NULL; }
	frames_from = art;
	for (int f = 0; f < ART_POSES; f++) {
		const UiCanvas *src = &art->pose[f];
		if (!src->px) return;
		/* tight around the bird, as the GIF's were */
		int x0 = 99, y0 = 99, x1 = -1, y1 = -1;
		for (int y = 0; y < src->h; y++)
			for (int x = 0; x < src->w; x++)
				if (src->px[y * src->w + x] >> 24) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
		if (x1 < 0) return;
		int w = (x1 - x0 + 1) * 2, h = (y1 - y0 + 1) * 2 + 8;
		for (int i = 0; i < NCREW; i++) {
			const Crew *cr = &crew[i];
			UiCanvas *c = &frames[i][f];
			c->w = w; c->h = h;
			c->px = (uint32_t *)calloc((size_t)w * h, sizeof(uint32_t));
			float mid[3] = { cr->r, cr->g, cr->b }, hi[3];
			for (int k = 0; k < 3; k++) hi[k] = mid[k] + (255 - mid[k]) * cr->hl;
			for (int y = 8; y < h; y++)
				for (int x = 0; x < w; x++) {
					/* mirrored (the game's face right), doubled, 8 clear rows on top */
					uint32_t p = src->px[(y0 + (y - 8) / 2) * src->w + x1 - x / 2];
					if (!(p >> 24)) continue;
					float rgb[3] = { (float)((p >> 16) & 255), (float)((p >> 8) & 255), (float)(p & 255) };
					float mx = fmaxf(rgb[0], fmaxf(rgb[1], rgb[2])), mn = fminf(rgb[0], fminf(rgb[1], rgb[2]));
					float sat = (mx - mn) / fmaxf(mx, 1), L = (rgb[0] * .3f + rgb[1] * .59f + rgb[2] * .11f) / 255.0f;
					float wgt = fminf(1, fmaxf(0, (0.32f - sat) / 0.12f));   /* only the white feathers */
					float out[3];
					for (int k = 0; k < 3; k++) {
						float ramp = L < 0.62f ? mid[k] * fminf(1, L / 0.62f) : mid[k] + (hi[k] - mid[k]) * fminf(1, (L - 0.62f) / 0.38f);
						out[k] = rgb[k] * (1 - wgt) + ramp * wgt;
					}
					c->px[y * w + x] = UI_RGBA((int)out[0], (int)out[1], (int)out[2], 255);
				}
			/* the top of the comb */
			int cy0 = -1, xl = w, xr = -1;
			for (int y = 0; y < h && cy0 < 0; y++)
				for (int x = 0; x < w; x++) {
					uint32_t p = c->px[y * w + x];
					int r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
					if ((p >> 24) && r > 120 && r - g > 45 && b < 110) { cy0 = y; break; }
				}
			if (cy0 < 0) continue;
			for (int y = cy0; y <= cy0 + 3 && y < h; y++)
				for (int x = 0; x < w; x++) {
					uint32_t p = c->px[y * w + x];
					int r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
					if ((p >> 24) && r > 120 && r - g > 45 && b < 110) { if (x < xl) xl = x; if (x > xr) xr = x; }
				}
			if (cr->extra == EX_CROWN) {
				int cx = (xl + xr) / 2;
				for (int j = 0; j < 7; j++)
					for (int k = 0; CROWN[j][k]; k++) if (CROWN[j][k] != '.') put(c, cx - 6 + k, cy0 - 5 + j, pattern_col(CROWN[j][k]));
			} else if (cr->extra == EX_EARS) {
				/* a pink comb and wattle, and the ears */
				for (int q = 0; q < w * h; q++) {
					uint32_t p = c->px[q];
					int r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
					if ((p >> 24) && r - g > 45 && b < 120 && r > 100) {
						float L = (r * .3f + g * .59f + b * .11f) / 255.0f * 1.9f;
						c->px[q] = UI_RGBA((int)fminf(255, 255 * fminf(1, L)), (int)fminf(255, 90 * L), (int)fminf(255, 150 * L), 255);
					}
				}
				for (int j = 0; j < 8; j++)
					for (int k = 0; k < 7; k++) {
						char l = EAR_L[j][k], rr = EAR_L[j][6 - k];
						uint32_t cl = l == 'o' ? UI_RGBA(90, 30, 60, 255) : l == 'P' ? UI_RGBA(255, 190, 220, 255) : l == 'I' ? UI_RGBA(255, 120, 170, 255) : 0;
						uint32_t cr2 = rr == 'o' ? UI_RGBA(90, 30, 60, 255) : rr == 'P' ? UI_RGBA(255, 190, 220, 255) : rr == 'I' ? UI_RGBA(255, 120, 170, 255) : 0;
						if (cl) put(c, xl - 3 + k, cy0 - 6 + j, cl);
						if (cr2) put(c, xl + 7 + k, cy0 - 6 + j, cr2);
					}
			}
		}
	}
}

/* ---- the music's moments, in beats ---------------------------------------------------------------- */
static float clucks[128];
static int nclucks;
static const float stabs[] = { 67, 67.5f, 71, 71.5f };
static void pat(float b0, const char *s) { for (int i = 0; s[i]; i++) if (s[i] == 'c' && nclucks < 128) clucks[nclucks++] = b0 + i / 4.0f; }
static void init_clucks(void)
{
	if (nclucks) return;
	pat(4, "............cccc"); pat(8, "............cc.."); pat(44, "........cccc.c.."); pat(48, "........cccc.c..");
	pat(52, "........ccc....."); pat(56, "........cccc.c.."); pat(60, "............cccc"); pat(72, "cccccccccccccccc");
	pat(108, "........ccccc...");
}
static float since(float B, const float *ev, int n)
{
	float best = 99;
	for (int i = 0; i < n; i++) if (ev[i] <= B && B - ev[i] < best) best = B - ev[i];
	return best;
}
static float ease(float t) { t = fmaxf(0, fminf(1, t)); return t * t * (3 - 2 * t); }
static float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static float fracf(float x) { return x - floorf(x); }
#define PI_F 3.14159265f

/* ---- where each one is, and how ------------------------------------------------------------------- */
typedef struct { float x, y, hop, sx, sy, rot; int fr; bool flip, vis, shadow, bang; } St;

static bool home_flip(int i) { return i != LEADER && crew[i].hx < 500; }   /* the left side faces the middle */

static void idle(St *st, float B)
{
	float ph = fracf(B);
	st->fr = 1 + ((int)floorf(B)) % 2;
	st->sy = 1 - 0.06f * expf(-ph * 6); st->sx = 1 + 0.05f * expf(-ph * 6);
}

static bool peck(St *st, float B)
{
	float d = since(B, clucks, nclucks);
	if (d >= 0.25f) return false;
	float k = expf(-d * 14);
	st->fr = 0; st->sy = 1 - 0.12f * k; st->sx = 1 + 0.1f * k; st->rot = 10 * k * (st->flip ? 1 : -1);
	return true;
}

typedef struct { float beat; int who[2]; int n; } Spot;
static const Spot spots[] = { { 48, { 1, 2 }, 2 }, { 52, { 3, 5 }, 2 }, { 56, { 6, 8 }, 2 }, { 60, { 7, 9 }, 2 }, { 64, { 4 }, 1 }, { 68, { 0 }, 1 } };
static const Spot *spot_at(float B)
{
	for (int k = 0; k < 6; k++) if (spots[k].beat <= B && B < spots[k].beat + 4) return &spots[k];
	return NULL;
}
static bool in_spot(const Spot *s, int i) { for (int k = 0; s && k < s->n; k++) if (s->who[k] == i) return true; return false; }

/* the opening: who comes in on which brass call (0 from the sky, -1 from the left, 1 the right) */
static const struct { int side; float land; } entry[NCREW] = {
	{ 0, 0.9f }, { -1, 4.0f }, { -1, 4.75f }, { -1, 5.5f }, { 0, 12.75f }, { 0, 12.0f }, { 1, 9.5f }, { 0, 13.5f }, { 1, 8.0f }, { 1, 8.75f },
};
static const int exit_order[NCREW] = { 8, 9, 6, 7, 5, 4, 3, 2, 1, 0 };   /* the rightmost first, Desmaku last */

#define BX 560.0f
#define BY 770.0f
static float butcher_h = 380;

static St state(int i, float B)
{
	const Crew *cr = &crew[i];
	float hx = cr->hx, hy = cr->hy, ph = fracf(B);
	St st = { hx, hy, 0, 1, 1, 0, 1, home_flip(i), true, true, false };
	bool cute = i == KITTY, lead = i == LEADER;
	if (B < 16) {
		float land = entry[i].land, dur = fminf(1.25f, land);
		if (B < land - dur) { st.vis = false; return st; }
		if (B < land) {
			float u = (B - (land - dur)) / dur;
			st.fr = 3 + ((int)(u * 10)) % 4;
			if (entry[i].side == 0) st.hop = 760 * (1 - u * u);
			else {
				st.x = lerpf(entry[i].side < 0 ? -170 : 1250, hx, u);
				st.hop = 260 * sinf(PI_F * u);
				st.flip = entry[i].side < 0;
			}
			return st;
		}
		float k = expf(-(B - land) * 7);
		idle(&st, B);
		st.sy = fminf(st.sy, 1 - 0.28f * k); st.sx = fmaxf(st.sx, 1 + 0.2f * k);
		if (lead && B >= 1.2f && B < 3.6f) {          /* the crow */
			float c = sinf(PI_F * fminf(1, (B - 1.2f) / 2.4f));
			st.sy = 1 + 0.16f * c; st.sx = 1 - 0.08f * c; st.rot = -8 * c; st.fr = 1;
		}
		peck(&st, B);
		if (B >= 11.5f && B < 12 && (i == 8 || i == 9 || i == 6)) { st.fr = 5; st.hop = 24 * sinf(PI_F * (B - 11.5f) / 0.5f); }
		if (B >= 13.5f) {                               /* the run up: down, coiled */
			float c = ease((B - 13.5f) / 2.5f);
			st.sy = 1 - 0.2f * c; st.sx = 1 + 0.12f * c; st.x += 3 * sinf(B * 40) * c;
		}
		return st;
	}
	if (B < 48) {
		if (B < 32) {
			float l = expf(-ph * 7);
			st.hop = (cute ? 34 : 28) * sinf(PI_F * ph);
			st.fr = 3 + (int)(ph * 4) % 4;
			st.sx = 1 + 0.12f * l; st.sy = 1 - 0.14f * l;
			if (((int)floorf(B)) % 4 == 3) st.flip = !st.flip;
			if (B < 17) st.hop = 70 * sinf(PI_F * ph);
			if (B >= 31) st.rot = 360 * ease(ph) * (st.flip ? 1 : -1);
		} else if (B < 46) {
			float p = fracf((B - 32) * 0.5f - hx / 1080);
			st.hop = (cute ? 40 : 30) * fmaxf(0, sinf(2 * PI_F * p));
			st.x = hx + 30 * sinf(2 * PI_F * (B - 32) / 4);
			st.rot = -12 * cosf(2 * PI_F * (B - 32) / 2);
			st.fr = st.hop > 4 ? 4 : 1 + ((int)floorf(B)) % 2;
			st.flip = cosf(2 * PI_F * (B - 32) / 4) < 0;
		} else {
			st.flip = hx < 540;
			idle(&st, B); peck(&st, B);
			if (B >= 47.5f) { st.fr = 5; st.hop = 26 * sinf(PI_F * (B - 47.5f) / 0.5f); }
		}
		return st;
	}
	if (B < 72) {
		const Spot *s = spot_at(B);
		float lb = B - s->beat, solo_end = s->beat >= 64 ? 3 : 2, cx = 0;
		for (int k = 0; k < s->n; k++) cx += crew[s->who[k]].hx / s->n;
		if (in_spot(s, i) && lb < solo_end) {
			int bb = (int)lb;
			st.hop = (lead ? 70 : 54) * sinf(PI_F * ph);
			static const int seqf[4] = { 3, 6, 5, 4 };
			st.fr = seqf[(int)fminf(3, ph * 4)];
			st.flip = st.flip ^ (((int)(ph * 4)) % 2 != 0);
			st.sy = 1 + 0.12f * sinf(PI_F * ph); st.sx = 1 - 0.08f * sinf(PI_F * ph);
			st.rot = (bb % 2 == 0 ? 1 : -1) * 18 * sinf(2 * PI_F * ph);
		} else {
			st.flip = in_spot(s, i) ? home_flip(i) : hx < cx;
			idle(&st, B);
			if (lb >= 2) peck(&st, B);
		}
		if ((B >= 51.5f && B < 52) || (B >= 55 && B < 55.5f) || (B >= 59.5f && B < 60)) {
			st.fr = 5; st.hop = fmaxf(st.hop, 18 * sinf(PI_F * fracf(B * 2)));
		}
		float d = since(B, stabs, 4);
		if (d < 0.5f) {                                   /* the brass stabs: a pose */
			float k = expf(-d * 8);
			st.flip = ((((int)floorf(B * 2)) % 2) == 0) ^ home_flip(i);
			st.sy = 1 + 0.15f * k; st.sx = 1 - 0.1f * k; st.hop = 14 * k;
		}
		return st;
	}
	if (B < 80) {
		st.flip = hx < 540;
		if (B < 76) {
			idle(&st, B); peck(&st, B);
			st.x += 1.5f * sinf(B * 50) * (B - 72) / 4;
		} else {
			idle(&st, B);
			float c = ease((B - 76) / 3.5f);
			if (lead && B < 78.5f) {
				float k = B > 76.2f ? sinf(PI_F * fminf(1, (B - 76.2f) / 2.2f)) : 0;
				st.sy = 1 + 0.18f * k; st.sx = 1 - 0.08f * k; st.rot = -8 * k; st.fr = 1;
				st.hop = B < 76.5f ? 20 * sinf(PI_F * fminf(1, (B - 76) / 0.5f)) : 0;
			} else {
				st.sy = 1 - 0.2f * c; st.sx = 1 + 0.12f * c; st.x += 4 * sinf(B * 45) * c;
			}
		}
		return st;
	}
	if (B < 96) {
		int bb = (int)(B - 80);
		float l = expf(-ph * 7);
		if (B < 81) { st.hop = 80 * sinf(PI_F * ph); st.fr = ph < .5f ? 3 : 6; }
		else if (bb < 15) {
			st.flip = (bb + (i % 2)) % 2 == 0;
			if (bb % 2 == 0) {
				st.fr = 0; st.sy = 1 - 0.1f * l; st.sx = 1 + 0.1f * l;
				st.rot = 8 * sinf(PI_F * ph) * (st.flip ? 1 : -1);
			} else {
				st.hop = 22 * sinf(PI_F * ph); st.fr = 3 + (int)fminf(3, ph * 4);
			}
		} else {
			st.hop = 95 * sinf(PI_F * ph) * (lead ? 1.15f : 1);
			st.fr = ph < .5f ? 3 : 6;
			st.sy = 1 + 0.15f * sinf(PI_F * ph); st.sx = 1 - 0.1f * sinf(PI_F * ph);
			st.rot = lead ? 360 * ease(ph) : 0;
		}
		return st;
	}
	if (B < 100) {                                        /* the wave, unaware */
		float p = fracf((B - 96) * 0.5f - hx / 1080);
		st.hop = 30 * fmaxf(0, sinf(2 * PI_F * p));
		st.x = hx + 30 * sinf(2 * PI_F * (B - 96) / 4);
		st.fr = st.hop > 4 ? 4 : 1 + ((int)floorf(B)) % 2;
		st.flip = cosf(2 * PI_F * (B - 96) / 4) < 0;
		return st;
	}
	int k = 0;
	for (int q = 0; q < NCREW; q++) if (exit_order[q] == i) k = q;
	float t0 = 100.6f + k * 0.32f;
	if (lead && B >= 109.6f) {                            /* back, for the last word */
		float u = fminf(1, (B - 109.6f) / 2.4f);
		st.y = BY + 1; st.shadow = false; st.flip = false;
		if (B < END_B) {
			st.x = lerpf(1250, BX - 10, ease(u));
			st.hop = lerpf(0, butcher_h - 18, u) + 330 * sinf(PI_F * u);
			st.fr = 3 + ((int)(B * 8)) % 4;
			return st;
		}
		st.x = BX - 10; st.hop = butcher_h - 18;
		float kk = expf(-(B - END_B) * 7);
		idle(&st, B);
		st.sy = 1 - 0.25f * kk; st.sx = 1 + 0.2f * kk;
		if (B >= 112.7f && B < 116.5f) {                  /* the crow, on top of him */
			float c = sinf(PI_F * fminf(1, (B - 112.7f) / 3.6f));
			st.sy = 1 + 0.2f * c; st.sx = 1 - 0.08f * c; st.rot = -10 * c; st.fr = 1;
		}
		return st;
	}
	if (B < t0) {
		st.flip = false;
		st.hop = B < 100.6f ? 50 * sinf(PI_F * fminf(1, (B - 100) / 0.6f)) : 3 * fabsf(sinf(B * 30));
		st.fr = 5 + ((int)(B * 8)) % 2;
		st.bang = B < 101.6f;
		return st;
	}
	float dt = B - t0;
	st.x = hx + 120 * dt + 45 * dt * dt;
	st.hop = 18 * fabsf(sinf(PI_F * dt * 2));
	st.fr = 3 + ((int)(dt * 8)) % 4; st.flip = true;
	st.bang = B < 101.6f;
	if (st.x > 1300) st.vis = false;
	return st;
}

typedef struct { float x, y, hop, sy; bool flip, vis; } Bt;
static Bt butcher(float B)
{
	Bt b = { BX, BY, 0, 1, false, B >= 96 };
	if (B < 96) return b;
	if (B < 104) {
		float u = (B - 96) / 8;
		b.x = lerpf(-260, BX, ease(u) * 0.3f + u * 0.7f);
		b.hop = 7 * fabsf(sinf(PI_F * (B - 96) * 2));
	} else if (B < 108) b.sy = 1 - 0.02f * sinf(B * PI_F);
	else if (B < END_B) b.flip = ((int)floorf(B)) % 2 == 0;   /* looking about */
	else b.sy = 1 - 0.12f * expf(-(B - END_B) * 6);
	return b;
}

/* ---- the camera, in beats: where it looks and how close -------------------------------------- */
typedef struct { float b, x, y, z; } Key;
static Key keys[40];
static int nkeys;
static int key_cmp(const void *a, const void *b) { float d = ((const Key *)a)->b - ((const Key *)b)->b; return d < 0 ? -1 : d > 0; }
static void init_camera(void)
{
	if (nkeys) return;
	Key k0[] = { { 0, 540, 600, 1.4f }, { 4, 540, 405, 1 }, { 48, 540, 405, 1 } };
	for (int i = 0; i < 3; i++) keys[nkeys++] = k0[i];
	for (int s = 0; s < 6; s++) {
		float mx = 0, my = 0;
		for (int k = 0; k < spots[s].n; k++) { mx += crew[spots[s].who[k]].hx / spots[s].n; my += crew[spots[s].who[k]].hy / spots[s].n; }
		float z = spots[s].n == 1 ? (spots[s].who[0] == KITTY ? 2.0f : 1.75f) : 1.7f;
		keys[nkeys++] = (Key){ spots[s].beat + 0.4f, mx, my - 140 * (1.7f / z), z };
		keys[nkeys++] = (Key){ spots[s].beat + 3.9f, mx, my - 140 * (1.7f / z), z };
	}
	Key k1[] = { { 72.5f, 540, 520, 1.25f }, { 76, 540, 640, 1.5f }, { 79.4f, 540, 640, 1.5f }, { 80, 540, 405, 1 },
		{ 106, 540, 405, 1 }, { 108, 560, 540, 1.3f }, { 111.5f, 560, 540, 1.3f }, { 112.2f, 560, 470, 1.3f }, { 118.5f, 560, 460, 1.36f } };
	for (int i = 0; i < 9; i++) keys[nkeys++] = k1[i];
	qsort(keys, (size_t)nkeys, sizeof(Key), key_cmp);
}
static void camera(float B, float *cx, float *cy, float *z)
{
	*cx = keys[nkeys - 1].x; *cy = keys[nkeys - 1].y; *z = keys[nkeys - 1].z;
	if (B <= keys[0].b) { *cx = keys[0].x; *cy = keys[0].y; *z = keys[0].z; }
	for (int i = 0; i + 1 < nkeys; i++)
		if (keys[i].b <= B && B <= keys[i + 1].b) {
			float t = ease((B - keys[i].b) / fmaxf(1e-6f, keys[i + 1].b - keys[i].b));
			*cx = lerpf(keys[i].x, keys[i + 1].x, t); *cy = lerpf(keys[i].y, keys[i + 1].y, t); *z = lerpf(keys[i].z, keys[i + 1].z, t);
			break;
		}
	static const float shakes[] = { 16, 80, END_B };
	float d = since(B, shakes, 3);
	if (d < 0.6f) { *cx += 7 * sinf(B * 70) * (0.6f - d) / 0.6f; *cy += 4 * cosf(B * 55) * (0.6f - d) / 0.6f; }
}

/* ---- drawing ------------------------------------------------------------------------------------- */
typedef struct { float x0, y0, k; } View;   /* scene to canvas: (p - (x0, y0)) * k */

/* a picture scaled, turned (degrees, anticlockwise) and maybe mirrored, centred on (cx, cy) */
void ui_blit_xform(UiCanvas *dst, const UiCanvas *src, float cx, float cy, float scx, float scy, float rot, bool flip, int alpha)
{
	if (!src->px || scx <= 0 || scy <= 0) return;
	float th = rot * PI_F / 180, cs = cosf(th), sn = sinf(th);
	float hw = src->w * scx / 2, hh = src->h * scy / 2;
	float ex = fabsf(hw * cs) + fabsf(hh * sn), ey = fabsf(hw * sn) + fabsf(hh * cs);
	int x0 = (int)floorf(cx - ex), x1 = (int)ceilf(cx + ex), y0 = (int)floorf(cy - ey), y1 = (int)ceilf(cy + ey);
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > dst->w) x1 = dst->w;
	if (y1 > dst->h) y1 = dst->h;
	for (int y = y0; y < y1; y++)
		for (int x = x0; x < x1; x++) {
			float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
			float u = dx * cs - dy * sn, v = dx * sn + dy * cs;
			int sx = (int)floorf(u / scx + src->w / 2.0f), sy = (int)floorf(v / scy + src->h / 2.0f);
			if (sx < 0 || sy < 0 || sx >= src->w || sy >= src->h) continue;
			if (flip) sx = src->w - 1 - sx;
			uint32_t p = src->px[sy * src->w + sx];
			if (!(p >> 24)) continue;
			if (alpha < 255) p = (p & 0xffffff) | ((uint32_t)(((p >> 24) * alpha) / 255) << 24);
			ui_blend(dst, x, y, p);
		}
}

static void ellipse(UiCanvas *c, float cx, float cy, float rx, float ry, uint32_t argb, float soft)
{
	int x0 = (int)(cx - rx * (1 + soft)) - 1, x1 = (int)(cx + rx * (1 + soft)) + 2, y0 = (int)(cy - ry * (1 + soft)) - 1, y1 = (int)(cy + ry * (1 + soft)) + 2;
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > c->w) x1 = c->w;
	if (y1 > c->h) y1 = c->h;
	float a0 = (float)(argb >> 24);
	for (int y = y0; y < y1; y++)
		for (int x = x0; x < x1; x++) {
			float ex = (x + 0.5f - cx) / rx, ey = (y + 0.5f - cy) / ry, e = sqrtf(ex * ex + ey * ey);
			float a = soft > 0 ? 1 - ease((e - (1 - soft)) / (2 * soft)) : (e < 1 ? 1.0f : 0.0f);
			if (a <= 0) continue;
			ui_blend(c, x, y, (argb & 0xffffff) | ((uint32_t)(a0 * a) << 24));
		}
}

static void bitmap(UiCanvas *c, const char **pat, int rows, float x, float y, float px, uint32_t col, int alpha)
{
	for (int j = 0; j < rows; j++)
		for (int i = 0; pat[j][i]; i++) {
			if (pat[j][i] == '.') continue;
			uint32_t v = pat[j][i] == 'W' ? 0xffffffffu : col;
			v = (v & 0xffffff) | ((uint32_t)(((v >> 24) * alpha) / 255) << 24);
			ui_fill_rect(c, (int)(x + i * px), (int)(y + j * px), (int)ceilf(px), (int)ceilf(px), v);
		}
}

static void tag(UiCanvas *c, float cx, float bottom, const char *name, uint32_t border, int icon)
{
	const float fs = 22;
	int tw = ui_text_width(FONT_TEXT_BOLD, fs, name), iw = icon ? 22 : 0;
	int w = tw + iw + 22, h = 30;
	int x = (int)(cx - w / 2.0f), y = (int)(bottom - h - 7);
	ui_round_rect(c, x, y, w, h, 8, UI_RGBA(20, 16, 30, 220), UI_RGBA(20, 16, 30, 220), border, 2);
	for (int k = 0; k < 7; k++) ui_fill_rect(c, (int)cx - 6 + k, y + h + k - 1, 13 - 2 * k, 1, border);
	if (icon == 1) bitmap(c, CROWN + 1, 6, (float)x + 9, (float)y + 8, 1.4f, UI_RGBA(255, 215, 60, 255), 255);
	if (icon == 2) bitmap(c, HEART, 6, (float)x + 10, (float)y + 9, 2, UI_RGBA(255, 120, 180, 255), 255);
	ui_text_ex(c, FONT_TEXT_BOLD, fs, x + 11 + iw, y + 1, name, UI_RGBA(255, 255, 255, 255), UI_RGBA(235, 235, 245, 255), UI_RGBA(0, 0, 0, 160), 1, 0);
}

/* ---- the scene at a moment (seconds into the dance's music) --------------------------------- */
static uint32_t rng_state;
static float rnd(void) { rng_state = rng_state * 1664525u + 1013904223u; return (rng_state >> 8) / 16777216.0f; }
typedef struct { float b, dx; int who, col; } NoteEv;
static NoteEv notes[120];
static int nnotes;
static void init_notes(void)
{
	if (nnotes) return;
	rng_state = 11;
	for (int k = 0; k < 70; k++) { notes[nnotes].b = 16 + rnd() * 83; notes[nnotes].who = (int)(rnd() * NCREW) % NCREW; notes[nnotes].dx = rnd() * 2 - 1; notes[nnotes].col = (int)(rnd() * 4) % 4; nnotes++; }
	static const float crows[3][2] = { { 1.2f, 3.6f }, { 76.2f, 78.4f }, { 112.7f, 116.3f } };
	for (int c = 0; c < 3; c++)
		for (float b = crows[c][0]; b < crows[c][1] && nnotes < 120; b += 0.3f) { notes[nnotes] = (NoteEv){ b, rnd() * 2 - 1, LEADER, (int)(rnd() * 4) % 4 }; nnotes++; }
}

/* the crew's name over a dark band */
static void card(UiCanvas *c, const char *title, int y, float a)
{
	if (a <= 0) return;
	int al = (int)(255 * fminf(1, a));
	ui_fill_rect(c, 0, y - 30, UI_W, 170, UI_RGBA(8, 6, 18, (int)(170 * fminf(1, a))));
	float fs = 100;
	int tw = ui_text_width(FONT_ARCADE, fs, title);
	if (tw > UI_W - 80) { fs = fs * (UI_W - 80) / tw; tw = ui_text_width(FONT_ARCADE, fs, title); }
	ui_text_ex(c, FONT_ARCADE, fs, UI_W / 2 - tw / 2, y - 10, title, UI_RGBA(255, 222, 110, al), UI_RGBA(255, 180, 60, al), UI_RGBA(60, 20, 8, al), 6, 0);
}
#define CREW_TITLE "THE NEGAVERSE CREW"

static void scene(UiCanvas *c, const UiArt *art, double td)
{
	init_clucks(); init_camera(); init_notes();
	if (frames_from != art) make_frames(art);
	const UiCanvas *bimg = &art->butcher[0];
	if (bimg->px) butcher_h = bimg->h * 3.375f;
	float B = (float)((td - T0_S) / BEAT_S);
	float cx, cy, z;
	camera(B, &cx, &cy, &z);
	float cw = SW / z, ch = SH / z;
	View v = { fminf(fmaxf(cx - cw / 2, 0), SW - cw), fminf(fmaxf(cy - ch / 2, 0), SH - ch), z * UI_W / SW };
#define VX(px) (((px) - v.x0) * v.k)
#define VY(py) (((py) - v.y0) * v.k)
	ui_blit_scaled(c, &art->bg[0], -v.x0 * v.k, -v.y0 * v.k, 3.375f * v.k, 255, false);
	/* the bridge: spotlights */
	const Spot *sp = B >= 48 && B < 72 ? spot_at(B) : NULL;
	if (sp) {
		float a = fminf(1, fminf((B - 48) / 0.5f, (72 - B) / 0.5f));
		float hx[2], hy[2], rx[2], ry[2];
		for (int k = 0; k < sp->n; k++) {
			const Crew *cr = &crew[sp->who[k]];
			hx[k] = VX(cr->hx); hy[k] = VY(cr->hy - 49 * cr->scale); rx[k] = 70 * cr->scale * v.k; ry[k] = 71 * cr->scale * v.k;
		}
		for (int y = 0; y < c->h; y += 2)
			for (int x = 0; x < c->w; x += 2) {
				float f = 1;
				for (int k = 0; k < sp->n; k++) {
					float ex = (x - hx[k]) / rx[k], ey = (y - hy[k]) / ry[k];
					f = fminf(f, ease((sqrtf(ex * ex + ey * ey) - 0.75f) / 0.6f));
				}
				if (f <= 0) continue;
				uint32_t d = UI_RGBA(6, 4, 20, (int)(130 * a * f));
				ui_blend(c, x, y, d); ui_blend(c, x + 1, y, d); ui_blend(c, x, y + 1, d); ui_blend(c, x + 1, y + 1, d);
			}
	}
	/* the disco */
	if (B >= 80 && B < 96) {
		float a = fminf(1, fminf((B - 80) / 0.6f, (96 - B) / 0.6f));
		ui_dim(c, (int)(95 * a));
		static const uint32_t cols[4] = { 0xff3ca0u, 0x3cc8ffu, 0xffe63cu, 0x78ff78u };
		for (int k = 0; k < 4; k++) {
			float ang = (int)(B - 80) * 1.9f + k * PI_F / 2;
			ellipse(c, VX(540 + 380 * cosf(ang)), VY(640 + 110 * sinf(ang * 1.3f)), 160 * v.k, 70 * v.k, cols[k] | ((uint32_t)(85 * a) << 24), 0.45f);
		}
	}
	St st[NCREW];
	for (int i = 0; i < NCREW; i++) st[i] = state(i, B);
	Bt bt = butcher(B);
	/* who is in front: by where they stand (the Butcher before a chicken in the same place) */
	int order[NCREW + 1], n = 0;
	for (int i = 0; i < NCREW; i++) if (st[i].vis) order[n++] = i;
	if (bt.vis && bimg->px) order[n++] = -1;
	for (int a = 1; a < n; a++)
		for (int b = a; b > 0; b--) {
			float ya = order[b - 1] < 0 ? bt.y - 0.01f : st[order[b - 1]].y, yb = order[b] < 0 ? bt.y - 0.01f : st[order[b]].y;
			if (ya > yb) { int t = order[b]; order[b] = order[b - 1]; order[b - 1] = t; }
		}
	for (int q = 0; q < n; q++) {
		int i = order[q];
		if (i < 0) { ellipse(c, VX(bt.x), VY(bt.y), 150 * v.k, 16 * v.k, UI_RGBA(0, 0, 0, 90), 0.3f); continue; }
		if (!st[i].shadow) continue;
		float k = crew[i].scale, w = 30 * k * (1 - fminf(.5f, st[i].hop / 200));
		ellipse(c, VX(st[i].x), VY(st[i].y), w * v.k, 3.5f * k * v.k, UI_RGBA(0, 0, 0, (int)(90 * (1 - fminf(.6f, st[i].hop / 160)))), 0.3f);
	}
	float headx[NCREW], heady[NCREW], bhx = 0, bhy = 0;
	bool has_head[NCREW] = { false };
	for (int q = 0; q < n; q++) {
		int i = order[q];
		if (i < 0) {
			float sc = 3.375f * v.k, h = bimg->h * 3.375f * bt.sy;
			ui_blit_xform(c, bimg, VX(bt.x), VY(bt.y - bt.hop - h / 2), sc * (2 - bt.sy), sc * bt.sy, 0, bt.flip, 255);
			bhx = bt.x; bhy = bt.y - bt.hop - h;
			continue;
		}
		const UiCanvas *im = &frames[i][st[i].fr < 0 ? 0 : st[i].fr % ART_POSES];
		float s = crew[i].scale, vh = im->h * s * st[i].sy;
		ui_blit_xform(c, im, VX(st[i].x), VY(st[i].y - st[i].hop - vh / 2), s * st[i].sx * v.k, s * st[i].sy * v.k, st[i].rot, st[i].flip, 255);
		headx[i] = st[i].x; heady[i] = st[i].y - st[i].hop - vh + (crew[i].extra ? 4 : 7) * s * st[i].sy;
		has_head[i] = true;
	}
	/* Kitty's hearts (a shower of them in her solo), and the notes */
	if (has_head[KITTY] && B >= 16 && B < 100) {
		float step = B >= 64 && B < 67 ? 0.25f : 1.5f, b0 = 16 + floorf((B - 16) / step) * step;
		for (int kk = 0; kk < 6; kk++) {
			float fb = b0 - kk * step, age = (B - fb) / 2;
			if (age >= 0 && age < 1)
				bitmap(c, HEART, 6, VX(headx[KITTY] + 22 * sinf(fb * 7 + age * 4) - 14), VY(heady[KITTY] - 10 - age * 110), 4 * v.k, UI_RGBA(255, 80, 150, 255), (int)(255 * (1 - age)));
		}
	}
	for (int k = 0; k < nnotes; k++) {
		float age = (B - notes[k].b) / 1.6f;
		int i = notes[k].who;
		if (age < 0 || age >= 1 || !has_head[i]) continue;
		bitmap(c, NOTE, 7, VX(headx[i] + notes[k].dx * 30 + notes[k].dx * age * 70), VY(heady[i] - 20 - age * 110), 4 * v.k, note_col[notes[k].col], (int)(255 * fminf(1, (1 - age) * 3)));
	}
	/* the name tags */
	for (int q = 0; q < n; q++) {
		int i = order[q];
		if (i < 0) {
			if (B < 112.5f) tag(c, VX(bhx), VY(bhy) - 4, "The Butcher", UI_RGBA(230, 60, 50, 255), 0);
			continue;
		}
		if (!has_head[i]) continue;
		float tx = VX(headx[i]), ty = VY(heady[i]) - 6;
		tag(c, tx, ty, crew[i].name, UI_RGBA(crew[i].r, crew[i].g, crew[i].b, 255), i == LEADER ? 1 : i == KITTY ? 2 : 0);
		if (st[i].bang) {
			int tw = ui_text_width(FONT_TEXT_BOLD, 22, crew[i].name) + 44;
			ui_text_ex(c, FONT_ARCADE, 52, (int)(tx + tw / 2 + 4), (int)(ty - 70), "!", UI_RGBA(255, 80, 60, 255), UI_RGBA(230, 40, 30, 255), UI_RGBA(30, 10, 10, 255), 4, 0);
		}
	}
#undef VX
#undef VY
	/* the opening's title and the end card */
	if (B >= 1 && B < 14) card(c, CREW_TITLE, 60, fminf(1, fminf(B - 1, 14 - B)));
	if (B >= 115.2f) card(c, CREW_TITLE, UI_H - 260, fminf(1, (B - 115.2f) / 0.6f));
}

/* ---- going in and out ---------------------------------------------------------------------------- */
enum { D_OFF, D_IN, D_ON, D_OUT };
static int phase = D_OFF;
static double phase_t, clock0;
#define IN_S 0.85
#define OUT_S 0.6

bool dance_available(void)
{
	const UiArt *art = ui_get_art();
	return art && art->bg[0].px && art->pose[0].px && art->pose[ART_POSES - 1].px && art->butcher[0].px;
}

void dance_start(double now)
{
	if (phase == D_IN || phase == D_ON || !dance_available()) return;
	phase = D_IN;
	phase_t = now;
	clock0 = now;
	music_dance(true);
}

void dance_stop(double now)
{
	if (phase != D_IN && phase != D_ON) return;
	phase = D_OUT;
	phase_t = now;
	music_dance(false);
}

bool dance_active(void) { return phase == D_IN || phase == D_ON; }
bool dance_showing(void) { return phase != D_OFF; }

/* the frame: the scene, and the menus (drawn by the caller into `menu`) flying
 * out of the way or back; latency: how far behind the music what is heard is */
void dance_draw(UiCanvas *c, double now, double latency, void (*draw_menu)(void *ctx, UiCanvas *c, double t), void *ctx)
{
	if (phase == D_IN && now - phase_t >= IN_S) phase = D_ON;
	if (phase == D_OUT && now - phase_t >= OUT_S) phase = D_OFF;
	const UiArt *art = ui_get_art();
	if (phase == D_OFF || !art || !dance_available()) { phase = D_OFF; draw_menu(ctx, c, now); return; }
	/* the dance's own time: the music's, as heard; without the music, the clock's */
	double td = music_dance_time();
	if (td >= 0) td -= latency;
	else td = fmod(now - clock0, LOOP_S + 2.75);
	scene(c, art, td);
	/* between times round: down to black and up again */
	double len = music_dance_length() > 0 ? music_dance_length() : LOOP_S + 2.75;
	if (td > len - 0.5) ui_dim(c, (int)(255 * fmin(1, (td - (len - 0.5)) / 0.45)));
	else if (td < 0.35 && now - clock0 > 2) ui_dim(c, (int)(255 * fmax(0, 1 - td / 0.35)));
	/* the menus: away, or back */
	float menu_k = 0;
	if (phase == D_IN) {
		float u = (float)((now - phase_t) / IN_S);
		ui_dim(c, (int)(255 * fmaxf(0, 1 - u * 1.6f)));   /* the scene up from black */
		menu_k = 1 - ease(u);
	} else if (phase == D_OUT) {
		float u = (float)((now - phase_t) / OUT_S);
		menu_k = ease(u);
	}
	if (phase != D_OUT) ui_prompts_right(c, "B:Esc:Exit", phase == D_IN ? (int)(255 * ease((float)((now - phase_t) / IN_S))) : 255);
	if (menu_k > 0.001f) {
		static uint32_t px[UI_W * UI_H];
		UiCanvas menu = { px, UI_W, UI_H };
		draw_menu(ctx, &menu, now);
		float s = 1 + 0.55f * (1 - menu_k);   /* coming toward you as it goes */
		ui_blit_scaled(c, &menu, UI_W / 2 - UI_W * s / 2, UI_H / 2 - UI_H * s / 2, s, (int)(255 * menu_k), true);
	}
}
