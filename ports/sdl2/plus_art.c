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
 * into free program ROM, and scripts that show them (with boxes that hit) into
 * the free end of the players' script segment. All of it is in the private
 * copies Plus plays from; the ROM set is not changed.
 *
 * The moves (light is the game's own attack and its combo; see plus.c for how they follow one another):
 *   the heavy  a hop forward and a kick: the character's jumping attack's picture, lifted, between two
 *              made of its standing one (down before, down after), a swing drawn before it
 *   the smash  up and down on them: the diving attack's picture, lines above it as it falls, the shock
 *              along the floor as it lands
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
		const int tiles = (hi - lo + 16) / 16;
		if (tile_next + (unsigned)tiles > TILE_END) { tile_next = tile_start; return 0; }
		const unsigned first = tile_next;
		tile_next += (unsigned)tiles;
		const int top = lo + 16 * tiles;   /* the height just above the strip */
		for (int t = 0; t < tiles; t++) {
			uint8_t pens[256];
			for (int py = 0; py < 16; py++)
				for (int px = 0; px < 16; px++) pens[py * 16 + px] = f_get(f, sx + px, top - 1 - (t * 16 + py));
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
uint16_t plus_art_script(int ch, int move) { return ch >= 0 && ch < 5 && move >= 0 && move < NEWMOVE_COUNT ? move_script[ch][move] : 0; }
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

typedef struct { uint8_t *p; unsigned at, limit; bool full; } Out;
static void o8(Out *o, unsigned v) { if (o->at + 1 > o->limit) { o->full = true; return; } o->p[PLAYER_SEG + o->at++] = (uint8_t)v; }
static void o16(Out *o, unsigned v) { o8(o, v & 0xff); o8(o, v >> 8); }
static void o_name(Out *o, const char *six) { o8(o, 0xfb); for (int i = 0; i < 6; i++) o8(o, (unsigned char)six[i]); }
static void o_setb(Out *o, unsigned field, unsigned v) { o8(o, 0xfd); o16(o, field); o8(o, v); }
static void o_setw(Out *o, unsigned field, unsigned v) { o8(o, 0xfe); o16(o, field); o16(o, v); }
static void o_call(Out *o, unsigned off) { o8(o, 0xfc); o16(o, off); o16(o, 0x0040); }
static void o_sound(Out *o, unsigned s) { if (s) { o8(o, 0xfa); o8(o, s); } }
static void o_jump(Out *o, unsigned to) { o8(o, 0xff); o16(o, 0xffff); o16(o, to); o16(o, 0x3040); }
static void o_loop(Out *o, unsigned times, unsigned to) { o8(o, 0xff); o16(o, times); o16(o, to); o16(o, 0x3040); }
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

unsigned plus_art_build(M92 *m, uint8_t *p, const uint8_t *rom, unsigned at, unsigned limit, const uint16_t heavy[5], const uint16_t flurry[5])
{
	static Frame base, f, g;
	static const uint32_t palette_at[5] = { 0x25963, 0x25fe3, 0x26063, 0x25983, 0x25b23 };   /* the five's colours, in the program */
	Out o = { p, at, limit, false };
	alloc_reset();
	memset(move_script, 0, sizeof(move_script));
	memset(move_end, 0, sizeof(move_end));
	unsigned shared_box[4] = { 0, 0, 0, 0 };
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
		/* the list of attacks, copied where there is room for more: 64 of the old, then the new. A new one
		 * is a box of ours, and what it does to who it hits is as an attack of the game's does: the heavy as
		 * the combo's first hit (it staggers), the smash as the strike that ends things (it floors) */
		const uint32_t old_list = far_at(rom, ATTACK_LISTS + 4u * (unsigned)ch);
		const uint32_t new_list = 0x20400u + 0xbc80u + 0x180u * (unsigned)ch;
		memcpy(&p[new_list], &rom[old_list], 64 * 4);
		enum { BOX_S1, BOX_S2, BOX_S3, BOX_SUPER, BOXES };
		static const int16_t boxes[BOXES][6] = {
			{ -18, 80, -14, 28, 6, 70 },         /* ahead, at the body (and a little behind: one too close is passed) */
			{ -26, 100, -16, 32, 0, 60 },        /* ahead and round the feet, low */
			{ -14, 100, -16, 32, 2, 80 },        /* a long way ahead */
			{ -340, 680, -64, 128, 0, 160 },     /* the whole screen */
		};
		const unsigned as[BOXES] = { light_attack, light_attack, heavy_attack, heavy_attack };
		unsigned box_idx[BOXES];
		for (int b = 0; b < BOXES; b++) {
			if (!shared_box[b]) {   /* (the same for the five: written once) */
				shared_box[b] = o.at;
				for (int k = 0; k < 6; k++) o16(&o, (unsigned)boxes[b][k] & 0xffff);
			}
			uint8_t *e = &p[new_list + 4u * (unsigned)(64 + b)];
			wr16(e, 0, shared_box[b]);
			e[2] = rom[old_list + 4 * as[b] + 2];
			e[3] = rom[old_list + 4 * as[b] + 3];
			box_idx[b] = 64u + (unsigned)b;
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
				if (!o.full) { move_script[ch][NEWMOVE_S1] = (uint16_t)start; move_end[ch][NEWMOVE_S1] = (uint16_t)o.at; }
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
				if (!o.full) { move_script[ch][NEWMOVE_S2] = (uint16_t)start; move_end[ch][NEWMOVE_S2] = (uint16_t)o.at; }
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
				if (!o.full) { move_script[ch][NEWMOVE_S3] = (uint16_t)start; move_end[ch][NEWMOVE_S3] = (uint16_t)o.at; }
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
				if (!o.full) { move_script[ch][NEWMOVE_ROLL] = (uint16_t)start; move_end[ch][NEWMOVE_ROLL] = (uint16_t)o.at; }
			}
		}
		/* ---- the clearing of the place round one: the game's desperation move, as it is ---- */
		move_script[ch][NEWMOVE_CLEAR] = (uint16_t)desperate;
		/* the character's attacks are read from the longer list from now on */
		wr16(p, ATTACK_LISTS + 4u * (unsigned)ch, 0xbc80u + 0x180u * (unsigned)ch);
		wr16(p, ATTACK_LISTS + 4u * (unsigned)ch + 2, 0x2040);
		if (getenv("HOOK_PLUS_DEBUG"))
			fprintf(stderr, "plus art: character %d: kick %04x (%d pictures), dive %04x (%d), strike %04x (%d), roll %04x (%d); attacks as %u and %u; s1 %04x s2 %04x s3 %04x roll %04x clear %04x; tiles to %04x, script space to %04x\n",
				ch, s_kick, n_kick, s_dive, n_dive, heavy[ch], n_heavy, s_roll, n_roll, light_attack, heavy_attack,
				move_script[ch][NEWMOVE_S1], move_script[ch][NEWMOVE_S2], move_script[ch][NEWMOVE_S3], move_script[ch][NEWMOVE_ROLL], move_script[ch][NEWMOVE_CLEAR], tile_next, o.at);
	}
	return o.at;
}
