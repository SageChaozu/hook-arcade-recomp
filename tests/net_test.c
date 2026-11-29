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

typedef struct Peer { M92 *m; M92Sound *snd; Netplay np; uint32_t rng; uint8_t held; int hold; PlusRules rules; } Peer;
/* "plus" on the command line: the match is played by Plus's rules (the new moves on, and the turbo given), each
 * player mashing attack with the stick held some way, so that the rules' own step between frames, its hits and
 * what it does to the enemies are all run forward, taken back and run again like the rest of the game */
static int plus_on, plus_turbo;
static const uint8_t *program_rom;
static int plus_frames_seen;   /* frames in which a player was in one of Plus's own moves (on the first peer, as shown) */

static void np_save(void *ctx, uint8_t *out) { m92_state_save(((Peer *)ctx)->m, out); }
static void np_load(void *ctx, const uint8_t *in) { m92_state_load(((Peer *)ctx)->m, in); }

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
	inputs_to_board(p->m, in);
	p->m->no_draw = !presented;   /* (as the game does: a frame run again after a correction is not drawn) */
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
	if (plus_on) plus_install(p->m, program_rom, &p->rules);
	m92_reset(p->m);
	p->m->in.dsw = (uint16_t)((s->dsw & ~0x0200) | (s->four_players ? 0 : 0x0200));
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

/* rollback self-test: a board that keeps loading back its own states
 * (after running ahead on wrong inputs) must match one that never does */
static int selftest(RomSet *rs, int frames)
{
	Peer a = { 0 }, b = { 0 };
	Peer *ps[2] = { &a, &b };
	for (int i = 0; i < 2; i++) {
		Peer *p = ps[i];
		p->m = (M92 *)calloc(1, sizeof(M92));
		p->snd = m92_sound_create(p->m, rs->soundcpu, rs->samples, hook_sound_decryption_table);
		p->m->snd = p->snd;
		m92_init(p->m, rs->maincpu, rs->gfx1, rs->gfx2);
		p->m->snd = p->snd;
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
	plus_on = argc > 6 && !strcmp(argv[6], "plus");
	plus_turbo = argc > 7 ? atoi(argv[7]) : 0;
	/* "punch": two players; "punch3", "punch4": that many, every joiner brought in by its own join-back code */
	int punch_test = argc > 2 && !strncmp(argv[2], "punch", 5);
	int players = punch_test ? (argv[2][5] ? atoi(argv[2] + 5) : 2) : (argc > 2 ? atoi(argv[2]) : 2);
	int frames = argc > 3 ? atoi(argv[3]) : 1800;
	int latency = argc > 4 ? atoi(argv[4]) : 60;
	int loss = argc > 5 ? atoi(argv[5]) : 5;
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
		p->snd = m92_sound_create(p->m, rs.soundcpu, rs.samples, hook_sound_decryption_table);
		p->m->snd = p->snd;
		m92_init(p->m, rs.maincpu, rs.gfx1, rs.gfx2);
		p->m->snd = p->snd;
		m92_reset(p->m);
		p->rng = 0x1234u + (uint32_t)i * 7919u;
		NpGame g = { p, m92_state_size(), np_save, np_load, np_run, game_start };
		char name[16];
		snprintf(name, sizeof(name), "PEER%d", i + 1);
		np_init(&p->np, &g, crc, name);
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
		r.levels = 1;
		r.turbo = (uint8_t)plus_turbo;
		memcpy(set.plus, &r, sizeof(r));
	}
	if (!np_host(&peers[0].np, 47845, players > 2 ? 4 : 2, &set)) { fprintf(stderr, "host failed\n"); return 1; }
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
			np_tick(&p->np, random_input(p, p->np.local_next));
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
		if (min_cur >= frames) break;
		ticks++;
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
