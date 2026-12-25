/*
 * netplay.h - online play with rollback, no server: one player hosts and
 * shares a game code, up to three others join. The host relays everyone's
 * inputs (a star), so joiners only ever talk to the host.
 */
#ifndef HOOK_NETPLAY_H
#define HOOK_NETPLAY_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "sock.h"
#include "nat.h"
#include "gamecode.h"

#define NP_MAX_PLAYERS 4
#define NP_RING 256              /* frames of input kept per player */
#define NP_STATES 16             /* frames of save states kept for rollback */
#define NP_MAX_ROLLBACK 12       /* the most frames a peer may run ahead of confirmed input */
#define NP_DEFAULT_PORT 7845
#define NP_PROTOCOL 8           /* 8: Plus's Super on a button of its own; 7: Plus's randomizer in the rules (the longer levels gone); 6: the game's build is told on joining */
#define NP_LOOK 130               /* bytes of how a player looks (the frontend's: the colours taken): not part of the game */

/* a player's input for one frame: what each arcade player's controls do */
enum { NPB_UP = 1, NPB_DOWN = 2, NPB_LEFT = 4, NPB_RIGHT = 8, NPB_ATTACK = 16, NPB_JUMP = 32, NPB_START = 64, NPB_COIN = 128 };

typedef struct NpSettings {
	uint16_t dsw;            /* the board's DIP switches (port 0x04) */
	uint8_t four_players;    /* cabinet: 4 players (else 2) */
	uint8_t delay;           /* input delay in frames */
	uint8_t plus[16];        /* the game's rules (the frontend's PlusRules), as bytes */
} NpSettings;

/* how the session drives the game */
typedef struct NpGame {
	void *ctx;
	size_t state_size;
	void (*save)(void *ctx, uint8_t *out);
	void (*load)(void *ctx, const uint8_t *in);
	void (*run)(void *ctx, const uint8_t inputs[NP_MAX_PLAYERS], bool presented);
	void (*start)(void *ctx, const NpSettings *s);   /* reset the board for a new match */
	uint32_t build;   /* which build of the game this is: players with different ones are not let in together (two builds
	                   * can play what looks like the same game and still not be the same, and are then reported out of sync) */
} NpGame;

typedef enum {
	NP_OFF, NP_HOST_SETUP, NP_HOST_LOBBY, NP_JOIN_SETUP, NP_JOINING, NP_JOIN_LOBBY, NP_STARTING, NP_PLAYING, NP_ENDED
} NpPhase;

typedef struct NpPeer {
	bool used;
	NetAddr addr;
	uint8_t slot;
	char name[16];
	uint32_t last_heard;
	uint32_t ping_sent;
	int32_t rtt;
	int32_t frame;            /* the peer's current frame, as it last said */
	int32_t ack[NP_MAX_PLAYERS];   /* the last frame of each player's input it has */
	bool ready;
	uint32_t id;               /* a joiner's random id (the same joiner by two paths) */
} NpPeer;

typedef struct Netplay {
	NpPhase phase;
	bool host;
	NetSock sock;
	NpPeer peers[NP_MAX_PLAYERS];   /* host: joiners by slot; joiner: [0] = the host */
	int my_slot;
	int max_players;                /* 2 or 4 (the cabinet) */
	NpSettings set;
	uint32_t rom_crc;
	char my_name[16];
	bool slot_used[NP_MAX_PLAYERS];
	char slot_name[NP_MAX_PLAYERS][16];
	char status[128];
	char code[GAMECODE_LEN + 1];
	char end_reason[256];
	/* the ROM sets, in words people can compare: "Hook (World) / PARROT LAGOON SWORD" */
	char rom_title[32], rom_words[40];
	char host_rom_title[32], host_rom_words[40];
	uint32_t lan_ip;                /* the host's LAN address, for port forwarding advice */

	/* hosting: reaching the internet */
	NatUpnp upnp;
	NatPmp pmp;
	bool pmp_ok;                    /* the port was opened by NAT-PMP (upnp_ok: by UPnP) */
	bool shared_address;            /* the router's own address is not a public one: the provider shares one among many, and no port of ours can be opened */
	bool strict_nat;                /* the router gives every destination a different port: nobody can be led in by a code */
	char nat_detail[96];            /* what was tried to open the port, and what came of it (for the host's screen) */
	bool auto_delay;                /* the input delay is chosen by the ping when the match starts (else as set) */
	volatile int setup_done;
	void *setup_thread;
	NetAddr public_addr;
	bool upnp_ok, stun_ok;

	/* hole punching without a server: a joiner shows its own code (its public
	 * address); the host enters it and both send at once, which opens the way
	 * through most routers without forwarding a port */
	char my_code[GAMECODE_LEN + 1];
	NetAddr punch[4];
	uint32_t punch_until[4];
	uint32_t last_punch;

	/* joining */
	GameCode join_code;
	NetAddr targets[4];
	int ntargets;
	uint32_t join_started, last_hello;

	/* the match */
	NpGame game;
	int32_t cur;                         /* the next frame to simulate */
	int32_t local_next;                  /* the next frame of local input to record */
	uint8_t input[NP_MAX_PLAYERS][NP_RING];
	int32_t input_frame[NP_MAX_PLAYERS][NP_RING];
	int32_t known[NP_MAX_PLAYERS];       /* every input up to this frame is known */
	uint8_t used[NP_MAX_PLAYERS][NP_RING];   /* what the simulation used (real or predicted) */
	int32_t rollback_from;
	uint8_t *states;
	int32_t state_frame[NP_STATES];
	uint32_t last_send, last_lobby, start_time;
	int32_t hash_next;
	uint32_t my_hash[8];
	int32_t my_hash_frame[8];
	bool desynced;
	uint32_t go_until;
	int skip_toggle;

	/* statistics */
	uint32_t rollbacks, rollback_frames, stalls;
	int last_rollback;
	uint8_t local_input;
	/* testing: artificial latency (ms) and loss (percent) on sends */
	int sim_latency, sim_loss;
	void *delayq;
	int ndelayq;
	uint32_t my_id;
	/* how each player looks: sent round now and then while a match goes on (the host passes everyone's on). It is
	 * no part of the simulation: late or lost, the game is the same */
	uint8_t look[NP_MAX_PLAYERS][NP_LOOK];
	uint8_t look_serial[NP_MAX_PLAYERS];   /* (counts each change: 0, nothing said yet) */
	uint32_t last_look;
} Netplay;

void np_init(Netplay *n, const NpGame *game, uint32_t rom_crc, const char *name);
void np_set_rom_names(Netplay *n, const char *title, const char *words);
bool np_host(Netplay *n, uint16_t port, int max_players, const NpSettings *s);
bool np_join(Netplay *n, const char *code_or_address);
bool np_add_friend_code(Netplay *n, const char *code);   /* host: punch through to a joiner */
void np_leave(Netplay *n);                    /* also ends a match */
void np_set_cabinet(Netplay *n, int max_players);   /* host, in the lobby */
int np_delay_for(int ping_ms, int players);           /* the input delay (frames) that suits a ping */
bool np_start(Netplay *n);                    /* host: everyone in the lobby plays */
int np_player_count(const Netplay *n);

/* once a display frame: network, lobby, and in a match one simulated frame
 * (or none while waiting for input). Returns true if a frame was presented. */
bool np_tick(Netplay *n, uint8_t local_input);

bool np_active(const Netplay *n);             /* in a lobby or a match */
bool np_playing(const Netplay *n);
int np_ping(const Netplay *n);                /* the worst round trip, ms */
void np_set_look(Netplay *n, const uint8_t look[NP_LOOK]);                 /* this player's, to be told to the others */
const uint8_t *np_look(const Netplay *n, int slot, uint8_t *serial);       /* a player's, as last heard (serial 0: never) */

#endif
