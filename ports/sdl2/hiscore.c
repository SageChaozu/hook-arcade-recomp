/*
 * hiscore.c - keep the high score tables between sessions (hook.hi).
 *
 * Hook keeps its "BEST 3 PLAYERS" tables (the top three of each of the five
 * characters) in work RAM at EA6AD: 15 entries of 16 bytes (the score as
 * decimal digits, lowest first, then a 3-letter name), copied at boot from
 * the default table in ROM at 27B90. As MAME's hiscore plugin does, the saved
 * tables are put back once the game has installed its defaults, and saved
 * when they change.
 */
#include "game.h"
#include "app.h"
#include <stdio.h>
#include <string.h>

#define HI_RAM game_hiscore_ram(a->roms.maincpu)   /* offset in work RAM (E0000-): 0xA6AD (Japan's 0xA6B7) */
#define HI_ROM 0x27b90
#define HI_LEN 0xf0

static uint8_t saved[HI_LEN];
static bool have_saved, restored;
static uint8_t last_written[HI_LEN];

/* the arcade game's tables, and (their scores are not to be compared) those of Plus games */
static void hi_path(App *a, char *out, size_t n) { snprintf(out, n, "%s%s", a->base_dir, a->sess.plus.on ? "hook_plus.hi" : "hook.hi"); }

void hiscore_init(App *a)
{
	char path[1100];
	hi_path(a, path, sizeof(path));
	FILE *f = fopen(path, "rb");
	have_saved = f && fread(saved, 1, HI_LEN, f) == HI_LEN;
	if (f) fclose(f);
	memcpy(last_written, saved, HI_LEN);
	restored = false;
}

void hiscore_reset(App *a) { (void)a; restored = false; }

/* the table to start a game (or a replay) with */
const uint8_t *hiscore_table(void) { return have_saved ? saved : NULL; }
void hiscore_set_table(const uint8_t *t)
{
	if (t) { memcpy(saved, t, HI_LEN); have_saved = true; }
	else have_saved = false;
	restored = false;
}

static void write_file(App *a, const uint8_t *t)
{
	char path[1100];
	hi_path(a, path, sizeof(path));
	FILE *f = fopen(path, "wb");
	if (!f) return;
	fwrite(t, 1, HI_LEN, f);
	fclose(f);
	memcpy(last_written, t, HI_LEN);
}

/* once a frame */
void hiscore_update(App *a, bool allow_save)
{
	uint8_t *ram = &a->m->ram[HI_RAM];
	const uint8_t *def = &a->roms.maincpu[HI_ROM];
	if (!restored) {
		if (!memcmp(ram, def, HI_LEN)) {
			if (have_saved) memcpy(ram, saved, HI_LEN);
			restored = true;
		}
		return;
	}
	if (allow_save && memcmp(ram, def, HI_LEN) && memcmp(ram, last_written, HI_LEN)) {
		memcpy(saved, ram, HI_LEN);
		have_saved = true;
		write_file(a, ram);
	}
}

/* for the scores page: the tables kept for the arcade game or for Plus, or the game's own first ones */
void hiscore_read(App *a, bool plus, uint8_t out[HI_LEN])
{
	char path[1100];
	snprintf(path, sizeof(path), "%s%s", a->base_dir, plus ? "hook_plus.hi" : "hook.hi");
	FILE *f = fopen(path, "rb");
	bool ok = f && fread(out, 1, HI_LEN, f) == HI_LEN;
	if (f) fclose(f);
	if (!ok) memcpy(out, &a->roms.maincpu[HI_ROM], HI_LEN);
}

/* an entry's score (its digits are kept lowest first) */
uint32_t hiscore_entry_score(const uint8_t *e)
{
	uint32_t v = 0;
	for (int d = 8; d >= 0; d--) v = v * 10 + (e[d] <= 9 ? e[d] : 0);
	return v;
}
