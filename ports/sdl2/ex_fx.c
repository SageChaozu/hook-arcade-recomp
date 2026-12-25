/*
 * ex_fx.c - what the EX Special Attack puts on the picture.
 *
 * All of it is drawn over the finished picture; the game itself knows nothing of it (the move's blows are Plus's, in
 * plus.c). Its means are the arcade's own: the scenery's colours go down as the game fades them, with the fighters and
 * the score left bright; the ROM set's own explosion and pillar of smoke, in colour sets of the ROM's, go off one after
 * another outward from the player to both edges of the picture; rings a dot wide run out along the floor; the picture
 * shakes. Before the blast thin lines run in to the player. And whatever the character's special attack brings on (the
 * beavers, the penguins, Rufio's cart) is drawn again to the player's other side and further out, the cart trailing fire.
 */
#include "app.h"
#include "ex_fx.h"
#include "plus.h"
#include "native/nv_video.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* drawn as a shadow of a fighter: in the shades of these, the older the fewer dots, and behind the fighters */
static const uint32_t *ghost;
static int ghost_age;
static uint8_t body[(M92_SCREEN_W + 256) * M92_SCREEN_H];   /* where the fighter is that it is a shadow of */
static bool body_only;                                       /* (being taken down, not drawn) */

static int r16s(const uint8_t *p) { return (int16_t)(p[0] | (p[1] << 8)); }

/* one dot of the picture (at its scale); not over the players' panels nor the time bar */
static void dot(const M92 *m, const Canvas *cv, int x, int y, uint32_t c)
{
	if (x < -cv->x0 || x >= cv->w - cv->x0 || y < 0 || y >= M92_SCREEN_H) return;
	if ((y < NV_HUD_ROWS || y >= M92_SCREEN_H - NV_HUD_BOTTOM) && m->nv && m->nv->planes.valid && m->nv->pw == cv->w && m->nv->planes.key[0][y * cv->w + x + cv->x0]) return;
	const int at = y * cv->w + x + cv->x0;
	if (body_only) { body[at] = 1; return; }
	if (ghost) {
		if (body[at] || (m->nv && m->nv->planes.valid && m->nv->pw == cv->w && m->renderer != M92_RENDER_BOARD && m->nv->planes.key[3][at])) return;
		if (ghost_age > 1 ? ((x + y) & 1) : ghost_age == 1 ? ((x & 1) && (y & 1)) : 0) return;
	}
	for (int yy = 0; yy < cv->scale; yy++)
		for (int xx = 0; xx < cv->scale; xx++) cv->px[(y * cv->scale + yy) * cv->w * cv->scale + (x + cv->x0) * cv->scale + xx] = c;
}

/* a sprite definition of the game's (read as the board's own drawing reads one: see plus_art.c): its feet at the object's
 * place (x across, y deep, z up), mirrored if `left`, in sixteen colours; fire: each dot by how bright it is */
static void draw_def(M92 *m, const Canvas *cv, unsigned defp, int x, int y, int z, bool left, const uint16_t pal[16], bool fire)
{
	const uint8_t *rom = m->rom;
	const uint32_t seg = (defp & 1) ? 0x70400u : 0x60400u;
	const int n = rom[seg + defp];
	uint32_t e = seg + (defp & ~1u) + 2;
	const int sx = x - 96, sy = 376 - (y + z);   /* (where the board puts the object's feet) */
	if (n > 40) return;
	for (int i = 0; i < n; i++, e += 8) {
		const int yoff = r16s(&rom[e]), xoff = r16s(&rom[e + 2]);
		const unsigned code = rom[e + 4] | (rom[e + 5] << 8), attr = rom[e + 6] | (rom[e + 7] << 8);
		const int rows = 1 << ((attr >> 1) & 3), cols = 1 << ((attr >> 3) & 3), fx = (attr >> 8) & 1, fy = (attr >> 9) & 1;
		for (int col = 0; col < cols; col++)
			for (int r = 0; r < rows; r++) {
				const uint8_t *t = m92_sprite_tile(m, (code + 8u * (unsigned)col + (unsigned)(fy ? r : rows - 1 - r)) & 0x7fff);
				const int tx = xoff + 16 * (fx ? cols - 1 - col : col), base = yoff + 16 * r;
				for (int py = 0; py < 16; py++)
					for (int px = 0; px < 16; px++) {
						const uint8_t pen = t[(fy ? 15 - py : py) * 16 + (fx ? 15 - px : px)];
						if (!pen) continue;
						const unsigned v = pal[pen & 15];
						unsigned cr = (v & 31) << 3, cg = ((v >> 5) & 31) << 3, cb = ((v >> 10) & 31) << 3;
						cr |= cr >> 5; cg |= cg >> 5; cb |= cb >> 5;
						if (ghost) {
							const unsigned lum = (2 * cr + 5 * cg + cb) / 8;
							if (lum < 24) continue;   /* (the shadow on the floor, the outline) */
							const uint32_t g = ghost[lum > 150 ? 1 : lum > 80 ? 2 : 3];
							cr = g >> 16; cg = g >> 8 & 255; cb = g & 255;
						} else if (fire) {
							const unsigned lum = (2 * cr + 5 * cg + cb) / 8;
							if (lum < 24) continue;   /* (its shadow: not on fire) */
							if (lum > 190) { cr = 255; cg = 239; cb = 148; }
							else if (lum > 120) { cr = 255; cg = 181; cb = 33; }
							else if (lum > 60) { cr = 239; cg = 99; cb = 16; }
							else { cr = 148; cg = 33; cb = 8; }
						}
						dot(m, cv, left ? sx - 1 - (tx + px) : sx + tx + px, sy - 1 - (base + 15 - py), cr << 16 | cg << 8 | cb);
					}
			}
		if (cols > 1) { i += cols - 1; e += 8u * (unsigned)(cols - 1); }
	}
}

/* a colour set of the game's, in the program */
static void rom_colours(const M92 *m, uint32_t at, uint16_t pal[16])
{
	for (int i = 0; i < 16; i++) pal[i] = (uint16_t)(m->rom[at + 2 * i] | (m->rom[at + 2 * i + 1] << 8)) & 0x7fff;
}

/* the scenery (all that is not a fighter or the score) at so many 16ths of its brightness for red, green, blue */
static void scenery(const M92 *m, const Canvas *cv, int r, int g, int b)
{
	const bool planes = m->nv && m->nv->planes.valid && m->nv->pw == cv->w && m->renderer != M92_RENDER_BOARD;
	const int W = cv->w * cv->scale;
	for (int y = 0; y < M92_SCREEN_H; y++)
		for (int x = 0; x < cv->w; x++) {
			if (planes) {
				const int i = y * cv->w + x;
				if (m->nv->planes.key[3][i]) continue;
				if ((y < NV_HUD_ROWS || y >= M92_SCREEN_H - NV_HUD_BOTTOM) && m->nv->planes.key[0][i]) continue;
			} else if (y < NV_HUD_ROWS) continue;
			for (int yy = 0; yy < cv->scale; yy++) {
				uint32_t *d = &cv->px[(y * cv->scale + yy) * W + x * cv->scale];
				for (int xx = 0; xx < cv->scale; xx++) {
					const uint32_t c = d[xx];
					/* (to the board's five bits a colour, as a fade of the palette is) */
					int R = (int)((c >> 16) & 255) * r / 16, G = (int)((c >> 8) & 255) * g / 16, B = (int)(c & 255) * b / 16;
					R = (R > 255 ? 255 : R) & 0xf8; G = (G > 255 ? 255 : G) & 0xf8; B = (B > 255 ? 255 : B) & 0xf8;
					d[xx] = (uint32_t)((R | R >> 5) << 16 | (G | G >> 5) << 8 | B | B >> 5);
				}
			}
		}
}

/* white at the head, down through the set's gold to its dark */
static uint32_t shade(const uint32_t ramp[4], float t, int x, int y)
{
	if (t < 0) t = 0;
	if (t > 1) t = 1;
	const float s = t * 3.0f;
	int i = (int)s;
	if (i < 3 && s - (float)i > 0.5f && ((x + y) & 1)) i++;
	return ramp[i > 3 ? 3 : i];
}
static void line(const M92 *m, const Canvas *cv, float x0, float y0, float x1, float y1, const uint32_t ramp[4])
{
	const int n = (int)(fabsf(x1 - x0) > fabsf(y1 - y0) ? fabsf(x1 - x0) : fabsf(y1 - y0)) + 1;
	for (int k = 0; k <= n; k++) {
		const float u = (float)k / (float)n;
		const int x = (int)lroundf(x0 + (x1 - x0) * u), y = (int)lroundf(y0 + (y1 - y0) * u);
		if (u > 0.8f && ((x ^ y) & 1)) continue;
		dot(m, cv, x, y, shade(ramp, u, x, y));
	}
}
/* a ring along the floor about (cx, cy), going out: a dot wide, broken up as it goes */
static void ring(const M92 *m, const Canvas *cv, int cx, int cy, float rx, float age, const uint32_t ramp[4])
{
	const float ry = rx * 0.24f;
	const int n = (int)(rx * 6.3f) + 8;
	int lx = 9999, ly = 9999;
	for (int k = 0; k < n; k++) {
		const float a = (float)k * 6.2831853f / (float)n;
		const int x = cx + (int)lroundf(cosf(a) * rx), y = cy + (int)lroundf(sinf(a) * ry);
		if ((x == lx && y == ly) || (age > 0.6f && ((x + 3 * y) & 3) < (int)((age - 0.6f) * 8.0f))) continue;
		lx = x; ly = y;
		dot(m, cv, x, y, shade(ramp, age, x, y));
	}
}

/* ---- the blast: when it comes, and what goes off where --------------------------------------------------- */
#define BLAST_AT EX_BLAST_AT
#define BURSTS 14
static const uint16_t burst_def[12] = { 0x4454, 0x4476, 0x4498, 0x44ba, 0x44dc, 0x44fe, 0x4520, 0x4542, 0x4564, 0x4586, 0x45b8, 0x45ea };   /* the explosion */
static const uint16_t smoke_def[12] = { 0x0255, 0x0277, 0x0289, 0x029b, 0x02bd, 0x02df, 0x0301, 0x0323, 0x0345, 0x0367, 0x0389, 0x03ab };   /* the smoke going up, a ring at the end */
/* each character's: the explosions' colour set (in the program), and the shades of the lines and rings */
typedef struct { uint32_t burst; uint32_t ramp[4]; bool green; } Look;   /* green: the fire's own set with red and green changed about */
static const Look looks[5] = {
	{ 0x261c3, { 0xffffff, 0xffff9c, 0x9cde29, 0x297b10 }, true },   /* Peter: gold in green flames */
	{ 0x261c3, { 0xffffff, 0xffde42, 0xff7b00, 0x9c1800 } },   /* Rufio: fire */
	{ 0x26323, { 0xffffff, 0xbdefff, 0x5a9cf7, 0x18398c } },   /* Ace: ice blue */
	{ 0x26ba3, { 0xffffff, 0xffef63, 0xf79c18, 0x8c3900 } },   /* Pockets: his treasure's gold */
	{ 0x26b03, { 0xffffff, 0xffe7bd, 0xd69c63, 0x633110 } },   /* Thudbutt: the earth */
};

#define COLUMN 0x8cdfu          /* Peter's column of light, and the splash at its foot that the game shows in its place every third frame */
#define COLUMN_SPLASH 0x8d31u

/* what the move itself brings on, drawn again */
static void more_of_it(M92 *m, const Canvas *cv, int super, int who, bool begun)
{
	static uint8_t was[0x100];   /* the objects there were before the move began (what comes after is its own) */
	static int16_t first_x[0x100];   /* where each of its own was first seen: those that never move (the after-images some leave) are left alone */
	static uint8_t seen[0x100], moved[0x100];
	static int lead = -1;        /* the first of them to come (Rufio's cart itself, before the after-images it leaves) */
	if (!begun) {   /* (kept up to the frame before one begins: what the move brings on in its first frame is its own too) */
		lead = -1;
		for (int n = 0; n < 0x100; n++) {   /* (the things of that kind already there: the scenery) */
			const uint8_t *o = &m->ram[n * 0x100];
			was[n] = o[0] == 0xe2 && o[1] == 0x8f && o[2] == 0x40 && o[3] == 0x00 && o[0x5a] >= 0x40 && o[0x5a] < 0x50;
			seen[n] = moved[n] = 0;
		}
		return;
	}
	const uint8_t *pl = &m->ram[0x8500 + 0x100 * who];
	const int px = r16s(pl + 0x22), pch = pl[0x5a];
	for (int n = 3; n < 0x84; n++) {
		const uint8_t *o = &m->ram[n * 0x100];
		if (was[n] || o[0] != 0xe2 || o[1] != 0x8f || o[2] != 0x40 || o[3] != 0x00 || o[0x5a] < 0x40 || o[0x5a] >= 0x50) continue;
		const uint32_t rec = ((uint32_t)(o[0x32] | (o[0x33] << 8)) << 4) + (o[0x30] | (o[0x31] << 8));
		if (rec + 0x40 >= 0x100000 || m->rom[rec] >= 0xeb || !m->rom[rec + 0xc] || m->rom[rec + 0xc] > 4) continue;   /* (not at a picture just now) */
		const int x = r16s(o + 0x22), y = r16s(o + 0x26), z = r16s(o + 0x2a);
		const bool left = (o[0x16] & 2) != 0;
		const int dx = x - px, out = dx >= 0 ? 22 : -22;
		uint16_t pal[16];
		for (int i = 0; i < 16; i++) pal[i] = m->palette[(o[0x11] * 16 + i) & 0x1fff];
		if (!seen[n]) { seen[n] = 1; first_x[n] = (int16_t)x; if (lead < 0) lead = n; }
		if (abs(x - first_x[n]) > 3) moved[n] = 1;
		if (!moved[n] || (pch == 1 && n != lead)) continue;
		/* (a picture is one or more lists of sprite definitions: all of them) */
		uint32_t q = rec + 0xe;
		for (int list = 0; list < m->rom[rec + 0xc]; list++) {
			const int count = m->rom[q];
			for (int i = 0; i < count && i < 6; i++) {
				const unsigned def = m->rom[q + 1 + 2 * i] | (m->rom[q + 2 + 2 * i] << 8);
				if (def < 0x100 || def == COLUMN || def == COLUMN_SPLASH) continue;   /* (Peter's column: see below) */
				if (pch == 1) {
					/* Rufio's: fire behind the cart, the way it has come, and a second cart of fire the other way */
					for (int k = 3; k >= 1; k--)
						draw_def(m, cv, def, x + (left ? 11 * k : -11 * k), y, z + ((k * 5 + super) & 3), left, pal, true);
					draw_def(m, cv, def, px - dx, y - 10, z, !left, pal, true);
					continue;
				}
				draw_def(m, cv, def, px - dx, y - 10, z, !left, pal, false);
				draw_def(m, cv, def, x + dx * 6 / 10 + out, y + 12, z, left, pal, false);
				draw_def(m, cv, def, px - dx * 16 / 10 - out, y + 12, z, !left, pal, false);
			}
			q += 1 + 2u * (unsigned)count;
		}
	}
}

/* The Hyper Combo: the scenery goes dark as for the EX, and the player leaves shadows of what they did a moment ago, in the
 * colours of their EX. */
#define TRAIL 16
typedef struct { uint32_t frame; int n, x, y, z; bool left; uint8_t colours; uint16_t def[6]; } Past;
static void hyper(M92 *m, const Canvas *cv, bool dark)
{
	static Past past[GAME_PLAYERS][TRAIL];
	const uint32_t now = (uint32_t)m->frame_number;
	int longest = 0;
	for (int p = 0; p < GAME_PLAYERS; p++) {
		const int t = plus_hyper(m, p);
		if (t > longest) longest = t;
		if (!t) continue;
		Past *w = &past[p][now % TRAIL];
		const uint8_t *o = &m->ram[0x8500 + 0x100 * p];
		const uint32_t rec = ((uint32_t)(o[0x32] | (o[0x33] << 8)) << 4) + (o[0x30] | (o[0x31] << 8));
		w->frame = now; w->n = 0;
		w->x = r16s(o + 0x22); w->y = r16s(o + 0x26); w->z = r16s(o + 0x2a); w->left = (o[0x16] & 2) != 0; w->colours = o[0x11];
		if (rec + 0x40 < 0x100000 && m->rom[rec] < 0xeb && m->rom[rec + 0xc] == 1)
			for (int i = 0; i < m->rom[rec + 0xe] && i < 6; i++) w->def[w->n++] = (uint16_t)(m->rom[rec + 0xf + 2 * i] | (m->rom[rec + 0x10 + 2 * i] << 8));
	}
	if (!longest) return;
	if (dark) { const int d = longest < 4 ? 13 : longest < 8 ? 11 : 8; scenery(m, cv, d, d, d); }
	for (int p = 0; p < GAME_PLAYERS; p++) {
		if (!plus_hyper(m, p)) continue;
		const Look *lk = &looks[m->ram[0x855a + 0x100 * p] % 5];
		/* (the picture shows the frame before) */
		const Past *here = &past[p][(now - 1) % TRAIL];
		if (here->frame != now - 1) continue;
		uint16_t pal[16];
		for (int i = 0; i < 16; i++) pal[i] = m->palette[(here->colours * 16 + i) & 0x1fff];
		memset(body, 0, sizeof(body));
		if ((size_t)(cv->w * M92_SCREEN_H) > sizeof(body)) return;
		body_only = true;
		for (int i = 0; i < here->n; i++) draw_def(m, cv, here->def[i], here->x, here->y, here->z, here->left, pal, false);
		body_only = false;
		for (int k = 2; k >= 0; k--) {
			const Past *w = &past[p][(now - 5 - 4 * (uint32_t)k) % TRAIL];
			if (w->frame != now - 5 - 4 * (uint32_t)k) continue;
			ghost = lk->ramp; ghost_age = k;
			for (int i = 0; i < w->n; i++) draw_def(m, cv, w->def[i], w->x + (w->left ? 1 : -1) * 7 * (k + 1), w->y, w->z, w->left, pal, false);
			ghost = NULL;
		}
	}
}

void ex_fx_draw(const App *a, const Canvas *cv)
{
	M92 *m = a->m;
	const int super = plus_super(m);
	const int who = plus_super_player(m) < 0 ? 0 : plus_super_player(m);
	static int at_x, at_y, at_z;   /* where the blast went off */
	hyper(m, cv, !super);
	if (!super) { more_of_it(m, cv, 0, who, false); return; }
	const uint8_t *pl = &m->ram[0x8500 + 0x100 * who];
	const int t = PLUS_SUPER_FRAMES - super, since = t - BLAST_AT, ch = pl[0x5a] % 5;
	const Look *lk = &looks[ch];
	if (since <= 0) { at_x = r16s(pl + 0x22); at_y = r16s(pl + 0x26); at_z = r16s(&m->ram[0x74]); }
	const int fx = at_x - 96, fy = 376 - (at_y + at_z);   /* (his feet, on the picture) */

	/* the scenery: down in steps as it begins, lit by the blast (once, and not to white), warm while things burn, then back */
	int r = 16, g = 16, b = 16;
	if (since < 0) r = g = b = t < 3 ? 14 : ch == 0 ? 12 : t < 6 ? 9 : 6;   /* (Peter's column of light flickers as the arcade's does: not on the dark, which would make it flash) */
	else if (since < 4) { r = 22; g = 21; b = 18; }
	else if (since < 76) { r = 10; g = 7; b = 7; if (ch == 2) { r = 7; b = 11; } if (ch == 0) { r = 14; g = 12; b = 12; } }
	else if (t < PLUS_SUPER_FRAMES - 4) { const int up = (since - 76) / 5; r = 10 + up; g = 7 + up; b = 7 + up; if (r > 16) r = 16; if (g > 16) g = 16; if (b > 16) b = 16; }
	if (r != 16 || g != 16 || b != 16) scenery(m, cv, r, g, b);
	/* Peter's column of light: one more at either side of the game's own, flashing with it (it is away every third frame). The
	 * picture shows the objects as they were a frame ago: so where it was then. */
	{
		static struct { uint32_t frame; bool on; int x, y, z, colours; } was[2];
		const uint32_t now = (uint32_t)m->frame_number;
		if (was[1].frame != now) { was[0] = was[1]; was[1].frame = now; was[1].on = false; }
		for (int n = 3; n < 0x84 && ch == 0; n++) {
			const uint8_t *o = &m->ram[n * 0x100];
			if (o[0] != 0xe2 || o[1] != 0x8f || o[2] != 0x40 || o[0x5a] != 0x40) continue;
			const uint32_t rec = ((uint32_t)(o[0x32] | (o[0x33] << 8)) << 4) + (o[0x30] | (o[0x31] << 8));
			if (rec + 0x40 >= 0x100000 || m->rom[rec] >= 0xeb || m->rom[rec + 0xc] != 1) continue;
			if ((m->rom[rec + 0xf] | m->rom[rec + 0x10] << 8) != COLUMN) continue;
			was[1].on = true;
			was[1].x = r16s(o + 0x22); was[1].y = r16s(o + 0x26); was[1].z = r16s(o + 0x2a); was[1].colours = o[0x11];
		}
		if (was[0].on && was[0].frame + 1 == now) {
			uint16_t pal[16];
			for (int i = 0; i < 16; i++) pal[i] = m->palette[(was[0].colours * 16 + i) & 0x1fff];
			for (int side = -1; side <= 1; side += 2) draw_def(m, cv, COLUMN, was[0].x + 44 * side, was[0].y + 8, was[0].z, false, pal, false);
			draw_def(m, cv, COLUMN, was[0].x, was[0].y, was[0].z, false, pal, false);   /* (and the middle one over them) */
		}
	}

	/* before the blast: lines running in to the player */
	if (since < 0)
		for (int k = 0; k < 14; k++) {
			const float ang = (float)k * 0.4488f + (float)((k * 7) % 5) * 0.09f;
			const float far0 = 128.0f - (float)((t * 9 + k * 37) % 112), tail = far0 + 14.0f + (float)((k * 5) % 3) * 6.0f;
			line(m, cv, (float)fx + cosf(ang) * far0, (float)(fy - 34) + sinf(ang) * far0 * 0.62f, (float)fx + cosf(ang) * tail, (float)(fy - 34) + sinf(ang) * tail * 0.62f, lk->ramp);
		}
	/* and from it: rings along the floor */
	for (int k = 0; k < 4; k++) {
		const int age = since - 7 * k;
		if (age >= 0 && age < 40) ring(m, cv, fx, fy, 10.0f + 6.5f * (float)age, (float)age / 40.0f, lk->ramp);
	}
	more_of_it(m, cv, super, who, true);

	/* the explosions, outward to both edges, each a little later than the one before: those further back first */
	uint16_t burst[16], smoke[16];
	rom_colours(m, lk->burst, burst);
	if (lk->green) for (int i = 0; i < 16; i++) burst[i] = (uint16_t)((burst[i] & 0x7c00) | (burst[i] & 31) << 5 | (burst[i] >> 5 & 31));
	rom_colours(m, 0x26223, smoke);
	static const int8_t deep[BURSTS / 2] = { 6, -10, 12, -4, 8, -12, 2 };
	for (int row = 14; row >= -14; row -= 2)
		for (int k = 0; k < BURSTS; k++) {
			const int side = k & 1, n = k / 2;
			if (deep[(n + 3 * side) % (BURSTS / 2)] != row) continue;
			const int age = since - 2 - 6 * n - 2 * side;
			const int x = at_x + (side ? -1 : 1) * (46 + 34 * n), y = at_y + row;
			if (age < 0) continue;
			if (age >= 14 && age < 14 + 60 && (n & 1)) draw_def(m, cv, smoke_def[(age - 14) / 5], x, y, at_z - 34, side, smoke, false);   /* (its picture is drawn high: down to the floor) */
			if (age < 48) draw_def(m, cv, burst_def[age / 4], x, y, at_z, side, burst, false);
		}

	/* the picture shaken: hard as the blow falls, less as it goes on */
	if (since >= 0 && since < 56 && ch != 0) {   /* (not under Peter's column, which flickers by itself) */
		const int by = (since < 20 ? 2 : 1) * ((super & 4) ? 1 : -1);   /* (slow and small: a quick one flickers) */
		const size_t row = (size_t)(cv->w * cv->scale), off = row * (size_t)abs(by) * (size_t)cv->scale, n = row * (size_t)(M92_SCREEN_H * cv->scale) - off;
		if (by > 0) memmove(cv->px + off, cv->px, sizeof(uint32_t) * n);
		else memmove(cv->px, cv->px + off, sizeof(uint32_t) * n);
	}
}
