/* romset.h - the player's Hook ROM set */
#ifndef HOOK_ROMSET_H
#define HOOK_ROMSET_H
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct RomSet {
	uint8_t *maincpu;    /* 1 MB (program in 0x00000-0xbffff) */
	uint8_t *soundcpu;   /* 128 KB */
	uint8_t *gfx1;       /* 1 MB tiles */
	uint8_t *gfx2;       /* 4 MB sprites */
	uint8_t *samples;    /* 512 KB GA20 samples */
} RomSet;

int romset_load(RomSet *rs, const char *zip_path, char *err, size_t errlen);
void romset_free(RomSet *rs);
uint32_t rom_crc32(const uint8_t *p, size_t n);

#ifdef __cplusplus
}
#endif
#endif
