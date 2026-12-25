/*
 * demo.c - a player that plays by itself from a list of steps, for recording
 * videos of the moves (hook_console --headless --demo FILE --video OUT.mkv).
 * It reads the game as game.c does (where everyone is, who can be hit) and
 * works the controls: walks up to an enemy, then presses what the step says.
 *
 * The file, a step a line:
 *   char N           which of the five to choose (0 Peter Pan ... 4 Thudbutt); first line
 *   scene N          the game begins at scene N (0 to 14: stage 2 is scenes 2 and 3, stage 3 4 to 6, stage 4 7 and 8,
 *                    stage 5 9 to 11, stage 6 12 to 14); first lines
 *   two              a second player joins too
 *   four             players two, three and four join (the cabinet is set for four for this run); the
 *                    others fight by themselves: each walks to the enemy nearest it and hits it (the next of the five)
 *   rec [0]          the recording starts here (rec 0: stops, until the next rec: a cut)
 *   label TEXT       a caption from here on (written to the log with the recording's frame)
 *   home             walk to the middle of the screen
 *   near [N]         walk up to the nearest enemy that can be hit, and face it (N: for N frames at most, and
 *                    not on through the stage if there is nobody)
 *   reach N          how far from an enemy `near` stops (27 if not said: a small character's arm is shorter)
 *   grab             walk into it until it is held
 *   keys KEYS N      hold KEYS for N frames: R L U D, A attack, J jump, S special (both),
 *                    X the Super button, F towards the enemy, B away from it, T the way the player faces, - nothing
 *   mash KEYS N P    press KEYS for 2 frames, every P frames, N times
 *   wait N           nothing for N frames
 *   join             the second player walks up beside the first
 *   both KEYS N      both players hold KEYS for N frames
 *   sweep N          for N frames: on through the stage, beating whoever comes (they are left one point of health)
 *   brawl N SEED     for N frames: on through the stage fighting as a player would, with every Plus move (combo
 *                    routes, Special, roll, super, jump attacks, grabs, mashing) picked at random from SEED; the
 *                    enemies keep their health (with `four`, the others fight the same way)
 *   delay N          everything N frames later (the Japanese set's select screen comes about 200 later); first lines
 *   bar              the first player's super bar is full (Plus)
 *   tough N          every enemy on the screen has N of health from now
 *   calm 0|1         the enemies' hits pass through the players, or not
 *   dummies 0|1      the enemies cannot be beaten (their health is topped up), or can
 *   place DX DY ...  the nearest enemies put where the next move wants them: the first at DX dots ahead of the
 *                    player and DY deeper, the next at the next pair, and so on; the others out of the way behind
 */
#include "app.h"
#include "colors.h"
#include "game.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char op[8]; char text[96]; int n, p; } Step;
static Step steps[512];
static int nsteps, at, step_frame, character, two_players, four_players, color_set = -1, cont_color = -1;
static bool recording, calm, dummies;
static int first_scene = -1;
static int start_delay;   /* (delay N) */
/* brawl: its dice, and the moves queued (keys as F/B toward or away from the enemy, U/D, A, J, S) */
static uint32_t brawl_rng = 1;
static int brawl_on;
static uint32_t brawl_rand(void) { brawl_rng = brawl_rng * 1103515245u + 12345u; return brawl_rng >> 16; }
static char brawl_keys[48][6];
static int brawl_len[48], brawl_n, brawl_i, brawl_left;   /* the game begins at this scene (of 0 to 14) instead of its first */
static int rec_frames;
static int near_reach = 27;
static int side = 1;   /* the enemy is to the right (1) or left (-1) of the player */

bool demo_load(const char *path)
{
	FILE *f = fopen(path, "r");
	if (!f) return false;
	char line[256];
	while (fgets(line, sizeof(line), f) && nsteps < 512) {
		Step *s = &steps[nsteps];
		memset(s, 0, sizeof(*s));
		char rest[200] = "";
		if (sscanf(line, "%7s %199[^\r\n]", s->op, rest) < 1 || s->op[0] == '#') continue;
		if (!strcmp(s->op, "label") || !strcmp(s->op, "place")) snprintf(s->text, sizeof(s->text), "%s", rest);
		else if (!strcmp(s->op, "char")) { character = atoi(rest); continue; }
		else if (!strcmp(s->op, "color")) { color_set = atoi(rest); continue; }
		else if (!strcmp(s->op, "ccolor")) { cont_color = atoi(rest); continue; }   /* at a continue: a coin, start, and these colours */
		else if (!strcmp(s->op, "scene")) { first_scene = atoi(rest); continue; }
		else if (!strcmp(s->op, "delay")) { start_delay = atoi(rest); continue; }
		else if (!strcmp(s->op, "film")) { recording = true; continue; }   /* recorded from the first frame: the select screen too */   /* the colours to take after the character: that many to the right */
		else if (!strcmp(s->op, "two")) { two_players = 1; continue; }
		else if (!strcmp(s->op, "four")) { two_players = 1; four_players = 1; continue; }   
		else sscanf(rest, "%95s %d %d", s->text, &s->n, &s->p);
		if (!strcmp(s->op, "wait") || !strcmp(s->op, "calm") || !strcmp(s->op, "dummies")) s->n = atoi(s->text);
		nsteps++;
	}
	fclose(f);
	return nsteps > 0;
}

bool demo_done(void) { return at >= nsteps; }
bool demo_recording(void) { return recording && at < nsteps; }   /* (the frame just played is part of the recording) */
bool demo_calm(void) { return calm; }
bool demo_dummies(void) { return dummies; }
void demo_recorded(void) { rec_frames++; }

static uint8_t key_bits(const char *k, int toward, int facing, uint16_t *third, int player)
{
	uint8_t v = 0;
	for (; *k; k++) {
		switch (*k) {
		case 'R': v |= 0x01; break;
		case 'L': v |= 0x02; break;
		case 'D': v |= 0x04; break;
		case 'U': v |= 0x08; break;
		case 'J': v |= 0x40; break;
		case 'A': v |= 0x80; break;
		case 'F': v |= toward > 0 ? 0x01 : 0x02; break;
		case 'B': v |= toward > 0 ? 0x02 : 0x01; break;
		case 'T': v |= facing > 0 ? 0x01 : 0x02; break;
		case 'S': v |= 0xc0; break;   /* (special: attack and jump at once) */
		}
	}
	return v;
}

/* the nearest enemy standing where it can be hit */
static const GameActor *target(const GameActor *act, int n, const GameActor *me)
{
	const GameActor *best = NULL;
	int bd = 1 << 30;
	for (int i = 0; i < n; i++) {
		const GameActor *e = &act[i];
		if (e->player >= 0 || e->health <= 0 || e->hurt == 0xff || e->z != 0 || e->x < 120 || e->x > 400) continue;
		int d = abs(e->x - me->x) + 2 * abs(e->y - me->y);
		if (d < bd) { bd = d; best = e; }
	}
	return best;
}

/* the controls for this frame (frame counts from 1 at the board's reset) */
static void brawl_add(const char *k, int len)
{
	if (brawl_n >= 48) return;
	snprintf(brawl_keys[brawl_n], sizeof(brawl_keys[0]), "%s", k);
	brawl_len[brawl_n++] = len;
}

/* a move, or a run of them, for the brawl: as a player tries things */
static void brawl_pick(void)
{
	static const char *dirs[4] = { "F", "U", "D", "" };
	brawl_n = brawl_i = 0;
	brawl_left = 0;
	switch (brawl_rand() % 11) {
	case 0: case 1: case 2: {   /* the combo, then a route (rush, air, ground) or two */
		const int hits = 3 + (int)(brawl_rand() % 3);
		for (int h = 0; h < hits; h++) { brawl_add("A", 2); brawl_add("-", 7 + (int)(brawl_rand() % 6)); }
		const int route = (int)(brawl_rand() % 4), steps = 1 + (int)(brawl_rand() % 3);
		for (int h = 0; h < steps; h++) {
			char k[6];
			snprintf(k, sizeof(k), "%sA", dirs[(brawl_rand() % 4) ? route : brawl_rand() % 4]);
			brawl_add(k, 2);
			brawl_add("-", 14 + (int)(brawl_rand() % 8));
		}
		if (brawl_rand() % 3 == 0) { brawl_add("S", 2); brawl_add("-", 20); }   /* (an ender) */
		break;
	}
	case 3: brawl_add(brawl_rand() % 2 ? "X" : "S", 2); brawl_add("-", 30); break;   /* Special Attack */
	case 4: brawl_add("FS", 3); brawl_add("-", 30); break;   /* the roll */
	case 5: brawl_add("S", 24); brawl_add("-", 30); break;   /* held: the EX Special Attack, with a full bar */
	case 6: {   /* a jump, and in the air: attack, down and attack, or both */
		static const char *air[4] = { "A", "DA", "S", "FS" };
		brawl_add(brawl_rand() % 2 ? "J" : "FJ", 2);
		brawl_add("-", 4 + (int)(brawl_rand() % 16));
		brawl_add(air[brawl_rand() % 4], 2);
		brawl_add("-", 30);
		break;
	}
	case 7: {   /* mashing whatever */
		static const char *any[10] = { "A", "J", "S", "FA", "UA", "DA", "BA", "FS", "UJ", "-" };
		const int m = 8 + (int)(brawl_rand() % 16);
		for (int h = 0; h < m; h++) brawl_add(any[brawl_rand() % 10], 2 + (int)(brawl_rand() % 3));
		brawl_add("-", 10);
		break;
	}
	case 8: brawl_add("F", 4); brawl_add("FA", 2); brawl_add("-", 24); break;   /* the lunge */
	case 9: brawl_add("F", 30); brawl_add("A", 2); brawl_add("-", 6); brawl_add("FA", 2); brawl_add("-", 20); break;   /* into it: a grab, then a throw */
	default: brawl_add("BA", 2); brawl_add("-", 8); brawl_add("A", 2); brawl_add("-", 8); brawl_add("UA", 2); brawl_add("-", 20); break;
	}
}

void demo_frame(App *a, int frame)
{
	frame -= start_delay;   /* (delay N: the board is that much later) */
	uint8_t p[4] = { 0, 0, 0, 0 };
	uint8_t sys34 = 0;   /* (players three and four: bit 0 start 3, 1 coin 3, 2 start 4, 3 coin 4) */
	uint16_t coins = 0x7f, third = 0;
	M92Inputs *in = &a->m->in;
	if (four_players) in->dsw &= (uint16_t)~0x0200;   /* (the cabinet for four: the switch is read as the game goes, this run only) */
	/* (the map before the first stage, "STARTE": the scene to come is the one asked for) */
	if (first_scene >= 0 && frame < 1400 && !memcmp(&a->m->ram[0x0a], "TSRAET", 6) && a->m->ram[0x2e] == 0 && !a->m->ram[0x2f]) a->m->ram[0x2e] = (uint8_t)first_scene;
	/* (with a colour to pick: until it is picked, as long as the select screen takes; Plus's comes later) */
	static int color_base = -1, color_done = 0;
	const uint8_t *seat0 = &a->m->ram[0x8300];
	const bool choosing0 = !memcmp(seat0 + 0x0a, "LPSYLE", 6);
	if (color_set >= 0 && color_base < 0 && frame >= 800 && choosing0 && !seat0[0x61]) color_base = frame;
	if (color_set >= 0 && color_base >= 0 && frame > color_base + 60 + 24 * color_set + 30) color_done = 1;
	if (frame < 1400 || (color_set >= 0 && !color_done && frame < 2400)) {
		/* a coin, start, the character (the cursor to the right), the button */
		if (frame >= 600 && frame < 608) coins &= ~0x04;
		if (frame >= 640 && frame < 648) coins &= ~0x01;
		if (two_players) {
			if (frame >= 610 && frame < 618) coins &= four_players ? ~0x08 : ~0x04;   /* (a cabinet for four has a coin slot for each) */
			if (frame >= 650 && frame < 658) coins &= ~0x02;
			if (frame >= 742 && frame < 750) p[1] |= 0x80;
			if (frame >= 792 && frame < 800) p[1] |= 0x80;
		}
		if (four_players)
			for (int q = 2; q < 4; q++) {
				if (frame >= 580 + 20 * q && frame < 588 + 20 * q) sys34 |= (uint8_t)(q == 2 ? 0x02 : 0x08);
				if (frame >= 640 + 20 * q && frame < 648 + 20 * q) sys34 |= (uint8_t)(q == 2 ? 0x01 : 0x04);
				if ((frame >= 744 + 4 * q && frame < 752 + 4 * q) || (frame >= 794 + 4 * q && frame < 802 + 4 * q)) p[q] |= 0x80;
			}
		for (int k = 0; k < character; k++)
			if (frame >= 690 + 8 * k && frame < 694 + 8 * k) p[0] |= 0x01;
		if (color_set < 0 && ((frame >= 730 && frame < 738) || (frame >= 780 && frame < 788))) p[0] |= 0x80;
		if (color_set >= 0) {
			/* once the select screen listens: the button opens the choice of colours (colors.c), to the right as many
			 * times, a look, and the button */
			if (color_base >= 0) {
				const int t = frame - color_base;
				if (t >= 0 && t < 6) p[0] |= 0x80;
				for (int k = 0; k < color_set; k++)
					if (t >= 30 + 24 * k && t < 34 + 24 * k) p[0] |= 0x01;
				if (t >= 60 + 24 * color_set && t < 66 + 24 * color_set) p[0] |= 0x80;
			}
			p[0] = colors_controls(a, 0, p[0]);
		}
	} else if (at < nsteps) {
		static GameActor act[GAME_MAX_ACTORS];
		const int n = game_actors(a->m, act, GAME_MAX_ACTORS);
		const GameActor *me = n && act[0].player == 0 ? &act[0] : NULL, *me2 = NULL;
		for (int i = 0; i < n; i++) if (act[i].player == 1) me2 = &act[i];
		const GameActor *en = me ? target(act, n, me) : NULL;
		if (en && me && en->x != me->x) side = en->x > me->x ? 1 : -1;
		const int face = me ? (me->left ? -1 : 1) : side;
		Step *s = &steps[at];
		bool next = false;
		step_frame++;
		if (!strcmp(s->op, "rec")) { recording = s->text[0] != '0'; next = true; }
		else if (!strcmp(s->op, "calm")) { calm = s->n != 0; next = true; }
		else if (!strcmp(s->op, "dummies")) { dummies = s->n != 0; next = true; }
		else if (!strcmp(s->op, "place")) {
			if (me) {
				int want[8][2], nw = 0;
				const char *q = s->text;
				char *end;
				while (nw < 8) {
					const long dx = strtol(q, &end, 10);
					if (end == q) break;
					q = end;
					const long dy = strtol(q, &end, 10);
					if (end == q) break;
					q = end;
					want[nw][0] = (int)dx; want[nw][1] = (int)dy; nw++;
				}
				/* those that can be put in place (alive, on their feet), nearest first; and those lying on the floor,
				 * which are only moved out of the way. Until there are enough on their feet, it waits (4 seconds at most) */
				int idx[GAME_MAX_ACTORS], ne = 0, down[GAME_MAX_ACTORS], nd = 0;
				for (int i = 0; i < n; i++) {
					const GameActor *e = &act[i];
					if (e->player >= 0 || e->health <= 0 || e->z != 0) continue;
					/* (+0x39 bits 3 and 5: it cannot be hit just now: knocked down, getting up, tumbling) */
					if (e->hurt >= 0xfe || (a->m->ram[(e->obj + 0x39) & 0xffff] & 0x28)) down[nd++] = i;
					else idx[ne++] = i;
				}
				if (ne < nw && step_frame < 240) goto not_yet;
				for (int i = 1; i < ne; i++)
					for (int j = i; j > 0; j--) {
						const GameActor *x = &act[idx[j]], *y = &act[idx[j - 1]];
						if (abs(x->x - me->x) + 2 * abs(x->y - me->y) >= abs(y->x - me->x) + 2 * abs(y->y - me->y)) break;
						const int t = idx[j]; idx[j] = idx[j - 1]; idx[j - 1] = t;
					}
				const int face = me->left ? -1 : 1;
				for (int k = 0; k < nd; k++) idx[ne + k] = down[k];
				for (int k = 0; k < ne + nd; k++) {
					const uint32_t o = act[idx[k]].obj & 0xffff;
					int x, y;
					if (k < nw) { x = me->x + face * want[k][0]; y = me->y + want[k][1]; }
					else { x = me->x - face * (150 + 20 * (k - nw)); y = me->y + ((k & 1) ? 16 : -16); }
					if (x < 104) x = 104;
					if (x > 408) x = 408;
					uint8_t *ram = a->m->ram;
					ram[(o + 0x22) & 0xffff] = (uint8_t)x; ram[(o + 0x23) & 0xffff] = (uint8_t)(x >> 8);
					ram[(o + 0x26) & 0xffff] = (uint8_t)y; ram[(o + 0x27) & 0xffff] = (uint8_t)(y >> 8);
					memset(&ram[(o + 0x3a) & 0xffff], 0, 6);   /* standing still */
					if (x > me->x) ram[(o + 0x16) & 0xffff] |= 2; else ram[(o + 0x16) & 0xffff] &= (uint8_t)~2;   /* facing the player */
				}
				if (ne) side = face;
			}
			next = true;
		not_yet:;
		}
		else if (!strcmp(s->op, "reach")) { near_reach = atoi(s->text); next = true; }
		else if (!strcmp(s->op, "bar")) { plus_bar_fill(a->m, 0); next = true; }
		else if (!strcmp(s->op, "half")) { plus_bar_set(a->m, 0, PLUS_SUPER_COST); next = true; }
		else if (!strcmp(s->op, "tough")) {
			for (int i = 0; i < n; i++)
				if (act[i].player < 0 && act[i].health > 0) { a->m->ram[(act[i].obj + 0x6e) & 0xffff] = (uint8_t)atoi(s->text); a->m->ram[(act[i].obj + 0x6f) & 0xffff] = (uint8_t)(atoi(s->text) >> 8); }
			next = true;
		}
		else if (!strcmp(s->op, "label")) { printf("label %d %s\n", rec_frames, s->text); next = true; }
		else if (!strcmp(s->op, "wait")) next = step_frame >= s->n;
		else if (!strcmp(s->op, "keys")) {
			p[0] = key_bits(s->text, side, face, &third, 0);
			if (strchr(s->text, 'C')) coins &= (uint16_t)~0x04;   /* (player 1's coin and start: a continue, say) */
			if (strchr(s->text, 'X')) coins |= PLUS_THIRD_BIT(0);
			if (strchr(s->text, '1')) coins &= (uint16_t)~0x01;
			next = step_frame >= s->n;
		}
		else if (!strcmp(s->op, "both")) {
			p[0] = key_bits(s->text, side, face, &third, 0);
			p[1] = key_bits(s->text, side, me2 ? (me2->left ? -1 : 1) : face, &third, 1);
			next = step_frame >= s->n;
		} else if (!strcmp(s->op, "mash")) {
			const int period = s->p > 2 ? s->p : 6;
			if ((step_frame - 1) % period < 2) p[0] = key_bits(s->text, side, face, &third, 0);
			next = step_frame >= s->n * period;
		} else if (!strcmp(s->op, "near") || !strcmp(s->op, "grab")) {
			const bool grab = s->op[0] == 'g';
			const int most = !grab && atoi(s->text) > 0 ? atoi(s->text) : 0;
			if (most && step_frame > most) next = true;
			else if (!me || !en) { if (!most) p[0] |= 0x01; next = step_frame > 900; }   /* (nobody to go to: on through the stage until someone comes) */
			else {
				const int reach = grab ? 0 : near_reach;
				const int want = en->x - side * reach, dx = want - me->x, dy = en->y - me->y;
				/* (state 04 while it holds someone: and not one left over from before, under its standing script) */
				const bool held = grab && step_frame > 2 && a->m->ram[0x854e] == 4 && !strstr(me->state, "_KAM") && !strstr(me->state, "_KIH");
				const int slack = grab ? 2 : 4;
				if (dx > slack) p[0] |= 0x01; else if (dx < -slack) p[0] |= 0x02;
				if (dy > 2) p[0] |= 0x08; else if (dy < -2) p[0] |= 0x04;
				if (!grab && !(p[0] & 0x0f)) {
					/* there: but facing it? a tap towards it turns */
					if (me->left != (side < 0)) p[0] |= side > 0 ? 0x01 : 0x02;
					else next = true;
				}
				if (held || step_frame > 420) next = true;
			}
		} else if (!strcmp(s->op, "sweep") || !strcmp(s->op, "brawl")) {
			/* through the stage: whoever comes is left one point of health, walked up to and hit; nobody: on to the right.
			 * brawl: they keep their health, and the hits are the moves brawl_pick queues */
			const bool brawl = s->op[0] == 'b';
			if (brawl && !brawl_on) { brawl_on = 1; brawl_rng = (uint32_t)s->n * 2654435761u + 1u; }
			if (!brawl)
				for (int i = 0; i < n; i++)
					if (act[i].player < 0 && act[i].health > 1) { a->m->ram[(act[i].obj + 0x6e) & 0xffff] = 1; a->m->ram[(act[i].obj + 0x6f) & 0xffff] = 0; }
			if (brawl && me && brawl_i < brawl_n) {
				/* a move under way: its keys, whatever else is about */
				if (brawl_left <= 0) brawl_left = brawl_len[brawl_i];
				p[0] = key_bits(brawl_keys[brawl_i], side, face, &third, 0);
				if (strchr(brawl_keys[brawl_i], 'X')) coins |= PLUS_THIRD_BIT(0);
				if (--brawl_left <= 0) brawl_i++;
				me = NULL; en = NULL;   /* (and the walking below left out) */
				goto brawl_held;
			}
			if (!me || !en) {
				/* nobody in reach. The screen is held for a fight: back to its middle, so that who hangs about its edge
				 * comes in; else on to the right */
				const uint8_t *ram = a->m->ram;
				const bool held = (ram[0xa8] | ram[0xa9]) && ram[0x64] == ram[0xa5da] && ram[0x65] == ram[0xa5db];
				static int last_x, last_scroll, still, around;
				if (!me || !held) {
					/* (walking into a wall: round it by the front of the floor) */
					const int scroll = ram[0x64] | (ram[0x65] << 8);
					if (me && me->x == last_x && scroll == last_scroll) still++; else still = 0;
					if (still > 40) { around = 90; still = 0; }
					if (me) { last_x = me->x; last_scroll = scroll; }
					p[0] |= 0x01;
					/* (or something to break is in the way: barrels, crates, a wall) */
					if (around > 0) { around--; if (around > 45) p[0] |= 0x04; if (around % 12 < 2) p[0] |= 0x80; }
				}
				else if (me->x > 262) p[0] |= 0x02;
				else if (me->x < 250) p[0] |= 0x01;
			} else {
				const int want = en->x - side * near_reach, dx = want - me->x, dy = en->y - me->y;
				if (dx > 4) p[0] |= 0x01; else if (dx < -4) p[0] |= 0x02;
				if (dy > 2) p[0] |= 0x08; else if (dy < -2) p[0] |= 0x04;
				if (abs(dx) < 12 && abs(dy) < 6) {
					if (me->left != (side < 0) && !(p[0] & 0x03)) p[0] |= side > 0 ? 0x01 : 0x02;
					else if (brawl) brawl_pick();
					if (!brawl && step_frame % 12 < 2) p[0] |= 0x80;
				} else {
					/* (it cannot be got to: something to break stands between, crates or barrels) */
					static int at_x, at_y, held_up, breaking;
					if (me->x == at_x && me->y == at_y) held_up++; else held_up = 0;
					at_x = me->x; at_y = me->y;
					if (held_up > 30) { breaking = 60; held_up = 0; }
					if (breaking > 0) { breaking--; if (breaking % 12 < 2) p[0] |= 0x80; }
				}
			}
			brawl_held:
			/* held fast (a pirate's grab): struggle, as a player would, left and right with Attack */
			if (!brawl || p[0] == 0 || brawl_i >= brawl_n) {
				static int hx, hy, held_for, struggle;
				if (me && me->x == hx && me->y == hy) held_for++; else held_for = 0;
				if (me) { hx = me->x; hy = me->y; }
				if (held_for > 90 || step_frame % 1200 == 0) { struggle = 120; held_for = 0; }   /* (and now and then: a grab moves them) */
				if (struggle > 0) { struggle--; p[0] = (uint8_t)(((struggle / 3) & 1 ? 0x01 : 0x02) | (struggle % 4 < 2 ? 0x80 : 0)); }
			}
			next = step_frame >= atoi(s->text);
		} else if (!strcmp(s->op, "home")) {
			/* back to the middle of the screen (what follows is better seen there) */
			if (!me) next = true;
			else {
				const int dx = 256 - me->x, dy = 190 - me->y;
				if (dx > 5) p[0] |= 0x01; else if (dx < -5) p[0] |= 0x02;
				if (dy > 3) p[0] |= 0x08; else if (dy < -3) p[0] |= 0x04;
				if (!(p[0] & 0x0f) || step_frame > 240) next = true;
			}
		} else if (!strcmp(s->op, "join")) {
			if (!me || !me2) next = true;
			else {
				const int want = me->x - side * 58, dx = want - me2->x, dy = me->y - me2->y;   /* behind the first, clear of it (touching, they would take hold of each other) */
				if (dx > 3) p[1] |= 0x01; else if (dx < -3) p[1] |= 0x02;
				if (dy > 2) p[1] |= 0x08; else if (dy < -2) p[1] |= 0x04;
				if (!(p[1] & 0x0f) || step_frame > 400) next = true;
			}
		} else next = true;
		int enemy_health = 0;
		for (int i = 0; i < n; i++) if (act[i].player < 0 && act[i].health > 0) enemy_health += act[i].health;
		if (getenv("HOOK_DEMO_ENEMIES"))
			for (int i = 0; i < n; i++) {
				if (act[i].player >= 0) continue;
				const uint8_t *o = &a->m->ram[act[i].obj & 0xffff];
				printf("en %d %04x %.6s kind %02x scr %04x:%04x st %02x x %d y %d z %d hp %d v %04x %04x %04x f39 %02x hurt %02x x5e %04x z4c %04x\n", frame, (unsigned)(act[i].obj & 0xffff), act[i].state,
					o[0x5a], o[0x32] | (o[0x33] << 8), o[0x30] | (o[0x31] << 8), o[0x4e], act[i].x, act[i].y, act[i].z, act[i].health,
					o[0x3a] | (o[0x3b] << 8), o[0x3c] | (o[0x3d] << 8), o[0x3e] | (o[0x3f] << 8), o[0x39], o[0x1c], o[0x5e] | (o[0x5f] << 8), o[0x4c] | (o[0x4d] << 8));
			}
		if (getenv("HOOK_DEMO_TRACE") && me)
			printf("trace %d rec %d step %d %s %s : %.6s st %02x x %d y %d z %d %c keys %02x%s%s : scr %04x zv %04x f79 %02x fl %d h59 %02x dmg %02x hp %d eh %d bar %d sup %d : enemy %s\n", frame, recording ? rec_frames : -1, at, s->op, s->text,
				me->state, a->m->ram[0x854e], me->x, me->y, me->z, me->left ? 'L' : 'R', p[0], third & 0x0f00 ? "H" : "", third & 0xf000 ? " S" : "", a->m->ram[0x8530] | (a->m->ram[0x8531] << 8), a->m->ram[0x853e] | (a->m->ram[0x853f] << 8), a->m->ram[0x8579], (int16_t)(a->m->ram[0x74] | (a->m->ram[0x75] << 8)), a->m->ram[0x8559], a->m->ram[0x856d], (int8_t)a->m->ram[0x8339], enemy_health, plus_bar(a->m, 0), plus_super(a->m), en ? en->state : "-");
		if (next) { at++; step_frame = 0; }
	}
	if (cont_color >= 0 && frame >= 1400) {
		/* (player 1 out of lives: a coin and start at the continue, then the colours as at the select screen) */
		static int cont_base = -1, pick_base = -1;
		if (!memcmp(seat0 + 0x0a, "OCTNNI", 6)) {
			if (cont_base < 0) cont_base = frame;
			const int t = frame - cont_base;
			if (t >= 20 && t < 28) coins &= ~0x04;
			if (t >= 50 && t < 58) coins &= ~0x01;
		} else cont_base = -1;
		if (choosing0 && !seat0[0x61] && pick_base < 0) pick_base = frame;
		if (!choosing0) pick_base = -1;
		uint8_t q0 = p[0];
		if (pick_base >= 0 && cont_color >= 100) { const int t = frame - pick_base; (void)t; q0 = 0; }   /* (nothing pressed: the game takes the character when its count runs out) */
		if (pick_base >= 0 && cont_color < 100) {   /* (100: no colours chosen, the button only) */
			const int t = frame - pick_base;
			q0 = 0;
			if (t >= 10 && t < 16) q0 |= 0x80;
			for (int k = 0; k < cont_color; k++)
				if (t >= 40 + 24 * k && t < 44 + 24 * k) q0 |= 0x01;
			if (t >= 70 + 24 * cont_color && t < 76 + 24 * cont_color) q0 |= 0x80;
		}
		p[0] = colors_controls(a, 0, q0);
	}
	if (four_players && frame >= 1400) {
		static GameActor all[GAME_MAX_ACTORS];
		const int na = game_actors(a->m, all, GAME_MAX_ACTORS);
		for (int q = 1; q < 4; q++) {
			const GameActor *pl = NULL, *best = NULL;
			for (int i = 0; i < na; i++) if (all[i].player == q) pl = &all[i];
			if (!pl) {
				/* (not in yet: one who did not get in at the select screen joins the game going on: a coin, start,
				 * the button, now and then) */
				const int t = (frame + 70 * q) % 360;
				if (t < 8) { if (q == 1) coins &= ~0x08; else sys34 |= (uint8_t)(q == 2 ? 0x02 : 0x08); }
				if (t >= 20 && t < 28) coins &= ~0x04;   /* (and one in the first slot: with the coins set to a common chute, theirs count there) */
				if (t >= 40 && t < 48) { if (q == 1) coins &= ~0x02; else sys34 |= (uint8_t)(q == 2 ? 0x01 : 0x04); }
				if (t >= 80 + 12 * (frame / 360 % 3) && t < 84 + 12 * (frame / 360 % 3)) p[q] |= 0x01;   /* (another hero, if the first is taken) */
				if ((t >= 120 && t < 128) || (t >= 180 && t < 188)) p[q] |= 0x80;
				continue;
			}
			int bd = 1 << 30;
			for (int i = 0; i < na; i++) {
				const GameActor *e = &all[i];
				if (e->player >= 0 || e->health <= 0) continue;
				const int d = abs(e->x - pl->x) + 2 * abs(e->y - pl->y);
				if (d < bd) { bd = d; best = e; }
			}
			uint8_t k = 0;
			const GameActor *lead = NULL;
			for (int i = 0; i < na; i++) if (all[i].player == 0) lead = &all[i];
			if (best && abs(best->x - pl->x) > 150 && lead) best = NULL;   /* (far off: stay with the first player instead) */
			if (!best) {
				/* beside the first player, each in a place of its own */
				static const int fx[4] = { 0, -48, 40, -24 }, fy[4] = { 0, 28, -26, -44 };
				if (lead) {
					const int dx = lead->x + fx[q] - pl->x, dy = lead->y + fy[q] - pl->y;
					if (dx > 6) k |= 0x01; else if (dx < -6) k |= 0x02;
					if (dy > 3) k |= 0x08; else if (dy < -3) k |= 0x04;
				}
			} else {
				const int sd = best->x > pl->x ? 1 : -1, want = best->x - sd * (26 + 4 * q), dx = want - pl->x, dy = best->y - pl->y;
				if (dx > 4) k |= 0x01; else if (dx < -4) k |= 0x02;
				if (dy > 2) k |= 0x08; else if (dy < -2) k |= 0x04;
				if (abs(dx) < 14 && abs(dy) < 6) {
					if (pl->left != (sd < 0) && !(k & 3)) k |= sd > 0 ? 0x01 : 0x02;
					if ((frame + 5 * q) % 12 < 2) {
						/* (brawl: now and then another move) */
						static const uint8_t pick[10] = { 0x80, 0x80, 0x80, 0x80, 0x88, 0x84, 0xc0, 0xc0, 0x40, 0x80 };
						uint8_t b = brawl_on ? pick[brawl_rand() % 10] : 0x80;
						if (b == 0xc0 && brawl_rand() % 2) b |= sd > 0 ? 0x01 : 0x02;   /* (the roll) */
						k |= b;
					}
				}
			}
			p[q] = k;
		}
	}
	in->p1_p2 = (uint16_t)((uint8_t)~p[0] | ((uint8_t)~p[1] << 8));
	{
		/* players three and four, their starts and coins in their own bytes */
		uint8_t b3 = (uint8_t)~p[2], b4 = (uint8_t)~p[3];
		if (sys34 & 0x01) b3 &= (uint8_t)~0x10;   /* (start 0x10, coin 0x20 and into the common slots: see input_to_board) */
		if (sys34 & 0x02) { b3 &= (uint8_t)~0x20; coins &= (uint16_t)~0x04; }
		if (sys34 & 0x04) b4 &= (uint8_t)~0x10;
		if (sys34 & 0x08) { b4 &= (uint8_t)~0x20; coins &= (uint16_t)~0x08; }
		in->p3_p4 = four_players ? (uint16_t)(b3 | (b4 << 8)) : 0xffff;
	}
	in->coins = (uint16_t)(coins | third);
}
