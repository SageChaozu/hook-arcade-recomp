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
