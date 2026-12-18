/*
 * replay.c - every game is recorded from the board's reset: the inputs as
 * they change, the DIP switches and the high score tables it started with.
 * The board is deterministic, so playing the inputs back from a reset gives
 * the same game frame for frame. Rewinding trims the recording to the frame
 * rewound to; loading a save state ends it.
 *
 * File (replays/hook_YYYYMMDD_HHMMSS.rep): "HOOKREP3", u32 frames, u16 dsw,
 * u8 four_players, u8 has_hiscores, 240 bytes of tables, the 16 bytes of the
 * game's rules (PlusRules), u32 count, then count x { u32 frame, u16 p1_p2,
 * u16 coins, u16 p3_p4 }. ("HOOKREP1": the same without the rules: the arcade game. "HOOKREP2": from before the
 * randomizer, whose rules byte meant the longer levels, now gone.)
 * After that, if the players took colours of their own: "COLR", u32 count, count x { u32 frame, u8 seat,
 * u8 character, u8 on, 16 x u16 } (colors.c). An older file ends before it and plays in the game's colours.
 * Then (from 0.6.3) "FIXD", u32: the frame from which the extra moves of Plus play as they do since 0.6.2 (0; or where
 * a replay from before was taken over with Play From Here). A Plus file without it from before 0.6.2 (by the date in
 * its name) plays the extra moves as they were then, freezes and all, so that it plays back as it was played.
 * Then "VERS" and the version's set name, 12 bytes ("hook", "hooku", "hookj"); a file without it is World's.
 */
#include "app.h"
#include "colors.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define make_dir(d) _mkdir(d)
#else
#include <sys/stat.h>
#include <dirent.h>
#define make_dir(d) mkdir(d, 0755)
#endif

const uint8_t *hiscore_table(void);
void hiscore_set_table(const uint8_t *t);

typedef struct { uint32_t frame; uint16_t p1_p2, coins, p3_p4; } RepEvent;

static RepEvent *ev;
static int nev, cap, pos;
static bool recording_valid;
static uint16_t rec_dsw;
static uint8_t rec_four;
static uint8_t rec_hi[240];
static uint8_t rec_has_hi;
static PlusRules rec_plus;
static bool playing, ended;
static uint32_t play_frames;
static unsigned generation;
static uint32_t fixed_from;      /* recording: the frame from which the extra moves were today's (see the top) */
static uint32_t play_fixed_from; /* playing back: the same, from the file (UINT32_MAX: all the old way) */
static bool taken;            /* this game was a replay until the player took it over: its high score tables were the replay's */   /* (one more each time a replay begins to play: replay_bar.c keeps its places by it) */

static void push(uint32_t frame, const M92Inputs *in)
{
	if (nev && ev[nev - 1].p1_p2 == in->p1_p2 && ev[nev - 1].coins == in->coins && ev[nev - 1].p3_p4 == in->p3_p4)
		return;
	if (nev == cap) {
		cap = cap ? cap * 2 : 4096;
		ev = (RepEvent *)realloc(ev, sizeof(RepEvent) * (size_t)cap);
	}
	ev[nev].frame = frame;
	ev[nev].p1_p2 = in->p1_p2;
	ev[nev].coins = in->coins;
	ev[nev].p3_p4 = in->p3_p4;
	nev++;
}

/* the board was reset: start a new recording */
void replay_begin(App *a)
{
	if (playing) return;
	taken = false;
	fixed_from = 0;
	plus_set_legacy(false);
	nev = 0;
	recording_valid = true;
	rec_dsw = a->sess.ra ? (uint16_t)RA_DSW : (uint16_t)a->cfg.dsw;
	rec_four = a->sess.ra ? 0 : (uint8_t)a->cfg.four_players;
	rec_plus = a->sess.plus;
	const uint8_t *t = hiscore_table();
	rec_has_hi = t != NULL;
	if (t) memcpy(rec_hi, t, sizeof(rec_hi));
}

void replay_invalidate(void) { if (!playing) recording_valid = false; }
bool replay_recording(void) { return recording_valid && !playing; }
bool replay_playing(void) { return playing; }

/* rewound to an earlier frame: what came after it is gone */
void replay_trim(uint32_t frame)
{
	if (playing) return;   /* (rewinding a replay: what comes after is still to be played) */
	while (nev && ev[nev - 1].frame > frame) nev--;
	if (fixed_from > frame) fixed_from = frame;   /* (taken over, then rewound to before it: today's way from here) */
}

/* before each frame: record the inputs, or set them from the replay */
void replay_frame(App *a)
{
	uint32_t frame = (uint32_t)a->m->frame_number;
	if (playing) {
		/* The inputs as they were at this frame, given again every frame: a recording holds only the frames
		 * they changed on, and between those what the board was given must be what it was given when the game
		 * was played, not what was left from the frame before (Plus hides the jump button for a frame while a
		 * roll waits: kept on, the game played back went another way). Found from the frame, so that a
		 * rewind while playing back finds its place too. */
		plus_set_legacy(frame < play_fixed_from);   /* (the extra moves of the time it was made) */
		while (pos > 0 && ev[pos - 1].frame > frame) pos--;
		while (pos < nev && ev[pos].frame <= frame) pos++;
		if (pos > 0) {
			a->m->in.p1_p2 = ev[pos - 1].p1_p2;
			a->m->in.coins = ev[pos - 1].coins;
			a->m->in.p3_p4 = ev[pos - 1].p3_p4;
		}
		/* (at its end it waits there, paused: it can be rewound or played again from the controls, or stopped from
		 * the menu) */
		if (frame >= play_frames) {
			if (!ended) app_message(a, "REPLAY ENDED");
			ended = true;
			a->paused = true;
		} else ended = false;
		return;
	}
	plus_set_legacy(false);   /* (a game being played: always today's way) */
	if (recording_valid) push(frame, &a->m->in);
}

bool replay_save(App *a, char *name_out, size_t n)
{
	if (!recording_valid || !nev) return false;
	char dir[1100], path[1200];
	snprintf(dir, sizeof(dir), "%sreplays", a->base_dir);
	make_dir(dir);
	time_t t = time(NULL);
	struct tm *lt = localtime(&t);
	char name[64];
	strftime(name, sizeof(name), "hook_%Y%m%d_%H%M%S.rep", lt);
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	FILE *f = fopen(path, "wb");
	if (!f) return false;
	uint32_t frames = (uint32_t)a->m->frame_number;
	uint32_t count = (uint32_t)nev;
	fwrite("HOOKREP3", 1, 8, f);
	fwrite(&frames, 4, 1, f);
	fwrite(&rec_dsw, 2, 1, f);
	fwrite(&rec_four, 1, 1, f);
	fwrite(&rec_has_hi, 1, 1, f);
	fwrite(rec_hi, 1, sizeof(rec_hi), f);
	fwrite(&rec_plus, 1, sizeof(rec_plus), f);
	fwrite(&count, 4, 1, f);
	for (int i = 0; i < nev; i++) {
		fwrite(&ev[i].frame, 4, 1, f);
		fwrite(&ev[i].p1_p2, 2, 1, f);
		fwrite(&ev[i].coins, 2, 1, f);
		fwrite(&ev[i].p3_p4, 2, 1, f);
	}
	colors_replay_write(f);
	fwrite("FIXD", 1, 4, f);
	fwrite(&fixed_from, 4, 1, f);
	char set[12] = { 0 };
	snprintf(set, sizeof(set), "%s", a->roms.info.set);
	fwrite("VERS", 1, 4, f);
	fwrite(set, 1, 12, f);
	fclose(f);
	snprintf(name_out, n, "%s", name);
	return true;
}

/* newest first */
int replay_list(App *a, char names[][64], int max)
{
	int n = 0;
#ifdef _WIN32
	char pat[1100];
	snprintf(pat, sizeof(pat), "%sreplays/hook_*.rep", a->base_dir);
	struct _finddata_t fd;
	intptr_t h = _findfirst(pat, &fd);
	if (h != -1) {
		do { if (n < max) snprintf(names[n++], 64, "%s", fd.name); } while (_findnext(h, &fd) == 0);
		_findclose(h);
	}
#else
	char dir[1100];
	snprintf(dir, sizeof(dir), "%sreplays", a->base_dir);
	DIR *d = opendir(dir);
	if (d) {
		struct dirent *e;
		while ((e = readdir(d)) && n < max)
			if (!strncmp(e->d_name, "hook_", 5) && strstr(e->d_name, ".rep")) snprintf(names[n++], 64, "%s", e->d_name);
		closedir(d);
	}
#endif
	/* the names sort by date */
	for (int i = 0; i < n; i++)
		for (int j = i + 1; j < n; j++)
			if (strcmp(names[i], names[j]) < 0) { char t[64]; memcpy(t, names[i], 64); memcpy(names[i], names[j], 64); memcpy(names[j], t, 64); }
	return n;
}

/* a replay file read without playing it (mame_export.c): false if it cannot be read */
bool replay_read(const char *path, ReplayFile *r)
{
	memset(r, 0, sizeof(*r));
	snprintf(r->set, sizeof(r->set), "hook");
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	char magic[8];
	uint32_t count = 0;
	bool ok = fread(magic, 1, 8, f) == 8 && (!memcmp(magic, "HOOKREP1", 8) || !memcmp(magic, "HOOKREP2", 8) || !memcmp(magic, "HOOKREP3", 8)) &&
		fread(&r->frames, 4, 1, f) == 1 && fread(&r->dsw, 2, 1, f) == 1 && fread(&r->four, 1, 1, f) == 1 &&
		fread(&r->has_hi, 1, 1, f) == 1 && fread(r->hi, 1, sizeof(r->hi), f) == sizeof(r->hi);
	if (ok && magic[7] >= '2') ok = fread(&r->plus, 1, sizeof(r->plus), f) == sizeof(r->plus);
	ok = ok && fread(&count, 4, 1, f) == 1 && count < 10000000;
	if (ok && count) {
		r->ev = (ReplayEvent *)malloc(sizeof(ReplayEvent) * count);
		ok = r->ev != NULL;
		for (uint32_t i = 0; i < count && ok; i++)
			ok = fread(&r->ev[i].frame, 4, 1, f) == 1 && fread(&r->ev[i].p1_p2, 2, 1, f) == 1 &&
				fread(&r->ev[i].coins, 2, 1, f) == 1 && fread(&r->ev[i].p3_p4, 2, 1, f) == 1;
		r->count = (int)count;
	}
	/* (players' own colours: the game's memory does not know them) */
	char tag[4];
	uint32_t ncol = 0;
	if (ok && fread(tag, 1, 4, f) == 4 && !memcmp(tag, "COLR", 4) && fread(&ncol, 4, 1, f) == 1) r->colors = ncol > 0;
	char tail[16];
	if (ok && fseek(f, -16, SEEK_END) == 0 && fread(tail, 1, 16, f) == 16 && !memcmp(tail, "VERS", 4)) {
		memcpy(r->set, tail + 4, 12);
		r->set[12] = 0;
	}
	fclose(f);
	if (!ok) { free(r->ev); r->ev = NULL; r->count = 0; }
	return ok;
}

void hiscore_reset(App *a);

static char play_error[64];
const char *replay_play_error(void) { return play_error; }

bool replay_play(App *a, const char *name)
{
	snprintf(play_error, sizeof(play_error), "CANNOT READ %s", name);
	char path[1200];
	snprintf(path, sizeof(path), "%sreplays/%s", a->base_dir, name);
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	char magic[8];
	uint32_t frames = 0, count = 0;
	bool ok = fread(magic, 1, 8, f) == 8 && (!memcmp(magic, "HOOKREP1", 8) || !memcmp(magic, "HOOKREP2", 8) || !memcmp(magic, "HOOKREP3", 8)) &&
		fread(&frames, 4, 1, f) == 1 && fread(&rec_dsw, 2, 1, f) == 1 && fread(&rec_four, 1, 1, f) == 1 &&
		fread(&rec_has_hi, 1, 1, f) == 1 && fread(rec_hi, 1, sizeof(rec_hi), f) == sizeof(rec_hi);
	memset(&rec_plus, 0, sizeof(rec_plus));
	if (ok && magic[7] >= '2') ok = fread(&rec_plus, 1, sizeof(rec_plus), f) == sizeof(rec_plus);
	/* (in a HOOKREP2 those bytes were the longer levels, which are gone: such a game played back as it was is no more) */
	if (ok && magic[7] == '2') { rec_plus.random = 0; memset(rec_plus.seed, 0, sizeof(rec_plus.seed)); }
	ok = ok && fread(&count, 4, 1, f) == 1 && count < 10000000;
	if (ok) {
		if ((int)count > cap) { cap = (int)count; ev = (RepEvent *)realloc(ev, sizeof(RepEvent) * (size_t)cap); }
		for (uint32_t i = 0; i < count && ok; i++)
			ok = fread(&ev[i].frame, 4, 1, f) == 1 && fread(&ev[i].p1_p2, 2, 1, f) == 1 &&
				fread(&ev[i].coins, 2, 1, f) == 1 && fread(&ev[i].p3_p4, 2, 1, f) == 1;
		nev = (int)count;
	}
	colors_session(a);
	if (ok) colors_replay_read(f);
	/* the version it was played on: the file's last 16 bytes (none: World's); before them, the extra moves' way */
	char tail[24], set[13] = "hook";
	bool marked = false;
	if (ok && fseek(f, -16, SEEK_END) == 0 && fread(tail, 1, 16, f) == 16 && !memcmp(tail, "VERS", 4)) {
		memcpy(set, tail + 4, 12);
		set[12] = 0;
		uint32_t from = 0;
		if (fseek(f, -24, SEEK_END) == 0 && fread(tail, 1, 8, f) == 8 && !memcmp(tail, "FIXD", 4)) {
			memcpy(&from, tail + 4, 4);
			marked = true;
			play_fixed_from = from;
		}
	}
	if (!marked) {
		/* (no mark: 0.6.2's own files have none either, so it goes by the date in the name: made before 0.6.2 came
		 * out, the old way; a name with no date: today's) */
		unsigned long date = 0;
		play_fixed_from = sscanf(name, "hook_%8lu", &date) == 1 && date < 20261218ul && rec_plus.on ? UINT32_MAX : 0;
	}
	fclose(f);
	if (ok && strcmp(set, a->roms.info.set)) {
		snprintf(play_error, sizeof(play_error), "THAT REPLAY IS OF THE %s VERSION",
			!strcmp(set, "hooku") ? "US" : !strcmp(set, "hookj") ? "JAPANESE" : "WORLD");
		ok = false;
	}
	if (!ok) { nev = 0; recording_valid = false; return false; }
	/* the board as the game started: reset, its DIP switches and high scores */
	a->cfg.dsw = rec_dsw;
	a->cfg.four_players = rec_four;
	a->m->in.dsw = (uint16_t)((rec_dsw & ~0x0200) | (rec_four ? 0 : 0x0200));   /* (playing back, the controls are not read, which would set it) */
	hiscore_set_table(rec_has_hi ? rec_hi : NULL);
	plus_clamp(&rec_plus);
	a->sess.plus = rec_plus;
	a->sess.training = false;
	a->sess.ra = false;
	plus_install(a->m, a->roms.maincpu, &a->sess.plus);
	a->audio_speed = plus_speed(&a->sess.plus);
	m92_reset(a->m);
	hiscore_reset(a);
	rewind_clear(a);
	playing = true;
	ended = false;
	taken = false;
	generation++;
	recording_valid = false;
	pos = 0;
	play_frames = frames;
	return true;
}

/* The player takes the game over where the replay has got to: what was played until now is the replay's, what
 * follows is theirs, and it is all one recording (from the same reset, the same rules and tables), saved as any. */
bool replay_take_over(App *a)
{
	if (!playing) return false;
	const uint32_t frame = (uint32_t)a->m->frame_number;   /* (the next to run: from it, the player's) */
	while (pos > 0 && ev[pos - 1].frame >= frame) pos--;
	while (pos < nev && ev[pos].frame < frame) pos++;
	nev = pos;
	colors_replay_trim(frame);
	fixed_from = play_fixed_from < frame ? play_fixed_from : frame;   /* (from here the player's: today's way) */
	playing = false;
	ended = false;
	taken = true;
	recording_valid = true;
	a->paused = false;
	app_message(a, "YOUR GAME FROM HERE");
	return true;
}
bool replay_taken(void) { return taken; }

uint32_t replay_length(void) { return play_frames; }
bool replay_ended(void) { return playing && ended; }
unsigned replay_generation(void) { return generation; }

void replay_stop(App *a)
{
	if (!playing) return;
	playing = false;
	recording_valid = false;
	plus_set_legacy(false);
	app_message(a, "REPLAY STOPPED");
}
