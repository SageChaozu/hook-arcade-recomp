/* foe_bar.c - the Enemy Health display (Display or Training & Display, in any game; drawn on this screen only): the enemy a player hit last, its portrait and life bar under that player's panel.
 *
 * Who hit whom: an enemy keeps its health in the word at +0x6E and the kind of the player who hit it last at +0x57
 * (0-4, the player's own +0x5A). The frontend looks at every enemy once a frame; when one's health has gone down, the
 * player of that kind gets it on their display, which stays FOE_HOLD frames after the last hit. Its full health is the
 * most it was seen with since it came. Nothing here is written to the game: replays, online games and MAME parity are
 * as they were.
 *
 * Portraits: the enemy's own picture (the sprite definitions of the frame its script is at, in the ROM), drawn facing
 * right and cut about its head. Kept as the sprite's pens, one for each kind of enemy, taken the first time one is seen
 * standing (not hurt), for the session (nothing is written to disk: it is made from the ROM as the game plays). Its
 * colours are the enemy's own palette as it is now (so the colour variants of a kind each show theirs, and one coming
 * in out of the dark is not caught black). The 1992 pixels as they are.
 */
#include "foe_bar.h"
#include "app.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#define W M92_SCREEN_W
#define H M92_SCREEN_H
#define OBJS 0x80                 /* the objects E0300-E82FF */
#define FOE_HOLD 300              /* frames the display stays after the last hit (5 s) */
#define ENEMY_KINDS 37
#define PW 14                     /* the portrait's inside: with its edge 16x16, as the game's own portraits in the panels */
#define PH 14
#define BAR_LEN 48                 /* (its end in line with the panel's health bar) */
#define PORTRAITS 48

static const uint32_t EDGE = 0x9cadff, SHADOW = 0x313194;   /* the game's panel colours */

typedef struct Portrait { uint32_t key; int used; uint8_t pen[PW * PH]; } Portrait;   /* pen 0: clear */
static Portrait portraits[PORTRAITS];
static int portrait_clock;

typedef struct Seen { uint8_t kind, enemy; int16_t hp, full; uint32_t gen; } Seen;
static Seen seen[OBJS];
static uint32_t gen_count;

typedef struct Foe { int on; unsigned obj; uint32_t gen; int hp, full; uint64_t last; uint32_t key; uint16_t pal[16]; } Foe;   /* pal: its colours (xBGR 555) */
static Foe foe[GAME_PLAYERS];

static uint64_t last_frame;

void foe_bar_reset(void)
{
	memset(seen, 0, sizeof(seen));
	memset(foe, 0, sizeof(foe));
	last_frame = 0;
}

static unsigned r16(const M92 *m, unsigned a) { return m->ram[a] | (m->ram[a + 1] << 8); }

static bool is_enemy(const M92 *m, unsigned o, uint32_t code)
{
	const uint32_t c = ((uint32_t)r16(m, o + 2) << 16) | r16(m, o);
	return c == code && m->ram[o + 0x5a] < ENEMY_KINDS;
}

/* the portrait's key: the enemy's kind */
static uint32_t portrait_key(const M92 *m, unsigned o) { return 0x100u | m->ram[o + 0x5a]; }

/* its colours as they are now */
static void foe_colours(const M92 *m, unsigned o, uint16_t pal[16])
{
	const unsigned slot = m->ram[o + 0x11];
	for (int i = 0; i < 16; i++) pal[i] = m->palette[(slot * 16 + (unsigned)i) & 0x1fff];
}

static uint32_t rgb555(unsigned v) { return ((v & 31) << 3) << 16 | (((v >> 5) & 31) << 3) << 8 | (((v >> 10) & 31) << 3); }

static Portrait *portrait_find(uint32_t key)
{
	for (int i = 0; i < PORTRAITS; i++) if (portraits[i].key == key) return &portraits[i];
	return NULL;
}

/* one sprite definition (as the game's objects use them) into buf (bw x bh: pens, 0 clear), the feet at (fx, fy), facing right */
static void def_draw(M92 *m, uint32_t *buf, int bw, int bh, unsigned defp, int fx, int fy)
{
	const uint8_t *rom = m->rom;
	const uint32_t seg = (defp & 1) ? 0x70400u : 0x60400u;
	const int n = rom[seg + defp];
	uint32_t e = seg + (defp & ~1u) + 2;
	if (n > 40) return;
	for (int i = 0; i < n; i++, e += 8) {
		const int yoff = (int16_t)(rom[e] | (rom[e + 1] << 8)), xoff = (int16_t)(rom[e + 2] | (rom[e + 3] << 8));
		const unsigned code = rom[e + 4] | (rom[e + 5] << 8), attr = rom[e + 6] | (rom[e + 7] << 8);
		const int rows = 1 << ((attr >> 1) & 3), cols = 1 << ((attr >> 3) & 3), flx = (attr >> 8) & 1, fly = (attr >> 9) & 1;
		for (int col = 0; col < cols; col++)
			for (int r = 0; r < rows; r++) {
				const uint8_t *t = m92_sprite_tile(m, (code + 8u * (unsigned)col + (unsigned)(fly ? r : rows - 1 - r)) & 0x7fff);
				const int tx = xoff + 16 * (flx ? cols - 1 - col : col), base = yoff + 16 * r;
				for (int py = 0; py < 16; py++)
					for (int px = 0; px < 16; px++) {
						const uint8_t pen = t[(fly ? 15 - py : py) * 16 + (flx ? 15 - px : px)];
						if (!pen) continue;
						const int X = fx + tx + px, Y = fy - 1 - (base + 15 - py);
						if (X < 0 || X >= bw || Y < 0 || Y >= bh) continue;
						buf[Y * bw + X] = pen;
					}
			}
		if (cols > 1) { i += cols - 1; e += 8u * (unsigned)(cols - 1); }
	}
}

#define PICK_TRIES 600   /* frames an enemy kind is looked at for a good pose before any will do */
static int tries[ENEMY_KINDS];

/* a run of 5 dots or more in row y of the figure (bw wide) that reaches into [lo, hi]: its ends (r1 the last dot) */
static bool wide_run(const uint32_t *buf, int bw, int y, int lo, int hi, int *r0, int *r1)
{
	for (int x = 0; x < bw; ) {
		if (!buf[y * bw + x]) { x++; continue; }
		int e = x;
		while (e < bw && buf[y * bw + e]) e++;
		if (e - x >= 5 && e - 1 >= lo && x <= hi) { *r0 = x; *r1 = e - 1; return true; }
		x = e;
	}
	return false;
}

static int cmp_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
static int median(int *v, int n) { qsort(v, (size_t)n, sizeof(int), cmp_int); return v[n / 2]; }

/* debug (HOOK_FOE_SHEET=file.ppm, headless): every enemy whose portrait was made, whole, with the portrait's place marked */
enum { FIG = 160, FIGH = 256, FIGS = 64 };   /* (the figure's buffer in portrait_make) */
static uint32_t (*figs)[FIG * FIGH];
static int fig_n, fig_crop[FIGS][2];

void foe_bar_sheet(const char *path)
{
	if (!figs || !fig_n) return;
	const int per = 8, sw = per * FIG, sh = ((fig_n + per - 1) / per) * FIGH;
	FILE *f = fopen(path, "wb");
	if (!f) return;
	fprintf(f, "P6\n%d %d\n255\n", sw, sh);
	for (int y = 0; y < sh; y++)
		for (int x = 0; x < sw; x++) {
			const int i = (y / FIGH) * per + x / FIG, fx = x % FIG, fy = y % FIGH;
			uint32_t c = 0x204060;
			if (i < fig_n) {
				const int cx = fig_crop[i][0], cy = fig_crop[i][1];
				const bool edge = (fx == cx - 1 || fx == cx + PW) && fy >= cy - 1 && fy <= cy + PH
					|| (fy == cy - 1 || fy == cy + PH) && fx >= cx - 1 && fx <= cx + PW;
				if (edge) c = 0xff00ff;
				else if (figs[i][fy * FIG + fx]) c = figs[i][fy * FIG + fx] & 0xffffff;   /* (FIG wide rows) */
			}
			fputc((int)(c >> 16) & 255, f); fputc((int)(c >> 8) & 255, f); fputc((int)c & 255, f);
		}
	fclose(f);
}

/* the enemy at object o, as it stands now, into a new portrait (false: not at a picture just now) */
static bool portrait_make(M92 *m, unsigned o, uint32_t key)
{
	enum { BW = FIG, BH = FIGH };   /* (tall enough for the giants) */
	static uint32_t buf[BW * BH];
	const uint32_t rec = ((uint32_t)r16(m, o + 0x32) << 4) + r16(m, o + 0x30);
	if (rec + 0x40 >= 0x100000 || m->rom[rec] >= 0xeb || !m->rom[rec + 0xc] || m->rom[rec + 0xc] > 4) return false;
	memset(buf, 0, sizeof(buf));
	uint32_t q = rec + 0xe;
	for (int list = 0; list < m->rom[rec + 0xc]; list++) {
		const int count = m->rom[q];
		for (int i = 0; i < count && i < 6; i++) {
			const unsigned def = m->rom[q + 1 + 2 * i] | (m->rom[q + 2 + 2 * i] << 8);
			if (def >= 0x100) def_draw(m, buf, BW, BH, def, BW / 2, BH - 8);
		}
		q += 1 + 2u * (unsigned)count;
	}
	/* The figure's box; then the head: a frame where the enemy stands upright with nothing raised over its head (after
	 * PICK_TRIES frames without one, any frame does); its body's axis (the middle of what is there from a quarter to
	 * six tenths down); the head's top (the first row with a run of 5 dots or more near the axis: not a blade's tip or
	 * a strand of hair); its middle (the middle of the widest run near the axis, over its first 15 rows); and the window
	 * a little lower on a tall or broad figure (eyes to chin, not a hat or a scalp). */
	int top = -1, bottom = -1, left = BW, right = -1;
	for (int y = 0; y < BH; y++)
		for (int x = 0; x < BW; x++)
			if (buf[y * BW + x]) { if (top < 0) top = y; bottom = y; if (x < left) left = x; if (x > right) right = x; }
	if (top < 0) return false;
	const int fh = bottom - top + 1, fw = right - left + 1;
	if (fh < 12) return false;   /* (a sliver: not a figure) */
	const bool any = ++tries[m->ram[o + 0x5a] % ENEMY_KINDS] > PICK_TRIES;
	if (!any && fh * 10 < fw * 12) return false;   /* (lying, crawling, spinning) */
	static int xs[BW * BH / 4];
	int nx = 0;
	for (int y = top + fh / 4; y <= top + fh * 6 / 10; y++)
		for (int x = 0; x < BW && nx < (int)(sizeof(xs) / sizeof(xs[0])); x++) if (buf[y * BW + x]) xs[nx++] = x;
	if (!nx) return false;
	const int axis = median(xs, nx);
	/* (a head is solid: its run stays 5 dots wide for 6 rows in the same columns, which a weapon's crossbar or prongs,
	 * a spear held up or a hand do not) */
	int head = -1;
	for (int y = top; y <= bottom - 5 && head < 0; y++) {
		int r0, r1;
		if (!wide_run(buf, BW, y, axis - 10, axis + 10, &r0, &r1)) continue;
		int k = 1;
		for (int a0, a1; k < 6 && wide_run(buf, BW, y + k, r0 - 2, r1 + 2, &a0, &a1); k++) {}
		if (k == 6) head = y;
	}
	if (head < 0) return false;
	if (!any && head - top > 6) return false;   /* (a weapon or arms raised over the head) */
	int cs[15], nc = 0;
	for (int y = head; y < head + 15 && y < BH; y++) {
		int best = 0, mid = 0;
		for (int x = 0; x < BW; ) {
			if (!buf[y * BW + x]) { x++; continue; }
			int e = x;
			while (e < BW && buf[y * BW + e]) e++;
			if (e > axis - 10 && x <= axis + 10 && e - x > best) { best = e - x; mid = (x + e - 1) / 2; }
			x = e;
		}
		if (best) cs[nc++] = mid;
	}
	const int cx = nc ? median(cs, nc) : axis;
	const int drop = fh >= 100 ? 8 : fw > 70 ? 3 : fh >= 70 ? 4 : 0;   /* (giants, broad bosses, tall men: eyes to chin) */
	/* the few who never stand without something over their heads, in the pose they keep (by its height) */
	static const struct { uint8_t kind; uint8_t min_fh; int8_t dx, dy; } held[] = {
		{ 18, 85, 0, 13 },     /* the spearman, his spear held up over his head */
		{ 10, 110, -13, 29 },  /* the green boss, his trident raised */
		{ 34, 0, 0, -5 },      /* the one with a sack over his head: the sack's top too */
	};
	int dx = 0, dy = 0;
	for (size_t i = 0; i < sizeof(held) / sizeof(held[0]); i++)
		if (held[i].kind == m->ram[o + 0x5a] && fh >= held[i].min_fh) { dx = held[i].dx; dy = held[i].dy; }
	int y0 = head + 1 + drop + dy;   /* (a little under the head's top: eyes to chin, not the hair) */
	if (y0 + PH > bottom + 1) y0 = bottom + 1 - PH;
	if (y0 < 0) y0 = 0;
	const int x0 = cx - PW / 2 + dx;
	if (getenv("HOOK_FOE_SHEET") && (figs || (figs = calloc(FIGS, sizeof(*figs)))) && fig_n < FIGS) {   /* (debug) */
		uint16_t pal[16];
		foe_colours(m, o, pal);
		for (int i = 0; i < BW * BH; i++) figs[fig_n][i] = buf[i] ? 0xff000000u | rgb555(pal[buf[i] & 15]) : 0;
		fig_crop[fig_n][0] = x0; fig_crop[fig_n][1] = y0;
		fig_n++;
	}
	Portrait *p = &portraits[0];
	for (int i = 1; i < PORTRAITS; i++) if (portraits[i].used < p->used) p = &portraits[i];   /* (the least lately used) */
	p->key = key;
	p->used = ++portrait_clock;
	for (int y = 0; y < PH; y++)
		for (int x = 0; x < PW; x++) {
			const int X = x0 + x, Y = y0 + y;
			p->pen[y * PW + x] = (uint8_t)(X >= 0 && X < BW && Y < BH ? buf[Y * BW + X] : 0);
		}
	return true;
}

void foe_bar_track(App *a)
{
	M92 *m = a->m;
	if (!m || !game_in_stage(m)) return;
	if (a->frames_run < last_frame) foe_bar_reset();   /* (rewound, or a state loaded from before) */
	const bool fresh = a->frames_run > last_frame + 30;   /* (not looked at for a while: what changed meanwhile is not a hit) */
	last_frame = a->frames_run;
	const uint32_t code = game_actor_code(m->rom);
	const int in = game_active_players(m);
	for (unsigned i = 0; i < OBJS; i++) {
		const unsigned o = 0x300 + 0x100 * i;
		Seen *s = &seen[i];
		if (!is_enemy(m, o, code)) { s->enemy = 0; continue; }
		const int hp = (int16_t)r16(m, o + 0x6e);
		const uint8_t kind = m->ram[o + 0x5a];
		if (!s->enemy || s->kind != kind || hp > s->hp) {   /* someone new here (or healed: as new) */
			s->enemy = 1; s->kind = kind; s->hp = s->full = (int16_t)hp; s->gen = ++gen_count;
		}
		/* its portrait: from a frame where it stands upright with nothing raised over its head (portrait_make looks;
		 * reeling from a hit counts: a boss that keeps its weapon up lowers it then) */
		if (hp > 0) {
			const uint32_t key = portrait_key(m, o);
			Portrait *p = portrait_find(key);
			if (p) p->used = ++portrait_clock;
			else portrait_make(m, o, key);
		}
		if (hp < s->hp && !fresh) {
			/* hit: by the player of the kind it remembers */
			const int by = m->ram[o + 0x57];
			for (int p = 0; p < GAME_PLAYERS; p++) {
				if (!(in & (1 << p)) || m->ram[0x8500 + 0x100 * p + 0x5a] != by) continue;
				Foe *f = &foe[p];
				if (!f->on || f->obj != i || f->gen != s->gen) f->key = portrait_key(m, o);
				f->on = 1; f->obj = i; f->gen = s->gen; f->last = a->frames_run;
				break;
			}
		}
		s->hp = (int16_t)hp;
		for (int p = 0; p < GAME_PLAYERS; p++)
			if (foe[p].on && foe[p].obj == i && foe[p].gen == s->gen) { foe[p].hp = hp; foe[p].full = s->full; foe_colours(m, o, foe[p].pal); }
	}
}

int hud_place(const uint32_t *fb, int p)
{
	/* its light edge, where the bar stands in a game for four (each player an 80-dot place) or for two (the second
	 * player's at the right) */
	const int places[2] = { 24 + 80 * p, p == 1 ? 264 : -1 };
	for (int k = 0; k < 2; k++) {
		if (places[k] < 0) continue;
		bool there = true;
		for (int x = places[k] + 2; x < places[k] + 12 && there; x++)
			there = (fb[17 * W + x] & 0xffffff) == EDGE && (fb[23 * W + x] & 0xffffff) == EDGE;
		if (there) return places[k];
	}
	return -1;
}

static void put(uint32_t *fb, uint8_t *hud, int x, int y, uint32_t c)
{
	if (x < 0 || x >= W || y < 0 || y >= H) return;
	fb[y * W + x] = c;
	if (hud) hud[y * W + x] = 1;
}

void foe_bar_draw(App *a, uint32_t *fb, uint8_t *hud)
{
	M92 *m = a->m;
	if (!m || !game_in_stage(m)) return;
	const int in = game_active_players(m);
	/* the life bar in the manner of the game's health bar (a light edge, five rows of fill, a shadow): what is left
	 * yellow, what is lost red */
	static const uint32_t left[5] = { 0x9c6300, 0xf7c600, 0xffff9c, 0xf7c600, 0x9c6300 };
	static const uint32_t lost[5] = { 0x520000, 0xa50000, 0xd63131, 0xa50000, 0x520000 };
	static const uint32_t inside[2] = { 0x181842, 0x212152 };
	for (int p = 0; p < GAME_PLAYERS; p++) {
		Foe *f = &foe[p];
		if (!f->on || !(in & (1 << p))) continue;
		if (a->frames_run - f->last > FOE_HOLD) { f->on = 0; continue; }
		const int place = hud_place(fb, p);
		if (place < 0) continue;
		/* under the player's panel: the portrait in a frame, the bar beside it */
		/* (the edge y 40-55, its shadow 56: under the panel's flames; under Plus's super bar when it is shown) */
		const int x0 = place - 21, y0 = a->sess.plus.on && a->sess.plus.moves ? PLUS_BAR_Y + 10 : 40;
		for (int y = -1; y <= PH; y++)
			for (int x = -1; x <= PW; x++) {
				uint32_t c;
				if (x < 0 || x == PW || y < 0 || y == PH) c = EDGE;
				else {
					const Portrait *pt = portrait_find(f->key);
					const unsigned pen = pt ? pt->pen[y * PW + (PW - 1 - x)] : 0;   /* (mirrored: the enemy looks left, as it faces the players) */
					c = pen ? rgb555(f->pal[pen]) : inside[((x + y) >> 1) & 1];
				}
				put(fb, hud, x0 + 1 + x, y0 + 1 + y, c);
			}
		for (int x = 0; x <= PW + 1; x++) put(fb, hud, x0 + x, y0 + PH + 2, SHADOW);   /* (its shadow) */
		const int bx = x0 + PW + 5, by = y0 + 4;   /* (the bar beside the portrait's middle) */
		const int hp = f->hp > 0 ? f->hp : 0, full = f->full > 0 ? f->full : 1;
		const int fill = hp >= full ? BAR_LEN : (hp * BAR_LEN + full - 1) / full;
		for (int y = 0; y < 8; y++)
			for (int x = -1; x <= BAR_LEN; x++) {
				uint32_t c;
				if (y == 7) c = SHADOW;
				else if (x < 0 || x == BAR_LEN) c = y == 0 || y == 6 ? SHADOW : EDGE;
				else if (y == 0 || y == 6) c = EDGE;
				else c = x < fill ? left[y - 1] : lost[y - 1];
				put(fb, hud, bx + x, by + y, c);
			}
	}
}
