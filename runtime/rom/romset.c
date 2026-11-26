/*
 * romset.c - read the player's MAME `hook` ROM set (a .zip, or a folder of
 * the unzipped files) and lay it out into the board's regions.
 *
 * Files are found by CRC32, so any MAME naming works. Includes a small
 * DEFLATE decoder (RFC 1951) for the zip members.
 */
#include "romset.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>

typedef struct { uint32_t crc; uint32_t size; const char *region; uint32_t offset; int interleave; const char *name; } RomFile;

/* ROM_START( hook ), MAME src/mame/irem/m92.cpp (file names as MAME 0.289 has them) */
static const RomFile hook_files[] = {
	{ 0x40189ff6, 0x40000, "maincpu", 0x000001, 1, "hook_-h0-d.ic25" },
	{ 0x14567690, 0x40000, "maincpu", 0x000000, 1, "hook_-l0-d.ic38" },
	{ 0x264ba1f0, 0x20000, "maincpu", 0x080001, 1, "hook_-h1-.ic24" },
	{ 0xf9913731, 0x20000, "maincpu", 0x080000, 1, "hook_-l1-.ic37" },
	{ 0x86a4e56e, 0x10000, "soundcpu", 0x00001, 1, "hook_-sh0-.ic27" },
	{ 0x10fd9676, 0x10000, "soundcpu", 0x00000, 1, "hook_-sl0-.ic28" },
	{ 0xdec63dcf, 0x40000, "gfx1", 0x000000, 0, "hook_-c0-.ic4" },
	{ 0xe4eb0b92, 0x40000, "gfx1", 0x040000, 0, "hook_-c1-.ic3" },
	{ 0xa52b320b, 0x40000, "gfx1", 0x080000, 0, "hook_-c2-.ic2" },
	{ 0x7ef67731, 0x40000, "gfx1", 0x0c0000, 0, "hook_-c3-.ic1" },
	{ 0xccceac30, 0x100000, "gfx2", 0x000000, 0, "hook_-000-.ic33" },
	{ 0x8ac8da67, 0x100000, "gfx2", 0x100000, 0, "hook_-010-.ic34" },
	{ 0x8847af9a, 0x100000, "gfx2", 0x200000, 0, "hook_-020-.ic35" },
	{ 0x239e877e, 0x100000, "gfx2", 0x300000, 0, "hook_-030-.ic36" },
	{ 0x88cd0212, 0x80000, "irem", 0x000000, 0, "hook_-da-.ic11" },
};

/* other versions, recognised to say what a file is (this build plays the World set) */
typedef struct { const char *set, *title; uint32_t crc[2]; } OtherSet;
static const OtherSet other_sets[] = {
	{ "hooku", "Hook (US)", { 0x84cc239e, 0x45e194fe } },
	{ "hookj", "Hook (Japan)", { 0x5964c886, 0x7f7433f2 } },
	{ "ppan", "Peter Pan (bootleg of Hook)", { 0xb135dd6e, 0x7785289c } },
};

static const char *id_words[64] = {
	"ANCHOR", "ARROW", "BANJO", "BARREL", "BEACON", "CANNON", "CAPTAIN", "CASTLE",
	"CLOCK", "COMET", "CORAL", "CROW", "DAGGER", "DRAGON", "DRUM", "EAGLE",
	"FALCON", "FEATHER", "FERRY", "FLAG", "FOREST", "GHOST", "GIANT", "GOLD",
	"HARBOR", "HAWK", "HOOK", "ISLAND", "JUNGLE", "KITE", "LAGOON", "LANTERN",
	"MAPLE", "MERMAID", "MOON", "ORANGE", "PARROT", "PEARL", "PIRATE", "PLANK",
	"QUEEN", "RAVEN", "REEF", "RIVER", "ROCKET", "RUBY", "SAIL", "SHADOW",
	"SHARK", "SILVER", "SKULL", "STAR", "STORM", "SWORD", "THUNDER", "TIGER",
	"TORCH", "TOWER", "TREASURE", "TUNNEL", "VELVET", "WHALE", "WIND", "ZEBRA",
};

void rom_id_words(uint32_t id, char *out, size_t n)
{
	snprintf(out, n, "%s %s %s", id_words[(id >> 18) & 63], id_words[(id >> 12) & 63], id_words[(id >> 6) & 63]);
}
#define NFILES (sizeof(hook_files) / sizeof(hook_files[0]))

/* ---- CRC32 ------------------------------------------------------------------------ */
static uint32_t crc_table[256];
static void crc_init(void)
{
	if (crc_table[1]) return;
	for (uint32_t i = 0; i < 256; i++) {
		uint32_t c = i;
		for (int k = 0; k < 8; k++) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
		crc_table[i] = c;
	}
}
uint32_t rom_crc32(const uint8_t *p, size_t n)
{
	crc_init();
	uint32_t c = 0xffffffffu;
	for (size_t i = 0; i < n; i++) c = crc_table[(c ^ p[i]) & 0xff] ^ (c >> 8);
	return c ^ 0xffffffffu;
}

/* ---- inflate ------------------------------------------------------------------------ */
typedef struct { const uint8_t *src; size_t slen, spos; uint32_t bitbuf; int bitcnt; uint8_t *dst; size_t dlen, dpos; int err; } Inf;
typedef struct { uint16_t count[16]; uint16_t symbol[320]; } Huff;

static int getbit(Inf *s)
{
	if (s->bitcnt == 0) {
		if (s->spos >= s->slen) { s->err = 1; return 0; }
		s->bitbuf = s->src[s->spos++];
		s->bitcnt = 8;
	}
	int b = s->bitbuf & 1;
	s->bitbuf >>= 1;
	s->bitcnt--;
	return b;
}
static uint32_t getbits(Inf *s, int n)
{
	uint32_t v = 0;
	for (int i = 0; i < n; i++) v |= (uint32_t)getbit(s) << i;
	return v;
}
static void build(Huff *h, const uint8_t *len, int n)
{
	uint16_t offs[16];
	memset(h->count, 0, sizeof(h->count));
	for (int i = 0; i < n; i++) h->count[len[i]]++;
	h->count[0] = 0;
	offs[1] = 0;
	for (int i = 1; i < 15; i++) offs[i + 1] = (uint16_t)(offs[i] + h->count[i]);
	for (int i = 0; i < n; i++) if (len[i]) h->symbol[offs[len[i]]++] = (uint16_t)i;
}
static int decode(Inf *s, const Huff *h)
{
	int code = 0, first = 0, index = 0;
	for (int len = 1; len < 16; len++) {
		code |= getbit(s);
		int count = h->count[len];
		if (code - count < first) return h->symbol[index + (code - first)];
		index += count;
		first += count;
		first <<= 1;
		code <<= 1;
		if (s->err) return -1;
	}
	s->err = 1;
	return -1;
}
static const uint16_t lbase[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
static const uint8_t lext[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const uint16_t dbase[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const uint8_t dext[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };

static void codes(Inf *s, const Huff *lh, const Huff *dh)
{
	for (;;) {
		int sym = decode(s, lh);
		if (s->err || sym < 0) { s->err = 1; return; }
		if (sym < 256) {
			if (s->dpos >= s->dlen) { s->err = 1; return; }
			s->dst[s->dpos++] = (uint8_t)sym;
		} else if (sym == 256) {
			return;
		} else {
			sym -= 257;
			if (sym >= 29) { s->err = 1; return; }
			int len = lbase[sym] + (int)getbits(s, lext[sym]);
			int ds = decode(s, dh);
			if (ds < 0 || ds >= 30) { s->err = 1; return; }
			size_t dist = dbase[ds] + getbits(s, dext[ds]);
			if (dist > s->dpos || s->dpos + (size_t)len > s->dlen) { s->err = 1; return; }
			for (int i = 0; i < len; i++, s->dpos++) s->dst[s->dpos] = s->dst[s->dpos - dist];
		}
	}
}

static int inflate_raw(const uint8_t *src, size_t slen, uint8_t *dst, size_t dlen)
{
	Inf s = { src, slen, 0, 0, 0, dst, dlen, 0, 0 };
	int last;
	do {
		last = getbit(&s);
		int type = (int)getbits(&s, 2);
		if (type == 0) {
			s.bitcnt = 0;
			if (s.spos + 4 > slen) return -1;
			unsigned len = src[s.spos] | (src[s.spos + 1] << 8);
			s.spos += 4;
			if (s.spos + len > slen || s.dpos + len > dlen) return -1;
			memcpy(dst + s.dpos, src + s.spos, len);
			s.spos += len; s.dpos += len;
		} else if (type == 1) {
			static Huff lh, dh;
			static int done;
			if (!done) {
				uint8_t l[288];
				int i;
				for (i = 0; i < 144; i++) l[i] = 8;
				for (; i < 256; i++) l[i] = 9;
				for (; i < 280; i++) l[i] = 7;
				for (; i < 288; i++) l[i] = 8;
				build(&lh, l, 288);
				for (i = 0; i < 30; i++) l[i] = 5;
				build(&dh, l, 30);
				done = 1;
			}
			codes(&s, &lh, &dh);
		} else if (type == 2) {
			static const uint8_t order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
			uint8_t lengths[320];
			int nlen = (int)getbits(&s, 5) + 257, ndist = (int)getbits(&s, 5) + 1, ncode = (int)getbits(&s, 4) + 4;
			memset(lengths, 0, sizeof(lengths));
			for (int i = 0; i < ncode; i++) lengths[order[i]] = (uint8_t)getbits(&s, 3);
			Huff ch, lh, dh;
			build(&ch, lengths, 19);
			int idx = 0;
			while (idx < nlen + ndist) {
				int sym = decode(&s, &ch);
				if (sym < 0) return -1;
				if (sym < 16) lengths[idx++] = (uint8_t)sym;
				else {
					int rep, val = 0;
					if (sym == 16) { if (!idx) return -1; val = lengths[idx - 1]; rep = 3 + (int)getbits(&s, 2); }
					else if (sym == 17) rep = 3 + (int)getbits(&s, 3);
					else rep = 11 + (int)getbits(&s, 7);
					if (idx + rep > nlen + ndist) return -1;
					while (rep--) lengths[idx++] = (uint8_t)val;
				}
			}
			build(&lh, lengths, nlen);
			build(&dh, lengths + nlen, ndist);
			codes(&s, &lh, &dh);
		} else {
			return -1;
		}
		if (s.err) return -1;
	} while (!last);
	return (int)s.dpos;
}

/* ---- zip --------------------------------------------------------------------------------- */
static uint32_t rd32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static uint8_t *read_file(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *buf = (uint8_t *)malloc(n > 0 ? (size_t)n : 1);
	if (n > 0 && fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); fclose(f); return NULL; }
	fclose(f);
	*len = (size_t)n;
	return buf;
}

static uint8_t *region_ptr(RomSet *rs, const char *name)
{
	if (!strcmp(name, "maincpu")) return rs->maincpu;
	if (!strcmp(name, "soundcpu")) return rs->soundcpu;
	if (!strcmp(name, "gfx1")) return rs->gfx1;
	if (!strcmp(name, "gfx2")) return rs->gfx2;
	return rs->samples;
}

static void place(RomSet *rs, const RomFile *f, const uint8_t *data)
{
	uint8_t *r = region_ptr(rs, f->region);
	if (f->interleave) {
		for (uint32_t i = 0; i < f->size; i++) r[f->offset + 2 * i] = data[i];
	} else {
		memcpy(r + f->offset, data, f->size);
	}
}

static uint32_t seen_crcs[512];
static int nseen;

static int load_zip(RomSet *rs, const uint8_t *z, size_t zlen, uint32_t *found)
{
	nseen = 0;
	/* end of central directory */
	size_t eocd = (size_t)-1;
	for (size_t i = zlen >= 22 ? zlen - 22 : 0; i + 1 > 0 && i + 65557 >= zlen; i--) {
		if (rd32(z + i) == 0x06054b50) { eocd = i; break; }
		if (i == 0) break;
	}
	if (eocd == (size_t)-1) return -1;
	unsigned n = rd16(z + eocd + 10);
	size_t cd = rd32(z + eocd + 16);
	for (unsigned k = 0; k < n && cd + 46 <= zlen; k++) {
		if (rd32(z + cd) != 0x02014b50) return -1;
		unsigned method = rd16(z + cd + 10);
		uint32_t crc = rd32(z + cd + 16), csize = rd32(z + cd + 20), usize = rd32(z + cd + 24);
		unsigned nlen = rd16(z + cd + 28), xlen = rd16(z + cd + 30), clen = rd16(z + cd + 32);
		size_t loc = rd32(z + cd + 42);
		cd += 46 + nlen + xlen + clen;
		if (nseen < 512) seen_crcs[nseen++] = crc;
		for (unsigned i = 0; i < NFILES; i++) {
			if (hook_files[i].crc != crc || (found[i / 32] >> (i % 32)) & 1) continue;
			if (usize != hook_files[i].size || loc + 30 > zlen) continue;
			size_t data = loc + 30 + rd16(z + loc + 26) + rd16(z + loc + 28);
			if (data + csize > zlen) continue;
			uint8_t *buf = (uint8_t *)malloc(usize);
			int ok = 0;
			if (method == 0 && csize == usize) { memcpy(buf, z + data, usize); ok = 1; }
			else if (method == 8) ok = inflate_raw(z + data, csize, buf, usize) == (int)usize;
			if (ok && rom_crc32(buf, usize) == crc) {
				place(rs, &hook_files[i], buf);
				found[i / 32] |= 1u << (i % 32);
			}
			free(buf);
		}
	}
	return 0;
}

/* the loose files of an unzipped set: every file of the folder, matched by CRC32 */
static int load_dir(RomSet *rs, const char *dir, uint32_t *found)
{
	nseen = 0;
	int files = 0;
	char path[1200];
#ifdef _WIN32
	char pat[1100];
	snprintf(pat, sizeof(pat), "%s\\*", dir);
	WIN32_FIND_DATAA fd;
	HANDLE h = FindFirstFileA(pat, &fd);
	if (h == INVALID_HANDLE_VALUE) return -1;
	do {
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
		if (fd.nFileSizeHigh || fd.nFileSizeLow > 0x100000 || fd.nFileSizeLow < 0x10000) continue;
		snprintf(path, sizeof(path), "%s\\%s", dir, fd.cFileName);
#else
	DIR *d = opendir(dir);
	if (!d) return -1;
	struct dirent *de;
	while ((de = readdir(d))) {
		snprintf(path, sizeof(path), "%s/%s", dir, de->d_name);
#endif
		size_t len = 0;
		uint8_t *buf = read_file(path, &len);
		if (!buf) continue;
		uint32_t crc = rom_crc32(buf, len);
		if (nseen < 512) seen_crcs[nseen++] = crc;
		for (unsigned i = 0; i < NFILES; i++)
			if (hook_files[i].crc == crc && hook_files[i].size == len && !((found[0] >> i) & 1)) {
				place(rs, &hook_files[i], buf);
				found[0] |= 1u << i;
			}
		free(buf);
		files++;
#ifdef _WIN32
	} while (FindNextFileA(h, &fd));
	FindClose(h);
#else
	}
	closedir(d);
#endif
	return files;
}

static bool seen_crc(uint32_t crc)
{
	for (int i = 0; i < nseen; i++) if (seen_crcs[i] == crc) return true;
	return false;
}

int romset_load(RomSet *rs, const char *path, char *err, size_t errlen)
{
	memset(rs, 0, sizeof(*rs));
	rs->maincpu = (uint8_t *)malloc(0x100000); memset(rs->maincpu, 0xff, 0x100000);
	rs->soundcpu = (uint8_t *)malloc(0x20000); memset(rs->soundcpu, 0xff, 0x20000);
	rs->gfx1 = (uint8_t *)calloc(1, 0x100000);
	rs->gfx2 = (uint8_t *)calloc(1, 0x400000);
	rs->samples = (uint8_t *)calloc(1, 0x80000);
	uint32_t found[1] = { 0 };
	size_t len = 0;
	const char *base = path;
	for (const char *q = path; *q; q++) if (*q == '/' || *q == '\\') base = q + 1;
	uint8_t *z = read_file(path, &len);
	bool is_zip = z && len >= 4 && z[0] == 'P' && z[1] == 'K';
	if (is_zip) {
		if (load_zip(rs, z, len, found) != 0) {
			free(z);
			snprintf(err, errlen, "%s looks like a zip but can't be read (damaged?).", base);
			return -1;
		}
		free(z);
	} else {
		/* a file of an unzipped set (read its folder), or the folder itself */
		bool was_file = z != NULL;
		free(z);
		char dir[1024];
		snprintf(dir, sizeof(dir), "%s", path);
		if (was_file) {
			char *cut = NULL;
			for (char *q = dir; *q; q++) if (*q == '/' || *q == '\\') cut = q;
			if (cut) *cut = 0; else snprintf(dir, sizeof(dir), ".");
		}
		if (load_dir(rs, dir, found) < 0) { snprintf(err, errlen, "Cannot read %s.", base); return -1; }
		base = "That folder";
	}
	int missing = 0, have = 0;
	char list[256] = "";
	for (unsigned i = 0; i < NFILES; i++) {
		if ((found[0] >> i) & 1) { have++; continue; }
		if (missing < 4) {
			size_t l = strlen(list);
			snprintf(list + l, sizeof(list) - l, "%s%s", missing ? ", " : "", hook_files[i].name);
		}
		missing++;
	}
	if (missing) {
		/* say what the file is instead */
		for (unsigned k = 0; k < sizeof(other_sets) / sizeof(other_sets[0]); k++)
			if (seen_crc(other_sets[k].crc[0]) || seen_crc(other_sets[k].crc[1])) {
				snprintf(err, errlen, "%s holds %s (MAME's '%s'). This version plays Hook (World), MAME's 'hook': "
					"use hook.zip (a merged set that has the others inside works too).", base, other_sets[k].title, other_sets[k].set);
				return -1;
			}
		if (!have)
			snprintf(err, errlen, "%s has no Hook ROMs in it (another game?). This needs MAME's hook.zip, Hook (World).", base);
		else
			snprintf(err, errlen, "%s is missing %d of Hook's %u ROMs (%s%s). Get a complete MAME 'hook' set.",
				base, missing, (unsigned)NFILES, list, missing > 4 ? ", ..." : "");
		return -1;
	}
	/* what it is, in technical and human terms */
	RomInfo *in = &rs->info;
	snprintf(in->set, sizeof(in->set), "hook");
	snprintf(in->title, sizeof(in->title), "Hook (World)");
	uint32_t c = rom_crc32(rs->maincpu, 0xc0000);
	c ^= rom_crc32(rs->soundcpu, 0x20000) * 3u;
	c ^= rom_crc32(rs->gfx1, 0x100000) * 5u;
	c ^= rom_crc32(rs->gfx2, 0x400000) * 7u;
	c ^= rom_crc32(rs->samples, 0x80000) * 11u;
	in->id = c;
	snprintf(in->id_text, sizeof(in->id_text), "%04X-%04X", c >> 16, c & 0xffff);
	rom_id_words(c, in->words, sizeof(in->words));
	return 0;
}

void romset_free(RomSet *rs)
{
	free(rs->maincpu); free(rs->soundcpu); free(rs->gfx1); free(rs->gfx2); free(rs->samples);
	memset(rs, 0, sizeof(*rs));
}
