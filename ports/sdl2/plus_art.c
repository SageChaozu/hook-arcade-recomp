/*
 * plus_art.c - Plus's new moves: their pictures, their boxes and their scripts.
 *
 * None of it is stored here. When a Plus game with the new moves begins, each
 * of the five characters' own pictures are read from the player's ROM set
 * (through the sprite definitions the game draws them from) and new ones are
 * made of them: turned, squeezed, stretched, lifted off the floor, with
 * lines of movement drawn round them as the game draws its own (thin, from
 * white down through the character's greys). The new
 * pictures go into sprite tiles the game does not use, new sprite definitions
 * into free program ROM, the boxes that hit into the free end of the players'
 * script segment, and the scripts that show them into a copy of that segment
 * (there is no room for them in it: see plus_art.h). All of it is in the private
 * copies Plus plays from; the ROM set is not changed.
 *
 * The moves (light is the game's own attack and its combo; see plus.c for how they follow one another):
 *   the heavy  a hop forward and a kick: the character's jumping attack's picture, lifted, between two
 *              made of its standing one (down before, down after), a swing drawn before it
 *   the smash  up and down on them: the diving attack's picture, lines above it as it falls, the shock
 *              along the floor as it lands
 *   the air    three hits fought above the floor (rising, in the air, and down), and three low ones (a sweep, a
 *   and the    blow on who lies there, one that lifts them again): each of the five has its own, made of its own
 *   ground     pictures by a list of steps (see `recipes`): which picture, how high it is drawn, the lines round it
 *   the roll   the roll a player comes back into the game with: the game's own pictures and box
 *   the clear  the desperation move: nothing of ours, the game's script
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
#include "plus_art.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>

/* ---- a picture being made: pens, with the centre line and the feet at fixed places ------------------ */
#define FW 208
#define FH 192
#define CX 104          /* the column of the centre line */
#define FEET 168        /* the row under the feet: height h above them is row FEET - 1 - h */
typedef struct { uint8_t px[FH][FW]; } Frame;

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
				const uint8_t *t = m92_sprite_tile(m, (code + 8u * (unsigned)col + (unsigned)(fy ? r : rows - 1 - r)) & 0x7fff);
				const int tx = xoff + 16 * (fx ? cols - 1 - col : col), base = yoff + 16 * r;
				for (int py = 0; py < 16; py++)
					for (int px = 0; px < 16; px++) {
						uint8_t pen = t[(fy ? 15 - py : py) * 16 + (fx ? 15 - px : px)];
						if (pen) f_put(f, tx + px, base + 15 - py, pen);
					}
			}
		if (cols > 1) { i += cols - 1; a += 8u * (unsigned)(cols - 1); }   /* (the board skips as many list entries) */
	}
}

/* ---- making new pictures of old ---------------------------------------------------------------------- */
/* squeezed across (k from -1 to 1: below 0 it is mirrored), about the centre line */
static void squeeze(const Frame *s, Frame *d, float k)
{
	memset(d, 0, sizeof(*d));
	float a = fabsf(k) < 0.14f ? 0.14f : fabsf(k);
	for (int h = -8; h < 150; h++)
		for (int x = -100; x < 100; x++) {
			int sx = (int)floorf((x + 0.5f) / a);
			if (k < 0) sx = -1 - sx;
			uint8_t pen = f_get(s, sx, h);
			if (pen) f_put(d, x, h, pen);
		}
}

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

/* turned by `deg` (anticlockwise) about the middle of what is drawn, its middle then put at (cx, ch) */
static void turn(const Frame *s, Frame *d, float deg, int cx, int ch)
{
	int x0, x1, h0, h1;
	memset(d, 0, sizeof(*d));
	if (!f_bbox(s, &x0, &x1, &h0, &h1)) return;
	const float mx = (x0 + x1 + 1) / 2.0f, mh = (h0 + h1 + 1) / 2.0f, r = deg * 3.14159265f / 180, cs = cosf(r), sn = sinf(r);
	for (int h = ch - 90; h < ch + 90; h++)
		for (int x = cx - 90; x < cx + 90; x++) {
			const float dx = x + 0.5f - cx, dh = h + 0.5f - ch;
			/* back to the old picture */
			const float ox = dx * cs + dh * sn + mx, oh = -dx * sn + dh * cs + mh;
			uint8_t pen = f_get(s, (int)floorf(ox), (int)floorf(oh));
			if (pen) f_put(d, x, h, pen);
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
 * picture drawn higher than it was made for has that taken out, and one put on the floor under it. */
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
			while (x + n < 100 && f_get(f, x + n, h) == pen) n++;
			if (n >= 5) for (int k = 0; k < n; k++) f_put(f, x + k, h, 0);
			x += n ? n : 1;
		}
}
static void cast_shadow(Frame *f, int x0, int x1, int lift, uint8_t pen)
{
	const int cx = (x0 + x1) / 2;
	int half = (x1 - x0) / 2 - lift / 6;
	if (half > 22) half = 22;
	if (half < 7) half = 7;
	for (int h = -3; h <= 0; h++) {
		const int w = (h == -3 || h == 0) ? half - 4 : half;
		for (int x = cx - w; x <= cx + w; x++) if (!f_get(f, x, h)) f_put(f, x, h, pen);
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
static struct { uint32_t hash; uint16_t def; } made[512];
static int nmade;

static void alloc_reset(void)
{
	tile_next = TILE_FIRST;
	/* free program ROM (0xFF), as offsets in the definitions' two segments */
	def_area[0].base = 0x60400; def_area[0].next = 0xd6a0; def_area[0].end = 0xfff0; def_area[0].odd = 0;
	def_area[1].base = 0x70400; def_area[1].next = 0x8dc0; def_area[1].end = 0xabf0; def_area[1].odd = 1;
	def_area[2].base = 0x70400; def_area[2].next = 0xdc00; def_area[2].end = 0xfbe0; def_area[2].odd = 1;
	nmade = 0;
}

/* a frame as tiles and a definition; 0: no room (or nothing in it) */
static int dump_character, dump_count;   /* debug (HOOK_PLUS_ART_DUMP=dir): each picture made, as its pens */

static uint16_t emit_frame(M92 *m, uint8_t *p, const Frame *f)
{
	int x0, x1, h0, h1;
	if (!f_bbox(f, &x0, &x1, &h0, &h1)) return 0;
	if (getenv("HOOK_PLUS_ART_DUMP")) {
		char path[700];
		snprintf(path, sizeof(path), "%s/frame_%d_%02d.bin", getenv("HOOK_PLUS_ART_DUMP"), dump_character, dump_count++);
		FILE *df = fopen(path, "wb");
		if (df) { fwrite(f->px, 1, sizeof(f->px), df); fclose(df); }
	}
	uint32_t hash = 2166136261u;
	for (int r = 0; r < FH; r++) for (int c = 0; c < FW; c++) hash = (hash ^ f->px[r][c]) * 16777619u;
	for (int i = 0; i < nmade; i++) if (made[i].hash == hash) return made[i].def;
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
			if (tile_next + (unsigned)tiles > TILE_END) { tile_next = tile_start; return 0; }
			const unsigned first = tile_next;
			tile_next += (unsigned)tiles;
			const int top = run_lo + 16 * tiles;   /* the height just above the run */
			for (int t = 0; t < tiles; t++) {
				uint8_t pens[256];
				for (int py = 0; py < 16; py++)
					for (int px = 0; px < 16; px++) {
						const int h = top - 1 - (t * 16 + py);
						pens[py * 16 + px] = h <= run_hi ? f_get(f, sx + px, h) : 0;   /* (what is over the run is the next run's) */
					}
				m92_sprite_tile_put(m, first + (unsigned)t, pens);
			}
			for (int t = 0; t < tiles; ) {
				int rows = tiles - t >= 8 ? 8 : tiles - t >= 4 ? 4 : tiles - t >= 2 ? 2 : 1;
				if (nent >= 255) { tile_next = tile_start; return 0; }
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
	const unsigned need = 2 + 8u * (unsigned)nent;
	for (int a = 0; a < 3; a++) {
		if (def_area[a].next + need > def_area[a].end) continue;
		const unsigned at = def_area[a].next;
		def_area[a].next += (need + 1) & ~1u;
		uint8_t *d = &p[def_area[a].base + at];
		d[0] = d[1] = (uint8_t)nent;   /* (the count is read at the even or the odd address, by the segment) */
		memcpy(d + 2, ent, 8u * (unsigned)nent);
		const uint16_t def = (uint16_t)(at | (unsigned)def_area[a].odd);
		if (nmade < 512) { made[nmade].hash = hash; made[nmade].def = def; nmade++; }
		return def;
	}
	tile_next = tile_start;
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
#define ALT_TO 0xe600u       /* (from PLUS_ART_FROM to here the real segment holds the scripts of things to pick up) */
typedef struct { uint8_t *p; unsigned at, limit; bool full; } Out;
static void o8(Out *o, unsigned v) { if (o->at + 1 > o->limit) { o->full = true; return; } o->p[ALT_BASE + o->at++] = (uint8_t)v; }
static void o16(Out *o, unsigned v) { o8(o, v & 0xff); o8(o, v >> 8); }
static void o_name(Out *o, const char *six) { o8(o, 0xfb); for (int i = 0; i < 6; i++) o8(o, (unsigned char)six[i]); }
static void o_setb(Out *o, unsigned field, unsigned v) { o8(o, 0xfd); o16(o, field); o8(o, v); }
static void o_setw(Out *o, unsigned field, unsigned v) { o8(o, 0xfe); o16(o, field); o16(o, v); }
static void o_call(Out *o, unsigned off) { o8(o, 0xfc); o16(o, off); o16(o, 0x0040); }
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
typedef struct { uint16_t def; int8_t lift, lean; int16_t turn; uint8_t tall, fx, ticks; int16_t vx; uint8_t flags; } Step;
enum { FX_NONE, FX_SWISH, FX_SWISH2, FX_RISE, FX_FALL, FX_SHOCK, FX_SHOCK_BIG, FX_DUST, FX_ARC_UP, FX_ARC_DOWN, FX_ARC_LOW };
#define ST_BOX 1       /* the move's box is out */
#define ST_NEW 2       /* a new attack begins with this picture: it can hit who the move has hit already */
#define ST_HOLD 4      /* the next hit may begin during this picture */
/* (made by a script from each character's pictures by number: the definition each is drawn from, how high it is
 * drawn, how it leans, turns and is squashed, the lines round it, its ticks, its speed forward, its flags) */
static const Step recipes[5][6][8] = {
	{
		{ { 0x8c05, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x8c2f, 12, 0, 0, 100, FX_RISE, 2, 0x100, ST_BOX },
		  { 0x8c59, 28, 0, 0, 100, FX_RISE, 2, 0x080, ST_BOX },
		  { 0x8c59, 44, 0, 0, 100, FX_NONE, 3, 0x000, ST_BOX },
		  { 0x6c86, 46, 0, 0, 100, FX_NONE, 9, 0x000, ST_HOLD },
		  { 0x8af3, 22, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x703e, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* U1 */
		{ { 0x6b68, 46, 0, 0, 100, FX_NONE, 2, 0x000, 0 },
		  { 0x6afc, 48, 0, 0, 100, FX_SWISH, 4, 0x080, ST_BOX },
		  { 0x6c86, 46, 0, 0, 100, FX_NONE, 2, 0x000, ST_BOX },
		  { 0x66a0, 46, 0, 0, 100, FX_NONE, 5, 0x000, ST_NEW | ST_BOX },
		  { 0x6c86, 46, 0, 0, 100, FX_NONE, 8, 0x000, ST_HOLD },
		  { 0x8af3, 22, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x703e, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* U2 */
		{ { 0x6b68, 52, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x6b92, 30, 0, 0, 100, FX_FALL, 2, 0x100, ST_BOX },
		  { 0x6b92, 10, 0, 0, 100, FX_FALL, 2, 0x080, ST_BOX },
		  { 0x8c05, 0, 0, 0, 100, FX_SHOCK, 6, 0x000, ST_BOX },
		  { 0x703e, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* U3 */
		{ { 0x703e, 0, 0, 0, 100, FX_NONE, 2, 0x000, 0 },
		  { 0x68f6, 0, 0, 0, 100, FX_SWISH, 4, 0x1c0, ST_BOX },
		  { 0x68f6, 0, 6, 0, 100, FX_NONE, 5, 0x000, ST_BOX | ST_HOLD },
		  { 0x703e, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 } },   /* D1 */
		{ { 0x6486, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x8a0d, 0, 10, 0, 100, FX_NONE, 2, 0x080, ST_BOX },
		  { 0x6e9e, 0, 0, 0, 100, FX_SHOCK, 7, 0x000, ST_BOX | ST_HOLD },
		  { 0x703e, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 } },   /* D2 */
		{ { 0x703e, 0, 0, 0, 100, FX_NONE, 2, 0x000, 0 },
		  { 0x6afc, 1, 0, 0, 100, FX_DUST, 3, 0x300, ST_BOX },
		  { 0x6afc, 1, -6, 0, 100, FX_DUST, 5, 0x200, ST_BOX | ST_HOLD },
		  { 0x69c6, 2, 0, 0, 100, FX_NONE, 3, 0x080, 0 },
		  { 0x703e, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 } },   /* D3 */
	},
	{
		{ { 0x583a, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x5864, 10, 0, 0, 100, FX_NONE, 2, 0x100, ST_BOX },
		  { 0x588e, 26, 0, 0, 100, FX_RISE, 2, 0x080, ST_BOX },
		  { 0x588e, 44, 0, 0, 100, FX_NONE, 3, 0x000, ST_BOX },
		  { 0x5bfc, 46, 0, 0, 100, FX_NONE, 9, 0x000, ST_HOLD },
		  { 0x2dab, 22, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x55de, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* U1 */
		{ { 0x2dab, 46, 0, 0, 100, FX_NONE, 2, 0x000, 0 },
		  { 0x566e, 46, 0, 0, 100, FX_NONE, 4, 0x000, ST_BOX },
		  { 0x5bfc, 46, 0, 0, 100, FX_NONE, 2, 0x000, ST_BOX },
		  { 0x576a, 46, 0, 0, 100, FX_NONE, 5, 0x000, ST_NEW | ST_BOX },
		  { 0x5bfc, 46, 0, 0, 100, FX_NONE, 8, 0x000, ST_HOLD },
		  { 0x2dab, 22, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x55de, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* U2 */
		{ { 0x2e19, 52, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x5690, 30, 0, 0, 100, FX_FALL, 2, 0x100, ST_BOX },
		  { 0x5690, 10, 0, 0, 100, FX_FALL, 2, 0x080, ST_BOX },
		  { 0x5c9c, 0, 0, 0, 100, FX_SHOCK, 6, 0x000, ST_BOX },
		  { 0x56b2, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* U3 */
		{ { 0x55de, 0, 0, 0, 100, FX_NONE, 2, 0x000, 0 },
		  { 0x5dec, 0, 0, 0, 100, FX_DUST, 3, 0x280, ST_BOX },
		  { 0x5dec, 0, -5, 0, 100, FX_DUST, 5, 0x100, ST_BOX | ST_HOLD },
		  { 0x56b2, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 } },   /* D1 */
		{ { 0x56fe, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x5810, 0, 8, 0, 100, FX_NONE, 2, 0x080, ST_BOX },
		  { 0x5e40, 0, 0, 0, 100, FX_SHOCK, 7, 0x000, ST_BOX | ST_HOLD },
		  { 0x56b2, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 } },   /* D2 */
		{ { 0x82d6, 0, 0, 0, 100, FX_NONE, 2, 0x200, 0 },
		  { 0x59c4, 0, 0, 0, 100, FX_NONE, 2, 0x100, ST_BOX },
		  { 0x59ee, 0, 0, 0, 100, FX_ARC_UP, 6, 0x000, ST_BOX | ST_HOLD },
		  { 0x5992, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x5968, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* D3 */
	},
	{
		{ { 0x9032, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x8fcc, 0, 0, 0, 100, FX_NONE, 2, 0x100, ST_BOX },
		  { 0x96a4, 20, 0, 0, 100, FX_RISE, 2, 0x080, ST_BOX },
		  { 0x96a4, 42, 0, 0, 100, FX_NONE, 3, 0x000, ST_BOX },
		  { 0x9636, 46, 0, 0, 100, FX_NONE, 9, 0x000, ST_HOLD },
		  { 0x974c, 22, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x9776, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* U1 */
		{ { 0x953a, 46, 0, 0, 100, FX_NONE, 2, 0x000, 0 },
		  { 0x95b0, 46, 0, 0, 100, FX_NONE, 2, 0x000, ST_BOX },
		  { 0x95e2, 46, 0, 0, 100, FX_NONE, 3, 0x000, ST_BOX },
		  { 0x9660, 46, 0, 0, 100, FX_NONE, 2, 0x000, ST_BOX },
		  { 0x967a, 46, 0, 0, 100, FX_SWISH, 5, 0x000, ST_NEW | ST_BOX },
		  { 0x9596, 46, 0, 0, 100, FX_NONE, 8, 0x000, ST_HOLD },
		  { 0x974c, 22, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x9776, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* U2 */
		{ { 0x9636, 52, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x96de, 30, 0, 0, 100, FX_FALL, 2, 0x100, ST_BOX },
		  { 0x9708, 10, 0, 0, 100, FX_FALL, 2, 0x080, ST_BOX },
		  { 0x9776, 0, 0, 0, 100, FX_SHOCK, 6, 0x000, ST_BOX },
		  { 0x9518, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* U3 */
		{ { 0x9018, 0, 0, 0, 100, FX_NONE, 2, 0x000, 0 },
		  { 0x9054, 0, 0, 0, 100, FX_NONE, 3, 0x180, ST_BOX },
		  { 0x8ff6, 0, 0, 0, 100, FX_NONE, 5, 0x080, ST_BOX | ST_HOLD },
		  { 0x9032, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 } },   /* D1 */
		{ { 0x937c, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x9424, 0, 0, 0, 100, FX_NONE, 2, 0x080, 0 },
		  { 0x9456, 0, 0, 0, 100, FX_NONE, 2, 0x000, ST_BOX },
		  { 0x9480, 0, 0, 0, 100, FX_SHOCK, 7, 0x000, ST_BOX | ST_HOLD },
		  { 0x9cf0, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 } },   /* D2 */
		{ { 0x90e4, 0, 0, 0, 100, FX_NONE, 2, 0x000, 0 },
		  { 0x90fe, 0, 0, 0, 100, FX_SWISH, 4, 0x200, ST_BOX },
		  { 0x9128, 0, 0, 0, 100, FX_SWISH2, 6, 0x100, ST_BOX | ST_HOLD },
		  { 0x90c2, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x90e4, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* D3 */
	},
	{
		{ { 0x07dc, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x0b3a, 10, 0, 0, 100, FX_RISE, 2, 0x100, ST_BOX },
		  { 0x0a5c, 26, 0, 0, 100, FX_RISE, 2, 0x080, ST_BOX },
		  { 0x0a5c, 44, 0, 0, 100, FX_NONE, 3, 0x000, ST_BOX },
		  { 0x06ac, 46, 0, 0, 100, FX_NONE, 9, 0x000, ST_HOLD },
		  { 0x0dba, 22, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x0518, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* U1 */
		{ { 0x0dcc, 46, 0, 0, 100, FX_NONE, 2, 0x000, 0 },
		  { 0x0b10, 46, 0, 0, 100, FX_SWISH, 4, 0x080, ST_BOX },
		  { 0x0a90, 46, 0, 0, 100, FX_NONE, 2, 0x000, ST_BOX },
		  { 0x0586, 46, 0, 0, 100, FX_SWISH, 5, 0x000, ST_NEW | ST_BOX },
		  { 0x0dcc, 46, 0, 0, 100, FX_NONE, 8, 0x000, ST_HOLD },
		  { 0x0dba, 22, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x0518, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* U2 */
		{ { 0x0aee, 52, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x054a, 30, 0, 0, 100, FX_FALL, 2, 0x100, ST_BOX },
		  { 0x0acc, 10, 0, 0, 100, FX_FALL, 2, 0x080, ST_BOX },
		  { 0x0518, 0, 0, 0, 100, FX_SHOCK, 6, 0x000, ST_BOX },
		  { 0x04f6, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* U3 */
		{ { 0x04f6, 0, 0, 0, 100, FX_NONE, 2, 0x000, 0 },
		  { 0x0aaa, 1, 0, 0, 100, FX_ARC_LOW, 3, 0x180, ST_BOX },
		  { 0x0aaa, 1, -6, 0, 100, FX_NONE, 5, 0x080, ST_BOX | ST_HOLD },
		  { 0x07dc, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 } },   /* D1 */
		{ { 0x069a, 8, 0, 0, 100, FX_NONE, 3, 0x100, 0 },
		  { 0x084e, 8, 0, 0, 100, FX_FALL, 2, 0x100, ST_BOX },
		  { 0x0870, 1, 0, 0, 100, FX_SHOCK, 7, 0x000, ST_BOX | ST_HOLD },
		  { 0x0936, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 } },   /* D2 */
		{ { 0x05e4, 0, 0, 0, 100, FX_NONE, 2, 0x000, 0 },
		  { 0x0618, 0, 0, 0, 100, FX_NONE, 2, 0x200, ST_BOX },
		  { 0x0654, 0, 0, 0, 100, FX_NONE, 6, 0x100, ST_BOX | ST_HOLD },
		  { 0x05fe, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x05ca, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* D3 */
	},
	{
		{ { 0x7c8c, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x7670, 10, 0, 0, 100, FX_RISE, 2, 0x100, ST_BOX },
		  { 0x7fea, 26, 0, 0, 100, FX_RISE, 2, 0x080, ST_BOX },
		  { 0x76be, 44, 0, 0, 100, FX_NONE, 3, 0x000, ST_BOX },
		  { 0x7818, 46, 0, 0, 100, FX_NONE, 9, 0x000, ST_HOLD },
		  { 0x7e9e, 22, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x75e8, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* U1 */
		{ { 0x7770, 46, 0, 0, 100, FX_NONE, 2, 0x000, 0 },
		  { 0x751c, 46, 0, 0, 100, FX_SWISH, 4, 0x080, ST_BOX },
		  { 0x753e, 46, 0, 0, 100, FX_NONE, 2, 0x000, ST_BOX },
		  { 0x77c4, 48, 0, 0, 100, FX_SWISH, 5, 0x000, ST_NEW | ST_BOX },
		  { 0x7770, 46, 0, 0, 100, FX_NONE, 8, 0x000, ST_HOLD },
		  { 0x7e9e, 22, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x75e8, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* U2 */
		{ { 0x7920, 54, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x75be, 30, 0, 0, 100, FX_FALL, 2, 0x100, ST_BOX },
		  { 0x7842, 10, 0, 0, 100, FX_FALL, 2, 0x080, ST_BOX },
		  { 0x75e8, 0, 0, 0, 100, FX_SHOCK_BIG, 7, 0x000, ST_BOX },
		  { 0x7602, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 } },   /* U3 */
		{ { 0x773e, 0, 0, 0, 100, FX_NONE, 2, 0x100, 0 },
		  { 0x7932, 1, 0, 0, 100, FX_DUST, 3, 0x2c0, ST_BOX },
		  { 0x7932, 1, 0, 0, 100, FX_DUST, 5, 0x100, ST_BOX | ST_HOLD },
		  { 0x74d8, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 } },   /* D1 */
		{ { 0x76fa, 0, 0, 0, 100, FX_NONE, 3, 0x000, 0 },
		  { 0x855f, 0, 12, 0, 100, FX_NONE, 2, 0x080, ST_BOX },
		  { 0x7c6a, 0, 0, 0, 100, FX_SHOCK, 7, 0x000, ST_BOX | ST_HOLD },
		  { 0x7c48, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 } },   /* D2 */
		{ { 0x73c2, 1, 0, 0, 100, FX_NONE, 2, 0x100, 0 },
		  { 0x740e, 1, 0, 0, 100, FX_DUST, 2, 0x240, ST_BOX },
		  { 0x7430, 1, 0, 0, 100, FX_NONE, 2, 0x240, ST_BOX },
		  { 0x7452, 1, 0, 0, 100, FX_DUST, 2, 0x200, ST_BOX },
		  { 0x7484, 1, 0, 0, 100, FX_NONE, 4, 0x100, ST_BOX | ST_HOLD },
		  { 0x7d44, 0, 0, 0, 100, FX_NONE, 4, 0x000, 0 } },   /* D3 */
	},
};

/* one step's picture: the character's own, drawn as the step says */
static uint16_t step_frame(M92 *m, uint8_t *p, const uint8_t *rom, const Step *st, const Ramp *ramp, uint8_t shade)
{
	static Frame a, b;
	memset(&a, 0, sizeof(a));
	render_def(m, rom, st->def, &a);
	int x0, x1, h0, h1;
	if (!f_bbox(&a, &x0, &x1, &h0, &h1) || x1 - x0 > 170 || h1 - h0 > 150) return 0;
	if (st->lift > 0) strip_shadow(&a, shade);
	if (st->tall != 100) { stretch(&a, &b, (float)st->tall / 100.0f, 0); a = b; }
	if (st->lean) { lean(&a, &b, (float)st->lean / 100.0f); a = b; }
	if (st->turn && f_bbox(&a, &x0, &x1, &h0, &h1)) { turn(&a, &b, (float)st->turn, (x0 + x1 + 1) / 2, (h0 + h1 + 1) / 2); a = b; }
	if (st->lift > 0) { set_down(&a, &b, st->lift); a = b; }
	if (!f_bbox(&a, &x0, &x1, &h0, &h1)) return 0;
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
	default: break;
	}
	if (st->lift >= 6) cast_shadow(&a, x0, x1, st->lift, shade);
	return emit_frame(m, p, &a);
}

unsigned plus_art_build(M92 *m, uint8_t *p, const uint8_t *rom, unsigned at, unsigned limit, const uint16_t heavy[5], const uint16_t flurry[5])
{
	static Frame base, f, g;
	static const uint32_t palette_at[5] = { 0x25963, 0x25fe3, 0x26063, 0x25983, 0x25b23 };   /* the five's colours, in the program */
	/* the copy of the players' script segment the new scripts live in (see plus_art.h): the game's own bytes,
	 * and ours over a part of it no player's script, box or table is in */
	memcpy(&p[ALT_BASE], &rom[PLAYER_SEG], 0x10000);
	Out o = { p, PLUS_ART_FROM, ALT_TO, false };
	unsigned box_at = at;   /* the boxes: in the free end of the real segment, and the same in the copy */
	alloc_reset();
	memset(move_script, 0, sizeof(move_script));
	memset(move_end, 0, sizeof(move_end));
	memset(move_time, 0, sizeof(move_time));
	enum { BOX_S1, BOX_S2, BOX_S3, BOX_SUPER, BOX_U1, BOX_U2, BOX_U3, BOX_D1, BOX_D2, BOX_D3, BOXES };
	unsigned shared_box[BOXES] = { 0 };
	for (int ch = 0; ch < 5; ch++) {
		Ramp ramp;
		ramp_of(rom, palette_at[ch], &ramp);
		dump_character = ch;
		dump_count = 0;
		const uint32_t req = far_at(rom, REQUEST_LISTS + 4u * (unsigned)ch);
		if (req < PLAYER_SEG || req >= PLAYER_SEG + 0x10000) continue;
		const unsigned stand = rd16(rom, req + 6), desperate = rd16(rom, req + 10);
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
		int i_kick = 0, i_dive = 0;
		unsigned light_attack = 0, heavy_attack = 0;
		for (int i = n_kick - 1; i >= 0; i--) if (kp[i].attack) i_kick = i;
		for (int i = n_dive - 1; i >= 0; i--) if (dp[i].attack) i_dive = i;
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
		};
		unsigned box_idx[BOXES];
		for (int b = 0; b < BOXES; b++) {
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
		static Frame standf, posef;
		memset(&standf, 0, sizeof(standf));
		render_def(m, rom, sp[0].def, &standf);
		(void)base;

		/* How a blow is shown (as the fighting games of the time draw one): drawn back first, then the
		 * blow itself with the path it took, held a moment, then back to standing. */
		/* ---- S1: down, a hop forward with the jumping attack's picture, down again ---- */
		if (n_kick) {
			const Pic *k = &kp[i_kick];
			uint16_t d[5];
			bool ok = true;
			memset(&posef, 0, sizeof(posef));
			render_def(m, rom, k->def, &posef);
			stretch(&standf, &g, 0.86f, 0); lean(&g, &f, -0.08f);                        ok = ok && (d[0] = emit_frame(m, p, &f)) != 0;
			stretch(&posef, &f, 1.0f, 9);  swish(&f, k->x0, k->h, 9, 0, &ramp);          ok = ok && (d[1] = emit_frame(m, p, &f)) != 0;
			stretch(&posef, &f, 1.0f, 15); swish(&f, k->x0, k->h, 15, 1, &ramp);         ok = ok && (d[2] = emit_frame(m, p, &f)) != 0;
			stretch(&posef, &f, 1.0f, 6);                                                ok = ok && (d[3] = emit_frame(m, p, &f)) != 0;
			stretch(&standf, &f, 0.92f, 0);                                              ok = ok && (d[4] = emit_frame(m, p, &f)) != 0;
			if (ok) {
				const unsigned start = o.at;
				o_name(&o, "STRNG1");
				o_setb(&o, 0x4e, 0xa4);
				o_setw(&o, 0x44, committed);
				o_call(&o, NEW_HIT);
				o_sound(&o, snd_kick ? snd_kick : snd_heavy);
				o_pic(&o, ch, 0, false, hurt, 0, d[0], 2);
				o_pic(&o, ch, 0x0140, false, hurt, box_idx[BOX_S1], d[1], 3);
				o_pic(&o, ch, 0x00c0, false, hurt, box_idx[BOX_S1], d[2], 3);
				o_pic(&o, ch, 0, false, hurt, 0, d[3], 3);
				o_pic(&o, ch, 0, false, hurt, 0, d[4], 3);
				o_setb(&o, 0x59, 0);
				o_jump(&o, stand);
				if (!o.full) { move_script[ch][NEWMOVE_S1] = (uint16_t)start; move_end[ch][NEWMOVE_S1] = (uint16_t)o.at; move_time[ch][NEWMOVE_S1] = (PlusMoveTime){ 1, 8, 7, 255 }; }
			}
		}
		/* ---- S2: up, and down on them with the diving attack's picture ---- */
		if (n_dive) {
			const Pic *k = &dp[i_dive];
			uint16_t d[5];
			bool ok = true;
			memset(&posef, 0, sizeof(posef));
			render_def(m, rom, k->def, &posef);
			stretch(&standf, &f, 1.1f, 6);                                               ok = ok && (d[0] = emit_frame(m, p, &f)) != 0;
			stretch(&posef, &f, 1.0f, 26);                                               ok = ok && (d[1] = emit_frame(m, p, &f)) != 0;
			stretch(&posef, &f, 1.0f, 11); falling(&f, k->x0, k->x1, 11 + k->h + 2, &ramp); ok = ok && (d[2] = emit_frame(m, p, &f)) != 0;
			f = posef; shock(&f, k->w / 2 + 22, false, &ramp);                           ok = ok && (d[3] = emit_frame(m, p, &f)) != 0;
			stretch(&standf, &f, 0.85f, 0);                                              ok = ok && (d[4] = emit_frame(m, p, &f)) != 0;
			if (ok) {
				const unsigned start = o.at;
				o_name(&o, "STRNG2");
				o_setb(&o, 0x4e, 0xa6);
				o_setw(&o, 0x44, committed);
				o_call(&o, NEW_HIT);
				o_sound(&o, snd_dive ? snd_dive : snd_heavy);
				o_pic(&o, ch, 0x0080, false, hurt, 0, d[0], 2);
				o_pic(&o, ch, 0x00c0, false, hurt, 0, d[1], 3);
				o_pic(&o, ch, 0x0080, false, hurt, 0, d[2], 2);
				o_pic(&o, ch, 0, false, hurt, box_idx[BOX_S2], d[3], 6);
				o_pic(&o, ch, 0, false, hurt, 0, d[4], 3);
				o_setb(&o, 0x59, 0);
				o_jump(&o, stand);
				if (!o.full) { move_script[ch][NEWMOVE_S2] = (uint16_t)start; move_end[ch][NEWMOVE_S2] = (uint16_t)o.at; move_time[ch][NEWMOVE_S2] = (PlusMoveTime){ 6, 14, 10, 255 }; }
			}
		}
		/* ---- S3, the launcher: the lunging strike's picture: drawn back, swung through with its path
		 * drawn, held, and back ---- */
		if (n_heavy) {
			int i_strike = 0;
			for (int i = n_heavy - 1; i >= 0; i--) if (hp[i].attack) i_strike = i;
			const Pic *k = &hp[i_strike];
			uint16_t d[5];
			bool ok = true;
			memset(&posef, 0, sizeof(posef));
			render_def(m, rom, k->def, &posef);
			stretch(&standf, &g, 0.93f, 0); lean(&g, &f, -0.2f);                         ok = ok && (d[0] = emit_frame(m, p, &f)) != 0;
			lean(&posef, &f, -0.1f);                                                     ok = ok && (d[1] = emit_frame(m, p, &f)) != 0;
			lean(&posef, &f, 0.1f); swing(&f, k->x0, k->x1, k->h, 0, &ramp);             ok = ok && (d[2] = emit_frame(m, p, &f)) != 0;
			lean(&posef, &f, 0.14f); swing(&f, k->x0, k->x1, k->h, 1, &ramp);            ok = ok && (d[3] = emit_frame(m, p, &f)) != 0;
			stretch(&standf, &f, 0.9f, 0);                                               ok = ok && (d[4] = emit_frame(m, p, &f)) != 0;
			if (ok) {
				const unsigned start = o.at;
				o_name(&o, "LAUNCH");
				o_setb(&o, 0x4e, 0xb2);
				o_setw(&o, 0x44, committed);
				o_call(&o, NEW_HIT);
				o_sound(&o, snd_heavy);
				o_pic(&o, ch, 0, false, hurt, 0, d[0], 4);
				o_pic(&o, ch, 0x0100, false, hurt, 0, d[1], 2);
				o_pic(&o, ch, 0x0100, false, hurt, box_idx[BOX_S3], d[2], 3);
				o_pic(&o, ch, 0, false, hurt, box_idx[BOX_S3], d[3], 5);
				o_pic(&o, ch, 0, false, hurt, 0, d[4], 4);
				o_setb(&o, 0x59, 0);
				o_jump(&o, stand);
				if (!o.full) { move_script[ch][NEWMOVE_S3] = (uint16_t)start; move_end[ch][NEWMOVE_S3] = (uint16_t)o.at; move_time[ch][NEWMOVE_S3] = (PlusMoveTime){ 5, 14, 9, 255 }; }
			}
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
		/* ---- the aerial and the grounded routes: by the character's steps ---- */
		{
			static const char names[6][7] = { "AIR 1 ", "AIR 2 ", "AIR 3 ", "LOW 1 ", "LOW 2 ", "LOW 3 " };
			static const uint8_t states[6] = { 0xa4, 0xa4, 0xa6, 0xa4, 0xa4, 0xa6 };   /* (what the hit takes is by this: as S1's, or S2's) */
			const uint8_t shade = shadow_pen_of(rom, palette_at[ch]);
			for (int k = 0; k < 6; k++) {
				const int move = NEWMOVE_U1 + k;
				const Step *steps = recipes[ch][k];
				uint16_t d[8];
				int n = 0;
				bool ok = true;
				while (n < 8 && steps[n].def) n++;
				for (int i = 0; i < n && ok; i++) ok = (d[i] = step_frame(m, p, rom, &steps[i], &ramp, shade)) != 0;
				if (!ok || !n) continue;
				const unsigned start = o.at, box = box_idx[BOX_U1 + k];
				const uint8_t sound = k == 0 || k == 5 ? snd_heavy : k == 2 || k == 4 ? (snd_dive ? snd_dive : snd_heavy) : (snd_kick ? snd_kick : snd_heavy);
				o_name(&o, names[k]);
				o_setb(&o, 0x4e, states[k]);
				o_setw(&o, 0x44, committed);
				o_call(&o, NEW_HIT);
				o_sound(&o, sound);
				int frame = 0, box_first = 0, box_last = 0, hold_first = 0, hold_last = 0;
				for (int i = 0; i < n; i++) {
					if (steps[i].flags & ST_NEW) o_call(&o, NEW_HIT);
					o_pic(&o, ch, steps[i].vx, false, hurt, (steps[i].flags & ST_BOX) ? box : 0, d[i], steps[i].ticks);
					if (steps[i].flags & ST_BOX) { if (!box_first) box_first = frame + 1; box_last = frame + steps[i].ticks; }
					if (steps[i].flags & ST_HOLD) { if (!hold_first) hold_first = frame + 1; hold_last = frame + steps[i].ticks; }
					frame += steps[i].ticks;
				}
				o_setb(&o, 0x59, 0);
				o_jump(&o, stand);
				if (o.full || !box_first) continue;
				move_script[ch][move] = (uint16_t)start;
				move_end[ch][move] = (uint16_t)o.at;
				PlusMoveTime *t = &move_time[ch][move];
				t->from = (uint8_t)(box_first > 2 ? box_first - 2 : 1);
				t->to = (uint8_t)box_last;
				t->seen = (uint8_t)(hold_first && hold_first > box_first + 2 ? hold_first : box_first + 3);
				/* (in the air the next must begin before the fall does; on the floor, any time before the move is over) */
				t->until = (uint8_t)(k < 2 && hold_last ? hold_last : 255);
			}
		}
		/* ---- the clearing of the place round one: the game's desperation move, as it is ---- */
		move_script[ch][NEWMOVE_CLEAR] = (uint16_t)desperate;
		/* the character's attacks are read from the longer list from now on */
		wr16(p, ATTACK_LISTS + 4u * (unsigned)ch, 0xbc80u + 0x180u * (unsigned)ch);
		wr16(p, ATTACK_LISTS + 4u * (unsigned)ch + 2, 0x2040);
		if (getenv("HOOK_PLUS_DEBUG"))
		{
			fprintf(stderr, "plus art: character %d: kick %04x (%d pictures), dive %04x (%d), strike %04x (%d), roll %04x (%d); attacks as %u and %u; tiles to %04x, script space to %04x; scripts",
				ch, s_kick, n_kick, s_dive, n_dive, heavy[ch], n_heavy, s_roll, n_roll, light_attack, heavy_attack, tile_next, o.at);
			for (int k = 0; k < NEWMOVE_COUNT; k++) fprintf(stderr, " %04x", move_script[ch][k]);
			fprintf(stderr, "; times");
			for (int k = 0; k < NEWMOVE_HITS; k++) fprintf(stderr, " %u-%u/%u-%u", move_time[ch][k].from, move_time[ch][k].to, move_time[ch][k].seen, move_time[ch][k].until);
			fprintf(stderr, "\n");
		}
	}
	return box_at;
}
