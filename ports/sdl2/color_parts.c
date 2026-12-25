/* color_parts.c - which part of a character each dot is of (see color_parts.h) */
#include "color_parts.h"
#include "color_parts_data.h"
#include <stdlib.h>
#include <string.h>

static uint8_t *tiles[0x8000];
static uint8_t most[5][16];

const uint8_t *color_parts(unsigned tile) { return tiles[tile & 0x7fff]; }
const uint8_t *const *color_parts_table(void) { return (const uint8_t *const *)tiles; }
int color_part_most(int ch, int pen)
{
	/* (Pockets's skin has the yellow of the waistcoat and the browns of the shoes: when they cannot be told apart, it is the skin) */
	if (ch == 3 && (0x6120 >> (pen & 15) & 1)) return 0;
	return ch >= 0 && ch < 5 ? most[ch][pen & 15] : 0;
}

void color_parts_put(unsigned tile, const uint8_t part[256])
{
	uint8_t **t = &tiles[tile & 0x7fff];
	bool any = false;
	for (int i = 0; i < 256; i++) any |= part[i] != 0;
	if (!any) { free(*t); *t = NULL; return; }
	if (!*t) *t = (uint8_t *)malloc(256);
	if (*t) memcpy(*t, part, 256);
}

/* The part of a dot: its pen's usual one, then each box of the picture it is in that may have that pen, the later over the
 * earlier. (x from the picture's centre line, h up from the floor line) */
static int part_of(int ch, const uint8_t *box, int boxes, int x, int h, int pen)
{
	int part = (int)(part_usual[ch] >> (2 * pen) & 3);
	for (; boxes--; box += 4) {
		const int q = box[2] >> 7 | (box[3] >> 7) << 1, x0 = (int8_t)box[0], h0 = box[1] - 24;
		if (x >= x0 && x < x0 + (box[2] & 127) && h >= h0 && h < h0 + (box[3] & 127) && (part_may[ch][q] >> pen & 1)) part = q;
	}
	return part;
}

#define W 208
#define H 192
void color_parts_init(M92 *m, const uint8_t *rom)
{
	for (int i = 0; i < 0x8000; i++) { free(tiles[i]); tiles[i] = NULL; }
	uint32_t count[5][16][4];
	memset(count, 0, sizeof(count));
	/* a dot of a tile that another covers in one picture is seen in another: those seen count first (2), else as it lies (1) */
	uint8_t *known = (uint8_t *)calloc(0x8000, 256);
	uint32_t *over = (uint32_t *)malloc(W * H * sizeof(*over));   /* the dot of a tile that is on top there + 1 */
	if (!known || !over) { free(known); free(over); return; }
	const uint8_t *p = part_pictures;
	for (int ch = 0; ch < 5; ch++)
		for (int n = 0; n < part_npictures[ch]; n++) {
			const unsigned def = p[0] | (unsigned)p[1] << 8;
			const int boxes = p[2];
			const uint8_t *box = p + 3;
			p = box + 4 * boxes;
			const uint32_t seg = (def & 1) ? 0x70400u : 0x60400u;
			memset(over, 0, W * H * sizeof(*over));
			for (int pass = 0; pass < 2; pass++) {
				uint32_t e = seg + (def & ~1u) + 2;
				const int entries = rom[seg + def];
				for (int i = 0; i < entries && e + 8 < 0x100000; i++, e += 8) {
					const int yoff = (int16_t)(rom[e] | rom[e + 1] << 8), xoff = (int16_t)(rom[e + 2] | rom[e + 3] << 8);
					const unsigned code = (unsigned)(rom[e + 4] | rom[e + 5] << 8), attr = (unsigned)(rom[e + 6] | rom[e + 7] << 8);
					const int rows = 1 << ((attr >> 1) & 3), cols = 1 << ((attr >> 3) & 3), fx = (attr >> 8) & 1, fy = (attr >> 9) & 1;
					for (int col = 0; col < cols; col++)
						for (int r = 0; r < rows; r++) {
							const unsigned tile = (code + 8u * (unsigned)col + (unsigned)(fy ? r : rows - 1 - r)) & 0x7fff;
							const uint8_t *t = m92_sprite_tile(m, tile);
							const int tx = xoff + 16 * (fx ? cols - 1 - col : col), base = yoff + 16 * r;
							for (int py = 0; py < 16; py++)
								for (int px = 0; px < 16; px++) {
									const int at = (fy ? 15 - py : py) * 16 + (fx ? 15 - px : px), pen = t[at], x = tx + px, h = base + 15 - py;
									const int c = x + 104, row = 167 - h;
									if (!pen || c < 0 || c >= W || row < 0 || row >= H) continue;
									const uint32_t me = tile * 256u + (unsigned)at + 1;
									if (!pass) { over[row * W + c] = me; continue; }
									const uint8_t seen = over[row * W + c] == me ? 2 : 1;
									const int part = part_of(ch, box, boxes, x, h, pen);
									if (seen == 2) count[ch][pen][part]++;
									if (known[me - 1] >= seen) continue;
									known[me - 1] = seen;
									if (!tiles[tile]) {
										if (!part) continue;
										if (!(tiles[tile] = (uint8_t *)calloc(1, 256))) continue;
									}
									tiles[tile][at] = (uint8_t)part;
								}
						}
					if (cols > 1) { i += cols - 1; e += 8u * (unsigned)(cols - 1); }
				}
			}
		}
	free(known);
	free(over);
	for (int ch = 0; ch < 5; ch++)
		for (int pen = 0; pen < 16; pen++) {
			most[ch][pen] = 0;
			for (int q = 1; q < 4; q++) if (count[ch][pen][q] > count[ch][pen][most[ch][pen]]) most[ch][pen] = (uint8_t)q;
		}
}
