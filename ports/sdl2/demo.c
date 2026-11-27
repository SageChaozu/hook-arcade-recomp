/*
 * demo.c - a player that plays by itself from a list of steps, for recording
 * videos of the moves (hook_console --headless --demo FILE --video OUT.mkv).
 * It reads the game as game.c does (where everyone is, who can be hit) and
 * works the controls: walks up to an enemy, then presses what the step says.
 *
 * The file, a step a line:
 *   char N           which of the five to choose (0 Peter Pan ... 4 Thudbutt); first line
 *   two              a second player joins too (the next of the five)
 *   rec [0]          the recording starts here (rec 0: stops, until the next rec: a cut)
 *   label TEXT       a caption from here on (written to the log with the recording's frame)
 *   home             walk to the middle of the screen
 *   near [N]         walk up to the nearest enemy that can be hit, and face it (N: for N frames at most, and
 *                    not on through the stage if there is nobody)
 *   reach N          how far from an enemy `near` stops (27 if not said: a small character's arm is shorter)
 *   grab             walk into it until it is held
 *   keys KEYS N      hold KEYS for N frames: R L U D, A attack, J jump, S special (both),
 *                    F towards the enemy, B away from it, T the way the player faces, - nothing
 *   mash KEYS N P    press KEYS for 2 frames, every P frames, N times
 *   wait N           nothing for N frames
 *   join             the second player walks up beside the first
 *   both KEYS N      both players hold KEYS for N frames
 *   calm 0|1         the enemies' hits pass through the players, or not
 */
#include "app.h"
#include "game.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char op[8]; char text[96]; int n, p; } Step;
static Step steps[512];
static int nsteps, at, step_frame, character, two_players;
static bool recording, calm;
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
		if (!strcmp(s->op, "label")) snprintf(s->text, sizeof(s->text), "%s", rest);
		else if (!strcmp(s->op, "char")) { character = atoi(rest); continue; }
		else if (!strcmp(s->op, "two")) { two_players = 1; continue; }
		else sscanf(rest, "%95s %d %d", s->text, &s->n, &s->p);
		if (!strcmp(s->op, "wait") || !strcmp(s->op, "calm")) s->n = atoi(s->text);
		nsteps++;
	}
	fclose(f);
	return nsteps > 0;
}

bool demo_done(void) { return at >= nsteps; }
bool demo_recording(void) { return recording && at < nsteps; }   /* (the frame just played is part of the recording) */
bool demo_calm(void) { return calm; }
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
void demo_frame(App *a, int frame)
{
	uint8_t p[2] = { 0, 0 };
	uint16_t coins = 0x7f, third = 0;
	M92Inputs *in = &a->m->in;
	if (frame < 1400) {
		/* a coin, start, the character (the cursor to the right), the button */
		if (frame >= 600 && frame < 608) coins &= ~0x04;
		if (frame >= 640 && frame < 648) coins &= ~0x01;
		if (two_players) {
			if (frame >= 610 && frame < 618) coins &= ~0x04;
			if (frame >= 650 && frame < 658) coins &= ~0x02;
			if (frame >= 742 && frame < 750) p[1] |= 0x80;
			if (frame >= 792 && frame < 800) p[1] |= 0x80;
		}
		for (int k = 0; k < character; k++)
			if (frame >= 690 + 8 * k && frame < 694 + 8 * k) p[0] |= 0x01;
		if ((frame >= 730 && frame < 738) || (frame >= 780 && frame < 788)) p[0] |= 0x80;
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
		else if (!strcmp(s->op, "reach")) { near_reach = atoi(s->text); next = true; }
		else if (!strcmp(s->op, "label")) { printf("label %d %s\n", rec_frames, s->text); next = true; }
		else if (!strcmp(s->op, "wait")) next = step_frame >= s->n;
		else if (!strcmp(s->op, "keys")) { p[0] = key_bits(s->text, side, face, &third, 0); next = step_frame >= s->n; }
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
				const bool held = grab && a->m->ram[0x854e] == 4;   /* (the player's state while it holds someone) */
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
	in->p1_p2 = (uint16_t)((uint8_t)~p[0] | ((uint8_t)~p[1] << 8));
	in->p3_p4 = 0xffff;
	in->coins = (uint16_t)(coins | third);
}
