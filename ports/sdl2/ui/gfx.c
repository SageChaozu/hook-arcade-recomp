/*
 * gfx.c - software drawing on the UI canvas: blending, gradients, rounded
 * panels, glows, anti-aliased discs and lines, and text with stb_truetype.
 */
#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include "stb_image.h"

static UiCanvas canvas;
static uint32_t canvas_px[UI_W * UI_H];

static const char *font_files[FONT_COUNT] = {
	"pirataone_PirataOne-Regular.ttf",
	"imfellenglishsc_IMFeENsc28P.ttf",
	"alegreyasanssc_AlegreyaSansSC-Medium.ttf",
	"alegreyasanssc_AlegreyaSansSC-Bold.ttf",
	"lilitaone_LilitaOne-Regular.ttf",
};
static stbtt_fontinfo fonts[FONT_COUNT];
static unsigned char *font_data[FONT_COUNT];
static bool font_ok[FONT_COUNT];

/* glyph cache: per font and pixel size, ASCII 32-126 */
typedef struct { unsigned char *bmp; int w, h, xoff, yoff; float advance; } Glyph;
typedef struct { int font; int px; float scale; int ascent; Glyph g[95]; } GlyphSet;
#define MAX_SETS 32
static GlyphSet sets[MAX_SETS];
static int nsets;

static unsigned char *read_all(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	unsigned char *b = (unsigned char *)malloc((size_t)n);
	if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
	fclose(f);
	return b;
}

static char base[1024];

bool ui_find_asset(const char *name, char *out, size_t n)
{
	/* beside the program (a release), or in the source tree (a build) */
	const char *dirs[] = { "assets/", "../../assets/", "../assets/" };
	for (int d = 0; d < 3; d++) {
		snprintf(out, n, "%s%s%s", base, dirs[d], name);
		FILE *f = fopen(out, "rb");
		if (f) { fclose(f); return true; }
	}
	return false;
}

bool ui_init(const char *base_dir)
{
	snprintf(base, sizeof(base), "%s", base_dir ? base_dir : "");
	canvas.px = canvas_px;
	canvas.w = UI_W;
	canvas.h = UI_H;
	bool all = true;
	for (int i = 0; i < FONT_COUNT; i++) {
		char path[1200], name[128];
		snprintf(name, sizeof(name), "fonts/%s", font_files[i]);
		if (ui_find_asset(name, path, sizeof(path))) font_data[i] = read_all(path);
		font_ok[i] = font_data[i] && stbtt_InitFont(&fonts[i], font_data[i], stbtt_GetFontOffsetForIndex(font_data[i], 0));
		if (!font_ok[i]) { fprintf(stderr, "ui: font %s missing\n", font_files[i]); all = false; }
	}
	return all;
}

UiCanvas *ui_canvas(void) { return &canvas; }

/* ---- pixels ---------------------------------------------------------------------- */
static inline uint32_t blend(uint32_t d, uint32_t s)
{
	uint32_t sa = s >> 24;
	if (sa == 255) return s;
	if (sa == 0) return d;
	uint32_t da = d >> 24;
	uint32_t ia = 255 - sa;
	uint32_t oa = sa + (da * ia + 127) / 255;
	if (!oa) return 0;
	uint32_t r = (((s >> 16) & 255) * sa + ((d >> 16) & 255) * da * ia / 255) / oa;
	uint32_t g = (((s >> 8) & 255) * sa + ((d >> 8) & 255) * da * ia / 255) / oa;
	uint32_t b = ((s & 255) * sa + (d & 255) * da * ia / 255) / oa;
	return (oa << 24) | (r << 16) | (g << 8) | b;
}

static inline uint32_t with_alpha(uint32_t c, int a)
{
	if (a <= 0) return c & 0xffffff;
	if (a >= 255) return c;
	return (c & 0xffffff) | ((uint32_t)(((c >> 24) * (uint32_t)a) / 255) << 24);
}

static inline uint32_t lerp(uint32_t a, uint32_t b, float t)
{
	if (t <= 0) return a;
	if (t >= 1) return b;
	uint32_t o = 0;
	for (int sh = 0; sh < 32; sh += 8) {
		float x = (float)((a >> sh) & 255) * (1 - t) + (float)((b >> sh) & 255) * t;
		o |= (uint32_t)(x + 0.5f) << sh;
	}
	return o;
}

void ui_clear(UiCanvas *c, uint32_t argb)
{
	for (int i = 0; i < c->w * c->h; i++) c->px[i] = argb;
}

/* rows outside which nothing is drawn (ui_clip_rows): a panel that scrolls */
static int clip_top = -1 << 30, clip_bottom = 1 << 30;
void ui_clip_rows(int top, int bottom) { clip_top = top; clip_bottom = bottom; }
void ui_clip_none(void) { clip_top = -1 << 30; clip_bottom = 1 << 30; }

/* a panel whose writing runs past its foot: the writing drifts up by itself and back, slowly enough to read (a few
 * seconds at the top, then a reading pace to the end, a few seconds there, then back to the top), only what is in the
 * panel drawn. How far it runs is what was written the frame before */
static struct { const void *key; int top, bottom, height; double t0, now; bool on; } scroll;
bool ui_scrolling(void) { return scroll.on; }

int ui_scroll_begin(const void *key, int top, int bottom, double t)
{
	if (key != scroll.key) { scroll.key = key; scroll.height = 0; scroll.t0 = t; }
	scroll.top = top;
	scroll.bottom = bottom;
	scroll.now = t;
	scroll.on = true;
	const int over = scroll.height - (bottom - top);
	int off = 0;
	if (over > 0) {
		const double hold = 4.0, back_hold = 3.0, speed = 26.0, back = 1.2;   /* (seconds; canvas pixels a second) */
		const double run = over / speed, cycle = hold + run + back_hold + back;
		const double u = fmod(t - scroll.t0, cycle);
		double k;
		if (u < hold) k = 0;
		else if (u < hold + run) k = (u - hold) / run;
		else if (u < hold + run + back_hold) k = 1;
		else { const double v = (u - hold - run - back_hold) / back; k = 1 - v * v * (3 - 2 * v); }
		off = (int)(over * k + 0.5);
	}
	ui_clip_rows(top, bottom);
	return off;
}

void ui_scroll_end(int content_bottom, int off)
{
	const int h = content_bottom + off - scroll.top;
	if (h != scroll.height) {
		/* (other writing: from the top again) */
		if (abs(h - scroll.height) > 4) scroll.t0 = scroll.now;
		scroll.height = h;
	}
	scroll.on = false;
	ui_clip_none();
}

void ui_blend(UiCanvas *c, int x, int y, uint32_t argb)
{
	if ((unsigned)x >= (unsigned)c->w || (unsigned)y >= (unsigned)c->h || y < clip_top || y >= clip_bottom) return;
	uint32_t *p = &c->px[y * c->w + x];
	*p = blend(*p, argb);
}

void ui_fill_rect(UiCanvas *c, int x, int y, int w, int h, uint32_t argb)
{
	int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
	int x1 = x + w > c->w ? c->w : x + w, y1 = y + h > c->h ? c->h : y + h;
	if (y0 < clip_top) y0 = clip_top;
	if (y1 > clip_bottom) y1 = clip_bottom;
	for (int yy = y0; yy < y1; yy++)
		for (int xx = x0; xx < x1; xx++) c->px[yy * c->w + xx] = blend(c->px[yy * c->w + xx], argb);
}

void ui_vgradient(UiCanvas *c, int x, int y, int w, int h, uint32_t top, uint32_t bottom)
{
	for (int yy = 0; yy < h; yy++) ui_fill_rect(c, x, y + yy, w, 1, lerp(top, bottom, h > 1 ? (float)yy / (float)(h - 1) : 0));
}

void ui_dim(UiCanvas *c, int alpha) { ui_fill_rect(c, 0, 0, c->w, c->h, UI_RGBA(4, 4, 14, alpha)); }

/* coverage of a pixel by a rounded rectangle (1 inside, 0 outside, smooth edge):
 * the signed distance to a rounded box */
static inline float rr_cover(float px, float py, float x, float y, float w, float h, float r)
{
	float hw = w * 0.5f, hh = h * 0.5f;
	if (r > hw) r = hw;
	if (r > hh) r = hh;
	float qx = fabsf(px - (x + hw)) - (hw - r), qy = fabsf(py - (y + hh)) - (hh - r);
	float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
	float d = sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0.0f) - r;
	return d <= -0.5f ? 1.0f : (d >= 0.5f ? 0.0f : 0.5f - d);
}

void ui_round_rect(UiCanvas *c, int x, int y, int w, int h, int r, uint32_t fill_top, uint32_t fill_bottom,
	uint32_t border, int border_w)
{
	for (int yy = y - 1; yy <= y + h; yy++) {
		if (yy < 0 || yy >= c->h || yy < clip_top || yy >= clip_bottom) continue;
		uint32_t fill = lerp(fill_top, fill_bottom, h > 1 ? (float)(yy - y) / (float)(h - 1) : 0);
		for (int xx = x - 1; xx <= x + w; xx++) {
			if (xx < 0 || xx >= c->w) continue;
			float px = xx + 0.5f, py = yy + 0.5f;
			float outer = rr_cover(px, py, (float)x, (float)y, (float)w, (float)h, (float)r);
			if (outer <= 0) continue;
			uint32_t *p = &c->px[yy * c->w + xx];
			if (border_w > 0) {
				float inner = rr_cover(px, py, (float)(x + border_w), (float)(y + border_w), (float)(w - 2 * border_w),
					(float)(h - 2 * border_w), (float)(r > border_w ? r - border_w : 0));
				if (inner > 0) *p = blend(*p, with_alpha(fill, (int)(inner * 255)));
				float edge = outer - inner;
				if (edge > 0) *p = blend(*p, with_alpha(border, (int)(edge * 255)));
			} else {
				*p = blend(*p, with_alpha(fill, (int)(outer * 255)));
			}
		}
	}
}

void ui_glow_rect(UiCanvas *c, int x, int y, int w, int h, int r, int spread, uint32_t argb)
{
	for (int yy = y - spread; yy < y + h + spread; yy++) {
		if (yy < 0 || yy >= c->h) continue;
		for (int xx = x - spread; xx < x + w + spread; xx++) {
			if (xx < 0 || xx >= c->w) continue;
			float px = xx + 0.5f, py = yy + 0.5f;
			float cx = px < x + r ? x + r : (px > x + w - r ? x + w - r : px);
			float cy = py < y + r ? y + r : (py > y + h - r ? y + h - r : py);
			float d = sqrtf((px - cx) * (px - cx) + (py - cy) * (py - cy)) - r;
			if (d <= 0 || d >= spread) continue;
			float k = 1.0f - d / (float)spread;
			ui_blend(c, xx, yy, with_alpha(argb, (int)(k * k * 255)));
		}
	}
}

void ui_disc(UiCanvas *c, float cx, float cy, float r, uint32_t argb)
{
	int x0 = (int)(cx - r - 1), x1 = (int)(cx + r + 1), y0 = (int)(cy - r - 1), y1 = (int)(cy + r + 1);
	for (int y = y0; y <= y1; y++)
		for (int x = x0; x <= x1; x++) {
			float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy)) - r;
			float k = d <= -0.5f ? 1 : (d >= 0.5f ? 0 : 0.5f - d);
			if (k > 0) ui_blend(c, x, y, with_alpha(argb, (int)(k * 255)));
		}
}

void ui_glow(UiCanvas *c, float cx, float cy, float r, uint32_t argb)
{
	int x0 = (int)(cx - r), x1 = (int)(cx + r), y0 = (int)(cy - r), y1 = (int)(cy + r);
	for (int y = y0; y <= y1; y++)
		for (int x = x0; x <= x1; x++) {
			float d = sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy)) / r;
			if (d >= 1) continue;
			float k = (1 - d) * (1 - d);
			ui_blend(c, x, y, with_alpha(argb, (int)(k * 255)));
		}
}

void ui_line(UiCanvas *c, float x0, float y0, float x1, float y1, float width, uint32_t argb)
{
	float minx = fminf(x0, x1) - width, maxx = fmaxf(x0, x1) + width;
	float miny = fminf(y0, y1) - width, maxy = fmaxf(y0, y1) + width;
	float dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
	for (int y = (int)miny; y <= (int)maxy; y++)
		for (int x = (int)minx; x <= (int)maxx; x++) {
			float px = x + 0.5f, py = y + 0.5f;
			float t = len2 > 0 ? ((px - x0) * dx + (py - y0) * dy) / len2 : 0;
			if (t < 0) t = 0;
			if (t > 1) t = 1;
			float qx = x0 + t * dx - px, qy = y0 + t * dy - py;
			float d = sqrtf(qx * qx + qy * qy) - width * 0.5f;
			float k = d <= -0.5f ? 1 : (d >= 0.5f ? 0 : 0.5f - d);
			if (k > 0) ui_blend(c, x, y, with_alpha(argb, (int)(k * 255)));
		}
}

/* ---- text -------------------------------------------------------------------------- */
static GlyphSet *glyphs(int font, float size)
{
	int px = (int)(size + 0.5f);
	for (int i = 0; i < nsets; i++) if (sets[i].font == font && sets[i].px == px) return &sets[i];
	if (!font_ok[font]) return NULL;
	GlyphSet *gs = &sets[nsets < MAX_SETS ? nsets++ : MAX_SETS - 1];
	if (gs->px) for (int k = 0; k < 95; k++) free(gs->g[k].bmp);
	memset(gs, 0, sizeof(*gs));
	gs->font = font;
	gs->px = px;
	gs->scale = stbtt_ScaleForPixelHeight(&fonts[font], (float)px);
	int asc, desc, gap;
	stbtt_GetFontVMetrics(&fonts[font], &asc, &desc, &gap);
	gs->ascent = (int)(asc * gs->scale + 0.5f);
	for (int k = 0; k < 95; k++) {
		Glyph *g = &gs->g[k];
		int adv, lsb;
		stbtt_GetCodepointHMetrics(&fonts[font], 32 + k, &adv, &lsb);
		g->advance = adv * gs->scale;
		g->bmp = stbtt_GetCodepointBitmap(&fonts[font], 0, gs->scale, 32 + k, &g->w, &g->h, &g->xoff, &g->yoff);
	}
	return gs;
}

int ui_text_width(int font, float size, const char *s)
{
	if (ui_retro()) return ui_retro_text_width(size, s);
	GlyphSet *gs = glyphs(font, size);
	if (!gs) return 0;
	float w = 0;
	for (const char *p = s; *p; p++) {
		int k = (unsigned char)*p - 32;
		if (k < 0 || k >= 95) k = '?' - 32;
		w += gs->g[k].advance;
		if (p[1]) w += stbtt_GetCodepointKernAdvance(&fonts[font], p[0], p[1]) * gs->scale;
	}
	return (int)(w + 0.5f);
}

static void draw_glyphs(UiCanvas *c, GlyphSet *gs, int x, int y, const char *s, uint32_t top, uint32_t bottom, int dx, int dy)
{
	float pen = (float)x;
	int base = y + gs->ascent;
	for (const char *p = s; *p; p++) {
		int k = (unsigned char)*p - 32;
		if (k < 0 || k >= 95) k = '?' - 32;
		Glyph *g = &gs->g[k];
		int gx = (int)(pen + 0.5f) + g->xoff + dx, gy = base + g->yoff + dy;
		for (int yy = 0; yy < g->h; yy++) {
			float t = (float)(gy + yy - y) / (float)(gs->px > 1 ? gs->px : 1);
			uint32_t col = lerp(top, bottom, t);
			for (int xx = 0; xx < g->w; xx++) {
				unsigned char a = g->bmp[yy * g->w + xx];
				if (a) ui_blend(c, gx + xx, gy + yy, with_alpha(col, a));
			}
		}
		pen += g->advance;
		if (p[1]) pen += stbtt_GetCodepointKernAdvance(&fonts[gs->font], p[0], p[1]) * gs->scale;
	}
}

/* the string's coverage into a mask, then shadow, outline (the mask grown) and fill:
 * three blends a pixel, however thick the outline */
static unsigned char *mask_a, *mask_b;
static size_t mask_cap;

int ui_text_ex(UiCanvas *c, int font, float size, int x, int y, const char *s, uint32_t top, uint32_t bottom,
	uint32_t outline, int outline_w, uint32_t shadow)
{
	/* Retro: the game's own letters, shaded as it shades them, in the colour of their top */
	if (ui_retro()) { (void)bottom; (void)shadow; return *s ? ui_retro_text(c, size, x, y, s, top, 0) : 0; }   /* (its own pens shade it) */
	GlyphSet *gs = glyphs(font, size);
	if (!gs || !*s) return 0;
	int tw = ui_text_width(font, size, s);
	int ow = (outline >> 24) ? outline_w : 0;
	int so = (shadow >> 24) ? (int)(size / 18) + 1 + ow / 2 : 0;
	int pad = ow + 2;
	int mw = tw + 2 * pad + (int)(size * 0.4f) + so, mh = (int)(gs->px * 1.45f) + 2 * pad + so;
	int ox = x - pad, oy = y - pad;
	size_t need = (size_t)mw * mh;
	if (need > mask_cap) {
		free(mask_a); free(mask_b);
		mask_a = (unsigned char *)malloc(need);
		mask_b = (unsigned char *)malloc(need);
		mask_cap = need;
	}
	memset(mask_a, 0, need);
	float pen = (float)pad;
	int base = pad + gs->ascent;
	for (const char *p = s; *p; p++) {
		int k = (unsigned char)*p - 32;
		if (k < 0 || k >= 95) k = '?' - 32;
		Glyph *g = &gs->g[k];
		int gx = (int)(pen + 0.5f) + g->xoff, gy = base + g->yoff;
		for (int yy = 0; yy < g->h; yy++) {
			int my = gy + yy;
			if (my < 0 || my >= mh) continue;
			for (int xx = 0; xx < g->w; xx++) {
				int mx = gx + xx;
				if (mx < 0 || mx >= mw) continue;
				unsigned char v = g->bmp[yy * g->w + xx];
				unsigned char *d = &mask_a[my * mw + mx];
				if (v > *d) *d = v;
			}
		}
		pen += g->advance;
		if (p[1]) pen += stbtt_GetCodepointKernAdvance(&fonts[font], p[0], p[1]) * gs->scale;
	}
	/* the outline: the mask grown by ow (rows, then columns; the corners rounded a little) */
	const unsigned char *outer = mask_a;
	if (ow > 0) {
		static unsigned char *tmp;
		static size_t tmp_cap;
		if (need > tmp_cap) { free(tmp); tmp = (unsigned char *)malloc(need); tmp_cap = need; }
		for (int yy = 0; yy < mh; yy++)
			for (int xx = 0; xx < mw; xx++) {
				unsigned char m = 0;
				for (int d = -ow; d <= ow; d++) {
					int q = xx + d;
					if (q >= 0 && q < mw && mask_a[yy * mw + q] > m) m = mask_a[yy * mw + q];
				}
				tmp[yy * mw + xx] = m;
			}
		for (int yy = 0; yy < mh; yy++)
			for (int xx = 0; xx < mw; xx++) {
				unsigned char m = 0;
				for (int d = -ow; d <= ow; d++) {
					int q = yy + d;
					if (q >= 0 && q < mh && tmp[q * mw + xx] > m) m = tmp[q * mw + xx];
				}
				mask_b[yy * mw + xx] = m;
			}
		outer = mask_b;
	}
	for (int yy = 0; yy < mh; yy++) {
		int cy = oy + yy;
		if (cy < 0 || cy >= c->h || cy < clip_top || cy >= clip_bottom) continue;
		float t = (float)(yy - pad) / (float)(gs->px > 1 ? gs->px : 1);
		uint32_t fill = lerp(top, bottom, t < 0 ? 0 : (t > 1 ? 1 : t));
		for (int xx = 0; xx < mw; xx++) {
			int cx = ox + xx;
			if (cx < 0 || cx >= c->w) continue;
			uint32_t *px = &c->px[cy * c->w + cx];
			if (so) {
				int sx = xx - so, sy = yy - so;
				if (sx >= 0 && sy >= 0) {
					unsigned char v = outer[sy * mw + sx];
					if (v) *px = blend(*px, with_alpha(shadow, v));
				}
			}
			if (ow > 0) { unsigned char v = outer[yy * mw + xx]; if (v) *px = blend(*px, with_alpha(outline, v)); }
			unsigned char v = mask_a[yy * mw + xx];
			if (v) *px = blend(*px, with_alpha(fill, v));
		}
	}
	return tw;
}

int ui_text(UiCanvas *c, int font, float size, int x, int y, const char *s, uint32_t argb)
{
	return ui_text_ex(c, font, size, x, y, s, argb, argb, 0, 0, UI_RGBA(0, 0, 0, 140));
}

float ui_text_fit(int font, float size, const char *s, int max_w)
{
	float f = size;
	while (f > size * 0.5f && ui_text_width(font, f, s) > max_w) f -= ui_retro() ? 10.0f : 1.0f;
	return f < size * 0.5f ? size * 0.5f : f;
}

void ui_text_center(UiCanvas *c, int font, float size, int cx, int y, const char *s, uint32_t argb)
{
	ui_text(c, font, size, cx - ui_text_width(font, size, s) / 2, y, s, argb);
}

/* the text as much of it as fits in max_w, ended with "..." when cut */
void ui_text_clip(int font, float size, const char *s, int max_w, char *out, size_t n)
{
	snprintf(out, n, "%s", s);
	if (ui_text_width(font, size, out) <= max_w) return;
	size_t len = strlen(out);
	while (len > 0) {
		out[--len] = 0;
		while (len > 0 && out[len - 1] == ' ') out[--len] = 0;   /* (no space before the dots) */
		char tmp[600];
		snprintf(tmp, sizeof(tmp), "%s...", out);
		if (ui_text_width(font, size, tmp) <= max_w) {
			/* (in the middle of a word: that word left out too, unless that loses a third of the line) */
			if (s[len] && s[len] != ' ') {
				size_t sp = len;
				while (sp > 0 && out[sp - 1] != ' ') sp--;
				if (sp > 0 && sp * 3 > len * 2) { out[sp - 1] = 0; snprintf(tmp, sizeof(tmp), "%s...", out); }
			}
			snprintf(out, n, "%s", tmp);
			return;
		}
	}
	snprintf(out, n, "...");
}

static int wrap(UiCanvas *c, int font, float size, int x, int y, int width, const char *s, uint32_t argb, int max_lines);

int ui_wrap(UiCanvas *c, int font, float size, int x, int y, int width, const char *s, uint32_t argb)
{
	return wrap(c, font, size, x, y, width, s, argb, 0);
}

int ui_wrap_lines(UiCanvas *c, int font, float size, int x, int y, int width, const char *s, uint32_t argb, int max_lines)
{
	return wrap(c, font, size, x, y, width, s, argb, max_lines > 0 ? max_lines : 1);
}

static int wrap(UiCanvas *c, int font, float size, int x, int y, int width, const char *s, uint32_t argb, int max_lines)
{
	char line[512];
	const char *p = s;
	int lh = ui_retro() ? 11 * ui_retro_scale(size) : (int)(size * 1.25f);   /* (Retro: the game's lines, close together) */
	int lines = 0;
	if (ui_retro() && c && !max_lines && !scroll.on) {
		/* (its box made to fit it: the lines counted first) */
		const int last = ui_wrap(NULL, font, size, x, y, width, s, argb);
		y = ui_retro_fit_box(c, x, y, last - y);
	}
	while (*p) {
		if (max_lines && ++lines == max_lines) {
			/* the last line allowed: the rest of the paragraph, cut to fit */
			char rest[512];
			size_t k = 0;
			while (p[k] && p[k] != '\n' && k < sizeof(rest) - 1) { rest[k] = p[k]; k++; }
			rest[k] = 0;
			const bool more = p[k] == '\n' && p[k + 1];
			if (more && k + 4 < sizeof(rest)) { strcat(rest, " ..."); }
			ui_text_clip(font, size, rest, width, line, sizeof(line));
			if (c) ui_text(c, font, size, x, y, line, argb);
			return y + lh;
		}
		int n = 0, last_space = -1;
		while (p[n] && p[n] != '\n') {
			char tmp[512];
			int m = n + 1 < 511 ? n + 1 : 511;
			memcpy(tmp, p, (size_t)m);
			tmp[m] = 0;
			if (ui_text_width(font, size, tmp) > width && last_space > 0) { n = last_space; break; }
			if (p[n] == ' ') last_space = n;
			n++;
		}
		int m = n < 511 ? n : 511;
		memcpy(line, p, (size_t)m);
		line[m] = 0;
		if (c) ui_text(c, font, size, x, y, line, argb);
		y += lh;
		p += n;
		while (*p == ' ' || *p == '\n') p++;
	}
	return y;
}

/* ---- images ------------------------------------------------------------------------- */
bool ui_image_load(const char *path, UiCanvas *out)
{
	int w, h, n;
	unsigned char *d = stbi_load(path, &w, &h, &n, 4);
	if (!d) return false;
	out->w = w;
	out->h = h;
	out->px = (uint32_t *)malloc((size_t)w * h * 4);
	for (int i = 0; i < w * h; i++)
		out->px[i] = UI_RGBA(d[i * 4], d[i * 4 + 1], d[i * 4 + 2], d[i * 4 + 3]);
	stbi_image_free(d);
	return true;
}

void ui_image_cover(UiCanvas *dst, const UiCanvas *img)
{
	float s = fmaxf((float)dst->w / img->w, (float)dst->h / img->h);
	float ox = (img->w * s - dst->w) / 2, oy = (img->h * s - dst->h) / 2;
	for (int y = 0; y < dst->h; y++) {
		int sy = (int)((y + oy) / s);
		if (sy >= img->h) sy = img->h - 1;
		for (int x = 0; x < dst->w; x++) {
			int sx = (int)((x + ox) / s);
			if (sx >= img->w) sx = img->w - 1;
			dst->px[y * dst->w + x] = img->px[sy * img->w + sx] | 0xff000000;
		}
	}
}

void ui_blit_scaled(UiCanvas *dst, const UiCanvas *img, float x, float y, float scale, int alpha, bool smooth)
{
	if (!img->px || scale <= 0 || alpha <= 0) return;
	int x0 = (int)x, y0 = (int)y, x1 = (int)(x + img->w * scale), y1 = (int)(y + img->h * scale);
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > dst->w) x1 = dst->w;
	if (y1 > dst->h) y1 = dst->h;
	if (y0 < clip_top) y0 = clip_top;
	if (y1 > clip_bottom) y1 = clip_bottom;
	const float inv = 1.0f / scale;
	for (int yy = y0; yy < y1; yy++) {
		float fy = (yy + 0.5f - y) * inv - (smooth ? 0.5f : 0.0f);
		for (int xx = x0; xx < x1; xx++) {
			float fx = (xx + 0.5f - x) * inv - (smooth ? 0.5f : 0.0f);
			uint32_t p;
			if (!smooth) {
				int sx = (int)fx, sy = (int)fy;
				if (sx < 0 || sy < 0 || sx >= img->w || sy >= img->h) continue;
				p = img->px[sy * img->w + sx];
			} else {
				int sx = (int)floorf(fx), sy = (int)floorf(fy);
				float ax = fx - sx, ay = fy - sy;
				float acc[4] = { 0, 0, 0, 0 };
				for (int k = 0; k < 4; k++) {
					int qx = sx + (k & 1), qy = sy + (k >> 1);
					if (qx < 0) qx = 0;
					if (qy < 0) qy = 0;
					if (qx >= img->w) qx = img->w - 1;
					if (qy >= img->h) qy = img->h - 1;
					uint32_t q = img->px[qy * img->w + qx];
					float wgt = ((k & 1) ? ax : 1 - ax) * ((k >> 1) ? ay : 1 - ay);
					float a = (q >> 24) / 255.0f * wgt;
					acc[0] += a;
					acc[1] += ((q >> 16) & 255) * a;
					acc[2] += ((q >> 8) & 255) * a;
					acc[3] += (q & 255) * a;
				}
				if (acc[0] <= 0.001f) continue;
				p = ((uint32_t)(acc[0] * 255.0f + 0.5f) << 24) | ((uint32_t)(acc[1] / acc[0]) << 16) |
					((uint32_t)(acc[2] / acc[0]) << 8) | (uint32_t)(acc[3] / acc[0]);
			}
			if (!(p >> 24)) continue;
			uint32_t *d = &dst->px[yy * dst->w + xx];
			*d = blend(*d, alpha >= 255 ? p : with_alpha(p, alpha));
		}
	}
}
