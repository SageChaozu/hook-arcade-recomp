/*
 * hires.c - the game's picture at a higher resolution, from the native
 * renderer's planes (each scaled apart, then composed again: nv_upscale).
 *
 * Off is the default: the arcade's own pixels, as in 1992. Sharp Edges
 * smooths the diagonals of the pixel art with the Scale2x family, which
 * only ever repeats colours already there (no new colours, no blur). Soft
 * Edges adds a light blend along the edges it makes.
 *
 * Everything that is drawn over the game's picture at 1x (the frame
 * counter, Practice's panels, the colour choice, Plus's marks) is laid on
 * as blocks wherever it changed a pixel, so all of it keeps working.
 * With widescreen the picture is the renderer's whole width (its margins too).
 *
 * High-res HUD & text: playfield 0 (the game draws only its HUD and its text
 * there) is scaled with the edge filter even when the rest is not, so the
 * scenery and the characters can keep their 1992 pixels with crisp letters.
 */
#include "app.h"
#include "colors.h"
#include "native/nv_video.h"
#include <string.h>

const char *const hires_names[HIRES_COUNT] = { "Off", "Sharp Edges", "Soft Edges" };

#define HI_MAX (NV_MAX_W * 4 * M92_SCREEN_H * 4)
static uint16_t hi_index[HI_MAX];
static uint32_t hi_rgb[HI_MAX], hi_soft[HI_MAX];

/* a 2x2 box blend: flat areas are as they were, edges get a step between their two sides */
static void soften(const uint32_t *src, int w, int h, uint32_t *dst)
{
	for (int y = 0; y < h; y++) {
		const uint32_t *r0 = src + y * w, *r1 = src + (y < h - 1 ? y + 1 : y) * w;
		uint32_t *d = dst + y * w;
		for (int x = 0; x < w; x++) {
			const int x1 = x < w - 1 ? x + 1 : x;
			const uint32_t a = r0[x], b = r0[x1], c = r1[x], e = r1[x1];
			if (a == b && a == c && a == e) { d[x] = a; continue; }
			const uint32_t rb = (a & 0xff00ff) + (b & 0xff00ff) + (c & 0xff00ff) + (e & 0xff00ff);
			const uint32_t g = (a & 0xff00) + (b & 0xff00) + (c & 0xff00) + (e & 0xff00);
			d[x] = (((rb + 0x020002) >> 2) & 0xff00ff) | (((g + 0x0200) >> 2) & 0xff00);
		}
	}
}

const uint32_t *hires_picture(App *a, const uint32_t *shown, int scale, int *w, int *h)
{
	M92 *m = a->m;
	if ((a->cfg.filter == HIRES_OFF && !a->cfg.hires_text) || !m || !m->nv || m->renderer == M92_RENDER_BOARD) return NULL;
	if (scale < 2) scale = 2;
	if (scale > 4) scale = 4;
	const int how = a->cfg.filter == HIRES_OFF ? NV_SCALE_NEAREST : NV_SCALE_EDGES;
	if (!nv_upscale(m->nv, scale, how, a->cfg.hires_text ? NV_SCALE_EDGES : how, hi_index)) return NULL;
	const int PW = m->nv->pw ? m->nv->pw : M92_SCREEN_W;   /* (widescreen: wider, the board's picture in the middle) */
	const int W = PW * scale, H = M92_SCREEN_H * scale;
	/* the palette as this frame shows it, with the players' own colours */
	static uint32_t lut[0x2000];
	memcpy(lut, m->pen_rgb, sizeof(lut));
	colors_lut(lut);
	for (int i = 0; i < W * H; i++) hi_rgb[i] = lut[hi_index[i]];
	uint32_t *pic = hi_rgb;
	if (a->cfg.filter == HIRES_SOFT) { soften(hi_rgb, W, H, hi_soft); pic = hi_soft; }
	if (shown) app_wide_effects(a, pic, scale);
	/* what was drawn over the picture at 1x */
	if (shown)
		for (int y = 0; y < M92_SCREEN_H; y++)
			for (int x = 0; x < M92_SCREEN_W; x++) {
				const int i = y * M92_SCREEN_W + x;
				if (shown[i] == m->frame_rgb[i] && !app_wide_marked(x, y)) continue;
				for (int yy = 0; yy < scale; yy++) {
					uint32_t *d = pic + (y * scale + yy) * W + app_wide_x(a, x, y) * scale;
					for (int xx = 0; xx < scale; xx++) d[xx] = shown[i];
				}
			}
	if (shown) app_wide_boxes(a, pic, scale);
	*w = W;
	*h = H;
	return pic;
}
