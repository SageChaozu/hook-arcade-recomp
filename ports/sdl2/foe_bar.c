/* foe_bar.c - Training's Enemy Health aid: the enemy a player hit last, its portrait and life bar under that player's panel.
 *
 * Who hit whom: an enemy keeps its health in the word at +0x6E and the kind of the player who hit it last at +0x57
 * (0-4, the player's own +0x5A). The frontend looks at every enemy once a frame; when one's health has gone down, the
 * player of that kind gets it on their display, which stays FOE_HOLD frames after the last hit. Its full health is the
 * most it was seen with since it came. Nothing here is written to the game: replays, online games and MAME parity are
 * as they were.
 *
 * Portraits: the enemy's own picture (the sprite definitions of the frame its script is at, in the ROM, with its
 * palette), drawn facing right and cut about its head: the top of the figure, centred on it. Taken the first time
 * each kind of enemy is seen standing (not hurt), made again only for another kind or another palette, and kept for
 * the session (nothing is written to disk: it is made from the ROM as the game plays). The 1992 pixels as they are.
 */
#include "foe_bar.h"
#include "app.h"
#include <string.h>
#include <stdlib.h>

#define W M92_SCREEN_W
#define H M92_SCREEN_H
#define OBJS 0x80                 /* the objects E0300-E82FF */
#define FOE_HOLD 300              /* frames the display stays after the last hit (5 s) */
#define ENEMY_KINDS 37
#define PW 20                     /* the portrait's inside */
#define PH 20
#define BAR_LEN 46
#define PORTRAITS 48

static const uint32_t EDGE = 0x9cadff, SHADOW = 0x313194;   /* the game's panel colours */

typedef struct Portrait { uint32_t key; int used; uint32_t px[PW * PH]; } Portrait;   /* px: 0 = clear */
static Portrait portraits[PORTRAITS];
static int portrait_clock;

typedef struct Seen { uint8_t kind, enemy; int16_t hp, full; uint32_t gen; } Seen;
static Seen seen[OBJS];
static uint32_t gen_count;

typedef struct Foe { int on; unsigned obj; uint32_t gen; int hp, full; uint64_t last; uint32_t key; } Foe;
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

/* the portrait's key: the kind, and the palette it is drawn with */
static uint32_t portrait_key(const M92 *m, unsigned o)
{
	const unsigned slot = m->ram[o + 0x11];
	uint32_t k = 2166136261u ^ m->ram[o + 0x5a];
	for (int i = 0; i < 16; i++) k = (k ^ m->palette[(slot * 16 + (unsigned)i) & 0x1fff]) * 16777619u;
	return k | 1;
}

static Portrait *portrait_find(uint32_t key)
{
	for (int i = 0; i < PORTRAITS; i++) if (portraits[i].key == key) return &portraits[i];
	return NULL;
}

/* one sprite definition (as the game's objects use them) into buf (bw x bh), the feet at (fx, fy), facing right */
static void def_draw(M92 *m, uint32_t *buf, int bw, int bh, unsigned defp, int fx, int fy, unsigned slot)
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
						const unsigned v = m->palette[(slot * 16 + pen) & 0x1fff];
						buf[Y * bw + X] = 0xff000000u | ((v & 31) << 3) << 16 | (((v >> 5) & 31) << 3) << 8 | (((v >> 10) & 31) << 3);
					}
			}
		if (cols > 1) { i += cols - 1; e += 8u * (unsigned)(cols - 1); }
	}
}

/* the enemy at object o, as it stands now, into a new portrait (false: not at a picture just now) */
static bool portrait_make(M92 *m, unsigned o, uint32_t key)
{
	enum { BW = 160, BH = 160 };
	static uint32_t buf[BW * BH];
	const uint32_t rec = ((uint32_t)r16(m, o + 0x32) << 4) + r16(m, o + 0x30);
	if (rec + 0x40 >= 0x100000 || m->rom[rec] >= 0xeb || !m->rom[rec + 0xc] || m->rom[rec + 0xc] > 4) return false;
	memset(buf, 0, sizeof(buf));
	uint32_t q = rec + 0xe;
	for (int list = 0; list < m->rom[rec + 0xc]; list++) {
		const int count = m->rom[q];
		for (int i = 0; i < count && i < 6; i++) {
			const unsigned def = m->rom[q + 1 + 2 * i] | (m->rom[q + 2 + 2 * i] << 8);
			if (def >= 0x100) def_draw(m, buf, BW, BH, def, BW / 2, BH - 8, m->ram[o + 0x11]);
		}
		q += 1 + 2u * (unsigned)count;
	}
	/* the head: the figure's top, across the middle of what is there in its first rows */
	int top = -1;
	for (int y = 0; y < BH && top < 0; y++)
		for (int x = 0; x < BW; x++) if (buf[y * BW + x]) { top = y; break; }
	if (top < 0) return false;
	long sum = 0, cnt = 0;
	for (int y = top; y < top + PH && y < BH; y++)
		for (int x = 0; x < BW; x++) if (buf[y * BW + x]) { sum += x; cnt++; }
	if (cnt < 24) return false;   /* (a sliver: not a figure) */
	const int cx = (int)(sum / cnt), x0 = cx - PW / 2, y0 = top > 1 ? top - 1 : 0;
	Portrait *p = &portraits[0];
	for (int i = 1; i < PORTRAITS; i++) if (portraits[i].used < p->used) p = &portraits[i];   /* (the least lately used) */
	p->key = key;
	p->used = ++portrait_clock;
	for (int y = 0; y < PH; y++)
		for (int x = 0; x < PW; x++) {
			const int X = x0 + x, Y = y0 + y;
			p->px[y * PW + x] = X >= 0 && X < BW && Y < BH ? buf[Y * BW + X] : 0;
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
		/* its portrait, taken when it stands (not hurt) */
		if (hp > 0 && !m->ram[o + 0x6a]) {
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
			if (foe[p].on && foe[p].obj == i && foe[p].gen == s->gen) { foe[p].hp = hp; foe[p].full = s->full; }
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
		const int x0 = place - 21, y0 = 41;
		for (int y = -1; y <= PH; y++)
			for (int x = -1; x <= PW; x++) {
				uint32_t c;
				if (x < 0 || x == PW || y < 0 || y == PH) c = EDGE;
				else {
					const Portrait *pt = portrait_find(f->key);
					const uint32_t px = pt ? pt->px[y * PW + x] : 0;
					c = px ? px & 0xffffff : inside[((x + y) >> 1) & 1];
				}
				put(fb, hud, x0 + 1 + x, y0 + 1 + y, c);
			}
		for (int x = 0; x <= PW + 1; x++) put(fb, hud, x0 + x, y0 + PH + 2, SHADOW);   /* (its shadow) */
		const int bx = x0 + PW + 5, by = y0 + 8;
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
