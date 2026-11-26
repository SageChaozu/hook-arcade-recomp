/*
 * gamecode.c - "game codes": the host's public address and port and its
 * local port (for finding it on the same LAN by broadcast), with a check
 * byte that also carries the protocol version, in 15 characters of
 * Crockford base32: XXXXX-XXXXX-XXXXX. No server is involved.
 */
#include "gamecode.h"
#include <string.h>
#include <ctype.h>

static const char alphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
static const uint8_t scramble[8] = { 0x5a, 0xc3, 0x17, 0x9e, 0x64, 0x2b, 0xd8, 0x71 };   /* so codes don't read as addresses */

static uint8_t check(const uint8_t *p, int n)
{
	uint8_t c = (uint8_t)(0xa5 ^ GAMECODE_VERSION);
	for (int i = 0; i < n; i++) {
		c ^= p[i];
		for (int k = 0; k < 8; k++) c = (uint8_t)((c & 0x80) ? (c << 1) ^ 0x07 : c << 1);
	}
	return c;
}

void gamecode_encode(const GameCode *g, char *out)
{
	uint8_t b[9];
	b[0] = (uint8_t)(g->ip >> 24); b[1] = (uint8_t)(g->ip >> 16); b[2] = (uint8_t)(g->ip >> 8); b[3] = (uint8_t)g->ip;
	b[4] = (uint8_t)(g->port >> 8); b[5] = (uint8_t)g->port;
	b[6] = (uint8_t)(g->local_port >> 8); b[7] = (uint8_t)g->local_port;
	b[8] = check(b, 8);
	for (int i = 0; i < 8; i++) b[i] ^= scramble[i];
	/* 72 bits -> 15 characters (75 bits, the top 3 zero) */
	int o = 0;
	for (int i = 0; i < 15; i++) {
		int bit = 75 - 5 * (i + 1);   /* lowest bit of this group, in a 75-bit number */
		unsigned v = 0;
		for (int k = 4; k >= 0; k--) {
			int pos = bit + k;            /* 0 = least significant of the 72 */
			unsigned bitval = 0;
			if (pos < 72) {
				int byte = 8 - pos / 8;
				bitval = (b[byte] >> (pos % 8)) & 1;
			}
			v = (v << 1) | bitval;
		}
		out[o++] = alphabet[v];
		if (i == 4 || i == 9) out[o++] = '-';
	}
	out[o] = 0;
}

static int decode_char(int c)
{
	c = toupper(c);
	if (c == 'O') c = '0';
	if (c == 'I' || c == 'L') c = '1';
	const char *p = strchr(alphabet, c);
	return (p && c) ? (int)(p - alphabet) : -1;
}

bool gamecode_decode(const char *text, GameCode *g)
{
	int vals[15], n = 0;
	for (const char *p = text; *p && n <= 15; p++) {
		if (*p == '-' || *p == ' ' || *p == '\t') continue;
		int v = decode_char(*p);
		if (v < 0) return false;
		vals[n++] = v;
	}
	if (n != 15) return false;
	uint8_t b[9] = { 0 };
	for (int i = 0; i < 15; i++) {
		int bit = 75 - 5 * (i + 1);
		for (int k = 0; k < 5; k++) {
			int pos = bit + k;
			if ((vals[i] >> k) & 1) {
				if (pos >= 72) return false;
				b[8 - pos / 8] |= (uint8_t)(1u << (pos % 8));
			}
		}
	}
	for (int i = 0; i < 8; i++) b[i] ^= scramble[i];
	if (check(b, 8) != b[8]) return false;
	g->ip = ((uint32_t)b[0] << 24) | (b[1] << 16) | (b[2] << 8) | b[3];
	g->port = (uint16_t)((b[4] << 8) | b[5]);
	g->local_port = (uint16_t)((b[6] << 8) | b[7]);
	return g->port != 0;
}
