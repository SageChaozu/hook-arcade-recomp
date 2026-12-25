/*
 * m92_video.c - Irem M92 video: three playfields (512x512 or 1024x512,
 * rowscroll, three tile priority groups) and the sprite list, drawn line
 * range by line range so raster effects land where they do on the board.
 *
 * Follows MAME's m92_v.cpp (BSD-3-Clause, Bryan McPhail) and the generic
 * tilemap / drawgfx semantics it relies on: the per-layer scroll offsets
 * (dx = 2 * layer, dy = -128), the transparency masks of each group in the
 * front (LAYER0) and back (LAYER1) halves, the priority bitmap, and
 * prio_transpen's marking of every sprite pixel drawn or hidden.
 */
#include "m92.h"
#include "../native/nv_video.h"
#include <stdlib.h>
#include <string.h>

/* pre-decoded graphics, one pen per byte */
static uint8_t *tile_pix;     /* 0x8000 tiles x 64 */
static uint8_t *sprite_pix;   /* 0x8000 sprites x 256 */
static const uint8_t *decoded_from;

static void decode_gfx(M92 *m)
{
	if (decoded_from == m->gfx1)
		return;
	if (!tile_pix) tile_pix = (uint8_t *)malloc(0x8000 * 64);
	if (!sprite_pix) sprite_pix = (uint8_t *)malloc(0x8000 * 256);
	/* charlayout: 8x8, planes at 3/4, 2/4, 1/4, 0/4 of the region (plane 0 = MSB) */
	const unsigned q1 = 0x40000;
	for (unsigned c = 0; c < 0x8000; c++) {
		for (unsigned y = 0; y < 8; y++) {
			unsigned off = c * 8 + y;
			uint8_t b3 = m->gfx1[3 * q1 + off], b2 = m->gfx1[2 * q1 + off], b1 = m->gfx1[q1 + off], b0 = m->gfx1[off];
			for (unsigned x = 0; x < 8; x++) {
				unsigned bit = 7 - x;
				tile_pix[c * 64 + y * 8 + x] = (uint8_t)((((b3 >> bit) & 1) << 3) | (((b2 >> bit) & 1) << 2) |
					(((b1 >> bit) & 1) << 1) | ((b0 >> bit) & 1));
			}
		}
	}
	/* spritelayout: 16x16, x 0-7 in the row's byte, x 8-15 sixteen bytes later */
	const unsigned q2 = 0x100000;
	for (unsigned c = 0; c < 0x8000; c++) {
		for (unsigned y = 0; y < 16; y++) {
			for (unsigned half = 0; half < 2; half++) {
				unsigned off = c * 32 + y + half * 16;
				uint8_t b3 = m->gfx2[3 * q2 + off], b2 = m->gfx2[2 * q2 + off], b1 = m->gfx2[q2 + off], b0 = m->gfx2[off];
				for (unsigned x = 0; x < 8; x++) {
					unsigned bit = 7 - x;
					sprite_pix[c * 256 + y * 16 + half * 8 + x] = (uint8_t)((((b3 >> bit) & 1) << 3) |
						(((b2 >> bit) & 1) << 2) | (((b1 >> bit) & 1) << 1) | ((b0 >> bit) & 1));
				}
			}
		}
	}
	decoded_from = m->gfx1;
}

static inline uint8_t pal5(unsigned v) { return (uint8_t)((v << 3) | (v >> 2)); }

void m92_palette_write(M92 *m, unsigned offset, uint16_t data, uint16_t mask)
{
	offset &= 0x1fff;
	uint16_t v = (uint16_t)((m->palette[offset] & ~mask) | (data & mask));
	m->palette[offset] = v;
	m->pen_rgb[offset] = ((uint32_t)pal5(v & 0x1f) << 16) | ((uint32_t)pal5((v >> 5) & 0x1f) << 8) | pal5((v >> 10) & 0x1f);
}

const uint8_t *m92_sprite_tile(M92 *m, unsigned code)
{
	decode_gfx(m);
	return &sprite_pix[(code & 0x7fff) * 256];
}

void m92_sprite_tile_put(M92 *m, unsigned code, const uint8_t *pens)
{
	decode_gfx(m);
	memcpy(&sprite_pix[(code & 0x7fff) * 256], pens, 256);
}

/* the ROM set's graphics changed (another set was loaded into the same buffers) */
const uint8_t *m92_tile(M92 *m, unsigned code)
{
	decode_gfx(m);
	return &tile_pix[(code & 0x7fff) * 64];
}

void m92_tile_put(M92 *m, unsigned code, const uint8_t *pens)
{
	decode_gfx(m);
	memcpy(&tile_pix[(code & 0x7fff) * 64], pens, 64);
}

void m92_video_invalidate_gfx(void) { decoded_from = NULL; }

/* one sprite (numcols x numrows tiles of 16x16, as the sprite list lays them out)
 * into 0xAARRGGBB with the palette as it is now; pen 0 is clear */
void m92_sprite_image(M92 *m, unsigned code, int numcols, int numrows, int flipx, unsigned color, uint32_t *out)
{
	decode_gfx(m);   /* once: the graphics, one pen a byte */
	const int w = 16 * numcols;
	for (int col = 0; col < numcols; col++)
		for (int row = 0; row < numrows; row++) {
			const uint8_t *gfx = &sprite_pix[((code + 8u * col + row) & 0x7fff) * 256];
			int dc = flipx ? numcols - 1 - col : col;
			for (int yy = 0; yy < 16; yy++)
				for (int xx = 0; xx < 16; xx++) {
					uint8_t pen = gfx[yy * 16 + (flipx ? 15 - xx : xx)];
					out[(row * 16 + yy) * w + dc * 16 + xx] = pen ? (m->pen_rgb[((color << 4) + pen) & 0x1fff] | 0xff000000u) : 0;
				}
		}
}

void m92_video_reset(M92 *m)
{
	decode_gfx(m);
	for (unsigned i = 0; i < 0x2000; i++)
		m92_palette_write(m, i, 0, 0xffff);
	memset(m->frame_index, 0, sizeof(m->frame_index));
	memset(m->frame_rgb, 0, sizeof(m->frame_rgb));
	m->last_rendered_line = 0;
	if (m->nv) nv_frame_begin(m->nv);
}

static inline uint16_t vram_w(const M92 *m, unsigned word)
{
	word &= 0x7fff;
	return (uint16_t)(m->vram[word * 2] | (m->vram[word * 2 + 1] << 8));
}

/* transparency masks: pens set are transparent */
static const uint16_t fg_mask[3] = { 0xffff, 0x00ff, 0x0001 };
static const uint16_t bg_mask_l01[3] = { 0x0001, 0xff01, 0xffff };
static const uint16_t bg_mask_l2[3] = { 0x0000, 0xff00, 0xfffe };

/* one playfield over bitmap row y, columns [M92_VIS_X0, M92_VIS_X1); front = LAYER0 pass */
static void draw_layer_row(M92 *m, int layer, int y, int front)
{
	uint16_t ctl = m->pf_master_control[layer];
	if (ctl & 0x10)
		return;   /* disabled */
	const int wide = (ctl & 0x04) != 0;
	const int width = wide ? 1024 : 512;
	const int cols = wide ? 128 : 64;
	const int dx = wide ? (2 * layer - 256) : (2 * layer);
	const int dy = -128;
	const uint16_t base = m->pf_vram_base[layer];
	const uint16_t *transmask = front ? fg_mask : (layer == 2 ? bg_mask_l2 : bg_mask_l01);
	const uint8_t pri_value = front ? 1 : 0;

	/* effective scroll values (MAME effective_colscroll / effective_rowscroll) */
	int yscroll = dy - (int)m->pf_control[layer][0];
	yscroll = ((yscroll % 512) + 512) % 512;
	int ty = ((y - yscroll) % 512 + 512) % 512;
	int rs;
	if (ctl & 0x40)
		rs = vram_w(m, (0xf400 + 0x400 * layer) / 2 + ty);
	else
		rs = m->pf_control[layer][2];
	int xscroll = dx - rs;
	xscroll = ((xscroll % width) + width) % width;

	const int row = ty >> 3, py = ty & 7;
	const uint16_t vcol = (uint16_t)((m->videocontrol >> 7) & 0x180);
	uint16_t *dst = &m->frame_index[(y - M92_VIS_Y0) * M92_SCREEN_W];
	uint8_t *pri = &m->pri_bitmap[(y - M92_VIS_Y0) * M92_SCREEN_W];
	for (int sx = M92_VIS_X0; sx < M92_VIS_X1; ) {
		int tx = ((sx - xscroll) % width + width) % width;
		int col = tx >> 3, px = tx & 7;
		unsigned ti = (unsigned)(row * cols + col);
		unsigned w0 = 2 * ti + base;
		uint16_t attrib = vram_w(m, w0 + 1);
		unsigned tile = (vram_w(m, w0) + ((attrib & 0x8000u) << 1)) & 0x7fff;
		unsigned color = ((attrib & 0x7f) | vcol) << 4;
		int flipx = (attrib >> 9) & 1, flipy = (attrib >> 10) & 1;
		int group = (attrib & 0x100) ? 2 : ((attrib & 0x80) ? 1 : 0);
		uint16_t tmask = transmask[group];
		const uint8_t *src = &tile_pix[tile * 64 + (flipy ? 7 - py : py) * 8];
		/* draw up to the end of this tile */
		int n = 8 - px;
		if (sx + n > M92_VIS_X1) n = M92_VIS_X1 - sx;
		if (tmask != 0xffff) {
			for (int k = 0; k < n; k++) {
				int x = px + k;
				uint8_t pen = src[flipx ? 7 - x : x];
				if (!((tmask >> pen) & 1)) {
					int o = sx + k - M92_VIS_X0;
					dst[o] = (uint16_t)(color + pen);
					pri[o] |= pri_value;
				}
			}
		}
		sx += n;
	}
}

static void draw_sprite_tile(M92 *m, unsigned code, unsigned color, int flipx, int flipy, int sx, int sy,
	int pmask, int y0, int y1)
{
	const uint8_t *gfx = &sprite_pix[(code & 0x7fff) * 256];
	/* MAME's prio_transpen: "high bit of the mask is implicitly on", so a
	 * sprite never covers one drawn before it (the list's first is on top) */
	pmask |= (int)(1u << 31);
	for (int yy = 0; yy < 16; yy++) {
		int y = sy + yy;
		if (y < y0 || y >= y1) continue;
		const uint8_t *src = &gfx[(flipy ? 15 - yy : yy) * 16];
		uint16_t *dst = &m->frame_index[(y - M92_VIS_Y0) * M92_SCREEN_W];
		uint8_t *pri = &m->pri_bitmap[(y - M92_VIS_Y0) * M92_SCREEN_W];
		for (int xx = 0; xx < 16; xx++) {
			int x = sx + xx;
			if (x < M92_VIS_X0 || x >= M92_VIS_X1) continue;
			uint8_t pen = src[flipx ? 15 - xx : xx];
			if (pen == 0) continue;
			int o = x - M92_VIS_X0;
			if (((1u << (pri[o] & 0x1f)) & (unsigned)pmask) == 0)
				dst[o] = (uint16_t)(color + pen);
			pri[o] = 31;
		}
	}
}

static void draw_sprites(M92 *m, int y0, int y1)
{
	const uint16_t *source = m->spriteram_buffer;
	const int pri_enabled = (m->videocontrol >> 13) & 1;
	const unsigned cmask = pri_enabled ? 0x7f : 0xff;
	const unsigned chigh = ((m->videocontrol >> 15) & 1) ? 0x100 : 0;
	for (int offs = 0; offs < 0x400; ) {
		int x = source[offs + 3] & 0x1ff;
		int y = source[offs + 0] & 0x1ff;
		unsigned code = source[offs + 1];
		unsigned color = ((source[offs + 2] & cmask) | chigh) << 4;
		int pri = pri_enabled ? ((~source[offs + 2] >> 6) & 2) : 2;
		int flipx = (source[offs + 2] >> 8) & 1;
		int flipy = (source[offs + 2] >> 9) & 1;
		int numcols = 1 << ((source[offs + 0] >> 11) & 3);
		int numrows = 1 << ((source[offs + 0] >> 9) & 3);
		offs += 4 * numcols;
		x = (x - 16) & 0x1ff;
		y = 384 - 16 - y;
		if (flipx) x += 16 * (numcols - 1);
		for (int col = 0; col < numcols; col++) {
			int s_ptr = 8 * col;
			if (!flipy) s_ptr += numrows - 1;
			for (int row = 0; row < numrows; row++) {
				draw_sprite_tile(m, code + (unsigned)s_ptr, color, flipx, flipy, x, y - row * 16, pri, y0, y1);
				draw_sprite_tile(m, code + (unsigned)s_ptr, color, flipx, flipy, x - 512, y - row * 16, pri, y0, y1);
				if (flipy) s_ptr++; else s_ptr--;
			}
			if (flipx) x -= 16; else x += 16;
		}
	}
}

/* a whole playfield as it stands, whatever its scroll: 512 rows of 512 (or
 * 1024) pixels, 0xAARRGGBB, clear where the tiles are; returns its width */
int m92_playfield_image(M92 *m, int layer, uint32_t *out)
{
	decode_gfx(m);
	const uint16_t ctl = m->pf_master_control[layer];
	const int wide = (ctl & 0x04) != 0, cols = wide ? 128 : 64, width = cols * 8;
	const uint16_t base = m->pf_vram_base[layer];
	const uint16_t vcol = (uint16_t)((m->videocontrol >> 7) & 0x180);
	for (int row = 0; row < 64; row++)
		for (int col = 0; col < cols; col++) {
			unsigned w0 = 2u * (unsigned)(row * cols + col) + base;
			uint16_t attrib = vram_w(m, w0 + 1);
			unsigned tile = (vram_w(m, w0) + ((attrib & 0x8000u) << 1)) & 0x7fff;
			unsigned color = ((attrib & 0x7f) | vcol) << 4;
			int flipx = (attrib >> 9) & 1, flipy = (attrib >> 10) & 1;
			for (int py = 0; py < 8; py++) {
				const uint8_t *src = &tile_pix[tile * 64 + (flipy ? 7 - py : py) * 8];
				for (int px = 0; px < 8; px++) {
					uint8_t pen = src[flipx ? 7 - px : px];
					out[(row * 8 + py) * width + col * 8 + px] = pen ? (m->pen_rgb[(color + pen) & 0x1fff] | 0xff000000u) : 0;
				}
			}
		}
	return width;
}

void m92_render_lines(M92 *m, int y0, int y1)
{
	if (y0 < M92_VIS_Y0) y0 = M92_VIS_Y0;
	if (y1 > M92_VIS_Y1) y1 = M92_VIS_Y1;
	if (y1 <= y0) {
		if (y1 > m->last_rendered_line) m->last_rendered_line = y1;
		return;
	}
	if (m->no_draw) { m->last_rendered_line = y1; return; }
	if (m->renderer != M92_RENDER_BOARD) {
		if (!m->nv && !(m->nv = nv_create())) m->renderer = M92_RENDER_BOARD;
		else {
			nv_capture(m->nv, m, y0, y1);   /* the chips' state over these lines, for the native renderer */
			if (m->renderer == M92_RENDER_NATIVE) { m->last_rendered_line = y1; return; }
		}
	}
	for (int y = y0; y < y1; y++) {
		memset(&m->frame_index[(y - M92_VIS_Y0) * M92_SCREEN_W], 0, M92_SCREEN_W * sizeof(uint16_t));
		memset(&m->pri_bitmap[(y - M92_VIS_Y0) * M92_SCREEN_W], 0, M92_SCREEN_W);
		/* playfield 3 (bottom) is checked for enable; the others draw through their tilemaps */
		for (int layer = 2; layer >= 0; layer--) {
			if (!(m->layer_mask & (1u << layer))) continue;
			draw_layer_row(m, layer, y, 0);
			draw_layer_row(m, layer, y, 1);
		}
	}
	if (!(m->videocontrol & 0x80) && (m->layer_mask & 8))
		draw_sprites(m, y0, y1);
	m->last_rendered_line = y1;
}

void m92_finish_frame(M92 *m)
{
	m92_render_lines(m, m->last_rendered_line, M92_VIS_Y1);
	if (!m->no_draw && m->nv && m->renderer == M92_RENDER_NATIVE)
		nv_render(m->nv, m, m->frame_index);
	else if (!m->no_draw && m->nv && m->renderer == M92_RENDER_COMPARE) {
		struct NvVideo *v = m->nv;
		v->part_sets = 0;
		nv_render(v, m, v->compare_index);
		uint32_t differ = 0;
		for (int i = 0; i < M92_SCREEN_W * M92_SCREEN_H; i++)
			differ += (v->compare_index[i] & 0x1fff) != (m->frame_index[i] & 0x1fff);
		v->frames_compared++;
		if ((uint32_t)v->frame.nbands > v->most_bands) v->most_bands = (uint32_t)v->frame.nbands;
		if (differ) {
			if (!v->frames_differing++) v->first_differing = m->frame_number;
			if (differ > v->worst_pixels) v->worst_pixels = differ;
		}
	}
	if (m->nv) nv_frame_begin(m->nv);
	if (!m->no_draw)
		for (int i = 0; i < M92_SCREEN_W * M92_SCREEN_H; i++)
			m->frame_rgb[i] = m->pen_rgb[m->frame_index[i] & 0x1fff];
	m->frame_ready = true;
	m->last_rendered_line = 0;
}
