/*
 * net_test.c - netplay without a network: 2 to 4 complete boards in one
 * process, a host and joiners connected through real UDP sockets on
 * localhost, with simulated latency and packet loss, each pressing random
 * controls. Passes if every peer's checksums of confirmed states agree.
 *
 *   net_test hook.zip [players=2] [frames=1800] [latency_ms=60] [loss_percent=5]
 */
#include "m92/m92.h"
#include "m92/m92_sound.h"
#include "m92/hook_sound_decrypt.h"
#include "rom/romset.h"
#include "../ports/sdl2/net/netplay.h"
#include "../ports/sdl2/plus.h"
#include "../ports/sdl2/plus_art.h"
#include "../ports/sdl2/game.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#ifdef _WIN32
#include <windows.h>
#define sleep_ms(x) Sleep(x)
#else
#include <unistd.h>
#define sleep_ms(x) usleep((x) * 1000)
#endif

/* (game.c draws text over the picture with the frontend's font: nothing is drawn here) */
void overlay_text(uint32_t *fb, int w, int h, int x, int y, const char *s, uint32_t color) { (void)fb; (void)w; (void)h; (void)x; (void)y; (void)s; (void)color; }

/* how long a tick of a peer takes (the game's frame, and any frames run again after a correction) */
static double tick_worst[4], tick_sum[4];
static int tick_slow[4], tick_count[4];
#ifdef _WIN32
static uint64_t tick_clock(void) { LARGE_INTEGER c; QueryPerformanceCounter(&c); return (uint64_t)c.QuadPart; }
static uint64_t tick_freq(void) { LARGE_INTEGER c; QueryPerformanceFrequency(&c); return (uint64_t)c.QuadPart; }
#else
#include <time.h>
static uint64_t tick_clock(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static uint64_t tick_freq(void) { return 1000000000ull; }
#endif

typedef struct Peer { M92 *m; M92Sound *snd; Netplay np; uint32_t rng; uint8_t held; int hold; PlusRules rules;
	uint8_t *rec; int32_t rec_f, rec_max; } Peer;   /* rec: the inputs of every frame as last run (NET_TEST_RECORD), frames run again overwriting */
/* "plus" on the command line: the match is played by Plus's rules (the new moves on, and the turbo given), each
 * player mashing attack with the stick held some way, so that the rules' own step between frames, its hits and
 * what it does to the enemies are all run forward, taken back and run again like the rest of the game */
static int plus_on, plus_turbo;
static int stage_mode;   /* "stages": see stages_help */
static void stages_help(M92 *m);
static const uint8_t *program_rom;
static int plus_frames_seen;   /* frames in which a player was in one of Plus's own moves (on the first peer, as shown) */

static void np_save(void *ctx, uint8_t *out) { m92_state_save(((Peer *)ctx)->m, out); }
static void np_load(void *ctx, const uint8_t *in)
{
	Peer *p = (Peer *)ctx;
	m92_state_load(p->m, in);
	/* (a state is saved just before its frame is run: the recording goes on from that frame) */
	if (p->rec && p->np.states) p->rec_f = p->np.state_frame[(size_t)(in - p->np.states) / m92_state_size()];
}

static void inputs_to_board(M92 *m, const uint8_t in[4])
{
	uint8_t pb[4];
	for (int p = 0; p < 4; p++) {
		uint8_t v = 0xff, b = in[p];
		if (b & NPB_RIGHT) v &= ~0x01;
		if (b & NPB_LEFT) v &= ~0x02;
		if (b & NPB_DOWN) v &= ~0x04;
		if (b & NPB_UP) v &= ~0x08;
		if (b & NPB_JUMP) v &= ~0x40;
		if (b & NPB_ATTACK) v &= ~0x80;
		pb[p] = v;
	}
	/* (players three and four: the coin is bit 4 and start bit 5 of their byte; the game counts coins from bit 4,
	 * see its routine 0040:69DC, and takes bit 5 out of the moves) */
	if (in[2] & NPB_COIN) pb[2] &= ~0x10;
	if (in[2] & NPB_START) pb[2] &= ~0x20;
	if (in[3] & NPB_COIN) pb[3] &= ~0x10;
	if (in[3] & NPB_START) pb[3] &= ~0x20;
	m->in.p1_p2 = (uint16_t)(pb[0] | (pb[1] << 8));
	m->in.p3_p4 = (uint16_t)(pb[2] | (pb[3] << 8));
	uint16_t c = 0x7f;
	if (in[0] & NPB_START) c &= ~0x01;
	if (in[1] & NPB_START) c &= ~0x02;
	if (in[0] & NPB_COIN) c &= ~0x04;
	if (in[1] & NPB_COIN) c &= ~0x08;
	m->in.coins = c;
}

static void np_run(void *ctx, const uint8_t in[4], bool presented)
{
	Peer *p = (Peer *)ctx;
	if (p->rec && p->rec_f >= 0 && p->rec_f < p->rec_max) memcpy(p->rec + 4 * (size_t)p->rec_f, in, 4);
	if (p->rec) p->rec_f++;
	inputs_to_board(p->m, in);
	p->m->no_draw = !presented;   /* (as the game does: a frame run again after a correction is not drawn) */
	if (stage_mode) stages_help(p->m);
	if (plus_on) {
		plus_frame(p->m, &p->rules);
		if (presented && p->np.my_slot == 0)
			for (int q = 0; q < 4; q++)
				if ((p->m->ram[0x8532 + 0x100 * q] | (p->m->ram[0x8533 + 0x100 * q] << 8)) == PLUS_ART_SEG) { plus_frames_seen++; break; }
	}
	m92_run_frame(p->m);
	p->m->no_draw = false;
	float tmp[4096];
	while (m92_sound_take(p->snd, tmp, 4096) > 0) {}
}

static void game_start(void *ctx, const NpSettings *s)
{
	Peer *p = (Peer *)ctx;
	memcpy(&p->rules, s->plus, sizeof(p->rules));
	plus_clamp(&p->rules);
	if (plus_on || p->rules.wide || p->rules.no_slowdown) plus_install(p->m, program_rom, &p->rules);
	m92_reset(p->m);
	p->m->in.dsw = (uint16_t)((s->dsw & ~0x0200) | (s->four_players ? 0 : 0x0200));
	p->rec_f = 0;
}

/* NET_TEST_RECORD=FILE: the first peer's inputs, 4 bytes a frame from the game's start, written when a stage run is
 * stuck, so that `net_test ROM replay FILE` plays the same game again offline, frame for frame */
static void rec_write(const Peer *p)
{
	const char *fn = getenv("NET_TEST_RECORD");
	if (!fn || !p->rec) return;
	FILE *f = fopen(fn, "wb");
	if (!f) return;
	fwrite(p->rec, 4, (size_t)(p->rec_f < p->rec_max ? p->rec_f : p->rec_max), f);
	fclose(f);
	fprintf(stderr, "inputs of %d frames written to %s\n", p->rec_f, fn);
}

/* (debug, NET_TEST_ACTORS: who is about on a board) */
static void show_actors(const M92 *m, int frame)
{
	static GameActor da[GAME_MAX_ACTORS];
	const int dn = game_actors(m, da, GAME_MAX_ACTORS);
	printf("frame %6d scene %d scroll %d:", frame, m->ram[0x2e], m->ram[0x64] | m->ram[0x65] << 8);
	for (int q = 0; q < dn; q++) printf(" [%s %d x%d y%d z%d hp%d]", da[q].state, da[q].player, da[q].x, da[q].y, da[q].z, da[q].health);
	printf("%c", 10);
}

static uint8_t random_input(Peer *p, int frame)
{
	if (--p->hold <= 0) {
		p->rng = p->rng * 1103515245u + 12345u;
		uint32_t r = p->rng >> 8;
		static const uint8_t dirs[] = { NPB_RIGHT, NPB_RIGHT, NPB_LEFT, NPB_UP, NPB_DOWN, NPB_RIGHT | NPB_UP, 0 };
		p->held = dirs[r % 7];
		if ((r >> 4) % 3 == 0) p->held |= NPB_ATTACK;
		if ((r >> 6) % 7 == 0) p->held |= NPB_JUMP;
		p->hold = 4 + (int)((r >> 9) % 30);
	}
	uint8_t v = p->held;
	if (plus_on) v = (uint8_t)((v & ~(NPB_ATTACK | NPB_JUMP)) | (frame % 7 < 3 ? NPB_ATTACK : 0) | ((p->held & NPB_JUMP) && frame % 61 < 2 ? NPB_JUMP : 0));
	/* coin and start now and then */
	if (frame % 900 >= 600 && frame % 900 < 606) v |= NPB_COIN;
	if (frame % 900 >= 640 && frame % 900 < 646) v |= NPB_START;
	return v;
}

/* "stages": the players play on through the game, to see the match hold across stages, maps and bosses.
 * Every board is given the same help before each frame (as Training gives it: health, lives and the clock held,
 * the enemies' hits passing through; and every enemy left one point of health), so it is part of the game being
 * simulated, the same on every peer and in every frame run again. Each player's controls are worked out from its
 * own board as it stands, as a person would play: walk on to the right, go for the nearest enemy, hit it. */
static void stages_help(M92 *m)
{
	static const GameTraining t = { true, true, true, true, false };
	if (!game_in_play(m)) return;
	game_training_apply(m, &t);
	static GameActor act[GAME_MAX_ACTORS];
	const int n = game_actors(m, act, GAME_MAX_ACTORS);
	for (int i = 0; i < n; i++)
		if (act[i].player < 0 && act[i].health > 1) { m->ram[(act[i].obj + 0x6e) & 0xffff] = 1; m->ram[(act[i].obj + 0x6f) & 0xffff] = 0; }
}

typedef struct Sweep { int last_x, last_scroll, still, around, at_x, at_y, held_up, breaking; } Sweep;
static Sweep sweeps[4];

static uint8_t stages_input(Peer *p, int frame)
{
	const int me_slot = p->np.my_slot;
	Sweep *w = &sweeps[me_slot & 3];
	uint8_t v = 0;
	/* in: a coin, start, and the select screen's button (each player a little after the one before) */
	const int k = 24 * me_slot;
	if (frame >= 600 + k && frame < 606 + k) v |= NPB_COIN;
	if (frame >= 650 + k && frame < 656 + k) v |= NPB_START;
	if ((frame >= 760 + k && frame < 768 + k) || (frame >= 820 + k && frame < 828 + k)) v |= NPB_ATTACK;
	if (frame < 900) return v;
	static GameActor act[GAME_MAX_ACTORS];
	const M92 *m = p->m;
	const int n = game_actors(m, act, GAME_MAX_ACTORS);
	const GameActor *me = NULL, *en = NULL;
	for (int i = 0; i < n; i++) if (act[i].player == me_slot) me = &act[i];
	if (!me) {
		/* not on the screen: a map, a stage's end, a scene changing; or out of the game: come back in */
		if (frame % 600 < 6) v |= NPB_COIN;
		if (frame % 600 >= 40 && frame % 600 < 46) v |= NPB_START;
		if (frame % 30 < 3) v |= NPB_ATTACK;
		return v;
	}
	/* (an enemy hanging a little off the floor is in reach too: the bot once stood beside one for ever) */
	int bd = 1 << 30;
	for (int i = 0; i < n; i++) {
		const GameActor *e = &act[i];
		if (e->player >= 0 || e->health <= 0 || e->hurt == 0xff || e->z > 8 || e->x < 120 || e->x > 400) continue;
		const int d = abs(e->x - me->x) + 2 * abs(e->y - me->y);
		if (d < bd) { bd = d; en = e; }
	}
	const uint8_t *ram = m->ram;
	if (!en) {
		const bool held = (ram[0xa8] | ram[0xa9]) && ram[0x64] == ram[0xa5da] && ram[0x65] == ram[0xa5db];
		if (!held) {
			const int scroll = ram[0x64] | (ram[0x65] << 8);
			if (me->x == w->last_x && scroll == w->last_scroll) w->still++; else w->still = 0;
			if (w->still > 40) { w->around = 90; w->still = 0; }
			w->last_x = me->x; w->last_scroll = scroll;
			v |= NPB_RIGHT;
			if (w->around > 0) { w->around--; if (w->around > 45) v |= NPB_DOWN; if (w->around % 12 < 2) v |= NPB_ATTACK; }
		} else {
			/* the screen held for enemies the bot does not aim at (in the air, out of reach, or held over a
			 * player's head: it once waited for ever with one held up, never thrown): to the middle, hitting */
			int target = 256;
			/* (an enemy standing off to one side, beyond where the bot aims: toward it, as a person would go and look) */
			int gap = 1 << 30;
			for (int i = 0; i < n; i++) {
				const GameActor *e = &act[i];
				if (e->player >= 0 || e->health <= 0 || e->z > 8 || (e->x >= 120 && e->x <= 400)) continue;
				if (abs(e->x - me->x) < gap) { gap = abs(e->x - me->x); target = e->x < 120 ? 112 : 408; }
			}
			if (me->x > target + 6) v |= NPB_LEFT;
			else if (me->x < target - 6) v |= NPB_RIGHT;
			if (frame % 20 < 2) v |= NPB_ATTACK;
		}
		return v;
	}
	const int side = en->x >= me->x ? 1 : -1;
	const int want = en->x - side * 27, dx = want - me->x, dy = en->y - me->y;
	if (dx > 4) v |= NPB_RIGHT; else if (dx < -4) v |= NPB_LEFT;
	if (dy > 2) v |= NPB_UP; else if (dy < -2) v |= NPB_DOWN;
	if (abs(dx) < 12 && abs(dy) < 6) {
		if (me->left != (side < 0) && !(v & (NPB_LEFT | NPB_RIGHT))) v |= side > 0 ? NPB_RIGHT : NPB_LEFT;
		if (frame % 12 < 2) v |= NPB_ATTACK;
	} else {
		if (me->x == w->at_x && me->y == w->at_y) w->held_up++; else w->held_up = 0;
		w->at_x = me->x; w->at_y = me->y;
		if (w->held_up > 30) { w->breaking = 60; w->held_up = 0; }
		if (w->breaking > 0) { w->breaking--; if (w->breaking % 12 < 2) v |= NPB_ATTACK; }
	}
	return v;
}

/* the sound driver: the board's (the default) or, with HOOK_SOUND_DRIVER=native, the native one */
static M92Sound *sound_new(M92Sound *s)
{
	const char *e = getenv("HOOK_SOUND_DRIVER");
	if (e && !strcmp(e, "native")) m92_sound_set_driver(s, M92_SOUND_NATIVE);
	return s;
}

/* "drops": people leaving and coming back, on purpose and not (three players, so one is always looking on).
 * Each scenario prints what every peer was left with; it fails if a peer is left hanging, a match goes out of step,
 * or a new match cannot be made with the same people after one ended. */
static RomSet *drops_rs;

static void drops_peer_new(Peer *p, int i)
{
	p->m = (M92 *)calloc(1, sizeof(M92));
	p->snd = sound_new(m92_sound_create(p->m, drops_rs->soundcpu, drops_rs->samples, hook_sound_decryption_table));
	p->m->snd = p->snd;
	m92_init(p->m, drops_rs->maincpu, drops_rs->gfx1, drops_rs->gfx2);
	p->m->snd = p->snd;
	m92_reset(p->m);
	p->rng = 0x5678u + (uint32_t)i * 7919u;
	NpGame g = { p, m92_state_size(), np_save, np_load, np_run, game_start };
	char name[16];
	snprintf(name, sizeof(name), "PEER%d", i + 1);
	np_init(&p->np, &g, drops_rs->info.id, name);
	np_set_rom_names(&p->np, drops_rs->info.title, drops_rs->info.words);
}

/* afresh for a new match, as the menus do it (np_init given the peer's own callbacks back) */
static void drops_reset(Peer *p, int i)
{
	char name[16];
	snprintf(name, sizeof(name), "PEER%d", i + 1);
	np_init(&p->np, &p->np.game, drops_rs->info.id, name);
	np_set_rom_names(&p->np, drops_rs->info.title, drops_rs->info.words);
	p->np.sim_latency = 30;
	p->np.sim_loss = 3;
}

/* real time, 60 ticks a second, for the peers whose bit is set in `live` */
static void drops_run(Peer *ps, int n, unsigned live, int ticks)
{
	for (int t = 0; t < ticks; t++) {
		const uint32_t t0 = net_ms();
		for (int i = 0; i < n; i++) if (live & (1u << i)) np_tick(&ps[i].np, random_input(&ps[i], ps[i].np.local_next));
		const int32_t wait = 16 - (int32_t)(net_ms() - t0);
		if (wait > 0) sleep_ms(wait);
	}
}

static bool drops_lobby(Peer *ps, int n, uint16_t port)
{
	for (int i = 0; i < n; i++) drops_reset(&ps[i], i);
	NpSettings set = { 0xffbf, (uint8_t)(n > 2), 2 };
	if (!np_host(&ps[0].np, port, n > 2 ? 4 : 2, &set)) return false;
	while (ps[0].np.phase == NP_HOST_SETUP) { np_tick(&ps[0].np, 0); sleep_ms(10); }
	char addr[32];
	snprintf(addr, sizeof(addr), "127.0.0.1:%u", ps[0].np.sock.port);
	for (int i = 1; i < n; i++) np_join(&ps[i].np, addr);
	bool all_in = false;
	for (int t = 0; t < 600 && !all_in; t++) {
		drops_run(ps, n, 0xf, 1);
		all_in = np_player_count(&ps[0].np) == n;
		for (int i = 1; i < n; i++) if (ps[i].np.phase != NP_JOIN_LOBBY) all_in = false;
	}
	return all_in;
}

static const char *drops_phase(const Netplay *np)
{
	static const char *names[] = { "off", "host setup", "host lobby", "join setup", "joining", "join lobby", "starting", "PLAYING", "ENDED" };
	return names[np->phase];
}

static void drops_report(Peer *ps, int n, const char *what)
{
	printf("  %s%c", what, 10);
	for (int i = 0; i < n; i++)
		printf("    peer %d: %-10s frame %6d%s%s%s%c", i + 1, drops_phase(&ps[i].np), ps[i].np.cur, ps[i].np.desynced ? "  DESYNC" : "",
			ps[i].np.phase == NP_ENDED ? "  - " : "", ps[i].np.phase == NP_ENDED ? ps[i].np.end_reason : "", 10);
}

/* every peer's checksums of the same frames agree, and at least one was compared */
static bool drops_in_step(Peer *ps, int n)
{
	int compared = 0;
	for (int i = 0; i < n; i++) if (ps[i].np.desynced) return false;
	for (int k = 0; k < 8; k++) {
		const int32_t f = ps[0].np.my_hash_frame[k];
		if (f < 0) continue;
		for (int i = 1; i < n; i++)
			for (int j = 0; j < 8; j++)
				if (ps[i].np.my_hash_frame[j] == f) { compared++; if (ps[i].np.my_hash[j] != ps[0].np.my_hash[k]) return false; }
	}
	return compared > 0;
}

static int drops_test(RomSet *rs)
{
	enum { N = 3 };
	drops_rs = rs;
	Peer ps[N];
	memset(ps, 0, sizeof(ps));
	for (int i = 0; i < N; i++) drops_peer_new(&ps[i], i);
	int fails = 0;
	#define CHECK(c, msg) do { bool ok_ = (c); printf("  %s %s%c", ok_ ? "ok  " : "FAIL", msg, 10); if (!ok_) fails++; } while (0)
	const bool ended_all = true; (void)ended_all;

	printf("1. a joiner leaves the lobby and comes back before the start%c", 10);
	CHECK(drops_lobby(ps, N, 47901), "three in the lobby");
	np_leave(&ps[2].np);
	drops_run(ps, N, 0x3, 60);
	CHECK(np_player_count(&ps[0].np) == 2, "the host's lobby shows two after peer 3 left");
	drops_reset(&ps[2], 2);
	{ char addr[32]; snprintf(addr, sizeof(addr), "127.0.0.1:%u", ps[0].np.sock.port); np_join(&ps[2].np, addr); }
	for (int t = 0; t < 600 && np_player_count(&ps[0].np) < N; t++) drops_run(ps, N, 0x7, 1);
	CHECK(np_player_count(&ps[0].np) == N, "peer 3 is back in the lobby");
	/* and gone again the moment the host takes it in, before its welcome has come back */
	np_leave(&ps[2].np);
	drops_run(ps, N, 0x3, 60);
	CHECK(np_player_count(&ps[0].np) == 2, "a joiner leaving while its join is still on the way is let go at once");
	drops_reset(&ps[2], 2);
	{ char addr[32]; snprintf(addr, sizeof(addr), "127.0.0.1:%u", ps[0].np.sock.port); np_join(&ps[2].np, addr); }
	for (int t = 0; t < 600 && !(np_player_count(&ps[0].np) == N && ps[2].np.phase == NP_JOIN_LOBBY); t++) drops_run(ps, N, 0x7, 1);
	CHECK(np_player_count(&ps[0].np) == N && ps[2].np.phase == NP_JOIN_LOBBY, "peer 3 is back in the lobby again");
	CHECK(np_start(&ps[0].np), "the host can start");
	drops_run(ps, N, 0x7, 600);
	CHECK(ps[0].np.phase == NP_PLAYING && ps[1].np.phase == NP_PLAYING && ps[2].np.phase == NP_PLAYING, "all three playing");
	CHECK(drops_in_step(ps, N), "all three in step");

	printf("2. a joiner quits in the middle of the match%c", 10);
	np_leave(&ps[2].np);
	{
		int t = 0;
		for (; t < 600 && !(ps[0].np.phase == NP_ENDED && ps[1].np.phase == NP_ENDED); t++) drops_run(ps, N, 0x3, 1);
		drops_report(ps, N, "after peer 3 quit:");
		printf("    (the others were told in %d ms)%c", t * 16, 10);
	}
	CHECK(ps[0].np.phase == NP_ENDED && ps[1].np.phase == NP_ENDED, "the host and peer 2 are told the match is over");

	printf("3. the same three make a new match (coming back after a drop)%c", 10);
	CHECK(drops_lobby(ps, N, 47901), "three in the lobby again, on the same port");
	CHECK(np_start(&ps[0].np), "the host can start");
	drops_run(ps, N, 0x7, 900);
	CHECK(ps[0].np.phase == NP_PLAYING && ps[1].np.phase == NP_PLAYING && ps[2].np.phase == NP_PLAYING, "all three playing");
	CHECK(drops_in_step(ps, N), "all three in step");

	printf("4. a joiner's connection is cut for 3 seconds, then comes back%c", 10);
	{
		const int32_t before = ps[0].np.cur;
		const uint32_t stalls0 = ps[0].np.stalls;
		drops_run(ps, N, 0x3, 180);   /* (peer 3 sends and hears nothing) */
		const int32_t during = ps[0].np.cur - before;
		drops_run(ps, N, 0x7, 600);
		drops_report(ps, N, "after the outage and 10 s more:");
		printf("    (the host ran %d frames during the 180 of the outage; %u stalls)%c", during, ps[0].np.stalls - stalls0, 10);
	}
	CHECK(ps[0].np.phase == NP_PLAYING && ps[1].np.phase == NP_PLAYING && ps[2].np.phase == NP_PLAYING, "all three still playing");
	CHECK(drops_in_step(ps, N), "all three in step after it");

	printf("5. a joiner vanishes without a word (its game crashed, its cable pulled)%c", 10);
	{
		int t = 0;
		for (; t < 900 && !(ps[0].np.phase == NP_ENDED && ps[1].np.phase == NP_ENDED); t++) drops_run(ps, N, 0x3, 1);
		drops_report(ps, N, "after peer 3 went silent:");
		printf("    (the others knew in %.1f s)%c", t * 16 / 1000.0, 10);
	}
	CHECK(ps[0].np.phase == NP_ENDED && ps[1].np.phase == NP_ENDED, "the host and peer 2 are told the match is over");
	np_leave(&ps[2].np);

	printf("6. the host vanishes without a word%c", 10);
	CHECK(drops_lobby(ps, N, 47901), "three in the lobby again");
	CHECK(np_start(&ps[0].np), "the host can start");
	drops_run(ps, N, 0x7, 600);
	{
		int t = 0;
		for (; t < 900 && !(ps[1].np.phase == NP_ENDED && ps[2].np.phase == NP_ENDED); t++) drops_run(ps, N, 0x6, 1);
		drops_report(ps, N, "after the host went silent:");
		printf("    (the joiners knew in %.1f s)%c", t * 16 / 1000.0, 10);
	}
	CHECK(ps[1].np.phase == NP_ENDED && ps[2].np.phase == NP_ENDED, "both joiners are told the match is over");
	np_leave(&ps[0].np);

	printf("7. after all that, a new match with the same people%c", 10);
	CHECK(drops_lobby(ps, N, 47901), "three in the lobby");
	CHECK(np_start(&ps[0].np), "the host can start");
	drops_run(ps, N, 0x7, 900);
	CHECK(ps[0].np.phase == NP_PLAYING && ps[1].np.phase == NP_PLAYING && ps[2].np.phase == NP_PLAYING, "all three playing");
	CHECK(drops_in_step(ps, N), "all three in step");
	for (int i = 0; i < N; i++) np_leave(&ps[i].np);
	#undef CHECK
	printf("%s: %d check(s) failed%c", fails ? "FAIL" : "PASS", fails, 10);
	return fails ? 1 : 0;
}

/* rollback self-test: a board that keeps loading back its own states
 * (after running ahead on wrong inputs) must match one that never does */
static int selftest(RomSet *rs, int frames)
{
	Peer a = { 0 }, b = { 0 };
	Peer *ps[2] = { &a, &b };
	for (int i = 0; i < 2; i++) {
		Peer *p = ps[i];
		p->m = (M92 *)calloc(1, sizeof(M92));
		p->snd = sound_new(m92_sound_create(p->m, rs->soundcpu, rs->samples, hook_sound_decryption_table));
		p->m->snd = p->snd;
		m92_init(p->m, rs->maincpu, rs->gfx1, rs->gfx2);
		p->m->snd = p->snd;
		/* the game's rules from widescreen and no slowdown, if asked for (HOOK_WIDE, HOOK_NO_SLOWDOWN) */
		PlusRules r;
		memset(&r, 0, sizeof(r));
		if (getenv("HOOK_WIDE")) r.wide = (uint8_t)atoi(getenv("HOOK_WIDE"));
		if (getenv("HOOK_NO_SLOWDOWN")) r.no_slowdown = 1;
		plus_clamp(&r);
		if (r.wide || r.no_slowdown) plus_install(p->m, rs->maincpu, &r);
		m92_reset(p->m);
		p->rng = 99;
	}
	size_t sz = m92_state_size();
	uint8_t *sa = malloc(sz), *sb = malloc(sz), *tmp = malloc(sz);
	for (int f = 0; f < frames; f++) {
		uint8_t in[4] = { 0 };
		in[0] = random_input(&a, f);
		b.rng = a.rng; b.hold = a.hold; b.held = a.held;
		in[1] = (uint8_t)(f * 7);
		/* b: save, run ahead 3 frames on other inputs, load back */
		m92_state_save(b.m, tmp);
		static int ahead = -1;
		if (ahead < 0) { const char *e = getenv("SELFTEST_AHEAD"); ahead = e ? atoi(e) : 3; }
		static int same = -1;
		if (same < 0) { const char *e = getenv("SELFTEST_SAME"); same = e ? atoi(e) : 0; }
		for (int k = 0; k < ahead; k++) {
			uint8_t w[4] = { (uint8_t)(f + k), 0x55, 0, 0 };
			np_run(&b, same ? in : w, false);
		}
		m92_state_load(b.m, tmp);
		uint64_t sa0 = a.snd->dbg_samples, sb0 = b.snd->dbg_samples;
		a.snd->dbg_writes = b.snd->dbg_writes = 0; a.snd->dbg_base = a.snd->dbg_samples; b.snd->dbg_base = b.snd->dbg_samples;
		np_run(&a, in, true);
		np_run(&b, in, true);
		if (a.snd->dbg_samples - sa0 != b.snd->dbg_samples - sb0 || a.snd->dbg_writes != b.snd->dbg_writes) {
			printf("frame %d: YM samples %llu vs %llu, writes %s%c", f, (unsigned long long)(a.snd->dbg_samples - sa0),
				(unsigned long long)(b.snd->dbg_samples - sb0), a.snd->dbg_writes == b.snd->dbg_writes ? "same" : "differ", 10);
		}
		m92_state_save(a.m, sa);
		m92_state_save(b.m, sb);
		if (memcmp(sa, sb, sz)) {
			size_t at = 0;
			while (at < sz && sa[at] == sb[at]) at++;
			{
				size_t ym = (size_t)(offsetof(M92, in) - offsetof(M92, main)) + sizeof(NecCpu) + (offsetof(M92Sound, ym_save) - offsetof(M92Sound, cpu));
				printf("ym blob length %u; differing blob bytes:", a.snd->ym_save_len);
				int shown = 0;
				for (size_t k = 0; k < a.snd->ym_save_len && shown < 24; k++)
					if (sa[ym + k] != sb[ym + k]) { printf(" %zu:%02x/%02x", k, sa[ym + k], sb[ym + k]); shown++; }
				printf("%c", 10);
				size_t total = 0;
				for (size_t k = 0; k < sz; k++) total += sa[k] != sb[k];
				printf("%zu bytes differ in all%c", total, 10);
			}
			printf("selftest: boards differ after frame %d, first at state byte %zu (M92 region %zu bytes)\n", f, at,
				(size_t)(offsetof(M92, in) - offsetof(M92, main)));
			return 1;
		}
	}
	printf("selftest: %d frames, a board loading its own states matches one that doesn't: PASS\n", frames);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc > 2 && !strcmp(argv[2], "selftest")) {
		RomSet rs;
		char err[256];
		if (romset_load(&rs, argv[1], err, sizeof(err))) { fprintf(stderr, "%s\n", err); return 2; }
		return selftest(&rs, argc > 3 ? atoi(argv[3]) : 3000);
	}
	if (argc < 2) { fprintf(stderr, "usage: net_test hook.zip [players|punch] [frames] [latency] [loss] [plus [turbo]]\n"); return 2; }
	if (argc > 2 && !strcmp(argv[2], "resettest")) {
		/* a board reset after a different past must then run exactly as a fresh one (every match starts so) */
		static RomSet rs;
		char err[256];
		if (romset_load(&rs, argv[1], err, sizeof(err))) { fprintf(stderr, "%s%c", err, 10); return 2; }
		drops_rs = &rs;
		Peer a, b;
		memset(&a, 0, sizeof(a)); memset(&b, 0, sizeof(b));
		drops_peer_new(&a, 0); drops_peer_new(&b, 1);
		const int past = argc > 3 ? atoi(argv[3]) : 3000;
		for (int f = 0; f < past; f++) { uint8_t in[4] = { random_input(&b, f), 0, 0, 0 }; np_run(&b, in, true); }
		NpSettings set = { 0xffbf, 0, 2 };
		game_start(&a, &set); game_start(&b, &set);
		const size_t sz = m92_state_size();
		uint8_t *sa = (uint8_t *)malloc(sz), *sb = (uint8_t *)malloc(sz);
		Peer drv;
		memset(&drv, 0, sizeof(drv));
		drv.rng = 99;
		int differed = 0;
		for (int f = 0; f <= 1200; f++) {
			if (f % 60 == 0 || f < 3) {
				m92_state_save(a.m, sa); m92_state_save(b.m, sb);
				size_t first = sz, count = 0;
				for (size_t k = 0; k < sz; k++) if (sa[k] != sb[k]) { if (first == sz) first = k; count++; }
				if (count) { differed++; printf("frame %d: %zu of %zu state bytes differ, the first at offset %zu%c", f, count, sz, first, 10); }
				if (count && f == 60) {
					/* where: the board's parts (offsets from its saved region's start) */
					const size_t base = offsetof(M92, main);
					const struct { const char *name; size_t at; } part[] = {
						{ "main cpu", offsetof(M92, main) - base }, { "ram", offsetof(M92, ram) - base }, { "vram", offsetof(M92, vram) - base },
						{ "spriteram", offsetof(M92, spriteram) - base }, { "spriteram_buffer", offsetof(M92, spriteram_buffer) - base },
						{ "paletteram", offsetof(M92, paletteram) - base }, { "palette", offsetof(M92, palette) - base },
						{ "dmacontrol..", offsetof(M92, dmacontrol) - base }, { "pic", offsetof(M92, pic) - base },
						{ "soundlatch", offsetof(M92, soundlatch) - base }, { "mod", offsetof(M92, mod) - base },
						{ "scheduling", offsetof(M92, frame_time) - base }, { "events", offsetof(M92, events) - base },
						{ "frame_number", offsetof(M92, frame_number) - base }, { "(cpu fix-ups)", offsetof(M92, in) - base },
						{ "sound board", offsetof(M92, in) - base + sizeof(NecCpu) } };
					const int np = (int)(sizeof(part) / sizeof(part[0]));
					for (size_t k = 0; k < sz; k++) {
						if (sa[k] == sb[k]) continue;
						size_t e = k;
						while (e + 1 < sz && (sa[e + 1] != sb[e + 1] || (e + 2 < sz && sa[e + 2] != sb[e + 2]))) e++;
						int q = 0;
						while (q + 1 < np && part[q + 1].at <= k) q++;
						printf("    %zu-%zu (%zu bytes): %s +0x%zx%c", k, e, e - k + 1, part[q].name, k - part[q].at, 10);
						k = e;
					}
				}
				else if (f % 600 == 0) printf("frame %d: identical%c", f, 10);
			}
			uint8_t in[4] = { random_input(&drv, f), 0, 0, 0 };
			np_run(&a, in, true); np_run(&b, in, true);
		}
		printf("a board reset after %d frames of its own %s a fresh one%c", past, differed ? "does NOT run as" : "runs exactly as", 10);
		return differed ? 1 : 0;
	}
	if (argc > 2 && !strcmp(argv[2], "drops")) {
		static RomSet rs;
		char err[256];
		if (romset_load(&rs, argv[1], err, sizeof(err))) { fprintf(stderr, "%s%c", err, 10); return 2; }
		return drops_test(&rs);
	}
	if (argc > 3 && !strcmp(argv[2], "replay")) {
		/* "replay FILE [players=4]": a game recorded with NET_TEST_RECORD played again on one board, offline (with the
		 * same HOOK_* settings it was played with); NET_TEST_ACTORS and NET_TEST_RAM=DIR show it every 600 frames */
		static RomSet rs;
		char err[256];
		if (romset_load(&rs, argv[1], err, sizeof(err))) { fprintf(stderr, "%s%c", err, 10); return 2; }
		program_rom = rs.maincpu;
		FILE *f = fopen(argv[3], "rb");
		if (!f) { fprintf(stderr, "cannot read %s\n", argv[3]); return 2; }
		fseek(f, 0, SEEK_END);
		const long n = ftell(f) / 4;
		fseek(f, 0, SEEK_SET);
		uint8_t *in = (uint8_t *)malloc((size_t)n * 4 + 4);
		if (fread(in, 4, (size_t)n, f) != (size_t)n) { fclose(f); return 2; }
		fclose(f);
		const int np = argc > 4 ? atoi(argv[4]) : 4;
		Peer *p = (Peer *)calloc(1, sizeof(Peer));
		p->m = (M92 *)calloc(1, sizeof(M92));
		p->snd = sound_new(m92_sound_create(p->m, rs.soundcpu, rs.samples, hook_sound_decryption_table));
		p->m->snd = p->snd;
		m92_init(p->m, rs.maincpu, rs.gfx1, rs.gfx2);
		p->m->snd = p->snd;
		stage_mode = 1;
		NpSettings set = { 0xffbf, (uint8_t)(np > 2), 2 };
		PlusRules r;
		memset(&r, 0, sizeof(r));
		if (getenv("HOOK_WIDE")) r.wide = (uint8_t)atoi(getenv("HOOK_WIDE"));
		if (getenv("HOOK_NO_SLOWDOWN")) r.no_slowdown = 1;
		memcpy(set.plus, &r, sizeof(r));
		game_start(p, &set);
		int scene = -1;
		for (long fr = 0; fr < n; fr++) {
			const int step = getenv("NET_TEST_STEP") ? atoi(getenv("NET_TEST_STEP")) : 600;
			const int from = getenv("NET_TEST_FROM") ? atoi(getenv("NET_TEST_FROM")) : 0;
			if (getenv("NET_TEST_ACTORS") && fr >= from && fr % step == 0) show_actors(p->m, (int)fr);
			if (getenv("NET_TEST_RAM") && fr >= from && fr % step == 0) {
				char fn[300];
				snprintf(fn, sizeof(fn), "%s/ram_%06ld.bin", getenv("NET_TEST_RAM"), fr);
				FILE *o = fopen(fn, "wb");
				if (o) { fwrite(p->m->ram, 1, 0x10000, o); fclose(o); }
			}
			if (p->m->ram[0x2e] != scene) { scene = p->m->ram[0x2e]; printf("frame %6ld: scene %d%c", fr, scene, 10); }
			np_run(p, in + 4 * fr, false);
		}
		show_actors(p->m, (int)n);
		return 0;
	}
	plus_on = argc > 6 && !strcmp(argv[6], "plus");
	plus_turbo = argc > 7 ? atoi(argv[7]) : 0;
	/* "punch": two players; "punch3", "punch4": that many, every joiner brought in by its own join-back code */
	int punch_test = argc > 2 && !strncmp(argv[2], "punch", 5);
	int players = punch_test ? (argv[2][5] ? atoi(argv[2] + 5) : 2) : (argc > 2 ? atoi(argv[2]) : 2);
	int frames = argc > 3 ? atoi(argv[3]) : 1800;
	int latency = argc > 4 ? atoi(argv[4]) : 60;
	int loss = argc > 5 ? atoi(argv[5]) : 5;
	/* "stages [players=2] [stages=2] [latency_ms=60] [loss_percent=5]": played on until that many stages are
	 * cleared (the next one has begun), as fast as the boards go rather than in real time */
	int stages = 0;
	if (argc > 2 && !strcmp(argv[2], "stages")) {
		stage_mode = 1;
		players = argc > 3 ? atoi(argv[3]) : 2;
		stages = argc > 4 ? atoi(argv[4]) : 2;
		latency = argc > 5 ? atoi(argv[5]) : 60;
		loss = argc > 6 ? atoi(argv[6]) : 5;
		frames = stages >= 7 ? 240000 : 90000;   /* (the most it may take; 7: the whole game, its ending and a new game after) */
	}
	if (players < 2 || players > 4) players = 2;
	RomSet rs;
	char err[256];
	if (romset_load(&rs, argv[1], err, sizeof(err))) { fprintf(stderr, "%s\n", err); return 2; }
	uint32_t crc = rs.info.id;
	program_rom = rs.maincpu;
	Peer *peers = (Peer *)calloc((size_t)players, sizeof(Peer));
	for (int i = 0; i < players; i++) {
		Peer *p = &peers[i];
		p->m = (M92 *)calloc(1, sizeof(M92));
		p->snd = sound_new(m92_sound_create(p->m, rs.soundcpu, rs.samples, hook_sound_decryption_table));
		p->m->snd = p->snd;
		m92_init(p->m, rs.maincpu, rs.gfx1, rs.gfx2);
		p->m->snd = p->snd;
		m92_reset(p->m);
		p->rng = 0x1234u + (uint32_t)i * 7919u;
		NpGame g = { p, m92_state_size(), np_save, np_load, np_run, game_start };
		char name[16];
		snprintf(name, sizeof(name), "PEER%d", i + 1);
		np_init(&p->np, &g, crc, name);
		if (i == 0 && getenv("NET_TEST_RECORD")) { p->rec_max = 300000; p->rec = (uint8_t *)calloc((size_t)p->rec_max, 4); }
		np_set_rom_names(&p->np, rs.info.title, rs.info.words);
		p->np.sim_latency = latency / 2;
		p->np.sim_loss = loss;
	}
	NpSettings set = { 0xffbf, (uint8_t)(players > 2), 2 };
	if (plus_on) {
		PlusRules r;
		memset(&r, 0, sizeof(r));
		r.on = 1;
		r.moves = 1;
		/* and the randomizer, everything of it, with a seed of its own */
		r.random = RND_ENEMIES | RND_BOSS | RND_STRENGTH | RND_ITEMS;
		plus_set_seed(&r, 0x1234abcdu);
		r.turbo = (uint8_t)plus_turbo;
		memcpy(set.plus, &r, sizeof(r));
	}
	if (getenv("HOOK_WIDE")) {   /* widescreen's rule (the arrivals further out), dealt by the host like the others */
		PlusRules r;
		memcpy(&r, set.plus, sizeof(r));
		r.wide = (uint8_t)atoi(getenv("HOOK_WIDE"));
		memcpy(set.plus, &r, sizeof(r));
	}
	if (getenv("HOOK_NO_SLOWDOWN")) {   /* no slowdown (the main CPU faster), dealt by the host like the others */
		PlusRules r;
		memcpy(&r, set.plus, sizeof(r));
		r.no_slowdown = 1;
		memcpy(set.plus, &r, sizeof(r));
	}
	if (!np_host(&peers[0].np, getenv("NET_TEST_PORT") ? (uint16_t)atoi(getenv("NET_TEST_PORT")) : 47845, players > 2 ? 4 : 2, &set)) { fprintf(stderr, "host failed\n"); return 1; }
	/* the host's setup thread asks the router and STUN; wait for it */
	while (peers[0].np.phase == NP_HOST_SETUP) { np_tick(&peers[0].np, 0); sleep_ms(10); }
	printf("ROM set: %s [%s] %s - %s%c", rs.info.title, rs.info.set, rs.info.id_text, rs.info.words, 10);
	printf("host: %s  code %s\n", peers[0].np.status, peers[0].np.code);
	printf("      %s\n", peers[0].np.nat_detail);
	char addr[32];
	snprintf(addr, sizeof(addr), "127.0.0.1:%u", peers[0].np.sock.port);
	if (punch_test) {
		/* each joiner is given a code that leads nowhere (its broadcasts use a port nobody listens on); only
		 * the host's punch, with the joiner's own join-back code, can bring them together */
		GameCode bad = { 0x0affff01, 9, 9 };
		char code[GAMECODE_LEN + 1];
		gamecode_encode(&bad, code);
		for (int j = 1; j < players; j++) np_join(&peers[j].np, code);
		for (int j = 1; j < players; j++)
			while (peers[j].np.phase == NP_JOIN_SETUP) { np_tick(&peers[j].np, 0); sleep_ms(10); }
		for (int t = 0; t < 100; t++) { for (int j = 0; j < players; j++) np_tick(&peers[j].np, 0); sleep_ms(10); }
		printf("before the punch: %d player(s) in the host's lobby\n", np_player_count(&peers[0].np));
		for (int j = 1; j < players; j++) {
			GameCode back = { 0x7f000001, peers[j].np.sock.port, peers[j].np.sock.port };
			char bcode[GAMECODE_LEN + 1];
			gamecode_encode(&back, bcode);
			np_add_friend_code(&peers[0].np, bcode);
			printf("  join-back code of joiner %d added (its own code as it sees it: %s)\n", j, peers[j].np.my_code);
		}
	} else
	for (int i = 1; i < players; i++) np_join(&peers[i].np, addr);
	/* the lobby */
	for (int t = 0; t < 400; t++) {
		for (int i = 0; i < players; i++) np_tick(&peers[i].np, 0);
		if (np_player_count(&peers[0].np) == players) break;
		sleep_ms(10);
	}
	if (np_player_count(&peers[0].np) != players) { fprintf(stderr, "joiners did not arrive\n"); return 1; }
	np_start(&peers[0].np);
	int ticks = 0;
	uint32_t t0 = net_ms();
	for (;;) {
		int min_cur = 1 << 30;
		for (int i = 0; i < players; i++) {
			Peer *p = &peers[i];
			if (p->np.phase == NP_ENDED) { fprintf(stderr, "peer %d ended: %s\n", i, p->np.end_reason); return 1; }
			const uint64_t c0 = tick_clock();
			np_tick(&p->np, stage_mode ? stages_input(p, p->np.local_next) : random_input(p, p->np.local_next));
			const double ms = (double)(tick_clock() - c0) * 1000.0 / (double)tick_freq();
			if (p->np.phase == NP_PLAYING) {
				if (ms > tick_worst[i]) tick_worst[i] = ms;
				if (ms > 12.0) tick_slow[i]++;
				tick_sum[i] += ms;
				tick_count[i]++;
			}
			if (p->np.phase == NP_PLAYING && p->np.cur < min_cur) min_cur = p->np.cur;
			if (p->np.phase != NP_PLAYING) min_cur = 0;
		}
		if (min_cur >= frames) {
			if (stage_mode) {
				fprintf(stderr, "stages: not through in %d frames\n", frames);
				rec_write(&peers[0]);
				/* where each board is stuck, a picture of it (NET_TEST_SHOTS) and whether they still agree */
				for (int i = 0; i < players; i++) {
					const M92 *m = peers[i].m;
					static GameActor act[GAME_MAX_ACTORS];
					const int na = game_actors(m, act, GAME_MAX_ACTORS);
					fprintf(stderr, "board %d: in play %d, scene %d, frame %d, desynced %d, scroll %d;", i, game_in_play(m), m->ram[0x2e],
						peers[i].np.cur, peers[i].np.desynced, m->ram[0x64] | (m->ram[0x65] << 8));
					for (int j = 0; j < na; j++)
						fprintf(stderr, " [%s%d x%d y%d z%d hp%d]", act[j].player >= 0 ? "P" : "e", act[j].player >= 0 ? act[j].player : act[j].type,
							act[j].x, act[j].y, act[j].z, act[j].health);
					fprintf(stderr, "\n");
					if (getenv("NET_TEST_SHOTS")) {
						char fn[300];
						snprintf(fn, sizeof(fn), "%s/stuck_board%d.ppm", getenv("NET_TEST_SHOTS"), i);
						FILE *f = fopen(fn, "wb");
						if (f) {
							fprintf(f, "P6 %d %d 255\n", M92_SCREEN_W, M92_SCREEN_H);
							for (int q = 0; q < M92_SCREEN_W * M92_SCREEN_H; q++) {
								const uint32_t c = m->frame_rgb[q];
								fputc((c >> 16) & 255, f); fputc((c >> 8) & 255, f); fputc(c & 255, f);
							}
							fclose(f);
						}
					}
				}
				return 1;
			}
			break;
		}
		ticks++;
		if (stage_mode) {
			/* the scene each board is in (0-14; the stages begin at scenes 0 2 4 6 8 11) */
			static const int first_scene[] = { 0, 2, 4, 6, 8, 11, 15 };
			static int shown_scene = -1, scene_from;
			static int actors_shown = -1;
			int lowest = 99;
			for (int i = 0; i < players; i++) {
				const int sc = game_in_play(peers[i].m) ? peers[i].m->ram[0x2e] : 0;
				if (sc < lowest) lowest = sc;
			}
			if (getenv("NET_TEST_ACTORS") && min_cur / 600 != actors_shown) {
				/* (debug: who is about on the first board, every 10 seconds) */
				show_actors(peers[0].m, min_cur);
				actors_shown = min_cur / 600;
			}
			if (lowest != shown_scene) {
				int st = 0;
				while (st < 6 && lowest >= first_scene[st + 1]) st++;
				printf("frame %6d: every board is in scene %d (stage %d), %u rollbacks so far%c", min_cur, lowest, st + 1, peers[0].np.rollbacks, 10);
				fflush(stdout);
				shown_scene = lowest;
				scene_from = min_cur;
			}
			if (getenv("NET_TEST_STALL") && min_cur - scene_from > atoi(getenv("NET_TEST_STALL"))) {
				fprintf(stderr, "stages: no new scene in %d frames (scene %d)\n", min_cur - scene_from, lowest);
				show_actors(peers[0].m, min_cur);
				rec_write(&peers[0]);
				return 1;
			}
			if (stages > 0 && stages < 7 && lowest >= first_scene[stages]) break;
			if (stages >= 7) {
				/* the whole game: past the last stage, what the boards do (an ending, the attract, a new game) and that
				 * the players can start again, all in step */
				static int reached_last, was_playing = -1, ended_at = -1, again_at = -1, last_state = -1;
				if (lowest >= first_scene[5]) reached_last = 1;
				int playing = 0;
				for (int i = 0; i < players; i++) playing += game_in_play(peers[i].m);
				const int state = playing * 1000 + peers[0].m->ram[0x2e];
				if (reached_last && state != last_state) {
					printf("frame %6d: %d of %d boards have a game in play, scene %d%c", min_cur, playing, players, peers[0].m->ram[0x2e], 10);
					fflush(stdout);
					last_state = state;
				}
				if (reached_last && was_playing > 0 && playing == 0 && ended_at < 0) {
					ended_at = min_cur;
					printf("frame %6d: THE GAME IS OVER on every board (still in step: %s)%c", min_cur, peers[0].np.desynced ? "NO" : "yes", 10);
				}
				/* (Hook does not end the game after its ending: the players are taken round again from stage 1) */
				static int seen_end;
				if (reached_last && playing == players && peers[0].m->ram[0x2e] >= first_scene[6]) seen_end = 1;
				if (seen_end && ended_at < 0 && playing == players && peers[0].m->ram[0x2e] == 0) {
					ended_at = min_cur;
					printf("frame %6d: past the ending, round again from stage 1 with every player still in%c", min_cur, 10);
				}
				if (ended_at >= 0 && playing == players && again_at < 0) {
					again_at = min_cur;
					printf("frame %6d: a new game has begun, %d frames after the end, scene %d%c", min_cur, again_at - ended_at, peers[0].m->ram[0x2e], 10);
				}
				if (getenv("NET_TEST_SHOTS") && seen_end && (ended_at < 0 || min_cur < ended_at + 600) && min_cur % 300 == 0) {
					/* (what the players see past the last boss, a picture each 5 seconds) */
					char fn[300];
					snprintf(fn, sizeof(fn), "%s/end_%06d.ppm", getenv("NET_TEST_SHOTS"), min_cur);
					FILE *f = fopen(fn, "wb");
					if (f) {
						fprintf(f, "P6 %d %d 255%c", M92_SCREEN_W, M92_SCREEN_H, 10);
						for (int q = 0; q < M92_SCREEN_W * M92_SCREEN_H; q++) { const uint32_t c = peers[0].m->frame_rgb[q]; fputc((c >> 16) & 255, f); fputc((c >> 8) & 255, f); fputc(c & 255, f); }
						fclose(f);
					}
				}
				was_playing = playing;
				if (again_at >= 0 && min_cur > again_at + 3600) break;   /* (a minute of the new game) */
				if (ended_at >= 0 && again_at < 0 && min_cur > ended_at + 30000) { fprintf(stderr, "stages: no new game began after the end%c", 10); return 1; }
			}
			/* as fast as the boards go: a short rest now and then so the packets cross */
			if (ticks % 4 == 0) sleep_ms(1);
			continue;
		}
		/* real time: one tick every 16.7 ms */
		uint32_t due = t0 + (uint32_t)(ticks * 1000 / 60);
		int32_t wait = (int32_t)(due - net_ms());
		if (wait > 0) sleep_ms(wait);
		if (ticks > frames * 4) { fprintf(stderr, "too slow: stalled\n"); return 1; }
	}
	/* let the last checksums cross */
	for (int t = 0; t < 30; t++) { for (int i = 0; i < players; i++) np_tick(&peers[i].np, 0); sleep_ms(17); }
	int bad = 0, compared = 0;
	for (int i = 0; i < players; i++) {
		Netplay *n = &peers[i].np;
		printf("peer %d: frame %d, %u rollbacks (%u frames re-run, last %d), %u stalls, ping %d ms%s\n", i, n->cur,
			n->rollbacks, n->rollback_frames, n->last_rollback, n->stalls, np_ping(n), n->desynced ? "  DESYNC" : "");
		printf("        a tick took %.2f ms on average, %.2f ms at worst; %d of %d over 12 ms (a frame is 16.7)\n",
			tick_count[i] ? tick_sum[i] / tick_count[i] : 0.0, tick_worst[i], tick_slow[i], tick_count[i]);
		bad += n->desynced;
	}
	/* the checksums each peer computed, against the host's */
	for (int k = 0; k < 8; k++) {
		int32_t f = peers[0].np.my_hash_frame[k];
		if (f < 0) continue;
		for (int i = 1; i < players; i++)
			for (int j = 0; j < 8; j++)
				if (peers[i].np.my_hash_frame[j] == f) { compared++; if (peers[i].np.my_hash[j] != peers[0].np.my_hash[k]) bad++; }
	}
	if (plus_on) printf("Plus rules (new moves%s): a player was in one of Plus's own moves in %d of the frames shown\n", plus_turbo ? ", turbo" : "", plus_frames_seen);
	printf("%d checksum comparisons, %d disagree; %d players, %d frames, %d ms latency, %d%% loss: %s\n",
		compared, bad, players, frames, latency, loss, bad || !compared ? "FAIL" : "PASS");
	for (int i = 0; i < players; i++) np_leave(&peers[i].np);
	return bad || !compared ? 1 : 0;
}
