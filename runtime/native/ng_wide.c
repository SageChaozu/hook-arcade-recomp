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
static int entries(uint8_t *program, int shift)
{
	int moved = 0;
	for (uint32_t a = 0x30000; a < 0x3a000; a++) {
		if (program[a] != 0xfe || program[a + 1] != 0x22 || program[a + 2] != 0x00) continue;
		const unsigned x = rd16(program, a + 3);
		unsigned nx = x;
		if (x >= SCREEN_RIGHT && x < RIGHT_MOST) nx = x + (unsigned)shift > RIGHT_MOST ? RIGHT_MOST : x + (unsigned)shift;
		else if (x < SCREEN_LEFT && x > LEFT_MOST + 8) nx = x < LEFT_MOST + (unsigned)shift ? LEFT_MOST : x - (unsigned)shift;
		if (nx == x) continue;
		program[a + 3] = (uint8_t)nx;
		program[a + 4] = (uint8_t)(nx >> 8);
		moved++;
	}
	return moved;
}

int ng_wide_arrivals(uint8_t *program, int shift)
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
			unsigned nx = x;
			if (x >= SCREEN_RIGHT) nx = x + (unsigned)shift > RIGHT_MOST ? (x > RIGHT_MOST ? x : RIGHT_MOST) : x + (unsigned)shift;
			else if (x < SCREEN_LEFT && x > LEFT_MOST + 8) nx = x < LEFT_MOST + (unsigned)shift ? LEFT_MOST : x - (unsigned)shift;
			if (nx == x) continue;
			const unsigned w = (word & ~0x1ffu) | nx;
			program[e + 2] = (uint8_t)w;
			program[e + 3] = (uint8_t)(w >> 8);
			moved++;
		}
	}
	if (!nlists) return -1;
	return moved + entries(program, shift);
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

static void first_run(NecCpu *cpu)
{
	M92 *m = (M92 *)cpu->hook_ctx;
	const uint32_t obj = ((uint32_t)cpu->sr[3] << 4) - 0xe0000u;   /* (DS, sr[3] on the V33: the script player runs with it on its actor) */
	if (obj < OBJECTS_LO || obj >= OBJECTS_HI || (obj & 0xff)) return;
	uint8_t *o = &m->ram[obj];
	if (o[SEEN]) return;
	o[SEEN] = 1;
	if (obj >= PLAYERS_LO && obj < PLAYERS_HI) return;
	const int x = (int16_t)(o[0x22] | o[0x23] << 8), sx = x - SCREEN_LEFT, w = SCREEN_RIGHT - SCREEN_LEFT;
	int nx = x;
	if (sx < 0 && sx >= -hook_shift) nx = x - hook_shift < LEFT_MOST ? LEFT_MOST : x - hook_shift;
	else if (sx >= w && sx < w + hook_shift) nx = x + hook_shift > RIGHT_MOST ? RIGHT_MOST : x + hook_shift;
	if ((nx < x && x <= LEFT_MOST) || (nx > x && x >= RIGHT_MOST)) return;   /* (already as far as it can be) */
	o[0x22] = (uint8_t)nx;
	o[0x23] = (uint8_t)(nx >> 8);
}

void ng_wide_hook(M92 *m, uint32_t actor_entry, int shift)
{
	if (shift > NG_WIDE_MOST) shift = NG_WIDE_MOST;
	if (shift <= 0) { m->main.on_hook = NULL; m->main.hook_pc = 0; m->main.hook_ctx = NULL; return; }
	hook_shift = shift;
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
