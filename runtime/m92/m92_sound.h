/* m92_sound.h - Hook's sound board: V35, YM2151 (ymfm), Irem GA20 */
#ifndef HOOK_M92_SOUND_H
#define HOOK_M92_SOUND_H

#include <stdint.h>
#include <stddef.h>
#include "../cpu/nec.h"
#include "../cpu/v35.h"

#ifdef __cplusplus
extern "C" {
#endif

struct M92;

#define M92_YM_CLOCK 3579545u            /* 14.318181 MHz / 4 */
#define M92_AUDIO_RATE 55930             /* YM2151 sample rate: clock / 64 */
#define M92_AUDIO_RING 16384

typedef struct Ga20Channel {
	uint32_t rate, pos, end;
	int32_t counter;
	uint32_t volume;
	uint8_t play;
} Ga20Channel;

typedef struct M92Sound {
	/* --- saved state --- */
	NecCpu cpu;
	V35Ext ext;
	uint8_t ram[0x4000];          /* A0000-A3FFF */
	uint8_t ga20_regs[0x20];
	Ga20Channel ga20[4];
	int64_t time;                  /* V35 local time, attoseconds within the frame */
	int64_t ym_timer[2];           /* when each YM2151 timer expires, or INT64_MAX */
	int64_t ym_busy_end;
	int64_t tick_time;             /* when the next GA20 sample (1/4 of the YM clock) is due */
	uint32_t tick_phase;           /* GA20 samples since the last YM2151 sample (0-15) */
	int32_t ga20_acc;
	uint8_t ym_irq;
	uint8_t ym_save[8192];          /* the YM2151's own state (ymfm save_restore) */
	uint32_t ym_save_len;
	int64_t deferred_when[4];
	uint8_t deferred_kind[4], deferred_param[4];
	uint8_t ndeferred;
	/* --- end of saved state --- */

	struct M92 *board;
	/* which sound driver runs: M92_SOUND_BOARD (the V35 runs its program) or M92_SOUND_NATIVE (the program's
	 * work done in native code, runtime/native/ns_sound.c, on the same RAM and chips) */
	uint8_t driver;
	uint8_t want_driver;           /* asked for: made at the next moment both can hand over (the V35 idle) */
	uint8_t ns_mute_music;         /* native: the music's notes are not started (a replacement plays instead) */
	struct NsReplace *repl;        /* native: replacement music, effects and samples (runtime/native/ns_replace.h) */
	const struct NsWav *ga20_repl[4];   /* a GA20 channel playing a replacement for its sample */
	uint32_t ga20_repl_start[4], ga20_repl_len[4];
	uint8_t is_twin;               /* a native copy fed the board's commands (compare): talks to nobody */
	struct M92Sound *twin;         /* compare: that copy, checked against this board after each frame */
	struct M92SoundCompare *cmp;
	const uint8_t *decrypt;
	const uint8_t *rom;            /* 128 KB program */
	const uint8_t *samples;        /* 512 KB GA20 samples */
	NecBus bus;
	void *ym;                      /* the ymfm chip (m92_ym.cpp) */
	int executing;
	/* the mixed output, mono, at M92_AUDIO_RATE */
	float ring[M92_AUDIO_RING];
	uint32_t ring_w, ring_r;
	float volume;
	uint8_t mute;
	/* debugging: YM2151 samples made and a checksum of its writes */
	uint64_t dbg_samples, dbg_writes, dbg_base;
} M92Sound;

/* sound drivers */
enum { M92_SOUND_BOARD, M92_SOUND_NATIVE, M92_SOUND_COMPARE };
/* COMPARE: the board plays, and a native copy run beside it is checked against it (m92_sound_compare_report) */
void m92_sound_set_driver(M92Sound *s, int driver);
int m92_sound_driver(M92Sound *s);           /* the one asked for */
int m92_sound_native_supported(M92Sound *s);
/* compare: frames whose sound RAM was checked, those that differed (the first), YM2151 writes matched, those
 * that differed, the board's audio and the difference's energy. Returns the number of differences */
typedef struct M92SoundCompare {
	uint64_t frames_checked, frames_differing, first_differing;
	uint64_t ym_writes, ym_differing, first_ym_differing;
	uint64_t ga_writes, ga_differing;
	double signal, noise;
	uint64_t frame;
	/* each chip write since the last check: (register << 8 | data), board's and the copy's */
	uint32_t ym_board[8192], ym_twin[8192];
	uint32_t nym_board, nym_twin;
	uint32_t ga_board[2048], ga_twin[2048];
	uint32_t nga_board, nga_twin;
	uint32_t audio_mark;
	uint8_t synced;               /* the copy has the board's state (it takes it at a quiet moment) */
	uint8_t ym_reg[2];            /* the YM2151 register each was last given */
	uint8_t resync_pending;       /* the chips' writes went out of step: it takes the board's state again */
	uint16_t first_offset;        /* the first difference in RAM: where, the board's byte and the copy's */
	uint8_t first_board, first_twin;
	int verbose;                  /* every difference to stderr */
} M92SoundCompare;
uint64_t m92_sound_compare_report(M92Sound *s, char *out, size_t max);
void m92_sound_frame_end(M92Sound *s);   /* after each frame: compare, and a driver switch asked for */
/* for the native driver: the board's sound bus (A8000-A8047: the GA20, the YM2151, the latches) */
uint8_t m92_sound_bus_read8(M92Sound *s, uint32_t addr);
void m92_sound_bus_write8(M92Sound *s, uint32_t addr, uint8_t data);
void m92_ns_schedule_answer(M92Sound *s, int warm);

M92Sound *m92_sound_create(struct M92 *board, const uint8_t *rom, const uint8_t *samples, const uint8_t *decrypt);
void m92_sound_reset(M92Sound *s);       /* the V35 reset line */
void m92_sound_program_changed(M92Sound *s);   /* its ROM now holds another version's program */
void m92_sound_power_on(M92Sound *s);    /* the whole board */
/* each write to the YM2151 (offset 0 address, 1 data), timed by s->dbg_samples (55,930 a second) */
extern void (*m92_ym_log)(M92Sound *s, unsigned offset, uint8_t data);
/* each write to the GA20 (register 0-31), timed the same way */
extern void (*m92_ga20_log)(M92Sound *s, unsigned offset, uint8_t data);
int64_t m92_sound_run(M92Sound *s, int64_t target);
void m92_sound_idle(M92Sound *s, int64_t target);
int64_t m92_sound_now(M92Sound *s);
void m92_sound_abort_slice(M92Sound *s);
void m92_sound_rebase(M92Sound *s, int64_t frame_attos);
void m92_sound_set_latch_irq(M92Sound *s, int state);
int64_t m92_sound_next_event(M92Sound *s);
void m92_sound_fire_due(M92Sound *s, int64_t now);
void m92_sound_flush(M92Sound *s, int64_t now);   /* generate audio up to `now` */
size_t m92_sound_take(M92Sound *s, float *out, size_t max);
size_t m92_sound_available(M92Sound *s);

size_t m92_sound_state_size(void);
void m92_sound_state_save(M92Sound *s, uint8_t *out);
void m92_sound_state_load(M92Sound *s, const uint8_t *in);

/* m92.c */
uint8_t m92_soundlatch_read(struct M92 *m);
void m92_soundlatch_ack(struct M92 *m);

/* the ymfm glue (m92_ym.cpp) */
void *ym2151_create(M92Sound *s);   /* s null: a chip on its own (no board, no timers) */
void ym2151_destroy(void *ym);
void ym2151_reset(void *ym);
void ym2151_write(void *ym, unsigned offset, uint8_t data);
uint8_t ym2151_read(void *ym, unsigned offset);
void ym2151_generate(void *ym, int32_t *l, int32_t *r);
void ym2151_mode_write(void *ym, uint8_t data);
void ym2151_check_interrupts(void *ym);
void ym2151_timer_expired(void *ym, unsigned tnum);
uint32_t ym2151_save(void *ym, uint8_t *out, uint32_t max);
void ym2151_load(void *ym, const uint8_t *in, uint32_t len);
/* callbacks from the glue */
void m92_ym_set_timer(M92Sound *s, unsigned tnum, int32_t clocks);
void m92_ym_update_irq(M92Sound *s, int asserted);
void m92_ym_set_busy_end(M92Sound *s, uint32_t clocks);
int m92_ym_is_busy(M92Sound *s);
void m92_ym_defer(M92Sound *s, int kind, uint8_t param);

#ifdef __cplusplus
}
#endif
#endif
