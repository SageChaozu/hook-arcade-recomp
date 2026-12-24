/*
 * nec_ops.h - NEC V33/V35 instruction semantics shared by the recompiled C
 * and the fallback interpreter.
 *
 * Include once per translation unit after defining the variant:
 *     #define NEC_V25 0   (V33: main CPU)     or 1 (V35: sound CPU)
 *
 * Everything mirrors MAME's src/devices/cpu/nec (necmacro.h, necinstr.hxx,
 * nec.cpp / v25.cpp; BSD-3-Clause, Bryan McPhail, Alex W. Jackson et al.):
 * lazy flags, CLKS/CLKW/CLKM/CLKR cycle columns, the prefetch model, string
 * instruction REP loops that yield when the cycle budget runs out.
 */
#ifndef HOOK_NEC_OPS_H
#define HOOK_NEC_OPS_H

#include "nec.h"
#include <stdio.h>
#include <stdlib.h>

#ifndef NEC_V25
#error "define NEC_V25 (0 = V33, 1 = V35) before including nec_ops.h"
#endif

#if NEC_V25
  /* V35: registers live in the internal RAM register bank (MAME v25priv.ipp) */
  #define NEC_CHIP NEC_TYPE_V30
  #define NEC_HAS_DIV_QUIRK 1
  enum { DS1 = 7, PS = 6, SS = 5, DS0 = 4 };
  enum { AW = 15, CW = 14, DW = 13, BW = 12, SP = 11, BP = 10, IX = 9, IY = 8 };
  enum { AL = 0x1E, AH = 0x1F, CL = 0x1C, CH = 0x1D, DL = 0x1A, DH = 0x1B, BL = 0x18, BH = 0x19 };
  enum { V25_VECTOR_PC = 1, V25_PSW_SAVE = 2, V25_PC_SAVE = 3 };
#else
  #define NEC_CHIP NEC_TYPE_V33
  #define NEC_HAS_DIV_QUIRK 0
  enum { DS1 = 0, PS = 1, SS = 2, DS0 = 3 };
  enum { AW = 0, CW = 1, DW = 2, BW = 3, SP = 4, BP = 5, IX = 6, IY = 7 };
  enum { AL = 0, AH = 1, CL = 2, CH = 3, DL = 4, DH = 5, BL = 6, BH = 7 };
#endif

#define W(r) (cpu->rw[(r)])
#define B(r) (cpu->rb[(r)])
#define S(r) (cpu->sr[(r)])

/* a number of an instruction read from the program in place (tools/recompile.py, SOFT_LIMITS: numbers a session's rules
 * may change). The instruction's cycles are what they were: the fetch is not counted again. */
static inline uint8_t nec_prog8(const NecCpu *cpu, uint32_t a) { return cpu->bus->rpage[a >> 12][a & 0xfff]; }
#define NEC_PROG8S(a) ((uint16_t)(int16_t)(int8_t)nec_prog8(cpu, (a)))
#define NEC_PROG16(a) ((uint16_t)(nec_prog8(cpu, (a)) | nec_prog8(cpu, (a) + 1) << 8))

/* ModRM register tables (MAME Mod_RM): reg field and r/m field (mod == 3) */
static const uint8_t nec_wreg_of[8] = { AW, CW, DW, BW, SP, BP, IX, IY };
static const uint8_t nec_breg_of[8] = { AL, CL, DL, BL, AH, CH, DH, BH };

/* ---- flags -------------------------------------------------------------- */
#define CF (cpu->CarryVal != 0)
#define SF (cpu->SignVal < 0)
#define ZF (cpu->ZeroVal == 0)
#define PF (nec_parity_table[(uint8_t)cpu->ParityVal])
#define AF (cpu->AuxVal != 0)
#define OF (cpu->OverVal != 0)

#define NEC_SZPF_B(x) do { cpu->ParityVal = (uint32_t)(int32_t)(int8_t)(x); cpu->ZeroVal = cpu->ParityVal; cpu->SignVal = (int32_t)cpu->ZeroVal; } while (0)
#define NEC_SZPF_W(x) do { cpu->ParityVal = (uint32_t)(int32_t)(int16_t)(x); cpu->ZeroVal = cpu->ParityVal; cpu->SignVal = (int32_t)cpu->ZeroVal; } while (0)

/* ---- cycles: V33 column, or the V30 column for the V35 ------------------- */
#define CLK(n) do { int cc_ = (n); cpu->cur_cycles += cc_; cpu->icount -= cc_; } while (0)
#if NEC_CHIP == NEC_TYPE_V33
  #define NEC_COL(v20, v30, v33, v25) (v33)
  #define NEC_JMP_TAKEN 3
#else
  #define NEC_COL(v20, v30, v33, v25) (v30)
  #define NEC_JMP_TAKEN 10
#endif
#define CLKS(a, b, c, d) CLK(NEC_COL(a, b, c, d))
#define CLKW(ao, bo, co, do_, ae, be, ce, de, addr) CLK(((addr) & 1) ? NEC_COL(ao, bo, co, do_) : NEC_COL(ae, be, ce, de))
#define CLKM(modrm, a, b, c, d, am, bm, cm, dm) CLK(((modrm) >= 0xc0) ? NEC_COL(a, b, c, d) : NEC_COL(am, bm, cm, dm))
#define CLKR(modrm, ao, bo, co, do_, ae, be, ce, de, vall, v25all, addr) \
	do { if ((modrm) >= 0xc0) CLK(vall); else CLKW(ao, bo, co, do_, ae, be, ce, de, addr); } while (0)

/* start / end of one instruction (MAME: m_cur_cycles = 0 ... do_prefetch) */
static inline void nec_insn_begin(NecCpu *cpu) { cpu->cur_cycles = 0; }

static inline void nec_insn_end(NecCpu *cpu, int nbytes)
{
	cpu->prefetch_count -= nbytes;
	while (cpu->prefetch_count < 0) {
		cpu->prefetch_count++;
		if (cpu->cur_cycles > cpu->prefetch_cycles)
			cpu->cur_cycles -= cpu->prefetch_cycles;
		else
			cpu->icount -= cpu->prefetch_cycles;
	}
	if (cpu->prefetch_reset) {
		cpu->prefetch_count = 0;
		cpu->prefetch_reset = 0;
		return;
	}
	while (cpu->cur_cycles >= cpu->prefetch_cycles && cpu->prefetch_count < cpu->prefetch_size) {
		cpu->cur_cycles -= cpu->prefetch_cycles;
		cpu->prefetch_count++;
	}
}

#define CHANGE_PC (cpu->prefetch_reset = 1)

/* ---- memory --------------------------------------------------------------- */
#if NEC_V25
uint8_t v35_rd8(NecCpu *cpu, uint32_t a);
uint16_t v35_rd16(NecCpu *cpu, uint32_t a);
void v35_wr8(NecCpu *cpu, uint32_t a, uint8_t v);
void v35_wr16(NecCpu *cpu, uint32_t a, uint16_t v);
uint8_t v35_in8(NecCpu *cpu, uint32_t port);
uint16_t v35_in16(NecCpu *cpu, uint32_t port);
void v35_out8(NecCpu *cpu, uint32_t port, uint8_t v);
void v35_out16(NecCpu *cpu, uint32_t port, uint16_t v);
#define RD8(a) v35_rd8(cpu, (a))
#define RD16(a) v35_rd16(cpu, (a))
#define WR8(a, v) v35_wr8(cpu, (a), (uint8_t)(v))
#define WR16(a, v) v35_wr16(cpu, (a), (uint16_t)(v))
#define IN8(p) v35_in8(cpu, (p))
#define IN16(p) v35_in16(cpu, (p))
#define OUT8(p, v) v35_out8(cpu, (p), (uint8_t)(v))
#define OUT16(p, v) v35_out16(cpu, (p), (uint16_t)(v))
#else
static inline uint8_t nec_bus_rd8(NecCpu *cpu, uint32_t a)
{
	a &= 0xffffff;
	const uint8_t *p = cpu->bus->rpage[a >> 12];
	if (p) return p[a & 0xfff];
	uint16_t sh = (a & 1) * 8;
	return (uint8_t)(cpu->bus->read16(cpu->bus->ctx, a & ~1u, (uint16_t)(0xffu << sh)) >> sh);
}
static inline uint16_t nec_bus_rd16(NecCpu *cpu, uint32_t a)
{
	a &= 0xffffff;
	if (!(a & 1)) {
		const uint8_t *p = cpu->bus->rpage[a >> 12];
		if (p) return (uint16_t)(p[a & 0xfff] | (p[(a & 0xfff) + 1] << 8));
		return cpu->bus->read16(cpu->bus->ctx, a, 0xffff);
	}
	return (uint16_t)(nec_bus_rd8(cpu, a) | (nec_bus_rd8(cpu, a + 1) << 8));
}
static inline void nec_bus_wr8(NecCpu *cpu, uint32_t a, uint8_t v)
{
	a &= 0xffffff;
	uint8_t *p = cpu->bus->wpage[a >> 12];
	if (p) { p[a & 0xfff] = v; return; }
	uint16_t sh = (a & 1) * 8;
	cpu->bus->write16(cpu->bus->ctx, a & ~1u, (uint16_t)(v << sh), (uint16_t)(0xffu << sh));
}
static inline void nec_bus_wr16(NecCpu *cpu, uint32_t a, uint16_t v)
{
	a &= 0xffffff;
	if (!(a & 1)) {
		uint8_t *p = cpu->bus->wpage[a >> 12];
		if (p) { p[a & 0xfff] = (uint8_t)v; p[(a & 0xfff) + 1] = (uint8_t)(v >> 8); return; }
		cpu->bus->write16(cpu->bus->ctx, a, v, 0xffff);
		return;
	}
	nec_bus_wr8(cpu, a, (uint8_t)v);
	nec_bus_wr8(cpu, a + 1, (uint8_t)(v >> 8));
}
static inline uint8_t nec_io_rd8(NecCpu *cpu, uint32_t p)
{
	p &= 0xffff;
	uint16_t sh = (p & 1) * 8;
	return (uint8_t)(cpu->bus->in16(cpu->bus->ctx, p & ~1u, (uint16_t)(0xffu << sh)) >> sh);
}
static inline uint16_t nec_io_rd16(NecCpu *cpu, uint32_t p)
{
	p &= 0xffff;
	if (!(p & 1)) return cpu->bus->in16(cpu->bus->ctx, p, 0xffff);
	return (uint16_t)(nec_io_rd8(cpu, p) | (nec_io_rd8(cpu, (p + 1) & 0xffff) << 8));
}
static inline void nec_io_wr8(NecCpu *cpu, uint32_t p, uint8_t v)
{
	p &= 0xffff;
	uint16_t sh = (p & 1) * 8;
	cpu->bus->out16(cpu->bus->ctx, p & ~1u, (uint16_t)(v << sh), (uint16_t)(0xffu << sh));
}
static inline void nec_io_wr16(NecCpu *cpu, uint32_t p, uint16_t v)
{
	p &= 0xffff;
	if (!(p & 1)) { cpu->bus->out16(cpu->bus->ctx, p, v, 0xffff); return; }
	nec_io_wr8(cpu, p, (uint8_t)v);
	nec_io_wr8(cpu, (p + 1) & 0xffff, (uint8_t)(v >> 8));
}
#define RD8(a) nec_bus_rd8(cpu, (a))
#define RD16(a) nec_bus_rd16(cpu, (a))
#define WR8(a, v) nec_bus_wr8(cpu, (a), (uint8_t)(v))
#define WR16(a, v) nec_bus_wr16(cpu, (a), (uint16_t)(v))
#define IN8(p) nec_io_rd8(cpu, (p))
#define IN16(p) nec_io_rd16(cpu, (p))
#define OUT8(p, v) nec_io_wr8(cpu, (p), (uint8_t)(v))
#define OUT16(p, v) nec_io_wr16(cpu, (p), (uint16_t)(v))
#endif

/* segment bases: DefaultBase() honours a segment prefix for DS0/SS */
#define SEGBASE(s) ((uint32_t)S(s) << 4)
#define DEFBASE(s) ((cpu->seg_prefix && ((s) == DS0 || (s) == SS)) ? cpu->prefix_base : SEGBASE(s))
#define GETMEMB(s, o) RD8(DEFBASE(s) + (uint32_t)(o))
#define GETMEMW(s, o) RD16(DEFBASE(s) + (uint32_t)(o))
#define PUTMEMB(s, o, v) WR8(DEFBASE(s) + (uint32_t)(o), (v))
#define PUTMEMW(s, o, v) WR16(DEFBASE(s) + (uint32_t)(o), (v))

static inline void nec_push(NecCpu *cpu, uint16_t v)
{
	W(SP) -= 2;
	WR16(SEGBASE(SS) + W(SP), v);
}
static inline uint16_t nec_pop(NecCpu *cpu)
{
	W(SP) += 2;
	return RD16(SEGBASE(SS) + ((W(SP) - 2) & 0xffff));
}

/* ---- PSW ------------------------------------------------------------------ */
#if NEC_V25
void v35_set_rb(NecCpu *cpu, unsigned bank);
static inline uint16_t nec_compress_flags(NecCpu *cpu)
{
	return (uint16_t)(CF | (cpu->IBRK << 1) | (PF << 2) | (cpu->F0 << 3) | (AF << 4) | (cpu->F1 << 5) |
		(ZF << 6) | (SF << 7) | (cpu->TF << 8) | (cpu->IF << 9) | (cpu->DF << 10) | (OF << 11) |
		(cpu->RB << 12) | (cpu->MF << 15));
}
static inline void nec_expand_flags(NecCpu *cpu, uint32_t f)
{
	cpu->CarryVal = f & 0x0001;
	cpu->IBRK = (f & 0x0002) == 0x0002;
	cpu->ParityVal = !(f & 0x0004);
	cpu->F0 = (f & 0x0008) == 0x0008;
	cpu->AuxVal = f & 0x0010;
	cpu->F1 = (f & 0x0020) == 0x0020;
	cpu->ZeroVal = !(f & 0x0040);
	cpu->SignVal = (f & 0x0080) ? -1 : 0;
	cpu->TF = (f & 0x0100) == 0x0100;
	cpu->IF = (f & 0x0200) == 0x0200;
	cpu->DF = (f & 0x0400) == 0x0400;
	cpu->OverVal = f & 0x0800;
	cpu->MF = (f & 0x8000) == 0x8000;
}
#else
static inline uint16_t nec_compress_flags(NecCpu *cpu)
{
	return (uint16_t)(CF | 0x02 | (PF << 2) | (AF << 4) | (ZF << 6) | (SF << 7) | (cpu->TF << 8) |
		(cpu->IF << 9) | (cpu->DF << 10) | (OF << 11) | 0x7000 | (cpu->MF << 15));
}
static inline void nec_expand_flags(NecCpu *cpu, uint32_t f)
{
	cpu->CarryVal = f & 0x0001;
	cpu->ParityVal = !(f & 0x0004);
	cpu->AuxVal = f & 0x0010;
	cpu->ZeroVal = !(f & 0x0040);
	cpu->SignVal = (f & 0x0080) ? -1 : 0;
	cpu->TF = (f & 0x0100) == 0x0100;
	cpu->IF = (f & 0x0200) == 0x0200;
	cpu->DF = (f & 0x0400) == 0x0400;
	cpu->OverVal = f & 0x0800;
	cpu->MF = 1;   /* ((f & 0x8000) || m_em) with m_em always 1 on the V33 */
}
#endif

void nec_fatal(NecCpu *cpu, const char *what);
/* the trap flag (single step) was set: not emulated, reported once */
void nec_trap_flag(NecCpu *cpu);

/* ---- interrupts (nec.cpp / v25.cpp nec_interrupt) -------------------------- */
#define NEC_SRC_BRK 0
#define NEC_SRC_IRQ 1
#define NEC_SRC_NMI 2
#define NEC_SRC_BRKN (1u << 17)
#define NEC_SRC_BRKS (1u << 18)

static inline void nec_pushf(NecCpu *cpu)
{
	nec_push(cpu, nec_compress_flags(cpu));
	CLKS(12, 8, 3, 10);
}

static inline void nec_interrupt(NecCpu *cpu, unsigned int_num, uint32_t source)
{
	cpu->rep_params = 0;
	nec_pushf(cpu);
	cpu->TF = cpu->IF = 0;
#if NEC_V25
	cpu->MF = cpu->mode_state;
	if (source == NEC_SRC_BRKN) cpu->MF = 1;
	else if (source == NEC_SRC_BRKS) { if (cpu->decrypt) cpu->MF = 0; }
#else
	cpu->MF = 1;
#endif
	if (source == NEC_SRC_IRQ)
		int_num = (unsigned)cpu->bus->irq_ack(cpu->bus->ctx);
	uint16_t dest_off = RD16(int_num * 4);
	uint16_t dest_seg = RD16(int_num * 4 + 2);
	nec_push(cpu, S(PS));
	nec_push(cpu, cpu->ip);
	cpu->prev_ip = cpu->ip = dest_off;
	S(PS) = dest_seg;
	CHANGE_PC;
}

/* ---- ALU ------------------------------------------------------------------- */
#define NEC_SETAF(x, y, z) (cpu->AuxVal = ((x) ^ ((y) ^ (z))) & 0x10)

static inline uint32_t nec_addb(NecCpu *cpu, uint32_t dst, uint32_t src)
{
	uint32_t res = dst + src;
	cpu->CarryVal = res & 0x100; cpu->OverVal = (res ^ src) & (res ^ dst) & 0x80;
	NEC_SETAF(res, src, dst); NEC_SZPF_B(res); return (uint8_t)res;
}
static inline uint32_t nec_addw(NecCpu *cpu, uint32_t dst, uint32_t src)
{
	uint32_t res = dst + src;
	cpu->CarryVal = res & 0x10000; cpu->OverVal = (res ^ src) & (res ^ dst) & 0x8000;
	NEC_SETAF(res, src, dst); NEC_SZPF_W(res); return (uint16_t)res;
}
static inline uint32_t nec_adcb(NecCpu *cpu, uint32_t dst, uint32_t src)
{
	uint32_t res = dst + src + CF;
	cpu->CarryVal = res & 0x100; cpu->OverVal = (res ^ src) & (res ^ dst) & 0x80;
	NEC_SETAF(res, src, dst); NEC_SZPF_B(res); return (uint8_t)res;
}
static inline uint32_t nec_adcw(NecCpu *cpu, uint32_t dst, uint32_t src)
{
	uint32_t res = dst + src + CF;
	cpu->CarryVal = res & 0x10000; cpu->OverVal = (res ^ src) & (res ^ dst) & 0x8000;
	NEC_SETAF(res, src, dst); NEC_SZPF_W(res); return (uint16_t)res;
}
static inline uint32_t nec_subb(NecCpu *cpu, uint32_t dst, uint32_t src)
{
	uint32_t res = dst - src;
	cpu->CarryVal = res & 0x100; cpu->OverVal = (dst ^ src) & (dst ^ res) & 0x80;
	NEC_SETAF(res, src, dst); NEC_SZPF_B(res); return (uint8_t)res;
}
static inline uint32_t nec_subw(NecCpu *cpu, uint32_t dst, uint32_t src)
{
	uint32_t res = dst - src;
	cpu->CarryVal = res & 0x10000; cpu->OverVal = (dst ^ src) & (dst ^ res) & 0x8000;
	NEC_SETAF(res, src, dst); NEC_SZPF_W(res); return (uint16_t)res;
}
static inline uint32_t nec_sbbb(NecCpu *cpu, uint32_t dst, uint32_t src)
{
	uint32_t res = dst - src - CF;
	cpu->CarryVal = res & 0x100; cpu->OverVal = (dst ^ src) & (dst ^ res) & 0x80;
	NEC_SETAF(res, src, dst); NEC_SZPF_B(res); return (uint8_t)res;
}
static inline uint32_t nec_sbbw(NecCpu *cpu, uint32_t dst, uint32_t src)
{
	uint32_t res = dst - src - CF;
	cpu->CarryVal = res & 0x10000; cpu->OverVal = (dst ^ src) & (dst ^ res) & 0x8000;
	NEC_SETAF(res, src, dst); NEC_SZPF_W(res); return (uint16_t)res;
}
static inline uint32_t nec_orb(NecCpu *cpu, uint32_t dst, uint32_t src)
{ dst |= src; cpu->CarryVal = cpu->OverVal = cpu->AuxVal = 0; NEC_SZPF_B(dst); return dst & 0xff; }
static inline uint32_t nec_orw(NecCpu *cpu, uint32_t dst, uint32_t src)
{ dst |= src; cpu->CarryVal = cpu->OverVal = cpu->AuxVal = 0; NEC_SZPF_W(dst); return dst & 0xffff; }
static inline uint32_t nec_andb(NecCpu *cpu, uint32_t dst, uint32_t src)
{ dst &= src; cpu->CarryVal = cpu->OverVal = cpu->AuxVal = 0; NEC_SZPF_B(dst); return dst & 0xff; }
static inline uint32_t nec_andw(NecCpu *cpu, uint32_t dst, uint32_t src)
{ dst &= src; cpu->CarryVal = cpu->OverVal = cpu->AuxVal = 0; NEC_SZPF_W(dst); return dst & 0xffff; }
static inline uint32_t nec_xorb(NecCpu *cpu, uint32_t dst, uint32_t src)
{ dst ^= src; cpu->CarryVal = cpu->OverVal = cpu->AuxVal = 0; NEC_SZPF_B(dst); return dst & 0xff; }
static inline uint32_t nec_xorw(NecCpu *cpu, uint32_t dst, uint32_t src)
{ dst ^= src; cpu->CarryVal = cpu->OverVal = cpu->AuxVal = 0; NEC_SZPF_W(dst); return dst & 0xffff; }

/* ALU group selector (0 add,1 or,2 adc,3 sbb,4 and,5 sub,6 xor,7 cmp) */
static inline uint32_t nec_alub(NecCpu *cpu, int op, uint32_t dst, uint32_t src)
{
	switch (op) {
	case 0: return nec_addb(cpu, dst, src);
	case 1: return nec_orb(cpu, dst, src);
	case 2: return nec_adcb(cpu, dst, src);
	case 3: return nec_sbbb(cpu, dst, src);
	case 4: return nec_andb(cpu, dst, src);
	case 5: return nec_subb(cpu, dst, src);
	case 6: return nec_xorb(cpu, dst, src);
	default: nec_subb(cpu, dst, src); return dst;
	}
}
static inline uint32_t nec_aluw(NecCpu *cpu, int op, uint32_t dst, uint32_t src)
{
	switch (op) {
	case 0: return nec_addw(cpu, dst, src);
	case 1: return nec_orw(cpu, dst, src);
	case 2: return nec_adcw(cpu, dst, src);
	case 3: return nec_sbbw(cpu, dst, src);
	case 4: return nec_andw(cpu, dst, src);
	case 5: return nec_subw(cpu, dst, src);
	case 6: return nec_xorw(cpu, dst, src);
	default: nec_subw(cpu, dst, src); return dst;
	}
}

static inline uint32_t nec_incb(NecCpu *cpu, uint32_t tmp)
{ uint32_t t1 = tmp + 1; cpu->OverVal = (tmp == 0x7f); NEC_SETAF(t1, tmp, 1); NEC_SZPF_B(t1); return t1 & 0xff; }
static inline uint32_t nec_decb(NecCpu *cpu, uint32_t tmp)
{ uint32_t t1 = tmp - 1; cpu->OverVal = (tmp == 0x80); NEC_SETAF(t1, tmp, 1); NEC_SZPF_B(t1); return t1 & 0xff; }
static inline uint32_t nec_incw(NecCpu *cpu, uint32_t tmp)
{ uint32_t t1 = tmp + 1; cpu->OverVal = (tmp == 0x7fff); NEC_SETAF(t1, tmp, 1); NEC_SZPF_W(t1); return t1 & 0xffff; }
static inline uint32_t nec_decw(NecCpu *cpu, uint32_t tmp)
{ uint32_t t1 = tmp - 1; cpu->OverVal = (tmp == 0x8000); NEC_SETAF(t1, tmp, 1); NEC_SZPF_W(t1); return t1 & 0xffff; }

/* shift_rotate (no V30 quirks on V33/V35). Returns 0 if the operation is
 * the undefined /6 encoding (nothing written back), else 1 with *out set. */
static inline int nec_shift(NecCpu *cpu, uint32_t value, unsigned operation, unsigned count, int word, int count_one, uint32_t *out)
{
	if (operation == 6)
		return 0;
	const uint32_t sign = word ? 0x8000 : 0x80;
	const uint32_t mask = word ? 0xffff : 0xff;
	if (operation >= 4)
		CLK((int)count);
	for (unsigned i = 0; i < count; ++i) {
		const uint32_t before = value;
		const uint32_t carry = CF ? 1 : 0;
		switch (operation) {
		case 0: cpu->CarryVal = value & sign; value = (value << 1) | (CF ? 1 : 0); break;
		case 1: cpu->CarryVal = value & 1; value = (value >> 1) | (CF ? sign : 0); break;
		case 2: cpu->CarryVal = value & sign; value = (value << 1) | carry; break;
		case 3: cpu->CarryVal = value & 1; value = (value >> 1) | (carry ? sign : 0); break;
		case 4: cpu->CarryVal = value & sign; value <<= 1; break;
		case 5: cpu->CarryVal = value & 1; value >>= 1; break;
		case 7: cpu->CarryVal = value & 1; value = (value >> 1) | (value & sign); break;
		}
		value &= mask;
		if (count_one)
			cpu->OverVal = (operation == 7) ? 0 : ((before ^ value) & sign);
		if (operation < 4 && !count_one)
			CLKS(1, 1, 1, 2);
	}
	if (count && operation >= 4) {
		if (word) NEC_SZPF_W(value); else NEC_SZPF_B(value);
	}
	*out = value;
	return 1;
}

/* ---- multiply / divide (F6/F7, 69/6B) --------------------------------------- */
static inline void nec_mulu8(NecCpu *cpu, uint32_t tmp)
{ uint32_t r = B(AL) * tmp; W(AW) = (uint16_t)r; cpu->CarryVal = cpu->OverVal = (B(AH) != 0); }
static inline void nec_mul8(NecCpu *cpu, uint32_t tmp)
{
	int32_t r = (int16_t)(int8_t)B(AL) * (int8_t)tmp;
	W(AW) = (uint16_t)r;
	cpu->CarryVal = cpu->OverVal = (r != (int8_t)B(AL));
}
static inline void nec_mulu16(NecCpu *cpu, uint32_t tmp)
{
	uint32_t r = (uint32_t)W(AW) * tmp;
	W(AW) = (uint16_t)r; W(DW) = (uint16_t)(r >> 16);
	cpu->CarryVal = cpu->OverVal = (W(DW) != 0);
}
static inline void nec_mul16(NecCpu *cpu, uint32_t tmp)
{
	int32_t r = (int32_t)(int16_t)W(AW) * (int16_t)tmp;
	W(AW) = (uint16_t)r; W(DW) = (uint16_t)((uint32_t)r >> 16);
	cpu->CarryVal = cpu->OverVal = (r != (int16_t)W(AW));
}
static inline uint16_t nec_imul16(NecCpu *cpu, uint32_t src, uint32_t imm)
{
	int32_t d = (int32_t)(int16_t)src * (int32_t)(int16_t)imm;
	cpu->CarryVal = cpu->OverVal = ((d >> 15) != 0) && ((d >> 15) != -1);
	return (uint16_t)d;
}

/* The divides may raise the divide-error interrupt; ip must already hold
 * the address of the next instruction. Return 1 when they did. */
static inline void nec_div_flags(NecCpu *cpu, int overflow)
{
	if (NEC_HAS_DIV_QUIRK) cpu->CarryVal = cpu->OverVal = !overflow;
}
static inline int nec_divu8(NecCpu *cpu, uint32_t tmp)
{
	if (!tmp) { cpu->CarryVal = cpu->OverVal = 0; nec_interrupt(cpu, 0, NEC_SRC_BRK); return 1; }
	uint32_t q = W(AW), r = q % tmp; q /= tmp;
	int overflow = q > 0xff;
	nec_div_flags(cpu, overflow);
	if (overflow) nec_interrupt(cpu, 0, NEC_SRC_BRK);
	if (!overflow || NEC_CHIP == NEC_TYPE_V33) { B(AL) = (uint8_t)q; B(AH) = (uint8_t)r; }
	return overflow;
}
static inline int nec_div8(NecCpu *cpu, uint32_t tmp)
{
	if (!tmp) { cpu->CarryVal = cpu->OverVal = 0; nec_interrupt(cpu, 0, NEC_SRC_BRK); return 1; }
	int32_t q = (int16_t)W(AW);
	int32_t r = q % (int16_t)(int8_t)tmp;
	q /= (int16_t)(int8_t)tmp;
	int overflow = q > 0x7f || q < -0x7f;
	nec_div_flags(cpu, overflow);
	if (overflow) nec_interrupt(cpu, 0, NEC_SRC_BRK);
	if (!overflow || NEC_CHIP == NEC_TYPE_V33) { B(AL) = (uint8_t)q; B(AH) = (uint8_t)r; }
	return overflow;
}
static inline int nec_divu16(NecCpu *cpu, uint32_t tmp)
{
	if (!tmp) { cpu->CarryVal = cpu->OverVal = 0; nec_interrupt(cpu, 0, NEC_SRC_BRK); return 1; }
	uint32_t q = ((uint32_t)W(DW) << 16) | W(AW), r = q % tmp; q /= tmp;
	int overflow = q > 0xffff;
	nec_div_flags(cpu, overflow);
	if (overflow) nec_interrupt(cpu, 0, NEC_SRC_BRK);
	if (!overflow || NEC_CHIP == NEC_TYPE_V33) { W(AW) = (uint16_t)q; W(DW) = (uint16_t)r; }
	return overflow;
}
static inline int nec_div16(NecCpu *cpu, uint32_t tmp)
{
	if (!tmp) { cpu->CarryVal = cpu->OverVal = 0; nec_interrupt(cpu, 0, NEC_SRC_BRK); return 1; }
	int32_t q = (int32_t)(((uint32_t)W(DW) << 16) + W(AW));
	int32_t r = (int32_t)((int64_t)q % (int16_t)tmp);
	q = (int32_t)((int64_t)q / (int16_t)tmp);
	int overflow = q > 0x7fff || q < -0x7fff;
	nec_div_flags(cpu, overflow);
	if (overflow) nec_interrupt(cpu, 0, NEC_SRC_BRK);
	if (!overflow || NEC_CHIP == NEC_TYPE_V33) { W(AW) = (uint16_t)q; W(DW) = (uint16_t)r; }
	return overflow;
}

/* ---- BCD / ASCII adjust (no V30 quirks) -------------------------------------- */
static inline void nec_adj4(NecCpu *cpu, int p1, int p2)
{
	if (AF || ((B(AL) & 0xf) > 9)) {
		uint16_t tmp = (uint16_t)(B(AL) + p1);
		B(AL) = (uint8_t)tmp;
		cpu->AuxVal = 1;
		cpu->CarryVal |= tmp & 0x100;
	}
	if (CF || (B(AL) > 0x9f)) {
		B(AL) = (uint8_t)(B(AL) + p2);
		cpu->CarryVal = 1;
	}
	NEC_SZPF_B(B(AL));
}
static inline void nec_adjb(NecCpu *cpu, int p1, int p2)
{
	if (AF || ((B(AL) & 0xf) > 9)) {
		B(AL) = (uint8_t)(B(AL) + p1);
		B(AH) = (uint8_t)(B(AH) + p2);
		cpu->AuxVal = 1; cpu->CarryVal = 1;
	} else {
		cpu->AuxVal = 0; cpu->CarryVal = 0;
	}
	B(AL) &= 0x0f;
}

/* ADD4S / SUB4S / CMP4S (necmacro.h, non-quirk path). Table: {18,19,19,27} by column */
static inline void nec_bcd4s(NecCpu *cpu, int kind /*0 add,1 sub,2 cmp*/)
{
	int count = (B(CL) + 1) / 2;
	unsigned di = W(IY), si = W(IX);
	const int clk = (kind == 2) ? NEC_COL(14, 19, 19, 23) : NEC_COL(18, 19, 19, 27);
	cpu->ZeroVal = cpu->CarryVal = 0;
	for (int i = 0; i < count; i++) {
		CLK(clk);
		uint32_t tmp, tmp2;
		int v1, v2, result;
		if (kind == 0) {
			tmp = GETMEMB(DS0, si); tmp2 = GETMEMB(DS1, di);
			v1 = (tmp >> 4) * 10 + (tmp & 0xf);
			v2 = (tmp2 >> 4) * 10 + (tmp2 & 0xf);
			result = v1 + v2 + (int)cpu->CarryVal;
			cpu->CarryVal = result > 99 ? 1 : 0;
			result = result % 100;
		} else {
			tmp = GETMEMB(DS1, di); tmp2 = GETMEMB(DS0, si);
			v1 = (tmp >> 4) * 10 + (tmp & 0xf);
			v2 = (tmp2 >> 4) * 10 + (tmp2 & 0xf);
			if (v1 < (v2 + (int)cpu->CarryVal)) { v1 += 100; result = v1 - (v2 + (int)cpu->CarryVal); cpu->CarryVal = 1; }
			else { result = v1 - (v2 + (int)cpu->CarryVal); cpu->CarryVal = 0; }
		}
		v1 = ((result / 10) << 4) | (result % 10);
		if (kind != 2) PUTMEMB(DS1, di, v1);
		if (v1) cpu->ZeroVal = 1;
		si++; di++;
	}
}

/* ---- string instructions (one iteration each) ---------------------------------- */
#define NEC_STEP1 (cpu->DF ? -1 : 1)
#define NEC_STEP2 (cpu->DF ? -2 : 2)

static inline void nec_movsb(NecCpu *cpu)
{ uint32_t t = GETMEMB(DS0, W(IX)); PUTMEMB(DS1, W(IY), t); W(IY) += NEC_STEP1; W(IX) += NEC_STEP1; CLKS(8, 8, 6, 20); }
static inline void nec_movsw(NecCpu *cpu)
{
	uint32_t t = GETMEMW(DS0, W(IX)); PUTMEMW(DS1, W(IY), t);
	const unsigned odd = (W(IX) & 1) + (W(IY) & 1);
	const unsigned v30 = 8 + 4 * odd, v33 = 6 + 2 * odd;
	W(IY) += NEC_STEP2; W(IX) += NEC_STEP2;
	CLKS(16, v30, v33, 24);
}
static inline void nec_cmpsb(NecCpu *cpu)
{ uint32_t s = GETMEMB(DS1, W(IY)); uint32_t d = GETMEMB(DS0, W(IX)); nec_subb(cpu, d, s); W(IY) += NEC_STEP1; W(IX) += NEC_STEP1; CLKS(14, 14, 14, 23); }
static inline void nec_cmpsw(NecCpu *cpu)
{
	uint32_t s = GETMEMW(DS1, W(IY)); uint32_t d = GETMEMW(DS0, W(IX)); nec_subw(cpu, d, s);
	const unsigned odd = (W(IX) & 1) + (W(IY) & 1);
	const unsigned v30 = 14 + 4 * odd, v33 = 12 + 2 * odd;
	W(IY) += NEC_STEP2; W(IX) += NEC_STEP2;
	CLKS(14, v30, v33, 27);
}
static inline void nec_stosb(NecCpu *cpu) { PUTMEMB(DS1, W(IY), B(AL)); W(IY) += NEC_STEP1; CLKS(4, 4, 3, 12); }
static inline void nec_stosw(NecCpu *cpu) { PUTMEMW(DS1, W(IY), W(AW)); W(IY) += NEC_STEP2; CLKW(8, 8, 5, 14, 8, 4, 3, 14, W(IY)); }
static inline void nec_lodsb(NecCpu *cpu) { B(AL) = GETMEMB(DS0, W(IX)); W(IX) += NEC_STEP1; CLKS(4, 4, 3, 12); }
static inline void nec_lodsw(NecCpu *cpu) { W(AW) = GETMEMW(DS0, W(IX)); W(IX) += NEC_STEP2; CLKW(8, 8, 5, 14, 8, 4, 3, 14, W(IX)); }
static inline void nec_scasb(NecCpu *cpu) { uint32_t s = GETMEMB(DS1, W(IY)); nec_subb(cpu, B(AL), s); W(IY) += NEC_STEP1; CLKS(4, 4, 3, 17); }
static inline void nec_scasw(NecCpu *cpu) { uint32_t s = GETMEMW(DS1, W(IY)); nec_subw(cpu, W(AW), s); W(IY) += NEC_STEP2; CLKW(8, 8, 5, 19, 8, 4, 3, 19, W(IY)); }
static inline void nec_insb(NecCpu *cpu) { uint8_t v = IN8(W(DW)); PUTMEMB(DS1, W(IY), v); W(IY) += NEC_STEP1; CLKS(8, 8, 8, 19); }
static inline void nec_insw(NecCpu *cpu) { uint16_t v = IN16(W(DW)); PUTMEMW(DS1, W(IY), v); W(IY) += NEC_STEP2; CLKS(18, 10, 8, 21); }
static inline void nec_outsb(NecCpu *cpu) { OUT8(W(DW), GETMEMB(DS0, W(IX))); W(IX) += NEC_STEP1; CLKS(8, 8, 8, 19); }
static inline void nec_outsw(NecCpu *cpu) { OUT16(W(DW), GETMEMW(DS0, W(IX))); W(IX) += NEC_STEP2; CLKS(18, 10, 8, 21); }

static inline int nec_is_string_op(unsigned op)
{
	return (op >= 0x6c && op <= 0x6f) || (op >= 0xa4 && op <= 0xa7) || (op >= 0xaa && op <= 0xaf);
}

static inline void nec_string_once(NecCpu *cpu, unsigned op)
{
	switch (op) {
	case 0x6c: nec_insb(cpu); break;   case 0x6d: nec_insw(cpu); break;
	case 0x6e: nec_outsb(cpu); break;  case 0x6f: nec_outsw(cpu); break;
	case 0xa4: nec_movsb(cpu); break;  case 0xa5: nec_movsw(cpu); break;
	case 0xa6: nec_cmpsb(cpu); break;  case 0xa7: nec_cmpsw(cpu); break;
	case 0xaa: nec_stosb(cpu); break;  case 0xab: nec_stosw(cpu); break;
	case 0xac: nec_lodsb(cpu); break;  case 0xad: nec_lodsw(cpu); break;
	case 0xae: nec_scasb(cpu); break;  case 0xaf: nec_scasw(cpu); break;
	}
}

/* REP loops: kind 0 REPNC, 1 REPC, 2 REPNE, 3 REPE (do_repnc/repc/repne/repe).
 * cpu->ip must be the address after the string opcode and cpu->prev_ip the
 * start of the whole instruction; cpu->seg_prefix/prefix_base as executed.
 * Returns 1 when the loop yielded with work left (cpu->rep_params set and
 * ip rewound to prev_ip), 0 when the instruction is complete. */
static inline int nec_rep(NecCpu *cpu, unsigned kind, unsigned next)
{
	uint16_t c = W(CW);
	CLK(2);
	if (c) {
		do {
			nec_string_once(cpu, next);
			c--;
			if (!(c > 0)) break;
			if (kind == 0 && CF) break;
			if (kind == 1 && !CF) break;
			if ((next == 0xa6 || next == 0xa7 || next == 0xae || next == 0xaf)) {
				if (kind == 2 && ZF) break;
				if (kind == 3 && !ZF) break;
			}
		} while (cpu->icount > 0);
	}
	W(CW) = c;
	int more;
	switch (kind) {
	case 0: more = c && !CF; break;
	case 1: more = c && CF; break;
	case 2: more = c && !(ZF && ((next & 0x86) == 0x86)); break;
	default: more = c && !(!ZF && ((next & 0x86) == 0x86)); break;
	}
	if (more) {
		cpu->rep_ip = cpu->ip;
		cpu->ip = cpu->prev_ip;
		cpu->rep_params = (next << 8) | kind | (cpu->seg_prefix ? 4 : 0);
	}
	cpu->seg_prefix = 0;
	return more;
}

/* cont_rep: resume a yielded REP (called from the dispatcher) */
static inline void nec_cont_rep(NecCpu *cpu)
{
	cpu->ip = cpu->rep_ip;
	cpu->seg_prefix = (cpu->rep_params >> 2) & 1;
	unsigned kind = cpu->rep_params & 3, next = (cpu->rep_params >> 8) & 0xff;
	cpu->rep_params = 0;
	nec_rep(cpu, kind, next);
}

/* ---- misc --------------------------------------------------------------------- */
/* linear address of the current instruction pointer */
#define NEC_PC(cpu) ((((uint32_t)(cpu)->sr[PS] << 4) + (cpu)->ip))
/* the IP that addresses linear address `lin` in the current code segment */
#define IPOF(lin) ((uint16_t)((lin) - SEGBASE(PS)))
/* ... relative to an explicit code segment value */
#define IPOF2(lin, cs) ((uint16_t)((lin) - ((uint32_t)(cs) << 4)))

/* recompiled-code control helpers */
#define NEC_EXIT(lin) do { cpu->ip = IPOF(lin); return; } while (0)
#define NEC_BUDGET_EXIT(lin) do { if (cpu->icount <= 0) { cpu->ip = IPOF(lin); return; } } while (0)
#define NEC_IRQ_WINDOW(lin) do { if (cpu->icount <= 0 || cpu->pending_irq) { cpu->ip = IPOF(lin); return; } } while (0)
void nec_bad_entry(NecCpu *cpu, const char *unit);

#endif
