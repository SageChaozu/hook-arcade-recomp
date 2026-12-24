/*
 * ng_wide.c - layer 3: the game made ready for a wider screen.
 *
 * What the game does at the screen's edges (found in the World version; the US one has it at the same places,
 * the Japanese one elsewhere, which is why the routine is looked for by its bytes):
 *
 *  - The sprite list (0040:6D4B, World): each object's pieces are put in the list unless the object's X is
 *    outside 0-511. Its X is the screen's plus 96, so everything within 96 dots of either side of the screen
 *    is already drawn: a screen up to 512 wide needs no change there.
 *  - The playfields: new columns of scenery are written 64-95 dots past the right edge as the screen scrolls
 *    (Hook only scrolls forwards), so up to 64 dots each side are always whole.
 *  - The arrivals (0040:AAF8, World; called each frame by the scene): a list for each scene (the table at
 *    2040:8528, a far pointer to each of the 16, in rising order; another table of the scenes follows it), of
 *    records sorted by how far the screen must have scrolled:
 *        +0 when (bit 15: a record of the second kind, 12 bytes long; else 11)  +2 X (its low 9 bits)
 *        +4 Y  +6 height and flags  +8 who comes, for each number of players and difficulty
 *        +10 a byte (the first kind) or a word (the second)
 *    ending at FFFF. Their X is given as the screen's (96 = the left edge), and most come from just off the
 *    screen: 448 (32 dots past the right edge) or 64 (32 before the left one), so on a wider screen they
 *    would appear out of nothing. ng_wide_arrivals moves those beyond the edges further out.
 *
 * Moving them changes the game (they walk in from further away), so it is one of the session's rules,
 * carried with replays and online games (PlusRules.wide); the picture's own width is not.
 */
#include "ng_wide.h"
#include "m92.h"
#include "nv_video.h"
#include <string.h>

#define SCREEN_LEFT 96          /* X of the screen's left edge */
#define SCREEN_RIGHT 416        /* ... and of its right one */
/* No further out than these: the game stops running an actor whose X is under 16 or over 496 (0040:9918, World, in the
 * script player, unless bit 0 of the actor's +0x78 is set): it stands frozen, the scrolling no longer moves it, and
 * later it is taken away and counted out of the scene. Arrivals moved out by 53 (from 448 and 64 to 501 and 11) were
 * there and never came in: a 16:9 game had every such enemy stand out of sight, then vanish. (Setting that bit for
 * them instead let some do what they never do on the board: one of stage 2's went out to 513 and stayed, and the
 * scene waited on it.) 16 dots are kept in hand each side (the scrolling carries a waiting actor further left, and
 * some step about before they come in: with 8, some still went over), which is where a margin of 32 (16:10) puts
 * them anyway: with a wider margin (16:9) they come from there too, and a sliver of one may show at the very edge. */
#define LEFT_MOST 32
#define RIGHT_MOST 480
/* From 0.7.0 the limits themselves are moved out as far as the picture is wider (ng_wide_limits), so everything keeps the
 * distances the board has: an arrival from 32 dots past the edge comes from 32 dots past the wider picture's. (Games made
 * before play back with the limits above: `full` false.) X is kept in 9 bits. */
#define FULL_LEFT_MOST 0
#define FULL_RIGHT_MOST 511
/* ... and one the board brings in on its very edge, or less than this outside it (half of it already seen there), from this far */
#define CLEAR 32

/* (the players' own way in, when one comes back: the camera goes back for players further left than this, on average) */
#define ENTRY_LEFT_MOST 16

static int moved_out(int x, int shift, bool full)
{
	if (!full) {
		if (x >= SCREEN_RIGHT) return x + shift > RIGHT_MOST ? (x > RIGHT_MOST ? x : RIGHT_MOST) : x + shift;
		if (x < SCREEN_LEFT && x > LEFT_MOST + 8) return x < LEFT_MOST + shift ? LEFT_MOST : x - shift;
		return x;
	}
	if (x >= SCREEN_RIGHT) {
		x = (x < SCREEN_RIGHT + CLEAR ? SCREEN_RIGHT + CLEAR : x) + shift;
		return x > FULL_RIGHT_MOST ? FULL_RIGHT_MOST : x;
	}
	if (x < SCREEN_LEFT) {
		x = (x > SCREEN_LEFT - CLEAR ? SCREEN_LEFT - CLEAR : x) - shift;
		return x < FULL_LEFT_MOST ? FULL_LEFT_MOST : x;
	}
	return x;
}

static unsigned rd16(const uint8_t *p, uint32_t a) { return (unsigned)p[a] | (unsigned)p[a + 1] << 8; }

/* the routine's opening: mov ax,2040h / mov es,ax / mov bx,ss:[2Eh] / shl bx,2 / mov ax,es:[bx+TABLE] */
static const uint8_t opening[] = { 0xb8, 0x40, 0x20, 0x8e, 0xc0, 0x36, 0x8b, 0x1e, 0x2e, 0x00, 0xc1, 0xe3, 0x02, 0x26, 0x8b, 0x87 };
/* where it puts the X: mov bx,es:[si+2] / add dx,bx / and dx,1FFh / mov [bp+22h],dx */
static const uint8_t put_x[] = { 0x26, 0x8b, 0x5c, 0x02, 0x03, 0xd3, 0x81, 0xe2, 0xff, 0x01, 0x89, 0x56, 0x22 };

static uint32_t find(const uint8_t *p, uint32_t from, uint32_t to, const uint8_t *what, size_t n)
{
	for (uint32_t a = from; a + n <= to; a++)
		if (!memcmp(p + a, what, n)) return a;
	return 0;
}

/* The players coming back in: their scripts put them at X 64 (32 dots left of the screen) with the script command
 * FE 22 00 lo hi ("the word at +22h = ..."), before the first picture of their jump in (one for each character, at
 * 30000-3A000; the actor is made anew, so the first-run hook below comes too early for it). Any such command putting
 * an actor beyond either edge is moved like the arrivals. */
static int entries(uint8_t *program, int shift, bool full)
{
	int moved = 0;
	for (uint32_t a = 0x30000; a < 0x3a000; a++) {
		if (program[a] != 0xfe || program[a + 1] != 0x22 || program[a + 2] != 0x00) continue;
		const unsigned x = rd16(program, a + 3);
		if (x >= RIGHT_MOST || x <= LEFT_MOST + 8) continue;
		unsigned nx = (unsigned)moved_out((int)x, shift, full);
		if (full && nx < ENTRY_LEFT_MOST && nx != x) nx = ENTRY_LEFT_MOST;
		if (nx == x) continue;
		program[a + 3] = (uint8_t)nx;
		program[a + 4] = (uint8_t)(nx >> 8);
		moved++;
	}
	return moved;
}

int ng_wide_arrivals(uint8_t *program, int shift, bool full)
{
	if (shift <= 0) return 0;
	if (shift > NG_WIDE_MOST) shift = NG_WIDE_MOST;
	/* (the same opening reads other tables too: the one wanted is followed by where the X is put) */
	uint32_t at = 0;
	for (uint32_t from = 0; (at = find(program, from, 0x80000, opening, sizeof(opening))) != 0; from = at + 1)
		if (find(program, at, at + 0x200, put_x, sizeof(put_x))) break;
	if (!at) return -1;
	const uint32_t table = 0x20400u + rd16(program, at + sizeof(opening));
	enum { MOST_LISTS = 128, MOST_RECORDS = 400 };
	uint32_t done[MOST_LISTS];
	int nlists = 0, moved = 0;
	for (int scene = 0; scene < MOST_LISTS; scene++) {
		const uint32_t off = rd16(program, table + 4u * (unsigned)scene), seg = rd16(program, table + 4u * (unsigned)scene + 2);
		if (seg < 0x4000 || seg >= 0x8000) break;   /* (past the table's end: the lists are all in the ROM's 40000-7FFFF) */
		uint32_t a = (seg << 4) + off;
		if (nlists && a <= done[nlists - 1]) break;   /* (the scenes' next table follows: its lists come back down) */
		done[nlists++] = a;
		/* checked whole before anything is changed: sorted, ended, within the ROM */
		unsigned last = 0;
		uint32_t e = a;
		int n = 0;
		for (; n < MOST_RECORDS && e + 12 < 0x80000; n++) {
			const unsigned when = rd16(program, e);
			if (when == 0xffff) break;
			if ((when & 0x7fff) < last) return -1;
			last = when & 0x7fff;
			e += (when & 0x8000) ? 12 : 11;
		}
		if (n == MOST_RECORDS || e + 12 >= 0x80000) return -1;
		for (e = a; rd16(program, e) != 0xffff; e += (rd16(program, e) & 0x8000) ? 12 : 11) {
			const unsigned word = rd16(program, e + 2), x = word & 0x1ff;
			const unsigned nx = (unsigned)moved_out((int)x, shift, full);
			if (nx == x) continue;
			const unsigned w = (word & ~0x1ffu) | nx;
			program[e + 2] = (uint8_t)w;
			program[e + 3] = (uint8_t)(w >> 8);
			moved++;
		}
	}
	if (!nlists) return -1;
	return moved + entries(program, shift, full);
}

/* the limits: the bytes about each, where in them the numbers are, how many of the same there are, and which way each goes
 * (the same list as SOFT_LIMITS in tools/recompile.py, which must know them to translate them) */
typedef struct Limit { const char *bytes; uint8_t n, at[2], times; int8_t way[2]; uint8_t bytes1; } Limit;   /* (bytes1: bit k, the number k is one byte, signed) */
static const Limit limits[] = {
	{ "\x83\x3e\x22\x00\x10\x7c\x0b", 7, { 4 }, 1, { -1 }, 1 },            /* the actors' script player: 16 ... */
	{ "\x81\x3e\x22\x00\xf0\x01\x7f\x03", 8, { 4 }, 1, { 1 } },               /* ... to 496 */
	{ "\x83\x3e\x22\x00\x68\x7f\x0e\xf7\x06\x3a\x00\x00\x80", 13, { 4 }, 1, { -1 }, 1 },   /* the players, the camera held */
	{ "\x81\x3e\x22\x00\x98\x01\x7c\x0e\xf7\x06\x3a\x00\x00\x80", 14, { 4 }, 1, { 1 } },
	{ "\x83\x3e\x22\x00\x78\x7f\x06\xc7\x06\x22\x00\x78\x00", 13, { 4, 11 }, 1, { -1, -1 }, 1 },   /* the players, always: 24 dots inside the picture */
	{ "\x81\x3e\x22\x00\x88\x01\x7c\x06\xc7\x06\x22\x00\x88\x01", 14, { 4, 12 }, 1, { 1, 1 }, 0 },
	{ "\x83\x3e\x22\x00\x78\x7c", 6, { 4 }, 2, { -1 }, 1 },   /* ... and in their throws */
	{ "\x81\x3e\x22\x00\x88\x01\x7f", 7, { 4 }, 2, { 1 }, 0 },
	{ "\x83\x3e\x22\x00\x78\x74", 6, { 4 }, 1, { -1 }, 1 },   /* ... and stopped there */
	{ "\x81\x3e\x22\x00\x88\x01\x74", 7, { 4 }, 1, { 1 }, 0 },
	{ "\x83\x3e\x22\x00\x20\x7f\x06\xc7\x06\x22\x00\x20\x00", 13, { 4, 11 }, 1, { -1, -1 }, 1 },   /* the enemies' steps */
	{ "\x81\x3e\x22\x00\xe0\x01\x7c\x06\xc7\x06\x22\x00\xe0\x01", 14, { 4, 12 }, 1, { 1, 1 }, 0 },
	{ "\x81\x3e\x22\x00\xc0\x01\x73\x09\x83\x3e\x22\x00\x40\x72", 14, { 4, 12 }, 1, { 1, -1 }, 2 },   /* things that are over once out of sight */
	{ "\x81\x3e\x22\x00\xc0\x01\x73\x0b\xf8\xcb\x83\x3e\x22\x00\x40\x72", 16, { 4, 14 }, 1, { 1, -1 }, 2 },
	{ "\x83\x3e\x22\x00\x40\x73\x03", 7, { 4 }, 1, { -1 }, 1 },
	{ "\x83\x3e\x22\x00\x50\x7c", 6, { 4 }, 1, { -1 }, 1 },
	{ "\x81\x3e\x22\x00\xb0\x01\x7e", 7, { 4 }, 1, { 1 }, 0 },
	{ "\x81\x3e\x22\x00\xb0\x01\x73\x0b", 8, { 4 }, 1, { 1 }, 0 },
	{ "\x83\x3e\x22\x00\x50\x72", 6, { 4 }, 1, { -1 }, 1 },
	{ "\x81\x7e\x22\x80\x00\x7f\x02\xf9\xc3", 9, { 3 }, 1, { -1 }, 0 },   /* the camera waits for a player this far behind */
	{ "\x81\x7e\x22\x80\x01\x7c\x02\xf9\xc3", 9, { 3 }, 1, { 1 }, 0 },
	{ "\x83\x3e\x22\x00\x68\x72", 6, { 4 }, 2, { -1 }, 1 },                /* the enemies' looking for someone to hit */
	{ "\x81\x3e\x22\x00\x98\x01\x77", 7, { 4 }, 2, { 1 } },
	{ "\x3d\x80\x00\x7c\x0d\x3d\x80\x01\x7f\x08", 10, { 1, 6 }, 1, { -1, 1 } },   /* the place they pick beside one */
	{ "\x81\x3e\x22\x00\x80\x01\x76\x09\xc7\x06\x22\x00\x80\x01", 14, { 4, 12 }, 3, { 1, 1 } },   /* the bosses' steps */
	{ "\x81\x3e\x22\x00\x80\x00\x73\x06\xc7\x06\x22\x00\x80\x00", 14, { 4, 12 }, 3, { -1, -1 } },
	{ "\x81\x3e\x22\x00\x80\x01\x7c\x15", 8, { 4 }, 1, { 1 } },
	{ "\x81\x3e\x22\x00\x80\x00\x7f\x05", 8, { 4 }, 1, { -1 } },
	{ "\x81\x3e\x22\x00\x80\x01\x73\x13", 8, { 4 }, 1, { 1 } },
	{ "\x81\x3e\x22\x00\x80\x00\x72\x08", 8, { 4 }, 1, { -1 } },
	{ "\x3d\x60\x00\x72\xe0\x3d\xa0\x01\x73\xdb", 10, { 1, 6 }, 1, { -1, 1 } },
};

int ng_wide_limits(uint8_t *program, int shift)
{
	enum { CODE_END = 0x20000, MOST = 64 };
	uint32_t where[MOST];
	uint16_t value[MOST];
	bool byte[MOST];
	int n = 0;
	if (shift <= 0) return 0;
	if (shift > NG_WIDE_MOST) shift = NG_WIDE_MOST;
	for (size_t i = 0; i < sizeof(limits) / sizeof(limits[0]); i++) {
		const Limit *l = &limits[i];
		int times = 0;
		for (uint32_t a = 0; (a = find(program, a, CODE_END, (const uint8_t *)l->bytes, l->n)) != 0; a++, times++)
			for (int k = 0; k < 2 && l->way[k]; k++) {
				if (n == MOST) return -1;
				where[n] = a + l->at[k];
				byte[n] = (l->bytes1 >> k) & 1;
				value[n] = (uint16_t)((byte[n] ? (unsigned)program[where[n]] : rd16(program, where[n])) + (unsigned)(l->way[k] * shift));
				n++;
			}
		if (times != l->times) return -1;
	}
	for (int i = 0; i < n; i++) {
		program[where[i]] = (uint8_t)value[i];   /* (a byte: signed, 16 - 56 at the least) */
		if (!byte[i]) program[where[i] + 1] = (uint8_t)(value[i] >> 8);
	}
	return n;
}

/* ---- the actors' first run -------------------------------------------------------------------------------------- */

#define OBJECTS_LO 0x0300       /* the objects in work RAM (E0000 +): 256 bytes each */
#define OBJECTS_HI 0x9000
#define PLAYERS_LO 0x8500       /* the players' four */
#define PLAYERS_HI 0x8900
#define SEEN 0xff               /* the byte that says the first run is done */
/* Only an actor starting inside a margin is moved, not one just past its outer edge: the arrival lists have already
 * put theirs there (an arrival the game set on the screen's very edge, X 416, comes at 469 with a margin of 53), and
 * moving one of those again took it to the far edge, where the enemies of stage 4's second scene that wait on it never
 * came in (the stage could not be finished). */

static int hook_shift;
static bool hook_full;

/* Where one can walk: the game asks its map of the scenery (kept as it scrolls: 512 dots across, over and over) what is at
 * (AX, DX), AX an X as the actors' (0040:A74C, World). That map holds the scene as far as the board needs it, and past that
 * whatever was there before: one standing there met walls of another place and was pushed about by them (the barrels that
 * fall in at stage 2's end, from 501, were pushed out to 513 and stayed; the scene waited for them). Beyond where the
 * board's own arrivals stand, the ground is taken to go on as it is there. */
#define GROUND_RIGHT 448
/* On the left the map keeps nothing past the arcade's picture once the screen has moved on: the scenery to come is written
 * there (the rocks ahead in stage 2 stood in the way at the picture's left edge). At a scene's start there is what the
 * scene has: a railing (scene 6), a ship's stern (12). But in Hook's ship (scenes 9 and 10) the map begins a little way in,
 * where the floor is drawn right across. */
int ng_wide_ground_x(int scene, int camera, int x)
{
	const int left = camera >= 64 ? 96 : scene == 9 ? 124 : scene == 10 ? 100 : 64;
	return x < left ? left : x > GROUND_RIGHT ? GROUND_RIGHT : x;
}
static uint32_t ground_pc;      /* (0: not found, or a game with the limits of old) */

/* its opening: push dx / callf 0040:.... / mov dx,ds / mov ds,ss:[3Eh] / mov bx,[bx+2] */
static uint32_t find_ground(const uint8_t *p)
{
	static const uint8_t after[] = { 0x40, 0x00, 0x8c, 0xda, 0x36, 0x8e, 0x1e, 0x3e, 0x00, 0x8b, 0x5f, 0x02 };
	for (uint32_t a = 0; (a = find(p, a, 0x20000, after, sizeof(after))) != 0; a++)
		if (p[a - 3] == 0x9a && p[a - 4] == 0x52) return a - 4;
	return 0;
}

static void first_run(NecCpu *cpu)
{
	M92 *m = (M92 *)cpu->hook_ctx;
	const uint32_t pc = (((uint32_t)cpu->sr[1] << 4) + cpu->ip) & 0xfffff;
	if (pc == ground_pc && ground_pc) {
		cpu->rw[0] = (uint16_t)ng_wide_ground_x(m->ram[0x2e], (int16_t)(m->ram[0x64] | m->ram[0x65] << 8), (int16_t)cpu->rw[0]);   /* (AX) */
		return;
	}
	const uint32_t obj = ((uint32_t)cpu->sr[3] << 4) - 0xe0000u;   /* (DS, sr[3] on the V33: the script player runs with it on its actor) */
	if (obj < OBJECTS_LO || obj >= OBJECTS_HI || (obj & 0xff)) return;
	uint8_t *o = &m->ram[obj];
	if (o[SEEN]) return;
	o[SEEN] = 1;
	if (obj >= PLAYERS_LO && obj < PLAYERS_HI) return;
	const int x = (int16_t)(o[0x22] | o[0x23] << 8), sx = x - SCREEN_LEFT, w = SCREEN_RIGHT - SCREEN_LEFT;
	int nx = x;
	if (hook_full) {
		/* (an arrival is out there already, past the wider picture; anyone else starting where that picture now shows them
		 * is moved out of it) */
		if ((sx < 0 && sx >= -hook_shift) || (sx >= w && sx < w + hook_shift)) nx = moved_out(x, hook_shift, true);
	} else if (sx < 0 && sx >= -hook_shift) nx = x - hook_shift < LEFT_MOST ? LEFT_MOST : x - hook_shift;
	else if (sx >= w && sx < w + hook_shift) nx = x + hook_shift > RIGHT_MOST ? RIGHT_MOST : x + hook_shift;
	if (!hook_full && ((nx < x && x <= LEFT_MOST) || (nx > x && x >= RIGHT_MOST))) return;   /* (already as far as it can be) */
	o[0x22] = (uint8_t)nx;
	o[0x23] = (uint8_t)(nx >> 8);
}

void ng_wide_hook(M92 *m, uint32_t actor_entry, int shift, bool full)
{
	if (shift > NG_WIDE_MOST) shift = NG_WIDE_MOST;
	ground_pc = shift > 0 && full ? find_ground(m->rom) : 0;
	m->main.hook_pc2 = ground_pc;
	if (shift <= 0) { m->main.on_hook = NULL; m->main.hook_pc = 0; m->main.hook_ctx = NULL; return; }
	hook_shift = shift;
	hook_full = full;
	m->main.hook_pc = actor_entry;
	m->main.hook_ctx = m;
	m->main.on_hook = first_run;
}

/* ---- scenery ---------------------------------------------------------------------------------------------------

Stage 1, scene 0 (root task "STGE11", scene E002E = 0): its map (World BB00:05A8) begins with the same booth twice (map
columns 0-3 and 4-7, 32 dots each), and the camera (E0064, 8 at the start) begins at column 4: the board's x is the
scene's x less 128 less the camera. Column 3 ends in the left half of a star sign ("DEAR", tiles 0D44-0D52 in palette
6, its tip in 0D1A/0D1E/0D22 at the next column) that is whole further on (column 7, then column 8's half), but here the
next booth begins over it: on the arcade's screen never seen, in a margin half a sign. Its tiles there (scene x 112-136)
are drawn from the planks just left of it (scene x 108-112), over and over: the wall's planks run across. */
/* The scenes' ends (all scenes: the root task "STGE.." or "STAGCL", the scene at E002E). The camera (E0064) runs from 0 to the
scene's last position; playfield 1 (the near scenery) scrolls with it, its register 18 + camera; playfield 2 (the far scenery)
from 20 at the scene's own rate (3/5, 1/1, 1/5, 1/2), or row by row: in most scenes its rows each at their own rate over a map
that never changes (it wraps: nothing to mend), in Stage 3's cave (4) with the camera, give or take a dot (the water), over
columns written as it goes. At the start, the playfields' columns to the left of the screen were never written for this scene
(left over from the one before); at the end, those to the right are not the scene's (its map ends there). So the margins
beyond them are drawn as laid out by hand for each end (tools/edges/scene_NN.json: NvMargin), or else from the scene's own
edge, its first or last dots over and over (NvEdge). The registers there were found by playing each scene through (World; the
US version's scenes are the same). */
/* (the table: ng_edges_data.c, made by tools/edges.py from tools/edges/scene_NN.json) */

void ng_wide_scenery(const M92 *m, NvVideo *v)
{
	static const uint16_t star[] = { 0x0d44, 0x0d45, 0x0d48, 0x0d49, 0x0d4d, 0x0d26, 0x0d51, 0x0d52, 0x0d1a, 0x0d1e, 0x0d22 };
	v->patch.bx = NV_NO_PATCH;
	memset(v->edge, 0, sizeof(v->edge));
	/* (a stage played: "STGE..", or "STAGCL" as it is cleared; the names' letters swapped in pairs) */
	if (!v->margin || (memcmp(&m->ram[0x0a], "TSEG", 4) && memcmp(&m->ram[0x0a], "TSGALC", 6)) || m->ram[0x2e] >= 15) return;
	for (int l = 1; l <= 2; l++) {
		const NgSceneEdge *e = &ng_scene_edges[m->ram[0x2e]][l - 1];
		v->edge[l] = (NvEdge){ e->left, e->right, e->start, e->end, e->lper, e->rper, e->by_camera,
			(int16_t)(m->ram[0x64] | (m->ram[0x65] << 8)) + e->start, e->lmap, e->rmap, e->shift_from, e->shift_fill, e->inner, e->shift_align };
	}
	if (memcmp(&m->ram[0x0a], "TSEG11", 6) || m->ram[0x2e] != 0) return;
	const int camera = (int16_t)(m->ram[0x64] | (m->ram[0x65] << 8));
	v->patch.bx = 112 - 128 - camera;
	v->patch.width = 24;
	v->patch.donor_bx = v->patch.bx - 4;
	v->patch.donor_w = 4;
	v->patch.ncodes = (int)(sizeof(star) / sizeof(star[0]));
	memcpy(v->patch.codes, star, sizeof(star));
}
