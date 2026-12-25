/*
 * plus_art.c - Plus's new moves: their pictures, their boxes and their scripts.
 *
 * None of it is stored here. When a Plus game with the new moves begins, each
 * of the five characters' own pictures are read from the player's ROM set
 * (through the sprite definitions the game draws them from) and new ones are
 * made of them: leaned, stretched, lifted off the floor, with
 * lines of movement drawn round them as the game draws its own (thin, from
 * white down through the character's greys). The new
 * pictures go into sprite tiles the game does not use, new sprite definitions
 * into free program ROM, the boxes that hit into the free end of the players'
 * script segment, and the scripts that show them into a copy of that segment
 * (there is no room for them in it: see plus_art.h). All of it is in the private
 * copies Plus plays from; the ROM set is not changed.
 *
 * The moves (see plus.c for how they follow one another): nine hits a character, in three routes of three (the
 * rush, the air, the ground), each made of the character's own pictures by a list of steps (`recipes`): which
 * picture, how high it is drawn, the lines round it, how long. A hit is at most four key pictures (drawn back,
 * the blow with its path, the blow held, the way back) and the blow is held eight frames or more before the next
 * hit may begin: shown shorter, with a new picture every other frame, a chain read as a figure flickering. One
 * that goes up or comes down is the same tiles placed a little higher each two frames, along a curve.
 *   the roll   the roll a player comes back into the game with: the game's own pictures and box
 *   the clear  the special attack: nothing of ours, the game's script
 *
 * How the game draws (found by reading how it builds its sprite list): a
 * picture record of a script names sprite definitions: an even number is an
 * offset in segment 6040, an odd one in 7040 (less its low bit). A
 * definition is a count (at that address) and, from the even address + 2,
 * eight bytes for each sprite: its height above the feet, its place right of
 * the centre line, its first tile, and a word whose bits 1-2 say how many
 * tiles tall (1, 2, 4, 8: the first tile at the top) and bits 8-9 mirror it.
 * A player's attacks are four bytes each in a list (far pointers at
 * 2040:7BD4), beginning with the offset of a box in the script segment.
 */
#include "game.h"
#include "plus_art.h"
#include "color_parts.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>

/* ---- a picture being made: pens, with the centre line and the feet at fixed places ------------------ */
#define FW 208
#define FH 192
#define CX 104          /* the column of the centre line */
#define FEET 168        /* the row under the feet: height h above them is row FEET - 1 - h */
typedef struct { uint8_t px[FH][FW]; } Frame;   /* (a dot: its pen, and in the upper four bits the part of the figure it is of: color_parts.h) */

static inline void f_put(Frame *f, int x, int h, uint8_t pen)
{
	const int c = CX + x, r = FEET - 1 - h;
	if (c >= 0 && c < FW && r >= 0 && r < FH) f->px[r][c] = pen;
}
static inline uint8_t f_get(const Frame *f, int x, int h)
{
	const int c = CX + x, r = FEET - 1 - h;
	return c >= 0 && c < FW && r >= 0 && r < FH ? f->px[r][c] : 0;
}
static bool f_bbox(const Frame *f, int *x0, int *x1, int *h0, int *h1)
{
	int c0 = FW, c1 = -1, r0 = FH, r1 = -1;
	for (int r = 0; r < FH; r++)
		for (int c = 0; c < FW; c++)
			if (f->px[r][c]) {
				if (c < c0) c0 = c;
				if (c > c1) c1 = c;
				if (r < r0) r0 = r;
				if (r > r1) r1 = r;
			}
	if (c1 < 0) return false;
	*x0 = c0 - CX; *x1 = c1 - CX; *h0 = FEET - 1 - r1; *h1 = FEET - 1 - r0;
	return true;
}

static uint16_t rd16(const uint8_t *p, uint32_t a) { return (uint16_t)(p[a] | (p[a + 1] << 8)); }
static void wr16(uint8_t *p, uint32_t a, unsigned v) { p[a] = (uint8_t)v; p[a + 1] = (uint8_t)(v >> 8); }
static uint32_t far_at(const uint8_t *p, uint32_t a) { return ((uint32_t)rd16(p, a + 2) << 4) + rd16(p, a); }

/* a sprite definition of the game's, drawn into a frame */
static void render_def(M92 *m, const uint8_t *rom, unsigned defp, Frame *f)
{
	const uint32_t seg = (defp & 1) ? 0x70400u : 0x60400u;
	int n = rom[seg + defp];
	uint32_t a = seg + (defp & ~1u) + 2;
	for (int i = 0; i < n && a + 8 < 0x100000; i++, a += 8) {
		const int yoff = (int16_t)rd16(rom, a), xoff = (int16_t)rd16(rom, a + 2);
		const unsigned code = rd16(rom, a + 4), attr = rd16(rom, a + 6);
		const int rows = 1 << ((attr >> 1) & 3), cols = 1 << ((attr >> 3) & 3), fx = (attr >> 8) & 1, fy = (attr >> 9) & 1;
		for (int col = 0; col < cols; col++)
			for (int r = 0; r < rows; r++) {   /* r: from the bottom */
				const unsigned tile = (code + 8u * (unsigned)col + (unsigned)(fy ? r : rows - 1 - r)) & 0x7fff;
				const uint8_t *t = m92_sprite_tile(m, tile), *part = color_parts(tile);
				const int tx = xoff + 16 * (fx ? cols - 1 - col : col), base = yoff + 16 * r;
				for (int py = 0; py < 16; py++)
					for (int px = 0; px < 16; px++) {
						uint8_t pen = t[(fy ? 15 - py : py) * 16 + (fx ? 15 - px : px)];
						if (pen && part) pen |= (uint8_t)(part[(fy ? 15 - py : py) * 16 + (fx ? 15 - px : px)] << 4);
						if (pen) f_put(f, tx + px, base + 15 - py, pen);
					}
			}
		if (cols > 1) { i += cols - 1; a += 8u * (unsigned)(cols - 1); }   /* (the board skips as many list entries) */
	}
}

/* ---- making new pictures of old ---------------------------------------------------------------------- */
/* stretched upward (from the feet) by k, and lifted by `up` */
static void stretch(const Frame *s, Frame *d, float k, int up)
{
	memset(d, 0, sizeof(*d));
	for (int h = 0; h < 160; h++)
		for (int x = -100; x < 100; x++) {
			uint8_t pen = f_get(s, x, (int)floorf((h + 0.5f) / k));
			if (pen) f_put(d, x, h + up, pen);
		}
}

/* ---- the lines of movement, drawn as the game draws its own ------------------------------------------
 * (a pirate's cutlass leaves a few thin lines side by side, each a dot wide, white where the blade is
 * and going down through the greys to nothing behind it: no outline, nothing solid.) The four shades
 * are the character's own: its white and the three nearest to greys its sixteen colours have. */
typedef struct { uint8_t pen[4]; } Ramp;

static void ramp_of(const uint8_t *rom, uint32_t pal, Ramp *rp)
{
	static const int want[4] = { 248, 205, 160, 100 };
	int last = 999;
	for (int k = 0; k < 4; k++) {
		int best = 15, bs = 1 << 30;
		for (int pen = 1; pen < 16; pen++) {
			const unsigned v = rd16(rom, pal + 2u * (unsigned)pen);
			const int r = (int)(v & 31) * 8, g = (int)((v >> 5) & 31) * 8, b = (int)((v >> 10) & 31) * 8;
			const int hi = r > g ? (r > b ? r : b) : (g > b ? g : b), lo = r < g ? (r < b ? r : b) : (g < b ? g : b);
			const int lum = (2 * r + 5 * g + b) / 8;
			if (k && lum > last - 14) continue;                       /* each darker than the one before */
			int sc = abs(lum - want[k]) + (hi - lo) * 3 / 2;
			if (g > r + 8 || b > r + 24) sc += 60;                    /* (not a green or a blue for a grey) */
			if (sc < bs) { bs = sc; best = pen; }
		}
		const unsigned v = rd16(rom, pal + 2u * (unsigned)best);
		const int lum = (2 * (int)(v & 31) * 8 + 5 * (int)((v >> 5) & 31) * 8 + (int)((v >> 10) & 31) * 8) / 8;
		if (k && lum < 60) { rp->pen[k] = rp->pen[k - 1]; continue; }   /* (nothing between: not down to black) */
		rp->pen[k] = (uint8_t)best;
		last = lum;
	}
}

/* one dot of a line: t from 0 at its bright head to 1 at its tail; over: drawn over the figure too */
static void ldot(Frame *f, int x, int h, const Ramp *rp, float t, bool over)
{
	if (t < 0) t = 0;
	if (t > 1) t = 1;
	if (t > 0.86f && ((x ^ h) & 1)) return;                           /* the tail breaks up */
	const float sh = t * 3.0f;
	int i = (int)sh;
	if (i < 3 && sh - (float)i > 0.55f && ((x + h) & 1)) i++;         /* between two shades: the two mixed */
	if (i > 3) i = 3;
	if (over || !f_get(f, x, h)) f_put(f, x, h, rp->pen[i]);
}

/* an arc of an ellipse about (cx, ch), a dot wide: from the angle a0 (its tail) round by `sweep` degrees
 * (to its head); front: where it passes nearer than the middle (below it) it is drawn over the figure */
static void sweep_arc(Frame *f, int cx, int ch, float rx, float ry, float a0, float sweep, const Ramp *rp, bool front)
{
	const int n = (int)(fabsf(sweep) * (rx > ry ? rx : ry) * 3.14159265f / 180 * 1.6f) + 2;
	int lx = 9999, lh = 9999;
	for (int k = 0; k <= n; k++) {
		const float u = (float)k / (float)n, a = (a0 + sweep * u) * 3.14159265f / 180;
		const int x = cx + (int)lroundf(cosf(a) * rx), h = ch + (int)lroundf(sinf(a) * ry);
		if (x == lx && h == lh) continue;
		lx = x; lh = h;
		ldot(f, x, h, rp, 1.0f - u, front && sinf(a) < 0);
	}
}

/* a straight one, from its head to its tail */
static void sweep_line(Frame *f, int x0, int h0, int x1, int h1, const Ramp *rp)
{
	const int dx = abs(x1 - x0), dh = abs(h1 - h0), n = dx > dh ? dx : dh;
	for (int k = 0; k <= n; k++) {
		const float u = n ? (float)k / (float)n : 0;
		ldot(f, x0 + (int)lroundf((float)(x1 - x0) * u), h0 + (int)lroundf((float)(h1 - h0) * u), rp, u, false);
	}
}

/* leaning: each dot `k` dots further forward for each dot of its height (back, if k is below 0) */
static void lean(const Frame *s, Frame *d, float k)
{
	memset(d, 0, sizeof(*d));
	for (int h = -8; h < 150; h++)
		for (int x = -100; x < 100; x++) {
			uint8_t pen = f_get(s, (int)floorf((float)x + 0.5f - k * (float)h), h);
			if (pen) f_put(d, x, h, pen);
		}
}

/* a wide swing in front of the figure (which faces right): the path of the blow, a few lines side by
 * side from behind and above it round to low in front; `after`: the picture after, the lines further on */
static void swing(Frame *f, int x0, int x1, int h, int after, const Ramp *rp)
{
	const int cx = (x0 + x1) / 2, ch = h / 2;
	for (int j = 0; j < 4; j++)
		sweep_arc(f, cx, ch, (float)((x1 - x0) / 2 + 9 + 3 * j), (float)(h / 2 + 3 + 2 * j), (float)(128 - 9 * j - 26 * after), (float)(-(150 - 14 * j)), rp, false);
}

/* going forward (the figure faces right): what it leaves behind it, a few lines at different heights;
 * `more`: longer (for the picture after) */
static void swish(Frame *f, int x0, int h, int up, int more, const Ramp *rp)
{
	for (int k = 0; k < 3; k++) {
		const int at = up + 6 + (h - 12) * (2 * k + 1) / 6;
		sweep_line(f, x0 - 3 - 2 * (k & 1), at, x0 - 20 - 6 * more - ((k * 7) % 3) * 5, at, rp);
	}
}

/* coming down: what is left above */
static void falling(Frame *f, int x0, int x1, int from, const Ramp *rp)
{
	for (int k = 0; k < 4; k++) {
		const int x = x0 + 4 + (x1 - x0 - 8) * k / 3;
		sweep_line(f, x, from, x - 2, from + 14 + ((k * 7) % 3) * 5, rp);
	}
}

/* the slam, landed: rings of the shock going out along the floor to either side (bright where they are
 * nearest), and what it throws up at their edge */
static void shock(Frame *f, int reach, bool big, const Ramp *rp)
{
	for (int side = 0; side < 2; side++) {
		for (int j = 0; j < (big ? 4 : 3); j++) {
			const float r = (float)(reach - 9 * j), ry = r * 0.2f + 2.0f;
			if (side) sweep_arc(f, 0, 3, r, ry, 118.0f + 6.0f * (float)j, 112.0f - 10.0f * (float)j, rp, false);
			else sweep_arc(f, 0, 3, r, ry, 62.0f - 6.0f * (float)j, -(112.0f - 10.0f * (float)j), rp, false);
		}
		const int sg = side ? -1 : 1;
		for (int k = 0; k < (big ? 3 : 2); k++) {
			const int x = sg * (reach - 10 - 13 * k);
			sweep_line(f, x + sg * (5 + k), 16 + 5 * k + (big ? 5 : 0), x, 5, rp);
		}
	}
}

/* going up: what is left under the figure */
static void rising(Frame *f, int x0, int x1, int from, const Ramp *rp)
{
	for (int k = 0; k < 4; k++) {
		const int x = x0 + 5 + (x1 - x0 - 10) * k / 3;
		sweep_line(f, x, from, x + 1, from - 12 - ((k * 5) % 3) * 5, rp);
	}
}

/* along the floor: the dust left behind (the figure faces right) */
static void dust(Frame *f, int x0, const Ramp *rp)
{
	for (int k = 0; k < 4; k++) {
		const int h = 1 + 3 * k, far = x0 - 14 - ((k * 7 + 3) % 4) * 6;
		sweep_line(f, x0 - 2 - 2 * (k & 1), h, far, h + (k > 1 ? 2 : 0), rp);
	}
	/* and what the heels throw up */
	sweep_line(f, x0 - 6, 9, x0 - 10, 15, rp);
	sweep_line(f, x0 - 15, 6, x0 - 21, 12, rp);
}

/* the path of a blow in front of the figure: up from low to high (up > 0), down from high to low (up < 0), or
 * round along the floor (up == 0) */
static void path(Frame *f, int x0, int x1, int h0, int h1, int up, const Ramp *rp)
{
	const int cx = x1 - (x1 - x0) / 4, ch = (h0 + h1) / 2;
	for (int j = 0; j < 3; j++) {
		const float rx = (float)((x1 - x0) / 3 + 14 + 3 * j), ry = (float)((h1 - h0) / 2 + 4 + 2 * j);
		if (up > 0) sweep_arc(f, cx, ch, rx, ry, (float)(-78 + 8 * j), (float)(150 - 12 * j), rp, false);
		else if (up < 0) sweep_arc(f, cx, ch, rx, ry, (float)(82 - 8 * j), (float)(-(150 - 12 * j)), rp, false);
		else sweep_arc(f, (x0 + x1) / 2 + 8, h0 + 7, (float)((x1 - x0) / 2 + 12 + 4 * j), (float)(5 + 2 * j), (float)(200 - 6 * j), (float)(-(215 - 14 * j)), rp, true);
	}
}

/* The game draws a shadow into the pictures of its hops (a dark grey, flat on the floor under the feet). A
 * picture drawn higher than it was made for has that taken out, and one put on the floor under it (see
 * shadow_body). */
static uint8_t shadow_pen_of(const uint8_t *rom, uint32_t pal)
{
	int best = 0, least = 1 << 30;
	for (int pen = 1; pen < 16; pen++) {
		const unsigned v = rd16(rom, pal + 2u * (unsigned)pen);
		const int r = (int)(v & 31), g = (int)((v >> 5) & 31), b = (int)((v >> 10) & 31);
		const int d = abs(r - 4) + abs(g - 4) + abs(b - 4);   /* (it is 32, 32, 32 in all five) */
		if (d < least) { least = d; best = pen; }
	}
	return (uint8_t)best;
}
static void strip_shadow(Frame *f, uint8_t pen)
{
	for (int h = -8; h <= 5; h++)
		for (int x = -100; x < 100; ) {
			int n = 0;
			while (x + n < 100 && (f_get(f, x + n, h) & 15) == pen) n++;
			if (n >= 5) for (int k = 0; k < n; k++) f_put(f, x + k, h, 0);
			x += n ? n : 1;
		}
}
/* a picture set down with its lowest dot `lift` over the floor */
static void set_down(const Frame *s, Frame *d, int lift)
{
	int x0, x1, h0, h1;
	memset(d, 0, sizeof(*d));
	if (!f_bbox(s, &x0, &x1, &h0, &h1)) return;
	const int up = lift - h0;
	for (int h = h0; h <= h1; h++)
		for (int x = x0; x <= x1; x++) {
			const uint8_t pen = f_get(s, x, h);
			if (pen) f_put(d, x, h + up, pen);
		}
}

/* ---- the new pictures into tiles and sprite definitions ------------------------------------------------ */
#define TILE_FIRST 0x6640u
#define TILE_END 0x8000u
static unsigned tile_next;
static struct { uint32_t base; unsigned next, end; int odd; } def_area[3];
static struct { uint32_t hash; uint16_t def; } made[1024];
static int nmade;
/* A picture's tiles are made once (a "body"), and a sprite definition places them: the same body drawn a few
 * dots higher is another definition and no more tiles. That is how a figure goes up and comes down in small
 * steps. */
typedef struct { uint32_t hash; uint8_t n; uint8_t e[20][8]; int16_t x0, x1; } Body;
static Body bodies[420];
static int nbodies;

static void alloc_reset(void)
{
	tile_next = TILE_FIRST;
	/* free program ROM (0xFF), as offsets in the definitions' two segments */
	def_area[0].base = 0x60400; def_area[0].next = 0xd6a0; def_area[0].end = 0xfff0; def_area[0].odd = 0;
	def_area[1].base = 0x70400; def_area[1].next = 0x8dc0; def_area[1].end = 0xabf0; def_area[1].odd = 1;
	def_area[2].base = 0x70400; def_area[2].next = 0xdc00; def_area[2].end = 0xfbe0; def_area[2].odd = 1;
	nmade = 0;
	nbodies = 0;
}

/* a frame as tiles and a definition; 0: no room (or nothing in it) */
static int dump_character, dump_count;   /* debug (HOOK_PLUS_ART_DUMP=dir): each picture made, as its pens */

static int emit_body(M92 *m, const Frame *f)
{
	int x0, x1, h0, h1;
	if (!f_bbox(f, &x0, &x1, &h0, &h1)) return -1;
	if (getenv("HOOK_PLUS_ART_DUMP")) {
		char path[700];
		snprintf(path, sizeof(path), "%s/frame_%d_%02d.bin", getenv("HOOK_PLUS_ART_DUMP"), dump_character, dump_count++);
		FILE *df = fopen(path, "wb");
		if (df) { fwrite(f->px, 1, sizeof(f->px), df); fclose(df); }
	}
	uint32_t hash = 2166136261u;
	for (int r = 0; r < FH; r++) for (int c = 0; c < FW; c++) hash = (hash ^ f->px[r][c]) * 16777619u;
	for (int i = 0; i < nbodies; i++) if (bodies[i].hash == hash) return i;
	if (nbodies >= 420) return -1;
	/* strips 16 dots wide, each as tall as what is in it; a strip is sprites of 8, 4, 2 or 1 tiles */
	uint8_t ent[256][8];
	int nent = 0;
	const unsigned tile_start = tile_next;
	for (int sx = x0; sx <= x1; sx += 16) {
		int lo = 9999, hi = -9999;
		for (int h = h0; h <= h1; h++)
			for (int x = sx; x < sx + 16; x++)
				if (f_get(f, x, h)) { if (h < lo) lo = h; if (h > hi) hi = h; }
		if (hi < lo) continue;
		/* (a strip with a wide gap in it, as a figure in the air over its shadow, is two runs: nothing for the gap) */
		for (int run_lo = lo; run_lo <= hi; ) {
			int run_hi = run_lo, blank = 0;
			for (int h = run_lo; h <= hi; h++) {
				bool any = false;
				for (int x = sx; x < sx + 16 && !any; x++) any = f_get(f, x, h) != 0;
				if (any) { run_hi = h; blank = 0; }
				else if (++blank >= 20) break;
			}
			const int tiles = (run_hi - run_lo + 16) / 16;
			if (tile_next + (unsigned)tiles > TILE_END) { tile_next = tile_start; return -1; }
			const unsigned first = tile_next;
			tile_next += (unsigned)tiles;
			const int top = run_lo + 16 * tiles;   /* the height just above the run */
			for (int t = 0; t < tiles; t++) {
				uint8_t pens[256], part[256];
				for (int py = 0; py < 16; py++)
					for (int px = 0; px < 16; px++) {
						const int h = top - 1 - (t * 16 + py);
						const uint8_t dot = h <= run_hi ? f_get(f, sx + px, h) : 0;   /* (what is over the run is the next run's) */
						pens[py * 16 + px] = dot & 15;
						part[py * 16 + px] = dot >> 4;
					}
				m92_sprite_tile_put(m, first + (unsigned)t, pens);
				color_parts_put(first + (unsigned)t, part);
			}
			for (int t = 0; t < tiles; ) {
				int rows = tiles - t >= 8 ? 8 : tiles - t >= 4 ? 4 : tiles - t >= 2 ? 2 : 1;
				if (nent >= 20) { tile_next = tile_start; return -1; }
				uint8_t *e = ent[nent++];
				wr16(e, 0, (unsigned)(top - 16 * (t + rows)) & 0xffff);   /* the height of its foot */
				wr16(e, 2, (unsigned)sx & 0xffff);
				wr16(e, 4, first + (unsigned)t);
				wr16(e, 6, (unsigned)((rows == 8 ? 3 : rows == 4 ? 2 : rows == 2 ? 1 : 0) << 1));
				t += rows;
			}
			/* the next run: from the first dot over this one */
			int next = hi + 1;
			for (int h = run_hi + 1; h <= hi && next > hi; h++)
				for (int x = sx; x < sx + 16; x++) if (f_get(f, x, h)) { next = h; break; }
			run_lo = next;
		}
	}
	Body *b = &bodies[nbodies];
	b->hash = hash;
	b->n = (uint8_t)nent;
	memcpy(b->e, ent, 8u * (unsigned)nent);
	b->x0 = (int16_t)x0;
	b->x1 = (int16_t)x1;
	return nbodies++;
}

/* a body set down `up` dots higher than it was drawn, with a second one (a shadow) under it, `sx` to the right;
 * as a sprite definition: 0 if there is no room */
static uint16_t emit_placed(uint8_t *p, int body, int up, int under, int sx)
{
	if (body < 0) return 0;
	const uint32_t key = 0x9e3779b1u * (uint32_t)(body + 1) ^ ((uint32_t)(up & 0xff) << 20) ^ ((uint32_t)(under + 1) << 10) ^ (uint32_t)(sx & 0x3ff);
	for (int i = 0; i < nmade; i++) if (made[i].hash == key) return made[i].def;
	const Body *b = &bodies[body], *u = under >= 0 ? &bodies[under] : NULL;
	const unsigned nent = b->n + (u ? u->n : 0u), need = 2 + 8u * nent;
	for (int a = 0; a < 3; a++) {
		if (def_area[a].next + need > def_area[a].end) continue;
		const unsigned at = def_area[a].next;
		def_area[a].next += (need + 1) & ~1u;
		uint8_t *d = &p[def_area[a].base + at];
		d[0] = d[1] = (uint8_t)nent;   /* (the count is read at the even or the odd address, by the segment) */
		for (unsigned i = 0; i < b->n; i++) {
			memcpy(d + 2 + 8 * i, b->e[i], 8);
			wr16(d + 2 + 8 * i, 0, (unsigned)((int16_t)rd16(b->e[i], 0) + up) & 0xffff);
		}
		for (unsigned i = 0; u && i < u->n; i++) {
			memcpy(d + 2 + 8 * (b->n + i), u->e[i], 8);
			wr16(d + 2 + 8 * (b->n + i), 2, (unsigned)((int16_t)rd16(u->e[i], 2) + sx) & 0xffff);
		}
		const uint16_t def = (uint16_t)(at | (unsigned)def_area[a].odd);
		if (nmade < 1024) { made[nmade].hash = key; made[nmade].def = def; nmade++; }
		return def;
	}
	return 0;
}

/* ---- the game's scripts, read: the pictures a character has ---------------------------------------------- */
#define PLAYER_SEG 0x30400u
#define ATTACK_LISTS (0x20400u + 0x7bd4u)
#define REQUEST_LISTS (0x20400u + 0x7d2cu)

static unsigned item_len(const uint8_t *p, uint32_t a)
{
	static const uint8_t len[21] = { 2, 7, 5, 5, 5, 5, 4, 5, 4, 5, 8, 7, 3, 7, 3, 2, 7, 5, 4, 5, 7 };   /* EB .. FF */
	uint8_t op = p[a];
	if (op >= 0xeb) return len[op - 0xeb];
	if (op >= 5) return 0;
	unsigned n = p[a + 0xc], q = 0xe;
	if (!n) return q + 1;
	for (unsigned i = 0; i < n; i++) q += 1 + 2u * p[a + q];
	for (unsigned i = 0; i < n; i++) q += 1 + p[a + q];
	return q > 400 ? 0 : q;
}

typedef struct { uint16_t def; uint8_t attack, hurt; int w, h, x0, x1; } Pic;

/* the pictures of a script from an offset on (following its jumps), up to `max` */
static int script_pics(M92 *m, const uint8_t *rom, unsigned off, Pic *out, int max, uint8_t *sound, uint16_t *table)
{
	int n = 0, jumps = 0;
	static Frame f;
	for (int items = 0; items < 120 && n < max; items++) {
		const uint32_t a = PLAYER_SEG + off;
		unsigned k = item_len(rom, a);
		if (!k) break;
		if (rom[a] == 0xff && rd16(rom, a + 1) == 0xffff) {
			if (rd16(rom, a + 5) != 0x3040 || ++jumps > 2) break;
			off = rd16(rom, a + 3);
			continue;
		}
		if (rom[a] == 0xfa && sound && !*sound) *sound = rom[a + 1];
		if (rom[a] == 0xfe && rd16(rom, a + 1) == 0x44 && table && !*table) *table = rd16(rom, a + 3);
		if (rom[a] < 5 && rom[a + 0xc] && rom[a + 0xe]) {
			Pic *q = &out[n];
			q->def = rd16(rom, a + 0xf);
			q->attack = rom[a + 10];
			q->hurt = rom[a + 9];
			memset(&f, 0, sizeof(f));
			render_def(m, rom, q->def, &f);
			int x0, x1, h0, h1;
			if (q->def >= 0x100 && f_bbox(&f, &x0, &x1, &h0, &h1) && x1 - x0 < 150 && h1 - h0 < 130 && x1 - x0 >= 15 && h1 - h0 >= 15 && h0 > -12) {
				q->w = x1 - x0 + 1; q->h = h1 - h0 + 1; q->x0 = x0; q->x1 = x1;
				bool dup = false;
				for (int i = 0; i < n; i++) if (out[i].def == q->def) dup = true;
				if (!dup) n++;
			}
		}
		off += k;
	}
	return n;
}

/* ---- the moves --------------------------------------------------------------------------------------- */
static uint16_t move_script[5][NEWMOVE_COUNT], move_end[5][NEWMOVE_COUNT];
static PlusMoveTime move_time[5][NEWMOVE_COUNT];
uint16_t plus_art_script(int ch, int move) { return ch >= 0 && ch < 5 && move >= 0 && move < NEWMOVE_COUNT ? move_script[ch][move] : 0; }
const PlusMoveTime *plus_art_time(int ch, int move)
{
	static const PlusMoveTime none = { 255, 0, 255, 0 };
	return ch >= 0 && ch < 5 && move >= 0 && move < NEWMOVE_COUNT ? &move_time[ch][move] : &none;
}
int plus_art_which(int ch, unsigned script)
{
	if (ch < 0 || ch > 4) return -1;
	for (int k = 0; k < NEWMOVE_COUNT; k++)
		if (move_end[ch][k] && script >= move_script[ch][k] && script < move_end[ch][k]) return k;
	return -1;
}

/* a script of the character's by the name it gives itself (the four letters after "P1".."P5"); 0: none */
static unsigned find_named(const uint8_t *rom, int ch, const char *four)
{
	const uint8_t pat[7] = { 0xfb, 'P', (uint8_t)('1' + ch), (uint8_t)four[0], (uint8_t)four[1], (uint8_t)four[2], (uint8_t)four[3] };
	for (uint32_t a = 0x30400u; a + 7 < 0x30400u + 0xedb0u; a++)
		if (!memcmp(&rom[a], pat, 7)) return (unsigned)(a - 0x30400u);
	return 0;
}

#define ALT_BASE (((uint32_t)PLUS_ART_SEG << 4))
#define ALT_MORE 0xee80u     /* and the copy's free end, past the boxes: the longer Supers */
#define ALT_MORE_TO 0xfff0u
#define ALT_TO 0xed80u       /* (from PLUS_ART_FROM to here the real segment holds the scripts of things to pick up) */
typedef struct { uint8_t *p; unsigned at, limit; bool full; } Out;
static void o8(Out *o, unsigned v) { if (o->at + 1 > o->limit) { o->full = true; return; } o->p[ALT_BASE + o->at++] = (uint8_t)v; }
static void o16(Out *o, unsigned v) { o8(o, v & 0xff); o8(o, v >> 8); }
static void o_name(Out *o, const char *six) { o8(o, 0xfb); for (int i = 0; i < 6; i++) o8(o, (unsigned char)six[i]); }
static void o_setb(Out *o, unsigned field, unsigned v) { o8(o, 0xfd); o16(o, field); o8(o, v); }
static void o_setw(Out *o, unsigned field, unsigned v) { o8(o, 0xfe); o16(o, field); o16(o, v); }
static const uint8_t *call_rom;   /* the program the calls are into (their routines' places differ by version) */
static void o_call(Out *o, unsigned off) { o8(o, 0xfc); o16(o, game_routine(call_rom, (uint16_t)off)); o16(o, 0x0040); }
static void o_sound(Out *o, unsigned s) { if (s) { o8(o, 0xfa); o8(o, s); } }
static void o_jump(Out *o, unsigned to) { o8(o, 0xff); o16(o, 0xffff); o16(o, to); o16(o, 0x3040); }   /* (back to the game's own, in its own segment) */
static void o_loop(Out *o, unsigned times, unsigned to) { o8(o, 0xff); o16(o, times); o16(o, to); o16(o, PLUS_ART_SEG); }
/* a picture: who, how far it moves each tick (256ths of a dot, forward), cannot be hit, its boxes, its sprite, how long */
static void o_pic(Out *o, int ch, int vx, bool safe, unsigned hurt, unsigned attack, uint16_t def, unsigned ticks)
{
	o8(o, (unsigned)ch); o16(o, (unsigned)vx & 0xffff); o16(o, 0); o16(o, 0);
	o8(o, safe ? 0x08 : 0); o8(o, 0); o8(o, hurt); o8(o, attack); o8(o, 0);
	o8(o, 1); o8(o, ticks);
	o8(o, 1); o16(o, def);
	o8(o, 0);
}
#define NEW_HIT 0xc5acu      /* the game's routine that makes what follows a new attack (an enemy is hit once by each) */

void plus_art_reset(void) { m92_video_invalidate_gfx(); }

/* ---- the aerial and the grounded routes: each character's, as steps ------------------------------------- */
typedef struct { uint16_t def; int8_t lift0, lift1; uint8_t ease; int8_t lean; uint8_t tall, fx, ticks; int16_t vx; uint8_t flags; uint16_t pic; } Step;
enum { FX_NONE, FX_SWISH, FX_SWISH2, FX_RISE, FX_FALL, FX_SHOCK, FX_SHOCK_BIG, FX_DUST, FX_ARC_UP, FX_ARC_DOWN, FX_ARC_LOW, FX_SWING };
#define ST_BOX 1       /* the move's box is out */
#define ST_NEW 2       /* a new attack begins with this picture: it can hit who the move has hit already */
#define ST_HOLD 4      /* the next hit may begin from this picture on */
/* (made by a script from each character's pictures by number. A step: the sprite definition it is drawn from (1: the
 * standing one), how high it is drawn at its start and its end and how it gets from one to the other (0 evenly, 1
 * slowing, 2 quickening), how it leans and how tall it is in percent, the lines round it, its ticks, its speed
 * forward, its flags; pic: in plus_moves.h, a picture put together, its place in `put_together` + 1) */
/* (these are the moves of 0.7.0's first play tests and before: replays of those games are played with them) */
static const Step recipes[5][NEWMOVE_HITS][8] = {
	{
		{ { 0x0001, 0, 0, 0, -8, 86, FX_NONE, 4, 0x000, 0 },
		  { 0x6afc, 2, 12, 1, 0, 100, FX_SWISH, 4, 0x110, ST_BOX },
		  { 0x6afc, 12, 12, 0, 0, 100, FX_NONE, 7, 0x030, ST_BOX },
		  { 0x6afc, 12, 2, 2, 0, 100, FX_NONE, 4, 0x000, 0 },
		  { 0x0001, 0, 0, 0, 0, 90, FX_NONE, 5, 0x000, ST_HOLD } },   /* S1 */
		{ { 0x0001, 0, 0, 0, 0, 88, FX_NONE, 4, 0x000, 0 },
		  { 0x6b92, 4, 26, 1, 0, 100, FX_NONE, 6, 0x090, 0 },
		  { 0x6b92, 26, 2, 2, 0, 100, FX_FALL, 6, 0x090, ST_BOX },
		  { 0x6b92, 0, 0, 0, 0, 100, FX_SHOCK, 5, 0x000, ST_BOX },
		  { 0x6b92, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, ST_HOLD },
		  { 0x0001, 0, 0, 0, 0, 88, FX_NONE, 5, 0x000, 0 } },   /* S2 */
		{ { 0x0001, 0, 0, 0, -20, 93, FX_NONE, 6, 0x000, 0 },
		  { 0x6c54, 0, 0, 0, -10, 100, FX_NONE, 3, 0x100, 0 },
		  { 0x6c54, 0, 0, 0, 12, 100, FX_SWING, 4, 0x100, ST_BOX },
		  { 0x6c54, 0, 0, 0, 12, 100, FX_NONE, 4, 0x000, ST_BOX },
		  { 0x6c54, 0, 0, 0, 12, 100, FX_NONE, 7, 0x000, ST_HOLD },
		  { 0x0001, 0, 0, 0, 0, 90, FX_NONE, 6, 0x000, 0 } },   /* S3 */
		{ { 0x8c05, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 },
		  { 0x8c2f, 0, 30, 1, 0, 100, FX_RISE, 6, 0x060, ST_BOX },
		  { 0x8c59, 30, 46, 1, 0, 100, FX_NONE, 4, 0x000, ST_BOX },
		  { 0x8c59, 46, 46, 0, 0, 100, FX_NONE, 6, 0x000, ST_BOX },
		  { 0x6c86, 46, 46, 0, 0, 100, FX_NONE, 10, 0x000, ST_HOLD },
		  { 0x8af3, 46, 0, 2, 0, 100, FX_NONE, 8, 0x000, 0 },
		  { 0x703e, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* U1 */
		{ { 0x6b68, 46, 46, 0, 0, 100, FX_NONE, 4, 0x000, 0 },
		  { 0x6afc, 46, 46, 0, 0, 100, FX_SWISH, 7, 0x040, ST_BOX },
		  { 0x6c86, 46, 46, 0, 0, 100, FX_NONE, 3, 0x000, ST_BOX },
		  { 0x66a0, 46, 46, 0, 0, 100, FX_NONE, 7, 0x000, ST_NEW | ST_BOX },
		  { 0x6c86, 46, 46, 0, 0, 100, FX_NONE, 10, 0x000, ST_HOLD },
		  { 0x8af3, 46, 0, 2, 0, 100, FX_NONE, 8, 0x000, 0 },
		  { 0x703e, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* U2 */
		{ { 0x6b68, 46, 52, 1, 0, 100, FX_NONE, 5, 0x000, 0 },
		  { 0x6b92, 52, 26, 2, 0, 100, FX_FALL, 4, 0x080, ST_BOX },
		  { 0x6b92, 26, 0, 0, 0, 100, FX_FALL, 4, 0x080, ST_BOX },
		  { 0x8c05, 0, 0, 0, 0, 100, FX_SHOCK, 5, 0x000, ST_BOX },
		  { 0x8c05, 0, 0, 0, 0, 100, FX_NONE, 6, 0x000, ST_HOLD },
		  { 0x703e, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* U3 */
		{ { 0x703e, 0, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 },
		  { 0x68f6, 0, 0, 0, 0, 100, FX_SWISH, 5, 0x1a0, ST_BOX },
		  { 0x68f6, 0, 0, 0, 0, 100, FX_NONE, 4, 0x040, ST_BOX },
		  { 0x68f6, 0, 0, 0, 0, 100, FX_NONE, 7, 0x000, ST_HOLD },
		  { 0x703e, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* D1 */
		{ { 0x6486, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 },
		  { 0x8a0d, 0, 0, 0, 10, 100, FX_NONE, 4, 0x060, ST_BOX },
		  { 0x6e9e, 0, 0, 0, 0, 100, FX_SHOCK, 5, 0x000, ST_BOX },
		  { 0x6e9e, 0, 0, 0, 0, 100, FX_NONE, 6, 0x000, ST_HOLD },
		  { 0x703e, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* D2 */
		{ { 0x703e, 0, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 },
		  { 0x6afc, 1, 1, 0, 0, 100, FX_DUST, 6, 0x260, ST_BOX },
		  { 0x6afc, 1, 1, 0, 0, 100, FX_NONE, 4, 0x080, ST_BOX },
		  { 0x6afc, 1, 1, 0, 0, 100, FX_NONE, 6, 0x000, ST_HOLD },
		  { 0x703e, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* D3 */
	},
	{
		{ { 0x0001, 0, 0, 0, -8, 86, FX_NONE, 4, 0x000, 0 },
		  { 0x5c9c, 2, 12, 1, 0, 100, FX_SWISH, 4, 0x110, ST_BOX },
		  { 0x5c9c, 12, 12, 0, 0, 100, FX_NONE, 7, 0x030, ST_BOX },
		  { 0x5c9c, 12, 2, 2, 0, 100, FX_NONE, 4, 0x000, 0 },
		  { 0x0001, 0, 0, 0, 0, 90, FX_NONE, 5, 0x000, ST_HOLD } },   /* S1 */
		{ { 0x0001, 0, 0, 0, 0, 88, FX_NONE, 4, 0x000, 0 },
		  { 0x566e, 4, 26, 1, 0, 100, FX_NONE, 6, 0x090, 0 },
		  { 0x566e, 26, 2, 2, 0, 100, FX_FALL, 6, 0x090, ST_BOX },
		  { 0x566e, 0, 0, 0, 0, 100, FX_SHOCK, 5, 0x000, ST_BOX },
		  { 0x566e, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, ST_HOLD },
		  { 0x0001, 0, 0, 0, 0, 88, FX_NONE, 5, 0x000, 0 } },   /* S2 */
		{ { 0x0001, 0, 0, 0, -20, 93, FX_NONE, 6, 0x000, 0 },
		  { 0x5d98, 0, 0, 0, -10, 100, FX_NONE, 3, 0x100, 0 },
		  { 0x5d98, 0, 0, 0, 12, 100, FX_SWING, 4, 0x100, ST_BOX },
		  { 0x5d98, 0, 0, 0, 12, 100, FX_NONE, 4, 0x000, ST_BOX },
		  { 0x5d98, 0, 0, 0, 12, 100, FX_NONE, 7, 0x000, ST_HOLD },
		  { 0x0001, 0, 0, 0, 0, 90, FX_NONE, 6, 0x000, 0 } },   /* S3 */
		{ { 0x583a, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 },
		  { 0x5864, 0, 30, 1, 0, 100, FX_NONE, 6, 0x060, ST_BOX },
		  { 0x588e, 30, 46, 1, 0, 100, FX_NONE, 4, 0x000, ST_BOX },
		  { 0x588e, 46, 46, 0, 0, 100, FX_NONE, 6, 0x000, ST_BOX },
		  { 0x5bfc, 46, 46, 0, 0, 100, FX_NONE, 10, 0x000, ST_HOLD },
		  { 0x2dab, 46, 0, 2, 0, 100, FX_NONE, 8, 0x000, 0 },
		  { 0x55de, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* U1 */
		{ { 0x2dab, 46, 46, 0, 0, 100, FX_NONE, 4, 0x000, 0 },
		  { 0x566e, 46, 46, 0, 0, 100, FX_NONE, 7, 0x040, ST_BOX },
		  { 0x5bfc, 46, 46, 0, 0, 100, FX_NONE, 3, 0x000, ST_BOX },
		  { 0x576a, 46, 46, 0, 0, 100, FX_NONE, 7, 0x000, ST_NEW | ST_BOX },
		  { 0x5bfc, 46, 46, 0, 0, 100, FX_NONE, 10, 0x000, ST_HOLD },
		  { 0x2dab, 46, 0, 2, 0, 100, FX_NONE, 8, 0x000, 0 },
		  { 0x55de, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* U2 */
		{ { 0x2e19, 46, 52, 1, 0, 100, FX_NONE, 5, 0x000, 0 },
		  { 0x5690, 52, 26, 2, 0, 100, FX_FALL, 4, 0x080, ST_BOX },
		  { 0x5690, 26, 0, 0, 0, 100, FX_FALL, 4, 0x080, ST_BOX },
		  { 0x5c9c, 0, 0, 0, 0, 100, FX_SHOCK, 5, 0x000, ST_BOX },
		  { 0x5c9c, 0, 0, 0, 0, 100, FX_NONE, 6, 0x000, ST_HOLD },
		  { 0x56b2, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* U3 */
		{ { 0x55de, 0, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 },
		  { 0x5dec, 0, 0, 0, 0, 100, FX_DUST, 5, 0x240, ST_BOX },
		  { 0x5dec, 0, 0, 0, 0, 100, FX_NONE, 4, 0x040, ST_BOX },
		  { 0x5dec, 0, 0, 0, 0, 100, FX_NONE, 7, 0x000, ST_HOLD },
		  { 0x56b2, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* D1 */
		{ { 0x56fe, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 },
		  { 0x5810, 0, 0, 0, 8, 100, FX_NONE, 4, 0x060, ST_BOX },
		  { 0x5e40, 0, 0, 0, 0, 100, FX_SHOCK, 5, 0x000, ST_BOX },
		  { 0x5e40, 0, 0, 0, 0, 100, FX_NONE, 6, 0x000, ST_HOLD },
		  { 0x56b2, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* D2 */
		{ { 0x82d6, 0, 0, 0, 0, 100, FX_NONE, 4, 0x160, 0 },
		  { 0x59c4, 0, 0, 0, 0, 100, FX_NONE, 4, 0x100, ST_BOX },
		  { 0x59ee, 0, 0, 0, 0, 100, FX_ARC_UP, 4, 0x000, ST_BOX },
		  { 0x59ee, 0, 0, 0, 0, 100, FX_NONE, 8, 0x000, ST_HOLD },
		  { 0x5968, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* D3 */
	},
	{
		{ { 0x0001, 0, 0, 0, -8, 86, FX_NONE, 4, 0x000, 0 },
		  { 0x96a4, 2, 12, 1, 0, 100, FX_SWISH, 4, 0x110, ST_BOX },
		  { 0x96a4, 12, 12, 0, 0, 100, FX_NONE, 7, 0x030, ST_BOX },
		  { 0x96a4, 12, 2, 2, 0, 100, FX_NONE, 4, 0x000, 0 },
		  { 0x0001, 0, 0, 0, 0, 90, FX_NONE, 5, 0x000, ST_HOLD } },   /* S1 */
		{ { 0x0001, 0, 0, 0, 0, 88, FX_NONE, 4, 0x000, 0 },
		  { 0x974c, 4, 26, 1, 0, 100, FX_NONE, 6, 0x090, 0 },
		  { 0x974c, 26, 2, 2, 0, 100, FX_FALL, 6, 0x090, ST_BOX },
		  { 0x974c, 0, 0, 0, 0, 100, FX_SHOCK, 5, 0x000, ST_BOX },
		  { 0x974c, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, ST_HOLD },
		  { 0x0001, 0, 0, 0, 0, 88, FX_NONE, 5, 0x000, 0 } },   /* S2 */
		{ { 0x0001, 0, 0, 0, -20, 93, FX_NONE, 6, 0x000, 0 },
		  { 0x9820, 0, 0, 0, -10, 100, FX_NONE, 3, 0x100, 0 },
		  { 0x9820, 0, 0, 0, 12, 100, FX_SWING, 4, 0x100, ST_BOX },
		  { 0x9820, 0, 0, 0, 12, 100, FX_NONE, 4, 0x000, ST_BOX },
		  { 0x9820, 0, 0, 0, 12, 100, FX_NONE, 7, 0x000, ST_HOLD },
		  { 0x0001, 0, 0, 0, 0, 90, FX_NONE, 6, 0x000, 0 } },   /* S3 */
		{ { 0x9032, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 },
		  { 0x8fcc, 0, 0, 0, 0, 100, FX_NONE, 4, 0x080, ST_BOX },
		  { 0x96a4, 6, 46, 1, 0, 100, FX_RISE, 8, 0x040, ST_BOX },
		  { 0x96a4, 46, 46, 0, 0, 100, FX_NONE, 4, 0x000, ST_BOX },
		  { 0x9636, 46, 46, 0, 0, 100, FX_NONE, 10, 0x000, ST_HOLD },
		  { 0x974c, 46, 0, 2, 0, 100, FX_NONE, 8, 0x000, 0 },
		  { 0x9776, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* U1 */
		{ { 0x953a, 46, 46, 0, 0, 100, FX_NONE, 4, 0x000, 0 },
		  { 0x95e2, 46, 46, 0, 0, 100, FX_NONE, 7, 0x040, ST_BOX },
		  { 0x9660, 46, 46, 0, 0, 100, FX_NONE, 3, 0x000, ST_BOX },
		  { 0x967a, 46, 46, 0, 0, 100, FX_SWISH, 7, 0x000, ST_NEW | ST_BOX },
		  { 0x9596, 46, 46, 0, 0, 100, FX_NONE, 10, 0x000, ST_HOLD },
		  { 0x974c, 46, 0, 2, 0, 100, FX_NONE, 8, 0x000, 0 },
		  { 0x9776, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* U2 */
		{ { 0x9636, 46, 52, 1, 0, 100, FX_NONE, 5, 0x000, 0 },
		  { 0x96de, 52, 26, 2, 0, 100, FX_FALL, 4, 0x080, ST_BOX },
		  { 0x9708, 26, 0, 0, 0, 100, FX_FALL, 4, 0x080, ST_BOX },
		  { 0x9776, 0, 0, 0, 0, 100, FX_SHOCK, 5, 0x000, ST_BOX },
		  { 0x9776, 0, 0, 0, 0, 100, FX_NONE, 6, 0x000, ST_HOLD },
		  { 0x9518, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* U3 */
		{ { 0x9018, 0, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 },
		  { 0x9054, 0, 0, 0, 0, 100, FX_NONE, 5, 0x140, ST_BOX },
		  { 0x8ff6, 0, 0, 0, 0, 100, FX_NONE, 4, 0x040, ST_BOX },
		  { 0x8ff6, 0, 0, 0, 0, 100, FX_NONE, 7, 0x000, ST_HOLD },
		  { 0x9032, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* D1 */
		{ { 0x937c, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 },
		  { 0x9424, 0, 0, 0, 0, 100, FX_NONE, 3, 0x060, 0 },
		  { 0x9456, 0, 0, 0, 0, 100, FX_NONE, 3, 0x000, ST_BOX },
		  { 0x9480, 0, 0, 0, 0, 100, FX_SHOCK, 5, 0x000, ST_BOX },
		  { 0x9480, 0, 0, 0, 0, 100, FX_NONE, 6, 0x000, ST_HOLD },
		  { 0x9cf0, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* D2 */
		{ { 0x90e4, 0, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 },
		  { 0x90fe, 0, 0, 0, 0, 100, FX_SWISH, 4, 0x1c0, ST_BOX },
		  { 0x9128, 0, 0, 0, 0, 100, FX_SWISH2, 4, 0x0c0, ST_BOX },
		  { 0x9128, 0, 0, 0, 0, 100, FX_NONE, 8, 0x000, ST_HOLD },
		  { 0x90c2, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* D3 */
	},
	{
		{ { 0x0001, 0, 0, 0, -8, 86, FX_NONE, 4, 0x000, 0 },
		  { 0x0720, 2, 12, 1, 0, 100, FX_SWISH, 4, 0x110, ST_BOX },
		  { 0x0720, 12, 12, 0, 0, 100, FX_NONE, 7, 0x030, ST_BOX },
		  { 0x0720, 12, 2, 2, 0, 100, FX_NONE, 4, 0x000, 0 },
		  { 0x0001, 0, 0, 0, 0, 90, FX_NONE, 5, 0x000, ST_HOLD } },   /* S1 */
		{ { 0x0001, 0, 0, 0, 0, 88, FX_NONE, 4, 0x000, 0 },
		  { 0x0aaa, 4, 26, 1, 0, 100, FX_NONE, 6, 0x090, 0 },
		  { 0x0aaa, 26, 2, 2, 0, 100, FX_FALL, 6, 0x090, ST_BOX },
		  { 0x0aaa, 0, 0, 0, 0, 100, FX_SHOCK, 5, 0x000, ST_BOX },
		  { 0x0aaa, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, ST_HOLD },
		  { 0x0001, 0, 0, 0, 0, 88, FX_NONE, 5, 0x000, 0 } },   /* S2 */
		{ { 0x0001, 0, 0, 0, -20, 93, FX_NONE, 6, 0x000, 0 },
		  { 0x0be6, 0, 0, 0, -10, 100, FX_NONE, 3, 0x100, 0 },
		  { 0x0be6, 0, 0, 0, 12, 100, FX_SWING, 4, 0x100, ST_BOX },
		  { 0x0be6, 0, 0, 0, 12, 100, FX_NONE, 4, 0x000, ST_BOX },
		  { 0x0be6, 0, 0, 0, 12, 100, FX_NONE, 7, 0x000, ST_HOLD },
		  { 0x0001, 0, 0, 0, 0, 90, FX_NONE, 6, 0x000, 0 } },   /* S3 */
		{ { 0x07dc, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 },
		  { 0x0b3a, 0, 30, 1, 0, 100, FX_RISE, 6, 0x060, ST_BOX },
		  { 0x0a5c, 30, 46, 1, 0, 100, FX_NONE, 4, 0x000, ST_BOX },
		  { 0x0a5c, 46, 46, 0, 0, 100, FX_NONE, 6, 0x000, ST_BOX },
		  { 0x06ac, 46, 46, 0, 0, 100, FX_NONE, 10, 0x000, ST_HOLD },
		  { 0x0dba, 46, 0, 2, 0, 100, FX_NONE, 8, 0x000, 0 },
		  { 0x0518, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* U1 */
		{ { 0x0dcc, 46, 46, 0, 0, 100, FX_NONE, 4, 0x000, 0 },
		  { 0x0b10, 46, 46, 0, 0, 100, FX_SWISH, 7, 0x040, ST_BOX },
		  { 0x0a90, 46, 46, 0, 0, 100, FX_NONE, 3, 0x000, ST_BOX },
		  { 0x0586, 46, 46, 0, 0, 100, FX_SWISH, 7, 0x000, ST_NEW | ST_BOX },
		  { 0x0dcc, 46, 46, 0, 0, 100, FX_NONE, 10, 0x000, ST_HOLD },
		  { 0x0dba, 46, 0, 2, 0, 100, FX_NONE, 8, 0x000, 0 },
		  { 0x0518, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* U2 */
		{ { 0x0aee, 46, 52, 1, 0, 100, FX_NONE, 5, 0x000, 0 },
		  { 0x054a, 52, 26, 2, 0, 100, FX_FALL, 4, 0x080, ST_BOX },
		  { 0x0acc, 26, 0, 0, 0, 100, FX_FALL, 4, 0x080, ST_BOX },
		  { 0x0518, 0, 0, 0, 0, 100, FX_SHOCK, 5, 0x000, ST_BOX },
		  { 0x0518, 0, 0, 0, 0, 100, FX_NONE, 6, 0x000, ST_HOLD },
		  { 0x04f6, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* U3 */
		{ { 0x04f6, 0, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 },
		  { 0x0aaa, 1, 1, 0, 0, 100, FX_ARC_LOW, 5, 0x160, ST_BOX },
		  { 0x0aaa, 1, 1, 0, 0, 100, FX_NONE, 4, 0x040, ST_BOX },
		  { 0x0aaa, 1, 1, 0, 0, 100, FX_NONE, 7, 0x000, ST_HOLD },
		  { 0x07dc, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* D1 */
		{ { 0x069a, 2, 10, 1, 0, 100, FX_NONE, 5, 0x0a0, 0 },
		  { 0x084e, 10, 2, 2, 0, 100, FX_FALL, 4, 0x0a0, ST_BOX },
		  { 0x0870, 1, 1, 0, 0, 100, FX_SHOCK, 5, 0x000, ST_BOX },
		  { 0x0870, 1, 1, 0, 0, 100, FX_NONE, 6, 0x000, ST_HOLD },
		  { 0x0936, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* D2 */
		{ { 0x05e4, 0, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 },
		  { 0x0618, 0, 0, 0, 0, 100, FX_NONE, 4, 0x180, ST_BOX },
		  { 0x0654, 0, 0, 0, 0, 100, FX_NONE, 4, 0x080, ST_BOX },
		  { 0x0654, 0, 0, 0, 0, 100, FX_NONE, 8, 0x000, ST_HOLD },
		  { 0x05ca, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* D3 */
	},
	{
		{ { 0x0001, 0, 0, 0, -8, 86, FX_NONE, 4, 0x000, 0 },
		  { 0x7864, 2, 12, 1, 0, 100, FX_SWISH, 4, 0x110, ST_BOX },
		  { 0x7864, 12, 12, 0, 0, 100, FX_NONE, 7, 0x030, ST_BOX },
		  { 0x7864, 12, 2, 2, 0, 100, FX_NONE, 4, 0x000, 0 },
		  { 0x0001, 0, 0, 0, 0, 90, FX_NONE, 5, 0x000, ST_HOLD } },   /* S1 */
		{ { 0x0001, 0, 0, 0, 0, 88, FX_NONE, 4, 0x000, 0 },
		  { 0x7932, 4, 26, 1, 0, 100, FX_NONE, 6, 0x090, 0 },
		  { 0x7932, 26, 2, 2, 0, 100, FX_FALL, 6, 0x090, ST_BOX },
		  { 0x7932, 0, 0, 0, 0, 100, FX_SHOCK, 5, 0x000, ST_BOX },
		  { 0x7932, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, ST_HOLD },
		  { 0x0001, 0, 0, 0, 0, 88, FX_NONE, 5, 0x000, 0 } },   /* S2 */
		{ { 0x0001, 0, 0, 0, -20, 93, FX_NONE, 6, 0x000, 0 },
		  { 0x7aa4, 0, 0, 0, -10, 100, FX_NONE, 3, 0x100, 0 },
		  { 0x7aa4, 0, 0, 0, 12, 100, FX_SWING, 4, 0x100, ST_BOX },
		  { 0x7aa4, 0, 0, 0, 12, 100, FX_NONE, 4, 0x000, ST_BOX },
		  { 0x7aa4, 0, 0, 0, 12, 100, FX_NONE, 7, 0x000, ST_HOLD },
		  { 0x0001, 0, 0, 0, 0, 90, FX_NONE, 6, 0x000, 0 } },   /* S3 */
		{ { 0x7c8c, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 },
		  { 0x7670, 0, 30, 1, 0, 100, FX_RISE, 6, 0x060, ST_BOX },
		  { 0x76be, 30, 46, 1, 0, 100, FX_NONE, 4, 0x000, ST_BOX },
		  { 0x76be, 46, 46, 0, 0, 100, FX_NONE, 6, 0x000, ST_BOX },
		  { 0x7818, 46, 46, 0, 0, 100, FX_NONE, 10, 0x000, ST_HOLD },
		  { 0x7e9e, 46, 0, 2, 0, 100, FX_NONE, 8, 0x000, 0 },
		  { 0x75e8, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* U1 */
		{ { 0x7770, 46, 46, 0, 0, 100, FX_NONE, 4, 0x000, 0 },
		  { 0x751c, 46, 46, 0, 0, 100, FX_SWISH, 7, 0x040, ST_BOX },
		  { 0x753e, 46, 46, 0, 0, 100, FX_NONE, 3, 0x000, ST_BOX },
		  { 0x77c4, 46, 46, 0, 0, 100, FX_SWISH, 7, 0x000, ST_NEW | ST_BOX },
		  { 0x7770, 46, 46, 0, 0, 100, FX_NONE, 10, 0x000, ST_HOLD },
		  { 0x7e9e, 46, 0, 2, 0, 100, FX_NONE, 8, 0x000, 0 },
		  { 0x75e8, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* U2 */
		{ { 0x7920, 46, 52, 1, 0, 100, FX_NONE, 5, 0x000, 0 },
		  { 0x75be, 52, 26, 2, 0, 100, FX_FALL, 4, 0x080, ST_BOX },
		  { 0x7842, 26, 0, 0, 0, 100, FX_FALL, 4, 0x080, ST_BOX },
		  { 0x75e8, 0, 0, 0, 0, 100, FX_SHOCK_BIG, 5, 0x000, ST_BOX },
		  { 0x75e8, 0, 0, 0, 0, 100, FX_NONE, 6, 0x000, ST_HOLD },
		  { 0x7602, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* U3 */
		{ { 0x773e, 0, 0, 0, 0, 100, FX_NONE, 4, 0x100, 0 },
		  { 0x7932, 1, 1, 0, 0, 100, FX_DUST, 5, 0x260, ST_BOX },
		  { 0x7932, 1, 1, 0, 0, 100, FX_NONE, 4, 0x080, ST_BOX },
		  { 0x7932, 1, 1, 0, 0, 100, FX_NONE, 7, 0x000, ST_HOLD },
		  { 0x74d8, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* D1 */
		{ { 0x76fa, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 },
		  { 0x855f, 0, 0, 0, 12, 100, FX_NONE, 4, 0x060, ST_BOX },
		  { 0x7c6a, 0, 0, 0, 0, 100, FX_SHOCK, 5, 0x000, ST_BOX },
		  { 0x7c6a, 0, 0, 0, 0, 100, FX_NONE, 6, 0x000, ST_HOLD },
		  { 0x7c48, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* D2 */
		{ { 0x73c2, 1, 1, 0, 0, 100, FX_NONE, 4, 0x100, 0 },
		  { 0x740e, 1, 1, 0, 0, 100, FX_DUST, 4, 0x200, ST_BOX },
		  { 0x7452, 1, 1, 0, 0, 100, FX_DUST, 4, 0x200, ST_BOX },
		  { 0x7484, 1, 1, 0, 0, 100, FX_NONE, 4, 0x100, ST_BOX },
		  { 0x7484, 1, 1, 0, 0, 100, FX_NONE, 6, 0x000, ST_HOLD },
		  { 0x7d44, 0, 0, 0, 0, 100, FX_NONE, 5, 0x000, 0 } },   /* D3 */
	},
};

/* Today's: each hero's nine hits and Super (two blows, each half of what the special attack takes: super_blow in plus.c)
 * drawn with the ROM's pictures of real strikes, as the hero fights: worked out picture by picture, with a martial arts
 * review, in move lists the table is made from. */
#include "plus_moves.h"

/* a tapering slash as the game draws them: a crescent round (cx, ch), a point at the angle a0, round by `sweep` degrees to
 * its head, `thick` dots at the widest; the pens from its outer edge in */
static void crescent(Frame *f, const int16_t *w)
{
	const int n = w[7] < 1 ? 1 : w[7] > 4 ? 4 : w[7];
	const double rx = w[2], ry = w[3], a0 = w[4], sweep = w[5], thick = w[6], least = rx < ry ? rx : ry;
	for (int h = -4; h < FH; h++)
		for (int x = -CX; x < FW - CX; x++) {
			const double dx = (x - w[0]) / rx, dy = (h - w[1]) / ry, d = sqrt(dx * dx + dy * dy);
			if (d < 0.3 || d > 1.001) continue;
			double t = fmod((atan2(dy, dx) * 180.0 / 3.14159265358979 - a0) * (sweep > 0 ? 1 : -1), 360.0);
			if (t < 0) t += 360.0;
			if (t > fabs(sweep)) continue;
			const double u = t / fabs(sweep), wide = u < 1 ? pow(sin(3.14159265358979 * pow(u, 0.8) > 3.14159265358979 ? 0 : 3.14159265358979 * pow(u, 0.8)), 0.7) : 0;
			const double depth = (1 - d) * least, lim = thick * wide;
			if (depth > lim) continue;
			int k = (int)(depth / (lim > 1e-6 ? lim : 1e-6) * n);
			if (k < 0) k = 0;
			if (k > n - 1) k = n - 1;
			if (!(w[12] && f_get(f, x, h))) f_put(f, x, h, (uint8_t)w[8 + k]);
		}
}
static void pen_dot(Frame *f, int x, int h, const int16_t *pen, float t, bool under)
{
	Ramp rp;
	for (int k = 0; k < 4; k++) rp.pen[k] = (uint8_t)pen[k];
	ldot(f, x, h, &rp, t, !under);
}

/* a picture put together from the character's own (see plus_moves.h) */
static void build_picture(M92 *m, const uint8_t *rom, const int16_t *w, uint8_t shade, Frame *f)
{
	static Frame s, t;
	memset(f, 0, sizeof(*f));
	for (;;) {
		switch (*w++) {
		case 1: case 3: {
			const bool add = w[-1] == 3;
			const unsigned def = (uint16_t)w[0];
			const int dx = add ? w[1] : 0, dh = add ? w[2] : 0, how = add ? w[3] : w[1];
			memset(&s, 0, sizeof(s));
			render_def(m, rom, def, &s);
			if (how & 1) {   /* (mirrored about the centre line) */
				memset(&t, 0, sizeof(t));
				for (int r = 0; r < FH; r++) for (int c = 0; c < FW; c++) { const int from = 2 * CX - 1 - c; if (from >= 0 && from < FW) t.px[r][c] = s.px[r][from]; }
				s = t;
			}
			if (!add) { *f = s; w += 2; break; }
			const int n = w[4];
			w += 5;
			for (int k = 0; k < (n ? n : FH); k++) {
				const int h = n ? w[3 * k] : FEET - 1 - k, x0 = n ? w[3 * k + 1] : -CX, x1 = n ? w[3 * k + 2] : FW - CX - 1;
				for (int x = x0; x <= x1; x++) {
					const uint8_t pen = f_get(&s, x, h);
					if (pen && !((how & 2) && f_get(f, x + dx, h + dh))) f_put(f, x + dx, h + dh, pen);
				}
			}
			w += 3 * n;
			break;
		}
		case 2:
			for (int n = *w++; n > 0; n--, w += 3) for (int x = w[1]; x <= w[2]; x++) f_put(f, x, w[0], 0);
			break;
		case 4: crescent(f, w); w += 13; break;
		case 5:
			for (int j = 0; j < w[6]; j++) {
				const double rx = w[2] - w[7] * j, ry = w[3] - w[7] * j, sweep = w[5] * (1 - 0.07 * j);
				if (rx < 2 || ry < 2) break;
				const int n = (int)(fabs(sweep) * (rx > ry ? rx : ry) * 3.14159265358979 / 180 * 1.6) + 2;
				int lx = 9999, lh = 9999;
				for (int k = 0; k <= n; k++) {
					const double u = (double)k / n, a = (w[4] + sweep * u) * 3.14159265358979 / 180;
					const int x = w[0] + (int)floor(cos(a) * rx + 0.5), h = w[1] + (int)floor(sin(a) * ry + 0.5);
					if (x != lx || h != lh) pen_dot(f, x, h, &w[8], (float)(1 - u), w[12] != 0);
					lx = x; lh = h;
				}
			}
			w += 13;
			break;
		case 6: {
			const int dx = abs(w[2] - w[0]), dh = abs(w[3] - w[1]), n = dx > dh ? dx : dh;
			for (int k = 0; k <= n; k++) {
				const double u = n ? (double)k / n : 0;
				pen_dot(f, w[0] + (int)floor((w[2] - w[0]) * u + 0.5), w[1] + (int)floor((w[3] - w[1]) * u + 0.5), &w[4], (float)u, w[8] != 0);
			}
			w += 9;
			break;
		}
		case 7: f_put(f, w[0], w[1], (uint8_t)w[2]); w += 3; break;
		case 8: strip_shadow(f, shade); break;
		default: return;
		}
	}
}

/* one step's picture as a body: the character's own, drawn as the step says. One that is drawn off the floor
 * at any time has the game's shadow taken out of it and stands with its lowest dot on the floor line. */
static int step_body(M92 *m, const uint8_t *rom, const Step *st, unsigned stand, const Ramp *ramp, uint8_t shade, int *left, int *right)
{
	static Frame a, b;
	const bool lifted = st->lift0 > 0 || st->lift1 > 0;
	memset(&a, 0, sizeof(a));
	if (st->pic) build_picture(m, rom, &put_together[st->pic - 1], shade, &a);
	else render_def(m, rom, st->def == 1 ? stand : st->def, &a);
	int x0, x1, h0, h1;
	if (!f_bbox(&a, &x0, &x1, &h0, &h1) || x1 - x0 > 170 || h1 - h0 > 150) return -1;
	if (lifted) strip_shadow(&a, shade);
	if (st->tall != 100) { stretch(&a, &b, (float)st->tall / 100.0f, 0); a = b; }
	if (st->lean) { lean(&a, &b, (float)st->lean / 100.0f); a = b; }
	if (lifted) { set_down(&a, &b, 0); a = b; }
	if (!f_bbox(&a, &x0, &x1, &h0, &h1)) return -1;
	*left = x0;
	*right = x1;
	const int h = h1 - h0 + 1;
	switch (st->fx) {
	case FX_SWISH: swish(&a, x0, h, h0, 0, ramp); break;
	case FX_SWISH2: swish(&a, x0, h, h0, 1, ramp); break;
	case FX_RISE: rising(&a, x0, x1, h0 - 3, ramp); break;
	case FX_FALL: falling(&a, x0, x1, h1 + 2, ramp); break;
	case FX_SHOCK: shock(&a, (x1 - x0) / 2 + 20, false, ramp); break;
	case FX_SHOCK_BIG: shock(&a, (x1 - x0) / 2 + 30, true, ramp); break;
	case FX_DUST: dust(&a, x0, ramp); break;
	case FX_ARC_UP: path(&a, x0, x1, h0, h1, 1, ramp); break;
	case FX_ARC_DOWN: path(&a, x0, x1, h0, h1, -1, ramp); break;
	case FX_ARC_LOW: path(&a, x0, x1, h0, h1, 0, ramp); break;
	case FX_SWING: swing(&a, x0, x1, h, 0, ramp); break;
	default: break;
	}
	return emit_body(m, &a);
}

/* the shadow under a figure off the floor: three widths of it, each a body */
static int shadow_body(M92 *m, int half, uint8_t shade)
{
	static Frame f;
	memset(&f, 0, sizeof(f));
	for (int h = -3; h <= 0; h++) {
		const int w = (h == -3 || h == 0) ? half - 4 : half;
		for (int x = -w; x <= w; x++) f_put(&f, x, h, shade);
	}
	return emit_body(m, &f);
}

unsigned plus_art_build(M92 *m, uint8_t *p, const uint8_t *rom, unsigned at, unsigned limit, const uint16_t heavy[5], const uint16_t flurry[5], bool super)
{
	call_rom = rom;
	static const uint32_t palette_at[5] = { 0x25963, 0x25fe3, 0x26063, 0x25983, 0x25b23 };   /* the five's colours, in the program */
	/* the copy of the players' script segment the new scripts live in (see plus_art.h): the game's own bytes,
	 * and ours over a part of it no player's script, box or table is in */
	memcpy(&p[ALT_BASE], &rom[PLAYER_SEG], 0x10000);
	Out o = { p, PLUS_ART_FROM, ALT_TO, false }, more = { p, ALT_MORE, ALT_MORE_TO, false };
	unsigned box_at = at;   /* the boxes: in the free end of the real segment, and the same in the copy */
	alloc_reset();
	memset(move_script, 0, sizeof(move_script));
	memset(move_end, 0, sizeof(move_end));
	memset(move_time, 0, sizeof(move_time));
	enum { BOX_S1, BOX_S2, BOX_S3, BOX_SUPER, BOX_U1, BOX_U2, BOX_U3, BOX_D1, BOX_D2, BOX_D3, BOX_NOVA, BOXES };
	unsigned shared_box[BOXES] = { 0 };
	for (int ch = 0; ch < 5; ch++) {
		Ramp ramp;
		ramp_of(rom, palette_at[ch], &ramp);
		dump_character = ch;
		dump_count = 0;
		const uint32_t req = far_at(rom, REQUEST_LISTS + 4u * (unsigned)ch);
		if (req < PLAYER_SEG || req >= PLAYER_SEG + 0x10000) continue;
		const unsigned stand = rd16(rom, req + 6), special = rd16(rom, req + 10);
		/* the character's own pictures that the moves are made of: standing, its jumping attack, its diving
		 * attack, and the roll it comes back into the game with (where the script it is first given jumps to) */
		static Pic sp[6], kp[16], dp[16], rp[16], lp[8], hp[16];
		uint8_t snd_x = 0, snd_kick = 0, snd_dive = 0, snd_roll = 0, snd_heavy = 0;
		uint16_t committed = 0, tbl_x = 0;
		const int n_stand = script_pics(m, rom, stand, sp, 4, &snd_x, &tbl_x);
		const int n_heavy = heavy[ch] ? script_pics(m, rom, heavy[ch], hp, 16, &snd_heavy, &committed) : 0;
		const unsigned s_kick = find_named(rom, ch, "JAT1"), s_dive = find_named(rom, ch, "JAT2"), s_jab = find_named(rom, ch, "SUB1");
		const int n_kick = s_kick ? script_pics(m, rom, s_kick, kp, 16, &snd_kick, &tbl_x) : 0;
		const int n_dive = s_dive ? script_pics(m, rom, s_dive, dp, 16, &snd_dive, &tbl_x) : 0;
		const int n_jab = s_jab ? script_pics(m, rom, s_jab, lp, 8, &snd_x, &tbl_x) : 0;
		const uint32_t spawn = PLAYER_SEG + stand - 0x25;
		const unsigned s_roll = stand >= 0x25 && rom[spawn + 0x1e] == 0xff && rd16(rom, spawn + 0x1f) == 0xffff && rd16(rom, spawn + 0x23) == 0x3040 ? rd16(rom, spawn + 0x21) : 0;
		const int n_roll = s_roll ? script_pics(m, rom, s_roll, rp, 16, &snd_roll, &tbl_x) : 0;
		(void)flurry;
		if (!n_stand || !committed) continue;
		const unsigned hurt = sp[0].hurt;
		unsigned light_attack = 0, heavy_attack = 0;
		for (int i = n_jab - 1; i >= 0; i--) if (lp[i].attack) light_attack = lp[i].attack;
		for (int i = n_heavy - 1; i >= 0; i--) if (hp[i].attack) heavy_attack = hp[i].attack;   /* (the strike itself: the first that hits) */
		if (!heavy_attack) heavy_attack = light_attack;
		if (!light_attack) light_attack = heavy_attack;
		/* The list of attacks, copied where it can be changed, and the new ones put in it at numbers the
		 * character does not use (none of the five goes over 22). They have to be under 64: the game works out
		 * an attack's place in the list in a byte (its number times four), so 64 would be read as 0. A new one
		 * is a box of ours, and what it does to who it hits is as an attack of the game's does: the heavy as
		 * the combo's first hit (it staggers), the smash as the strike that ends things (it floors) */
		const uint32_t old_list = far_at(rom, ATTACK_LISTS + 4u * (unsigned)ch);
		const uint32_t new_list = 0x20400u + 0xbc80u + 0x180u * (unsigned)ch;
		memcpy(&p[new_list], &rom[old_list], 64 * 4);
		static const int16_t boxes[BOXES][6] = {
			{ -18, 80, -14, 28, 6, 70 },         /* ahead, at the body (and a little behind: one too close is passed) */
			{ -26, 100, -16, 32, 0, 60 },        /* ahead and round the feet, low */
			{ -14, 100, -16, 32, 2, 80 },        /* a long way ahead */
			{ -340, 680, -64, 128, 0, 160 },     /* the whole screen */
			{ -14, 84, -16, 32, 0, 130 },        /* the rising blow: ahead, from the floor to well over the head */
			{ -24, 96, -18, 36, 16, 140 },       /* in the air */
			{ -24, 96, -18, 36, 0, 140 },        /* down from the air to the floor */
			{ -12, 94, -16, 32, 0, 44 },         /* the sweep: low, ahead */
			{ -18, 92, -18, 36, 0, 54 },         /* down on who lies there */
			{ -12, 100, -16, 32, 0, 70 },        /* the lift */
			{ -40, 150, -26, 52, 0, 120 },       /* the Super: a long way ahead, and round the player */
		};
		unsigned box_idx[BOXES];
		for (int b = 0; b < (super ? BOXES : BOX_NOVA); b++) {
			if (!shared_box[b] && box_at + 12 <= limit) {   /* (the same for the five: written once) */
				shared_box[b] = box_at;
				for (int k = 0; k < 6; k++) {
					wr16(p, PLAYER_SEG + box_at, (unsigned)boxes[b][k] & 0xffff);
					wr16(p, ALT_BASE + box_at, (unsigned)boxes[b][k] & 0xffff);
					box_at += 2;
				}
			}
			uint8_t *e = &p[new_list + 4u * (unsigned)(PLUS_ART_FIRST_ATTACK + b)];
			wr16(e, 0, shared_box[b]);
			e[2] = rom[old_list + 4 * light_attack + 2];
			e[3] = rom[old_list + 4 * light_attack + 3];
			box_idx[b] = (unsigned)(PLUS_ART_FIRST_ATTACK + b);
		}
		/* ---- the roll: the game's own pictures of it (with what it draws round them), its own box; along
		 * the floor, and not to be hit while it goes ---- */
		{
			uint16_t d[8];
			unsigned nd = 0, attack = 0, rhurt = hurt;
			for (int i = 0; i < n_roll && nd < 8; i++)
				if (rp[i].attack) { d[nd++] = rp[i].def; attack = rp[i].attack; rhurt = rp[i].hurt; }
			if (nd >= 1) {   /* (three of the five come back flying, in one picture: that, held) */
				const unsigned start = o.at;
				o_name(&o, "ROLL  ");
				o_setb(&o, 0x4e, 0xb1);
				o_setw(&o, 0x44, committed);
				o_sound(&o, snd_roll ? snd_roll : snd_heavy);
				const unsigned again = o.at;
				o_call(&o, NEW_HIT);
				for (unsigned i = 0; i < nd; i++) o_pic(&o, ch, 0x0300, true, rhurt, attack, d[i], 3);
				o_loop(&o, 18 / nd ? 18 / nd : 1, again);
				o_setb(&o, 0x59, 0);
				o_jump(&o, stand);
				if (!o.full) { move_script[ch][NEWMOVE_ROLL] = (uint16_t)start; move_end[ch][NEWMOVE_ROLL] = (uint16_t)o.at; move_time[ch][NEWMOVE_ROLL] = (PlusMoveTime){ 0, 255, 255, 0 }; }
			}
		}
		/* ---- the nine hits: by the character's steps. How a blow is shown (as the fighting games of the time draw
		 * one): drawn back first, then the blow itself with the path it took, the blow held, and back. ---- */
		{
			static const char names[NEWMOVE_HITS + 2][7] = { "STRNG1", "STRNG2", "LAUNCH", "AIR 1 ", "AIR 2 ", "AIR 3 ", "LOW 1 ", "LOW 2 ", "LOW 3 ", "SUPER ", "SUPER8" };
			/* (what a hit takes is by the state it is done in: the lighter as the combo's second, the heavier as its third) */
			static const uint8_t states[NEWMOVE_HITS + 2] = { 0xa4, 0xa6, 0xb2, 0xa4, 0xa4, 0xa6, 0xa4, 0xa4, 0xa6, 0xa4, 0xa4 };   /* (the Super's is set in plus.c) */
			static const uint8_t box_of[NEWMOVE_HITS + 2] = { BOX_S1, BOX_S2, BOX_S3, BOX_U1, BOX_U2, BOX_U3, BOX_D1, BOX_D2, BOX_D3, BOX_NOVA, BOX_NOVA };
			const uint8_t shade = shadow_pen_of(rom, palette_at[ch]);
			const int shadows[3] = { shadow_body(m, 10, shade), shadow_body(m, 15, shade), shadow_body(m, 21, shade) };
			for (int which = 0; which < NEWMOVE_HITS + (super ? 2 : 0); which++) {
				const int move = which < NEWMOVE_HITS ? which : which == NEWMOVE_HITS ? NEWMOVE_SUPER : NEWMOVE_SUPER8, most = super ? NEW_STEPS : 8;
				const Step *steps = super ? new_recipes[ch][which] : recipes[ch][which];
				int n = 0;
				while (n < most && steps[n].def) n++;
				if (!n) continue;
				const bool is_super = which >= NEWMOVE_HITS;
				if (which > NEWMOVE_HITS) { const Out was = o; o = more; more = was; }
				const unsigned start = o.at, box = box_idx[box_of[which]], mark_tiles = tile_next;
				const uint8_t sound = is_super || move == NEWMOVE_S3 || move == NEWMOVE_U1 || move == NEWMOVE_D3 ? snd_heavy :
					move == NEWMOVE_S2 || move == NEWMOVE_U3 || move == NEWMOVE_D2 ? (snd_dive ? snd_dive : snd_heavy) : (snd_kick ? snd_kick : snd_heavy);
				o_name(&o, names[which]);
				o_setb(&o, 0x4e, states[which]);
				o_setw(&o, 0x44, committed);
				o_call(&o, NEW_HIT);
				o_sound(&o, sound);
				int frame = 0, box_first = 0, box_last = 0, hold_first = 0, hold_last = 0, new_last = 0;
				bool ok = true;
				for (int i = 0; i < n && ok; i++) {
					const Step *st = &steps[i];
					int x0 = 0, x1 = 0;
					const bool lifted = st->lift0 > 0 || st->lift1 > 0;
					const bool as_is = super && !lifted && !st->pic && st->fx == FX_NONE && st->tall == 100 && !st->lean;   /* (the ROM's own picture: nothing to make) */
					const int body = as_is ? -1 : step_body(m, rom, st, sp[0].def, &ramp, shade, &x0, &x1);
					/* one that goes up or comes down: a picture every two ticks, each a little further along */
					const int parts = lifted && st->lift0 != st->lift1 ? (st->ticks + 1) / 2 : 1;
					if (st->flags & ST_NEW) new_last = frame + 1;
					if (st->flags & ST_NEW) { o_call(&o, NEW_HIT); if (is_super) o_sound(&o, sound); }
					for (int k = 0; k < parts && ok; k++) {
						float u = ((float)k + 0.5f) / (float)parts;
						if (st->ease == 1) u = 1.0f - (1.0f - u) * (1.0f - u);
						else if (st->ease == 2) u = u * u;
						const int lift = parts > 1 ? (int)lroundf((float)st->lift0 + (float)(st->lift1 - st->lift0) * u) : st->lift0;
						const int half = (x1 - x0) / 2 - lift / 6, under = !lifted || lift < 6 ? -1 : shadows[half < 12 ? 0 : half < 18 ? 1 : 2];
						const uint16_t d = as_is ? st->def : emit_placed(p, body, lifted ? lift : 0, under, (x0 + x1) / 2);
						const int ticks = parts > 1 ? (k == parts - 1 ? st->ticks - 2 * (parts - 1) : 2) : st->ticks;
						ok = d != 0;
						o_pic(&o, ch, st->vx, which > NEWMOVE_HITS, hurt, (st->flags & ST_BOX) ? box : 0, d, (unsigned)ticks);
					}
					if (st->flags & ST_BOX) { if (!box_first) box_first = frame + 1; box_last = frame + st->ticks; }
					if (st->flags & ST_HOLD) { if (!hold_first) hold_first = frame + 1; hold_last = frame + st->ticks; }
					frame += st->ticks;
				}
				o_setb(&o, 0x59, 0);
				o_jump(&o, stand);
				if (!ok || o.full || !box_first) { if (!o.full) o.at = start; (void)mark_tiles; goto next_move; }
				move_script[ch][move] = (uint16_t)start;
				move_end[ch][move] = (uint16_t)o.at;
				PlusMoveTime *t = &move_time[ch][move];
				t->from = (uint8_t)(box_first > 2 ? box_first - 2 : 1);
				t->to = (uint8_t)box_last;
				t->seen = (uint8_t)(hold_first && hold_first > box_first + 2 ? hold_first : box_first + 3);
				/* (in the air the next must begin before the fall does; on the floor, any time before the move is over) */
				t->until = (uint8_t)((move == NEWMOVE_U1 || move == NEWMOVE_U2) && hold_last ? hold_last : 255);
				t->last = (uint8_t)(new_last > 2 ? new_last - 2 : 1);
			next_move:
				if (which > NEWMOVE_HITS) { const Out was = o; o = more; more = was; }
			}
		}
		/* ---- the clearing of the place round one: the game's special attack, as it is ---- */
		move_script[ch][NEWMOVE_CLEAR] = (uint16_t)special;
		/* the character's attacks are read from the longer list from now on */
		wr16(p, ATTACK_LISTS + 4u * (unsigned)ch, 0xbc80u + 0x180u * (unsigned)ch);
		wr16(p, ATTACK_LISTS + 4u * (unsigned)ch + 2, 0x2040);
		if (getenv("HOOK_PLUS_DEBUG"))
		{
			fprintf(stderr, "plus art: character %d: kick %04x (%d pictures), dive %04x (%d), strike %04x (%d), roll %04x (%d); attacks as %u and %u; tiles to %04x, script space to %04x and %04x, definitions to %04x %04x %04x, %d bodies; scripts",
				ch, s_kick, n_kick, s_dive, n_dive, heavy[ch], n_heavy, s_roll, n_roll, light_attack, heavy_attack, tile_next, o.at, more.at,
				def_area[0].next, def_area[1].next, def_area[2].next, nbodies);
			for (int k = 0; k < NEWMOVE_COUNT; k++) fprintf(stderr, " %04x", move_script[ch][k]);
			fprintf(stderr, "; times");
			for (int k = 0; k < NEWMOVE_HITS; k++) fprintf(stderr, " %u-%u/%u-%u", move_time[ch][k].from, move_time[ch][k].to, move_time[ch][k].seen, move_time[ch][k].until);
			fprintf(stderr, "\n");
		}
	}
	return box_at;
}
