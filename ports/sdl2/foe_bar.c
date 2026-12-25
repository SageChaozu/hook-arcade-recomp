/* foe_bar.c - the Enemy Health display (Display or Training & Display, in any game; drawn on this screen only): the enemy a player hit last, its portrait and life bar under that player's panel.
 *
 * Who hit whom: an enemy keeps its health in the word at +0x6E and the kind of the player who hit it last at +0x57
 * (0-4, the player's own +0x5A). The frontend looks at every enemy once a frame; when one's health has gone down, the
 * player of that kind gets it on their display, which stays FOE_HOLD frames after the last hit. Its full health is the
 * most it was seen with since it came. Nothing here is written to the game: replays, online games and MAME parity are
 * as they were.
 *
 * Portraits: a picture of the enemy's own, from the ROM, cut about its face: which picture and where is chosen by eye for
 * each kind (poses, below). Kept as the sprite's pens for the session (nothing is written to disk). Its colours are the
 * enemy's own palette (so the colour variants of a kind each show theirs), taken while it is in sight and steady: not the
 * flash of a hit, nor the dark it comes in out of. The 1992 pixels as they are.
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

/* (pal: its colours, once they have stood still a while: struck, it flashes in others, and it comes in out of the dark and
 * goes into it) */
typedef struct Seen { uint8_t kind, enemy; int16_t hp, full; uint32_t gen; uint16_t pal[16], now[16]; int same; bool settled, begun; } Seen;
#define SETTLED 24
static uint16_t kind_pal[ENEMY_KINDS][16];   /* the colours the last of each kind settled in */
static bool kind_known[ENEMY_KINDS];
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

/* The portraits, chosen by eye: for each kind of enemy a picture of its (by its sprite definition, the same in all three
 * versions of the game) in which its face is clear, and where the face is in it (from the feet: to the right, and up to
 * the portrait's top row). Half: a head twice the portrait's size (the big men's), drawn at half. The giants' heads are
 * another object's than the one that is hit, which is their legs; its colours are that one's. (Kinds not here are barrels,
 * rocks and smoke: nothing is shown for them.) */
typedef struct { uint8_t first, last; uint16_t def; int16_t x, up; uint8_t half, upper; } Pose;
static const Pose poses[] = {
	{ 0, 2, 0x1b70, 1, 70, 0, 0 },     /* the pirates with a knife */
	{ 3, 5, 0x3482, -2, 73, 0, 0 },    /* ... in a cap */
	{ 6, 8, 0xb034, 6, 76, 0, 0 },     /* the robed ones */
	{ 9, 9, 0x9fe0, -10, 84, 1, 0 },   /* the big men */
	{ 10, 11, 0xa00a, -10, 82, 1, 0 },
	{ 12, 14, 0xd19a, -4, 80, 0, 0 },  /* the strong ones */
	{ 15, 17, 0x4a4c, -10, 72, 0, 0 }, /* the cooks */
	{ 18, 18, 0xab6a, 10, 57, 0, 0 },  /* the spearmen */
	{ 19, 20, 0xab3e, -5, 67, 0, 0 },
	{ 27, 27, 0x28ac, -7, 98, 0, 0 },  /* the first stage's boss, the chef */
	{ 28, 28, 0xbc9a, -5, 104, 0, 0 },
	{ 33, 34, 0x5ff3, 2, 44, 0, 1 },   /* the two giants */
	{ 35, 35, 0x0f85, -6, 98, 0, 0 },  /* Smee */
	{ 36, 36, 0x2e7d, -1, 113, 0, 0 }, /* Hook */
};
static const Pose *pose_of(int kind)
{
	for (size_t i = 0; i < sizeof(poses) / sizeof(poses[0]); i++) if (kind >= poses[i].first && kind <= poses[i].last) return &poses[i];
	return NULL;
}
/* the object whose colours the portrait has: the enemy's own, or for the giants the one that is their upper half */
static unsigned colours_of(const M92 *m, unsigned o)
{
	const Pose *ps = pose_of(m->ram[o + 0x5a]);
	if (ps && ps->upper)
		for (unsigned u = 0x300; u < 0x8300; u += 0x100)
			if (r16(m, u + 2) == 0x1040 && r16(m, u + 0x1a) == o && r16(m, u + 0x26) == r16(m, o + 0x26)) return u;
	return o;
}

static Portrait *portrait_slot(uint32_t key)
{
	Portrait *p = &portraits[0];
	for (int i = 1; i < PORTRAITS; i++) if (portraits[i].used < p->used) p = &portraits[i];   /* (the least lately used) */
	p->key = key;
	p->used = ++portrait_clock;
	return p;
}

static int far_off(uint32_t a, const int sum[3])   /* how unlike a colour is to the middle of four (their sums) */
{
	int d = 0;
	for (int k = 0; k < 3; k++) { const int v = 4 * (int)(a >> (16 - 8 * k) & 255) - sum[k]; d += v * v / 16; }
	return d;
}
static void portrait_make(M92 *m, unsigned o, uint32_t key)
{
	enum { BW = 2 * PW + 4, BH = 2 * PH + 4 };
	const Pose *ps = pose_of(m->ram[o + 0x5a]);
	static uint32_t buf[BW * BH];
	if (!ps) return;
	const Seen *sn = &seen[(o - 0x300) / 0x100];
	const uint16_t *pal = sn->pal;
	if (ps->half && !sn->settled && !kind_known[m->ram[o + 0x5a]]) return;   /* (which of four dots is kept is by their colours) */
	memset(buf, 0, sizeof(buf));
	def_draw(m, buf, BW, BH, ps->def, -ps->x, ps->up);
	Portrait *p = portrait_slot(key);
	for (int y = 0; y < PH; y++)
		for (int x = 0; x < PW; x++) {
			if (!ps->half) { p->pen[y * PW + x] = (uint8_t)buf[y * BW + x]; continue; }
			/* (of each four dots, the one nearest the middle of their colours) */
			uint32_t pen[4];
			int sum[3] = { 0, 0, 0 }, best = 0;
			for (int k = 0; k < 4; k++) {
				pen[k] = buf[(2 * y + (k >> 1)) * BW + 2 * x + (k & 1)] & 15;
				const uint32_t c = pen[k] ? rgb555(pal[pen[k]]) : 0x181842;
				for (int j = 0; j < 3; j++) sum[j] += (int)(c >> (16 - 8 * j) & 255);
			}
			for (int k = 1; k < 4; k++)
				if (far_off(pen[k] ? rgb555(pal[pen[k]]) : 0x181842, sum) < far_off(pen[best] ? rgb555(pal[pen[best]]) : 0x181842, sum)) best = k;
			p->pen[y * PW + x] = (uint8_t)pen[best];
		}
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
			s->same = 0; s->settled = s->begun = false;
		}
		if (hp > 0) {   /* its colours (beaten, its place among the palettes is soon another's) */
			uint16_t now[16];
			foe_colours(m, colours_of(m, o), now);
			if (memcmp(now, s->now, sizeof(now))) { memcpy(s->now, now, sizeof(now)); s->same = 0; }
			int bright = 0;
			for (int k = 1; k < 16; k++) bright += (now[k] & 31) + (now[k] >> 5 & 31) + (now[k] >> 10 & 31);
			const int x = (int16_t)r16(m, o + 0x22);
			const bool good = bright >= 375 && x >= 100 && x <= 412;
			if (!good) s->same = 0;   /* (in the dark; or out of sight, where its place among the palettes may be another's) */
			else if (s->same < SETTLED && ++s->same == SETTLED) { s->settled = true; memcpy(kind_pal[kind], now, sizeof(now)); kind_known[kind] = true; }
			if (s->same >= SETTLED) memcpy(s->pal, now, sizeof(now));
			else if (!s->settled && !s->begun) {   /* (till then, those of the last of its kind, or the first it is seen in) */
				const Pose *ps = pose_of(kind);
				int like = kind_known[kind] ? kind : -1;
				for (int k = ps ? ps->first : 0; ps && like < 0 && !good && k <= ps->last; k++) if (kind_known[k]) like = k;   /* (or one like it) */
				memcpy(s->pal, like >= 0 ? kind_pal[like] : now, sizeof(now));
				s->begun = good;
			}
		}
		if (hp > 0) {
			const uint32_t key = portrait_key(m, o);
			Portrait *p = portrait_find(key);
			if (p) p->used = ++portrait_clock;
			else portrait_make(m, o, key);
		}
		if (hp < s->hp && s->hp > 0 && !fresh && pose_of(kind)) {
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
			if (foe[p].on && foe[p].obj == i && foe[p].gen == s->gen) { foe[p].hp = hp; foe[p].full = s->full; memcpy(foe[p].pal, s->pal, sizeof(s->pal)); }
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
