/*
 * enemy_bar.c - the "Enemy Health" display aid, in the manner of Final Fight: when a player hits an enemy,
 * that enemy's face and a life bar come up under that player's part of the game's HUD, and stay about five
 * seconds after the last hit (hitting another enemy shows that one instead). Each player has their own.
 *
 * It only reads the game's memory: an enemy remembers the kind of whoever hit it last at +0x57 (the players'
 * kinds 0-4 are their characters, which no two players share), and its health is the word at +0x6e. The face
 * is cut from the top of the picture the enemy was showing when it was first seen (its sprite definitions,
 * drawn here in its own colours), so nothing of the game's art is kept anywhere but in memory.
 */
#include "app.h"
#include "game.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#define SHOW_FRAMES 300          /* five seconds after the last hit */
#define FACE 10                  /* the face's square, in the board's dots: as big as the HUD's own portraits (12 with the frame) */
#define CROP 16                  /* the square cut from the figure about its head, shrunk to FACE: the whole head, as the HUD's portraits show */
#define BAR_LEN 48
#define STEADY 12
#define SLOTS 0x80               /* the objects E0000-E7F00 (enemies are E0300 on) */

typedef struct {
	uint8_t kind;                /* +0x5a; 0xff: nobody here */
	uint8_t slot_pal;            /* +0x11: its colours */
	uint8_t attacker;            /* +0x57 when last looked at */
	int16_t health, max;
	uint16_t defs[6];            /* the sprite definitions of the first picture it was seen at standing on the floor, not attacking */
	uint8_t ndefs;
	uint8_t quality;             /* how good a face that picture gives (face_of), for the stand-in */
	uint32_t rgb[16];            /* its colours then (not a hit's flash, which may come later) */
	uint8_t steady;              /* frames in a row it has stood on the floor, not attacking or hit, in the same colours */
	uint32_t pal_sum;            /* its colours last frame, summed (a fade changes them every frame) */
	uint32_t serial;             /* which one in this place: a new one each time someone comes into it */
	bool final;                  /* the face was taken after STEADY such frames (until then, a first one stands in) */
} Seen;

typedef struct {
	bool on;
	uint32_t obj;
	uint8_t kind, slot_pal;
	uint32_t serial;             /* the one it follows (not the next to come into that place) */
	int16_t health, max;
	uint16_t defs[6];
	uint8_t ndefs;
	uint32_t rgb[16];
	bool final;
	uint64_t until;
} Panel;

static Seen seen[SLOTS];
/* the steady face of each kind of enemy once one has shown it: the others of that kind (the same pictures, in their
 * own colours) have it from the start, even if they are hit before they ever stand still */
static struct { uint16_t defs[6]; uint8_t ndefs; } kind_face[256];
static char kind_stage[8];       /* the stage those are for: the kinds' numbers mean other enemies in another stage */
static Panel panel[GAME_PLAYERS];
static uint64_t last_frame = ~0ull;

static uint16_t r16(const M92 *m, uint32_t a) { return (uint16_t)(m->ram[a & 0xffff] | (m->ram[(a + 1) & 0xffff] << 8)); }

static void forget(void)
{
	for (int i = 0; i < SLOTS; i++) seen[i].kind = 0xff;
	memset(kind_face, 0, sizeof(kind_face));
	memset(kind_stage, 0, sizeof(kind_stage));
	memset(panel, 0, sizeof(panel));
}

/* the defs of the picture an object is showing just now (its script is at a picture record), or 0 of them */
static int picture_defs(const M92 *m, uint32_t obj, uint16_t *defs, int max)
{
	const uint32_t rec = ((uint32_t)r16(m, obj + 0x32) << 4) + r16(m, obj + 0x30);
	if (rec + 0x40 >= 0x100000 || m->rom[rec] >= 0xeb || !m->rom[rec + 0xc] || m->rom[rec + 0xc] > 4) return 0;
	int n = 0;
	uint32_t q = rec + 0xe;
	for (int list = 0; list < m->rom[rec + 0xc] && n < max; list++) {
		const int count = m->rom[q];
		for (int i = 0; i < count && i < 6 && n < max; i++) {
			const unsigned def = m->rom[q + 1 + 2 * i] | (m->rom[q + 2 + 2 * i] << 8);
			if (def >= 0x100) defs[n++] = (uint16_t)def;
		}
		q += 1 + 2u * (unsigned)count;
	}
	return n;
}

/* ---- the face ------------------------------------------------------------------------------------------ */
#define PW 160
#define PH 160
static uint8_t pens[PH][PW];   /* the picture, feet on the bottom row, its centre line in the middle */

static void render(M92 *m, const uint16_t *defs, int n)
{
	memset(pens, 0, sizeof(pens));
	for (int d = 0; d < n; d++) {
		const unsigned defp = defs[d];
		const uint32_t seg = (defp & 1) ? 0x70400u : 0x60400u;
		const uint8_t *rom = m->rom;
		int count = rom[seg + defp];
		uint32_t e = seg + (defp & ~1u) + 2;
		if (count > 40) continue;
		for (int i = 0; i < count; i++, e += 8) {
			const int yoff = (int16_t)(rom[e] | (rom[e + 1] << 8)), xoff = (int16_t)(rom[e + 2] | (rom[e + 3] << 8));
			const unsigned code = rom[e + 4] | (rom[e + 5] << 8), attr = rom[e + 6] | (rom[e + 7] << 8);
			const int rows = 1 << ((attr >> 1) & 3), cols = 1 << ((attr >> 3) & 3), fx = (attr >> 8) & 1, fy = (attr >> 9) & 1;
			for (int col = 0; col < cols; col++)
				for (int r = 0; r < rows; r++) {
					const uint8_t *t = m92_sprite_tile(m, (code + 8u * (unsigned)col + (unsigned)(fy ? r : rows - 1 - r)) & 0x7fff);
					const int tx = xoff + 16 * (fx ? cols - 1 - col : col), base = yoff + 16 * r;
					for (int py = 0; py < 16; py++)
						for (int px = 0; px < 16; px++) {
							const uint8_t pen = t[(fy ? 15 - py : py) * 16 + (fx ? 15 - px : px)];
							const int X = PW / 2 + tx + px, Y = PH - 1 - (base + 15 - py);
							if (pen && X >= 0 && X < PW && Y >= 0 && Y < PH) pens[Y][X] = pen;
						}
				}
			if (cols > 1) { i += cols - 1; e += 8u * (unsigned)(cols - 1); }
		}
	}
}

/* the face into a FACE x FACE square of pens (0: nothing): the top of the figure, about its head. Says how good a
 * face it is: 0 none, 1 something, 2 a head found but the square not well filled, 3 a head filling the square */
static int face_of(M92 *m, const uint16_t *defs, int n, uint8_t out[FACE][FACE])
{
	memset(out, 0, FACE * FACE);
	if (!n) return 0;
	render(m, defs, n);
	/* the body's line: the middle of the figure's lower half (legs and trunk; arms and weapons reach out from it) */
	int y_top = -1, y_bot = -1;
	for (int y = 0; y < PH; y++) for (int x = 0; x < PW; x++) if (pens[y][x]) { if (y_top < 0) y_top = y; y_bot = y; }
	if (y_top < 0) return 0;
	long sum = 0, cnt = 0;
	for (int y = (y_top + y_bot) / 2; y <= y_bot; y++) for (int x = 0; x < PW; x++) if (pens[y][x]) { sum += x; cnt++; }
	const int body = cnt ? (int)(sum / cnt) : PW / 2;
	/* each row's widest run of dots, if it is within 12 of that line (a blade held out or up beside the head is not) */
	int w[PH], mid[PH];
	for (int y = 0; y < PH; y++) {
		int b0 = 0, b1 = -1, r0 = -1;
		for (int x = 0; x <= PW; x++) {
			const bool on = x < PW && pens[y][x];
			if (on && r0 < 0) r0 = x;
			if (!on && r0 >= 0) {
				const int mm = (r0 + x - 1) / 2;
				if (x - 1 - r0 > b1 - b0 && mm - body <= 12 && body - mm <= 12) { b0 = r0; b1 = x - 1; }
				r0 = -1;
			}
		}
		w[y] = b1 - b0 + 1; mid[y] = (b0 + b1) / 2;
	}
	/* the head's top: the first of four rows whose run is at least 8 wide (a club or a blade held up is thinner) */
	int top = -1;
	for (int y = y_top; y + 3 <= y_bot && top < 0; y++) if (w[y] >= 8 && w[y + 1] >= 8 && w[y + 2] >= 8 && w[y + 3] >= 8) top = y;
	const bool head = top >= 0;
	if (top < 0) top = y_top;
	/* the head's middle: the middle of those runs in its first rows */
	sum = 0; cnt = 0;
	for (int y = top; y < top + CROP / 2 + 2 && y <= y_bot; y++) if (w[y] > 0) { sum += mid[y]; cnt++; }
	const int cx = cnt ? (int)(sum / cnt) : body;
	/* from just under the top of the head (the face, not the hat), shrunk to FACE: each dot of it the pen most of
	 * its part of the square has (the darkest of the ties, keeping the outlines) */
	const int x0 = cx - CROP / 2;
	int y0 = top + 1 + CROP / 8, dots = 0;
	for (int pass = 0; pass < 2; pass++) {
	/* (the second time a quarter higher, if the first was all figure: inside a silhouette, no head's outline) */
	if (pass) { if (dots < FACE * FACE) break; y0 -= CROP / 4; }
	dots = 0;
	for (int y = 0; y < FACE; y++)
		for (int x = 0; x < FACE; x++) {
			const int sy0 = y0 + y * CROP / FACE, sy1 = y0 + (y + 1) * CROP / FACE;
			const int sx0 = x0 + x * CROP / FACE, sx1 = x0 + (x + 1) * CROP / FACE;
			int votes[16] = { 0 }, best = 0;
			for (int sy = sy0; sy < sy1; sy++)
				for (int sx = sx0; sx < sx1; sx++)
					votes[sy >= 0 && sy < PH && sx >= 0 && sx < PW ? pens[sy][sx] & 15 : 0]++;
			for (int c = 1; c < 16; c++) if (votes[c] > votes[best] || (votes[c] == votes[best] && best && c < best)) best = c;
			if (votes[0] > votes[best] * 2) best = 0;
			out[y][x] = (uint8_t)best;
			dots += best != 0;
		}
	}
	int used = 0, seen_pen[16] = { 0 };
	for (int y = 0; y < FACE; y++) for (int x = 0; x < FACE; x++) if (out[y][x] && !seen_pen[out[y][x]]++) used++;
	/* (a few colours only: a blade, a sleeve, the back of a hat; not a face) */
	/* (under a quarter of the square: mostly ground, no face; all of it: inside a body, no head's outline) */
	if (dots * 4 < FACE * FACE) return 0;
	return !head || used < 3 || dots == FACE * FACE ? 1 : dots * 3 < FACE * FACE * 2 ? 2 : 3;
}

/* a face mostly near black is no face: the iron pot, the spear racks and such things that can be hit */
static bool face_dark(const uint8_t f[FACE][FACE], const uint32_t *rgb)
{
	int dots = 0, dark = 0;
	for (int y = 0; y < FACE; y++)
		for (int x = 0; x < FACE; x++) {
			if (!f[y][x]) continue;
			const uint32_t c = rgb[f[y][x] & 15];
			dots++;
			dark += ((c >> 16) & 0xff) < 0x48 && ((c >> 8) & 0xff) < 0x48 && (c & 0xff) < 0x48;
		}
	return !dots || dark * 10 >= dots * 6;
}

/* the game's own names for what an object is doing (GameActor.state): things that can be hit but are not enemies */
static bool is_prop(const char *st)
{
	static const char *const props[] = { "TK8", "TK9", "KNIFE", "IWA", "TORI", "BOMATR" };   /* barrels, a knife, a rock... */
	for (size_t i = 0; i < sizeof(props) / sizeof(props[0]); i++)
		if (!strncmp(st, props[i], 8)) return true;
	return false;
}

/* ...and an enemy walking or standing (the pose its face is taken from), not grabbing, throwing, jumping, hit or
 * falling: T1FUT, T1_SIT, T7WAIT, T5MOV, TK3KIH, TEKI4, TK2, B2FUT */
static bool calm_pose(const char *st)
{
	char s[9];
	memcpy(s, st, 8); s[8] = 0;
	for (int i = 7; i >= 0 && (s[i] == ' ' || !s[i]); i--) s[i] = 0;
	if (is_prop(s)) return false;
	if (strstr(s, "FUT") || strstr(s, "_SIT") || strstr(s, "WAIT") || strstr(s, "MOV") || strstr(s, "KIH")) return s[0] == 'T' || s[0] == 'B';
	const char *d = !strncmp(s, "TEKI", 4) ? s + 4 : !strncmp(s, "TK", 2) ? s + 2 : NULL;
	if (!d || !*d) return false;
	for (; *d; d++) if (*d < '0' || *d > '9') return false;
	return true;
}

/* ---- each frame ---------------------------------------------------------------------------------------- */
static void watch(M92 *m)
{
	const int in = game_active_players(m);
	int seat_of_kind[8];
	for (int k = 0; k < 8; k++) seat_of_kind[k] = -1;
	for (int p = 0; p < GAME_PLAYERS; p++)
		if (in & (1 << p)) { const int k = m->ram[(0x8500 + 0x100 * p + 0x5a) & 0xffff]; if (k < 8) seat_of_kind[k] = p; }
	char stage[8];
	for (int i = 0; i < 8; i++) stage[i] = (char)m->ram[(0xe000a + (unsigned)(i ^ 1)) & 0xffff];
	if (memcmp(stage, kind_stage, 8)) { memset(kind_face, 0, sizeof(kind_face)); memcpy(kind_stage, stage, 8); }
	static GameActor act[GAME_MAX_ACTORS];
	const int n = game_actors(m, act, GAME_MAX_ACTORS);
	bool here[SLOTS] = { 0 };
	for (int i = 0; i < n; i++) {
		const GameActor *a = &act[i];
		if (a->player >= 0) continue;
		const int s = (int)((a->obj - 0xe0000) >> 8);
		if (s < 0 || s >= SLOTS) continue;
		here[s] = true;
		Seen *e = &seen[s];
		const uint8_t kind = m->ram[(a->obj + 0x5a) & 0xffff];
		const int16_t h = (int16_t)a->health;
		if (e->kind != kind || h > e->max + 0) {
			/* someone new in this place (or the same, given its health again: a training dummy) */
			const bool fresh = e->kind != kind;
			if (fresh) {
				static uint32_t serials;
				e->serial = ++serials;
				e->kind = kind;
				e->ndefs = 0;
				e->quality = 0;
				e->steady = 0;
				e->final = false;
				e->max = 0;
				e->attacker = m->ram[(a->obj + 0x57) & 0xffff];
			}
			if (h > e->max) e->max = h;
			e->health = h;
		}
		const uint8_t pal = m->ram[(a->obj + 0x11) & 0xffff];
		uint32_t pal_sum = 0;
		for (int c = 1; c < 16; c++) pal_sum = pal_sum * 31 + m->palette[(pal * 16u + (unsigned)c) & 0x1fff];
		const bool still = calm_pose(a->state) && !a->attack && a->z == 0 && a->hurt != 0xff && pal == e->slot_pal && h >= e->health && pal_sum == e->pal_sum;
		e->pal_sum = pal_sum;
		e->steady = still ? (uint8_t)(e->steady < 255 ? e->steady + 1 : 255) : 0;
		e->slot_pal = pal;
		/* its face. The one it keeps: from its picture once it has stood a while (walking or standing, not as it comes in
		 * out of the dark, flashes from a hit or grabs someone), or the one another of its kind kept in this stage. Until
		 * then a stand-in: the best its pictures on the screen have given, a calm one before others as good */
		const bool on_screen = a->x >= 8 && a->x < M92_SCREEN_W - 8;
		const bool no_flash = pal == e->slot_pal && pal_sum == e->pal_sum && h >= e->health;
		if (!e->final && ((on_screen && no_flash) || !e->ndefs)) {
			uint32_t rgb[16];
			int lit = 0;   /* (colours still dark: it is coming in out of the shade, or the stage is fading in) */
			for (int c = 0; c < 16; c++) {
				const unsigned v = m->palette[(pal * 16u + (unsigned)c) & 0x1fff];
				rgb[c] = ((v & 31) << 3) << 16 | (((v >> 5) & 31) << 3) << 8 | (((v >> 10) & 31) << 3);
				lit += c && ((v & 31) > 12 || ((v >> 5) & 31) > 12 || ((v >> 10) & 31) > 12);
			}
			/* (with no face at all, any it has that is not dark: hit as the stage fades in, say, and beaten before it is
			 * calm; a hit's black flash is waited out) */
			const bool good_light = on_screen && no_flash && lit >= 4;
			if (good_light || !e->ndefs) {
				uint16_t d[6];
				int nd = 0, quality = 0;
				bool final = false;
				if (kind_face[kind].ndefs && good_light) { nd = kind_face[kind].ndefs; memcpy(d, kind_face[kind].defs, sizeof(d)); final = true; quality = 4; }
				else {
					nd = picture_defs(m, a->obj, d, 6);
					static uint8_t f[FACE][FACE];
					quality = nd ? face_of(m, d, nd, f) : 0;
					if (quality && face_dark(f, rgb)) quality = 0, nd = 0;
					if (!good_light && quality) quality = 1;
					final = good_light && still && e->steady >= STEADY && quality >= 2;
					if (still && quality >= 2) quality++;   /* (calm beats as good a face in another pose) */
					if (final) quality = 4;
				}
				bool any = false;   /* (all black: its colours are not there yet) */
				for (int c = 1; c < 16 && !any; c++) any = (rgb[c] & 0xffffff) != 0;
				if (nd && any && (final || quality > e->quality || (quality == e->quality && still))) {
					e->ndefs = (uint8_t)nd;
					e->quality = (uint8_t)quality;
					memcpy(e->defs, d, sizeof(d));
					memcpy(e->rgb, rgb, sizeof(rgb));
					e->final = final;
					if (final && !kind_face[kind].ndefs) { kind_face[kind].ndefs = (uint8_t)nd; memcpy(kind_face[kind].defs, d, sizeof(d)); }
				}
			}
		}
		/* a hit: its health went down. Whose: the kind of the last to hit it */
		const uint8_t by = m->ram[(a->obj + 0x57) & 0xffff];
		if (h < e->health) {
			const int p = by < 8 ? seat_of_kind[by] : -1;
			if (p >= 0 && !is_prop(a->state)) {
				Panel *q = &panel[p];
				q->on = true;
				q->obj = a->obj;
				q->kind = kind;
				q->serial = e->serial;
				q->slot_pal = e->slot_pal;
				q->max = e->max > 0 ? e->max : 1;
				q->ndefs = e->ndefs;
				memcpy(q->defs, e->defs, sizeof(q->defs));
				memcpy(q->rgb, e->rgb, sizeof(q->rgb));
				q->final = e->final;
				q->until = m->frame_number + SHOW_FRAMES;
			}
		}
		e->health = h;
		e->attacker = by;
	}
	for (int s = 0; s < SLOTS; s++) if (!here[s]) seen[s].kind = 0xff;
	/* each panel follows its enemy's health while it is still the one in that place */
	for (int p = 0; p < GAME_PLAYERS; p++) {
		Panel *q = &panel[p];
		if (!q->on) continue;
		if (!(in & (1 << p)) || m->frame_number >= q->until) { q->on = false; continue; }
		const Seen *e = &seen[(q->obj - 0xe0000) >> 8];
		if (e->kind == q->kind && e->serial == q->serial) {
			q->health = e->health;
			if (e->max > q->max) q->max = e->max;
			if (!q->final && e->ndefs) {   /* (a stand-in face follows its latest calm picture until the steady one) */
				q->ndefs = e->ndefs; q->final = e->final;
				memcpy(q->defs, e->defs, sizeof(q->defs)); memcpy(q->rgb, e->rgb, sizeof(q->rgb));
			}
		}
		else if (q->health > 0) q->health = 0;   /* (gone: beaten) */
	}
}

/* where the game is drawing player p's health bar just now (its left end), or -1: in a game for four each player
 * has an 80-dot place; in a game for two, the second player's is at the right */
int enemy_bar_hud_left(const uint32_t *fb, int p)
{
	const int places[2] = { 24 + 80 * p, p == 1 ? 264 : -1 };
	for (int k = 0; k < 2; k++) {
		if (places[k] < 0) continue;
		bool there = true;
		for (int x = places[k] + 2; x < places[k] + 12 && there; x++)
			there = (fb[17 * M92_SCREEN_W + x] & 0xffffff) == 0x9cadff && (fb[23 * M92_SCREEN_W + x] & 0xffffff) == 0x9cadff;
		if (there) return places[k];
	}
	return -1;
}

static void px(uint32_t *fb, int x, int y, uint32_t c)
{
	if (x >= 0 && x < M92_SCREEN_W && y >= 0 && y < M92_SCREEN_H) fb[y * M92_SCREEN_W + x] = c;
}

/* once a frame the game runs (not only those drawn: "stood still for a while" counts frames) */
void enemy_bar_tick(App *a)
{
	M92 *m = a->m;
	if (!m) return;
	static int dbg = -1;
	if (dbg < 0) dbg = getenv("HOOK_DEBUG_SHOW") && (atoi(getenv("HOOK_DEBUG_SHOW")) & GSHOW_HEALTH);
	if (!dbg && !(display_aids(a) & GSHOW_HEALTH)) { last_frame = ~0ull; return; }
	/* a jump back (a reset, a state loaded, a rewind) forgets everyone; an online game's few frames played again after
	 * a late input are not watched twice */
	if (last_frame != ~0ull && m->frame_number + 30 < last_frame) forget();
	else if (last_frame != ~0ull && m->frame_number <= last_frame) return;
	if (game_stage_playing(m)) watch(m);
	last_frame = m->frame_number;
}

void enemy_bar_draw(App *a, uint32_t *fb)
{
	M92 *m = a->m;
	if (!m) return;
	if (!game_stage_playing(m)) return;
	/* below the HUD's frame; a little lower with Plus's super bar there */
	const int y0 = 36;
	for (int p = 0; p < GAME_PLAYERS; p++) {
		const Panel *q = &panel[p];
		if (!q->on) continue;
		const int hx = enemy_bar_hud_left(fb, p);
		if (hx < 0) continue;
		/* (under the HUD's portrait; kept on the screen at the right, where a game for two puts the second player) */
		const int panel_w = FACE + 2 + 4 + BAR_LEN + 2;
		int x0 = hx - 13 < 0 ? 0 : hx - 13;   /* (the face under the HUD's portrait, the same size) */
		if (x0 > M92_SCREEN_W - panel_w) x0 = M92_SCREEN_W - panel_w;
		/* the face, in a frame like the game's portrait boxes; none until it has one (an empty box looks broken; a few
		 * dots of something else are not a face either) */
		static uint8_t face[FACE][FACE];
		if (!face_of(m, q->defs, q->ndefs, face) || face_dark(face, q->rgb)) continue;   /* (no face yet, or not an enemy: no panel) */
		/* (behind a face in the ground's own colours, such as the blue shadow men's, a lighter ground: it would be lost) */
		long diff = 0, n_d = 0;
		for (int y = 0; y < FACE; y++)
			for (int x = 0; x < FACE; x++)
				if (face[y][x]) {
					const uint32_t c = q->rgb[face[y][x] & 15];
					diff += abs((int)((c >> 16) & 0xff) - 0x18) + abs((int)((c >> 8) & 0xff) - 0x18) + abs((int)(c & 0xff) - 0x42);
					n_d++;
				}
		const uint32_t ground = n_d && diff / n_d < 100 ? 0x8c9cc6 : 0x181842;
		for (int y = -1; y <= FACE; y++)
			for (int x = -1; x <= FACE; x++) {
				uint32_t c;
				if (x < 0 || y < 0 || x == FACE || y == FACE) c = 0x9cadff;
				else {
					const uint8_t pen = face[y][x];
					c = pen ? q->rgb[pen & 15] : ground;
				}
				px(fb, x0 + 1 + x, y0 + 1 + y, c);
			}
		/* the life bar beside it, as the game's health bar is drawn, in red and yellow */
		static const uint32_t fill_c[5] = { 0x943100, 0xf76b00, 0xffde5a, 0xf76b00, 0x943100 };
		static const uint32_t none_c[5] = { 0x181842, 0x212152, 0x29295a, 0x212152, 0x181842 };
		const int bx = x0 + FACE + 4, by = y0 + 1 + (FACE - 8) / 2;
		const int h = q->health > 0 ? q->health : 0;
		const int fill = h >= q->max ? BAR_LEN : h * BAR_LEN / q->max + (h > 0 && h * BAR_LEN < q->max ? 1 : 0);
		const bool low = h > 0 && h * 4 <= q->max && (m->ram[0x14] & 8);
		for (int y = 0; y < 8; y++)
			for (int x = -1; x <= BAR_LEN; x++) {
				uint32_t c;
				if (y == 7) c = 0x313194;
				else if (x < 0 || x == BAR_LEN) c = y == 0 || y == 6 ? 0x313194 : 0x9cadff;
				else if (y == 0 || y == 6) c = 0x9cadff;
				else c = x < fill ? (low ? 0xffffff : fill_c[y - 1]) : none_c[y - 1];
				px(fb, bx + x, by + y, c);
			}
	}
}
