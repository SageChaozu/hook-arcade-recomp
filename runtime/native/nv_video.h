/*
 * nv_video.h - the native video renderer (hook-native, layer 1).
 *
 * The board's renderer (m92_video.c) imitates the GA21/GA22 chips: it draws
 * line ranges into one bitmap at the moments the chips would, with MAME's
 * priority bitmap. This one draws a whole frame at once from a description
 * of it: the video chips' state, captured band by band as the frame was
 * shown. A band is a run of lines over which that state held (the game
 * changes scroll and playfields at its raster interrupt). The renderer is a
 * pure function of the description, so it can run at any moment, again, on
 * another thread, at another size, or on a GPU.
 *
 * It draws planes and then composes them, in the way a GPU would:
 *   - a plane for each playfield: its pens where it is drawn, and which of
 *     them are "front" pens (sprites marked to go behind playfields are
 *     hidden where any playfield has a front pen);
 *   - the sprite plane: the sprite list in order, the first sprite at a
 *     pixel keeping it (as on the board, the list's first is on top), and
 *     whether that sprite goes behind the front pens.
 * At 1x the picture is exactly the board renderer's (tested by the
 * renderer comparison, --renderer compare). Because the planes are kept
 * apart, they can be scaled up apart (nv_upscale): an edge filter then sees
 * a sprite's own outline against transparency, not against whatever was
 * behind it, and the planes are composed again at the higher resolution.
 */
#ifndef HOOK_NV_VIDEO_H
#define HOOK_NV_VIDEO_H

#include <stdint.h>
#include "../m92/m92.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NV_MAX_BANDS 16

/* the video chips' registers, as one band saw them */
typedef struct NvRegs {
	uint16_t pf_vram_base[3];
	uint16_t pf_control[3][4];
	uint16_t pf_master_control[3];
	uint16_t videocontrol;
	uint32_t layer_mask;            /* the frontend's debug mask: bits 0-2 playfields, 3 sprites */
} NvRegs;

/* widescreen: scenery the arcade's screen never showed, mended where the left margin shows it (the near playfield, 1): in the
 * board's x [bx, bx + width) (and under 0), each tile whose code is one of `codes` is drawn instead from the dots
 * [donor_bx, donor_bx + donor_w) of the same row, over and over (ng_wide_scenery says what and where) */
typedef struct NvPatch {
	int bx, width, donor_bx, donor_w;   /* bx NV_NO_PATCH: none */
	int ncodes;
	uint16_t codes[16];
} NvPatch;

/* widescreen: a scene's end drawn as laid out by hand (tools/edges.py, from tools/edges/*.json): its columns of tiles going
 * outward from the edge (column 0 next to it), by the playfield's rows of tiles [row0, row0 + nrows). A cell is a tile of the
 * game's (code 0-0x7fff, with its attributes as the playfield's own: palette 0-0x7f, 0x80/0x100 priority, 0x200 flip x,
 * 0x400 flip y), a tile drawn for it (NV_CELL_CUSTOM + i: `custom[i]`, 64 pens), nothing (NV_CELL_CLEAR), or the scene's
 * edge again (NV_CELL_REPEAT; also any place outside the grid) */
#define NV_CELL_CUSTOM 0x8000u
#define NV_CELL_CLEAR 0xfffeu
#define NV_CELL_REPEAT 0xffffu
typedef struct NvCell { uint16_t code, attr; } NvCell;
typedef struct NvMargin {
	int ncols, row0, nrows;
	const NvCell *cells;            /* [col * nrows + row - row0] */
	const uint8_t (*custom)[64];
} NvMargin;

/* widescreen: where a scrolling playfield's scene begins and ends, as its x scroll register reads (pf_control[layer][2]) with
 * the scene's start at the screen's left edge and its end at the right edge. The margins beyond them show whatever the
 * playfield held there (columns left over, or of another scene): the renderer draws them instead from the scene's own edge,
 * its `period` dots next to it over and over (ng_wide_scenery says, scene by scene) */
typedef struct NvEdge {
	int left, right;                /* mend beyond the start / the end */
	int start, end;                 /* the register then */
	int lper, rper;                 /* dots repeated at each end (a multiple of 8 keeps whole tiles) */
	int by_camera;                  /* with row scroll (each row its own register): the register taken as `camera` instead, the rows
	                                 * moving with it give or take a dot (without: rows scrolled each their own way are left alone) */
	int camera;
	const NvMargin *lmap, *rmap;    /* the ends as laid out (or NULL: the edge's dots repeated) */
	/* a foreground thing at the scene's end pushed out to the picture's edge (in the wide picture only; the board's 320, as
	 * nv_render gives them, stay as they were): the playfield from the scene's x `shift_from` (dots from its start) on drawn
	 * `margin` dots further right, the gap left drawn from `shift_fill` (its columns from shift_from, rows as NvMargin's) */
	int shift_from;
	const NvMargin *shift_fill;     /* NULL: none */
	int inner;                      /* the ends may lie inside the board's 320 (where something the push moved used to hide them):
	                                 * that playfield drawn again for the wide picture alone, as for a push */
	int shift_align;                /* the push: the margin rounded up to a multiple of this (what lies under it repeats so), or as is */
} NvEdge;

typedef struct NvBand {
	int16_t y0, y1;                 /* bitmap rows [y0, y1) within M92_VIS_Y0..M92_VIS_Y1 */
	uint8_t vram, sprites;          /* which snapshots it read */
	NvRegs r;
} NvBand;

/* one frame, as data */
typedef struct NvFrame {
	int nbands, nvram, nsprites;
	NvBand band[NV_MAX_BANDS];
	uint8_t vram[NV_MAX_BANDS][0x10000];
	uint16_t sprites[NV_MAX_BANDS][0x400];   /* the sprite list (buffered sprite RAM) */
} NvFrame;

/* widescreen: the planes drawn wider than the board's 320, the same playfields and sprite list seen further to each
 * side (the board's picture in the middle) */
#define NV_MAX_W 432
#define NV_MAX_MARGIN ((NV_MAX_W - M92_SCREEN_W) / 2)
#define NV_HUD_ROWS 40              /* the players' panels, at the top */
#define NV_NO_PATCH (-100000)
#define NV_HUD_BOTTOM 16            /* the time bar and the credits, at the bottom */

/* The planes, as last drawn (NvVideo.pw x M92_SCREEN_H). Each pixel is a key: the palette index (bits 0-12) and
 * what it is (bits 13-14); 0 is "nothing here". */
#define NV_INDEX 0x1fff
#define NV_PART_FIRST 0x1000
#define NV_PART_END 0x1800
#define NV_PART_INDEX(set, part) (NV_PART_FIRST + ((set) - 32) * 64 + (part) * 16)
#define NV_PF_BACK (1u << 13)       /* playfields: a pen drawn */
#define NV_PF_FRONT (2u << 13)      /* ... drawn, and in front of sprites that go behind */
#define NV_SPR_SET (1u << 13)       /* sprites: a pen drawn */
#define NV_SPR_BEHIND (2u << 13)    /* ... and it goes behind the playfields' front pens */
#define NV_PLANES 4                 /* playfields 0-2, then the sprites */
typedef struct NvPlanes {
	uint16_t key[NV_PLANES][NV_MAX_W * M92_SCREEN_H];
	int valid;                      /* drawn at least once */
} NvPlanes;

/* how nv_upscale scales the planes */
enum {
	NV_SCALE_NEAREST,               /* each pixel a block: the arcade's picture, larger */
	NV_SCALE_EDGES,                 /* Scale2x / Scale3x / Scale4x on each plane: diagonals made smooth, with no new colours */
};
struct NvHires;

typedef struct NvVideo {
	NvFrame frame;                  /* being captured; after m92_finish_frame, the frame last shown */
	NvPlanes planes;
	uint16_t compare_index[M92_SCREEN_W * M92_SCREEN_H];
	/* the renderer comparison (M92_RENDER_COMPARE) */
	uint64_t frames_compared, frames_differing, first_differing;
	uint32_t worst_pixels;          /* the most pixels that differed in a frame */
	uint32_t most_bands;            /* the most bands a frame compared had */
	struct NvHires *hi;             /* nv_upscale's buffers */
	/* widescreen */
	int margin;                     /* dots drawn to each side of the board's picture (0-NV_MAX_MARGIN; 0: off) */
	int pw;                         /* the planes' width as last drawn: 320 + 2 * margin */
	int hud_spread;                 /* widescreen: the HUD (playfield 0's first NV_HUD_ROWS and last NV_HUD_BOTTOM rows) spread to the edges, in the planes
	                                 * and wide_index only (the frontend says when: a stage being played) */
	NvPatch patch;                  /* scenery mended in the left margin (the frontend sets it each frame) */
	/* sprites of palette sets 32-63 whose tiles have parts (the frontend's: players in colours of their own, each part of the
	 * figure in sixteen of its own): a dot of a part drawn from one of those sets (bit = set - 32) is given the palette
	 * index NV_PART_INDEX(set, part) + pen, of the palette's upper half, which the game never uses. NULL: as the board */
	const uint8_t *const *parts;    /* by tile: 256 parts (0-3), or NULL for a tile of part 0 alone */
	uint32_t part_sets;
	NvEdge edge[3];                 /* the scene's ends, by playfield (the frontend sets them each frame; 1 and 2 only) */
	int drawn_bands;                /* the bands of the frame last drawn (still in `frame` until the next capture) */
	uint16_t wide_index[NV_MAX_W * M92_SCREEN_H];   /* the frame, pw wide (when margin > 0) */
} NvVideo;

NvVideo *nv_create(void);
void nv_destroy(NvVideo *v);
/* a new frame: no bands yet */
void nv_frame_begin(NvVideo *v);
/* rows [y0, y1) were shown with the board's video state as it is now */
void nv_capture(NvVideo *v, const M92 *m, int y0, int y1);
/* the frame captured, drawn: 320 x 240 palette indexes (into the board's palette); with a margin, the whole of it
 * (pw x 240) also in wide_index */
void nv_render(NvVideo *v, M92 *m, uint16_t *out_index);
/* the frame last rendered, at `scale` times the size (2-4): (pw * scale) x (240 * scale) palette indexes.
 * Returns 0 if there is no frame yet or no memory for it */
/* (`hud_how`: how playfield 0 is scaled, the HUD and the text: it can be smoothed where the rest is not) */
int nv_upscale(NvVideo *v, int scale, int how, int hud_how, uint16_t *out_index);

#ifdef __cplusplus
}
#endif
#endif
