/*
 * netplay.c - lobby, input exchange and rollback.
 *
 * Every peer simulates the same deterministic board. Each frame a peer
 * records its local input `delay` frames ahead, runs the next frame with the
 * inputs it has (repeating a player's last known input where it has none
 * yet), and keeps a save state per frame; when real input arrives that
 * differs from what was guessed, it loads the state of that frame and runs
 * forward again. A peer never gets more than NP_MAX_ROLLBACK frames ahead of
 * the inputs it has, and one that runs ahead of the others idles a frame now
 * and then to let them catch up. Every 120 frames peers compare a checksum
 * of a confirmed state, so a desync is reported rather than played through.
 *
 * Packets (UDP, little endian) start "HK", a protocol byte and a type.
 */
#include "netplay.h"
#include "../../../runtime/rom/romset.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

enum { P_HELLO = 1, P_WELCOME, P_REJECT, P_LOBBY, P_KEEP, P_PONG, P_START, P_READY, P_GO, P_INPUT, P_HASH, P_BYE, P_PUNCH, P_LOOK };
enum { R_ROM = 1, R_FULL, R_PROTO, R_STARTED };

#define NEVER 0x3fffffff
#define TIMEOUT_MS 6000

/* ---- byte packing -------------------------------------------------------------------- */
typedef struct { uint8_t b[1400]; int n; } Pkt;
static void p_begin(Pkt *p, int type) { p->b[0] = 'H'; p->b[1] = 'K'; p->b[2] = NP_PROTOCOL; p->b[3] = (uint8_t)type; p->n = 4; }
static void p_u8(Pkt *p, unsigned v) { if (p->n < (int)sizeof(p->b)) p->b[p->n++] = (uint8_t)v; }
static void p_u16(Pkt *p, unsigned v) { p_u8(p, v & 255); p_u8(p, (v >> 8) & 255); }
static void p_u32(Pkt *p, uint32_t v) { p_u16(p, v & 0xffff); p_u16(p, v >> 16); }
static void p_str(Pkt *p, const char *s) { for (int i = 0; i < 16; i++) p_u8(p, (uint8_t)(i < (int)strlen(s) ? s[i] : 0)); }

typedef struct { const uint8_t *b; int n, pos; bool bad; } Rd;
static unsigned r_u8(Rd *r) { if (r->pos >= r->n) { r->bad = true; return 0; } return r->b[r->pos++]; }
static unsigned r_u16(Rd *r) { unsigned a = r_u8(r); return a | (r_u8(r) << 8); }
static uint32_t r_u32(Rd *r) { uint32_t a = r_u16(r); return a | ((uint32_t)r_u16(r) << 16); }
static void r_str(Rd *r, char *out) { for (int i = 0; i < 16; i++) out[i] = (char)r_u8(r); out[15] = 0; }

/* ---- sending (with optional simulated latency and loss, for tests) ---------------------- */
typedef struct { uint32_t when; NetAddr to; int n; uint8_t b[1400]; } Delayed;
#define MAX_DELAYED 1024

static void send_raw(Netplay *n, const NetAddr *to, const Pkt *p)
{
	if (n->sim_loss && (rand() % 100) < n->sim_loss) return;
	if (n->sim_latency) {
		if (!n->delayq) n->delayq = calloc(MAX_DELAYED, sizeof(Delayed));
		if (n->ndelayq >= MAX_DELAYED) return;
		Delayed *d = &((Delayed *)n->delayq)[n->ndelayq++];
		d->when = net_ms() + (uint32_t)n->sim_latency;
		d->to = *to;
		d->n = p->n;
		memcpy(d->b, p->b, (size_t)p->n);
		return;
	}
	net_send(&n->sock, to, p->b, p->n);
}

static void flush_delayed(Netplay *n)
{
	uint32_t now = net_ms();
	Delayed *q = (Delayed *)n->delayq;
	int k = 0;
	for (int i = 0; i < n->ndelayq; i++) {
		if ((int32_t)(now - q[i].when) >= 0) net_send(&n->sock, &q[i].to, q[i].b, q[i].n);
		else q[k++] = q[i];
	}
	n->ndelayq = k;
}

static void send_to_slot(Netplay *n, int slot, const Pkt *p)
{
	if (n->peers[slot].used) send_raw(n, &n->peers[slot].addr, p);
}

static void send_all(Netplay *n, const Pkt *p)
{
	for (int s = 0; s < NP_MAX_PLAYERS; s++)
		if (n->peers[s].used) send_raw(n, &n->peers[s].addr, p);
}

/* ---- setup ------------------------------------------------------------------------------ */
void np_init(Netplay *n, const NpGame *game, uint32_t rom_crc, const char *name)
{
	/* (the menus pass &n->game itself when they start afresh: copied before the clear, or it is lost) */
	const NpGame g = *game;
	void *q = n->delayq;
	memset(n, 0, sizeof(*n));
	n->delayq = q;
	n->game = g;
	n->rom_crc = rom_crc;
	snprintf(n->my_name, sizeof(n->my_name), "%s", name && name[0] ? name : "PLAYER");
	n->sock.fd = -1;
	n->set.delay = 2;
	n->max_players = 2;
}

static void free_match(Netplay *n)
{
	free(n->states);
	n->states = NULL;
}

void np_set_rom_names(Netplay *n, const char *title, const char *words)
{
	snprintf(n->rom_title, sizeof(n->rom_title), "%s", title);
	snprintf(n->rom_words, sizeof(n->rom_words), "%s", words);
}

static void p_text(Pkt *p, const char *s, int len) { for (int i = 0; i < len; i++) p_u8(p, (uint8_t)(i < (int)strlen(s) ? s[i] : 0)); }
static void r_text(Rd *r, char *out, int len) { for (int i = 0; i < len; i++) out[i] = (char)r_u8(r); out[len - 1] = 0; }

/* Goodbye, and why (empty: this one is leaving of its own accord), to everyone, three times over: it is the last
 * thing said before the socket closes, so it goes out now and not through the testing delay; and one of three gets
 * through a lossy line where one alone might not, so the others hear why and need not wait out the timeout */
#define BYE_REASON 48
static void send_goodbye(Netplay *n, const char *why)
{
	if (n->sock.fd == -1) return;
	Pkt p;
	p_begin(&p, P_BYE);
	p_text(&p, why, BYE_REASON);
	for (int i = 0; i < 3; i++)
		for (int s = 0; s < NP_MAX_PLAYERS; s++) {
			if (!n->peers[s].used) continue;
			if (n->sim_loss && (rand() % 100) < n->sim_loss) continue;
			net_send(&n->sock, &n->peers[s].addr, p.b, p.n);
		}
	/* (a joiner the host has taken in, but whose welcome has not arrived yet: to wherever it was knocking, or the host
	 * keeps a place for it that nobody fills) */
	if (!n->host && !n->peers[0].used)
		for (int i = 0; i < 3; i++)
			for (int t = 0; t < n->ntargets; t++) net_send(&n->sock, &n->targets[t], p.b, p.n);
	n->ndelayq = 0;
}

void np_leave(Netplay *n)
{
	if (n->phase == NP_OFF) return;
	send_goodbye(n, "");
	if (n->setup_thread) {
#ifdef _WIN32
		WaitForSingleObject((HANDLE)n->setup_thread, 4000);
		CloseHandle((HANDLE)n->setup_thread);
#else
		pthread_join(*(pthread_t *)n->setup_thread, NULL);
		free(n->setup_thread);
#endif
		n->setup_thread = NULL;
	}
	nat_upnp_unmap(&n->upnp);
	net_close(&n->sock);
	n->sock.fd = -1;
	free_match(n);
	memset(n->peers, 0, sizeof(n->peers));
	n->phase = NP_OFF;
}

static void end_match(Netplay *n, const char *why)
{
	snprintf(n->end_reason, sizeof(n->end_reason), "%s", why);
	send_goodbye(n, why);
	net_close(&n->sock);
	n->sock.fd = -1;
	nat_upnp_unmap(&n->upnp);
	nat_pmp_unmap(&n->pmp);
	free_match(n);
	n->phase = NP_ENDED;
}

/* the host's way out to the internet, found in the background */
#ifdef _WIN32
static DWORD WINAPI host_setup(LPVOID arg)
#else
static void *host_setup(void *arg)
#endif
{
	Netplay *n = (Netplay *)arg;
	uint32_t local = net_local_ip();
	n->lan_ip = local;
	snprintf(n->status, sizeof(n->status), "ASKING THE ROUTER TO OPEN A PORT FOR THE GAME");
	uint32_t router_says = 0;   /* the router's own address on its other side, if it tells */
	uint16_t opened = 0;
	/* UPnP first (our port, or another the router will give); then NAT-PMP, for routers that only speak that */
	const bool heard = nat_upnp_discover(&n->upnp, 2500);
	if (heard && nat_upnp_map(&n->upnp, n->sock.port, 0, local, "Hook netplay", &opened)) {
		n->upnp_ok = true;
		nat_upnp_external_ip(&n->upnp, &router_says);
		snprintf(n->nat_detail, sizeof(n->nat_detail), "Opened by UPnP: port %u to this machine's %u", opened, n->sock.port);
	} else if (nat_pmp_map(&n->pmp, local, n->sock.port, &router_says)) {
		n->pmp_ok = true;
		opened = n->pmp.external;
		snprintf(n->nat_detail, sizeof(n->nat_detail), "Opened by NAT-PMP: port %u to this machine's %u", opened, n->sock.port);
	} else snprintf(n->nat_detail, sizeof(n->nat_detail), heard ? "The router answered UPnP but would not give a port; no NAT-PMP" :
		"No router answered UPnP or NAT-PMP (switched off on it, or not passed on by this network)");
	snprintf(n->status, sizeof(n->status), "FINDING YOUR PUBLIC ADDRESS");
	NetAddr m;
	memset(&m, 0, sizeof(m));
	if (nat_stun_strict(&n->sock, &m, &n->strict_nat, 2000)) n->stun_ok = true;
	/* A router whose own address is a private one stands behind another (the provider's, shared among many): the
	 * port it opened leads nowhere from outside. */
	if ((n->upnp_ok || n->pmp_ok) && router_says && net_is_private(router_says) && (!n->stun_ok || m.ip != router_says)) {
		n->shared_address = true;
		n->upnp_ok = n->pmp_ok = false;
	}
	if (n->upnp_ok || n->pmp_ok) {
		n->public_addr.ip = n->stun_ok ? m.ip : router_says;
		n->public_addr.port = opened;
	} else if (n->stun_ok) {
		if (!n->shared_address && net_is_private(m.ip)) n->shared_address = true;
		n->public_addr = m;   /* (the way out the router made for our own packets: open to whoever we have sent to) */
	}
	if (!n->public_addr.ip) { n->public_addr.ip = local; n->public_addr.port = n->sock.port; }
	n->setup_done = 1;
	return 0;
}

#ifdef _WIN32
static DWORD WINAPI join_setup(LPVOID arg)
#else
static void *join_setup(void *arg)
#endif
{
	Netplay *n = (Netplay *)arg;
	NetAddr m;
	n->my_code[0] = 0;
	if (nat_stun(&n->sock, &m, 1200)) {
		GameCode g = { m.ip, m.port, n->sock.port };
		gamecode_encode(&g, n->my_code);
	}
	n->setup_done = 1;
	return 0;
}

static void start_thread(Netplay *n, int join)
{
	n->setup_done = 0;
#ifdef _WIN32
	n->setup_thread = CreateThread(NULL, 0, join ? join_setup : host_setup, n, 0, NULL);
#else
	n->setup_thread = malloc(sizeof(pthread_t));
	pthread_create((pthread_t *)n->setup_thread, NULL, join ? join_setup : host_setup, n);
#endif
}

static void join_thread_done(Netplay *n)
{
	if (!n->setup_thread) return;
#ifdef _WIN32
	WaitForSingleObject((HANDLE)n->setup_thread, 4000);
	CloseHandle((HANDLE)n->setup_thread);
#else
	pthread_join(*(pthread_t *)n->setup_thread, NULL);
	free(n->setup_thread);
#endif
	n->setup_thread = NULL;
}

bool np_add_friend_code(Netplay *n, const char *text)
{
	GameCode g;
	if (!n->host || !gamecode_decode(text, &g)) {
		snprintf(n->status, sizeof(n->status), "THAT IS NOT A JOIN-BACK CODE");
		return false;
	}
	int k = 0;
	for (int i = 0; i < 4; i++) if ((int32_t)(n->punch_until[i] - net_ms()) < (int32_t)(n->punch_until[k] - net_ms())) k = i;
	n->punch[k].ip = g.ip;
	n->punch[k].port = g.port;
	n->punch_until[k] = net_ms() + 60000;
	snprintf(n->status, sizeof(n->status), "OPENING THE WAY TO YOUR FRIEND... (THEY KEEP THEIR JOIN SCREEN OPEN)");
	return true;
}

bool np_host(Netplay *n, uint16_t port, int max_players, const NpSettings *s)
{
	np_leave(n);
	if (!port) port = NP_DEFAULT_PORT;
	bool ok = false;
	for (int i = 0; i < 10 && !ok; i++) ok = net_open(&n->sock, (uint16_t)(port + i));
	if (!ok) { snprintf(n->status, sizeof(n->status), "CANNOT OPEN A NETWORK PORT"); return false; }
	n->host = true;
	n->set = *s;
	if (n->set.delay < 1) n->set.delay = 1;
	n->max_players = max_players == 4 ? 4 : 2;
	n->my_slot = 0;
	memset(n->slot_used, 0, sizeof(n->slot_used));
	n->slot_used[0] = true;
	snprintf(n->slot_name[0], 16, "%s", n->my_name);
	n->upnp_ok = n->stun_ok = n->pmp_ok = n->shared_address = n->strict_nat = false;
	n->nat_detail[0] = 0;
	memset(&n->pmp, 0, sizeof(n->pmp));
	memset(&n->public_addr, 0, sizeof(n->public_addr));
	n->code[0] = 0;
	memset(n->punch_until, 0, sizeof(n->punch_until));
	n->phase = NP_HOST_SETUP;
	start_thread(n, 0);
	return true;
}

bool np_join(Netplay *n, const char *text)
{
	np_leave(n);
	GameCode g;
	n->ntargets = 0;
	if (gamecode_decode(text, &g)) {
		n->join_code = g;
		n->targets[n->ntargets].ip = g.ip;
		n->targets[n->ntargets++].port = g.port;
		/* the same network: the host answers a broadcast to its own port */
		n->targets[n->ntargets].ip = 0xffffffff;
		n->targets[n->ntargets++].port = g.local_port;
		uint32_t local = net_local_ip();
		if (local) { n->targets[n->ntargets].ip = local | 0xff; n->targets[n->ntargets++].port = g.local_port; }
	} else {
		NetAddr a;
		if (!net_parse(text, NP_DEFAULT_PORT, &a)) {
			snprintf(n->status, sizeof(n->status), "THAT IS NOT A GAME CODE OR AN ADDRESS");
			return false;
		}
		n->targets[n->ntargets++] = a;
	}
	if (!net_open(&n->sock, 0)) { snprintf(n->status, sizeof(n->status), "CANNOT OPEN A NETWORK PORT"); return false; }
	if (!n->my_id) n->my_id = ((uint32_t)rand() << 16 ^ (uint32_t)rand()) * 2654435761u ^ net_ms() ^ (uint32_t)(uintptr_t)n;
	n->host = false;
	n->phase = NP_JOIN_SETUP;
	n->last_hello = 0;
	snprintf(n->status, sizeof(n->status), "CONNECTING...");
	start_thread(n, 1);
	return true;
}

void np_set_cabinet(Netplay *n, int max_players)
{
	if (!n->host || n->phase != NP_HOST_LOBBY) return;
	if (max_players == 2) {
		for (int s = 2; s < NP_MAX_PLAYERS; s++)
			if (n->slot_used[s]) return;   /* players 3/4 are in: keep 4 */
	}
	n->max_players = max_players == 4 ? 4 : 2;
	n->set.four_players = n->max_players == 4;
}

int np_player_count(const Netplay *n)
{
	int c = 0;
	for (int s = 0; s < NP_MAX_PLAYERS; s++) c += n->slot_used[s];
	return c;
}

/* The input delay that suits a ping: about the time the others' controls take to arrive, so that most of them
 * are here before they are needed and little has to be run again. Four players hear each other through the host. */
int np_delay_for(int ping_ms, int players)
{
	int d = (ping_ms / 2 + 8) / 17 + (players > 2 ? 1 : 0);
	return d < 1 ? 1 : d > 4 ? 4 : d;
}

bool np_active(const Netplay *n) { return n->phase != NP_OFF && n->phase != NP_ENDED; }
bool np_playing(const Netplay *n) { return n->phase == NP_PLAYING; }

int np_ping(const Netplay *n)
{
	int worst = 0;
	for (int s = 0; s < NP_MAX_PLAYERS; s++)
		if (n->peers[s].used && n->peers[s].rtt > worst) worst = n->peers[s].rtt;
	return worst;
}

/* ---- the match: inputs ------------------------------------------------------------------- */
static void begin_match(Netplay *n)
{
	free_match(n);
	n->states = (uint8_t *)malloc(n->game.state_size * NP_STATES);
	for (int i = 0; i < NP_STATES; i++) n->state_frame[i] = -1;
	memset(n->input, 0, sizeof(n->input));
	memset(n->used, 0, sizeof(n->used));
	memset(n->look, 0, sizeof(n->look));
	memset(n->look_serial, 0, sizeof(n->look_serial));
	for (int s = 0; s < NP_MAX_PLAYERS; s++) {
		for (int i = 0; i < NP_RING; i++) n->input_frame[s][i] = -1;
		if (!n->slot_used[s]) { n->known[s] = NEVER; continue; }
		/* the first `delay` frames have no input from anyone */
		for (int f = 0; f < n->set.delay; f++) { n->input[s][f] = 0; n->input_frame[s][f] = f; }
		n->known[s] = n->set.delay - 1;
	}
	for (int s = 0; s < NP_MAX_PLAYERS; s++)
		for (int k = 0; k < NP_MAX_PLAYERS; k++) n->peers[s].ack[k] = n->set.delay - 1;
	n->cur = 0;
	n->local_next = n->set.delay;
	n->rollback_from = NEVER;
	n->hash_next = 120;
	memset(n->my_hash_frame, 0xff, sizeof(n->my_hash_frame));
	n->desynced = false;
	n->rollbacks = n->rollback_frames = n->stalls = 0;
	n->game.start(n->game.ctx, &n->set);
}

static void store_input(Netplay *n, int s, int32_t f, uint8_t v)
{
	if (s < 0 || s >= NP_MAX_PLAYERS || !n->slot_used[s]) return;
	if (f <= n->known[s] || f < n->cur - NP_RING / 2 || f > n->cur + NP_RING / 2) return;
	int i = f & (NP_RING - 1);
	if (n->input_frame[s][i] == f) return;
	n->input[s][i] = v;
	n->input_frame[s][i] = f;
	while (n->input_frame[s][(n->known[s] + 1) & (NP_RING - 1)] == n->known[s] + 1) n->known[s]++;
	if (f < n->cur && v != n->used[s][i] && f < n->rollback_from)
		n->rollback_from = f;
}

static uint8_t input_for(const Netplay *n, int s, int32_t f)
{
	if (!n->slot_used[s]) return 0;
	int i = f & (NP_RING - 1);
	if (n->input_frame[s][i] == f) return n->input[s][i];
	/* not here yet: guess the player still does what they last did */
	return n->input[s][n->known[s] & (NP_RING - 1)];
}

static int32_t min_known(const Netplay *n)
{
	int32_t m = NEVER;
	for (int s = 0; s < NP_MAX_PLAYERS; s++)
		if (n->slot_used[s] && n->known[s] < m) m = n->known[s];
	return m;
}

static void simulate(Netplay *n, int32_t f, bool presented)
{
	uint8_t in[NP_MAX_PLAYERS];
	for (int s = 0; s < NP_MAX_PLAYERS; s++) {
		in[s] = input_for(n, s, f);
		n->used[s][f & (NP_RING - 1)] = in[s];
	}
	int si = f % NP_STATES;
	n->game.save(n->game.ctx, n->states + (size_t)si * n->game.state_size);
	n->state_frame[si] = f;
	n->game.run(n->game.ctx, in, presented);
}

static void send_inputs(Netplay *n)
{
	for (int dest = 0; dest < NP_MAX_PLAYERS; dest++) {
		NpPeer *pe = &n->peers[dest];
		if (!pe->used) continue;
		Pkt p;
		p_begin(&p, P_INPUT);
		p_u32(&p, (uint32_t)n->cur);
		for (int s = 0; s < NP_MAX_PLAYERS; s++) p_u32(&p, (uint32_t)(s == n->my_slot ? n->local_next - 1 : n->known[s]));
		int nb_at = p.n;
		p_u8(&p, 0);
		int nb = 0;
		for (int s = 0; s < NP_MAX_PLAYERS; s++) {
			if (!n->slot_used[s]) continue;
			/* joiners send their own input; the host sends everyone's but the joiner's own */
			if (n->host ? (s == pe->slot) : (s != n->my_slot)) continue;
			int32_t last = (s == n->my_slot) ? n->local_next - 1 : n->known[s];
			int32_t first = pe->ack[s] + 1;
			if (first < last - 60) first = last - 60;
			if (first > last) continue;
			int count = (int)(last - first + 1);
			p_u8(&p, (unsigned)s);
			p_u32(&p, (uint32_t)first);
			p_u8(&p, (unsigned)count);
			for (int32_t f = first; f <= last; f++) p_u8(&p, n->input[s][f & (NP_RING - 1)]);
			nb++;
		}
		p.b[nb_at] = (uint8_t)nb;
		send_raw(n, &pe->addr, &p);
	}
}

/* ---- checksums of confirmed states -------------------------------------------------------- */
static void hash_check(Netplay *n)
{
	int32_t f = n->hash_next;
	if (f > min_known(n) + 1 || f >= n->cur) return;
	int si = f % NP_STATES;
	if (n->state_frame[si] != f) { n->hash_next += 120; return; }   /* fell out of the ring */
	uint32_t crc = rom_crc32(n->states + (size_t)si * n->game.state_size, n->game.state_size);
	if (getenv("HOOK_NET_DUMP")) {
		/* (debugging a reported desync: every checked state to a file, to be compared with another player's) */
		char fn[512];
		snprintf(fn, sizeof(fn), "%s/net_%06d.bin", getenv("HOOK_NET_DUMP"), (int)f);
		FILE *df = fopen(fn, "wb");
		if (df) { fwrite(n->states + (size_t)si * n->game.state_size, 1, n->game.state_size, df); fclose(df); }
	}
	int k = (f / 120) & 7;
	n->my_hash[k] = crc;
	n->my_hash_frame[k] = f;
	Pkt p;
	p_begin(&p, P_HASH);
	p_u32(&p, (uint32_t)f);
	p_u32(&p, crc);
	send_all(n, &p);
	n->hash_next += 120;
}

static void hash_received(Netplay *n, int32_t f, uint32_t crc)
{
	int k = (f / 120) & 7;
	if (n->my_hash_frame[k] == f && n->my_hash[k] != crc && !n->desynced) {
		n->desynced = true;
		snprintf(n->status, sizeof(n->status), "DESYNC AT FRAME %d", f);
		fprintf(stderr, "netplay: desync at frame %d\n", f);
	}
}

/* ---- how the players look (their colours): no part of the game, told round twice a second ------------------- */
void np_set_look(Netplay *n, const uint8_t look[NP_LOOK])
{
	if (n->my_slot < 0 || n->my_slot >= NP_MAX_PLAYERS) return;
	if (n->look_serial[n->my_slot] && !memcmp(n->look[n->my_slot], look, NP_LOOK)) return;
	memcpy(n->look[n->my_slot], look, NP_LOOK);
	if (!++n->look_serial[n->my_slot]) n->look_serial[n->my_slot] = 1;
}
const uint8_t *np_look(const Netplay *n, int slot, uint8_t *serial)
{
	if (slot < 0 || slot >= NP_MAX_PLAYERS) { if (serial) *serial = 0; return n->look[0]; }
	if (serial) *serial = n->look_serial[slot];
	return n->look[slot];
}
static void send_looks(Netplay *n)
{
	/* a joiner tells the host its own; the host tells everyone all of them */
	Pkt p;
	p_begin(&p, P_LOOK);
	const int at = p.n;
	int count = 0;
	p_u8(&p, 0);
	for (int s = 0; s < NP_MAX_PLAYERS; s++) {
		if (!n->look_serial[s] || (!n->host && s != n->my_slot)) continue;
		p_u8(&p, (unsigned)s);
		p_u8(&p, n->look_serial[s]);
		for (int i = 0; i < NP_LOOK; i++) p_u8(&p, n->look[s][i]);
		count++;
	}
	if (!count) return;
	p.b[at] = (uint8_t)count;
	send_all(n, &p);
}
static void looks_received(Netplay *n, Rd *r, int from_slot)   /* from_slot: the joiner it came from (the host hears each of its own only), -1: from the host */
{
	const unsigned count = r_u8(r);
	for (unsigned k = 0; k < count && !r->bad; k++) {
		const unsigned s = r_u8(r), serial = r_u8(r);
		uint8_t look[NP_LOOK];
		for (int i = 0; i < NP_LOOK; i++) look[i] = (uint8_t)r_u8(r);
		if (r->bad || s >= NP_MAX_PLAYERS || s == (unsigned)n->my_slot || !serial) continue;
		if (from_slot >= 0 && (int)s != from_slot) continue;
		if (n->look_serial[s] == serial) continue;
		memcpy(n->look[s], look, NP_LOOK);
		n->look_serial[s] = (uint8_t)serial;
	}
}

/* ---- receiving ------------------------------------------------------------------------------ */
static int peer_of(Netplay *n, const NetAddr *a)
{
	for (int s = 0; s < NP_MAX_PLAYERS; s++)
		if (n->peers[s].used && net_addr_eq(&n->peers[s].addr, a)) return s;
	return -1;
}

static void send_lobby(Netplay *n)
{
	Pkt p;
	p_begin(&p, P_LOBBY);
	p_u8(&p, (unsigned)n->max_players);
	p_u16(&p, n->set.dsw);
	p_u8(&p, n->set.four_players);
	p_u8(&p, n->set.delay);
	for (int q = 0; q < 16; q++) p_u8(&p, n->set.plus[q]);
	unsigned mask = 0;
	for (int s = 0; s < NP_MAX_PLAYERS; s++) if (n->slot_used[s]) mask |= 1u << s;
	p_u8(&p, mask);
	for (int s = 0; s < NP_MAX_PLAYERS; s++) p_str(&p, n->slot_name[s]);
	p_text(&p, n->rom_title, 32);
	p_text(&p, n->rom_words, 40);
	send_all(n, &p);
}

static void host_packet(Netplay *n, const NetAddr *from, Rd *r, int type)
{
	int s = peer_of(n, from);
	if (s >= 0) n->peers[s].last_heard = net_ms();
	Pkt p;
	switch (type) {
	case P_HELLO: {
		uint32_t crc = r_u32(r);
		unsigned proto = r_u8(r);
		char name[16], their_title[32] = "", their_words[40] = "";
		r_str(r, name);
		uint32_t id = r_u32(r);
		if (r->bad) return;
		r_text(r, their_title, 32);
		r_text(r, their_words, 40);
		const uint32_t their_build = r->n - r->pos >= 4 ? r_u32(r) : 0;
		int reason = 0;
		if (proto != NP_PROTOCOL || their_build != n->game.build) reason = R_PROTO;
		else if (crc != n->rom_crc) reason = R_ROM;
		/* the same joiner reaching us by a second path (LAN and internet) */
		int slot = -1;
		for (int k = 1; k < NP_MAX_PLAYERS; k++)
			if (n->peers[k].used && n->peers[k].id == id) slot = k;
		if (slot < 0 && !reason) {
			if (n->phase != NP_HOST_LOBBY) reason = R_STARTED;
			else {
				for (int k = 1; k < n->max_players; k++) if (!n->slot_used[k]) { slot = k; break; }
				if (slot < 0) reason = R_FULL;
			}
		}
		if (reason) {
			p_begin(&p, P_REJECT);
			p_u8(&p, (unsigned)reason);
			p_text(&p, n->rom_title, 32);
			p_text(&p, n->rom_words, 40);
			send_raw(n, from, &p);
			if (reason == R_ROM)
				snprintf(n->status, sizeof(n->status), "%.15s HAS A DIFFERENT ROM SET (%.30s)", name, their_words);
			else if (reason == R_PROTO)
				snprintf(n->status, sizeof(n->status), "%.15s HAS ANOTHER VERSION OF HOOK: YOU BOTH NEED THE SAME RELEASE", name);
			return;
		}
		NpPeer *pe = &n->peers[slot];
		if (!pe->used) {
			memset(pe, 0, sizeof(*pe));
			pe->used = true;
			pe->addr = *from;
			pe->slot = (uint8_t)slot;
			pe->id = id;
			n->slot_used[slot] = true;
		}
		pe->last_heard = net_ms();
		snprintf(pe->name, 16, "%s", name);
		snprintf(n->slot_name[slot], 16, "%s", name);
		p_begin(&p, P_WELCOME);
		p_u8(&p, (unsigned)slot);
		p_u8(&p, (unsigned)n->max_players);
		send_raw(n, from, &p);
		send_lobby(n);
		break;
	}
	case P_KEEP:
		if (s < 0) return;
		p_begin(&p, P_PONG);
		p_u32(&p, r_u32(r));
		send_raw(n, from, &p);
		break;
	case P_PONG:
		if (s < 0) return;
		n->peers[s].rtt = (int32_t)(net_ms() - r_u32(r));
		break;
	case P_READY:
		if (s >= 0) n->peers[s].ready = true;
		break;
	case P_INPUT:
		if (s < 0) return;
		/* fall through to the shared handler */
		break;
	case P_HASH:
		if (s >= 0) { int32_t f = (int32_t)r_u32(r); hash_received(n, f, r_u32(r)); }
		break;
	case P_LOOK:
		if (s >= 0) looks_received(n, r, n->peers[s].slot);
		break;
	case P_BYE:
		if (s < 0) return;
		if (n->phase == NP_PLAYING || n->phase == NP_STARTING) {
			char why[64];
			snprintf(why, sizeof(why), "%.15s LEFT THE GAME", n->peers[s].name);
			end_match(n, why);
		} else {
			n->peers[s].used = false;
			n->slot_used[s] = false;
			n->slot_name[s][0] = 0;
			send_lobby(n);
		}
		break;
	}
}

static void input_packet(Netplay *n, int s, Rd *r)
{
	NpPeer *pe = &n->peers[s];
	pe->frame = (int32_t)r_u32(r);
	for (int k = 0; k < NP_MAX_PLAYERS; k++) {
		int32_t a = (int32_t)r_u32(r);
		if (a > pe->ack[k] && a < NEVER) pe->ack[k] = a;
	}
	int nb = (int)r_u8(r);
	for (int b = 0; b < nb && !r->bad; b++) {
		int slot = (int)r_u8(r);
		int32_t first = (int32_t)r_u32(r);
		int count = (int)r_u8(r);
		for (int i = 0; i < count && !r->bad; i++) {
			uint8_t v = (uint8_t)r_u8(r);
			/* a joiner may only send its own input */
			if (n->host && slot != pe->slot) continue;
			store_input(n, slot, first + i, v);
		}
	}
}

static void guest_packet(Netplay *n, const NetAddr *from, Rd *r, int type)
{
	NpPeer *h = &n->peers[0];
	if (n->phase == NP_JOINING && type == P_PUNCH) {
		/* the host is calling: answer straight away, to that address too */
		if (n->ntargets < 4) n->targets[n->ntargets++] = *from;
		n->last_hello = 0;
		return;
	}
	if (n->phase == NP_JOINING) {
		if (type == P_WELCOME) {
			memset(h, 0, sizeof(*h));
			h->used = true;
			h->addr = *from;
			h->slot = 0;
			h->last_heard = net_ms();
			n->my_slot = (int)r_u8(r);
			n->max_players = (int)r_u8(r);
			n->phase = NP_JOIN_LOBBY;
			snprintf(n->status, sizeof(n->status), "JOINED AS PLAYER %d: WAITING FOR THE HOST", n->my_slot + 1);
		} else if (type == P_REJECT) {
			static const char *why[] = { "", "", "THE GAME IS FULL",
				"THE HOST HAS ANOTHER VERSION OF THIS PROGRAM: BOTH OF YOU NEED THE SAME RELEASE", "THE GAME HAS ALREADY STARTED" };
			unsigned k = r_u8(r);
			r_text(r, n->host_rom_title, 32);
			r_text(r, n->host_rom_words, 40);
			if (k == R_ROM) {
				char msg[256];
				snprintf(msg, sizeof(msg), "YOUR ROM SETS DIFFER.  HOST: %.30s - %.39s.  YOU: %.30s - %.39s.  "
					"BOTH NEED THE SAME SET (THE WORDS MUST MATCH)", n->host_rom_title, n->host_rom_words, n->rom_title, n->rom_words);
				end_match(n, msg);
			} else {
				end_match(n, k < 5 ? why[k] : "REFUSED");
			}
		}
		return;
	}
	if (!h->used || !net_addr_eq(&h->addr, from)) return;
	h->last_heard = net_ms();
	Pkt p;
	switch (type) {
	case P_LOBBY: {
		n->max_players = (int)r_u8(r);
		n->set.dsw = (uint16_t)r_u16(r);
		n->set.four_players = (uint8_t)r_u8(r);
		n->set.delay = (uint8_t)r_u8(r);
		for (int q = 0; q < 16; q++) n->set.plus[q] = (uint8_t)r_u8(r);
		unsigned mask = r_u8(r);
		for (int s = 0; s < NP_MAX_PLAYERS; s++) { n->slot_used[s] = (mask >> s) & 1; r_str(r, n->slot_name[s]); }
		r_text(r, n->host_rom_title, 32);
		r_text(r, n->host_rom_words, 40);
		break;
	}
	case P_PONG: h->rtt = (int32_t)(net_ms() - r_u32(r)); break;
	case P_KEEP: p_begin(&p, P_PONG); p_u32(&p, r_u32(r)); send_raw(n, from, &p); break;
	case P_START:
		if (n->phase == NP_JOIN_LOBBY) {
			n->set.dsw = (uint16_t)r_u16(r);
			n->set.four_players = (uint8_t)r_u8(r);
			n->set.delay = (uint8_t)r_u8(r);
			for (int q = 0; q < 16; q++) n->set.plus[q] = (uint8_t)r_u8(r);
			unsigned mask = r_u8(r);
			n->max_players = (int)r_u8(r);
			for (int s = 0; s < NP_MAX_PLAYERS; s++) n->slot_used[s] = (mask >> s) & 1;
			begin_match(n);
			n->phase = NP_STARTING;
			snprintf(n->status, sizeof(n->status), "STARTING...");
		}
		if (n->phase == NP_STARTING) { p_begin(&p, P_READY); send_raw(n, from, &p); }
		break;
	case P_GO:
		if (n->phase == NP_STARTING) { n->phase = NP_PLAYING; n->start_time = net_ms(); }
		break;
	case P_HASH: { int32_t f = (int32_t)r_u32(r); hash_received(n, f, r_u32(r)); break; }
	case P_LOOK: looks_received(n, r, -1); break;
	case P_BYE: {
		/* the host ends it for everyone: why, if it said (another player left, or was lost) */
		char why[BYE_REASON];
		why[0] = 0;
		if (r->n - r->pos >= BYE_REASON) r_text(r, why, BYE_REASON);
		end_match(n, why[0] ? why : n->phase == NP_PLAYING ? "THE HOST LEFT THE GAME" : "THE HOST CLOSED THE GAME");
		break;
	}
	}
}

static void receive(Netplay *n)
{
	uint8_t buf[1500];
	NetAddr from;
	int len;
	while (n->sock.fd != -1 && (len = net_recv(&n->sock, &from, buf, sizeof(buf))) > 0) {
		if (len < 4 || buf[0] != 'H' || buf[1] != 'K') continue;
		Rd r = { buf, len, 4, false };
		int type = buf[3];
		/* (a hello and a refusal are read whatever the protocol: a joiner with another version is told so, and is
		 * not left waiting for an answer it cannot read) */
		if (buf[2] != NP_PROTOCOL && type != P_HELLO && type != P_REJECT) continue;
		if (n->host) host_packet(n, &from, &r, type);
		else guest_packet(n, &from, &r, type);
		if (n->phase == NP_ENDED || n->phase == NP_OFF) return;
		if (type == P_INPUT && (n->phase == NP_PLAYING || n->phase == NP_STARTING)) {
			int s = n->host ? peer_of(n, &from) : 0;
			if (s >= 0) {
				if (!n->host && n->phase == NP_STARTING) { n->phase = NP_PLAYING; n->start_time = net_ms(); }
				input_packet(n, s, &r);
			}
		}
	}
}

/* ---- the lobby and the start ------------------------------------------------------------------- */
bool np_start(Netplay *n)
{
	/* (the input delay by the worst ping in the lobby, if the host left it to us) */
	if (n->host && n->auto_delay && n->phase == NP_HOST_LOBBY) n->set.delay = (uint8_t)np_delay_for(np_ping(n), np_player_count(n));
	if (!n->host || n->phase != NP_HOST_LOBBY || np_player_count(n) < 2) return false;
	n->set.four_players = n->max_players == 4;
	for (int s = 0; s < NP_MAX_PLAYERS; s++) n->peers[s].ready = false;
	begin_match(n);
	n->phase = NP_STARTING;
	snprintf(n->status, sizeof(n->status), "STARTING...");
	return true;
}

static void timeouts(Netplay *n)
{
	uint32_t now = net_ms();
	for (int s = 0; s < NP_MAX_PLAYERS; s++) {
		NpPeer *pe = &n->peers[s];
		if (!pe->used || (int32_t)(now - pe->last_heard) < TIMEOUT_MS) continue;
		if (!n->host) { end_match(n, "LOST THE CONNECTION TO THE HOST"); return; }
		if (n->phase == NP_PLAYING || n->phase == NP_STARTING) {
			char why[64];
			snprintf(why, sizeof(why), "LOST THE CONNECTION TO %.15s", pe->name);
			end_match(n, why);
			return;
		}
		pe->used = false;
		n->slot_used[s] = false;
		n->slot_name[s][0] = 0;
		send_lobby(n);
	}
}

static void keepalive(Netplay *n)
{
	uint32_t now = net_ms();
	if (now - n->last_lobby < 250) return;
	n->last_lobby = now;
	Pkt p;
	p_begin(&p, P_KEEP);
	p_u32(&p, now);
	send_all(n, &p);
	if (n->host && n->phase == NP_HOST_LOBBY) send_lobby(n);
}

bool np_tick(Netplay *n, uint8_t local_input)
{
	n->local_input = local_input;
	if (n->phase == NP_OFF || n->phase == NP_ENDED) return false;
	flush_delayed(n);
	if (n->phase == NP_JOIN_SETUP) {
		if (!n->setup_done) return false;
		join_thread_done(n);
		n->phase = NP_JOINING;
		n->join_started = net_ms();
		return false;
	}
	if (n->phase == NP_HOST_SETUP) {
		if (!n->setup_done) return false;
		join_thread_done(n);
		GameCode g = { n->public_addr.ip, n->public_addr.port, n->sock.port };
		gamecode_encode(&g, n->code);
		char a[32];
		net_addr_str(&n->public_addr, a, sizeof(a));
		if (n->upnp_ok || n->pmp_ok) snprintf(n->status, sizeof(n->status), "YOUR ROUTER OPENED PORT %u FOR THE GAME (%s). FRIENDS JUST NEED THE CODE.", n->public_addr.port, a);
		else if (n->strict_nat) snprintf(n->status, sizeof(n->status), "YOUR ROUTER GIVES EVERY CONNECTION A DIFFERENT PORT (STRICT NAT). LET A FRIEND HOST, OR FORWARD THE PORT ON IT.");
		else if (n->shared_address) snprintf(n->status, sizeof(n->status), "YOUR PROVIDER SHARES YOUR ADDRESS, SO NO PORT CAN BE OPENED. USE A JOIN-BACK CODE, OR LET A FRIEND HOST.");
		else if (n->stun_ok) snprintf(n->status, sizeof(n->status), "YOUR ROUTER DID NOT OPEN A PORT BY ITSELF. TRY THE CODE; IF A FRIEND CANNOT GET IN, ADD THEIR JOIN-BACK CODE.");
		else snprintf(n->status, sizeof(n->status), "NO INTERNET ADDRESS FOUND: LAN ONLY (%s)", a);
		n->phase = NP_HOST_LOBBY;
		return false;
	}
	receive(n);
	if (n->phase == NP_ENDED || n->phase == NP_OFF) return false;
	timeouts(n);
	if (n->phase == NP_ENDED) return false;

	if (n->phase == NP_JOINING) {
		uint32_t now = net_ms();
		if (now - n->last_hello > 250) {
			n->last_hello = now;
			Pkt p;
			p_begin(&p, P_HELLO);
			p_u32(&p, n->rom_crc);
			p_u8(&p, NP_PROTOCOL);
			p_str(&p, n->my_name);
			p_u32(&p, n->my_id);
			p_text(&p, n->rom_title, 32);
			p_text(&p, n->rom_words, 40);
			p_u32(&p, n->game.build);
			for (int i = 0; i < n->ntargets; i++) send_raw(n, &n->targets[i], &p);
		}
		if (now - n->join_started > 90000) {
			char msg[256];
			snprintf(msg, sizeof(msg), "NO ANSWER FROM THE HOST.  CHECK THE CODE.  IF THE HOST'S LOBBY SAYS THE PORT "
				"COULD NOT BE OPENED, THE HOST NEEDS TO FORWARD UDP PORT %u ON THEIR ROUTER (OR USE A LAN / VPN)",
				n->join_code.port ? n->join_code.port : NP_DEFAULT_PORT);
			end_match(n, msg);
		}
		return false;
	}
	if (n->phase == NP_HOST_LOBBY || n->phase == NP_JOIN_LOBBY) {
		keepalive(n);
		if (n->host && net_ms() - n->last_punch > 200) {
			n->last_punch = net_ms();
			Pkt p;
			p_begin(&p, P_PUNCH);
			for (int i = 0; i < 4; i++)
				if ((int32_t)(n->punch_until[i] - net_ms()) > 0) send_raw(n, &n->punch[i], &p);
		}
		return false;
	}
	if (n->phase == NP_STARTING) {
		keepalive(n);
		if (n->host) {
			uint32_t now = net_ms();
			if (now - n->last_send > 100) {
				n->last_send = now;
				Pkt p;
				p_begin(&p, P_START);
				p_u16(&p, n->set.dsw);
				p_u8(&p, n->set.four_players);
				p_u8(&p, n->set.delay);
				for (int q = 0; q < 16; q++) p_u8(&p, n->set.plus[q]);
				unsigned mask = 0;
				for (int s = 0; s < NP_MAX_PLAYERS; s++) if (n->slot_used[s]) mask |= 1u << s;
				p_u8(&p, mask);
				p_u8(&p, (unsigned)n->max_players);
				send_all(n, &p);
			}
			bool all = true;
			for (int s = 1; s < NP_MAX_PLAYERS; s++) if (n->peers[s].used && !n->peers[s].ready) all = false;
			if (all) {
				n->phase = NP_PLAYING;
				n->start_time = now;
				n->go_until = now + 2000;
			}
		}
		return false;
	}

	/* NP_PLAYING */
	if (n->host && (int32_t)(n->go_until - net_ms()) > 0) {
		Pkt p;
		p_begin(&p, P_GO);
		send_all(n, &p);
	}
	keepalive(n);
	if (net_ms() - n->last_look > 500) { n->last_look = net_ms(); send_looks(n); }
	/* this peer's input, `delay` frames ahead */
	if (n->local_next <= n->cur + n->set.delay) {
		store_input(n, n->my_slot, n->local_next, local_input);
		n->local_next++;
	}
	/* corrections: go back to the first wrong guess and run forward again */
	if (n->rollback_from < n->cur) {
		int32_t f0 = n->rollback_from;
		int si = f0 % NP_STATES;
		if (n->state_frame[si] != f0) {
			end_match(n, "ROLLBACK TOO DEEP (CONNECTION TOO SLOW)");
			return false;
		}
		n->game.load(n->game.ctx, n->states + (size_t)si * n->game.state_size);
		for (int32_t f = f0; f < n->cur; f++) simulate(n, f, false);
		n->rollbacks++;
		n->rollback_frames += (uint32_t)(n->cur - f0);
		n->last_rollback = (int)(n->cur - f0);
		n->rollback_from = NEVER;
	}
	hash_check(n);
	/* wait for inputs rather than guess too far ahead */
	bool advance = n->cur <= min_known(n) + NP_MAX_ROLLBACK;
	if (!advance) n->stalls++;
	/* running ahead of the others: idle every other frame until they catch up */
	if (advance) {
		int32_t slowest = NEVER;
		for (int s = 0; s < NP_MAX_PLAYERS; s++) {
			if (!n->peers[s].used) continue;
			int32_t est = n->peers[s].frame + (n->peers[s].rtt / 2 + 8) / 17;
			if (est < slowest) slowest = est;
		}
		if (slowest != NEVER && n->cur - slowest > 2) {
			n->skip_toggle ^= 1;
			if (n->skip_toggle) advance = false;
		}
	}
	bool presented = false;
	if (advance) {
		simulate(n, n->cur, true);
		n->cur++;
		presented = true;
	}
	send_inputs(n);
	return presented;
}
