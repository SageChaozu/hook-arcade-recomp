/* states.c - save states (10 slots, files beside the program) and rewind */
#include "app.h"
#include "ra.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* "HOOKST02", the version's set name (12 bytes: "hook", "hooku", "hookj"), u32 size, the state; then, if achievements
 * were being earned, "RACH", u32 size and their progress (rcheevos'), which earlier versions do not read.
 * ("HOOKST01": the same without the name, from before the other versions could be played: World's) */
#define STATE_MAGIC "HOOKST02"
static char load_error[64];
const char *state_load_error(void) { return load_error; }

static void slot_path(App *a, int slot, char *out, size_t n)
{
	snprintf(out, n, "%sstates/hook_%d.sta", a->base_dir, slot);
}

static void ensure_dir(App *a)
{
	char dir[1100];
	snprintf(dir, sizeof(dir), "%sstates", a->base_dir);
#ifdef _WIN32
	extern int _mkdir(const char *);
	_mkdir(dir);
#endif
}

bool state_save_slot(App *a, int slot)
{
	size_t n = m92_state_size();
	uint8_t *buf = (uint8_t *)malloc(n);
	m92_state_save(a->m, buf);
	ensure_dir(a);
	char path[1100];
	slot_path(a, slot, path, sizeof(path));
	FILE *f = fopen(path, "wb");
	bool ok = false;
	if (f) {
		uint32_t len = (uint32_t)n;
		char set[12] = { 0 };
		snprintf(set, sizeof(set), "%s", a->roms.info.set);
		ok = fwrite(STATE_MAGIC, 1, 8, f) == 8 && fwrite(set, 1, 12, f) == 12 && fwrite(&len, 4, 1, f) == 1 && fwrite(buf, 1, n, f) == n;
		const size_t rn = ra_progress_size();
		if (ok && rn) {
			uint8_t *rb = (uint8_t *)malloc(rn);
			const uint32_t rl = (uint32_t)rn;
			if (rb && ra_progress_save(rb, rn)) ok = fwrite("RACH", 1, 4, f) == 4 && fwrite(&rl, 4, 1, f) == 1 && fwrite(rb, 1, rn, f) == rn;
			free(rb);
		}
		fclose(f);
	}
	free(buf);
	return ok;
}

bool state_load_slot(App *a, int slot)
{
	char path[1100];
	slot_path(a, slot, path, sizeof(path));
	snprintf(load_error, sizeof(load_error), "NO STATE %d", slot);
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	char magic[8], set[13] = "hook";
	uint32_t len = 0;
	bool ok = false;
	const bool v1 = fread(magic, 1, 8, f) == 8 && !memcmp(magic, "HOOKST01", 8);
	const bool v2 = !v1 && !memcmp(magic, STATE_MAGIC, 8) && fread(set, 1, 12, f) == 12;
	set[12] = 0;
	if ((v1 || v2) && strcmp(set, a->roms.info.set)) {
		/* a state of another version of the game: its memory would not suit this program */
		snprintf(load_error, sizeof(load_error), "STATE %d IS OF THE %s VERSION", slot,
			!strcmp(set, "hooku") ? "US" : !strcmp(set, "hookj") ? "JAPANESE" : "WORLD");
	} else if ((v1 || v2) && fread(&len, 4, 1, f) == 1 && len == m92_state_size()) {
		uint8_t *buf = (uint8_t *)malloc(len);
		if (fread(buf, 1, len, f) == len) {
			m92_state_load(a->m, buf);
			ok = true;
			/* the achievements' progress, if it was saved with it */
			char tag[4];
			uint32_t rl = 0;
			uint8_t *rb = NULL;
			if (fread(tag, 1, 4, f) == 4 && !memcmp(tag, "RACH", 4) && fread(&rl, 4, 1, f) == 1 && rl < (1u << 24)) {
				rb = (uint8_t *)malloc(rl);
				if (rb && fread(rb, 1, rl, f) != rl) { free(rb); rb = NULL; }
			}
			ra_progress_load(rb, rl);
			free(rb);
		}
		free(buf);
	}
	fclose(f);
	if (ok) rewind_clear(a);
	return ok;
}

/* ---- rewind: a ring of states, one every REWIND_EVERY frames ------------------- */
#define REWIND_EVERY 3
static uint8_t **ring;
static int ring_cap, ring_head, ring_count, frame_phase;
static size_t ring_size;

void rewind_init(App *a)
{
	ring_size = m92_state_size();
	ring_cap = a->cfg.rewind_seconds * 60 / REWIND_EVERY;
	if (ring_cap <= 0) return;
	ring = (uint8_t **)calloc((size_t)ring_cap, sizeof(uint8_t *));
	ring_head = ring_count = frame_phase = 0;
}

void rewind_clear(App *a)
{
	(void)a;
	ring_count = 0;
	frame_phase = 0;
}

void rewind_push(App *a)
{
	if (!ring || ++frame_phase < REWIND_EVERY) return;
	frame_phase = 0;
	if (!ring[ring_head]) ring[ring_head] = (uint8_t *)malloc(ring_size);
	m92_state_save(a->m, ring[ring_head]);
	ra_snapshot(ring[ring_head]);
	ring_head = (ring_head + 1) % ring_cap;
	if (ring_count < ring_cap) ring_count++;
}

int rewind_count(void) { return ring ? ring_count : -1; }   /* (-1: rewinding is off, Settings) */

bool rewind_pop(App *a)
{
	if (!ring || ring_count == 0) return false;
	ring_head = (ring_head + ring_cap - 1) % ring_cap;
	ring_count--;
	m92_state_load(a->m, ring[ring_head]);
	ra_restore(ring[ring_head]);
	return true;
}
