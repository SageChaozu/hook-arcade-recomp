/*
 * plus_random.c - Plus: the randomizer (see plus_random.h).
 *
 * How the game says who comes (found by reading the program; all of it data):
 *
 *   arrivals   2040:8528 + 4 * scene -> the scene's list, by scroll position:
 *              11 bytes (x, x offset, depth, height and flags, a "who" table in
 *              5040, a byte), or 12 with bit 15 of x set: one that comes some
 *              time after the screen has stopped there. A list ends with FFFF.
 *   who        16 words: for one to four players and the four ranks, a record
 *              in 5040 (FFFF: nobody that time).
 *   record     a far pointer to the script that sets the newcomer up, a count,
 *              and that many bytes it is given. The script begins by saying what
 *              kind it is (FD 5A 00 kind): 0-17 the pirates, three of each of six
 *              families (T1, TK2 ... TK6: the kind's place in its family is its
 *              strength), 18-26 pirates who come their own way (down a rope, out
 *              of a barrel...), 27-36 the bosses, 65 a thing to pick up (OMAKE).
 *
 * The randomizer writes new who tables into free program ROM and points the
 * arrivals at them: for each that was a pirate of the six families coming the
 * ordinary way, another family (the same strength, or any), so a group's size,
 * place and timing are the game's own. Only records the game itself uses for a
 * pirate walking in from the edge of the screen are given out: what they are
 * handed says how they come, and those are the ones that suit any place.
 * A group is the arrivals at one stop of the screen, or those walking in close
 * together; the arrivals of a boss scene from the boss's place on are the
 * boss's company. The colours are a grade put on the finished picture, as the
 * light of another time of day or weather would fall on it: everything but the
 * score panel (playfield 0).
 */
#include "plus_random.h"
#include "game.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S2 0x20400u                 /* segment 2040: the scenes' tables */
#define T_ARRIVE 0x8528u
#define WHO_SEG 0x50400u            /* segment 5040: who tables and records */
#define FREE_FROM 0x5ca00u          /* free program ROM in 5040 (0xFF in the game's) for the new who tables */
#define FREE_TO 0x603f0u
#define SCENES 16
#define MAX_ARRIVE 320
#define FAMILIES 6
#define KIND_ITEM 65
#define POOL 24
#define ITEMS 128

static uint16_t rd16(const uint8_t *p, uint32_t a) { return (uint16_t)(p[a] | (p[a + 1] << 8)); }
static void wr16(uint8_t *p, uint32_t a, uint16_t v) { p[a] = (uint8_t)v; p[a + 1] = (uint8_t)(v >> 8); }
static uint32_t far_at(const uint8_t *p, uint32_t a) { return ((uint32_t)rd16(p, a + 2) << 4) + rd16(p, a); }

/* the seed's dice: the same question always has the same answer, and each part of the randomizer asks its own
 * questions (so turning one part off does not change what the others do) */
enum { Q_TYPES = 1, Q_FAMILY, Q_PICK, Q_RECORD, Q_STRENGTH, Q_ITEM, Q_LOOK, Q_ORDER };
static uint32_t dice(uint32_t seed, uint32_t what, uint32_t a, uint32_t b)
{
	uint32_t h = seed ^ (what * 0x9e3779b9u);
	h ^= a * 0x85ebca6bu;
	h = (h ^ (h >> 16)) * 0x7feb352du;
	h ^= b * 0xc2b2ae35u;
	h = (h ^ (h >> 15)) * 0x846ca68bu;
	return h ^ (h >> 16);
}

/* what kind a record brings (-1: it does not say) */
static int kind_of(const uint8_t *p, uint16_t rec)
{
	const uint32_t r = WHO_SEG + rec;
	if (r + 8 > 0x100000) return -1;
	uint32_t a = far_at(p, r);
	for (int i = 0; i < 32 && a + 8 < 0x100000; i++) {
		if (p[a] == 0xfb) a += 7;                                                     /* a name */
		else if (p[a] == 0xfd && p[a + 1] == 0x5a && p[a + 2] == 0) return p[a + 3];  /* the kind */
		else if (p[a] == 0xfd) a += 4;                                                /* another byte set */
		else if (p[a] == 0xfe) a += 5;                                                /* a word set */
		else return -1;
	}
	return -1;
}
static int rec_count(const uint8_t *p, uint16_t rec) { return p[WHO_SEG + rec + 4]; }
static int rec_arg(const uint8_t *p, uint16_t rec, int i) { return p[WHO_SEG + rec + 5 + i]; }

typedef struct {
	uint32_t at;                    /* where the entry is */
	uint16_t x, who;
	int16_t dx;
	bool timed;
	int8_t cls;                     /* C_* */
	int group;
} Arr;
enum { C_OTHER, C_PIRATE, C_ITEM, C_BOSS };

static Arr arr[SCENES][MAX_ARRIVE];
static int narr[SCENES];
static uint16_t pool[FAMILIES][3][POOL];      /* records of each family and strength, as the game hands them out at the edges */
static int npool[FAMILIES][3];
static uint16_t items[ITEMS];                 /* things to pick up */
static int nitems;
static int changed_enemies, changed_helpers, changed_items;

void plus_random_counts(int *enemies, int *helpers, int *items_)
{
	*enemies = changed_enemies;
	*helpers = changed_helpers;
	*items_ = changed_items;
}

static void add(uint16_t *list, int *n, uint16_t v)
{
	for (int i = 0; i < *n; i++) if (list[i] == v) return;
	if (*n < POOL) list[(*n)++] = v;
}

/* what an arrival is: a pirate of the six families come the ordinary way, a thing to pick up, a boss, or else */
static int8_t classify(const uint8_t *p, const Arr *e)
{
	int pirates = 0, items_ = 0, others = 0;
	/* (only those who walk in from the screen's edge on the floor: others drop from a height, come out of a door
	 * and so on, by records made for that, and an ordinary pirate put there can stand up on a deck for ever) */
	const bool walks_in = (e->dx == 64 || e->dx == 448) && (rd16(p, e->at + 6) & 0x3fff) == 0;
	for (int i = 0; i < 16; i++) {
		const uint16_t r = rd16(p, WHO_SEG + e->who + 2u * (unsigned)i);
		if (r == 0xffff) continue;
		const int k = kind_of(p, r), n = rec_count(p, r);
		if (k >= 27 && k <= 36) return C_BOSS;
		if (k >= 0 && k < 18 && walks_in && !(n == 3 && rec_arg(p, r, 2))) pirates++;   /* (a third byte of 1: from above) */
		else if (k == KIND_ITEM && n == 2 && rec_arg(p, r, 1) < 2) items_++;
		else others++;
	}
	if (others) return C_OTHER;
	if (pirates && !items_) return C_PIRATE;
	if (items_ && !pirates) return C_ITEM;
	return C_OTHER;
}

static void read_lists(const uint8_t *p)
{
	memset(npool, 0, sizeof(npool));
	nitems = 0;
	for (int s = 0; s < SCENES; s++) {
		narr[s] = 0;
		uint32_t a = far_at(p, S2 + T_ARRIVE + 4u * (unsigned)s);
		if (a < 0x20000 || a >= 0xff000) continue;
		while (narr[s] < MAX_ARRIVE && a + 12 < 0x100000 && rd16(p, a) != 0xffff) {
			Arr *e = &arr[s][narr[s]++];
			e->at = a;
			e->x = rd16(p, a) & 0x7fff;
			e->timed = (rd16(p, a) & 0x8000) != 0;
			e->dx = (int16_t)rd16(p, a + 2);
			e->who = rd16(p, a + 8);
			e->cls = classify(p, e);
			e->group = -1;
			/* what the game gives out, and to whom */
			for (int i = 0; i < 16; i++) {
				const uint16_t r = rd16(p, WHO_SEG + e->who + 2u * (unsigned)i);
				if (r == 0xffff) continue;
				const int k = kind_of(p, r);
				if (e->cls == C_PIRATE && !e->timed && (e->dx == 64 || e->dx == 448)) add(pool[k / 3][k % 3], &npool[k / 3][k % 3], r);
				if (e->cls == C_ITEM) for (int k = 0; k <= nitems; k++) { if (k == nitems) { if (nitems < ITEMS) items[nitems++] = r; break; } if (items[k] == r) break; }
			}
			a += e->timed ? 12 : 11;
		}
	}
}

/* the groups: the arrivals at one stop (they come in time, all at one x), or walking in close together */
static int make_groups(int s, int *boss_from)
{
	int g = -1, start = -1000;
	bool g_timed = false;
	uint16_t g_x = 0;
	/* the boss is the last to come, in the scenes that end a stage and Hook's own (bosses look in on others, and fight
	 * there among the pirates: those are not boss fights) */
	static const bool boss_scene[SCENES] = { [1] = true, [3] = true, [6] = true, [8] = true, [11] = true, [14] = true, [15] = true };
	*boss_from = 0x7fff;
	for (int i = 0; i < narr[s] && boss_scene[s]; i++)
		if (arr[s][i].cls == C_BOSS && (*boss_from == 0x7fff || arr[s][i].x > *boss_from)) *boss_from = arr[s][i].x;
	for (int i = 0; i < narr[s]; i++) {
		Arr *e = &arr[s][i];
		if (e->cls != C_PIRATE) continue;
		const bool same = g >= 0 && (e->timed ? (g_timed && e->x == g_x) : (!g_timed && e->x - start <= 96));
		if (!same) { g++; start = e->x; g_timed = e->timed; g_x = e->x; }
		e->group = g;
	}
	return g + 1;
}

/* a who table of `fam` in place of `old`: the same players and ranks are given someone, of the same strength
 * (or any, with RND_STRENGTH) */
static bool new_who(const uint8_t *p, uint32_t seed, int s, int i, uint16_t old, int fam, bool any_strength, bool timed, uint16_t out[16])
{
	for (int slot = 0; slot < 16; slot++) {
		const uint16_t r = rd16(p, WHO_SEG + old + 2u * (unsigned)slot);
		if (r == 0xffff) { out[slot] = 0xffff; continue; }
		int st = kind_of(p, r) % 3;
		if (any_strength) st = (int)(dice(seed, Q_STRENGTH, (unsigned)(s << 9 | i), (unsigned)(slot & 3)) % 3);   /* (by rank) */
		/* (the strongest of TK6 stands where he arrives until the screen moves: given out anywhere else, he can wait
		 * off the screen for a screen that waits on him. He is left where the game puts him) */
		int tries = 0;
		while ((!npool[fam][st] || (fam == 5 && st == 2)) && tries++ < 3) st = (st + 2) % 3;
		if (!npool[fam][st] || (fam == 5 && st == 2)) return false;
		/* (one record to a strength in an arrival: tables that come out the same are kept once) */
		out[slot] = pool[fam][st][dice(seed, Q_RECORD, (unsigned)(s << 9 | i), (unsigned)st) % (unsigned)npool[fam][st]];
	}
	return true;
}

/* where the new who tables go: each once (the same table made twice is the first) */
static uint32_t table_at;
static uint16_t put_table(uint8_t *program, const uint16_t t[16])
{
	for (uint32_t a = FREE_FROM; a < table_at; a += 32) {
		bool same = true;
		for (int k = 0; k < 16 && same; k++) same = rd16(program, a + 2u * (unsigned)k) == t[k];
		if (same) return (uint16_t)(a - WHO_SEG);
	}
	if (table_at + 32 > FREE_TO) return 0xffff;
	for (int k = 0; k < 16; k++) wr16(program, table_at + 2u * (unsigned)k, t[k]);
	table_at += 32;
	return (uint16_t)(table_at - 32 - WHO_SEG);
}

static bool all_free(const uint8_t *rom)
{
	for (uint32_t a = FREE_FROM; a < FREE_TO; a++) if (rom[a] != 0xff) return false;
	return true;
}

void plus_random_install(uint8_t *program, const uint8_t *rom, const PlusRules *r)
{
	const uint64_t s35 = plus_seed(r);
	const uint32_t seed = (uint32_t)s35 ^ (uint32_t)(s35 >> 32) * 0x9e3779b1u;
	changed_enemies = changed_helpers = changed_items = 0;
	if (!(r->random & (RND_ENEMIES | RND_BOSS | RND_STRENGTH | RND_ITEMS))) return;
	if (!all_free(rom)) { fprintf(stderr, "plus: the randomizer's room in the program is not free: enemies left as they are\n"); return; }
	read_lists(rom);
	table_at = FREE_FROM;
	const int types_mode = (r->random & RND_TYPES) >> RND_TYPES_SHIFT;
	const int dbg_scene = getenv("HOOK_PLUS_DEBUG_SCENE") ? atoi(getenv("HOOK_PLUS_DEBUG_SCENE")) : -1;
	for (int s = 0; s < SCENES; s++) {
		int boss_from;
		const int ng = make_groups(s, &boss_from);
		for (int g = 0; g < ng; g++) {
			/* the group's first arrival says whether it is a boss's company */
			int first = -1, count = 0;
			for (int i = 0; i < narr[s]; i++) if (arr[s][i].group == g) { if (first < 0) first = i; count++; }
			if (first < 0) continue;
			const bool helpers = arr[s][first].x + 96 >= boss_from;
			const bool mix = helpers ? (r->random & RND_BOSS) != 0 : (r->random & RND_ENEMIES) != 0;
			const bool strength = (r->random & RND_STRENGTH) != 0;
			if (!mix && !strength) continue;
			/* how many kinds, and which */
			int fams[FAMILIES], nf = 0;
			if (mix) {
				int want = types_mode ? (int)(1 + dice(seed, Q_TYPES, (unsigned)s, (unsigned)g) % (unsigned)types_mode)
				                      : (int)(1 + dice(seed, Q_TYPES, (unsigned)s, (unsigned)g) % 3);
				if (want > count) want = count;
				int order[FAMILIES] = { 0, 1, 2, 3, 4, 5 };
				for (int k = FAMILIES - 1; k > 0; k--) {
					const int j = (int)(dice(seed, Q_FAMILY, (unsigned)(s << 8 | g), (unsigned)k) % (unsigned)(k + 1));
					const int t = order[k]; order[k] = order[j]; order[j] = t;
				}
				for (int k = 0; k < FAMILIES && nf < want; k++) {
					bool any = false;
					for (int st = 0; st < 3; st++) any |= npool[order[k]][st] > 0;
					if (any) fams[nf++] = order[k];
				}
				if (!nf) continue;
			}
			/* each kind at least once, then any of them */
			int n = 0;
			for (int i = 0; i < narr[s]; i++) {
				Arr *e = &arr[s][i];
				if (e->group != g) continue;
				int fam;
				if (mix) fam = n < nf ? fams[(n + (int)(dice(seed, Q_ORDER, (unsigned)s, (unsigned)g) % (unsigned)nf)) % nf]
				                      : fams[dice(seed, Q_PICK, (unsigned)(s << 9 | i), 0) % (unsigned)nf];
				else {
					/* (strength only: the family the game put there) */
					const uint16_t r0 = rd16(rom, WHO_SEG + e->who);
					int k = -1;
					for (int slot = 0; slot < 16 && k < 0; slot++) {
						const uint16_t rr = rd16(rom, WHO_SEG + e->who + 2u * (unsigned)slot);
						if (rr != 0xffff) k = kind_of(rom, rr);
					}
					(void)r0;
					if (k < 0) continue;
					fam = k / 3;
				}
				n++;
				uint16_t t[16];
				if (!new_who(rom, seed, s, i, e->who, fam, strength, e->timed, t)) continue;
				const uint16_t at = put_table(program, t);
				if (at == 0xffff) continue;
				wr16(program, e->at + 8, at);
				if (helpers) changed_helpers++; else changed_enemies++;
				if (dbg_scene == s) {
					fprintf(stderr, "plus: scene %d x %d dx %d y %d z %04x%s group %d%s:", s, e->x, e->dx, rd16(rom, e->at + 4),
						rd16(rom, e->at + 6), e->timed ? " timed" : "", g, helpers ? " (boss's)" : "");
					for (int slot = 0; slot < 16; slot += 5) {
						const uint16_t o0 = rd16(rom, WHO_SEG + e->who + 2u * (unsigned)slot);
						if (o0 == 0xffff) { fprintf(stderr, " -"); continue; }
						fprintf(stderr, " %04x(k%d n%d %d,%d)->%04x(k%d n%d %d,%d)", o0, kind_of(rom, o0), rec_count(rom, o0), rec_arg(rom, o0, 0),
							rec_arg(rom, o0, 1), t[slot], kind_of(rom, t[slot]), rec_count(rom, t[slot]), rec_arg(rom, t[slot], 0), rec_arg(rom, t[slot], 1));
					}
					fprintf(stderr, "\n");
				}
			}
		}
		/* things to pick up: another of those that lie the same way */
		if (r->random & RND_ITEMS)
			for (int i = 0; i < narr[s]; i++) {
				Arr *e = &arr[s][i];
				if (e->cls != C_ITEM) continue;
				uint16_t t[16];
				bool ok = true;
				const uint32_t d = dice(seed, Q_ITEM, (unsigned)s, (unsigned)i);
				for (int slot = 0; slot < 16; slot++) {
					const uint16_t rr = rd16(rom, WHO_SEG + e->who + 2u * (unsigned)slot);
					if (rr == 0xffff) { t[slot] = 0xffff; continue; }
					/* (another thing of those the same script brings, lying the same way: a script is how it comes,
					 * on the floor, out of a crate, in someone's hands, and its first byte what it is) */
					uint16_t like[ITEMS];
					int nlike = 0;
					for (int k = 0; k < nitems; k++)
						if (far_at(rom, WHO_SEG + items[k]) == far_at(rom, WHO_SEG + rr) && rec_arg(rom, items[k], 1) == rec_arg(rom, rr, 1))
							like[nlike++] = items[k];
					if (!nlike) { ok = false; break; }
					t[slot] = like[d % (unsigned)nlike];
				}
				if (!ok) continue;
				const uint16_t at = put_table(program, t);
				if (at == 0xffff) continue;
				wr16(program, e->at + 8, at);
				changed_items++;
				if (dbg_scene == s) {
					const uint16_t o0 = rd16(rom, WHO_SEG + e->who);
					fprintf(stderr, "plus: scene %d item x %d dx %d y %d z %04x: %04x(%d,%d)->%04x(%d,%d)\n", s, e->x, e->dx, rd16(rom, e->at + 4), rd16(rom, e->at + 6),
						o0, rec_arg(rom, o0, 0), rec_arg(rom, o0, 1), t[0], rec_arg(rom, t[0], 0), rec_arg(rom, t[0], 1));
				}
			}
	}
	if (getenv("HOOK_PLUS_DEBUG")) {
		fprintf(stderr, "plus: randomizer: %d groups' enemies, %d boss helpers, %d things to pick up; tables to %05x\n",
			changed_enemies, changed_helpers, changed_items, table_at);
		for (int f = 0; f < FAMILIES; f++) fprintf(stderr, "plus:   family %d: %d %d %d records\n", f, npool[f][0], npool[f][1], npool[f][2]);
	}
}

/* ---- the scenery's colours ------------------------------------------------------------------------- */
/* A look: a time of day or a weather, as a grade on the colours (brightness, saturation, the colour of the light,
 * the shadows' tint and a turn of hue small enough that wood stays wood and the sea stays the sea). */
typedef struct { const char *name; float bright, sat, r, g, b, lift_r, lift_g, lift_b, hue; } Look;
static const Look looks[] = {
	{ "the game's own",  1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 0, 0, 0, 0 },
	{ "golden evening",  0.98f, 1.05f, 1.07f, 1.00f, 0.87f, 0.010f, 0.000f, 0.000f, -2 },
	{ "sunset",          0.90f, 1.04f, 1.09f, 0.95f, 0.85f, 0.012f, 0.000f, 0.010f, -2 },
	{ "dusk",            0.80f, 0.86f, 0.94f, 0.95f, 1.03f, 0.000f, 0.004f, 0.025f, 0 },
	{ "moonlit night",   0.66f, 0.66f, 0.85f, 0.93f, 1.10f, 0.000f, 0.008f, 0.035f, 0 },
	{ "overcast",        0.93f, 0.74f, 0.98f, 1.00f, 1.03f, 0.020f, 0.020f, 0.025f, 0 },
	{ "morning haze",    1.02f, 0.86f, 1.02f, 1.02f, 0.99f, 0.045f, 0.042f, 0.040f, 0 },
	{ "bright noon",     1.04f, 1.10f, 1.00f, 1.00f, 0.98f, 0.000f, 0.000f, 0.000f, 0 },
	{ "stormy",          0.80f, 0.76f, 0.95f, 0.99f, 1.04f, 0.000f, 0.006f, 0.020f, 0 },
	{ "autumn",          0.98f, 1.02f, 1.05f, 0.99f, 0.90f, 0.008f, 0.004f, 0.000f, -7 },
	{ "cool morning",    1.00f, 0.94f, 0.97f, 1.00f, 1.05f, 0.010f, 0.016f, 0.025f, 2 },
};
#define NLOOKS ((int)(sizeof(looks) / sizeof(looks[0])))

static uint32_t lut[32768];
static int lut_scene = -1;
static uint32_t lut_seed;

static float clampf(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static void make_lut(const Look *k, float jitter_hue, float jitter_sat)
{
	const float hue = (k->hue + jitter_hue) * 3.14159265f / 180, ch = cosf(hue), sh = sinf(hue), sat = k->sat * jitter_sat;
	for (int v = 0; v < 32768; v++) {
		float r = (float)(v & 31) / 31, g = (float)((v >> 5) & 31) / 31, b = (float)((v >> 10) & 31) / 31;
		/* hue and saturation turned about the grey axis (YIQ), so the brightness of each colour is kept */
		float y = 0.299f * r + 0.587f * g + 0.114f * b, i = 0.596f * r - 0.274f * g - 0.322f * b, q = 0.211f * r - 0.523f * g + 0.312f * b;
		const float i2 = (i * ch - q * sh) * sat, q2 = (i * sh + q * ch) * sat;
		r = y + 0.956f * i2 + 0.621f * q2;
		g = y - 0.272f * i2 - 0.647f * q2;
		b = y - 1.106f * i2 + 1.703f * q2;
		/* the light, its strength, and what fills the shadows */
		r = clampf(r * k->r * k->bright + k->lift_r * (1 - r));
		g = clampf(g * k->g * k->bright + k->lift_g * (1 - g));
		b = clampf(b * k->b * k->bright + k->lift_b * (1 - b));
		lut[v] = ((uint32_t)(r * 255 + 0.5f) << 16) | ((uint32_t)(g * 255 + 0.5f) << 8) | (uint32_t)(b * 255 + 0.5f);
	}
}

void plus_random_picture(M92 *m, const PlusRules *r)
{
	if (!r->on || !(r->random & RND_COLORS) || !game_running(m)) return;
	/* a scene being played: its root task is one of the "STGE.." (stored with its letters swapped in pairs) */
	if (memcmp(&m->ram[0x0a], "TSEG", 4)) return;
	const int scene = m->ram[0x2e];
	const uint64_t s35 = plus_seed(r);
	const uint32_t seed = (uint32_t)s35 ^ (uint32_t)(s35 >> 32) * 0x9e3779b1u;
	if (scene != lut_scene || seed != lut_seed) {
		/* most scenes get another look; now and then one keeps the game's own */
		const uint32_t d = dice(seed, Q_LOOK, (unsigned)scene, 0);
		const int which = d % 8 == 0 ? 0 : 1 + (int)((d >> 3) % (unsigned)(NLOOKS - 1));
		const float jh = (float)((int)(dice(seed, Q_LOOK, (unsigned)scene, 1) % 5) - 2);          /* +-2 degrees more */
		const float js = 0.96f + (float)(dice(seed, Q_LOOK, (unsigned)scene, 2) % 9) / 100;    /* 0.96 to 1.04 */
		make_lut(&looks[which], which ? jh : 0, which ? js : 1);
		lut_scene = scene;
		lut_seed = seed;
		if (getenv("HOOK_PLUS_DEBUG")) fprintf(stderr, "plus: scene %d looks like %s\n", scene, looks[which].name);
	}
	for (int i = 0; i < M92_SCREEN_W * M92_SCREEN_H; i++) {
		const unsigned layer = (m->frame_index[i] >> 13) & 3;
		/* everything in the scene's light: the playfields 1 and 2 (the scene and its far view), the backdrop, and the
		 * people and things in it (the sprites); not playfield 0, the score panel */
		if (layer != 1) {
			/* (from the picture as it is, so that the players' own colours, already put on, are kept) */
			const uint32_t c = m->frame_rgb[i];
			m->frame_rgb[i] = lut[((c >> 19) & 31) | (((c >> 11) & 31) << 5) | (((c >> 3) & 31) << 10)];
		}
	}
}
