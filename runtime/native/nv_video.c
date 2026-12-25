/*
 * nv_video.c - the native video renderer: a frame drawn whole from the video
 * chips' state, captured band by band (see nv_video.h).
 *
 * What the chips do with that state is the board's (the scroll offsets, how
 * the rowscroll table is read, which pens of a tile are in front); how it is
 * drawn is this renderer's own: planes, then one composition.
 */
#include "nv_video.h"
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>

NvVideo *nv_create(void)
{
	NvVideo *v = (NvVideo *)calloc(1, sizeof(NvVideo));
	if (v) v->patch.bx = NV_NO_PATCH;
	return v;
}

struct NvHires {
	uint16_t *plane[NV_PLANES];     /* each scaled, up to 4x */
	uint16_t *half;                 /* Scale4x's 2x step */
};

void nv_destroy(NvVideo *v)
{
	if (!v) return;
	if (v->hi) {
		for (int k = 0; k < NV_PLANES; k++) free(v->hi->plane[k]);
		free(v->hi->half);
		free(v->hi);
	}
	free(v);
}

void nv_frame_begin(NvVideo *v)
{
	v->drawn_bands = v->frame.nbands;   /* (the bands stay in place until the next frame's capture overwrites them) */
	v->frame.nbands = v->frame.nvram = v->frame.nsprites = 0;
}

/* ---- capture ---------------------------------------------------------------- */

static void regs_of(const M92 *m, NvRegs *r)
{
	memset(r, 0, sizeof(*r));
	memcpy(r->pf_vram_base, m->pf_vram_base, sizeof(r->pf_vram_base));
	memcpy(r->pf_control, m->pf_control, sizeof(r->pf_control));
	memcpy(r->pf_master_control, m->pf_master_control, sizeof(r->pf_master_control));
	r->videocontrol = m->videocontrol;
	r->layer_mask = m->layer_mask;
}

void nv_capture(NvVideo *v, const M92 *m, int y0, int y1)
{
	NvFrame *f = &v->frame;
	if (y1 <= y0) return;
	if (f->nbands == NV_MAX_BANDS) {
		/* more bands than kept (the game never does this): the last one stretches, with the state as it is now */
		NvBand *b = &f->band[f->nbands - 1];
		b->y1 = (int16_t)y1;
		regs_of(m, &b->r);
		memcpy(f->vram[b->vram], m->vram, sizeof(f->vram[0]));
		memcpy(f->sprites[b->sprites], m->spriteram_buffer, sizeof(f->sprites[0]));
		return;
	}
	NvBand *b = &f->band[f->nbands++];
	b->y0 = (int16_t)y0;
	b->y1 = (int16_t)y1;
	regs_of(m, &b->r);
	/* the video RAM and sprite list: a band that saw the same bytes as the one before shares its copy */
	if (f->nvram && !memcmp(f->vram[f->nvram - 1], m->vram, sizeof(f->vram[0])))
		b->vram = (uint8_t)(f->nvram - 1);
	else {
		memcpy(f->vram[f->nvram], m->vram, sizeof(f->vram[0]));
		b->vram = (uint8_t)f->nvram++;
	}
	if (f->nsprites && !memcmp(f->sprites[f->nsprites - 1], m->spriteram_buffer, sizeof(f->sprites[0])))
		b->sprites = (uint8_t)(f->nsprites - 1);
	else {
		memcpy(f->sprites[f->nsprites], m->spriteram_buffer, sizeof(f->sprites[0]));
		b->sprites = (uint8_t)f->nsprites++;
	}
}

/* ---- playfields ------------------------------------------------------------- */

/* What a tile's pen does, by playfield (0: playfields 0 and 1, 1: playfield 2, the bottom one) and the tile's
 * priority group: 0 not drawn, NV_PF_BACK drawn, NV_PF_FRONT drawn and in front (of sprites that go behind). */
static uint16_t pen_role[2][3][16];

static void pen_roles_init(void)
{
	static int done;
	if (done) return;
	/* the chips' transparency masks (a set bit: that pen is clear) in their front and back halves */
	static const uint16_t front_clear[3] = { 0xffff, 0x00ff, 0x0001 };
	static const uint16_t back_clear[2][3] = { { 0x0001, 0xff01, 0xffff }, { 0x0000, 0xff00, 0xfffe } };
	for (int k = 0; k < 2; k++)
		for (int g = 0; g < 3; g++)
			for (int pen = 0; pen < 16; pen++)
				pen_role[k][g][pen] = (uint16_t)(!((front_clear[g] >> pen) & 1) ? NV_PF_FRONT
					: !((back_clear[k][g] >> pen) & 1) ? NV_PF_BACK : 0);
	done = 1;
}

static inline uint16_t vword(const uint8_t *vram, unsigned word)
{
	word &= 0x7fff;
	return (uint16_t)(vram[word * 2] | (vram[word * 2 + 1] << 8));
}

static inline int wrap(int v, int n) { return ((v % n) + n) % n; }

static const NvPatch *row_patch;   /* the scenery mended in this row (playfield 1, widescreen), or NULL */
static const NvEdge *row_edge;     /* the scene's ends in this row (widescreen), or NULL */
static int row_shift;              /* NvEdge.shift_* applied (the wide picture's second drawing of that playfield) */

static inline int mod(int v, int n) { return ((v % n) + n) % n; }

/* playfield `layer` over bitmap row y into its plane */
/* playfield `layer` over bitmap row y into `pf`, `pw` pixels from the board's x -margin */
static void playfield_row(uint16_t *pf, int pw, int margin, const uint8_t *tiles, const NvRegs *r, const uint8_t *vram, int layer, int y)
{
	const uint16_t ctl = r->pf_master_control[layer];
	if (ctl & 0x10) return;   /* off */
	const int wide = (ctl & 0x04) != 0;
	const int width = wide ? 1024 : 512, cols = wide ? 128 : 64;
	/* the chips' offsets: each playfield 2 pixels right of the one above it, and 128 lines of blanking */
	const int dx = wide ? 2 * layer - 256 : 2 * layer, dy = -128;
	const uint16_t base = r->pf_vram_base[layer];
	const uint16_t (*role)[16] = pen_role[layer == 2];

	const int ty = wrap(y - wrap(dy - (int)r->pf_control[layer][0], 512), 512);
	const int rowscroll = (ctl & 0x40) ? vword(vram, (0xf400u + 0x400u * (unsigned)layer) / 2 + (unsigned)ty) : r->pf_control[layer][2];
	const int xscroll = wrap(dx - rowscroll, width);
	const int trow = ty >> 3, py = ty & 7;
	const uint16_t bank = (uint16_t)((r->videocontrol >> 7) & 0x180);

	/* beyond the scene's ends: [.., e0) and [e1, ..) in the board's x, drawn from the edge's own dots (not with row scroll:
	 * the rows each have their own) */
	const NvEdge *ed = (ctl & 0x40) && !(row_edge && row_edge->by_camera) ? NULL : row_edge;
	const int reg = (ctl & 0x40) ? (ed ? ed->camera : 0) : rowscroll;
	int e0 = ed && ed->left ? (int)(int16_t)(ed->start - reg) : -100000;
	int e1 = ed && ed->right ? M92_SCREEN_W + (int)(int16_t)(ed->end - reg) : 100000;
	if (!(row_shift && ed && ed->inner)) {   /* (the margins only: the board's 320 stay as they are) */
		if (e0 > 0) e0 = 0;
		if (e1 < M92_SCREEN_W) e1 = M92_SCREEN_W;
	}
	const int lper = ed && ed->lper > 0 ? ed->lper : 32, rper = ed && ed->rper > 0 ? ed->rper : 32;
	const NvPatch *pa = row_patch;
	const int pa0 = pa ? pa->bx : 0, pa1 = pa ? (pa->bx + pa->width < 0 ? pa->bx + pa->width : 0) : 0;   /* (the left margin only) */
	const NvMargin *sf = row_shift && ed && !(ctl & 0x40) ? ed->shift_fill : NULL;
	const int push = sf && ed->shift_align > 1 ? (margin + ed->shift_align - 1) / ed->shift_align * ed->shift_align : margin;
	for (int sx = 0; sx < pw; ) {
		int bx = sx - margin;
		if (sf) {
			/* the thing pushed out: dots from shift_from on come from `margin` dots to their left; the gap, from the grid */
			const int u = bx + rowscroll - ed->start;
			if (u >= ed->shift_from + push) bx -= push;
			else if (u >= ed->shift_from) {
				const int col = (u - ed->shift_from) >> 3, cpx = (u - ed->shift_from) & 7, row = trow - sf->row0;
				if (col < sf->ncols && row >= 0 && row < sf->nrows) {
					const NvCell *cell = &sf->cells[col * sf->nrows + row];
					if (cell->code < NV_CELL_CLEAR) {
						const uint16_t ca = cell->attr;
						const uint8_t *cs = cell->code >= NV_CELL_CUSTOM ? sf->custom[cell->code - NV_CELL_CUSTOM] : &tiles[(cell->code & 0x7fff) * 64];
						const uint16_t *crl = role[(ca & 0x100) ? 2 : ((ca & 0x80) ? 1 : 0)];
						const uint8_t pen = cs[(((ca >> 10) & 1) ? 7 - py : py) * 8 + (((ca >> 9) & 1) ? 7 - cpx : cpx)];
						if (crl[pen]) pf[sx] = (uint16_t)(crl[pen] | ((((ca & 0x7f) | bank) << 4) + pen));
					}
				}
				sx++;
				continue;
			}
		}
		int tx = wrap(bx + M92_VIS_X0 - xscroll, width);
		const int beyond = bx < e0 || bx >= e1;
		if (beyond) {
			/* the end as laid out: the cell over this dot (its column counted outward from the tile at the edge) */
			const NvMargin *mp = bx < e0 ? ed->lmap : ed->rmap;
			const NvCell *cell = NULL;
			int cpx = 0, col = 0;
			if (mp) {
				/* the grid begins at the tile boundary nearest the edge (on it, but for rows rippling a dot or two about it):
				 * dots between the edge and that boundary are the scene's tile there (col -1) */
				const int phase = (wrap((bx >= e1 ? e1 : e0) + M92_VIS_X0 - xscroll, width) + 4) % 8 - 4;
				const int q = bx >= e1 ? phase + (bx - e1) : phase - 1 - (e0 - 1 - bx);
				col = bx >= e1 ? (q >= 0 ? q >> 3 : -1) : (q < 0 ? (-q - 1) / 8 : -1);
				cpx = mod(q, 8);
				const int row = trow - mp->row0;
				if (col >= 0 && col < mp->ncols && row >= 0 && row < mp->nrows) cell = &mp->cells[col * mp->nrows + row];
			}
			if (cell && cell->code != NV_CELL_REPEAT) {
				if (cell->code != NV_CELL_CLEAR) {
					const uint16_t ca = cell->attr;
					const uint8_t *cs = cell->code >= NV_CELL_CUSTOM ? mp->custom[cell->code - NV_CELL_CUSTOM] : &tiles[(cell->code & 0x7fff) * 64];
					const uint16_t ccolor = (uint16_t)(((ca & 0x7f) | bank) << 4);
					const uint16_t *crl = role[(ca & 0x100) ? 2 : ((ca & 0x80) ? 1 : 0)];
					const uint8_t pen = cs[(((ca >> 10) & 1) ? 7 - py : py) * 8 + (((ca >> 9) & 1) ? 7 - cpx : cpx)];
					if (crl[pen]) pf[sx] = (uint16_t)(crl[pen] | (ccolor + pen));
				}
				sx++;
				continue;
			}
			/* else the edge's dots again (but the tile at the edge, laid out, stays as it is: the scene's own) */
			if (!(mp && col < 0))
				tx = wrap((bx < e0 ? e0 + mod(bx - e0, lper) : e1 - rper + mod(bx - e1, rper)) + M92_VIS_X0 - xscroll, width);
		}
		const int mend = !beyond && pa && bx >= pa0 && bx < pa1;
		if (mend) {
			/* a tile to mend: the dots from the donor instead */
			const unsigned c = vword(vram, 2u * (unsigned)(trow * cols + (tx >> 3)) + base) & 0x7fff;
			for (int i = 0; i < pa->ncodes; i++)
				if (c == pa->codes[i]) { tx = wrap(pa->donor_bx + (bx - pa0) % pa->donor_w + M92_VIS_X0 - xscroll, width); break; }
		}
		const int px = tx & 7;
		const unsigned w0 = 2u * (unsigned)(trow * cols + (tx >> 3)) + base;
		const uint16_t attr = vword(vram, w0 + 1);
		const unsigned code = (vword(vram, w0) + ((attr & 0x8000u) << 1)) & 0x7fff;
		const uint16_t color = (uint16_t)(((attr & 0x7f) | bank) << 4);
		const int flipx = (attr >> 9) & 1, flipy = (attr >> 10) & 1;
		const uint16_t *rl = role[(attr & 0x100) ? 2 : ((attr & 0x80) ? 1 : 0)];
		const uint8_t *src = &tiles[code * 64 + (flipy ? 7 - py : py) * 8];
		int n = 8 - px;
		if (sx + n > pw) n = pw - sx;
		if (mend || beyond || sf) n = 1;   /* (a dot at a time there) */
		else if (bx < e1 && bx + n > e1) n = e1 - bx;
		else if (pa && bx < pa0 && bx + n > pa0 && pa0 < pa1) n = pa0 - bx;
		if (n < 1) n = 1;
		for (int k = 0; k < n; k++) {
			const uint8_t pen = src[flipx ? 7 - (px + k) : px + k];
			if (rl[pen]) pf[sx + k] = (uint16_t)(rl[pen] | (color + pen));
		}
		sx += n;
	}
}

/* The HUD at the edges (widescreen): one row of playfield 0 as the board draws it (`line`, 320) laid into the wider
 * picture's row `wide` (320 + 2 * margin). The players' panels (the top) and the credits (the bottom): the left half
 * against the left edge, the right half against the right. The time bar (a bottom row solid from x 64 to 304, its
 * segments 4 dots apart): its ends and the word TIME go with their sides, its inside longer by whole segments (each
 * one of the board's), so it still shows the time left. Nothing but the board's own pixels. */
#define BAR_IN0 64
#define BAR_IN1 304
static void hud_spread_row(const uint16_t *line, uint16_t *wide, int margin, int bottom)
{
	const int s = bottom ? margin & ~1 : margin;   /* (at the bottom by an even count: the bar longer by whole segments) */
	const int left = margin - s, right = margin + s;   /* where the board's x 0 goes for each side */
	int bar = bottom;
	for (int x = BAR_IN0; bar && x < BAR_IN1; x++) bar = line[x] != 0;
	if (!bar) {
		for (int x = 0; x < M92_SCREEN_W; x++) if (line[x]) wide[x + (x < M92_SCREEN_W / 2 ? left : right)] = line[x];
		return;
	}
	for (int x = 0; x < BAR_IN0; x++) if (line[x]) wide[x + left] = line[x];
	for (int x = BAR_IN1; x < M92_SCREEN_W; x++) if (line[x]) wide[x + right] = line[x];
	const int segs = (BAR_IN1 - BAR_IN0) / 4, wsegs = segs + s / 2;
	for (int k = 0; k < wsegs; k++) {
		const int from = BAR_IN0 + 4 * (k * segs / wsegs), to = BAR_IN0 + left + 4 * k;
		for (int i = 0; i < 4; i++) wide[to + i] = line[from + i];
	}
}

/* ---- sprites ------------------------------------------------------------------ */

static void sprite_tile(NvPlanes *p, int pw, int margin, const uint8_t *gfx, const uint8_t *part, uint16_t color, uint16_t flags, int flipx, int flipy, int sx, int sy, int y0, int y1)
{
	for (int yy = 0; yy < 16; yy++) {
		const int y = sy + yy;
		if (y < y0 || y >= y1) continue;
		const uint8_t *src = &gfx[(flipy ? 15 - yy : yy) * 16];
		const int row = (y - M92_VIS_Y0) * pw;
		for (int xx = 0; xx < 16; xx++) {
			const int x = sx + xx - M92_VIS_X0 + margin;
			if (x < 0 || x >= pw) continue;
			const uint8_t pen = src[flipx ? 15 - xx : xx];
			if (!pen || p->key[3][row + x]) continue;   /* clear, or a sprite before it in the list is here */
			const uint8_t q = part ? part[(flipy ? 15 - yy : yy) * 16 + (flipx ? 15 - xx : xx)] : 0;
			p->key[3][row + x] = (uint16_t)(flags | (q ? (unsigned)NV_PART_INDEX(color >> 4, q) + pen : (unsigned)color + pen));
		}
	}
}

/* the band's sprite list over rows [y0, y1) into the sprite plane */
static void sprites_band(NvPlanes *p, int pw, int margin, const uint8_t *sprite_gfx, const uint8_t *const *parts, uint32_t part_sets, const NvRegs *r, const uint16_t *list, int y0, int y1)
{
	const int pri_on = (r->videocontrol >> 13) & 1;
	const unsigned cmask = pri_on ? 0x7f : 0xff, chigh = ((r->videocontrol >> 15) & 1) ? 0x100 : 0;
	for (int offs = 0; offs < 0x400; ) {
		const uint16_t *e = &list[offs];
		const int numcols = 1 << ((e[0] >> 11) & 3), numrows = 1 << ((e[0] >> 9) & 3);
		offs += 4 * numcols;
		const unsigned code = e[1];
		const uint16_t color = (uint16_t)(((e[2] & cmask) | chigh) << 4);
		/* behind the front pens: all sprites while their priority bits are off, else those without bit 7 */
		const uint16_t flags = (uint16_t)(NV_SPR_SET | (!pri_on || !(e[2] & 0x80) ? NV_SPR_BEHIND : 0));
		const int flipx = (e[2] >> 8) & 1, flipy = (e[2] >> 9) & 1;
		const unsigned set = color >> 4;
		const bool in_parts = parts && set >= 32 && set < 64 && (part_sets >> (set - 32) & 1);
		int x = ((e[3] & 0x1ff) - 16) & 0x1ff;
		const int y = 384 - 16 - (e[0] & 0x1ff);
		if (flipx) x += 16 * (numcols - 1);
		for (int col = 0; col < numcols; col++) {
			/* the tiles of a column go up the screen from its bottom row */
			for (int row = 0; row < numrows; row++) {
				const unsigned t = code + 8u * (unsigned)col + (unsigned)(flipy ? row : numrows - 1 - row);
				const uint8_t *gfx = &sprite_gfx[(t & 0x7fff) * 256];
				const uint8_t *part = in_parts ? parts[t & 0x7fff] : NULL;
				sprite_tile(p, pw, margin, gfx, part, color, flags, flipx, flipy, x, y - row * 16, y0, y1);
				sprite_tile(p, pw, margin, gfx, part, color, flags, flipx, flipy, x - 512, y - row * 16, y0, y1);   /* (x wraps at 512) */
			}
			x += flipx ? -16 : 16;
		}
	}
}

/* ---- the frame ------------------------------------------------------------------ */

/* The planes into one picture. Playfields bottom (2) to top (0), each drawn where it has a pen; a pixel is "front" if
 * any of them put a front pen there (on the board a later back pen does not take that away). Then the sprite there
 * shows unless it goes behind and the pixel is front. A NULL plane is empty. */
static void compose(uint16_t *const plane[NV_PLANES], int n, uint16_t *out)
{
	const uint16_t *l2 = plane[2], *l1 = plane[1], *l0 = plane[0], *sp = plane[3];
	for (int i = 0; i < n; i++) {
		unsigned pf = 0, front = 0, k;
		if (l2 && (k = l2[i])) { pf = k; front |= k; }
		if (l1 && (k = l1[i])) { pf = k; front |= k; }
		if (l0 && (k = l0[i])) { pf = k; front |= k; }
		const unsigned s = sp ? sp[i] : 0;
		out[i] = (uint16_t)(((s && !((s & NV_SPR_BEHIND) && (front & NV_PF_FRONT))) ? s : pf) & NV_INDEX);
	}
}

void nv_render(NvVideo *v, M92 *m, uint16_t *out)
{
	pen_roles_init();
	const uint8_t *tiles = m92_tile(m, 0), *sprite_gfx = m92_sprite_tile(m, 0);
	NvPlanes *p = &v->planes;
	const NvFrame *f = &v->frame;
	const int margin = v->margin < 0 ? 0 : v->margin > NV_MAX_MARGIN ? NV_MAX_MARGIN : v->margin;
	const int pw = M92_SCREEN_W + 2 * margin;
	v->pw = pw;
	memset(p->key, 0, sizeof(p->key[0][0]) * NV_MAX_W * M92_SCREEN_H * NV_PLANES);
	for (int b = 0; b < f->nbands; b++) {
		const NvBand *band = &f->band[b];
		const uint8_t *vram = f->vram[band->vram];
		for (int y = band->y0; y < band->y1; y++)
			for (int layer = 2; layer >= 0; layer--)
				if (band->r.layer_mask & (1u << layer)) {
					row_patch = layer == 1 && margin && v->patch.bx != NV_NO_PATCH && v->patch.donor_w > 0 ? &v->patch : NULL;
					row_edge = layer && margin && (v->edge[layer].left || v->edge[layer].right) ? &v->edge[layer] : NULL;
					playfield_row(&p->key[layer][(y - M92_VIS_Y0) * pw], pw, margin, tiles, &band->r, vram, layer, y);
					row_patch = NULL;
					row_edge = NULL;
				}
		if (!(band->r.videocontrol & 0x80) && (band->r.layer_mask & 8))
			sprites_band(p, pw, margin, sprite_gfx, v->parts, v->part_sets, &band->r, f->sprites[band->sprites], band->y0, band->y1);
	}
	p->valid = 1;
	uint16_t *planes[NV_PLANES] = { p->key[0], p->key[1], p->key[2], p->key[3] };
	if (!margin) { compose(planes, M92_SCREEN_W * M92_SCREEN_H, out); return; }
	compose(planes, pw * M92_SCREEN_H, v->wide_index);
	for (int y = 0; y < M92_SCREEN_H; y++)
		memcpy(&out[y * M92_SCREEN_W], &v->wide_index[y * pw + margin], sizeof(uint16_t) * M92_SCREEN_W);
	/* a foreground thing pushed out to the edge (NvEdge.shift_*): that playfield drawn again for the wide picture alone */
	for (int layer = 1; layer <= 2; layer++) {
		if (!v->edge[layer].shift_fill && !v->edge[layer].inner) continue;
		memset(p->key[layer], 0, sizeof(p->key[0][0]) * (size_t)pw * M92_SCREEN_H);
		row_shift = 1;
		for (int b = 0; b < f->nbands; b++) {
			const NvBand *band = &f->band[b];
			if (!(band->r.layer_mask & (1u << layer))) continue;
			for (int y = band->y0; y < band->y1; y++) {
				row_patch = layer == 1 && v->patch.bx != NV_NO_PATCH && v->patch.donor_w > 0 ? &v->patch : NULL;
				row_edge = &v->edge[layer];
				playfield_row(&p->key[layer][(y - M92_VIS_Y0) * pw], pw, margin, tiles, &band->r, f->vram[band->vram], layer, y);
				row_patch = NULL;
				row_edge = NULL;
			}
		}
		row_shift = 0;
		compose(planes, pw * M92_SCREEN_H, v->wide_index);
	}
	if (!v->hud_spread) return;
	/* the HUD at the edges: the top and bottom of playfield 0 drawn again, spread; the board's frame (`out`) as it was */
	const int bottom = M92_SCREEN_H - NV_HUD_BOTTOM;
	memset(p->key[0], 0, sizeof(p->key[0][0]) * (size_t)(pw * NV_HUD_ROWS));
	memset(&p->key[0][bottom * pw], 0, sizeof(p->key[0][0]) * (size_t)(pw * NV_HUD_BOTTOM));
	for (int b = 0; b < f->nbands; b++) {
		const NvBand *band = &f->band[b];
		if (!(band->r.layer_mask & 1)) continue;
		for (int y = band->y0; y < band->y1; y++) {
			const int row = y - M92_VIS_Y0;
			if (row >= NV_HUD_ROWS && row < bottom) continue;
			uint16_t line[M92_SCREEN_W];
			memset(line, 0, sizeof(line));
			playfield_row(line, M92_SCREEN_W, 0, tiles, &band->r, f->vram[band->vram], 0, y);
			hud_spread_row(line, &p->key[0][row * pw], margin, row >= bottom);
		}
	}
	compose(planes, pw * NV_HUD_ROWS, v->wide_index);
	compose((uint16_t *[NV_PLANES]) { p->key[0] + bottom * pw, p->key[1] + bottom * pw, p->key[2] + bottom * pw, p->key[3] + bottom * pw },
		pw * NV_HUD_BOTTOM, v->wide_index + bottom * pw);
}

/* ---- higher resolutions ------------------------------------------------------------ */

/* Scale2x (AdvMAME2x): each pixel E becomes 2x2; a corner takes the colour of the two neighbours that meet there
 * when they are alike and the edge runs on. Keys are compared whole, so "nothing here" is a colour of its own. */
static void scale2x(const uint16_t *src, int w, int h, uint16_t *dst)
{
	const int dw = 2 * w;
	for (int y = 0; y < h; y++) {
		const uint16_t *up = src + (y > 0 ? y - 1 : y) * w, *row = src + y * w, *dn = src + (y < h - 1 ? y + 1 : y) * w;
		uint16_t *d0 = dst + 2 * y * dw, *d1 = d0 + dw;
		for (int x = 0; x < w; x++) {
			const uint16_t B = up[x], H = dn[x], E = row[x], D = row[x > 0 ? x - 1 : x], F = row[x < w - 1 ? x + 1 : x];
			uint16_t e0 = E, e1 = E, e2 = E, e3 = E;
			if (B != H && D != F) {
				if (D == B) e0 = D;
				if (B == F) e1 = F;
				if (D == H) e2 = D;
				if (H == F) e3 = F;
			}
			d0[2 * x] = e0; d0[2 * x + 1] = e1; d1[2 * x] = e2; d1[2 * x + 1] = e3;
		}
	}
}

/* Scale3x (AdvMAME3x) */
static void scale3x(const uint16_t *src, int w, int h, uint16_t *dst)
{
	const int dw = 3 * w;
	for (int y = 0; y < h; y++) {
		const uint16_t *up = src + (y > 0 ? y - 1 : y) * w, *row = src + y * w, *dn = src + (y < h - 1 ? y + 1 : y) * w;
		uint16_t *d0 = dst + 3 * y * dw, *d1 = d0 + dw, *d2 = d1 + dw;
		for (int x = 0; x < w; x++) {
			const int l = x > 0 ? x - 1 : x, r = x < w - 1 ? x + 1 : x;
			const uint16_t A = up[l], B = up[x], C = up[r], D = row[l], E = row[x], F = row[r], G = dn[l], H = dn[x], I = dn[r];
			uint16_t o[9] = { E, E, E, E, E, E, E, E, E };
			if (B != H && D != F) {
				if (D == B) o[0] = D;
				if ((D == B && E != C) || (B == F && E != A)) o[1] = B;
				if (B == F) o[2] = F;
				if ((D == B && E != G) || (D == H && E != A)) o[3] = D;
				if ((B == F && E != I) || (H == F && E != C)) o[5] = F;
				if (D == H) o[6] = D;
				if ((D == H && E != I) || (H == F && E != G)) o[7] = H;
				if (H == F) o[8] = F;
			}
			d0[3 * x] = o[0]; d0[3 * x + 1] = o[1]; d0[3 * x + 2] = o[2];
			d1[3 * x] = o[3]; d1[3 * x + 1] = o[4]; d1[3 * x + 2] = o[5];
			d2[3 * x] = o[6]; d2[3 * x + 1] = o[7]; d2[3 * x + 2] = o[8];
		}
	}
}

static void nearest(const uint16_t *src, int w, int h, int s, uint16_t *dst)
{
	for (int y = 0; y < h * s; y++) {
		const uint16_t *row = src + (y / s) * w;
		uint16_t *d = dst + y * w * s;
		for (int x = 0; x < w; x++)
			for (int k = 0; k < s; k++) *d++ = row[x];
	}
}

int nv_upscale(NvVideo *v, int scale, int how_rest, int hud_how, uint16_t *out)
{
	if (!v->planes.valid || scale < 2 || scale > 4) return 0;
	const int W = v->pw ? v->pw : M92_SCREEN_W, H = M92_SCREEN_H;
	if (!v->hi) {
		struct NvHires *hi = (struct NvHires *)calloc(1, sizeof(*hi));
		if (!hi) return 0;
		for (int k = 0; k < NV_PLANES; k++) hi->plane[k] = (uint16_t *)malloc(sizeof(uint16_t) * NV_MAX_W * H * 16);
		hi->half = (uint16_t *)malloc(sizeof(uint16_t) * NV_MAX_W * H * 4);
		v->hi = hi;
		int ok = hi->half != NULL;
		for (int k = 0; k < NV_PLANES; k++) ok = ok && hi->plane[k];
		if (!ok) {
			for (int k = 0; k < NV_PLANES; k++) free(hi->plane[k]);
			free(hi->half);
			free(hi);
			v->hi = NULL;
			return 0;
		}
	}
	uint16_t *planes[NV_PLANES];
	for (int k = 0; k < NV_PLANES; k++) {
		const uint16_t *src = v->planes.key[k];
		/* (a plane with nothing in it, as a playfield that is off: not scaled, and left out) */
		int any = 0;
		for (int i = 0; i < W * H && !any; i++) any = src[i] != 0;
		if (!any) { planes[k] = NULL; continue; }
		planes[k] = v->hi->plane[k];
		const int how = k == 0 ? hud_how : how_rest;
		if (how == NV_SCALE_EDGES && scale == 2) scale2x(src, W, H, planes[k]);
		else if (how == NV_SCALE_EDGES && scale == 3) scale3x(src, W, H, planes[k]);
		else if (how == NV_SCALE_EDGES) { scale2x(src, W, H, v->hi->half); scale2x(v->hi->half, 2 * W, 2 * H, planes[k]); }
		else nearest(src, W, H, scale, planes[k]);
	}
	compose(planes, W * H * scale * scale, out);
	return 1;
}
