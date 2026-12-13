/*
 * mame_export.c - the arcade game's replays for MAME, in replays/mame:
 *
 *   NAME.inp   MAME's own input recording:  mame hook -playback NAME.inp
 *              (its format is MAME's of 0.289; MAME may change it)
 *   NAME.lua   a script that plays the same inputs into any MAME with Lua:
 *              mame hook -autoboot_script NAME.lua
 *
 * The port runs the board as MAME does, frame for frame (tools/lockstep.py),
 * so the inputs alone, from power-on, play the same game. Not a Plus game
 * (MAME runs the game as it was) and not one played in training (those are
 * not recorded). Players' own colours are the port's: MAME shows the game's.
 *
 * MAME's input recording (emu/ioport.cpp, version 3.0): a 64-byte header,
 *   0x00 "MAMEINP\0", 0x08 u64 the time it was made, 0x10 u8 3, u8 0, 0x14 the
 *   machine's name (12), 0x20 what made it (32);
 * then, deflated (zlib), each frame from the first: s32 seconds and s64
 * attoseconds of the machine's time as the frame begins (MAME checks them:
 * frame k begins at k x 16663201666320000 attoseconds), u32 the speed
 * (1 << 20 is 100%), and each input port in the order of their names
 * (COINS_DSW3, DSW, P1_P2, P3_P4): u32 its default value (the DIP switches
 * are in it) and u32 its pressed bits.
 * The port's inputs for its frame k are MAME's for frame k + 1 (as lockstep.py
 * plays them; frame 0 has nothing pressed).
 */
#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <direct.h>
#define make_dir(d) _mkdir(d)
#else
#include <sys/stat.h>
#define make_dir(d) mkdir(d, 0755)
#endif

#define FRAME_ATTO 16663201666320000ull   /* MAME's M92 frame: 422 x 284 pixels at 26.666666 MHz / 4 */
#define MAME_ATTO_SEC 1000000000000000000ull
#define HI_ROM 0x27b90                     /* the game's first high score tables (hiscore.c) */

/* ---- deflate (fixed codes, greedy matches) in a zlib stream ---------------------------------------------- */
typedef struct { uint8_t *b; size_t n, cap; uint32_t bits; int nbits; } Out;

static void out_byte(Out *o, uint8_t v)
{
	if (o->n == o->cap) { o->cap = o->cap ? o->cap * 2 : 1 << 16; o->b = (uint8_t *)realloc(o->b, o->cap); }
	o->b[o->n++] = v;
}
static void put_bits(Out *o, uint32_t v, int n)   /* (low bit first) */
{
	o->bits |= v << o->nbits;
	o->nbits += n;
	while (o->nbits >= 8) { out_byte(o, (uint8_t)o->bits); o->bits >>= 8; o->nbits -= 8; }
}
static void put_code(Out *o, uint32_t code, int n)   /* (a Huffman code: high bit first) */
{
	uint32_t r = 0;
	for (int i = 0; i < n; i++) r |= ((code >> i) & 1) << (n - 1 - i);
	put_bits(o, r, n);
}
static void put_lit(Out *o, int v)
{
	if (v < 144) put_code(o, 0x30 + (uint32_t)v, 8);
	else if (v < 256) put_code(o, 0x190 + (uint32_t)(v - 144), 9);
	else if (v < 280) put_code(o, (uint32_t)(v - 256), 7);
	else put_code(o, 0xc0 + (uint32_t)(v - 280), 8);
}
static const uint16_t len_base[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
static const uint8_t len_extra[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const uint16_t dist_base[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const uint8_t dist_extra[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };

static void put_match(Out *o, int len, int dist)
{
	int i = 28;
	while (len_base[i] > len) i--;
	put_lit(o, 257 + i);
	if (len_extra[i]) put_bits(o, (uint32_t)(len - len_base[i]), len_extra[i]);
	int d = 29;
	while (dist_base[d] > dist) d--;
	put_code(o, (uint32_t)d, 5);
	if (dist_extra[d]) put_bits(o, (uint32_t)(dist - dist_base[d]), dist_extra[d]);
}

static uint8_t *zlib_pack(const uint8_t *in, size_t n, size_t *out_n)
{
	enum { WIN = 32768, HBITS = 15, TRIES = 32 };
	Out o = { 0 };
	out_byte(&o, 0x78); out_byte(&o, 0x01);
	put_bits(&o, 1, 1);   /* the last block */
	put_bits(&o, 1, 2);   /* fixed codes */
	int32_t *head = (int32_t *)malloc(sizeof(int32_t) << HBITS), *prev = (int32_t *)malloc(sizeof(int32_t) * WIN);
	for (int i = 0; i < 1 << HBITS; i++) head[i] = -1;
	size_t i = 0;
	while (i < n) {
		int best = 0, best_d = 0;
		uint32_t h = 0;
		if (i + 3 <= n) {
			h = ((uint32_t)in[i] << 10 ^ (uint32_t)in[i + 1] << 5 ^ in[i + 2]) & ((1u << HBITS) - 1);
			int32_t c = head[h];
			for (int t = 0; t < TRIES && c >= 0 && i - (size_t)c <= WIN - 1; t++) {
				int l = 0;
				const size_t max = n - i < 258 ? n - i : 258;
				while ((size_t)l < max && in[c + l] == in[i + l]) l++;
				if (l > best) { best = l; best_d = (int)(i - (size_t)c); if ((size_t)l == max) break; }
				const int32_t nx = prev[c % WIN];
				if (nx >= c) break;
				c = nx;
			}
		}
		const size_t step = best >= 3 ? (size_t)best : 1;
		if (best >= 3) put_match(&o, best, best_d); else put_lit(&o, in[i]);
		for (size_t k = 0; k < step; k++, i++)
			if (i + 3 <= n) {
				const uint32_t hk = ((uint32_t)in[i] << 10 ^ (uint32_t)in[i + 1] << 5 ^ in[i + 2]) & ((1u << HBITS) - 1);
				prev[i % WIN] = head[hk];
				head[hk] = (int32_t)i;
			}
		(void)h;
	}
	put_lit(&o, 256);
	if (o.nbits) put_bits(&o, 0, 8 - o.nbits);
	uint32_t s1 = 1, s2 = 0;
	for (size_t k = 0; k < n; k++) { s1 = (s1 + in[k]) % 65521; s2 = (s2 + s1) % 65521; }
	const uint32_t adler = s2 << 16 | s1;
	for (int k = 3; k >= 0; k--) out_byte(&o, (uint8_t)(adler >> (8 * k)));
	free(head);
	free(prev);
	*out_n = o.n;
	return o.b;
}

/* ---- the two files ---------------------------------------------------------------------------------------- */
static uint16_t board_dsw(const ReplayFile *r) { return (uint16_t)((r->dsw & ~0x0200) | (r->four ? 0 : 0x0200)); }

static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }

static bool write_inp(const char *path, const ReplayFile *r)
{
	enum { REC = 4 + 8 + 4 + 4 * 8 };
	const size_t frames = (size_t)r->frames + 1;
	uint8_t *raw = (uint8_t *)malloc(frames * REC);
	if (!raw) return false;
	uint64_t secs = 0, atto = 0;
	uint16_t p12 = 0xffff, coins = 0x7f, p34 = 0xffff;
	int e = 0;
	const uint16_t dsw = board_dsw(r);
	for (size_t k = 0; k < frames; k++) {
		/* (MAME's frame k has the port's inputs of its frame k - 1) */
		while (k > 0 && e < r->count && r->ev[e].frame <= k - 1) { p12 = r->ev[e].p1_p2; coins = r->ev[e].coins; p34 = r->ev[e].p3_p4; e++; }
		uint8_t *p = raw + k * REC;
		put32(p, (uint32_t)secs);
		put32(p + 4, (uint32_t)atto);
		put32(p + 8, (uint32_t)(atto >> 32));
		put32(p + 12, 1u << 20);
		put32(p + 16, 0xff7f); put32(p + 20, (uint32_t)(~coins & 0x3f));   /* COINS_DSW3: starts, coins, service */
		put32(p + 24, dsw); put32(p + 28, 0);                                /* DSW */
		put32(p + 32, 0xffff); put32(p + 36, (uint16_t)~p12);               /* P1_P2 */
		put32(p + 40, 0xffff); put32(p + 44, (uint16_t)~p34);               /* P3_P4 (with three's and four's starts and coins) */
		atto += FRAME_ATTO;
		if (atto >= MAME_ATTO_SEC) { atto -= MAME_ATTO_SEC; secs++; }
	}
	size_t zn = 0;
	uint8_t *z = zlib_pack(raw, frames * REC, &zn);
	free(raw);
	uint8_t head[64] = { 0 };
	memcpy(head, "MAMEINP", 8);
	const uint64_t now = (uint64_t)time(NULL);
	for (int i = 0; i < 8; i++) head[8 + i] = (uint8_t)(now >> (8 * i));
	head[0x10] = 3;
	head[0x11] = 0;
	snprintf((char *)head + 0x14, 12, "%s", r->set);
	snprintf((char *)head + 0x20, 32, "Hook recomp " HOOK_VERSION);
	FILE *f = fopen(path, "wb");
	bool ok = f && fwrite(head, 1, 64, f) == 64 && fwrite(z, 1, zn, f) == zn;
	if (f && fclose(f)) ok = false;
	free(z);
	return ok;
}

static const char *lua_body =
	"local ports = manager.machine.ioport.ports\n"
	"if manager.machine.system.name ~= set then\n"
	"\temu.print_error(\"This replay is of '\" .. set .. \"': run it with  mame \" .. set .. \" -autoboot_script ...\")\n"
	"\treturn\n"
	"end\n"
	"-- the DIP switches, before the first frame\n"
	"local function dips(tag, value)\n"
	"\tfor _, field in pairs(ports[tag].fields) do\n"
	"\t\tif field.type_class == \"dipswitch\" then field.user_value = value & field.mask end\n"
	"\tend\n"
	"end\n"
	"dips(\":DSW\", dsw)\n"
	"dips(\":COINS_DSW3\", 0xff00)\n"
	"local function apply(tag, raw, mask)\n"
	"\tfor _, field in pairs(ports[tag].fields) do\n"
	"\t\tlocal m = field.mask\n"
	"\t\tif (m & mask) ~= 0 and field.type_class ~= \"dipswitch\" and field.type_class ~= \"config\" and (m & (m - 1)) == 0 then\n"
	"\t\t\tfield:set_value(((raw & m) == 0) and 1 or 0)\n"
	"\t\tend\n"
	"\tend\n"
	"end\n"
	"local cpu = manager.machine.devices[\":maincpu\"].spaces[\"program\"]\n"
	"local screen = manager.machine.screens[\":screen\"]\n"
	"local pos, restored, ended = 1, hi == nil, false\n"
	"emu.register_frame_done(function()\n"
	"\tif ended then return end\n"
	"\tlocal n = screen:frame_number()\n"
	"\t-- the high score tables it was played with, once the game has put in its own (as the port does)\n"
	"\tif not restored then\n"
	"\t\tlocal same = true\n"
	"\t\tfor i = 0, 0xef do\n"
	"\t\t\tif cpu:read_u8(hi_ram + i) ~= cpu:read_u8(0x27b90 + i) then same = false break end\n"
	"\t\tend\n"
	"\t\tif same then\n"
	"\t\t\tfor i = 0, 0xef do cpu:write_u8(hi_ram + i, tonumber(hi:sub(2 * i + 1, 2 * i + 2), 16)) end\n"
	"\t\t\trestored = true\n"
	"\t\tend\n"
	"\tend\n"
	"\t-- the inputs for the next frame\n"
	"\twhile pos <= #ev and ev[pos][1] <= n do\n"
	"\t\tapply(\":P1_P2\", ev[pos][2], 0xffff)\n"
	"\t\tapply(\":COINS_DSW3\", ev[pos][3], 0x003f)\n"
	"\t\tapply(\":P3_P4\", ev[pos][4], 0xffff)\n"
	"\t\tpos = pos + 1\n"
	"\tend\n"
	"\tif n + 1 >= frames then\n"
	"\t\tended = true\n"
	"\t\tmanager.machine:popmessage(\"The replay has ended\")\n"
	"\t\temu.pause()\n"
	"\tend\n"
	"end)\n";

static bool write_lua(const char *path, const char *name, const ReplayFile *r)
{
	FILE *f = fopen(path, "w");
	if (!f) return false;
	fprintf(f, "-- %s: a game of Hook (%s), recorded by Hook recomp and exported for MAME by version %s.\n", name, r->set, HOOK_VERSION);
	fprintf(f, "--   mame %s -autoboot_script %s.lua\n", r->set, name);
	fprintf(f, "-- It plays the game's inputs frame by frame from power-on, with the DIP switches and high score\n"
		"-- tables it was played with, and pauses at the end.\n");
	fprintf(f, "local set, dsw, frames = \"%s\", 0x%04x, %u\n", r->set, board_dsw(r), r->frames);
	fprintf(f, "local hi_ram = 0x%05x\n", 0xe0000 + (!strcmp(r->set, "hookj") ? 0xa6b7 : 0xa6ad));
	if (r->has_hi) {
		fprintf(f, "local hi = \"");
		for (int i = 0; i < 240; i++) fprintf(f, "%02x", r->hi[i]);
		fprintf(f, "\"\n");
	} else fprintf(f, "local hi = nil\n");
	fprintf(f, "-- { the port's frame, P1_P2, COINS_DSW3, P3_P4 } (raw, pressed is 0): MAME's next frame has them\n");
	fprintf(f, "local ev = {\n");
	for (int i = 0; i < r->count; i++)
		fprintf(f, "{%u,0x%04x,0x%04x,0x%04x},\n", r->ev[i].frame, r->ev[i].p1_p2, r->ev[i].coins, r->ev[i].p3_p4);
	fprintf(f, "}\n%s", lua_body);
	return fclose(f) == 0;
}

static void write_readme(const char *dir)
{
	char path[1200];
	snprintf(path, sizeof(path), "%s/README.txt", dir);
	FILE *f = fopen(path, "w");
	if (!f) return;
	fprintf(f,
		"Hook replays for MAME (exported by Hook recomp %s)\n"
		"\n"
		"Each arcade game you saved as a replay is here twice. Both play the same game in MAME, from power-on,\n"
		"with the DIP switches it was played with. Use the ROM set the game was played on (hook, hooku or hookj):\n"
		"the name is in the first line of each .lua file.\n"
		"\n"
		"  NAME.lua   works in any recent MAME:\n"
		"             mame hook -autoboot_script \"C:\\path\\to\\NAME.lua\"\n"
		"             It also puts back the high score tables the game started with, and pauses at the end.\n"
		"\n"
		"  NAME.inp   MAME's own input recording. Copy it into MAME's inp folder, then:\n"
		"             mame hook -playback NAME.inp\n"
		"             Made in the format of MAME 0.289; a later MAME may change it. It cannot carry the high\n"
		"             score tables: if you had saved high scores, the tables (and a game that makes it onto\n"
		"             them) can look different from the port's.\n"
		"\n"
		"If you have MAME's hiscore plugin turned on, add  -noplugin hiscore  so that MAME's own saved high\n"
		"scores stay out of the game.\n"
		"Plus games are not exported: MAME runs the game as it was. Colours players chose for themselves\n"
		"are the port's own; MAME shows the game's colours.\n", HOOK_VERSION);
	fclose(f);
}

/* one replay (its file name in replays/) */
bool mame_export(App *a, const char *name, char *why, size_t n)
{
	char path[1200], dir[1100], base[64];
	snprintf(path, sizeof(path), "%sreplays/%s", a->base_dir, name);
	ReplayFile r;
	if (!replay_read(path, &r)) { snprintf(why, n, "CANNOT READ %s", name); return false; }
	if (r.plus.on) { free(r.ev); snprintf(why, n, "A PLUS GAME: MAME RUNS THE GAME AS IT WAS"); return false; }
	if (r.plus.wide) { free(r.ev); snprintf(why, n, "A WIDESCREEN GAME: MAME BRINGS THE ENEMIES IN AS THE ARCADE DID"); return false; }
	if (r.plus.no_slowdown) { free(r.ev); snprintf(why, n, "A NO-SLOWDOWN GAME: MAME SLOWS DOWN AS THE ARCADE DID"); return false; }
	snprintf(dir, sizeof(dir), "%sreplays/mame", a->base_dir);
	make_dir(dir);
	snprintf(base, sizeof(base), "%s", name);
	char *dot = strrchr(base, '.');
	if (dot) *dot = 0;
	char inp[1200], lua[1200];
	snprintf(inp, sizeof(inp), "%s/%s.inp", dir, base);
	snprintf(lua, sizeof(lua), "%s/%s.lua", dir, base);
	const bool ok = write_inp(inp, &r) && write_lua(lua, base, &r);
	free(r.ev);
	if (!ok) { snprintf(why, n, "CANNOT WRITE %s", dir); return false; }
	write_readme(dir);
	return true;
}

/* every replay that MAME can play: how many were written, and how many were left out (Plus games) */
int mame_export_all(App *a, int *left_out)
{
	static char names[512][64];
	const int count = replay_list(a, names, 512);
	int done = 0;
	*left_out = 0;
	for (int i = 0; i < count; i++) {
		char why[96];
		if (mame_export(a, names[i], why, sizeof(why))) done++;
		else (*left_out)++;
	}
	return done;
}
