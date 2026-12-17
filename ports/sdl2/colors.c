/* colors.c - the players' colours: the sets, the choice after the character, and putting them on (see colors.h) */
#include "app.h"
#include "colors.h"
#include "ui/ui.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>

/* where the game keeps each of the five's sixteen colours (in the program), and four of each one's pictures (sprite
 * definitions: see plus_art.c for what one is): standing first */
static const uint32_t palette_at[COLOR_CHARS] = { 0x25963, 0x25fe3, 0x26063, 0x25983, 0x25b23 };
static const uint16_t pose_def[COLOR_CHARS][COLOR_POSES] = {
	{ 0x61f4, 0x65da, 0x6afc, 0x8c59 }, { 0x54ce, 0x5730, 0x59c4, 0x566e }, { 0x8e6a, 0x9424, 0x9054, 0x96a4 },
	{ 0x0d96, 0x0632, 0x0586, 0x0a5c }, { 0x71f2, 0x8581, 0x7864, 0x75e8 },
};
static const char *const char_name[COLOR_CHARS] = { "PETER PAN", "RUFIO", "ACE", "POCKETS", "THUDBUTT" };
const char *colors_character(int ch) { return ch >= 0 && ch < COLOR_CHARS ? char_name[ch] : "?"; }

static ColorSet built_in[COLOR_CHARS][COLOR_BUILT_IN];
static ColorSet custom[COLOR_CHARS][COLOR_CUSTOMS];
static bool custom_used[COLOR_CHARS][COLOR_CUSTOMS];
static char last_name[4][COLOR_CHARS][16];   /* what each seat took last time, by the set's name */
static bool ready, keep_file;   /* (keep_file: a headless run leaves colors.cfg as it found it) */
void colors_keep_file(void) { keep_file = true; }

uint32_t colors_rgb(uint16_t v)
{
	const unsigned r = v & 31, g = (v >> 5) & 31, b = (v >> 10) & 31;
	return ((uint32_t)((r << 3) | (r >> 2)) << 16) | ((uint32_t)((g << 3) | (g >> 2)) << 8) | ((b << 3) | (b >> 2));
}

/* ---- colours as hue, saturation and brightness ------------------------------------------------------- */
static void to_hsv(uint16_t v, float *h, float *s, float *b)
{
	const float r = (float)(v & 31) / 31.0f, g = (float)((v >> 5) & 31) / 31.0f, bl = (float)((v >> 10) & 31) / 31.0f;
	const float mx = r > g ? (r > bl ? r : bl) : (g > bl ? g : bl), mn = r < g ? (r < bl ? r : bl) : (g < bl ? g : bl), d = mx - mn;
	*b = mx;
	*s = mx > 0 ? d / mx : 0;
	if (d <= 0) *h = 0;
	else if (mx == r) *h = 60.0f * fmodf((g - bl) / d + 6.0f, 6.0f);
	else if (mx == g) *h = 60.0f * ((bl - r) / d + 2.0f);
	else *h = 60.0f * ((r - g) / d + 4.0f);
}
static uint16_t from_hsv(float h, float s, float b)
{
	h = fmodf(fmodf(h, 360.0f) + 360.0f, 360.0f);
	if (s < 0) s = 0;
	if (s > 1) s = 1;
	if (b < 0) b = 0;
	if (b > 1) b = 1;
	const float c = b * s, x = c * (1.0f - fabsf(fmodf(h / 60.0f, 2.0f) - 1.0f)), m = b - c;
	float r = 0, g = 0, bl = 0;
	switch ((int)(h / 60.0f) % 6) {
	case 0: r = c; g = x; break;
	case 1: r = x; g = c; break;
	case 2: g = c; bl = x; break;
	case 3: g = x; bl = c; break;
	case 4: r = x; bl = c; break;
	default: r = c; bl = x; break;
	}
	const unsigned R = (unsigned)lroundf((r + m) * 31.0f), G = (unsigned)lroundf((g + m) * 31.0f), B = (unsigned)lroundf((bl + m) * 31.0f);
	return (uint16_t)(R | (G << 5) | (B << 10));
}
/* skin, hair, leather: the reds and browns, left alone when clothes are recoloured */
static bool warm(float h) { return h <= 50.0f || h >= 345.0f; }

/* the sets made of the game's own: its clothes in another hue (the greys take a tint of it), or dark and dull */
static void make_built_in(const uint8_t *rom)
{
	static const struct { const char *name; int hue; } made[COLOR_BUILT_IN] = {
		{ "ORIGINAL", -2 }, { "CRIMSON", 355 }, { "ROYAL", 222 }, { "EMERALD", 135 }, { "GOLD", 46 }, { "VIOLET", 285 }, { "SHADOW", -1 },
	};
	for (int ch = 0; ch < COLOR_CHARS; ch++)
		for (int k = 0; k < COLOR_BUILT_IN; k++) {
			ColorSet *s = &built_in[ch][k];
			snprintf(s->name, sizeof(s->name), "%s", made[k].name);
			for (int pen = 0; pen < 16; pen++) {
				const uint16_t v = (uint16_t)(rom[palette_at[ch] + 2 * pen] | (rom[palette_at[ch] + 2 * pen + 1] << 8)) & 0x7fff;
				float h, sat, b;
				to_hsv(v, &h, &sat, &b);
				const bool cloth = sat >= 0.3f && !warm(h), grey = sat < 0.2f && b > 0.15f && b < 0.92f;
				uint16_t out = v;
				if (made[k].hue == -1) { if (cloth || grey) out = from_hsv(h, sat * 0.25f, b * 0.55f); }
				else if (made[k].hue >= 0) {
					if (cloth) out = from_hsv((float)made[k].hue, sat, b);
					else if (grey) out = from_hsv((float)made[k].hue, 0.38f, b);
				}
				s->c[pen] = out;
			}
		}
}

void colors_shift(ColorSet *s, int what, int dir, bool clothes)
{
	for (int pen = 1; pen < 16; pen++) {
		float h, sat, b;
		to_hsv(s->c[pen], &h, &sat, &b);
		if (clothes && warm(h) && sat >= 0.2f) continue;
		if (what == 0) { if (sat < 0.08f) continue; h += 12.0f * (float)dir; }
		else if (what == 1) b += 0.05f * (float)dir;
		else sat += 0.07f * (float)dir;
		s->c[pen] = from_hsv(h, sat, b);
	}
}

/* ---- the list of a character's sets ------------------------------------------------------------------- */
static int slot_of(int ch, int index)   /* the custom slot behind an index of the list, or -1 */
{
	if (ch < 0 || ch >= COLOR_CHARS || index < COLOR_BUILT_IN) return -1;
	int k = index - COLOR_BUILT_IN;
	for (int i = 0; i < COLOR_CUSTOMS; i++)
		if (custom_used[ch][i] && k-- == 0) return i;
	return -1;
}
int colors_count(int ch)
{
	if (ch < 0 || ch >= COLOR_CHARS) return 0;
	int n = COLOR_BUILT_IN;
	for (int i = 0; i < COLOR_CUSTOMS; i++) n += custom_used[ch][i];
	return n;
}
const ColorSet *colors_at(int ch, int index)
{
	if (ch < 0 || ch >= COLOR_CHARS || index < 0) return NULL;
	if (index < COLOR_BUILT_IN) return &built_in[ch][index];
	const int s = slot_of(ch, index);
	return s < 0 ? NULL : &custom[ch][s];
}
bool colors_is_custom(int ch, int index) { return slot_of(ch, index) >= 0; }
ColorSet *colors_edit(int ch, int index)
{
	const int s = slot_of(ch, index);
	return s < 0 ? NULL : &custom[ch][s];
}
int colors_new(int ch, int from_index)
{
	const ColorSet *from = colors_at(ch, from_index);
	if (!from) return -1;
	for (int i = 0; i < COLOR_CUSTOMS; i++) {
		if (custom_used[ch][i]) continue;
		custom[ch][i] = *from;
		snprintf(custom[ch][i].name, sizeof(custom[ch][i].name), "CUSTOM %d", i + 1);
		custom_used[ch][i] = true;
		int index = COLOR_BUILT_IN;
		for (int j = 0; j < i; j++) index += custom_used[ch][j];
		return index;
	}
	return -1;
}
int colors_delete(int ch, int index)
{
	const int s = slot_of(ch, index);
	if (s < 0) return index;
	custom_used[ch][s] = false;
	const int n = colors_count(ch);
	return index < n ? index : n - 1;
}

/* ---- colors.cfg: "set CH NAME c0 .. c15" (the name's spaces as underscores), "last SEAT CH NAME" ------------ */
static void cfg_path(struct App *a, char *out, size_t n)
{
	/* (HOOK_COLORS_FILE: another file, for a recording or a test that is to leave the player's own alone) */
	if (getenv("HOOK_COLORS_FILE")) snprintf(out, n, "%s", getenv("HOOK_COLORS_FILE"));
	else snprintf(out, n, "%scolors.cfg", a->base_dir);
}
static void under(char *s, char from, char to) { for (; *s; s++) if (*s == from) *s = to; }

void colors_save(struct App *a)
{
	char path[1200];
	if (keep_file && !getenv("HOOK_COLORS_FILE")) return;
	cfg_path(a, path, sizeof(path));
	FILE *f = fopen(path, "w");
	if (!f) return;
	fprintf(f, "# Hook: the players' colour sets (made in COLORS on the menu)\n");
	for (int ch = 0; ch < COLOR_CHARS; ch++)
		for (int i = 0; i < COLOR_CUSTOMS; i++) {
			if (!custom_used[ch][i]) continue;
			char name[16];
			snprintf(name, sizeof(name), "%s", custom[ch][i].name[0] ? custom[ch][i].name : "CUSTOM");
			under(name, ' ', '_');
			fprintf(f, "set %d %s", ch, name);
			for (int pen = 0; pen < 16; pen++) fprintf(f, " %04x", custom[ch][i].c[pen]);
			fprintf(f, "\n");
		}
	for (int seat = 0; seat < 4; seat++)
		for (int ch = 0; ch < COLOR_CHARS; ch++) {
			if (!last_name[seat][ch][0]) continue;
			char name[16];
			snprintf(name, sizeof(name), "%s", last_name[seat][ch]);
			under(name, ' ', '_');
			fprintf(f, "last %d %d %s\n", seat, ch, name);
		}
	fclose(f);
}

void colors_init(struct App *a)
{
	memset(custom_used, 0, sizeof(custom_used));
	memset(last_name, 0, sizeof(last_name));
	ready = false;
	if (!a->have_rom || !a->roms.maincpu) return;
	make_built_in(a->roms.maincpu);
	ready = true;
	char path[1200], line[400];
	cfg_path(a, path, sizeof(path));
	FILE *f = fopen(path, "r");
	if (!f) return;
	while (fgets(line, sizeof(line), f)) {
		int ch, seat, used = 0;
		char name[32];
		if (sscanf(line, "set %d %31s%n", &ch, name, &used) == 2 && ch >= 0 && ch < COLOR_CHARS) {
			ColorSet s;
			memset(&s, 0, sizeof(s));
			under(name, '_', ' ');
			snprintf(s.name, sizeof(s.name), "%s", name);
			const char *q = line + used;
			int pen = 0;
			for (; pen < 16; pen++) {
				char *end;
				const unsigned long v = strtoul(q, &end, 16);
				if (end == q) break;
				s.c[pen] = (uint16_t)(v & 0x7fff);
				q = end;
			}
			if (pen < 16) continue;
			for (int i = 0; i < COLOR_CUSTOMS; i++)
				if (!custom_used[ch][i]) { custom[ch][i] = s; custom_used[ch][i] = true; break; }
		} else if (sscanf(line, "last %d %d %31s", &seat, &ch, name) == 3 && seat >= 0 && seat < 4 && ch >= 0 && ch < COLOR_CHARS) {
			under(name, '_', ' ');
			snprintf(last_name[seat][ch], sizeof(last_name[seat][ch]), "%s", name);
		}
	}
	fclose(f);
}

/* ---- a picture of a character, from its sprite definition --------------------------------------------- */
typedef void (*Dot)(void *ctx, int x, int h, int pen);
static void each_dot(M92 *m, const uint8_t *rom, unsigned defp, Dot dot, void *ctx)
{
	const uint32_t seg = (defp & 1) ? 0x70400u : 0x60400u;
	const int n = rom[seg + defp];
	uint32_t at = seg + (defp & ~1u) + 2;
	for (int i = 0; i < n && n < 60 && at + 8 < 0x100000; i++, at += 8) {
		const int yoff = (int16_t)(rom[at] | (rom[at + 1] << 8)), xoff = (int16_t)(rom[at + 2] | (rom[at + 3] << 8));
		const unsigned code = (unsigned)(rom[at + 4] | (rom[at + 5] << 8)), attr = (unsigned)(rom[at + 6] | (rom[at + 7] << 8));
		const int rows = 1 << ((attr >> 1) & 3), cols = 1 << ((attr >> 3) & 3), fx = (attr >> 8) & 1, fy = (attr >> 9) & 1;
		for (int col = 0; col < cols; col++)
			for (int r = 0; r < rows; r++) {
				const uint8_t *t = m92_sprite_tile(m, (code + 8u * (unsigned)col + (unsigned)(fy ? r : rows - 1 - r)) & 0x7fff);
				const int tx = xoff + 16 * (fx ? cols - 1 - col : col), base = yoff + 16 * r;
				for (int py = 0; py < 16; py++)
					for (int px = 0; px < 16; px++) {
						const int pen = t[(fy ? 15 - py : py) * 16 + (fx ? 15 - px : px)];
						if (pen) dot(ctx, tx + px, base + 15 - py, pen);
					}
			}
		if (cols > 1) { i += cols - 1; at += 8u * (unsigned)(cols - 1); }
	}
}

typedef struct { struct UiCanvas *c; const uint16_t *col; int x, y, scale, blink; } CanvasDots;
static void canvas_dot(void *ctx, int x, int h, int pen)
{
	const CanvasDots *d = (const CanvasDots *)ctx;
	const uint32_t rgb = pen == d->blink ? 0xffffffu : colors_rgb(d->col[pen]);
	ui_fill_rect(d->c, d->x + x * d->scale, d->y - (h + 1) * d->scale, d->scale, d->scale, 0xff000000u | rgb);
}
void colors_draw_pose(struct App *a, struct UiCanvas *c, int ch, int pose, const uint16_t col[16], int x, int y, int scale, int blink)
{
	if (!ready || ch < 0 || ch >= COLOR_CHARS || pose < 0 || pose >= COLOR_POSES) return;
	CanvasDots d = { c, col, x, y, scale, blink };
	each_dot(a->m, a->roms.maincpu, pose_def[ch][pose], canvas_dot, &d);
}

/* ---- the players in a game -------------------------------------------------------------------------- */
static struct { bool on; uint8_t ch; uint16_t c[16]; } worn[4];
/* what was put on and when: for a replay (and from one) */
typedef struct { uint32_t frame; uint8_t seat, ch, on; uint16_t c[16]; } Wore;
static Wore log_[128];
static int nlog, log_pos;

bool replay_playing(void);

static void put_on(int seat, int ch, const uint16_t c[16])
{
	worn[seat].on = c != NULL;
	worn[seat].ch = (uint8_t)ch;
	if (c) memcpy(worn[seat].c, c, sizeof(worn[seat].c));
}

void colors_player(struct App *a, int seat, int ch, const uint16_t c[16])
{
	if (seat < 0 || seat >= 4 || ch < 0 || ch >= COLOR_CHARS) return;
	if (worn[seat].on == (c != NULL) && worn[seat].ch == ch && (!c || !memcmp(worn[seat].c, c, sizeof(worn[seat].c)))) return;
	put_on(seat, ch, c);
	if (!replay_playing() && nlog < (int)(sizeof(log_) / sizeof(log_[0]))) {
		Wore *w = &log_[nlog++];
		w->frame = (uint32_t)a->m->frame_number;
		w->seat = (uint8_t)seat;
		w->ch = (uint8_t)ch;
		w->on = c != NULL;
		memset(w->c, 0, sizeof(w->c));
		if (c) memcpy(w->c, c, sizeof(w->c));
	}
}
bool colors_player_get(int seat, int *ch, uint16_t c[16])
{
	if (seat < 0 || seat >= 4 || !worn[seat].on) return false;
	if (ch) *ch = worn[seat].ch;
	if (c) memcpy(c, worn[seat].c, sizeof(worn[seat].c));
	return true;
}

void colors_replay_clear(void) { nlog = 0; log_pos = 0; }
/* (a replay taken over at a frame: its colours until then are kept, the player's are recorded after them) */
void colors_replay_trim(uint32_t frame)
{
	while (nlog && log_[nlog - 1].frame >= frame) nlog--;
	if (log_pos > nlog) log_pos = nlog;
}
void colors_replay_write(FILE *f)
{
	const uint32_t n = (uint32_t)nlog;
	fwrite("COLR", 1, 4, f);
	fwrite(&n, 4, 1, f);
	for (int i = 0; i < nlog; i++) {
		fwrite(&log_[i].frame, 4, 1, f);
		fwrite(&log_[i].seat, 1, 1, f);
		fwrite(&log_[i].ch, 1, 1, f);
		fwrite(&log_[i].on, 1, 1, f);
		fwrite(log_[i].c, 2, 16, f);
	}
}
void colors_replay_read(FILE *f)
{
	char tag[4];
	uint32_t n = 0;
	nlog = 0;
	log_pos = 0;
	if (fread(tag, 1, 4, f) != 4 || memcmp(tag, "COLR", 4) || fread(&n, 4, 1, f) != 1 || n > sizeof(log_) / sizeof(log_[0])) return;
	for (uint32_t i = 0; i < n; i++) {
		Wore *w = &log_[i];
		if (fread(&w->frame, 4, 1, f) != 1 || fread(&w->seat, 1, 1, f) != 1 || fread(&w->ch, 1, 1, f) != 1 || fread(&w->on, 1, 1, f) != 1 ||
			fread(w->c, 2, 16, f) != 16 || w->seat >= 4 || w->ch >= COLOR_CHARS) return;
		nlog = (int)i + 1;
	}
}

/* ---- the choice, on the game's select screen ----------------------------------------------------------
 * A player's place in the game is a little task of its own at E8300 + 0x80 x seat, which names itself (two
 * letters at a time, swapped): "PLYSEL" while the player is choosing a character (the one under the cursor at
 * +0x2e; +0x61 counts down the moment in which it does not listen yet), "PLAY" once it is taken. */
enum { PK_NOT, PK_OPEN, PK_TAKE };
static struct { uint8_t state, ch, prev, hold; int index; } pk[4];
/* the colours a player wore when a new choice began (at a continue): kept if they take the same character again
 * without opening the colours */
static Wore before[4];

static const uint8_t *seat_task(const M92 *m, int seat) { return &m->ram[0x8300 + 0x80 * seat]; }
static bool choosing_character(const M92 *m, int seat) { return game_running(m) && !memcmp(seat_task(m, seat) + 0x0a, "LPSYLE", 6); }
bool colors_choosing(int seat) { return seat >= 0 && seat < 4 && pk[seat].state != PK_NOT; }

/* no two players in the same colours of the same character */
static bool taken(const M92 *m, int seat, int ch, int index)
{
	const ColorSet *s = colors_at(ch, index);
	if (!s) return true;
	for (int q = 0; q < 4; q++) {
		if (q == seat) continue;
		if (pk[q].state != PK_NOT && pk[q].ch == ch && pk[q].index == index) return true;
		const uint8_t *t = seat_task(m, q);
		if (memcmp(t + 0x0a, "LPYA  ", 6) || t[0x2e] != ch) continue;   /* (not playing that character) */
		if (worn[q].on && worn[q].ch == ch ? !memcmp(worn[q].c, s->c, sizeof(s->c)) : index == 0) return true;
	}
	return false;
}
static int step_index(const M92 *m, int seat, int ch, int index, int dir)
{
	const int n = colors_count(ch);
	for (int k = 0; k < n; k++) {
		index = (index + dir + n) % n;
		if (!taken(m, seat, ch, index)) return index;
	}
	return index;
}

static void take(struct App *a, int seat)
{
	const ColorSet *s = colors_at(pk[seat].ch, pk[seat].index);
	if (!s) return;
	colors_player(a, seat, pk[seat].ch, pk[seat].index ? s->c : NULL);
	snprintf(last_name[seat][pk[seat].ch], sizeof(last_name[seat][pk[seat].ch]), "%s", s->name);
	colors_save(a);
}

uint8_t colors_controls(struct App *a, int seat, uint8_t pressed)
{
	if (seat < 0 || seat >= 4 || !ready) return pressed;
	const M92 *m = a->m;
	const uint8_t was = pk[seat].prev, fresh = (uint8_t)(pressed & ~was);
	pk[seat].prev = pressed;
	if (!choosing_character(m, seat)) {
		/* (the game took the character itself, its count run out, while the colours were open: those shown) */
		if (pk[seat].state == PK_OPEN && !memcmp(seat_task(m, seat) + 0x0a, "LPYA  ", 6) && seat_task(m, seat)[0x2e] == pk[seat].ch) take(a, seat);
		/* (the same character taken again at a continue, its colours not opened: those worn before) */
		else if (pk[seat].state == PK_NOT && before[seat].on && !worn[seat].on && !memcmp(seat_task(m, seat) + 0x0a, "LPYA  ", 6) &&
			seat_task(m, seat)[0x2e] == before[seat].ch)
			colors_player(a, seat, before[seat].ch, before[seat].c);
		before[seat].on = false;
		pk[seat].state = PK_NOT;
		return pressed;
	}
	const uint8_t *t = seat_task(m, seat);
	switch (pk[seat].state) {
	case PK_NOT:
		/* a new choice of character: the colours of the last one are off (remembered, should the same be taken again) */
		if (worn[seat].on) {
			before[seat].on = true;
			before[seat].ch = worn[seat].ch;
			memcpy(before[seat].c, worn[seat].c, sizeof(before[seat].c));
			colors_player(a, seat, worn[seat].ch, NULL);
		}
		if (!(fresh & 0xc0) || t[0x61] || t[0x2e] >= COLOR_CHARS) return pressed;
		/* the button that would take the character: its colours first, beginning with those taken last time */
		pk[seat].ch = t[0x2e];
		pk[seat].index = 0;
		for (int i = 0; i < colors_count(pk[seat].ch); i++)
			if (last_name[seat][pk[seat].ch][0] && !strcmp(colors_at(pk[seat].ch, i)->name, last_name[seat][pk[seat].ch])) pk[seat].index = i;
		pk[seat].state = PK_OPEN;
		if (taken(m, seat, pk[seat].ch, pk[seat].index)) pk[seat].index = step_index(m, seat, pk[seat].ch, pk[seat].index, 1);
		return 0;
	case PK_OPEN:
		if (t[0x2e] != pk[seat].ch) { pk[seat].state = PK_NOT; return 0; }
		if (fresh & 0x02) pk[seat].index = step_index(m, seat, pk[seat].ch, pk[seat].index, -1);
		if (fresh & 0x01) pk[seat].index = step_index(m, seat, pk[seat].ch, pk[seat].index, 1);
		if (fresh & 0x40) { pk[seat].state = PK_NOT; return 0; }   /* jump: back to the characters */
		if (fresh & 0x80) { take(a, seat); pk[seat].state = PK_TAKE; pk[seat].hold = 0; }
		return 0;
	default:
		/* the button the game was waiting for, pressed for it (again, should it not have listened) */
		pk[seat].hold++;
		return (pk[seat].hold & 15) < 6 ? 0x80 : 0;
	}
}

/* (a replay gone back to an earlier frame: its colours put on again from the start, up to there, at the next frame) */
void colors_replay_back(void)
{
	memset(worn, 0, sizeof(worn));
	memset(pk, 0, sizeof(pk));
	memset(before, 0, sizeof(before));
	log_pos = 0;
}

void colors_session(struct App *a)
{
	(void)a;
	memset(worn, 0, sizeof(worn));
	memset(pk, 0, sizeof(pk));
	memset(before, 0, sizeof(before));
	colors_replay_clear();
}

/* ---- putting them on: the frame's dots that came from a player's sixteen palette entries ---------------- */
static inline unsigned follow(unsigned set, unsigned was, unsigned now)   /* one of red, green, blue: the set's, moved as the game moved its own */
{
	if (now == was) return set;
	if (now < was) return set * now / was;                           /* (a fade: as much darker) */
	return set + (255 - set) * (now - was) / (255 - was);            /* (a flash: as much nearer to white) */
}

/* The game draws each player from the sixteen palette entries of a slot of its own (the player's object +0x11: 32 + the
 * character, so not the seat): the slot each seat that wears its own colours is drawn from, this frame. */
static uint32_t frame_table[4][16];   /* this frame's colours of each seat that wears its own (colors_lut) */
static int frame_slot[4];             /* ...and its slot, or -1 */

void colors_lut(uint32_t *lut)
{
	for (int seat = 0; seat < 4; seat++)
		if (frame_slot[seat] >= 0)
			for (int pen = 0; pen < 16; pen++) lut[16 * frame_slot[seat] + pen] = frame_table[seat][pen];
}

void colors_frame(struct App *a)
{
	M92 *m = a->m;
	for (int seat = 0; seat < 4; seat++) frame_slot[seat] = -1;
	if (replay_playing())
		for (; log_pos < nlog && log_[log_pos].frame <= (uint32_t)m->frame_number; log_pos++)
			put_on(log_[log_pos].seat, log_[log_pos].ch, log_[log_pos].on ? log_[log_pos].c : NULL);
	if (!ready || !game_running(m)) return;
	static uint32_t table[4][16];
	int slot_of_seat[4] = { -1, -1, -1, -1 }, users[64] = { 0 };
	for (int seat = 0; seat < 4; seat++) {
		const uint32_t obj = 0x8500u + 0x100u * (unsigned)seat;
		/* the player's object: an actor (the game's routine in segment 0040, or Plus's in its place; whoever wears colours or
		 * not: a slot two players share is left alone) */
		if (m->ram[obj + 2] != 0x40 || m->ram[obj + 3] != 0x00) continue;
		const int slot = m->ram[obj + 0x11];
		if (slot < 32 || slot >= 64) continue;
		users[slot]++;
		if (worn[seat].on && m->ram[obj + 0x5a] == worn[seat].ch) slot_of_seat[seat] = slot;
	}
	bool any = false;
	int seat_of_slot[64];
	for (int i = 0; i < 64; i++) seat_of_slot[i] = -1;
	for (int seat = 0; seat < 4; seat++) {
		const int slot = slot_of_seat[seat];
		if (slot < 0 || users[slot] != 1) continue;
		const uint8_t *rom = a->roms.maincpu;
		for (int pen = 0; pen < 16; pen++) {
			const uint32_t was = colors_rgb((uint16_t)(rom[palette_at[worn[seat].ch] + 2 * pen] | (rom[palette_at[worn[seat].ch] + 2 * pen + 1] << 8)));
			const uint32_t set = colors_rgb(worn[seat].c[pen]), now = m->pen_rgb[16 * slot + pen] & 0xffffff;
			table[seat][pen] = (follow((set >> 16) & 255, (was >> 16) & 255, (now >> 16) & 255) << 16) |
				(follow((set >> 8) & 255, (was >> 8) & 255, (now >> 8) & 255) << 8) | follow(set & 255, was & 255, now & 255);
		}
		seat_of_slot[slot] = seat;
		any = true;
	}
	if (!any) return;
	memcpy(frame_table, table, sizeof(frame_table));
	for (int i = 0; i < 64; i++) if (seat_of_slot[i] >= 0) frame_slot[seat_of_slot[i]] = i;
	for (int i = 0; i < M92_SCREEN_W * M92_SCREEN_H; i++) {
		const unsigned e = m->frame_index[i] & 0x1fff;
		if (e - 0x200u < 0x200u && seat_of_slot[e >> 4] >= 0) m->frame_rgb[i] = table[seat_of_slot[e >> 4]][e & 15];
	}
}

/* ---- the choice drawn: over the player's card on the select screen, the character standing in the colours, their
 * name, and that there are more to either side (joining or continuing a game going on: arrows by the face in the HUD) ---- */
typedef struct { uint32_t *fb; const uint16_t *col; int x, y, x0, y0, x1, y1; } FbDots;
static void fb_dot(void *ctx, int x, int h, int pen)
{
	const FbDots *d = (const FbDots *)ctx;
	const int px = d->x + x, py = d->y - 1 - h;
	if (px >= d->x0 && px < d->x1 && py >= d->y0 && py < d->y1) d->fb[py * M92_SCREEN_W + px] = colors_rgb(d->col[pen]);
}

void overlay_text(uint32_t *fb, int w, int h, int x, int y, const char *s, uint32_t color);

/* ---- the faces: the player's portrait in the HUD (16x16, slot 27 + its character's place below) and the big one on its
 * card on the select screen are pictures of their own, painted in colours of their own (Ace's grey coat is olive there).
 * So each character has a table: which of the character's sixteen each of the portrait's colours is (the shirt's, the
 * hat's, the hair's...), worked out by looking at both; 0 keeps the colour (the backgrounds, the outlines, the flames of
 * the HUD's frame, Pockets's treasure). A colour is moved as the set chosen moves that one of the sixteen: as much
 * further round in hue, as much more or less saturated and bright. Only inside the portrait. */
static const uint8_t face_slot_ch[5] = { 0, 1, 2, 4, 3 };   /* slots 27-31: Peter, Rufio, Ace, Thudbutt, Pockets */
static int face_slot(int ch) { for (int i = 0; i < 5; i++) if (face_slot_ch[i] == ch) return 27 + i; return -1; }
static const uint8_t card_slots[COLOR_CHARS][2] = { { 1, 9 }, { 10, 11 }, { 13, 12 }, { 14, 15 }, { 17, 16 } };
static const uint8_t face_map[COLOR_CHARS][3][16] = {   /* [character][the HUD's, the card's two][the portrait's colour]: one of the sixteen */
	{ /* Peter: the shirt's greens, the hair, the skin; on the card the dagger's gold */
		{ 0, 0, 0, 11, 9, 8, 5, 5, 5, 0, 0, 0, 4, 3, 2, 0 },
		{ 0, 7, 8, 9, 10, 2, 3, 4, 5, 5, 5, 0, 0, 0, 0, 0 },
		{ 0, 7, 8, 9, 10, 2, 3, 4, 5, 0, 0, 0, 0, 13, 14, 14 } },
	{ /* Rufio: the hair's reds, the jacket's greys, the skin; on the card his gold too */
		{ 0, 0, 0, 8, 8, 9, 5, 5, 6, 0, 0, 0, 11, 12, 13, 0 },
		{ 0, 13, 12, 12, 11, 10, 10, 9, 8, 7, 6, 5, 0, 7, 7, 0 },
		{ 0, 13, 12, 12, 11, 4, 4, 3, 0, 7, 6, 5, 0, 7, 7, 0 } },
	{ /* Ace: the coat, the hair, the skin; on the card the hat's greys, the scarf's yellow, the hook */
		{ 0, 0, 0, 13, 12, 11, 6, 5, 4, 0, 0, 0, 8, 8, 7, 0 },
		{ 0, 7, 8, 8, 9, 4, 5, 6, 9, 1, 2, 3, 0, 9, 10, 0 },
		{ 0, 7, 8, 8, 9, 4, 4, 4, 10, 1, 2, 3, 0, 11, 12, 0 } },
	{ /* Pockets: the hat (greys in the HUD, straw and gold stripes on the card), the skin */
		{ 0, 0, 0, 9, 10, 11, 0, 0, 0, 0, 0, 0, 5, 13, 14, 0 },
		{ 0, 14, 13, 5, 12, 11, 10, 9, 9, 8, 7, 6, 0, 10, 11, 0 },
		{ 0, 14, 13, 5, 12, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
	{ /* Thudbutt: the coat's browns and the scarf in the HUD; on the card the shirt, the scarf and the hat */
		{ 0, 0, 0, 6, 5, 4, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
		{ 0, 0, 0, 0, 0, 2, 2, 2, 2, 7, 7, 8, 0, 1, 2, 0 },
		{ 0, 0, 0, 0, 0, 9, 10, 10, 10, 7, 7, 8, 0, 1, 2, 0 } },
};

static uint16_t face_colour(const uint8_t *rom, int ch, const uint16_t set[16], uint16_t v, int pen)
{
	const uint16_t d0 = (uint16_t)(rom[palette_at[ch] + 2 * pen] | (rom[palette_at[ch] + 2 * pen + 1] << 8)) & 0x7fff;
	if ((set[pen] & 0x7fff) == d0) return v;   /* (that colour not changed by the set) */
	float h, s, b, hb, sb, bb, hc, sc, bc;
	to_hsv(v, &h, &s, &b);
	to_hsv(d0, &hb, &sb, &bb);
	to_hsv(set[pen], &hc, &sc, &bc);
	/* the hue: the set's own when it turns the colour far (the portraits' colours are not the sprite's: Peter's shirt is
	 * olive on his card, green on him, so the same turn would take Royal's blue to teal), else turned as much; from a
	 * grey, the set's hue itself */
	float dh = fmodf(hc - hb + 540.0f, 360.0f) - 180.0f;
	const float h2 = sb < 0.18f || s < 0.08f || fabsf(dh) >= 25.0f ? hc : h + dh;
	const float s2 = sb < 0.05f || s < 0.08f ? sc : s * sc / sb;   /* (a grey: the set's saturation) */
	const float b2 = bb > 0 ? b * bc / bb : bc;
	return from_hsv(h2, s2, b2);
}

/* the dots of a portrait in the rectangle (which: 0 the HUD's, 1 the card's) */
static void face_paint(const struct App *a, uint32_t *fb, int ch, const uint16_t set[16], int x0, int y0, int w, int h, int which)
{
	const M92 *m = a->m;
	for (int y = y0; y < y0 + h; y++)
		for (int x = x0; x < x0 + w; x++) {
			if (x < 0 || x >= M92_SCREEN_W || y < 0 || y >= M92_SCREEN_H) continue;
			const unsigned e = m->frame_index[y * M92_SCREEN_W + x] & 0x1fff, slot = e >> 4;
			const int map = which == 0 ? (slot == (unsigned)face_slot(ch) ? 0 : -1) : slot == card_slots[ch][0] ? 1 : slot == card_slots[ch][1] ? 2 : -1;
			if (map < 0 || !face_map[ch][map][e & 15]) continue;
			const uint16_t raw = m->palette[e] & 0x7fff, to = face_colour(a->roms.maincpu, ch, set, raw, face_map[ch][map][e & 15]);
			if (to == raw) continue;
			/* (as the game has it just now: faded or flashed as much) */
			const uint32_t was = colors_rgb(raw), set_rgb = colors_rgb(to), now = m->pen_rgb[e] & 0xffffff;
			fb[y * M92_SCREEN_W + x] = (follow((set_rgb >> 16) & 255, (was >> 16) & 255, (now >> 16) & 255) << 16) |
				(follow((set_rgb >> 8) & 255, (was >> 8) & 255, (now >> 8) & 255) << 8) | follow(set_rgb & 255, was & 255, now & 255);
		}
}

static void faces(struct App *a, uint32_t *fb, bool four, bool first_screen)
{
	const M92 *m = a->m;
	if (!game_running(m)) return;
	for (int seat = 0; seat < 4; seat++) {
		if (!four && seat > 1) break;
		/* the colours its face shows: those being chosen, or those worn */
		int ch;
		const uint16_t *set = NULL;
		if (pk[seat].state == PK_OPEN || pk[seat].state == PK_TAKE) {
			const ColorSet *cs = colors_at(pk[seat].ch, pk[seat].index);
			ch = pk[seat].ch;
			if (cs && pk[seat].index) set = cs->c;
		} else if (worn[seat].on) { ch = worn[seat].ch; set = worn[seat].c; }
		if (!set || ch < 0 || ch >= COLOR_CHARS) continue;
		/* in the HUD (the face of that character only) */
		const int hx = four ? 8 + 80 * seat : seat == 0 ? 8 : 248;
		const int hs = choosing_character(m, seat) ? 24 : 16;   /* (choosing, the HUD shows a bigger face: 24x24) */
		face_paint(a, fb, ch, set, hx, 9, hs, hs, 0);
		/* on the card, on the select screen (the character on it is the one under the seat's cursor) */
		const uint8_t *t = seat_task(m, seat);
		if (first_screen && t[0x2e] == ch && pk[seat].state != PK_OPEN)
			face_paint(a, fb, ch, set, four ? 4 + 80 * seat : seat == 0 ? 4 : 244, 50, 72, 104, 1);
	}
}

/* arrows on either side of the face in the HUD (its 24x24 while choosing, on the background at its sides): the choice of
 * colours while joining or continuing a game going on */
static void hud_arrows(uint32_t *fb, int x0, int y0, bool lit)
{
	for (int side = 0; side < 2; side++)
		for (int r = 0; r < 7; r++) {
			const int len = r < 4 ? r + 1 : 7 - r;   /* (a small triangle, 4 wide, pointing out) */
			for (int k = 0; k < len; k++) {
				const int x = side ? x0 + 19 + k : x0 + 4 - k, y = y0 + 8 + r;
				if (x < 0 || x >= M92_SCREEN_W) continue;
				fb[y * M92_SCREEN_W + x] = k == len - 1 ? 0x201008 : lit ? 0xffffff : 0xf8c850;
			}
		}
}

void colors_draw(struct App *a, uint32_t *fb)
{
	if (!ready) return;
	const M92 *m = a->m;
	const bool four = !(m->in.dsw & 0x0200), first_screen = !memcmp(&m->ram[0x0a], "SPLE  ", 6);
	faces(a, fb, four, first_screen);
	for (int seat = 0; seat < 4; seat++) {
		if (pk[seat].state == PK_NOT) continue;
		const ColorSet *s = colors_at(pk[seat].ch, pk[seat].index);
		if (!s) continue;
		if (!first_screen) {
			/* joining or continuing a game going on: only arrows by the face in the HUD, which shows the colours */
			if (pk[seat].state == PK_OPEN) hud_arrows(fb, four ? 8 + 80 * seat : seat == 0 ? 8 : 248, 9, ((m->frame_number >> 3) & 3) == 0);
			continue;
		}
		const int w = 72, h = 104, x0 = four ? 4 + 80 * seat : seat == 0 ? 4 : 244, y0 = first_screen ? 50 : 44;
		for (int y = y0; y < y0 + h; y++)
			for (int x = x0; x < x0 + w; x++) {
				const bool edge = x == x0 || x == x0 + w - 1 || y == y0 || y == y0 + h - 1, edge2 = x == x0 + 1 || x == x0 + w - 2 || y == y0 + 1 || y == y0 + h - 2;
				fb[y * M92_SCREEN_W + x] = edge ? 0x201008 : edge2 ? 0xf8c850 : 0x101830 + (uint32_t)(((y - y0) / 8) << 1);
			}
		char line[24];
		snprintf(line, sizeof(line), "%dP COLOR", seat + 1);
		overlay_text(fb, M92_SCREEN_W, M92_SCREEN_H, x0 + (w - 6 * (int)strlen(line)) / 2, y0 + 4, line, 0xf8c850);
		FbDots d = { fb, s->c, x0 + w / 2, y0 + h - 14, x0 + 2, y0 + 13, x0 + w - 2, y0 + h - 13 };
		each_dot(a->m, a->roms.maincpu, pose_def[pk[seat].ch][0], fb_dot, &d);
		snprintf(line, sizeof(line), "%.10s", s->name);
		overlay_text(fb, M92_SCREEN_W, M92_SCREEN_H, x0 + (w - 6 * (int)strlen(line)) / 2, y0 + h - 11, line, 0xffffff);
		if (pk[seat].state == PK_OPEN && ((m->frame_number >> 3) & 3)) {
			overlay_text(fb, M92_SCREEN_W, M92_SCREEN_H, x0 + 3, y0 + h / 2, "<", 0xf8c850);
			overlay_text(fb, M92_SCREEN_W, M92_SCREEN_H, x0 + w - 9, y0 + h / 2, ">", 0xf8c850);
		}
	}
}
