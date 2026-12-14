/* ra.h - RetroAchievements (rcheevos' rc_client), in casual mode only, in Arcade games chosen With Achievements */
#ifndef HOOK_RA_H
#define HOOK_RA_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <SDL.h>

struct App;
struct UiCanvas;
struct SDL_Renderer;

void ra_init(struct App *a);            /* at start-up (the window, not headless runs): logs in with the kept token */
void ra_shutdown(void);
void ra_update(struct App *a);          /* once a display frame: the server's answers, and the client kept alive while paused */
void ra_frame(struct App *a);           /* after each frame of the game: the achievements checked against its memory */
void ra_reset(struct App *a);           /* the game was reset (or a new one started) */

/* the account (the launcher's RetroAchievements page) */
void ra_login(struct App *a, const char *user, const char *password);
void ra_logout(struct App *a);
void ra_enable(struct App *a, bool on);  /* the Achievements switch */
bool ra_logged_in(void);
bool ra_busy(void);                     /* logging in */
const char *ra_status(void);            /* a line about the account: who, points, or why not */

/* the game's set */
bool ra_game_loaded(void);
const char *ra_why_off(const struct App *a);   /* why this game earns none (NULL: it does, or it isn't wanted) */

/* the progress of the achievements, with save states and rewind (casual: both allowed) */
size_t ra_progress_size(void);
bool ra_progress_save(uint8_t *out, size_t n);
void ra_progress_load(const uint8_t *in, size_t n);   /* NULL: none (the state was saved without it) */
void ra_snapshot(const void *key);      /* kept beside a state buffer (the rewind ring) */
void ra_restore(const void *key);

/* the pop-ups (achievement unlocked...) and the corner's challenges and progress: each a small texture of its own, drawn
 * once and moved by the renderer, in the area the menus take (x, y, w, h in the renderer's logical units) */
void ra_overlay_render(struct App *a, struct SDL_Renderer *ren, float x, float y, float w, float h);
bool ra_overlay_busy(void);             /* something to show or waiting to */
void ra_popup_test(struct App *a);      /* an unlock's pop-up as the options make it (nothing is earned) */

/* the Achievements page (the pause menu's and the main menu's): a grid of the set's badges, filtered (All, Earned,
 * Not Earned), the one chosen told about in full */
void ra_list_open(void);                /* the page opened: all of them, the first chosen */
int ra_list_refresh(void);              /* the achievements, read again; returns their number */
int ra_list_rows(void);                 /* their number now (read when the set has loaded) */
int ra_grid_event(struct App *a, const SDL_Event *e);   /* keys, pad and mouse on the page; 1: Back */
void ra_list_draw(struct App *a, struct UiCanvas *c, int sel, double t);

#endif
