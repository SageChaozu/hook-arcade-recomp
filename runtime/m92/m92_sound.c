/*
 * m92_sound.c - Hook's sound board: the V35 and its memory map, the sound
 * latches' sound side, the YM2151 (through ymfm) and the Irem GA20 (after
 * MAME iremga20.cpp, BSD-3-Clause), with their streams kept up to date to
 * the V35's local time as MAME's are.
 */
#include "m92_sound.h"
#include "m92.h"
#include "../native/ns_sound.h"
#include "../native/ns_replace.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

#define SOUND_XTAL 14318181u
#define YM_ATTOS_PER_CLOCK (ATTO_PER_SEC / M92_YM_CLOCK)
#define TICK_ATTOS (YM_ATTOS_PER_CLOCK * 4)     /* one GA20 sample */
#define STATE_BEGIN offsetof(M92Sound, cpu)
#define STATE_END offsetof(M92Sound, board)
#define TWIN(s) ((s)->is_twin ? NULL : (s)->twin)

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
			const NsWav *w = s->ga20_repl[i];
			if (w) {
				/* a replacement, stretched over the original: where the GA20 is in it, to a fraction of a step */
				const int32_t span = 0x100 - (int32_t)ch->rate;
				const double at = ((double)(ch->pos - s->ga20_repl_start[i]) + (span > 0 ? (double)(0x100 - ch->counter) / span : 0.0))
					* (double)w->len / (double)s->ga20_repl_len[i];
				const uint32_t k = (uint32_t)at;
				const float a = k < w->len ? w->pcm[k] : 0.0f, b = k + 1 < w->len ? w->pcm[k + 1] : a;
				float v = 127.0f * w->gain * (a + (b - a) * (float)(at - k));
				if (v > 127.0f) v = 127.0f;
				if (v < -127.0f) v = -127.0f;
				sample = 0x80 + (int)v;
			}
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
			if (s->repl && s->driver == M92_SOUND_NATIVE) v += ns_replace_mix(s->repl, M92_AUDIO_RATE);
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
	{
		M92SoundCompare *c = s->is_twin ? s->twin->cmp : s->cmp;
		if (c) {
			uint32_t *buf = s->is_twin ? c->ga_twin : c->ga_board;
			uint32_t *nb = s->is_twin ? &c->nga_twin : &c->nga_board;
			if (*nb < 2048) buf[(*nb)++] = offset << 8 | data;
		}
	}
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
			s->ga20_repl[ch] = s->repl && s->driver == M92_SOUND_NATIVE
				? ns_replace_sample(s->repl, s->ga20[ch].pos, &s->ga20_repl_len[ch]) : NULL;
			s->ga20_repl_start[ch] = s->ga20[ch].pos;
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

static int native_booted(M92Sound *s)
{
	for (int i = 0; i < s->ndeferred; i++)
		if (s->deferred_kind[i] == 3 || s->deferred_kind[i] == 4) return 0;
	return !s->board->sound_reset;
}

static int has_deferred(M92Sound *s, uint8_t kind)
{
	for (int i = 0; i < s->ndeferred; i++)
		if (s->deferred_kind[i] == kind) return 1;
	return 0;
}
static void add_deferred(M92Sound *s, int64_t when, uint8_t kind, uint8_t param);

void m92_ym_update_irq(M92Sound *s, int asserted)
{
	const uint8_t was = s->ym_irq;
	s->ym_irq = (uint8_t)asserted;
	if (s->driver != M92_SOUND_NATIVE) { v35_set_intp(&s->cpu, 0, asserted); return; }
	/* the program takes the interrupt a little later (deferred kind 6); while a tick's work is still running
	 * (kind 5 pending) the interrupt is only counted, at that time (kind 7) */
	if (asserted && !was && native_booted(s))
		add_deferred(s, s->time + NS_IRQ_LATENCY_ATTOS, has_deferred(s, 5) ? 7 : 6, 0);
}

void m92_ym_set_busy_end(M92Sound *s, uint32_t clocks)
{
	s->ym_busy_end = ym_now(s) + (int64_t)clocks * YM_ATTOS_PER_CLOCK;
}

int m92_ym_is_busy(M92Sound *s) { return ym_now(s) < s->ym_busy_end; }

void m92_ym_defer(M92Sound *s, int kind, uint8_t param)
{
	if (s->driver == M92_SOUND_NATIVE) {
		/* no CPU part-way through a slice to wait for */
		if (kind == 1) ym2151_mode_write(s->ym, param);
		else ym2151_check_interrupts(s->ym);
		return;
	}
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
		M92SoundCompare *c = s->is_twin ? s->twin->cmp : s->cmp;
		if (c) {
			/* (the timer's acknowledgements left out: in a tick that runs long the board's next one comes among
			 * its writes, where the native driver's, at the same time, is logged after them) */
			uint32_t *buf = s->is_twin ? c->ym_twin : c->ym_board;
			uint32_t *nb = s->is_twin ? &c->nym_twin : &c->nym_board;
			uint8_t *reg = &c->ym_reg[s->is_twin];
			if (a == 0xa8040) *reg = (uint8_t)data;
			if (*reg != 0x14 && *nb < 8192) buf[(*nb)++] = (a - 0xa8040) << 7 | (data & 0xff);
		}
		return;
	}
	if (s->is_twin) return;   /* the latches are the board's */
	if (a == 0xa8044) { m92_soundlatch_ack(s->board); return; }
	if (a == 0xa8046) { m92_sync_soundlatch2(s->board, (uint8_t)data); return; }
}

/* ---- the scheduler's view -------------------------------------------------------------- */
int64_t m92_sound_next_event(M92Sound *s)
{
	int64_t t = s->ym_timer[0] < s->ym_timer[1] ? s->ym_timer[0] : s->ym_timer[1];
	for (int i = 0; i < s->ndeferred; i++)
		if (s->deferred_when[i] < t) t = s->deferred_when[i];
	if (TWIN(s)) {
		const int64_t u = m92_sound_next_event(TWIN(s));
		if (u < t) t = u;
	}
	return t;
}

/* the native driver's start-up, at the times the board's program reaches its steps */
static void add_deferred(M92Sound *s, int64_t when, uint8_t kind, uint8_t param)
{
	if (s->ndeferred >= 4) return;
	s->deferred_when[s->ndeferred] = when;
	s->deferred_kind[s->ndeferred] = kind;
	s->deferred_param[s->ndeferred] = param;
	s->ndeferred++;
}

static void drop_deferred(M92Sound *s, uint8_t kind)
{
	for (int i = 0; i < s->ndeferred; )
		if (s->deferred_kind[i] == kind) {
			for (int j = i; j + 1 < s->ndeferred; j++) {
				s->deferred_when[j] = s->deferred_when[j + 1];
				s->deferred_kind[j] = s->deferred_kind[j + 1];
				s->deferred_param[j] = s->deferred_param[j + 1];
			}
			s->ndeferred--;
		} else i++;
}

static void native_schedule_boot(M92Sound *s, int64_t from)
{
	drop_deferred(s, 3);
	drop_deferred(s, 4);
	add_deferred(s, from + NS_BOOT_TIMER_ATTOS, 3, 0);
	add_deferred(s, from + NS_BOOT_ANSWER_ATTOS, 4, 0);
}

void m92_ns_schedule_answer(M92Sound *s, int warm)
{
	/* the program started again part-way through a tick: its answer comes when the start-up has run */
	(void)warm;
	drop_deferred(s, 4);
	add_deferred(s, s->time + (NS_BOOT_ANSWER_ATTOS - NS_BOOT_TIMER_ATTOS), 4, 0);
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
			const uint8_t kind = s->deferred_kind[i], param = s->deferred_param[i];
			for (int j = i; j + 1 < s->ndeferred; j++) {
				s->deferred_when[j] = s->deferred_when[j + 1];
				s->deferred_kind[j] = s->deferred_kind[j + 1];
				s->deferred_param[j] = s->deferred_param[j + 1];
			}
			s->ndeferred--;
			if (kind == 1) ym2151_mode_write(s->ym, param);
			else if (kind == 2) ym2151_check_interrupts(s->ym);
			else if (kind == 3) ns_boot(s);
			else if (kind == 4) ns_boot_answer(s, param);
			else if (kind == 6 || kind == 7) {
				const int64_t end = ns_timer_irq(s, kind == 7 || has_deferred(s, 5));
				if (kind == 6 && end > best) add_deferred(s, end, 5, 0);
			}
			/* (kind 5: the tick's work is over) */
		} else {
			s->ym_timer[which] = INT64_MAX;
			/* on the board the V35 runs whole instructions and is a few cycles past the timer when it is seen, and the
			 * timer starts again from there: 1.03 us a period on average (measured: 4006.01 us, not 4004.98). The
			 * native driver's timer slips as much, so its ticks keep the board's pace */
			if (s->driver == M92_SOUND_NATIVE) s->time = best + NS_TIMER_SLIP_ATTOS;
			ym2151_timer_expired(s->ym, (unsigned)which);
		}
		s->time = saved;
	}
	if (TWIN(s)) m92_sound_fire_due(TWIN(s), now);
}

int64_t m92_sound_run(M92Sound *s, int64_t target)
{
	if (TWIN(s)) m92_sound_idle(TWIN(s), target);
	if (s->driver == M92_SOUND_NATIVE) {
		/* nothing runs between interrupts */
		if (s->time < target) s->time = target;
		return target;
	}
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
	if (TWIN(s)) m92_sound_idle(TWIN(s), target);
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
	if (TWIN(s)) m92_sound_rebase(TWIN(s), frame_attos);
}

void m92_sound_set_latch_irq(M92Sound *s, int state)
{
	if (TWIN(s)) m92_sound_set_latch_irq(TWIN(s), state);
	if (s->driver != M92_SOUND_NATIVE) { v35_set_intp(&s->cpu, 1, state); return; }
	if (!state || s->board->sound_reset) return;
	if (native_booted(s)) { ns_command(s, m92_soundlatch_read(s->board)); return; }
	/* starting up: the V35 would take it once it lets interrupts in */
	for (int i = 0; i < s->ndeferred; i++)
		if (s->deferred_kind[i] == 4) s->deferred_param[i] = 1;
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
	s->decrypt = decrypt;
	return s;
}

void m92_sound_bus_write8(M92Sound *s, uint32_t a, uint8_t data)
{
	if (a & 1) return;   /* the chips sit on the low byte */
	snd_write16(s, a, data, 0x00ff);
}

uint8_t m92_sound_bus_read8(M92Sound *s, uint32_t a)
{
	if (a & 1) return 0;
	return (uint8_t)snd_read16(s, a, 0x00ff);
}

int m92_sound_native_supported(M92Sound *s) { return ns_supported(s->rom); }

int m92_sound_driver(M92Sound *s) { return s->twin ? M92_SOUND_COMPARE : s->want_driver; }

static void twin_drop(M92Sound *s)
{
	if (!s->twin) return;
	ym2151_destroy(s->twin->ym);
	free(s->twin);
	s->twin = NULL;
	free(s->cmp);
	s->cmp = NULL;
}

void m92_sound_set_driver(M92Sound *s, int driver)
{
	if (driver == M92_SOUND_COMPARE) {
		s->want_driver = M92_SOUND_BOARD;
		if (!s->twin && ns_supported(s->rom)) {
			M92Sound *t = m92_sound_create(s->board, s->rom, s->samples, s->decrypt);
			t->is_twin = 1;
			t->twin = s;
			t->driver = t->want_driver = M92_SOUND_NATIVE;
			s->cmp = (M92SoundCompare *)calloc(1, sizeof(M92SoundCompare));
			s->cmp->first_differing = s->cmp->first_ym_differing = UINT64_MAX;
			s->twin = t;
			/* it takes the board's state at the board's next quiet moment */
		}
		return;
	}
	twin_drop(s);
	s->want_driver = (uint8_t)driver;
}

void m92_sound_program_changed(M92Sound *s) { hook_register_sound_program(&s->cpu, s->rom); }

void m92_sound_reset(M92Sound *s)
{
	/* the V35 only: its reset line is the board's sound_reset_w */
	v35_reset(&s->cpu);
	if (s->driver == M92_SOUND_NATIVE) native_schedule_boot(s, s->time);
	if (TWIN(s)) m92_sound_reset(TWIN(s));
}

static void sound_power_on(M92Sound *s)
{
	if (s->want_driver == M92_SOUND_NATIVE && !ns_supported(s->rom)) s->want_driver = M92_SOUND_BOARD;
	if (!s->is_twin) s->driver = s->want_driver;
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
	if (s->driver == M92_SOUND_NATIVE) native_schedule_boot(s, 0);
	if (TWIN(s)) {
		sound_power_on(s->twin);
		s->cmp->synced = 1;   /* in step from the start */
		s->cmp->audio_mark = s->ring_w;
		s->twin->ring_w = s->twin->ring_r = s->ring_w;
	}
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
	if (s->is_twin) return;
	/* a state from the other driver: each takes over where it can (m92_sound_frame_end) */
	int starting = 0;
	for (int i = 0; i < s->ndeferred; i++)
		if (s->deferred_kind[i] == 3 || s->deferred_kind[i] == 4) starting = 1;
	if (starting) s->driver = M92_SOUND_NATIVE;                  /* the native start-up was under way */
	else if (s->driver == M92_SOUND_NATIVE && !ns_v35_idle(s) && !s->board->sound_reset)
		s->driver = M92_SOUND_BOARD;                             /* the V35 was part-way through its work */
	if (s->cmp) s->cmp->synced = 0;
}

/* ---- after each frame: a driver switch, and the compare -------------------------------------------- */
static void compare_frame(M92Sound *s)
{
	M92Sound *t = s->twin;
	M92SoundCompare *c = s->cmp;
	c->frame++;
	if (!c->synced) {
		/* the copy starts from the board's state when the board's program is idle */
		if (s->board->sound_reset || !ns_v35_idle(s) || s->ndeferred) return;
		uint8_t *buf = (uint8_t *)malloc(m92_sound_state_size());
		if (!buf) return;
		m92_sound_state_save(s, buf);
		m92_sound_state_load(t, buf);
		free(buf);
		c->synced = 1;
		c->nym_board = c->nym_twin = c->nga_board = c->nga_twin = 0;
		c->audio_mark = s->ring_w;
		t->ring_w = t->ring_r = s->ring_w;
		return;
	}
	/* the audio, sample for sample */
	/* (the native copy may be ahead: it makes a tick's writes at once) */
	const uint32_t upto = (int32_t)(t->ring_w - s->ring_w) < 0 ? t->ring_w : s->ring_w;
	if ((int32_t)(upto - c->audio_mark) > 0 && upto - c->audio_mark < M92_AUDIO_RING / 2)
		for (uint32_t k = c->audio_mark; k != upto; k++) {
			const double b = s->ring[k % M92_AUDIO_RING], d = b - t->ring[k % M92_AUDIO_RING];
			c->signal += b * b;
			c->noise += d * d;
		}
	if ((int32_t)(upto - c->audio_mark) > 0) c->audio_mark = upto;
	/* the chips' writes, in order (the board's come a little later: the program takes time) */
	/* a write that differs is counted once: the two are out of step until the copy takes the board's state again */
	const uint32_t ny = c->nym_board < c->nym_twin ? c->nym_board : c->nym_twin;
	int out_of_step = 0;
	uint32_t i = 0;
	for (; i < ny; i++) {
		c->ym_writes++;
		if (c->ym_board[i] != c->ym_twin[i]) {
			if (c->verbose)
				fprintf(stderr, "sound compare: frame %llu: YM2151 write %x:%02x on the board, %x:%02x native\n",
					(unsigned long long)c->frame, c->ym_board[i] >> 8, c->ym_board[i] & 0xff, c->ym_twin[i] >> 8, c->ym_twin[i] & 0xff);
			c->ym_differing++;
			if (c->first_ym_differing == UINT64_MAX) c->first_ym_differing = c->frame;
			out_of_step = 1;
			break;
		}
	}
	memmove(c->ym_board, c->ym_board + i, (c->nym_board - i) * sizeof(uint32_t));
	memmove(c->ym_twin, c->ym_twin + i, (c->nym_twin - i) * sizeof(uint32_t));
	c->nym_board -= i;
	c->nym_twin -= i;
	const uint32_t ng = c->nga_board < c->nga_twin ? c->nga_board : c->nga_twin;
	for (i = 0; i < ng; i++) {
		c->ga_writes++;
		if (c->ga_board[i] != c->ga_twin[i]) { c->ga_differing++; out_of_step = 1; break; }
	}
	memmove(c->ga_board, c->ga_board + i, (c->nga_board - i) * sizeof(uint32_t));
	memmove(c->ga_twin, c->ga_twin + i, (c->nga_twin - i) * sizeof(uint32_t));
	c->nga_board -= i;
	c->nga_twin -= i;
	if (out_of_step) {
		c->nym_board = c->nym_twin = c->nga_board = c->nga_twin = 0;
		if (!c->resync_pending) c->resync_pending = 1;
	}
	/* the driver's RAM, when both are between ticks */
	if (s->board->sound_reset || !ns_v35_idle(s) || !native_booted(t)) return;
	c->frames_checked++;
	if (!memcmp(s->ram, t->ram, 0x9ed)) {
		if (c->resync_pending) { c->synced = 0; c->resync_pending = 0; compare_frame(s); c->frame--; }
		return;
	}
	c->resync_pending = 0;
	c->frames_differing++;
	if (c->first_differing == UINT64_MAX) {
		c->first_differing = c->frame;
		for (unsigned i = 0; i < 0x9ed; i++)
			if (s->ram[i] != t->ram[i]) {
				c->first_offset = (uint16_t)i;
				c->first_board = s->ram[i];
				c->first_twin = t->ram[i];
				break;
			}
	}
	if (c->verbose) {
		fprintf(stderr, "sound compare: frame %llu: RAM differs at", (unsigned long long)c->frame);
		int shown = 0;
		for (unsigned i = 0; i < 0x9ed && shown < 12; i++)
			if (s->ram[i] != t->ram[i]) { fprintf(stderr, " %03x:%02x/%02x", i, s->ram[i], t->ram[i]); shown++; }
		fprintf(stderr, "\n");
	}
	c->synced = 0;   /* it starts again from the board's state */
	compare_frame(s);
	c->frame--;
}

void m92_sound_frame_end(M92Sound *s)
{
	if (s->cmp) { compare_frame(s); return; }
	if (s->want_driver == s->driver || s->is_twin) return;
	if (s->want_driver == M92_SOUND_NATIVE) {
		if (!ns_supported(s->rom)) { s->want_driver = M92_SOUND_BOARD; return; }
		/* the native driver takes over between two of the program's ticks */
		if (s->board->sound_reset || s->ndeferred || !ns_v35_idle(s)) return;
		s->driver = M92_SOUND_NATIVE;
	} else {
		ns_replace_stop(s->repl);
		s->ns_mute_music = 0;
		for (int k = 0; k < 4; k++) s->ga20_repl[k] = NULL;
		/* the V35 takes over idle in its main loop, where the native driver keeps it */
		if (!native_booted(s) || s->ndeferred) return;
		s->driver = M92_SOUND_BOARD;
		s->cpu.pending_irq &= ~(V35_INTP0 | V35_INTP1);
		s->ext.intp_state[0] = s->ext.intp_state[1] = 0;
		v35_set_intp(&s->cpu, 0, s->ym_irq);
		v35_set_intp(&s->cpu, 1, s->board->soundlatch.written);
	}
}

uint64_t m92_sound_compare_report(M92Sound *s, char *out, size_t max)
{
	M92SoundCompare *c = s->cmp;
	if (!c) { snprintf(out, max, "sound compare: off (the native driver does not know this sound program)"); return 0; }
	char first[96] = "";
	if (c->frames_differing)
		snprintf(first, sizeof(first), " (first at frame %llu, RAM %03x: %02x on the board, %02x native)",
			(unsigned long long)c->first_differing, c->first_offset, c->first_board, c->first_twin);
	const double snr = c->noise > 0 ? 10.0 * log10(c->signal / c->noise) : 999.0;
	snprintf(out, max, "sound compare: %llu frames checked, %llu with RAM differing%s; YM2151 writes %llu, %llu differ; "
		"GA20 writes %llu, %llu differ; audio difference %.1f dB below the sound",
		(unsigned long long)c->frames_checked, (unsigned long long)c->frames_differing, first,
		(unsigned long long)c->ym_writes, (unsigned long long)c->ym_differing,
		(unsigned long long)c->ga_writes, (unsigned long long)c->ga_differing, snr);
	return c->frames_differing + c->ym_differing + c->ga_differing;
}
