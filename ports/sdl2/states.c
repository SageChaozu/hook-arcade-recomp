/* states.c - save states (10 slots, files beside the program) and rewind */
#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STATE_MAGIC "HOOKST01"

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
		ok = fwrite(STATE_MAGIC, 1, 8, f) == 8 && fwrite(&len, 4, 1, f) == 1 && fwrite(buf, 1, n, f) == n;
		fclose(f);
	}
	free(buf);
	return ok;
}

bool state_load_slot(App *a, int slot)
{
	char path[1100];
	slot_path(a, slot, path, sizeof(path));
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	char magic[8];
	uint32_t len = 0;
	bool ok = false;
	if (fread(magic, 1, 8, f) == 8 && !memcmp(magic, STATE_MAGIC, 8) && fread(&len, 4, 1, f) == 1 && len == m92_state_size()) {
		uint8_t *buf = (uint8_t *)malloc(len);
		if (fread(buf, 1, len, f) == len) {
			m92_state_load(a->m, buf);
			ok = true;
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
	ring_head = (ring_head + 1) % ring_cap;
	if (ring_count < ring_cap) ring_count++;
}

bool rewind_pop(App *a)
{
	if (!ring || ring_count == 0) return false;
	ring_head = (ring_head + ring_cap - 1) % ring_cap;
	ring_count--;
	m92_state_load(a->m, ring[ring_head]);
	return true;
}
