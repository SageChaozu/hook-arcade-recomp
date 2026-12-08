/*
 * m92_sound.c - Hook's sound board: the V35 and its memory map, the sound
 * latches' sound side, the YM2151 (through ymfm) and the Irem GA20 (after
 * MAME iremga20.cpp, BSD-3-Clause), with their streams kept up to date to
 * the V35's local time as MAME's are.
 */
#include "m92_sound.h"
#include "m92.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define SOUND_XTAL 14318181u
#define YM_ATTOS_PER_CLOCK (ATTO_PER_SEC / M92_YM_CLOCK)
#define TICK_ATTOS (YM_ATTOS_PER_CLOCK * 4)     /* one GA20 sample */
#define STATE_BEGIN offsetof(M92Sound, cpu)
#define STATE_END offsetof(M92Sound, board)

static int64_t attos_per_cycle(M92Sound *s)
{
	unsigned pck = v35_clock_divider(&s->cpu);
	return ATTO_PER_SEC / (SOUND_XTAL / pck);
}

int64_t m92_sound_now(M92Sound *s)
{
	if (!s->executing)
		return s->time;
	int32_t done = s->cpu.slice_cycles - s->cpu.icount;
	return s->time + (int64_t)done * attos_per_cycle(s);
}

void m92_sound_abort_slice(M92Sound *s)
{
	if (s->executing)
		v35_abort_slice(&s->cpu);
}

/* ---- the streams ---------------------------------------------------------------- */
static void ga20_step(M92Sound *s)
{
	int32_t out = 0;
	for (int i = 0; i < 4; i++) {
		Ga20Channel *ch = &s->ga20[i];
		if (!ch->play) continue;
		int sample = s->samples[ch->pos & 0x7ffff];
		if (sample == 0x00) {
			ch->play = 0;
		} else {
			out += (sample - 0x80) * (int32_t)ch->volume;
			ch->counter--;
			if (ch->counter <= (int32_t)ch->rate) {
				ch->pos++;
				ch->counter = 0x100;
			}
		}
	}
	s->ga20_acc += out;
}

void m92_sound_flush(M92Sound *s, int64_t now)
{
	while (s->tick_time <= now) {
		ga20_step(s);
		s->tick_time += TICK_ATTOS;
		if (++s->tick_phase == 16) {
			int32_t l, r;
			ym2151_generate(s->ym, &l, &r);
			s->dbg_samples++;
			/* speaker: YM2151 both outputs at 0.40, GA20 at 1.0 (MAME stream scales) */
			float v = 0.40f * ((float)l / 32768.0f) + 0.40f * ((float)r / 32768.0f) +
				((float)s->ga20_acc / 16.0f) / (32768.0f * 4.0f);
			s->ga20_acc = 0;
			s->tick_phase = 0;
			s->ring[s->ring_w % M92_AUDIO_RING] = v;
			s->ring_w++;
			if (s->ring_w - s->ring_r > M92_AUDIO_RING)
				s->ring_r = s->ring_w - M92_AUDIO_RING;
		}
	}
}

size_t m92_sound_available(M92Sound *s) { return s->ring_w - s->ring_r; }

size_t m92_sound_take(M92Sound *s, float *out, size_t max)
{
	size_t n = 0;
	while (n < max && s->ring_r != s->ring_w) {
		out[n++] = s->ring[s->ring_r % M92_AUDIO_RING];
		s->ring_r++;
	}
	return n;
}

/* ---- GA20 registers -------------------------------------------------------------- */
static void ga20_write(M92Sound *s, unsigned offset, uint8_t data)
{
	m92_sound_flush(s, m92_sound_now(s));
	offset &= 0x1f;
	if (m92_ga20_log) m92_ga20_log(s, offset, data);
	s->ga20_regs[offset] = data;
	int ch = offset >> 3;
	switch (offset & 7) {
	case 4: s->ga20[ch].rate = data; break;
	case 5: s->ga20[ch].volume = (data * 256u) / (data + 10u); break;
	case 6:
		if (data & 2) {
			s->ga20[ch].play = 1;
			s->ga20[ch].pos = (uint32_t)(s->ga20_regs[ch << 3 | 0] | s->ga20_regs[ch << 3 | 1] << 8) << 4;
			s->ga20[ch].end = (uint32_t)(s->ga20_regs[ch << 3 | 2] | s->ga20_regs[ch << 3 | 3] << 8) << 4;
			s->ga20[ch].counter = 0x100;
		} else {
			s->ga20[ch].play = 0;
		}
		break;
	}
}

static uint8_t ga20_read(M92Sound *s, unsigned offset)
{
	m92_sound_flush(s, m92_sound_now(s));
	offset &= 0x1f;
	if ((offset & 7) == 7)
		return s->ga20[offset >> 3].play;
	return 0;
}

/* ---- YM2151 glue callbacks --------------------------------------------------------- */
static int64_t ym_now(M92Sound *s) { return m92_sound_now(s); }

void m92_ym_set_timer(M92Sound *s, unsigned tnum, int32_t clocks)
{
	if (clocks >= 0)
		s->ym_timer[tnum & 1] = ym_now(s) + (int64_t)clocks * YM_ATTOS_PER_CLOCK;
	else
		s->ym_timer[tnum & 1] = INT64_MAX;
}

void m92_ym_update_irq(M92Sound *s, int asserted)
{
	s->ym_irq = (uint8_t)asserted;
	v35_set_intp(&s->cpu, 0, asserted);
}

void m92_ym_set_busy_end(M92Sound *s, uint32_t clocks)
{
	s->ym_busy_end = ym_now(s) + (int64_t)clocks * YM_ATTOS_PER_CLOCK;
}

int m92_ym_is_busy(M92Sound *s) { return ym_now(s) < s->ym_busy_end; }

void m92_ym_defer(M92Sound *s, int kind, uint8_t param)
{
	if (s->ndeferred >= 4) {
		/* never more than a couple in flight; apply the oldest now */
		if (s->deferred_kind[0] == 1) ym2151_mode_write(s->ym, s->deferred_param[0]);
		else ym2151_check_interrupts(s->ym);
		memmove(&s->deferred_when[0], &s->deferred_when[1], sizeof(s->deferred_when[0]) * 3);
		memmove(&s->deferred_kind[0], &s->deferred_kind[1], 3);
		memmove(&s->deferred_param[0], &s->deferred_param[1], 3);
		s->ndeferred--;
	}
	s->deferred_when[s->ndeferred] = ym_now(s);
	s->deferred_kind[s->ndeferred] = (uint8_t)kind;
	s->deferred_param[s->ndeferred] = param;
	s->ndeferred++;
	m92_sound_abort_slice(s);
}

/* ---- the V35's memory map ------------------------------------------------------------ */
static uint16_t snd_read16(void *ctx, uint32_t a, uint16_t mask)
{
	M92Sound *s = (M92Sound *)ctx;
	if (a >= 0xa8000 && a < 0xa8040) {
		if (mask & 0x00ff) return ga20_read(s, (a - 0xa8000) >> 1);
		return 0;
	}
	if (a >= 0xa8040 && a < 0xa8044) {
		if (mask & 0x00ff) {
			m92_sound_flush(s, m92_sound_now(s));
			return ym2151_read(s->ym, (a - 0xa8040) >> 1);
		}
		return 0;
	}
	if (a == 0xa8044) {
		if (mask & 0x00ff) return m92_soundlatch_read(s->board);
		return 0;
	}
	return 0;
}

static void snd_write16(void *ctx, uint32_t a, uint16_t data, uint16_t mask)
{
	M92Sound *s = (M92Sound *)ctx;
	if (!(mask & 0x00ff))
		return;
	if (a >= 0xa8000 && a < 0xa8040) { ga20_write(s, (a - 0xa8000) >> 1, (uint8_t)data); return; }
	if (a >= 0xa8040 && a < 0xa8044) {
		m92_sound_flush(s, m92_sound_now(s));
		s->dbg_writes = s->dbg_writes * 1000003u + (uint64_t)((a << 8) | (data & 0xff)) * 31u + (s->dbg_samples - s->dbg_base);
		ym2151_write(s->ym, (a - 0xa8040) >> 1, (uint8_t)data);
		if (m92_ym_log) m92_ym_log(s, (a - 0xa8040) >> 1, (uint8_t)data);
		return;
	}
	if (a == 0xa8044) { m92_soundlatch_ack(s->board); return; }
	if (a == 0xa8046) { m92_sync_soundlatch2(s->board, (uint8_t)data); return; }
}

/* ---- the scheduler's view -------------------------------------------------------------- */
int64_t m92_sound_next_event(M92Sound *s)
{
	int64_t t = s->ym_timer[0] < s->ym_timer[1] ? s->ym_timer[0] : s->ym_timer[1];
	for (int i = 0; i < s->ndeferred; i++)
		if (s->deferred_when[i] < t) t = s->deferred_when[i];
	return t;
}

void m92_sound_fire_due(M92Sound *s, int64_t now)
{
	for (;;) {
		int which = -1;
		int64_t best = INT64_MAX;
		for (int i = 0; i < s->ndeferred; i++)
			if (s->deferred_when[i] <= now && s->deferred_when[i] < best) { best = s->deferred_when[i]; which = 10 + i; }
		for (int t = 0; t < 2; t++)
			if (s->ym_timer[t] <= now && s->ym_timer[t] < best) { best = s->ym_timer[t]; which = t; }
		if (which < 0) break;
		int64_t saved = s->time;
		/* callbacks during the event see the event's time */
		s->time = best > s->time ? best : s->time;
		m92_sound_flush(s, best);
		if (which >= 10) {
			int i = which - 10;
			if (s->deferred_kind[i] == 1) ym2151_mode_write(s->ym, s->deferred_param[i]);
			else ym2151_check_interrupts(s->ym);
			for (int j = i; j + 1 < s->ndeferred; j++) {
				s->deferred_when[j] = s->deferred_when[j + 1];
				s->deferred_kind[j] = s->deferred_kind[j + 1];
				s->deferred_param[j] = s->deferred_param[j + 1];
			}
			s->ndeferred--;
		} else {
			s->ym_timer[which] = INT64_MAX;
			ym2151_timer_expired(s->ym, (unsigned)which);
		}
		s->time = saved;
	}
}

int64_t m92_sound_run(M92Sound *s, int64_t target)
{
	int64_t apc = attos_per_cycle(s);
	if (s->time >= target)
		return target;
	int64_t cycles = (target - s->time) / apc;
	if (cycles <= 0)
		return target;
	s->executing = 1;
	int ran = v35_run_slice(&s->cpu, (int)cycles);
	s->executing = 0;
	s->time += (int64_t)ran * apc;
	v35_timebase(&s->cpu, (uint64_t)ran * v35_clock_divider(&s->cpu));
	return s->time;
}

void m92_sound_idle(M92Sound *s, int64_t target)
{
	/* held in reset: the CPU's time follows the machine's */
	if (s->time < target) s->time = target;
}

void m92_sound_rebase(M92Sound *s, int64_t frame_attos)
{
	m92_sound_flush(s, frame_attos);
	s->time -= frame_attos;
	s->tick_time -= frame_attos;
	s->ym_busy_end -= frame_attos;
	for (int t = 0; t < 2; t++)
		if (s->ym_timer[t] != INT64_MAX) s->ym_timer[t] -= frame_attos;
	for (int i = 0; i < s->ndeferred; i++)
		s->deferred_when[i] -= frame_attos;
}

void m92_sound_set_latch_irq(M92Sound *s, int state)
{
	v35_set_intp(&s->cpu, 1, state);
}

/* ---- setup ------------------------------------------------------------------------------ */
M92Sound *m92_sound_create(struct M92 *board, const uint8_t *rom, const uint8_t *samples, const uint8_t *decrypt)
{
	M92Sound *s = (M92Sound *)calloc(1, sizeof(M92Sound));
	s->board = board;
	s->rom = rom;
	s->samples = samples;
	s->volume = 1.0f;
	NecBus *b = &s->bus;
	b->read16 = snd_read16;
	b->write16 = snd_write16;
	b->ctx = s;
	for (unsigned a = 0; a < 0x20000; a += 0x1000)
		b->rpage[a >> 12] = rom + a;
	for (unsigned a = 0xa0000; a < 0xa4000; a += 0x1000) {
		b->rpage[a >> 12] = s->ram + (a - 0xa0000);
		b->wpage[a >> 12] = s->ram + (a - 0xa0000);
	}
	b->rpage[0xff] = rom + 0x1f000;   /* FFFF0-FFFFF: ROM 1FFF0- */
	v35_init(&s->cpu, &s->ext, b, decrypt);
	hook_register_sound_program(&s->cpu, rom);
	s->ym = ym2151_create(s);
	return s;
}

void m92_sound_program_changed(M92Sound *s) { hook_register_sound_program(&s->cpu, s->rom); }

void m92_sound_reset(M92Sound *s)
{
	/* the V35 only: its reset line is the board's sound_reset_w */
	v35_reset(&s->cpu);
}

static void sound_power_on(M92Sound *s)
{
	memset(s->ram, 0, sizeof(s->ram));
	memset(s->ga20_regs, 0, sizeof(s->ga20_regs));
	memset(s->ga20, 0, sizeof(s->ga20));
	s->time = 0;
	s->ym_timer[0] = s->ym_timer[1] = INT64_MAX;
	s->ym_busy_end = 0;
	s->tick_time = TICK_ATTOS;
	s->tick_phase = 0;
	s->ga20_acc = 0;
	s->ym_irq = 0;
	s->ndeferred = 0;
	ym2151_reset(s->ym);
	v35_reset(&s->cpu);
}

void m92_sound_power_on(M92Sound *s) { sound_power_on(s); }

void (*m92_ym_log)(M92Sound *s, unsigned offset, uint8_t data);
void (*m92_ga20_log)(M92Sound *s, unsigned offset, uint8_t data);

size_t m92_sound_state_size(void) { return STATE_END - STATE_BEGIN; }

void m92_sound_state_save(M92Sound *s, uint8_t *out)
{
	s->ym_save_len = ym2151_save(s->ym, s->ym_save, sizeof(s->ym_save));
	if (s->ym_save_len > sizeof(s->ym_save))
		fprintf(stderr, "m92: YM2151 state larger than its save area\n");
	memcpy(out, (uint8_t *)s + STATE_BEGIN, STATE_END - STATE_BEGIN);
	nec_scrub_saved((NecCpu *)out);
	/* the YM2151's save area past its blob may hold old bytes */
	M92Sound *copy = (M92Sound *)(out - STATE_BEGIN);
	if (s->ym_save_len < sizeof(s->ym_save))
		memset(copy->ym_save + s->ym_save_len, 0, sizeof(s->ym_save) - s->ym_save_len);
}

void m92_sound_state_load(M92Sound *s, const uint8_t *in)
{
	NecCpu keep = s->cpu;
	memcpy((uint8_t *)s + STATE_BEGIN, in, STATE_END - STATE_BEGIN);
	s->cpu.bus = keep.bus;
	s->cpu.ext = &s->ext;
	s->cpu.dispatch = keep.dispatch;
	s->cpu.code_lo = keep.code_lo;
	s->cpu.code_hi = keep.code_hi;
	s->cpu.on_interp_miss = keep.on_interp_miss;
	s->cpu.decrypt = keep.decrypt;
	s->cpu.interp_steps = keep.interp_steps;
	v35_fix_pointers(&s->cpu);
	if (s->ym_save_len <= sizeof(s->ym_save))
		ym2151_load(s->ym, s->ym_save, s->ym_save_len);
}
