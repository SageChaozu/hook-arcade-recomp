/* theme.h - the title screen's music: a title theme written for this port,
 * inspired by the stage 1 boss tune, played by the game's own sound chips with
 * instruments read from the ROM set at run time (see theme.c) */
#ifndef HOOK_THEME_H
#define HOOK_THEME_H
#include <stdint.h>
#include <stdbool.h>

struct App;
struct M92;

/* the commands the game gives the sound board at power-on, then a tune (-1: none) */
void theme_jukebox_frame(struct M92 *m, int frame, int tune);

/* every write the sound CPU makes to the YM2151 (chip 0: register, data) and
 * the GA20 (chip 1), timed in YM2151 samples from the start */
typedef struct ChipEv { uint32_t t; uint8_t chip, reg, data, pad; } ChipEv;
typedef struct ChipLog { ChipEv *ev; int n, cap; uint32_t rate; } ChipLog;
bool chip_capture_begin(struct App *a, int tune, int seconds, ChipLog *out);
bool chip_capture_step(struct App *a, int frames);   /* true when done */
bool chip_capturing(void);
void chip_capture_abort(struct App *a);

/* the title music: from title_music_cache.bin, or made a little each frame
 * (the board plays a little of three tunes, then the piece is rendered) and handed to
 * music.c. True while there is more to do */
bool title_music_update(struct App *a);
bool title_music_step(struct App *a, double seconds);   /* the same, with a time allowed */
bool title_music_done(const struct App *a);             /* made (or found in title_music_cache.bin), or cannot be */
float title_music_progress(const struct App *a);        /* 0-1 */
void title_music_abort(struct App *a);   /* the game is starting: the board is wanted */
int title_music_wav(struct App *a, const char *path);

/* game_sounds.c: Menu Style Retro's music and menu sounds, the game's own, from its sound board (kept in
 * game_sound_cache.bin); a little at a time, true while there is more to do */
bool game_sounds_step(struct App *a, double seconds);
bool game_sounds_done(const struct App *a);
bool game_sounds_busy(void);
float game_sounds_progress(const struct App *a);
void game_sounds_abort(struct App *a);   /* the game is starting: the board is wanted */

/* the chickens' cluck, squawk and crow, out of the ROM set's samples, for the menus */
void chicken_sounds_update(struct App *a);

#endif
