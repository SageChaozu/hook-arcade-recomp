/*
 * coverage.c - where the fallback interpreter had to run code the
 * recompiler did not translate: every address control reached it at is
 * written to coverage_main.txt / coverage_sound.txt beside the program
 * (coverage_mainu.txt for the US version, coverage_mainj.txt and
 * coverage_soundj.txt for the Japanese one).
 *   python tools/recompile.py --import-coverage coverage_main.txt coverage_sound.txt
 * makes them seeds, so the next translation covers them.
 */
#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COV_BITS (1u << 20)
static uint8_t *seen[2];
static unsigned count[2];
static App *cov_app;

static void miss(int which, NecCpu *cpu, uint32_t lin)
{
	lin &= 0xfffff;
	(void)cpu;
	/* the dispatcher reports entries into interpreted code, not each
	 * instruction it then steps through */
	if (!(seen[which][lin >> 3] & (1u << (lin & 7)))) {
		seen[which][lin >> 3] |= (uint8_t)(1u << (lin & 7));
		count[which]++;
	}
}

static void miss_main(NecCpu *cpu, uint32_t lin) { miss(0, cpu, lin); }
static void miss_sound(NecCpu *cpu, uint32_t lin) { miss(1, cpu, lin); }

void coverage_install(App *a)
{
	cov_app = a;
	for (int i = 0; i < 2; i++) {
		seen[i] = (uint8_t *)calloc(COV_BITS / 8, 1);
	}
	a->m->main.on_interp_miss = miss_main;
	a->snd->cpu.on_interp_miss = miss_sound;
}

void coverage_write(App *a)
{
	const char *set = a->roms.info.set;
	const char *names[2] = { !strcmp(set, "hooku") ? "coverage_mainu.txt" : !strcmp(set, "hookj") ? "coverage_mainj.txt" : "coverage_main.txt",
		!strcmp(set, "hookj") ? "coverage_soundj.txt" : "coverage_sound.txt" };
	for (int i = 0; i < 2; i++) {
		if (!seen[i] || !count[i]) continue;
		char path[1100];
		snprintf(path, sizeof(path), "%s%s", a->base_dir, names[i]);
		/* merge with what is there */
		FILE *f = fopen(path, "r");
		if (f) {
			char line[64];
			while (fgets(line, sizeof(line), f)) {
				unsigned long v = strtoul(line, NULL, 16);
				if (v < COV_BITS) seen[i][v >> 3] |= (uint8_t)(1u << (v & 7));
			}
			fclose(f);
		}
		f = fopen(path, "w");
		if (!f) continue;
		for (uint32_t v = 0; v < COV_BITS; v++)
			if (seen[i][v >> 3] & (1u << (v & 7))) fprintf(f, "%05x\n", v);
		fclose(f);
	}
}
