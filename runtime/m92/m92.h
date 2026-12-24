/*
 * m92.h - the Irem M92 board as Hook uses it (M92-D-A ROM board).
 *
 * After MAME's src/mame/irem/m92.cpp / m92_v.cpp (BSD-3-Clause, Bryan
 * McPhail) and the devices they use: the memory and port maps, the uPD71059
 * (8259) interrupt controller, the GA21/GA22 video, the sound latches, and
 * MAME's scheduling of the two CPUs between timer events.
 */
#ifndef HOOK_M92_H
#define HOOK_M92_H

#include <stdint.h>
#include <stdbool.h>
#include "../cpu/nec.h"

#ifdef __cplusplus
extern "C" {
#endif

#define M92_MAIN_CLOCK 9000000u          /* 18 MHz / 2 */
#define M92_SOUND_XTAL 14318181u
#define M92_PIXEL_CLOCK 6666666u         /* 26.666666 MHz / 4 */
#define M92_HTOTAL 424
#define M92_VTOTAL 262
#define M92_VIS_X0 80
#define M92_VIS_X1 400
#define M92_VIS_Y0 8
#define M92_VIS_Y1 248
#define M92_SCREEN_W 320
#define M92_SCREEN_H 240

#define ATTO_PER_SEC 1000000000000000000LL

typedef struct Pic8259 {
	uint8_t state;              /* 0 ICW1, 1 ICW2, 2 ICW3, 3 ICW4, 4 READY */
	uint8_t irr, isr, imr, prio, irq_lines;
	uint8_t level_trig_mode, vector_size, cascade, icw4_needed, auto_eoi, is_x86, nested, mode;
	uint8_t base, vector_addr_low, vector_addr_high, slave, ocw3;
	int8_t current_level;
	uint8_t inta_sequence;
	uint8_t out;
	uint8_t update_pending;
} Pic8259;

typedef struct M92Latch {
	uint8_t value;
	uint8_t written;
} M92Latch;

/* inputs, active low as on the board */
typedef struct M92Inputs {
	uint16_t p1_p2;     /* port 0x00 */
	uint16_t coins;     /* port 0x02 low byte (bit 7 = DMA busy, supplied by the board); bits 12-15: a third button for
	                     * each player, 1 = pressed (not the arcade's: they pull down bits 4-7 of port 0x03, which the
	                     * game reads and ignores, for the frontend's Plus rules to find at E00F5) */
	uint16_t dsw;       /* port 0x04 */
	uint16_t dsw3;      /* port 0x03 (high byte of 0x02) */
	uint16_t p3_p4;     /* port 0x06 */
} M92Inputs;

struct M92Sound;

#define M92_MAX_EVENTS 16

typedef struct M92Event {
	int64_t when;       /* attoseconds from the start of the frame */
	int kind;
	int param;
} M92Event;

/* how a frame's picture is made (M92.renderer) */
enum {
	M92_RENDER_BOARD,       /* the video chips imitated line range by line range (m92_video.c): the reference */
	M92_RENDER_NATIVE,      /* the frame drawn whole from the chips' captured state (runtime/native/nv_video.c) */
	M92_RENDER_COMPARE,     /* both: the board's picture shown, the native one checked against it (M92.nv's counts) */
};
struct NvVideo;

typedef struct M92 {
	/* --- state saved in save states starts here --- */
	NecCpu main;
	uint8_t ram[0x10000];           /* E0000-EFFFF */
	uint8_t vram[0x10000];          /* D0000-DFFFF */
	uint16_t spriteram[0x1000];
	uint16_t spriteram_buffer[0x800];
	uint16_t paletteram[0x2000];    /* the CPU-side palette RAM */
	uint16_t palette[0x2000];       /* the palette device's entries (xBGR_555) */
	uint16_t dmacontrol[8];
	uint16_t videocontrol;
	int32_t raster_irq_position;
	uint8_t dma_busy;
	uint16_t pf_vram_base[3];
	uint16_t pf_control[3][4];
	uint16_t pf_master_control[4];
	uint16_t coin_counter;
	Pic8259 pic;
	M92Latch soundlatch, soundlatch2;
	uint8_t sound_reset;            /* 1: the sound CPU is held in reset */
	uint8_t mod[0x200];             /* not the board's: what the frontend's changed rules remember between frames (saved with the rest) */

	/* scheduling */
	int64_t frame_time;             /* scheduler base time within the frame */
	int64_t main_time;              /* main CPU local time within the frame */
	int64_t sound_time;
	int scanline;                   /* the next scanline whose timer fires */
	M92Event events[M92_MAX_EVENTS];
	int nevents;
	uint64_t frame_number;
	int last_rendered_line;         /* video: lines below this are drawn */
	/* --- end of saved state --- */

	M92Inputs in;
	bool (*line_call)(struct M92 *m);   /* called at the board's next events (each line, at the least) within a frame until it returns true
	                                 * or takes itself away; set before a frame, done with by its end (so never part of a state) */
	const uint8_t *rom;             /* main program region, 1 MB */
	const uint8_t *gfx1;            /* tiles, 1 MB */
	const uint8_t *gfx2;            /* sprites, 4 MB */
	NecBus bus;
	struct M92Sound *snd;

	/* the finished picture: 320 x 240 palette indexes into palette[] */
	uint16_t frame_index[M92_SCREEN_W * M92_SCREEN_H];
	uint32_t frame_rgb[M92_SCREEN_W * M92_SCREEN_H];   /* 0x00RRGGBB */
	uint8_t pri_bitmap[M92_SCREEN_W * M92_SCREEN_H];
	uint32_t pen_rgb[0x2000];
	bool frame_ready;
	uint32_t layer_mask;            /* debug: bit 0-2 playfields, bit 3 sprites */
	bool main_held;                 /* the jukebox: the main CPU stands still, the sound board plays */
	uint32_t sound_num, sound_den;  /* the sound board's clock against the main board's (m92_set_sound_clock); 0: the same */
	uint32_t main_speed;            /* the main CPU's clock, times the board's (m92_set_main_speed; 0 or 1: the board's) */
	bool no_draw;                   /* the frame is run but not drawn (one run again after a correction online: nobody sees it,
	                                 * and drawing is two thirds of a frame's work). The game cannot tell: drawing changes nothing it reads */
	bool no_tunes;                  /* recordings: the game's commands to play a tune (1-0x1F) never reach the sound board: effects only */
	uint8_t renderer;               /* M92_RENDER_*. Drawing changes nothing the game reads, so replays and online play do not
	                                 * depend on it */
	uint8_t render_split;           /* tests: the picture is also drawn up to every this many lines (as at a raster interrupt),
	                                 * so frames have many bands; 0: only where the board draws */
	struct NvVideo *nv;             /* the native renderer's frame and planes (made when first needed) */
	uint8_t *power_on_state;        /* the whole saved state just after the first reset: every later reset starts from it, so a
	                                 * board that has been running (menus, the title screen's art and music, another game) begins
	                                 * exactly as a fresh one. Online matches and replays depend on it */
} M92;

/* the board */
void m92_init(M92 *m, const uint8_t *maincpu, const uint8_t *gfx1, const uint8_t *gfx2);
void m92_reset(M92 *m);
/* the program ROM the main CPU reads from now on (1 MB, laid out as the original): changed tables and scripts.
 * The translated code is not changed by it; only what the program reads */
void m92_set_program(M92 *m, const uint8_t *rom);
/* another version's programs were copied into the ROM buffers the board was made with: use their translations */
void m92_programs_changed(M92 *m, const uint8_t *maincpu);
/* The 64 KB at C0000 are on the board a mirror of the program's first 64 KB (another game's protection reads it
 * there; this one never does). They can be given other bytes to read: room for scripts and tables that have none in
 * the program itself. NULL: the mirror again (as m92_set_program leaves it). */
void m92_set_program_extra(M92 *m, const uint8_t *block);
/* The sound board's clock as num/den of the main board's (1/1 on the real board). A game played faster than it was
 * made (more of its frames to a second) gives the sound board num/den = one over that rate: then the sound board
 * still runs at its own speed against the listener's clock, and the music has its tempo and pitch. The two boards
 * talk through their latches as ever; all that changes is how much each does between the other's words. */
void m92_set_sound_clock(M92 *m, uint32_t num, uint32_t den);
/* No slowdown: the main CPU `speed` times as fast as the board's (1: the board's). The game then finishes each frame's
 * work in time where the board drops frames; everything else (the screen's timing, the sound) keeps the board's time. */
void m92_set_main_speed(M92 *m, uint32_t speed);
void m92_run_frame(M92 *m);
/* the jukebox: after m92_reset, hold the main CPU and give the sound board
 * commands as the game would (a tune or a sound by its number) */
void m92_sound_command(M92 *m, uint8_t command);

/* save states: the region of M92 between `main` and `frame_number` */
size_t m92_state_size(void);
void m92_state_save(const M92 *m, uint8_t *out);
void m92_state_load(M92 *m, const uint8_t *in);

/* video (m92_video.c) */
void m92_video_reset(M92 *m);
void m92_video_invalidate_gfx(void);
void m92_sprite_image(M92 *m, unsigned code, int numcols, int numrows, int flipx, unsigned color, uint32_t *out);   /* 16*numcols wide */
void m92_render_lines(M92 *m, int y0, int y1);   /* bitmap rows [y0, y1) */
void m92_finish_frame(M92 *m);
void m92_palette_write(M92 *m, unsigned offset, uint16_t data, uint16_t mask);
/* a sprite tile as decoded (256 pens, a byte each); and one put in its place: only the decoded copy
 * changes, until m92_video_invalidate_gfx() (for pictures made at run time in tiles the game leaves empty) */
const uint8_t *m92_sprite_tile(M92 *m, unsigned code);
void m92_sprite_tile_put(M92 *m, unsigned code, const uint8_t *pens);
/* a playfield tile: its 8 x 8 pens; and one given new pens (a tile of the frontend's own, in a place the game leaves empty) */
const uint8_t *m92_tile(M92 *m, unsigned code);
void m92_tile_put(M92 *m, unsigned code, const uint8_t *pens);
int m92_playfield_image(M92 *m, int layer, uint32_t *out);   /* out: 1024x512 at most; returns the width (512 or 1024) */

/* debugging: tell of every write (and, with reads, read) of work RAM in
 * [lo, hi] (E0000-EFFFF); the program counter is exact only with the
 * interpreter (the translated code keeps it at block ends). NULL: no more */
typedef void (*M92WatchFn)(M92 *m, uint32_t addr, int write, uint8_t before, uint8_t now);
void m92_watch(M92 *m, uint32_t lo, uint32_t hi, bool reads, M92WatchFn fn);

/* internals shared with the sound side */
void m92_pic_set_irq(M92 *m, int irq, int state);
void m92_sync_soundlatch2(M92 *m, uint8_t data);   /* written by the sound CPU */
extern void (*m92_sound_log)(M92 *m, uint8_t command);   /* debugging: each command to the sound board */
/* debugging: the sound board's reset (kind 1 held, 2 released) and its answers (3, value), with their time in the frame */
extern void (*m92_sound_trace)(M92 *m, int kind, unsigned value, int64_t when);
int64_t m92_frame_attos(void);

#ifdef __cplusplus
}
#endif
#endif
