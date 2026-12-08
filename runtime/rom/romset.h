/* romset.h - the player's Hook ROM set */
#ifndef HOOK_ROMSET_H
#define HOOK_ROMSET_H
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

/* what a ROM set is, in technical and human terms */
typedef struct RomInfo {
	char set[12];         /* MAME's short name: "hook", "hooku" or "hookj" */
	char title[48];       /* "Hook (World)", "Hook (US)", "Hook (Japan)" */
	uint32_t id;          /* a checksum of everything the board uses */
	char id_text[12];     /* "3E46-39FF" */
	char words[48];       /* the same as words to say aloud: "PARROT LAGOON SWORD" */
} RomInfo;

typedef struct RomSet {
	uint8_t *maincpu;    /* 1 MB (program in 0x00000-0xbffff) */
	uint8_t *soundcpu;   /* 128 KB */
	uint8_t *gfx1;       /* 1 MB tiles */
	uint8_t *gfx2;       /* 4 MB sprites */
	uint8_t *samples;    /* 512 KB GA20 samples */
	RomInfo info;
} RomSet;

int romset_load(RomSet *rs, const char *zip_path, char *err, size_t errlen);
void romset_free(RomSet *rs);
uint32_t rom_crc32(const uint8_t *p, size_t n);
/* words for a ROM id: three of 64, easy to read out to a friend */
void rom_id_words(uint32_t id, char *out, size_t n);

#ifdef __cplusplus
}
#endif
#endif
