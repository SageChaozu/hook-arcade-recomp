/* gamecode.h - game codes for joining a netplay host */
#ifndef HOOK_GAMECODE_H
#define HOOK_GAMECODE_H
#include <stdint.h>
#include <stdbool.h>

#define GAMECODE_VERSION 1
#define GAMECODE_LEN 17   /* "XXXXX-XXXXX-XXXXX" */

typedef struct GameCode {
	uint32_t ip;          /* public IPv4 (or LAN, when no public address was found) */
	uint16_t port;        /* public port */
	uint16_t local_port;  /* the host's own port, for LAN broadcast */
} GameCode;

void gamecode_encode(const GameCode *g, char out[GAMECODE_LEN + 1]);
bool gamecode_decode(const char *text, GameCode *g);

#endif
