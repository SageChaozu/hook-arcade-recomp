/*
 * m92.c - Irem M92 board: memory and port maps, the 8259 PIC, the sound
 * latches and the scheduler (after MAME m92.cpp, pic8259.cpp, gen_latch.cpp
 * and the emu scheduler; BSD-3-Clause).
 */
#include "m92.h"
#include "m92_sound.h"
#include "../cpu/v33.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

/* ---- timing (MAME integer attoseconds) ------------------------------------ */
#define MAIN_ATTOS_PER_CYCLE (ATTO_PER_SEC / M92_MAIN_CLOCK)
#define PIXEL_ATTOS (ATTO_PER_SEC / M92_PIXEL_CLOCK)
#define FRAME_ATTOS (PIXEL_ATTOS * M92_HTOTAL * M92_VTOTAL)
#define SCAN_ATTOS (FRAME_ATTOS / M92_VTOTAL)

enum { EV_DMA_DONE = 1, EV_SOUNDLATCH = 2, EV_SOUNDLATCH2 = 3, EV_PIC_UPDATE = 4 };

int64_t m92_frame_attos(void) { return FRAME_ATTOS; }
void (*m92_sound_log)(M92 *m, uint8_t command);
void (*m92_sound_trace)(M92 *m, int kind, unsigned value, int64_t when);

static void abort_main_slice(M92 *m)
{
	/* MAME abort_timeslice: the CPU stops after the current instruction */
	v33_abort_slice(&m->main);
}

/* one main CPU cycle, in attoseconds */
static inline int64_t main_attos(const M92 *m)
{
	return m->main_speed > 1 ? (int64_t)MAIN_ATTOS_PER_CYCLE / m->main_speed : (int64_t)MAIN_ATTOS_PER_CYCLE;
}

static int64_t main_now(M92 *m)
{
	/* local time of the main CPU part-way through its slice */
	int32_t done = m->main.slice_cycles - m->main.icount;
	return m->main_time + (int64_t)done * main_attos(m);
}

static void add_event(M92 *m, int64_t when, int kind, int param)
{
	if (m->nevents >= M92_MAX_EVENTS) {
		fprintf(stderr, "m92: event queue full\n");
		return;
	}
	M92Event *e = &m->events[m->nevents++];
	e->when = when;
	e->kind = kind;
	e->param = param;
}

/* ---- PIC 8259 (pic8259.cpp) -------------------------------------------------- */
static void pic_set_out(M92 *m, int state)
{
	m->pic.out = (uint8_t)state;
	/* out_int_callback -> maincpu input line 0 (every call is an event) */
	v33_set_irq_line(&m->main, state);
}

static void pic_timer_tick(M92 *m)
{
	Pic8259 *p = &m->pic;
	p->update_pending = 0;
	for (int n = 0, irq = p->prio; n < 8; n++, irq = (irq + 1) & 7) {
		uint8_t mask = (uint8_t)(1 << irq);
		if ((p->isr & mask) && !(0 /* master/cascade nested: unused here */))
			break;
		if (p->state == 4 && (p->irr & mask) && !(p->imr & mask)) {
			p->current_level = (int8_t)irq;
			pic_set_out(m, 1);
			return;
		}
	}
	p->current_level = -1;
	pic_set_out(m, 0);
}

/* irq_timer->adjust(attotime::zero): handled when the current CPU slice ends */
static void pic_schedule(M92 *m)
{
	if (!m->pic.update_pending) {
		m->pic.update_pending = 1;
		abort_main_slice(m);
	}
}

void m92_pic_set_irq(M92 *m, int irq, int state)
{
	Pic8259 *p = &m->pic;
	uint8_t mask = (uint8_t)(1 << irq);
	if (state && !(p->irq_lines & mask)) {
		p->irr |= mask;
		p->irq_lines |= mask;
	} else if (!state && (p->irq_lines & mask)) {
		p->irq_lines &= ~mask;
		p->irr &= ~mask;
	}
	if (p->inta_sequence == 0)
		pic_schedule(m);
}

static int pic_acknowledge(void *ctx)
{
	M92 *m = (M92 *)ctx;
	Pic8259 *p = &m->pic;
	if (p->current_level != -1) {
		uint8_t mask = (uint8_t)(1 << p->current_level);
		if (!p->level_trig_mode)
			p->irr &= ~mask;
		if (!p->auto_eoi)
			p->isr |= mask;
		pic_schedule(m);
		return p->current_level + p->base;
	}
	return p->base + 7;   /* spurious */
}

static uint8_t pic_read(M92 *m, unsigned offset)
{
	Pic8259 *p = &m->pic;
	uint8_t data = 0;
	if (offset == 0) {
		if (p->ocw3 & 0x04) {
			if (p->current_level != -1) {
				data = (uint8_t)(0x80 | p->current_level);
				if (!p->level_trig_mode)
					p->irr &= ~(1 << p->current_level);
				if (!p->auto_eoi)
					p->isr |= 1 << p->current_level;
				pic_schedule(m);
			}
			p->ocw3 &= 0xfb;
		} else {
			data = (p->ocw3 & 0x01) ? (p->isr & ~p->imr) : p->irr;
		}
	} else {
		data = p->imr;
	}
	return data;
}

static void pic_write(M92 *m, unsigned offset, uint8_t data)
{
	Pic8259 *p = &m->pic;
	if (offset == 0) {
		if (data & 0x10) {
			p->imr = 0; p->isr = 0; p->slave = 0;
			p->level_trig_mode = (data & 0x08) ? 1 : 0;
			p->vector_size = (data & 0x04) ? 1 : 0;
			p->cascade = (data & 0x02) ? 0 : 1;
			p->icw4_needed = (data & 0x01) ? 1 : 0;
			p->vector_addr_low = data & 0xe0;
			p->state = 1;
			p->current_level = -1;
			p->inta_sequence = 0;
			p->irr = p->level_trig_mode ? p->irq_lines : 0;
			pic_set_out(m, 0);
		} else if (p->state == 4) {
			if ((data & 0x98) == 0x08) {
				if (data & 0x02) p->ocw3 = (uint8_t)((p->ocw3 & 0xfe) | (data & 0x01));
				if (data & 0x04) p->ocw3 |= 0x04;
				if (data & 0x40) p->ocw3 = (uint8_t)((p->ocw3 & 0xdf) | (data & 0x20));
			} else if ((data & 0x18) == 0x00) {
				int n = data & 7;
				uint8_t mask = (uint8_t)(1 << n);
				switch (data & 0xe0) {
				case 0x00: p->prio = 0; break;
				case 0x20:
					for (n = 0, mask = (uint8_t)(1 << p->prio); n < 8; n++, mask = (uint8_t)((mask << 1) | (mask >> 7)))
						if (p->isr & mask) { p->isr &= ~mask; break; }
					break;
				case 0x40: break;
				case 0x60: if (p->isr & mask) p->isr &= ~mask; break;
				case 0x80: p->prio = (p->prio + 1) & 7; break;
				case 0xa0:
					for (n = 0, mask = (uint8_t)(1 << p->prio); n < 8; n++, mask = (uint8_t)((mask << 1) | (mask >> 7)))
						if (p->isr & mask) { p->isr &= ~mask; p->prio = (p->prio + 1) & 7; break; }
					break;
				case 0xc0: p->prio = (uint8_t)((n + 1) & 7); break;
				case 0xe0: if (p->isr & mask) { p->isr &= ~mask; p->prio = (uint8_t)((n + 1) & 7); } break;
				}
			}
		}
	} else {
		switch (p->state) {
		case 1:
			p->base = data & 0xf8;
			p->vector_addr_high = data;
			p->state = p->cascade ? 2 : (p->icw4_needed ? 3 : 4);
			break;
		case 2:
			p->slave = data;
			p->state = p->icw4_needed ? 3 : 4;
			break;
		case 3:
			p->nested = (data & 0x10) ? 1 : 0;
			p->mode = (data >> 2) & 3;
			p->auto_eoi = (data & 0x02) ? 1 : 0;
			p->is_x86 = (data & 0x01) ? 1 : 0;
			p->state = 4;
			break;
		case 4:
			p->imr = data;
			break;
		}
	}
	/* (MAME re-evaluates the output only on line changes and acknowledges) */
}

/* ---- sound latches (generic_latch_8) --------------------------------------- */
static void latch_set_written(M92 *m, M92Latch *l, int written)
{
	if (l->written != written) {
		l->written = (uint8_t)written;
		if (l == &m->soundlatch)
			m92_sound_set_latch_irq(m->snd, written);     /* INTP1 of the V35 */
		else
			m92_pic_set_irq(m, 3, written);                /* IR3 of the PIC */
	}
}

/* a time of the main board's frame as the sound board counts it, and back (see m92_set_sound_clock): the way
 * back rounds up, so that when the main board has come to that time the sound board's has come too */
static inline int64_t to_sound(const M92 *m, int64_t t)
{
	return !m->sound_den || m->sound_num == m->sound_den ? t : t * (int64_t)m->sound_num / (int64_t)m->sound_den;
}
static inline int64_t from_sound(const M92 *m, int64_t s)
{
	if (!m->sound_den || m->sound_num == m->sound_den) return s;
	if (s > INT64_MAX / 16) return INT64_MAX;   /* (never) */
	return (s * (int64_t)m->sound_den + (int64_t)m->sound_num - 1) / (int64_t)m->sound_num;
}

void m92_set_sound_clock(M92 *m, uint32_t num, uint32_t den)
{
	m->sound_num = num;
	m->sound_den = den;
}

void m92_set_main_speed(M92 *m, uint32_t speed)
{
	m->main_speed = speed > 1 ? speed : 0;
}

void m92_sync_soundlatch2(M92 *m, uint8_t data)
{
	add_event(m, from_sound(m, m92_sound_now(m->snd)), EV_SOUNDLATCH2, data);
	m92_sound_abort_slice(m->snd);
}

uint8_t m92_soundlatch_read(M92 *m)                   /* sound CPU side */
{
	return m->soundlatch.value;       /* separate acknowledge: reading keeps it pending */
}

void m92_soundlatch_ack(M92 *m)
{
	latch_set_written(m, &m->soundlatch, 0);
}

/* ---- video registers --------------------------------------------------------- */
static void sprite_dma(M92 *m, int amount)
{
	uint16_t src_objbank = (uint16_t)((m->videocontrol << 7) & 0x400);
	const uint16_t *source = &m->spriteram[src_objbank];
	uint16_t dest_offs = 0;
	const int sort = m->dmacontrol[2] & 1;
	const int skip_layer7 = !(m->dmacontrol[2] & 8);
	for (int layer = 0; layer < 8; layer++) {
		for (int offs = 0, numcols = 0; offs < 0x400; offs += 4 * numcols) {
			int curlayer = (source[offs] >> 13) & 7;
			numcols = 1 << ((source[offs] >> 11) & 3);
			if ((!sort || (sort && layer == curlayer)) && !(curlayer == 7 && skip_layer7)) {
				for (int i = 0; i < 4; i++)
					m->spriteram_buffer[dest_offs + i] = source[offs + i];
				dest_offs = (uint16_t)(dest_offs + 4 * numcols);
				if (dest_offs >= amount)
					return;
			}
		}
		if (layer == 6 && skip_layer7)
			return;
	}
}

static void dmacontrol_w(M92 *m, unsigned offset, uint16_t data, uint16_t mask)
{
	m->dmacontrol[offset] = (uint16_t)((m->dmacontrol[offset] & ~mask) | (data & mask));
	if (offset == 4) {
		int clocks = 0x400;
		int src_palbank = (m->videocontrol << 6) & 0xc00;
		int dest_palbank = (m->dmacontrol[2] << 2) & 0x1c00;
		for (int i = 0; i < 0x400; i++)
			m92_palette_write(m, (unsigned)(i | dest_palbank), m->paletteram[i | src_palbank], 0xffff);
		for (int i = 0; i < 0x400; i++)
			m->spriteram_buffer[i] = 0;
		if (m->dmacontrol[0] & 0xff) {
			int amount = (0x100 - (m->dmacontrol[0] & 0xff)) * 4;
			clocks += amount;
			sprite_dma(m, amount);
		}
		/* m_dma_timer->adjust(pixel_period / 2 * clocks) */
		add_event(m, main_now(m) + (PIXEL_ATTOS / 2) * clocks, EV_DMA_DONE, 0);
		m->dma_busy = 0;
		m92_pic_set_irq(m, 1, 0);
	}
}

static void master_control_w(M92 *m, unsigned offset, uint16_t data, uint16_t mask)
{
	m->pf_master_control[offset] = (uint16_t)((m->pf_master_control[offset] & ~mask) | (data & mask));
	if (offset < 3) {
		m->pf_vram_base[offset] = (uint16_t)((m->pf_master_control[offset] & 3) * 0x2000);
	} else {
		m->raster_irq_position = (m->pf_master_control[3] & 0x1ff) - 128;
		m92_pic_set_irq(m, 2, 0);
	}
}

/* ---- the main CPU's buses ------------------------------------------------------ */
static uint32_t watch_lo, watch_hi;
static M92WatchFn watch_fn;

void m92_watch(M92 *m, uint32_t lo, uint32_t hi, bool reads, M92WatchFn fn)
{
	/* all of work RAM back on its fast pages, then the watched pages through the handlers */
	for (uint32_t a = 0xe0000; a < 0xf0000; a += 0x1000) {
		m->bus.rpage[a >> 12] = m->ram + (a - 0xe0000);
		m->bus.wpage[a >> 12] = m->ram + (a - 0xe0000);
	}
	watch_fn = fn;
	watch_lo = lo;
	watch_hi = hi;
	/* (work RAM, or video RAM and the video chips' registers, D0000-FFFFF: writes only) */
	if (!fn || lo < 0xd0000 || hi < lo) { watch_fn = NULL; return; }
	for (uint32_t pg = lo >> 12; pg <= hi >> 12 && pg < 0xf0; pg++) {
		m->bus.wpage[pg] = NULL;
		if (reads && pg >= 0xe0) m->bus.rpage[pg] = NULL;
	}
}

static uint16_t main_read16(void *ctx, uint32_t a, uint16_t mask)
{
	M92 *m = (M92 *)ctx;
	if (a >= 0xe0000 && a < 0xf0000) {   /* work RAM, watched */
		unsigned o = a - 0xe0000;
		if (watch_fn)
			for (int k = 0; k < 2; k++)
				if ((mask >> (8 * k)) & 0xff && a + k >= watch_lo && a + k <= watch_hi) watch_fn(m, a + k, 0, m->ram[o + k], m->ram[o + k]);
		return (uint16_t)(m->ram[o] | (m->ram[o + 1] << 8));
	}
	if (a >= 0xf8000 && a < 0xf8800) {
		unsigned off = (a - 0xf8000) >> 1;
		if (m->dmacontrol[1] & 1)
			return m->spriteram_buffer[off];
		return m->spriteram[off | ((m->videocontrol << 10) & 0x400)];
	}
	if (a >= 0xf8800 && a < 0xf9000) {
		unsigned off = (a - 0xf8800) >> 1;
		if (m->dmacontrol[1] & 2)
			return m->palette[off | ((m->videocontrol << 2) & 0x1c00)];
		return m->paletteram[off | ((m->videocontrol << 9) & 0xc00)];
	}
	return 0;   /* unmapped (MAME's unmap value is 0) */
}

static void main_write16(void *ctx, uint32_t a, uint16_t data, uint16_t mask)
{
	M92 *m = (M92 *)ctx;
	if (a >= 0xe0000 && a < 0xf0000) {   /* work RAM, watched */
		unsigned o = a - 0xe0000;
		for (int k = 0; k < 2; k++)
			if ((mask >> (8 * k)) & 0xff) {
				uint8_t before = m->ram[o + k], now = (uint8_t)(data >> (8 * k));
				m->ram[o + k] = now;
				if (watch_fn && a + k >= watch_lo && a + k <= watch_hi) watch_fn(m, a + k, 1, before, now);
			}
		return;
	}
	if (watch_fn && a >= watch_lo && a <= watch_hi && (a < 0xe0000 || a >= 0xf0000)) {
		const uint16_t before = a >= 0xd0000 && a < 0xe0000 ? (uint16_t)(m->vram[a - 0xd0000] | m->vram[a - 0xd0000 + 1] << 8) : 0;
		watch_fn(m, a, 1, (uint8_t)before, (uint8_t)data);
		if (mask & 0xff00) watch_fn(m, a + 1, 1, (uint8_t)(before >> 8), (uint8_t)(data >> 8));
	}
	if (a >= 0xd0000 && a < 0xe0000) {   /* VRAM (page writes normally) */
		unsigned o = a - 0xd0000;
		if (mask & 0x00ff) m->vram[o] = (uint8_t)data;
		if (mask & 0xff00) m->vram[o + 1] = (uint8_t)(data >> 8);
		return;
	}
	if (a >= 0xf8000 && a < 0xf8800) {
		unsigned off = (a - 0xf8000) >> 1;
		uint16_t *p = (m->dmacontrol[1] & 1) ? &m->spriteram_buffer[off] : &m->spriteram[off | ((m->videocontrol << 10) & 0x400)];
		*p = (uint16_t)((*p & ~mask) | (data & mask));
		return;
	}
	if (a >= 0xf8800 && a < 0xf9000) {
		unsigned off = (a - 0xf8800) >> 1;
		if (m->dmacontrol[1] & 2)
			m92_palette_write(m, off | ((m->videocontrol << 2) & 0x1c00), data, mask);
		else {
			uint16_t *p = &m->paletteram[off | ((m->videocontrol << 9) & 0xc00)];
			*p = (uint16_t)((*p & ~mask) | (data & mask));
		}
		return;
	}
	if (a >= 0xf9000 && a < 0xf9010) {
		dmacontrol_w(m, (a - 0xf9000) >> 1, data, mask);
		return;
	}
	if (a >= 0xf9800 && a < 0xf9802) {
		m->videocontrol = (uint16_t)((m->videocontrol & ~mask) | (data & mask));
		return;
	}
}

static uint16_t main_in16(void *ctx, uint32_t port, uint16_t mask)
{
	M92 *m = (M92 *)ctx;
	switch (port & 0xfe) {
	case 0x00: return m->in.p1_p2;
	case 0x02: return (uint16_t)((m->in.coins & 0x7f) | (m->dma_busy ? 0x80 : 0) | ((m->in.dsw3 & ~((m->in.coins >> 8) & 0xf0)) << 8));
	case 0x04: return m->in.dsw;
	case 0x06: return m->in.p3_p4;
	case 0x08:
		if (mask & 0x00ff) {
			/* soundlatch2 read clears its pending flag */
			latch_set_written(m, &m->soundlatch2, 0);
			return m->soundlatch2.value;
		}
		return 0;
	case 0x40: case 0x42:
		if (mask & 0x00ff)
			return pic_read(m, (port & 0x02) >> 1);
		return 0;
	}
	return 0;
}

static void main_out16(void *ctx, uint32_t port, uint16_t data, uint16_t mask)
{
	M92 *m = (M92 *)ctx;
	port &= 0xfe;
	if (port == 0x00) {
		if (mask & 0x00ff) {
			/* generic_latch_8::write -> synchronize(): seen at the end of this slice */
			add_event(m, main_now(m), EV_SOUNDLATCH, data & 0xff);
			if (m92_sound_log) m92_sound_log(m, (uint8_t)data);
			abort_main_slice(m);
		}
		return;
	}
	if (port == 0x02) {
		if (mask & 0x00ff) m->coin_counter = data & 0xff;
		return;
	}
	if (port == 0x40 || port == 0x42) {
		if (mask & 0x00ff) pic_write(m, (port & 2) >> 1, (uint8_t)data);
		return;
	}
	if (port >= 0x80 && port < 0x98) {
		int layer = (port - 0x80) >> 3;
		unsigned off = ((port - 0x80) & 7) >> 1;
		uint16_t *p = &m->pf_control[layer][off];
		*p = (uint16_t)((*p & ~mask) | (data & mask));
		return;
	}
	if (port >= 0x98 && port < 0xa0) {
		master_control_w(m, (port - 0x98) >> 1, data, mask);
		return;
	}
	if (port == 0xc0) {
		/* data != 0 releases the sound CPU's reset (CLEAR_LINE), 0 holds it */
		int hold = data ? 0 : 1;
		if (m92_sound_trace && hold != m->sound_reset) m92_sound_trace(m, hold ? 1 : 2, 0, main_now(m));
		if (m->sound_reset && !hold)
			m92_sound_reset(m->snd);
		m->sound_reset = (uint8_t)hold;
		return;
	}
}

/* ---- setup --------------------------------------------------------------------- */
void m92_set_program(M92 *m, const uint8_t *rom)
{
	NecBus *b = &m->bus;
	m->rom = rom;
	for (unsigned a = 0; a < 0xc0000; a += 0x1000)
		b->rpage[a >> 12] = rom + a;
	for (unsigned a = 0xc0000; a < 0xd0000; a += 0x1000)
		b->rpage[a >> 12] = rom + (a - 0xc0000);
	b->rpage[0xfffff >> 12] = rom + 0x7f000;
}

void m92_set_program_extra(M92 *m, const uint8_t *block)
{
	NecBus *b = &m->bus;
	for (unsigned a = 0xc0000; a < 0xd0000; a += 0x1000)
		b->rpage[a >> 12] = block ? block + (a - 0xc0000) : m->rom + (a - 0xc0000);
}

void m92_programs_changed(M92 *m, const uint8_t *maincpu)
{
	hook_register_main_program(&m->main, maincpu);
	if (m->snd) m92_sound_program_changed(m->snd);
}

void m92_init(M92 *m, const uint8_t *maincpu, const uint8_t *gfx1, const uint8_t *gfx2)
{
	struct M92Sound *snd = m->snd;
	struct NvVideo *nv = m->nv;
	const uint8_t renderer = m->renderer;
	memset(m, 0, sizeof(*m));
	m->snd = snd;
	m->nv = nv;
	m->renderer = renderer;
	m->rom = maincpu;
	m->gfx1 = gfx1;
	m->gfx2 = gfx2;
	m->layer_mask = 0xf;
	NecBus *b = &m->bus;
	memset(b, 0, sizeof(*b));
	b->read16 = main_read16;
	b->write16 = main_write16;
	b->in16 = main_in16;
	b->out16 = main_out16;
	b->irq_ack = pic_acknowledge;
	b->ctx = m;
	/* ROM 00000-BFFFF, mirror of 00000-0FFFF at C0000, the reset stub at FFFF0 */
	for (unsigned a = 0; a < 0xc0000; a += 0x1000)
		b->rpage[a >> 12] = maincpu + a;
	for (unsigned a = 0xc0000; a < 0xd0000; a += 0x1000)
		b->rpage[a >> 12] = maincpu + (a - 0xc0000);
	for (unsigned a = 0xd0000; a < 0xe0000; a += 0x1000) {
		b->rpage[a >> 12] = m->vram + (a - 0xd0000);
		b->wpage[a >> 12] = m->vram + (a - 0xd0000);
	}
	for (unsigned a = 0xe0000; a < 0xf0000; a += 0x1000) {
		b->rpage[a >> 12] = m->ram + (a - 0xe0000);
		b->wpage[a >> 12] = m->ram + (a - 0xe0000);
	}
	b->rpage[0xfffff >> 12] = maincpu + 0x7f000;   /* FF000-FFFFF reads ROM 7F000-7FFFF (only FFFF0- is mapped) */
	v33_init(&m->main, b);
	hook_register_main_program(&m->main, maincpu);
	/* inputs released, DIP switches at the factory settings */
	m->in.p1_p2 = 0xffff;
	m->in.coins = 0xff7f;
	m->in.dsw3 = 0xff;
	m->in.p3_p4 = 0xffff;
	m->in.dsw = 0xffbf;
}

void m92_reset(M92 *m)
{
	/* (a reset leaves some of the CPUs' and the sound board's inner workings as they were: counters, the sound
	 * CPU's RAM, the chips' internals. From the second reset on, everything is put back as it was after the first) */
	if (m->power_on_state) m92_state_load(m, m->power_on_state);
	memset(m->ram, 0, sizeof(m->ram));
	memset(m->vram, 0, sizeof(m->vram));
	memset(m->spriteram, 0, sizeof(m->spriteram));
	memset(m->spriteram_buffer, 0, sizeof(m->spriteram_buffer));
	memset(m->paletteram, 0, sizeof(m->paletteram));
	memset(m->palette, 0, sizeof(m->palette));
	memset(m->dmacontrol, 0, sizeof(m->dmacontrol));
	m->videocontrol = 0;
	m->raster_irq_position = -1;
	m->dma_busy = 1;                       /* machine_reset */
	memset(m->pf_vram_base, 0, sizeof(m->pf_vram_base));
	memset(m->pf_control, 0, sizeof(m->pf_control));
	memset(m->pf_master_control, 0, sizeof(m->pf_master_control));
	memset(&m->pic, 0, sizeof(m->pic));
	m->pic.current_level = -1;
	m->pic.state = 4;      /* device_reset: READY */
	memset(&m->soundlatch, 0, sizeof(m->soundlatch));
	memset(&m->soundlatch2, 0, sizeof(m->soundlatch2));
	m->sound_reset = 0;
	memset(m->mod, 0, sizeof(m->mod));
	m->frame_time = m->main_time = m->sound_time = 0;
	m->scanline = 0;
	m->nevents = 0;
	m->frame_number = 0;
	m->last_rendered_line = 0;
	m->main_held = false;
	m92_video_reset(m);
	v33_reset(&m->main);
	m92_sound_power_on(m->snd);
	if (!m->power_on_state && m->snd) {
		m->power_on_state = (uint8_t *)malloc(m92_state_size());
		if (m->power_on_state) m92_state_save(m, m->power_on_state);
	}
}

/* ---- the scheduler --------------------------------------------------------------- */
static void scanline_interrupt(M92 *m, int scanline)
{
	/* raster interrupt */
	if (m->render_split && scanline % m->render_split == 0 && scanline != m->raster_irq_position)
		m92_render_lines(m, m->last_rendered_line, scanline + 1);
	if (scanline == m->raster_irq_position) {
		m92_render_lines(m, m->last_rendered_line, scanline + 1);   /* update_partial(scanline) */
		m92_pic_set_irq(m, 2, 1);
	} else {
		m92_pic_set_irq(m, 2, 0);
	}
	/* VBLANK interrupt */
	if (scanline == M92_VIS_Y1) {
		m92_finish_frame(m);
		m92_pic_set_irq(m, 0, 1);
	} else {
		m92_pic_set_irq(m, 0, 0);
	}
}

static void run_event(M92 *m, M92Event *e)
{
	switch (e->kind) {
	case EV_DMA_DONE:
		m->dma_busy = 1;
		m92_pic_set_irq(m, 1, 1);
		break;
	case EV_SOUNDLATCH:
		if (m->no_tunes && e->param >= 1 && e->param < 0x20) break;
		m->soundlatch.value = (uint8_t)e->param;
		latch_set_written(m, &m->soundlatch, 1);
		break;
	case EV_SOUNDLATCH2:
		if (m92_sound_trace) m92_sound_trace(m, 3, (unsigned)e->param, e->when);
		m->soundlatch2.value = (uint8_t)e->param;
		latch_set_written(m, &m->soundlatch2, 1);
		break;
	}
}

static int64_t next_event_time(M92 *m)
{
	int64_t t = (int64_t)m->scanline * SCAN_ATTOS;
	if (m->scanline >= M92_VTOTAL)
		t = FRAME_ATTOS;
	for (int i = 0; i < m->nevents; i++)
		if (m->events[i].when < t)
			t = m->events[i].when;
	int64_t st = from_sound(m, m92_sound_next_event(m->snd));
	if (st < t)
		t = st;
	return t;
}

/* fire everything due at `now`, in time order */
static void fire_due(M92 *m, int64_t now)
{
	for (;;) {
		m92_sound_fire_due(m->snd, to_sound(m, now));
		if (m->pic.update_pending)
			pic_timer_tick(m);
		int best = -1;
		for (int i = 0; i < m->nevents; i++)
			if (m->events[i].when <= now && (best < 0 || m->events[i].when < m->events[best].when))
				best = i;
		int64_t line_t = (int64_t)m->scanline * SCAN_ATTOS;
		int line_due = m->scanline < M92_VTOTAL && line_t <= now;
		if (best < 0 && !line_due)
			break;
		if (line_due && (best < 0 || line_t <= m->events[best].when)) {
			scanline_interrupt(m, m->scanline);
			m->scanline++;
			continue;
		}
		M92Event e = m->events[best];
		m->events[best] = m->events[--m->nevents];
		run_event(m, &e);
	}
	if (m->pic.update_pending)
		pic_timer_tick(m);
}

void m92_run_frame(M92 *m)
{
	m->frame_ready = false;
	while (m->frame_time < FRAME_ATTOS) {
		fire_due(m, m->frame_time);
		if (m->line_call && m->line_call(m)) m->line_call = NULL;
		int64_t target = next_event_time(m);
		if (target > FRAME_ATTOS) target = FRAME_ATTOS;
		if (target <= m->frame_time) {
			if (target >= FRAME_ATTOS) break;
			continue;
		}
		/* the main CPU (not while the jukebox plays) */
		if (m->main_held) {
			if (m->main_time < target) m->main_time = target;
		} else if (m->main_time < target) {
			const int64_t apc = main_attos(m);
			int64_t cycles = (target - m->main_time) / apc;
			if (cycles > 0) {
				int ran = v33_run(&m->main, (int)cycles);
				m->main_time += (int64_t)ran * apc;
				/* an aborted slice moves the target back to where it stopped */
				if (m->main_time < target)
					target = m->main_time > m->frame_time ? m->main_time : m->frame_time;
			}
		}
		/* the sound CPU, up to the same time */
		if (!m->sound_reset) {
			const int64_t want = to_sound(m, target);
			int64_t t = m92_sound_run(m->snd, want);
			if (t < want) {
				t = from_sound(m, t);
				target = t > m->frame_time ? t : m->frame_time;
			}
		} else {
			m92_sound_idle(m->snd, to_sound(m, target));
		}
		m->frame_time = target;
	}
	fire_due(m, m->frame_time);
	/* next frame: times relative to its start */
	m->frame_time -= FRAME_ATTOS;
	m->main_time -= FRAME_ATTOS;
	m92_sound_rebase(m->snd, to_sound(m, FRAME_ATTOS));
	m92_sound_frame_end(m->snd);
	for (int i = 0; i < m->nevents; i++)
		m->events[i].when -= FRAME_ATTOS;
	m->scanline = 0;
	m->frame_number++;
}

void m92_sound_command(M92 *m, uint8_t command)
{
	add_event(m, m->frame_time, EV_SOUNDLATCH, command);
}

/* ---- save states ------------------------------------------------------------------- */
#define STATE_BEGIN offsetof(M92, main)
#define STATE_END offsetof(M92, in)
#include <stddef.h>

size_t m92_state_size(void)
{
	return STATE_END - STATE_BEGIN + sizeof(NecCpu) /* fix-ups */ + m92_sound_state_size();
}

void m92_state_save(const M92 *m, uint8_t *out)
{
	memcpy(out, (const uint8_t *)m + STATE_BEGIN, STATE_END - STATE_BEGIN);
	nec_scrub_saved((NecCpu *)out);
	memset(out + (STATE_END - STATE_BEGIN), 0, sizeof(NecCpu));
	m92_sound_state_save(m->snd, out + (STATE_END - STATE_BEGIN) + sizeof(NecCpu));
}

void m92_state_load(M92 *m, const uint8_t *in)
{
	/* keep the pointers (registers, bus, dispatch table) of the live CPU */
	NecCpu keep = m->main;
	memcpy((uint8_t *)m + STATE_BEGIN, in, STATE_END - STATE_BEGIN);
	m->main.rw = m->main.own_regs;
	m->main.rb = (uint8_t *)m->main.own_regs;
	m->main.sr = m->main.own_sregs;
	m->main.bus = keep.bus;
	m->main.dispatch = keep.dispatch;
	m->main.code_lo = keep.code_lo;
	m->main.code_hi = keep.code_hi;
	m->main.on_interp_miss = keep.on_interp_miss;
	m->main.hook_pc = keep.hook_pc;
	m->main.hook_pc2 = keep.hook_pc2;
	m->main.on_hook = keep.on_hook;
	m->main.hook_ctx = keep.hook_ctx;
	m->main.ext = keep.ext;
	m->main.interp_steps = keep.interp_steps;
	m92_sound_state_load(m->snd, in + (STATE_END - STATE_BEGIN) + sizeof(NecCpu));
}
