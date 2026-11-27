/*
 * ui.h - the frontend's high-resolution look: a 1280x960 canvas drawn over
 * (or instead of) the game picture, with real fonts, panels, buttons, an
 * animated title scene and original music.
 */
#ifndef HOOK_UI_H
#define HOOK_UI_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define UI_W 1280
#define UI_H 960

typedef struct UiCanvas {
	uint32_t *px;     /* 0xAARRGGBB, straight alpha */
	int w, h;
} UiCanvas;

enum { FONT_TITLE, FONT_FANCY, FONT_TEXT, FONT_TEXT_BOLD, FONT_ARCADE, FONT_COUNT };

/* colours */
#define UI_RGBA(r, g, b, a) (((uint32_t)(a) << 24) | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))
#define UI_GOLD UI_RGBA(240, 200, 110, 255)
#define UI_CREAM UI_RGBA(250, 240, 215, 255)
#define UI_DIM UI_RGBA(170, 165, 185, 255)
#define UI_RED UI_RGBA(255, 120, 110, 255)
#define UI_GREEN UI_RGBA(140, 230, 150, 255)
#define UI_CYAN UI_RGBA(130, 210, 255, 255)

/* gfx.c */
bool ui_init(const char *base_dir);
bool ui_find_asset(const char *name, char *out, size_t n);   /* assets/<name> beside the program */
UiCanvas *ui_canvas(void);
void ui_clear(UiCanvas *c, uint32_t argb);
void ui_blend(UiCanvas *c, int x, int y, uint32_t argb);
void ui_fill_rect(UiCanvas *c, int x, int y, int w, int h, uint32_t argb);
void ui_vgradient(UiCanvas *c, int x, int y, int w, int h, uint32_t top, uint32_t bottom);
void ui_round_rect(UiCanvas *c, int x, int y, int w, int h, int r, uint32_t fill_top, uint32_t fill_bottom,
	uint32_t border, int border_w);
void ui_glow_rect(UiCanvas *c, int x, int y, int w, int h, int r, int spread, uint32_t argb);
void ui_disc(UiCanvas *c, float cx, float cy, float r, uint32_t argb);         /* anti-aliased */
void ui_glow(UiCanvas *c, float cx, float cy, float r, uint32_t argb);         /* soft radial glow */
void ui_line(UiCanvas *c, float x0, float y0, float x1, float y1, float width, uint32_t argb);
void ui_dim(UiCanvas *c, int alpha);                                          /* darken everything */
int ui_text(UiCanvas *c, int font, float size, int x, int y, const char *s, uint32_t argb);   /* returns width */
int ui_text_ex(UiCanvas *c, int font, float size, int x, int y, const char *s, uint32_t top, uint32_t bottom,
	uint32_t outline, int outline_w, uint32_t shadow);
int ui_text_width(int font, float size, const char *s);
void ui_text_center(UiCanvas *c, int font, float size, int cx, int y, const char *s, uint32_t argb);
int ui_wrap(UiCanvas *c, int font, float size, int x, int y, int width, const char *s, uint32_t argb);   /* returns y after */
bool ui_image_load(const char *path, UiCanvas *out);   /* any PNG/JPG, scaled later */
void ui_image_cover(UiCanvas *dst, const UiCanvas *img);   /* scale to cover the canvas */

/* the game's own pictures (art.c takes them from the ROM set): they replace the drawn scene */
#define ART_BGS 4
#define ART_PORTRAITS 5
#define ART_CHICKENS 3
#define ART_POSES 7         /* the chickens' standing and pecking (3) and running (4) pictures */
#define ART_BUTCHERS 2      /* the Butcher standing, and jumping */
typedef struct UiArt {
	UiCanvas bg[ART_BGS];              /* stages, 320x240, opaque */
	UiCanvas logo, hook;               /* cut out (alpha 0 where clear); the hook with its cup and lace cuff, point to the right */
	UiCanvas map;                      /* the game's map of Neverland, 320x240, opaque */
	UiCanvas logo_shadow;              /* the logo's soft shadow, 8 px larger all round */
	UiCanvas chicken[ART_CHICKENS];    /* the Butcher's chickens, 32x32, facing right, three steps */
	UiCanvas portrait[ART_PORTRAITS];  /* Peter Pan, Rufio, Ace, Pockets, Thudbutt */
	UiCanvas pose[ART_POSES];          /* the chickens, 32x32, facing right: 3 standing, 4 running */
	UiCanvas butcher[ART_BUTCHERS];    /* the stage 1 boss, as the game draws him: standing (facing right), jumping */
} UiArt;
void ui_set_art(const UiArt *art);     /* NULL: back to the drawn scene */
const UiArt *ui_get_art(void);
/* an image scaled by `scale` with its top-left at (x, y); smooth: bilinear, else sharp pixels */
void ui_blit_scaled(UiCanvas *dst, const UiCanvas *img, float x, float y, float scale, int alpha, bool smooth);

/* scene.c: the animated title backdrop (the game's stages, or a drawn night, or assets/title.png) */
void ui_scene_draw(UiCanvas *c, double t, int darken);

/* widgets.c */
#define UI_MAX_ITEMS 24
typedef struct UiItem {
	const char *label;
	const char *value;    /* NULL: a plain button; else shown at the right, with arrows when chosen */
	bool enabled;
} UiItem;
void ui_button(UiCanvas *c, int x, int y, int w, int h, const char *label, const char *value, bool selected,
	bool enabled, double t);
void ui_menu(UiCanvas *c, int x, int y, int w, int item_h, int gap, const UiItem *items, int n, int sel, double t);
int ui_hit(int x, int y);              /* the item of the last ui_menu under a point, or -1 */
int ui_hit_side(int x, int index);     /* a value's arrows: -1 left, +1 right, 0 the button */
void ui_hits_clear(void);
void ui_panel(UiCanvas *c, int x, int y, int w, int h);
void ui_page_title(UiCanvas *c, const char *title, double t);
void ui_hook_icon(UiCanvas *c, float x, float y, float s, double t, uint32_t argb);
void ui_logo(UiCanvas *c, int cx, int y, float size, double t);
void ui_footer(UiCanvas *c, const char *text);
void ui_toast(UiCanvas *c, const char *text, uint32_t argb);
void ui_chickens(UiCanvas *c, double t);   /* now and then the chickens get loose */
void ui_triangle(UiCanvas *c, float x, float y, float size, int dir, uint32_t argb);   /* dir -1 points left, +1 right */
/* button prompts along the bottom: "A:Select|B:Back|Y:Copy" with round pad badges */
void ui_prompts(UiCanvas *c, const char *spec);
void ui_band(UiCanvas *c, int x, int y, int w, int h, uint32_t argb);   /* a soft dark band, fading at the ends */
void ui_prompts_right(UiCanvas *c, const char *spec, int alpha);   /* the same, small, in the bottom right corner */

/* intro.c: the title's arrival: the game's map of Neverland, slashed and stabbed by the hook, burns away */
bool intro_draw(UiCanvas *c, double now, void (*draw_page)(void *ctx, UiCanvas *c, double t), void *ctx);   /* true while it plays */
bool intro_running(void);
void intro_skip(void);
void intro_hook_draw(UiCanvas *c, const UiCanvas *hook, double t);   /* the hook at rest in its corner */
/* a picture scaled, turned (degrees, anticlockwise) and maybe mirrored, centred on (cx, cy) */
void ui_blit_xform(UiCanvas *dst, const UiCanvas *src, float cx, float cy, float scx, float scy, float rot, bool flip, int alpha);

/* dance.c: the title screen's secret, the Chicken Crew's dance (the logo clicked three times) */
bool dance_available(void);        /* the pictures it needs are there */
void dance_start(double now);
void dance_stop(double now);       /* back to the menus */
bool dance_active(void);           /* it has the input (going in, or dancing) */
bool dance_showing(void);          /* it is on the screen (or going) */
/* the frame: the dance, with the menus (drawn by draw_menu) going or coming back;
 * latency: seconds between the music made and the music heard */
void dance_draw(UiCanvas *c, double now, double latency, void (*draw_menu)(void *ctx, UiCanvas *c, double t), void *ctx);

/* music.c: original music for the menus, and menu sounds (mono, at the device's rate) */
void music_init(const char *base_dir, int rate);
void music_set_playing(bool on);          /* fades in or out */
void music_start_now(void);               /* from the start at full volume (recording) */
/* the chicken dance: the title theme from its start, once through, a moment's
 * pause (its ending: a crash, a timpani, the crow) and again; the time into
 * that (seconds; -1 without the title theme, when the dance keeps its own time) */
void music_dance(bool on);
double music_dance_time(void);
double music_dance_length(void);   /* the theme once through and the pause, seconds */
void music_mix(float *mono, int frames, float music_volume, float sfx_volume);   /* adds into the buffer */
bool music_render_wav(const char *path, int seconds);
/* the remix of the stage 1 boss tune (theme.c renders it with the game's own
 * sound chips and hands it over); music_use_remix chooses it or the jig, fading over */
bool music_set_remix(const int16_t *pcm, int n, int loop_from, int rate);
bool music_has_remix(void);
void music_use_remix(bool on);
bool music_is_remix(void);
double music_remix_time(void);   /* seconds into the title theme while it plays, else -1 */
void sfx_move(void);
void sfx_select(void);
void sfx_back(void);
void sfx_cluck(float pitch);   /* a few clucks (more of them, and a squawk, the higher the number) */
void sfx_crow(void);           /* the rooster's cock-a-doodle-doo */
/* the chickens' own voices, from the ROM set's samples (theme.c); played instead of the made-up ones */
enum { CHICK_CLUCK, CHICK_SQUAWK, CHICK_CROW, CHICK_CRASH, CHICK_TIMPANI, CHICK_KICK, CHICK_SOUNDS };
void music_set_sample(int id, const int16_t *pcm, int n, int rate);

#endif
