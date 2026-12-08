/*
 * m92_programs.c - which translated program the CPUs use.
 *
 * Each version of the game (World, US, Japan) is translated on its own by
 * tools/recompile.py. A translation is registered only for the program it
 * was made from (its CRC32 is kept with it); for anything else every
 * instruction runs in the interpreter, which is always right, only slower.
 * CMake says which translations were built (HOOK_HAVE_<NAME>).
 */
#include "v33.h"
#include "v35.h"
#include "rom/romset.h"

typedef struct { const uint32_t *crc; void (*reg)(NecCpu *); const char *name; } Translation;

#define T(n) { &hook_##n##_rom_crc, hook_##n##_register_units, #n }
extern const uint32_t hook_main_rom_crc, hook_sound_rom_crc;
#ifdef HOOK_HAVE_MAINU
extern const uint32_t hook_mainu_rom_crc;
void hook_mainu_register_units(NecCpu *cpu);
#endif
#ifdef HOOK_HAVE_MAINJ
extern const uint32_t hook_mainj_rom_crc;
void hook_mainj_register_units(NecCpu *cpu);
#endif
#ifdef HOOK_HAVE_SOUNDJ
extern const uint32_t hook_soundj_rom_crc;
void hook_soundj_register_units(NecCpu *cpu);
#endif

static const Translation mains[] = {
	T(main),
#ifdef HOOK_HAVE_MAINU
	T(mainu),
#endif
#ifdef HOOK_HAVE_MAINJ
	T(mainj),
#endif
};
static const Translation sounds[] = {
	T(sound),
#ifdef HOOK_HAVE_SOUNDJ
	T(soundj),
#endif
};

void v33_clear_units(NecCpu *cpu);
void v35_clear_units(NecCpu *cpu);

static const char *pick(const Translation *t, unsigned n, NecCpu *cpu, const uint8_t *rom, size_t size)
{
	const uint32_t crc = rom_crc32(rom, size);
	for (unsigned i = 0; i < n; i++)
		if (*t[i].crc == crc) { t[i].reg(cpu); return t[i].name; }
	return NULL;
}

/* (any units registered before, for another program, are forgotten first) */
const char *hook_register_main_program(NecCpu *cpu, const uint8_t *rom)
{
	v33_clear_units(cpu);
	return pick(mains, sizeof(mains) / sizeof(mains[0]), cpu, rom, 0xc0000);
}

const char *hook_register_sound_program(NecCpu *cpu, const uint8_t *rom)
{
	v35_clear_units(cpu);
	return pick(sounds, sizeof(sounds) / sizeof(sounds[0]), cpu, rom, 0x20000);
}
