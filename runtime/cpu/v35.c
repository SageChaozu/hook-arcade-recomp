/*
 * v35.c - NEC V35 core: internal RAM and SFRs, the priority interrupt
 * controller, the interpreter and dispatcher (after MAME v25.cpp and
 * v25sfr.cpp, BSD-3-Clause, Bryan McPhail, Alex W. Jackson et al.).
 *
 * Only what Irem's sound boards use is modelled beyond MAME's defaults:
 * the serial ports, timers 0/1, DMA and macro service are not (the Hook
 * sound program sets none of them up); using one is reported once.
 */
#define NEC_V25 1
#include "nec_ops.h"
#include "v35.h"
#include <string.h>

#define EXT(cpu) ((V35Ext *)(cpu)->ext)
#define V35_NMI_IRQ NEC_NMI_IRQ
#define V35_INT_IRQ NEC_INT_IRQ

static void v35_warn(const char *what)
{
	static char seen[64][32];
	static int n;
	for (int i = 0; i < n; i++)
		if (!strcmp(seen[i], what)) return;
	if (n < 64) { strncpy(seen[n], what, 31); n++; }
	fprintf(stderr, "v35: %s is not emulated\n", what);
}

void v35_set_rb(NecCpu *cpu, unsigned bank)
{
	V35Ext *e = EXT(cpu);
	cpu->RB = (uint8_t)(bank & 7);
	cpu->rw = (uint16_t *)e->iram + (cpu->RB << 4);
	cpu->rb = e->iram + (cpu->RB << 5);
	cpu->sr = cpu->rw;
}

void v35_fix_pointers(NecCpu *cpu) { v35_set_rb(cpu, cpu->RB); }

/* nec_bankswitch(): register bank switching interrupt / BRKCS */
void v35_bankswitch(NecCpu *cpu, unsigned bank_num)
{
	int tmp = nec_compress_flags(cpu);
	cpu->rep_params = 0;
	cpu->TF = cpu->IF = 0;
	cpu->MF = cpu->mode_state;
	v35_set_rb(cpu, bank_num);
	W(V25_PSW_SAVE) = (uint16_t)tmp;
	W(V25_PC_SAVE) = cpu->ip;
	cpu->prev_ip = cpu->ip = W(V25_VECTOR_PC);
	CHANGE_PC;
}

void v35_fint(NecCpu *cpu)
{
	V35Ext *e = EXT(cpu);
	for (unsigned tmp = 1; tmp < 0x100; tmp <<= 1)
		if (e->ISPR & tmp) { e->ISPR &= (uint8_t)~tmp; break; }
}

/* ---- SFRs -------------------------------------------------------------------------- */
static uint8_t read_irqcontrol(NecCpu *cpu, uint32_t source, uint8_t priority)
{
	V35Ext *e = EXT(cpu);
	return (uint8_t)(((cpu->pending_irq & source) ? 0x80 : 0x00) |
		((e->unmasked_irq & source) ? 0x00 : 0x40) |
		((e->macro_service & source) ? 0x20 : 0x00) |
		((e->bankswitch_irq & source) ? 0x10 : 0x00) | priority);
}

static void write_irqcontrol(NecCpu *cpu, uint32_t source, uint8_t d)
{
	V35Ext *e = EXT(cpu);
	if (d & 0x80) cpu->pending_irq |= source; else cpu->pending_irq &= ~source;
	if (d & 0x40) e->unmasked_irq &= ~source; else e->unmasked_irq |= source;
	if (d & 0x20) { if (!(e->macro_service & source)) v35_warn("macro service"); e->macro_service |= source; }
	else e->macro_service &= ~source;
	if (d & 0x10) e->bankswitch_irq |= source; else e->bankswitch_irq &= ~source;
}

uint8_t v35_sfr_rd8(NecCpu *cpu, unsigned sfr)
{
	V35Ext *e = EXT(cpu);
	sfr &= 0xff;
	switch (sfr) {
	case 0x00: case 0x10: case 0x38: return 0xff;   /* P0, P2, PT: nothing connected */
	case 0x08:
		return (uint8_t)(0xf0 | (cpu->nmi_state ? 0 : 1) | (e->intp_state[0] ? 0 : 2) |
			(e->intp_state[1] ? 0 : 4) | (e->intp_state[2] ? 0 : 8));
	case 0x40: return e->intm;
	case 0x44: case 0x45: case 0x46: return e->ems[sfr - 0x44];
	case 0x4c: return read_irqcontrol(cpu, V35_INTP0, e->priority_intp);
	case 0x4d: return read_irqcontrol(cpu, V35_INTP1, 7);
	case 0x4e: return read_irqcontrol(cpu, V35_INTP2, 7);
	case 0xe1: return e->rfm;
	case 0xe8: return (uint8_t)e->wtc;
	case 0xe9: return (uint8_t)(e->wtc >> 8);
	case 0xea: return (uint8_t)((cpu->F0 << 3) | (cpu->F1 << 5));
	case 0xeb: {
		uint8_t ret = e->RAMEN ? 0x40 : 0;
		switch (e->TB) { case 13: ret |= 0x04; break; case 16: ret |= 0x08; break; case 20: ret |= 0x0c; break; }
		switch (e->PCK) { case 4: ret |= 0x01; break; case 8: ret |= 0x02; break; }
		return ret;
	}
	case 0xec: return read_irqcontrol(cpu, V35_INTTB, 7);
	case 0xef: return e->IRQS;
	case 0xfc: return e->ISPR;
	case 0xff: return (uint8_t)(e->IDB >> 12);
	}
	return e->sfr[sfr];
}

void v35_sfr_wr8(NecCpu *cpu, unsigned sfr, uint8_t d)
{
	V35Ext *e = EXT(cpu);
	sfr &= 0xff;
	e->sfr[sfr] = d;
	switch (sfr) {
	case 0x40: e->intm = d & 0x55; return;
	case 0x44: case 0x45: case 0x46: e->ems[sfr - 0x44] = d & 0xf7; return;
	case 0x4c: write_irqcontrol(cpu, V35_INTP0, d); e->priority_intp = d & 7; return;
	case 0x4d: write_irqcontrol(cpu, V35_INTP1, d); return;
	case 0x4e: write_irqcontrol(cpu, V35_INTP2, d); return;
	case 0xe1: e->rfm = d; return;
	case 0xe8: e->wtc = (uint16_t)((e->wtc & 0xff00) | d); return;
	case 0xe9: e->wtc = (uint16_t)((e->wtc & 0x00ff) | (d << 8)); return;
	case 0xea: cpu->F0 = (d >> 3) & 1; cpu->F1 = (d >> 5) & 1; return;
	case 0xeb: {
		static const int timebases[4] = { 10, 13, 16, 20 };
		static const int clocks[4] = { 2, 4, 8, 0 };
		e->RAMEN = (d & 0x40) == 0x40;
		e->TB = (uint8_t)timebases[(d & 0x0c) >> 2];
		e->PCK = (uint8_t)clocks[d & 3];
		if (e->PCK == 0) e->PCK = 8;
		e->tb_clocks = 0;   /* m_timers[3]->adjust(...) restarts the time base */
		return;
	}
	case 0xec: write_irqcontrol(cpu, V35_INTTB, d & 0xc0); return;
	case 0xff: e->IDB = ((uint32_t)d << 12) | 0xe00; return;
	case 0x01: case 0x02: case 0x09: case 0x0a: case 0x11: case 0x12: case 0x3b:
		return;   /* port modes: MAME only logs them */
	}
	if ((sfr >= 0x60 && sfr <= 0x7e) || (sfr >= 0x80 && sfr <= 0x9e) || (sfr >= 0xa0 && sfr <= 0xad))
		if (d) v35_warn("serial/timer/DMA SFR");
}

static inline int in_window(V35Ext *e, uint32_t a)
{
	return ((a & 0xffe00) == e->IDB && (e->RAMEN || (a & 0x100))) || a == 0xfffff;
}

static inline uint8_t window_rd8(NecCpu *cpu, uint32_t a)
{
	V35Ext *e = EXT(cpu);
	unsigned o = a & 0x1ff;
	if (o < 0x100) return e->iram[o];
	return v35_sfr_rd8(cpu, o);
}

static inline void window_wr8(NecCpu *cpu, uint32_t a, uint8_t v)
{
	V35Ext *e = EXT(cpu);
	unsigned o = a & 0x1ff;
	if (o < 0x100) { e->iram[o] = v; return; }
	v35_sfr_wr8(cpu, o, v);
}

/* the program space: 20-bit, 16-bit bus */
static inline uint8_t prog_rd8(NecCpu *cpu, uint32_t a)
{
	a &= 0xfffff;
	const uint8_t *p = cpu->bus->rpage[a >> 12];
	if (p) return p[a & 0xfff];
	uint16_t sh = (a & 1) * 8;
	return (uint8_t)(cpu->bus->read16(cpu->bus->ctx, a & ~1u, (uint16_t)(0xffu << sh)) >> sh);
}
static inline void prog_wr8(NecCpu *cpu, uint32_t a, uint8_t v)
{
	a &= 0xfffff;
	uint8_t *p = cpu->bus->wpage[a >> 12];
	if (p) { p[a & 0xfff] = v; return; }
	uint16_t sh = (a & 1) * 8;
	cpu->bus->write16(cpu->bus->ctx, a & ~1u, (uint16_t)(v << sh), (uint16_t)(0xffu << sh));
}

uint8_t v35_rd8(NecCpu *cpu, uint32_t a)
{
	a &= 0xfffff;
	if (in_window(EXT(cpu), a)) return window_rd8(cpu, a);
	return prog_rd8(cpu, a);
}

uint16_t v35_rd16(NecCpu *cpu, uint32_t a)
{
	a &= 0xfffff;
	if (a & 1)
		return (uint16_t)(v35_rd8(cpu, a) | (v35_rd8(cpu, (a + 1) & 0xfffff) << 8));
	V35Ext *e = EXT(cpu);
	if (a == 0xffffe)
		return (uint16_t)(prog_rd8(cpu, a) | (window_rd8(cpu, 0xfffff) << 8));
	if ((a & 0xffe00) == e->IDB && (e->RAMEN || (a & 0x100)))
		return (uint16_t)(window_rd8(cpu, a) | (window_rd8(cpu, a + 1) << 8));
	const uint8_t *p = cpu->bus->rpage[a >> 12];
	if (p) return (uint16_t)(p[a & 0xfff] | (p[(a & 0xfff) + 1] << 8));
	return cpu->bus->read16(cpu->bus->ctx, a, 0xffff);
}

void v35_wr8(NecCpu *cpu, uint32_t a, uint8_t v)
{
	a &= 0xfffff;
	if (in_window(EXT(cpu), a)) { window_wr8(cpu, a, v); return; }
	prog_wr8(cpu, a, v);
}

void v35_wr16(NecCpu *cpu, uint32_t a, uint16_t v)
{
	a &= 0xfffff;
	if (a & 1) { v35_wr8(cpu, a, (uint8_t)v); v35_wr8(cpu, (a + 1) & 0xfffff, (uint8_t)(v >> 8)); return; }
	V35Ext *e = EXT(cpu);
	if (a == 0xffffe) { prog_wr8(cpu, a, (uint8_t)v); window_wr8(cpu, 0xfffff, (uint8_t)(v >> 8)); return; }
	if ((a & 0xffe00) == e->IDB && (e->RAMEN || (a & 0x100))) {
		window_wr8(cpu, a, (uint8_t)v);
		window_wr8(cpu, a + 1, (uint8_t)(v >> 8));
		return;
	}
	uint8_t *p = cpu->bus->wpage[a >> 12];
	if (p) { p[a & 0xfff] = (uint8_t)v; p[(a & 0xfff) + 1] = (uint8_t)(v >> 8); return; }
	cpu->bus->write16(cpu->bus->ctx, a, v, 0xffff);
}

/* the I/O space is not connected on Irem's sound boards */
uint8_t v35_in8(NecCpu *cpu, uint32_t port) { (void)cpu; (void)port; return 0; }
uint16_t v35_in16(NecCpu *cpu, uint32_t port) { (void)cpu; (void)port; return 0; }
void v35_out8(NecCpu *cpu, uint32_t port, uint8_t v) { (void)cpu; (void)port; (void)v; }
void v35_out16(NecCpu *cpu, uint32_t port, uint16_t v) { (void)cpu; (void)port; (void)v; }

/* ---- interrupts (v25.cpp external_int) ------------------------------------------------ */
static void v35_external_int(NecCpu *cpu)
{
	V35Ext *e = EXT(cpu);
	const uint32_t SOURCES = V35_INTTU0 | V35_INTTU1 | V35_INTTU2 | V35_INTD0 | V35_INTD1 | V35_INTP0 | V35_INTP1 |
		V35_INTP2 | V35_INTSER0 | V35_INTSR0 | V35_INTST0 | V35_INTSER1 | V35_INTSR1 | V35_INTST1 | V35_INTTB;
	uint32_t pending = cpu->pending_irq & e->unmasked_irq;
	if (pending & V35_NMI_IRQ) {
		nec_interrupt(cpu, 2, NEC_SRC_NMI);
		cpu->pending_irq &= ~V35_NMI_IRQ;
	} else if (pending & SOURCES) {
		int i = -1;
		uint32_t source = 0;
		uint8_t vector = 0;
		while (++i < 8) {
			if (e->ISPR & (1 << i)) break;
			if (e->priority_inttu == i) {
				if (pending & V35_INTTU0) { source = V35_INTTU0; vector = 28; break; }
				if (pending & V35_INTTU1) { source = V35_INTTU1; vector = 29; break; }
				if (pending & V35_INTTU2) { source = V35_INTTU2; vector = 30; break; }
			}
			if (e->priority_intd == i) {
				if (pending & V35_INTD0) { source = V35_INTD0; vector = 20; break; }
				if (pending & V35_INTD1) { source = V35_INTD1; vector = 21; break; }
			}
			if (e->priority_intp == i) {
				if (pending & V35_INTP0) { source = V35_INTP0; vector = 24; break; }
				if (pending & V35_INTP1) { source = V35_INTP1; vector = 25; break; }
				if (pending & V35_INTP2) { source = V35_INTP2; vector = 26; break; }
			}
			if (e->priority_ints0 == i) {
				if (pending & V35_INTSER0) { source = V35_INTSER0; vector = 12; break; }
				if (pending & V35_INTSR0) { source = V35_INTSR0; vector = 13; break; }
				if (pending & V35_INTST0) { source = V35_INTST0; vector = 14; break; }
			}
			if (e->priority_ints1 == i) {
				if (pending & V35_INTSER1) { source = V35_INTSER1; vector = 16; break; }
				if (pending & V35_INTSR1) { source = V35_INTSR1; vector = 17; break; }
				if (pending & V35_INTST1) { source = V35_INTST1; vector = 18; break; }
			}
			if (i == 7 && (pending & V35_INTTB)) { source = V35_INTTB; vector = 31; break; }
		}
		if (source != 0) {
			cpu->pending_irq &= ~source;
			if (e->macro_service & source) {
				v35_warn("macro service interrupt");
			} else {
				e->IRQS = vector;
				e->ISPR |= (uint8_t)(1 << i);
				if (e->bankswitch_irq & source)
					v35_bankswitch(cpu, (unsigned)i);
				else
					nec_interrupt(cpu, vector, source);
			}
		}
	} else if (pending & V35_INT_IRQ) {
		nec_interrupt(cpu, (unsigned)-1, NEC_SRC_IRQ);
		cpu->irq_state = 0;
		cpu->pending_irq &= ~V35_INT_IRQ;
	}
}

static inline void v35_irq_check(NecCpu *cpu)
{
	if (cpu->no_interrupt == 0 && (cpu->pending_irq & EXT(cpu)->unmasked_irq)) {
		if (cpu->pending_irq & V35_NMI_IRQ) v35_external_int(cpu);
		else if (cpu->IF) v35_external_int(cpu);
	}
}

#define NEC_IRQ_CHECK(cpu) v35_irq_check(cpu)
#define NEC_PREFIX v35
#include "nec_interp.inc"

/* MAME's halted V25 wakes up on any pending, unmasked source of a level
 * that isn't in service */
static void v35_check_wake(NecCpu *cpu)
{
	V35Ext *e = EXT(cpu);
	uint32_t pending = cpu->pending_irq & e->unmasked_irq;
	if (!cpu->halted || !pending) return;
	for (int i = 0; i < 8; i++) {
		if (e->ISPR & (1 << i)) break;
		if (e->priority_inttu == i && (pending & (V35_INTTU0 | V35_INTTU1 | V35_INTTU2))) cpu->halted = 0;
		if (e->priority_intd == i && (pending & (V35_INTD0 | V35_INTD1))) cpu->halted = 0;
		if (e->priority_intp == i && (pending & (V35_INTP0 | V35_INTP1 | V35_INTP2))) cpu->halted = 0;
		if (e->priority_ints0 == i && (pending & (V35_INTSER0 | V35_INTSR0 | V35_INTST0))) cpu->halted = 0;
		if (e->priority_ints1 == i && (pending & (V35_INTSER1 | V35_INTSR1 | V35_INTST1))) cpu->halted = 0;
		if (i == 7 && (pending & V35_INTTB)) cpu->halted = 0;
	}
}

int v35_run_slice(NecCpu *cpu, int cycles)
{
	v35_check_wake(cpu);
	return v35_run(cpu, cycles);
}

void v35_init(NecCpu *cpu, V35Ext *ext, NecBus *bus, const uint8_t *decrypt)
{
	memset(cpu, 0, sizeof(*cpu));
	memset(ext, 0, sizeof(*ext));
	cpu->ext = ext;
	cpu->bus = bus;
	cpu->chip = NEC_TYPE_V30;
	cpu->prefetch_size = 6;
	cpu->prefetch_cycles = 2;
	cpu->decrypt = decrypt;
	v35_set_rb(cpu, 7);
}

void v35_reset(NecCpu *cpu)
{
	V35Ext *e = EXT(cpu);
	cpu->ip = 0; cpu->prev_ip = 0; cpu->rep_ip = 0;
	cpu->IBRK = 1; cpu->F0 = 0; cpu->F1 = 0;
	cpu->TF = 0; cpu->IF = 0; cpu->DF = 0;
	cpu->SignVal = 0; cpu->AuxVal = 0; cpu->OverVal = 0; cpu->ZeroVal = 1; cpu->CarryVal = 0; cpu->ParityVal = 1;
	cpu->pending_irq = 0;
	e->unmasked_irq = V35_INT_IRQ | V35_NMI_IRQ;
	e->macro_service = 0; e->bankswitch_irq = 0;
	e->priority_inttu = e->priority_intd = e->priority_intp = e->priority_ints0 = e->priority_ints1 = 7;
	e->IRQS = e->ISPR = 0;
	cpu->nmi_state = 0; cpu->irq_state = 0; cpu->poll_state = 1;
	cpu->mode_state = cpu->MF = cpu->decrypt ? 0 : 1;
	e->intm = 0;
	cpu->halted = 0; cpu->rep_params = 0; cpu->no_interrupt = 0;
	cpu->seg_prefix = 0;
	e->RAMEN = 1; e->TB = 20; e->PCK = 8; e->rfm = 0xfc; e->wtc = 0xffff; e->IDB = 0xffe00;
	e->tb_clocks = 0;
	v35_set_rb(cpu, 7);
	S(PS) = 0xffff; S(SS) = 0; S(DS0) = 0; S(DS1) = 0;
	cpu->prefetch_count = 0;
	cpu->prefetch_reset = 1;
	cpu->icount = 0;
}

void v35_set_intp(NecCpu *cpu, int line, int state)
{
	V35Ext *e = EXT(cpu);
	if (e->intp_state[line] == state) return;
	e->intp_state[line] = (uint8_t)state;
	if (state)
		cpu->pending_irq |= (V35_INTP0 << line);
}

unsigned v35_clock_divider(NecCpu *cpu) { return EXT(cpu)->PCK; }

void v35_timebase(NecCpu *cpu, uint64_t clocks)
{
	V35Ext *e = EXT(cpu);
	uint64_t period = (uint64_t)e->PCK << e->TB;
	e->tb_clocks += clocks;
	if (e->tb_clocks >= period) {
		e->tb_clocks %= period;
		cpu->pending_irq |= V35_INTTB;
	}
}

/* the CPU as a program leaves it idling: at seg:ip with interrupts on, its stack at ss:sp and the data
 * segments the same as the stack's (for a driver done in native code that hands back to the CPU) */
void v35_set_idle(NecCpu *cpu, uint16_t seg, uint16_t ip, uint16_t ss, uint16_t sp)
{
	S(PS) = seg;
	S(SS) = ss;
	S(DS0) = ss;
	S(DS1) = ss;
	W(SP) = sp;
	cpu->ip = cpu->prev_ip = ip;
	cpu->IF = 1;
	cpu->halted = 0;
	cpu->no_interrupt = 0;
	cpu->rep_params = 0;
	cpu->seg_prefix = 0;
	cpu->pending_irq &= ~(V35_INTP0 | V35_INTP1 | V35_INTP2);
	EXT(cpu)->ISPR = 0;
	cpu->prefetch_count = 0;
	cpu->prefetch_reset = 1;
}

int v35_is_idle(NecCpu *cpu, uint16_t seg, uint16_t ip)
{
	return S(PS) == seg && cpu->ip == ip && cpu->IF && !EXT(cpu)->ISPR &&
		!(cpu->pending_irq & (V35_INTP0 | V35_INTP1 | V35_INTP2));
}
