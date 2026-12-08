/* art.h - the title screen's pictures, from the ROM set's own attract mode */
#ifndef HOOK_ART_H
#define HOOK_ART_H
#include <stdbool.h>
struct App;
bool art_update(struct App *a, int frames_per_call);   /* true while still taking pictures */
bool art_busy(void);
void art_abort(struct App *a);                          /* the game is starting: stop */
bool art_done(const struct App *a);                     /* made (or found in art_cache.bin), or cannot be */
float art_progress(const struct App *a);                /* 0-1 */
#endif
