/* foe_bar.h - the Enemy Health display: the enemy each player hit last, its portrait and life bar under that player's
 * panel (in the manner of the beat-'em-ups of the day). Drawn over the picture only: the game knows nothing of it. */
#ifndef HOOK_FOE_BAR_H
#define HOOK_FOE_BAR_H
#include <stdint.h>
struct App;
/* the enemies' health, looked at once a game frame (or less often: what changed since is taken as one hit) */
void foe_bar_track(struct App *a);
/* each player's display, over the board's picture fb (320x240); the dots drawn are marked in hud (320x240, may be NULL):
 * they go with their player's half of the HUD when it is spread to the edges */
void foe_bar_draw(struct App *a, uint32_t *fb, uint8_t *hud);
void foe_bar_reset(void);
void foe_bar_sheet(const char *path);   /* debug: the enemies whose portraits were made, whole (HOOK_FOE_SHEET) */
/* where the game shows player p's own health bar in fb (its left end), or -1: not shown (the map between stages, a fade) */
int hud_place(const uint32_t *fb, int p);
#endif
