/*
 * game.c - reading the game's own memory: who is on the screen, their health,
 * and the boxes they hit with and are hit in.
 *
 * How the game keeps things (found by watching it run):
 *
 * - Everything that acts is an object of 0x100 bytes in work RAM, at
 *   E0000 + n * 0x100; the four players' are at E8500, E8600, E8700, E8800.
 *   An object starts with a far pointer to its code, and at +0x0A carries a
 *   six-letter name of what it is doing, its letters swapped in pairs.
 * - In an object: +0x16 bit 1 facing left; +0x1C the index of the box it can
 *   be hit in (0xFF: none), +0x1D of the box it is hitting with (0: none);
 *   +0x22, +0x26, +0x2A where it is: across the screen, depth (bigger is
 *   further up the screen) and height off the floor; +0x30/+0x32 the script
 *   it is playing (offset, segment); +0x5A what kind it is; and, for the
 *   enemies, +0x6E their health (a word; they start with a value from the
 *   table at 2040:81E4, four to a kind).
 * - A player's object has at +0x1A the offset (in E0000) of the player's
 *   status record: E8300 + n * 0x80. There, +0x39 is the health (a signed
 *   byte, 0x32 when full) and +0x1E the lives left.
 * - The first task (E0000) runs the game's fifteen scenes one after another;
 *   E002E is the scene's number (0-14: stage 1 has two, 2 two, 3 three, 4 two,
 *   5 three, 6 three; each stage's boss is at the end of its last). While the
 *   map of Neverland is shown before a stage, the task is named STARTE and
 *   the number there is the scene that will be loaded.
 * - E00C3: a bit for each player who is in. E00F0-E00F3: the four players'
 *   controls as the game read them (bit 0 right, 1 left, 2 down, 3 up, 6 jump,
 *   7 attack). E92F0: the stage's time left.
 * - The boxes are in the program ROM. Segment 2040: at 7BD4 a far pointer
 *   for each kind (the five Lost Boys 0-4, the enemies their kind + 5) to
 *   its attacks (a player's four bytes each, by index; an enemy's five bytes
 *   each, by index - 1: the box, the damage, two bytes of flags); at 7B4C the
 *   same to its list of boxes to be hit in, four bytes each, but there the
 *   enemies are counted by family (the kinds that share a list of attacks:
 *   5, 6, 7... in the order they come). Each entry begins with the offset
 *   of a box in the object's script segment: six words: x, width, depth
 *   offset, depth, height offset, height. The x is mirrored when the object
 *   faces left.
 */
#include "game.h"
#include <string.h>
#include <stdio.h>

void overlay_text(uint32_t *fb, int w, int h, int x, int y, const char *s, uint32_t color);

#define W 320
#define H 240
/* an object's place to the picture: the sprites are drawn 96 dots to the left of it, and its rows run upward */
#define SCR_X(x) ((x) - 96)
#define SCR_Y(y) (376 - (y))

#define PLAYER_OBJ(n) (0xe8500u + 0x100u * (unsigned)(n))
#define PLAYER_STATUS(n) (0xe8300u + 0x80u * (unsigned)(n))
#define ACTOR_CODE game_actor_code(m->rom)   /* seg:off of the script player every actor runs */
#define TABLES 0x20400u
#define HURT_LISTS (TABLES + 0x7b4c)
#define ATTACK_LISTS (TABLES + 0x7bd4)
#define ENEMY_KINDS 37              /* 0-36: the last ones are the bosses */
#define HURT_FAMILIES 22

static inline uint8_t ram8(const M92 *m, uint32_t a) { return m->ram[a & 0xffff]; }
static inline uint16_t ram16(const M92 *m, uint32_t a) { return (uint16_t)(m->ram[a & 0xffff] | (m->ram[(a + 1) & 0xffff] << 8)); }
static inline uint8_t rom8(const M92 *m, uint32_t a) { return m->rom[a & 0xfffff]; }
static inline uint16_t rom16(const M92 *m, uint32_t a) { return (uint16_t)(rom8(m, a) | (rom8(m, a + 1) << 8)); }
static inline uint32_t rom_far(const M92 *m, uint32_t a) { return ((uint32_t)rom16(m, a + 2) << 4) + rom16(m, a); }

/* the game proper is running (not the board's memory test at power-on, which fills
 * work RAM with patterns): its first task is there, with its code in the program's segment and a name */
/* ---- the versions ---- */
/* the routines the port names, World's offset (segment 0040) and Japan's: each found in the Japanese program by the
 * 32 bytes that begin it in World's, which are there once (tools: see docs/TECHNICAL.md) */
static const uint16_t routines[][2] = {
	{ 0x8fe2, 0x9098 },   /* the actors' script player */
	{ 0xc5ac, 0xc66c },   /* what follows is a new attack (plus_art.c) */
	{ 0xb7ab, 0xb86b },   /* a scene's stop: nothing on getting there */
	{ 0xb7ac, 0xb86c },   /* and: go on when everyone who must be beaten is */
	{ 0xc7b8, 0xc878 },   /* what a player's heavy strike is begun with (plus.c) */
	{ 0xd886, 0xd946 },   /* the two calls a thrown enemy's script begins with (plus.c) */
	{ 0xd81b, 0xd8db },   /* (this one differs inside by a far call, so matched by its scripts' calls instead) */
	{ 0xd8a8, 0xd968 },   /* and the one it flies off with */
};

GameLayout game_layout(const uint8_t *rom)
{
	/* the script player begins C6 06 39 00 00 80: at 0040:8FE2 in World's (and the US) program, 0040:9098 in Japan's */
	static const uint8_t begins[6] = { 0xc6, 0x06, 0x39, 0x00, 0x00, 0x80 };
	return memcmp(rom + 0x400 + 0x9098, begins, 6) == 0 && memcmp(rom + 0x400 + 0x8fe2, begins, 6) != 0 ? GAME_JAPAN : GAME_WORLD;
}

uint16_t game_routine(const uint8_t *rom, uint16_t world_offset)
{
	if (game_layout(rom) == GAME_WORLD) return world_offset;
	for (unsigned i = 0; i < sizeof(routines) / sizeof(routines[0]); i++)
		if (routines[i][0] == world_offset) return routines[i][1];
	return world_offset;
}

uint32_t game_actor_code(const uint8_t *rom) { return 0x00400000u | game_routine(rom, GAME_ACTOR_CODE); }
uint16_t game_hiscore_ram(const uint8_t *rom) { return game_layout(rom) == GAME_JAPAN ? 0xa6b7 : 0xa6ad; }

bool game_running(const M92 *m)
{
	if (ram16(m, 0xe0002) != 0x0040 || !ram16(m, 0xe0000)) return false;
	for (int i = 0; i < 6; i++) {
		uint8_t c = ram8(m, 0xe000a + (unsigned)i);
		if (c < 0x20 || c > 0x5f) return false;
	}
	return true;
}

int game_active_players(const M92 *m)
{
	if (!game_running(m) || (ram8(m, 0xe00c3) & 0xf0)) return 0;
	int in = ram8(m, 0xe00c3) & 0x0f;
	/* and each has its object, running the actors' code */
	for (int p = 0; p < GAME_PLAYERS; p++)
		if ((in & (1 << p)) && (((uint32_t)ram16(m, PLAYER_OBJ(p) + 2) << 16) | ram16(m, PLAYER_OBJ(p))) != ACTOR_CODE) in &= ~(1 << p);
	return in;
}
bool game_in_play(const M92 *m) { return game_active_players(m) != 0; }
/* (the root task's name, its letters swapped in pairs: "TSEG" is "STGE"; between stages it is "STAGCL", then "STARTE" for the map) */
bool game_stage_up(const M92 *m) { return game_running(m) && !memcmp(&m->ram[0x0a], "TSEG", 4); }
bool game_in_stage(const M92 *m) { return game_stage_up(m) && game_in_play(m); }

static void read_actor(const M92 *m, uint32_t obj, int player, GameActor *a)
{
	memset(a, 0, sizeof(*a));
	a->obj = obj;
	a->player = player;
	a->type = (player >= 0 ? 0 : 5) + (ram16(m, obj + 0x5a) & 0xff);
	a->x = (int16_t)ram16(m, obj + 0x22);
	a->y = (int16_t)ram16(m, obj + 0x26);
	a->z = (int16_t)ram16(m, obj + 0x2a);
	a->left = (ram8(m, obj + 0x16) & 2) != 0;
	a->hurt = ram8(m, obj + 0x1c);
	a->attack = ram8(m, obj + 0x1d);
	if (player >= 0) {
		a->status = 0xe0000u + ram16(m, obj + 0x1a);
		a->health = (int8_t)ram8(m, a->status + 0x39);
	} else a->health = (int16_t)ram16(m, obj + 0x6e);
	for (int i = 0; i < 6; i++) {
		char c = (char)ram8(m, obj + 0x0a + (i ^ 1));
		a->state[i] = c >= 0x20 && c < 0x7f ? c : ' ';
	}
	a->state[6] = 0;
}

int game_actors(const M92 *m, GameActor *out, int max)
{
	int n = 0;
	const int in = game_active_players(m);
	for (int p = 0; p < GAME_PLAYERS && n < max; p++)
		if (in & (1 << p)) read_actor(m, PLAYER_OBJ(p), p, &out[n++]);
	/* the enemies: every object that runs the actors' code and is of an enemy's kind */
	for (uint32_t obj = 0xe0300; obj < 0xe8300 && n < max; obj += 0x100) {
		if ((((uint32_t)ram16(m, obj + 2) << 16) | ram16(m, obj)) != ACTOR_CODE) continue;
		if (ram8(m, obj + 0x5a) >= ENEMY_KINDS) continue;
		read_actor(m, obj, -1, &out[n++]);
	}
	return n;
}

/* a box of an actor (its six words at `box`) to the screen */
static bool box_to_screen(const M92 *m, const GameActor *a, uint32_t box, GameBox *body, GameBox *floor)
{
	int16_t xo = (int16_t)rom16(m, box), w = (int16_t)rom16(m, box + 2), yo = (int16_t)rom16(m, box + 4), d = (int16_t)rom16(m, box + 6);
	int16_t zo = (int16_t)rom16(m, box + 8), h = (int16_t)rom16(m, box + 10);
	if (w <= 0 || d <= 0 || h <= 0 || w > 320 || d > 240 || h > 320) return false;
	int left = a->x + (a->left ? -(xo + w) : xo);
	body->x0 = SCR_X(left);
	body->x1 = SCR_X(left + w);
	body->y0 = SCR_Y(a->y + a->z + zo + h);
	body->y1 = SCR_Y(a->y + a->z + zo);
	floor->x0 = body->x0;
	floor->x1 = body->x1;
	floor->y0 = SCR_Y(a->y + yo + d);
	floor->y1 = SCR_Y(a->y + yo);
	return true;
}

static uint32_t script_base(const M92 *m, const GameActor *a) { return (uint32_t)ram16(m, a->obj + 0x32) << 4; }

/* an enemy's family: 5 for the first kinds, one more each time the list of attacks changes */
static int hurt_family(const M92 *m, int type)
{
	if (type < 5) return type;
	int fam = 5;
	for (int t = 6; t <= type; t++)
		if (rom_far(m, ATTACK_LISTS + 4u * (unsigned)t) != rom_far(m, ATTACK_LISTS + 4u * (unsigned)(t - 1))) fam++;
	return fam;
}

bool game_hurt_box(const M92 *m, const GameActor *a, GameBox *body, GameBox *floor)
{
	if (a->hurt == 0xff) return false;
	const int fam = hurt_family(m, a->type);
	if (fam >= HURT_FAMILIES) return false;
	int idx = a->hurt == 0xfe ? 0 : a->hurt;
	uint32_t rec = rom_far(m, HURT_LISTS + 4u * (unsigned)fam) + 4u * (unsigned)idx;
	if (rec >= 0xc0000) return false;
	return box_to_screen(m, a, script_base(m, a) + rom16(m, rec), body, floor);
}

bool game_attack_box(const M92 *m, const GameActor *a, GameBox *body, GameBox *floor, int *damage)
{
	if (!a->attack) return false;
	uint32_t list = rom_far(m, ATTACK_LISTS + 4u * (unsigned)a->type);
	uint32_t rec = a->player >= 0 ? list + 4u * (unsigned)a->attack : list + 5u * (unsigned)(a->attack - 1);
	if (rec >= 0xc0000) return false;
	if (damage) *damage = rom8(m, rec + 2);
	return box_to_screen(m, a, script_base(m, a) + rom16(m, rec), body, floor);
}

/* ---- drawing over the picture ---------------------------------------------------------------- */
static int to_w = W, to_off, to_scale = 1;   /* the picture drawn over (game_draw_boxes) */
static void put(uint32_t *fb, int x, int y, uint32_t rgb, int a)   /* a of 256 */
{
	x += to_off;
	if ((unsigned)x >= (unsigned)to_w || (unsigned)y >= H) return;
	for (int j = 0; j < to_scale; j++)
		for (int i = 0; i < to_scale; i++) {
			uint32_t *d = &fb[(size_t)(y * to_scale + j) * (size_t)(to_w * to_scale) + (size_t)(x * to_scale + i)];
			const uint32_t p = *d;
			const uint32_t rb = (((p & 0xff00ff) * (256 - a) + (rgb & 0xff00ff) * a) >> 8) & 0xff00ff;
			const uint32_t g = (((p & 0x00ff00) * (256 - a) + (rgb & 0x00ff00) * a) >> 8) & 0x00ff00;
			*d = rb | g;
		}
}

static void rect(uint32_t *fb, const GameBox *b, uint32_t rgb, int fill, int edge)
{
	for (int y = b->y0; y <= b->y1; y++)
		for (int x = b->x0; x <= b->x1; x++) {
			bool e = x == b->x0 || x == b->x1 || y == b->y0 || y == b->y1;
			put(fb, x, y, rgb, e ? edge : fill);
		}
}

static void draw_boxes(const M92 *m, uint32_t *fb, const GameActor *act, int n)
{
	/* where they stand, then where they can be hit, then (on top) what they hit with */
	for (int i = 0; i < n; i++) {
		GameBox body, floor;
		if (game_hurt_box(m, &act[i], &body, &floor)) rect(fb, &floor, act[i].player >= 0 ? 0x40a0ff : 0x40ff80, 40, 110);
	}
	for (int i = 0; i < n; i++) {
		GameBox body, floor;
		if (game_hurt_box(m, &act[i], &body, &floor)) rect(fb, &body, act[i].player >= 0 ? 0x40a0ff : 0x40ff80, 56, 230);
	}
	for (int i = 0; i < n; i++) {
		GameBox body, floor;
		if (game_attack_box(m, &act[i], &body, &floor, NULL)) { rect(fb, &floor, 0xff3030, 60, 140); rect(fb, &body, 0xff3030, 90, 256); }
	}
}

void game_draw_boxes(const M92 *m, uint32_t *fb, int w, int xoff, int scale)
{
	static GameActor act[GAME_MAX_ACTORS];
	if (!game_in_stage(m)) return;
	const int n = game_actors(m, act, GAME_MAX_ACTORS);
	to_w = w; to_off = xoff; to_scale = scale;
	draw_boxes(m, fb, act, n);
	to_w = W; to_off = 0; to_scale = 1;
}

void game_draw_overlay(const M92 *m, uint32_t *fb, int show)
{
	if (!show || !game_in_stage(m)) return;   /* (not on the map between stages, nor the other screens: their actors are not the fight's) */
	static GameActor act[GAME_MAX_ACTORS];
	const int n = game_actors(m, act, GAME_MAX_ACTORS);
	if (show & GSHOW_BOXES) draw_boxes(m, fb, act, n);
	for (int i = 0; i < n; i++) {
		const GameActor *a = &act[i];
		const int tx = SCR_X(a->x), ty = SCR_Y(a->y + a->z) - 82;
		/* (GSHOW_HEALTH: the portraits and life bars under the panels, foe_bar.c) */
		if (show & GSHOW_STATE) overlay_text(fb, W, H, tx - 18, ty < 2 ? 2 : ty, a->state, a->player >= 0 ? 0x80d0ff : 0xc0ffc0);
	}
	if (show & GSHOW_INPUTS) {
		/* each player's controls as the game read them this frame */
		const int in = game_active_players(m);
		int row = 0;
		for (int p = 0; p < GAME_PLAYERS; p++) {
			if (!(in & (1 << p))) continue;
			uint8_t b = ram8(m, 0xe00f0 + (unsigned)p);
			char s[24];
			snprintf(s, sizeof(s), "%dP %c%c%c%c %c%c", p + 1, b & 2 ? '<' : '.', b & 8 ? '^' : '.', b & 4 ? 'V' : '.', b & 1 ? '>' : '.',
				b & 0x80 ? 'A' : '.', b & 0x40 ? 'J' : '.');
			overlay_text(fb, W, H, 4, 200 - 9 * row++, s, 0xffffff);
		}
	}
}

/* ---- training ----------------------------------------------------------------------------------- */
void game_training_apply(M92 *m, const GameTraining *t)
{
	const int in = game_active_players(m);
	if (!in) return;
	for (int p = 0; p < GAME_PLAYERS; p++) {
		if (!(in & (1 << p))) continue;
		uint8_t *st = &m->ram[PLAYER_STATUS(p) & 0xffff];
		if (t->health && (int8_t)st[0x39] > 0) st[0x39] = 0x32;
		if (t->lives && st[0x1e] < 2) st[0x1e] = 2;
	}
	if (t->time && m->ram[0x92f0] < 0x30) m->ram[0x92f0] = 0x30;
	if (t->dummies)
		/* an enemy's health is the word at +0x6e; the game ends it when a hit takes it to 0, so it is kept well above
		 * what any one frame's hits can take (this runs after Plus's own look at what the hits took: see plus.c) */
		for (uint32_t obj = 0xe0300; obj < 0xe8300; obj += 0x100) {
			if ((((uint32_t)ram16(m, obj + 2) << 16) | ram16(m, obj)) != ACTOR_CODE || ram8(m, obj + 0x5a) >= ENEMY_KINDS) continue;
			const int16_t h = (int16_t)ram16(m, obj + 0x6e);
			if (h > 0 && h < 200) { m->ram[(obj + 0x6e) & 0xffff] = 400 & 0xff; m->ram[(obj + 0x6f) & 0xffff] = 400 >> 8; }
		}
	if (t->calm)
		/* a player's word at +0x96 is the game's own count of frames in which it cannot be hit (it gives a few
		 * to one getting up): kept from running out. (Bit 3 of +0x39 says the same, but every new picture of
		 * the player's sets it afresh in the middle of a frame, and a hit can slip in after that.) */
		for (int p = 0; p < GAME_PLAYERS; p++)
			if (in & (1 << p)) {
				m->ram[(PLAYER_OBJ(p) + 0x39) & 0xffff] |= 8;
				m->ram[(PLAYER_OBJ(p) + 0x96) & 0xffff] = 0x10;
				m->ram[(PLAYER_OBJ(p) + 0x97) & 0xffff] = 0;
			}
}
