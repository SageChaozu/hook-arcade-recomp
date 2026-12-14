/* ng_wide.h - layer 3, the game's own routines for a wider screen (see ng_wide.c) */
#ifndef HOOK_NG_WIDE_H
#define HOOK_NG_WIDE_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* the most dots the arrivals can be moved out by (the native renderer's widest margin, NV_MAX_MARGIN) */
#define NG_WIDE_MOST 56

/* The game's lists of arrivals (who comes into each scene, where, and when the screen has scrolled how far),
 * in `program` (a copy of the main CPU's program, 1 MB as the bus sees it): everyone the game brings in from
 * beyond the screen's edges is moved `shift` dots further out (0-NG_WIDE_MOST), out of sight of a screen that
 * many dots wider to each side. Returns how many were moved, or -1 if the lists were not found (the program
 * is then left as it was). */
int ng_wide_arrivals(uint8_t *program, int shift);

struct M92;

/* Everyone else who comes in from beyond the edges (what bosses bring or throw in, the players coming back in, what
 * later scenes have): on each actor's first run (a hook where the actors' script player begins, `actor_entry`, a
 * linear address), one that is not a player and starts within `shift` dots outside the arcade's
 * screen is moved `shift` dots further out (no further than X 32-480: see ng_wide.c). The actor's byte 0xFF (never
 * used by the game, cleared when it is made) says its first run is done: it is saved with the game. shift 0 takes the
 * hook away. */
void ng_wide_hook(struct M92 *m, uint32_t actor_entry, int shift);

struct NvVideo;

/* Scenery the arcade's screen never showed but a wider one does, mended for the frame to come (v->patch; nothing in the
 * game changes). Stage 1's first scene begins with a booth left of the screen whose star sign is cut in half by the next
 * booth: its half is painted over with the planks beside it. */
void ng_wide_scenery(const struct M92 *m, struct NvVideo *v);

/* the scenes' ends (ng_edges_data.c, made by tools/edges.py from tools/edges/scene_NN.json), by scene and playfield 1, 2 */
#define NG_SCENES 15
typedef struct NgSceneEdge {
	int left, right, start, end, lper, rper, by_camera;
	const struct NvMargin *lmap, *rmap;
	int shift_from;                 /* a foreground thing at the end pushed out to the picture's edge (NvEdge.shift_*) */
	const struct NvMargin *shift_fill;
	int shift_align;
	int inner;
} NgSceneEdge;
extern const NgSceneEdge ng_scene_edges[NG_SCENES][2];

#ifdef __cplusplus
}
#endif
#endif
