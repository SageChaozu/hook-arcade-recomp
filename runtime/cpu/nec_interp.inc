/*
 * nec_interp.inc - the fallback interpreter and the dispatcher for one NEC
 * variant. Included by v33.c (NEC_V25 0) and v35.c (NEC_V25 1) after
 * nec_ops.h, with NEC_PREFIX naming the public functions.
 *
 * The interpreter executes exactly one instruction the way one iteration of
 * MAME's execute_run does (without the interrupt dispatch, done by
 * nec_run). It runs code the recompiler did not translate and serves as the
 * reference in the recompiler's differential tests.
 */

#define NEC_CAT2(a, b) a##b
#define NEC_CAT(a, b) NEC_CAT2(a, b)
#define NEC_FN(name) NEC_CAT(NEC_PREFIX, name)

static int ilen;   /* bytes fetched by the current instruction */

static inline uint8_t i_fetch(NecCpu *cpu)
{
	ilen++;
	return RD8(SEGBASE(PS) + cpu->ip++);
}
static inline uint16_t i_fetchw(NecCpu *cpu)
{
	uint16_t r = i_fetch(cpu);
	r |= (uint16_t)(i_fetch(cpu) << 8);
	return r;
}
static inline uint8_t i_fetchop(NecCpu *cpu)
{
	uint8_t r = i_fetch(cpu);
#if NEC_V25
	if (cpu->MF == 0 && cpu->decrypt)
		r = cpu->decrypt[r];
#endif
	return r;
}

/* effective address (necea.h); sets cpu->EA / cpu->EO */
static uint32_t i_ea(NecCpu *cpu, unsigned modrm)
{
	unsigned mod = modrm >> 6, rm = modrm & 7;
	uint16_t eo = 0;
	int seg = DS0;
	if (mod == 0 && rm == 6) {
		eo = i_fetchw(cpu);
	} else {
		switch (rm) {
		case 0: eo = (uint16_t)(W(BW) + W(IX)); break;
		case 1: eo = (uint16_t)(W(BW) + W(IY)); break;
		case 2: eo = (uint16_t)(W(BP) + W(IX)); seg = SS; break;
		case 3: eo = (uint16_t)(W(BP) + W(IY)); seg = SS; break;
		case 4: eo = W(IX); break;
		case 5: eo = W(IY); break;
		case 6: eo = W(BP); seg = SS; break;
		case 7: eo = W(BW); break;
		}
		if (mod == 1) eo = (uint16_t)(eo + (int8_t)i_fetch(cpu));
		else if (mod == 2) eo = (uint16_t)(eo + (int16_t)i_fetchw(cpu));
	}
	cpu->EO = eo;
	cpu->EA = DEFBASE(seg) + eo;
	return cpu->EA;
}

#define RM_W(m) W(nec_wreg_of[(m) & 7])
#define RM_B(m) B(nec_breg_of[(m) & 7])
#define REG_W(m) W(nec_wreg_of[((m) >> 3) & 7])
#define REG_B(m) B(nec_breg_of[((m) >> 3) & 7])

static inline uint32_t i_get_rm_b(NecCpu *cpu, unsigned m) { return m >= 0xc0 ? RM_B(m) : RD8(i_ea(cpu, m)); }
static inline uint32_t i_get_rm_w(NecCpu *cpu, unsigned m) { return m >= 0xc0 ? RM_W(m) : RD16(i_ea(cpu, m)); }
static inline void i_putback_b(NecCpu *cpu, unsigned m, uint32_t v) { if (m >= 0xc0) RM_B(m) = (uint8_t)v; else WR8(cpu->EA, v); }
static inline void i_putback_w(NecCpu *cpu, unsigned m, uint32_t v) { if (m >= 0xc0) RM_W(m) = (uint16_t)v; else WR16(cpu->EA, v); }
static inline void i_put_rm_b(NecCpu *cpu, unsigned m, uint32_t v) { if (m >= 0xc0) RM_B(m) = (uint8_t)v; else WR8(i_ea(cpu, m), v); }
static inline void i_put_rm_w(NecCpu *cpu, unsigned m, uint32_t v) { if (m >= 0xc0) RM_W(m) = (uint16_t)v; else WR16(i_ea(cpu, m), v); }
/* GetnextRMWord: offset + 2 wrapping within the segment */
#define NEXT_RM_W() RD16((cpu->EA - cpu->EO) + (uint16_t)(cpu->EO + 2))

static void i_execute(NecCpu *cpu, unsigned op);

static void i_cond_jump(NecCpu *cpu, int flag)
{
	CHANGE_PC;   /* EMPTY_PREfetch() before the displacement */
	int tmp = (int8_t)i_fetch(cpu);
	if (flag) {
		/* MAME's JMP() macro returns here: a taken branch costs only the table value */
		cpu->ip = (uint16_t)(cpu->ip + tmp);
		CLK(NEC_JMP_TAKEN);
		CHANGE_PC;
		return;
	}
	CLKS(4, 4, 3, 8);
}

static void i_rep(NecCpu *cpu, unsigned kind)
{
	unsigned next = i_fetchop(cpu);
	switch (next) {
	case 0x26: cpu->seg_prefix = 1; cpu->prefix_base = SEGBASE(DS1); next = i_fetchop(cpu); CLK(2); break;
	case 0x2e: cpu->seg_prefix = 1; cpu->prefix_base = SEGBASE(PS); next = i_fetchop(cpu); CLK(2); break;
	case 0x36: cpu->seg_prefix = 1; cpu->prefix_base = SEGBASE(SS); next = i_fetchop(cpu); CLK(2); break;
	case 0x3e: cpu->seg_prefix = 1; cpu->prefix_base = SEGBASE(DS0); next = i_fetchop(cpu); CLK(2); break;
	}
	if (nec_is_string_op(next)) {
		nec_rep(cpu, kind, next);
	} else {
		/* REP on anything else: the instruction runs once */
		i_execute(cpu, next);
		cpu->seg_prefix = 0;
	}
}

static void i_shift_group(NecCpu *cpu, unsigned op)
{
	unsigned m = i_fetch(cpu);
	int word = op & 1;
	uint32_t value = word ? i_get_rm_w(cpu, m) : i_get_rm_b(cpu, m);
	unsigned count = 1;
	int count_one = 0;
	switch (op) {
	case 0xc0: count = i_fetch(cpu); CLKM(m, 7, 7, 2, 9, 19, 19, 6, 16); break;
	case 0xc1: count = i_fetch(cpu); CLKM(m, 7, 7, 2, 9, 27, 19, 6, 20); break;
	case 0xd0: count_one = 1; CLKM(m, 6, 6, 2, 8, 16, 16, 7, 17); break;
	case 0xd1: count_one = 1; CLKM(m, 6, 6, 2, 8, 24, 16, 7, 21); break;
	case 0xd2: count = B(CL); CLKM(m, 7, 7, 2, 11, 19, 19, 6, 20); break;
	case 0xd3: count = B(CL); CLKM(m, 7, 7, 2, 11, 27, 19, 6, 24); break;
	}
	if (!count_one && !count) return;
	uint32_t out;
	if (nec_shift(cpu, value, (m >> 3) & 7, count, word, count_one, &out)) {
		if (word) i_putback_w(cpu, m, out); else i_putback_b(cpu, m, out);
	}
}

static void i_unknown(NecCpu *cpu, const char *what)
{
	(void)what;
	/* MAME logs and carries on; so do we */
}

#if !NEC_V25
/* V33 0F xx group (i_pre_nec, non-quirk paths) */
static void i_pre_0f(NecCpu *cpu)
{
	uint32_t m, tmp, tmp2;
	unsigned sub = i_fetch(cpu);
	int word = sub & 1;
	switch (sub) {
	case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: case 0x15: case 0x16: case 0x17:
	case 0x18: case 0x19: case 0x1a: case 0x1b: case 0x1c: case 0x1d: case 0x1e: case 0x1f: {
		m = i_fetch(cpu);
		tmp = word ? i_get_rm_w(cpu, m) : i_get_rm_b(cpu, m);
		int imm = sub >= 0x18;
		static const uint8_t clk33[16] = { 4,4,4,4,4,4,4,4, 4,4,4,4,4,4,4,4 };
		static const uint8_t clk30[16] = { 3,3,5,5,4,4,4,4, 4,4,6,6,5,5,5,5 };
		CLK(NEC_CHIP == NEC_TYPE_V33 ? clk33[sub & 15] : clk30[sub & 15]);
		tmp2 = imm ? i_fetch(cpu) : B(CL);
		tmp2 &= word ? 0xf : 0x7;
		switch ((sub >> 1) & 3) {
		case 0: cpu->ZeroVal = (tmp & (1u << tmp2)) ? 1 : 0; cpu->CarryVal = cpu->OverVal = 0; return;
		case 1: tmp &= ~(1u << tmp2); break;
		case 2: tmp |= (1u << tmp2); break;
		case 3: tmp ^= (1u << tmp2); break;
		}
		if (word) i_putback_w(cpu, m, tmp); else i_putback_b(cpu, m, tmp);
		return;
	}
	case 0x20: nec_bcd4s(cpu, 0); CLKS(7, 7, 2, 7); return;
	case 0x22: nec_bcd4s(cpu, 1); CLKS(7, 7, 2, 7); return;
	case 0x26: nec_bcd4s(cpu, 2); CLKS(7, 7, 2, 7); return;
	case 0x28:
		m = i_fetch(cpu);
		tmp = (i_get_rm_b(cpu, m) << 4) | (B(AL) & 0x0f);
		tmp2 = (B(AL) & 0xf0) | ((tmp >> 8) & 0x0f);
		B(AL) = (uint8_t)tmp2;
		i_putback_b(cpu, m, tmp);
		CLKM(m, 13, 13, 9, 17, 28, 28, 15, 21);
		return;
	case 0x2a:
		m = i_fetch(cpu);
		tmp = i_get_rm_b(cpu, m);
		tmp2 = ((B(AL) & 0x0f) << 4) | (tmp >> 4);
		tmp = (B(AL) & 0xf0) | (tmp & 0x0f);
		B(AL) = (uint8_t)tmp;
		i_putback_b(cpu, m, tmp2);
		CLKM(m, 17, 17, 13, 21, 32, 32, 19, 27);
		return;
	case 0x31: case 0x39: { /* INS */
		m = i_fetch(cpu);
		if (sub == 0x31) { tmp = i_get_rm_b(cpu, 0xc0 | (m & 7)) & 0x0f; tmp2 = (i_get_rm_b(cpu, 0xc0 | ((m >> 3) & 7)) & 0x0f) + 1; }
		else { tmp = i_get_rm_b(cpu, m) & 0x0f; tmp2 = (i_fetch(cpu) & 0x0f) + 1; }
		PUTMEMW(DS1, W(IY), (GETMEMW(DS1, W(IY)) & ~(((1u << tmp2) - 1) << tmp)) | ((W(AW) & ((1u << tmp2) - 1)) << tmp));
		if (tmp + tmp2 > 15) {
			W(IY) += 2;
			PUTMEMW(DS1, W(IY), (GETMEMW(DS1, W(IY)) & ~((1u << (tmp2 - (16 - tmp))) - 1)) | ((W(AW) >> (16 - tmp)) & ((1u << (tmp2 - (16 - tmp))) - 1)));
		}
		i_put_rm_b(cpu, m, (tmp + tmp2) & 0x0f);
		if (sub == 0x31) { if (W(IY) & 1) CLKS(113, 113, 77, 113); else CLKS(113, 117, 69, 113); }
		else { if (W(IY) & 1) CLKS(103, 103, 77, 103); else CLKS(103, 87, 69, 103); }
		return;
	}
	case 0x33: case 0x3b: { /* EXT */
		m = i_fetch(cpu);
		if (sub == 0x33) { tmp = i_get_rm_b(cpu, 0xc0 | (m & 7)) & 0x0f; tmp2 = (i_get_rm_b(cpu, 0xc0 | ((m >> 3) & 7)) & 0x0f) + 1; }
		else { tmp = i_get_rm_b(cpu, m) & 0x0f; tmp2 = (i_fetch(cpu) & 0x0f) + 1; }
		W(AW) = (uint16_t)(GETMEMW(DS0, W(IX)) >> tmp);
		if (tmp + tmp2 > 15) {
			W(IX) += 2;
			W(AW) |= (uint16_t)(GETMEMW(DS0, W(IX)) << (16 - tmp));
		}
		W(AW) &= (uint16_t)((1u << tmp2) - 1);
		i_put_rm_b(cpu, m, (tmp + tmp2) & 0x0f);
		if (sub == 0x33) { if (W(IX) & 1) CLKS(59, 59, 63, 59); else CLKS(59, 55, 62, 59); }
		else { if (W(IX) & 1) CLKS(52, 52, 63, 52); else CLKS(52, 44, 62, 52); }
		return;
	}
	case 0xe0: case 0xf0:
		nec_fatal(cpu, "BRKXA/RETXA (V33 extended addressing) is not supported");
		return;
	case 0xff: CLK(50); return;   /* BRKEM: unsupported on V33, MAME logs */
	default: i_unknown(cpu, "0F"); return;
	}
}
#else
void v35_bankswitch(NecCpu *cpu, unsigned bank);
uint8_t v35_sfr_rd8(NecCpu *cpu, unsigned sfr);
void v35_sfr_wr8(NecCpu *cpu, unsigned sfr, uint8_t v);
void v35_fint(NecCpu *cpu);
/* V25/V35 0F xx group (i_pre_v25) */
static void i_pre_0f(NecCpu *cpu)
{
	uint32_t m, tmp, tmp2;
	unsigned sub = i_fetch(cpu);
	int word = sub & 1;
	switch (sub) {
	case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: case 0x15: case 0x16: case 0x17:
	case 0x18: case 0x19: case 0x1a: case 0x1b: case 0x1c: case 0x1d: case 0x1e: case 0x1f: {
		m = i_fetch(cpu);
		tmp = word ? i_get_rm_w(cpu, m) : i_get_rm_b(cpu, m);
		int imm = sub >= 0x18;
		static const uint8_t clk30[16] = { 3,3,5,5,4,4,4,4, 4,4,6,6,5,5,5,5 };
		CLK(clk30[sub & 15]);
		tmp2 = imm ? i_fetch(cpu) : B(CL);
		tmp2 &= word ? 0xf : 0x7;
		switch ((sub >> 1) & 3) {
		case 0: cpu->ZeroVal = (tmp & (1u << tmp2)) ? 1 : 0; cpu->CarryVal = cpu->OverVal = 0; return;
		case 1: tmp &= ~(1u << tmp2); break;
		case 2: tmp |= (1u << tmp2); break;
		case 3: tmp ^= (1u << tmp2); break;
		}
		if (word) i_putback_w(cpu, m, tmp); else i_putback_b(cpu, m, tmp);
		return;
	}
	case 0x20: nec_bcd4s(cpu, 0); CLKS(7, 7, 2, 7); return;
	case 0x22: nec_bcd4s(cpu, 1); CLKS(7, 7, 2, 7); return;
	case 0x25: { /* MOVSPA */
		tmp = (W(V25_PSW_SAVE) & 0x7000) >> 8;
		uint16_t *bank = cpu->rw - (cpu->RB << 4);   /* internal RAM base (word) */
		S(SS) = bank[tmp + SS];
		W(SP) = bank[tmp + SP];
		CLK(16);
		return;
	}
	case 0x26: nec_bcd4s(cpu, 2); CLKS(7, 7, 2, 7); return;
	case 0x28:
		m = i_fetch(cpu); tmp = i_get_rm_b(cpu, m); tmp <<= 4; tmp |= B(AL) & 0xf;
		B(AL) = (uint8_t)((B(AL) & 0xf0) | ((tmp >> 8) & 0xf)); tmp &= 0xff; i_putback_b(cpu, m, tmp);
		CLKM(m, 13, 13, 9, 17, 28, 28, 15, 21);
		return;
	case 0x2a:
		m = i_fetch(cpu); tmp = i_get_rm_b(cpu, m); tmp2 = (B(AL) & 0xf) << 4;
		B(AL) = (uint8_t)((B(AL) & 0xf0) | (tmp & 0xf)); tmp = tmp2 | (tmp >> 4); i_putback_b(cpu, m, tmp);
		CLKM(m, 17, 17, 13, 21, 32, 32, 19, 27);
		return;
	case 0x2d: m = i_fetch(cpu); tmp = (m >= 0xc0) ? (RM_W(m) & 7) : 0; v35_bankswitch(cpu, tmp); CLK(15); return;
	case 0x31: case 0x33: i_fetch(cpu); return;   /* unimplemented in MAME */
	case 0x91: /* RETRBI */
		tmp = (W(V25_PSW_SAVE) & 0x7000) >> 12;
		cpu->ip = W(V25_PC_SAVE);
		nec_expand_flags(cpu, W(V25_PSW_SAVE));
		v35_set_rb(cpu, tmp);
		CHANGE_PC;
		CLK(12);
		return;
	case 0x92: v35_fint(cpu); CLK(2); cpu->no_interrupt = 1; return;
	case 0x94: /* TSKSW */
		m = i_fetch(cpu); tmp = (m >= 0xc0) ? (RM_W(m) & 7) : 0;
		W(V25_PSW_SAVE) = nec_compress_flags(cpu);
		W(V25_PC_SAVE) = cpu->ip;
		v35_set_rb(cpu, tmp);
		cpu->ip = W(V25_PC_SAVE);
		nec_expand_flags(cpu, W(V25_PSW_SAVE));
		CHANGE_PC;
		CLK(20);
		return;
	case 0x95: { /* MOVSPB */
		m = i_fetch(cpu); tmp = (m >= 0xc0) ? (RM_W(m) & 7) : 0;
		uint16_t *bank = cpu->rw - (cpu->RB << 4);
		tmp <<= 4;
		bank[tmp + SS] = S(SS);
		bank[tmp + SP] = W(SP);
		CLK(11);
		return;
	}
	case 0x9c: { /* BTCLR sfr, imm3, rel8 */
		unsigned sfr = i_fetch(cpu);
		uint8_t mask = (uint8_t)(1u << (i_fetch(cpu) & 7));
		int8_t disp = (int8_t)i_fetch(cpu);
		uint8_t value = v35_sfr_rd8(cpu, sfr);
		if (value & mask) {
			v35_sfr_wr8(cpu, sfr, value & ~mask);
			cpu->ip = (uint16_t)(cpu->ip + disp);
			CHANGE_PC;
			CLK(29);
		} else {
			CLK(21);
		}
		return;
	}
	case 0x9e: cpu->icount = 0; return;   /* STOP */
	default: i_unknown(cpu, "0F"); return;
	}
}
#endif

static void i_execute(NecCpu *cpu, unsigned op)
{
	uint32_t m, src, dst, tmp, tmp2;
	switch (op) {
	/* ALU r/m forms: 00-05 add, 08-0d or, 10-15 adc, 18-1d sbb, 20-25 and, 28-2d sub, 30-35 xor, 38-3d cmp */
	case 0x00: case 0x08: case 0x10: case 0x18: case 0x20: case 0x28: case 0x30: case 0x38: {
		int alu = op >> 3;
		m = i_fetch(cpu); src = REG_B(m); dst = i_get_rm_b(cpu, m);
		dst = nec_alub(cpu, alu, dst, src);
		if (alu != 7) { i_putback_b(cpu, m, dst); CLKM(m, 2, 2, 2, 2, 16, 16, 7, 11); }
		else CLKM(m, 2, 2, 2, 2, 11, 11, 6, 9);
		return;
	}
	case 0x01: case 0x09: case 0x11: case 0x19: case 0x21: case 0x29: case 0x31: case 0x39: {
		int alu = op >> 3;
		m = i_fetch(cpu); src = REG_W(m); dst = i_get_rm_w(cpu, m);
		dst = nec_aluw(cpu, alu, dst, src);
		if (alu != 7) { i_putback_w(cpu, m, dst); CLKR(m, 24, 24, 11, 15, 24, 16, 7, 15, 2, 2, cpu->EA); }
		else CLKR(m, 15, 15, 8, 11, 15, 11, 6, 11, 2, 2, cpu->EA);
		return;
	}
	case 0x02: case 0x0a: case 0x12: case 0x1a: case 0x22: case 0x2a: case 0x32: case 0x3a: {
		int alu = op >> 3;
		m = i_fetch(cpu); dst = REG_B(m); src = i_get_rm_b(cpu, m);
		dst = nec_alub(cpu, alu, dst, src);
		if (alu != 7) REG_B(m) = (uint8_t)dst;
		CLKM(m, 2, 2, 2, 2, 11, 11, 6, 9);
		return;
	}
	case 0x03: case 0x0b: case 0x13: case 0x1b: case 0x23: case 0x2b: case 0x33: case 0x3b: {
		int alu = op >> 3;
		m = i_fetch(cpu); dst = REG_W(m); src = i_get_rm_w(cpu, m);
		dst = nec_aluw(cpu, alu, dst, src);
		if (alu != 7) REG_W(m) = (uint16_t)dst;
		CLKR(m, 15, 15, 8, 11, 15, 11, 6, 11, 2, 2, cpu->EA);
		return;
	}
	case 0x04: case 0x0c: case 0x14: case 0x1c: case 0x24: case 0x2c: case 0x34: case 0x3c: {
		int alu = op >> 3;
		src = i_fetch(cpu);
		dst = nec_alub(cpu, alu, B(AL), src);
		if (alu != 7) B(AL) = (uint8_t)dst;
		CLKS(4, 4, 2, 5);
		return;
	}
	case 0x05: case 0x0d: case 0x15: case 0x1d: case 0x25: case 0x2d: case 0x35: case 0x3d: {
		int alu = op >> 3;
		src = i_fetchw(cpu);
		dst = nec_aluw(cpu, alu, W(AW), src);
		if (alu != 7) W(AW) = (uint16_t)dst;
		CLKS(4, 4, 2, 6);
		return;
	}
	case 0x06: nec_push(cpu, S(DS1)); CLKS(12, 8, 3, 11); return;
	case 0x07: S(DS1) = nec_pop(cpu); CLKS(12, 8, 5, 13); return;
	case 0x0e: nec_push(cpu, S(PS)); CLKS(12, 8, 3, 11); return;
	case 0x0f: i_pre_0f(cpu); return;
	case 0x16: nec_push(cpu, S(SS)); CLKS(12, 8, 3, 11); return;
	case 0x17: S(SS) = nec_pop(cpu); CLKS(12, 8, 5, 13); cpu->no_interrupt = 1; return;
	case 0x1e: nec_push(cpu, S(DS0)); CLKS(12, 8, 3, 11); return;
	case 0x1f: S(DS0) = nec_pop(cpu); CLKS(12, 8, 5, 13); return;
	case 0x26: case 0x2e: case 0x36: case 0x3e: {
		static const uint8_t seg_of[4] = { DS1, PS, SS, DS0 };
		cpu->seg_prefix = 1;
		cpu->prefix_base = SEGBASE(seg_of[(op >> 3) & 3]);
		CLK(2);
		i_execute(cpu, i_fetchop(cpu));
		cpu->seg_prefix = 0;
		return;
	}
	case 0x27: nec_adj4(cpu, 6, 0x60); CLKS(3, 3, 2, 9); return;
	case 0x2f: nec_adj4(cpu, -6, -0x60); CLKS(3, 3, 2, 9); return;
	case 0x37: nec_adjb(cpu, 6, 1); CLKS(7, 7, 4, 17); return;
	case 0x3f: nec_adjb(cpu, -6, -1); CLKS(7, 7, 4, 17); return;
	case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
		W(nec_wreg_of[op & 7]) = (uint16_t)nec_incw(cpu, W(nec_wreg_of[op & 7])); CLK(2); return;
	case 0x48: case 0x49: case 0x4a: case 0x4b: case 0x4c: case 0x4d: case 0x4e: case 0x4f:
		W(nec_wreg_of[op & 7]) = (uint16_t)nec_decw(cpu, W(nec_wreg_of[op & 7])); CLK(2); return;
	case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57:
		nec_push(cpu, W(nec_wreg_of[op & 7])); CLKS(12, 8, 3, 10); return;
	case 0x58: case 0x59: case 0x5a: case 0x5b: case 0x5c: case 0x5d: case 0x5e: case 0x5f: {
		uint16_t v = nec_pop(cpu); W(nec_wreg_of[op & 7]) = v; CLKS(12, 8, 5, 12); return;
	}
	case 0x60: {
		unsigned t = W(SP);
		nec_push(cpu, W(AW)); nec_push(cpu, W(CW)); nec_push(cpu, W(DW)); nec_push(cpu, W(BW));
		nec_push(cpu, (uint16_t)t); nec_push(cpu, W(BP)); nec_push(cpu, W(IX)); nec_push(cpu, W(IY));
		CLKS(67, 35, 20, 82);
		return;
	}
	case 0x61:
		W(IY) = nec_pop(cpu); W(IX) = nec_pop(cpu); W(BP) = nec_pop(cpu); (void)nec_pop(cpu);
		W(BW) = nec_pop(cpu); W(DW) = nec_pop(cpu); W(CW) = nec_pop(cpu); W(AW) = nec_pop(cpu);
		CLKS(75, 43, 22, 82);
		return;
	case 0x62: {
		m = i_fetch(cpu);
		int16_t low = (int16_t)i_get_rm_w(cpu, m);
		int16_t high = (int16_t)NEXT_RM_W();
		int16_t t = (int16_t)REG_W(m);
		if (t < low || t > high) nec_interrupt(cpu, 5, NEC_SRC_BRK);
		CLKS(20, 20, 20, 29);
		return;
	}
#if NEC_V25
	case 0x63: tmp = i_fetch(cpu); nec_interrupt(cpu, tmp, NEC_SRC_BRKN); CLKS(50, 50, 24, 56); return;
#endif
	case 0x64: i_rep(cpu, 0); return;
	case 0x65: i_rep(cpu, 1); return;
	case 0x68: tmp = i_fetchw(cpu); nec_push(cpu, (uint16_t)tmp); CLKW(12, 12, 5, 14, 12, 8, 5, 14, W(SP)); return;
	case 0x69: {
		m = i_fetch(cpu); src = i_get_rm_w(cpu, m); tmp = i_fetchw(cpu);
		REG_W(m) = nec_imul16(cpu, src, tmp);
		CLKM(m, 42, 42, 12, 40, 52, 48, 16, 47);
		return;
	}
	case 0x6a: tmp = (uint16_t)(int16_t)(int8_t)i_fetch(cpu); nec_push(cpu, (uint16_t)tmp); CLKW(11, 11, 5, 13, 11, 7, 3, 13, W(SP)); return;
	case 0x6b: {
		m = i_fetch(cpu); src = i_get_rm_w(cpu, m); tmp = (uint16_t)(int16_t)(int8_t)i_fetch(cpu);
		REG_W(m) = nec_imul16(cpu, src, tmp);
		CLKM(m, 34, 34, 12, 39, 44, 40, 16, 46);
		return;
	}
	case 0x6c: case 0x6d: case 0x6e: case 0x6f:
		nec_string_once(cpu, op); return;
	case 0x70: i_cond_jump(cpu, OF); return;
	case 0x71: i_cond_jump(cpu, !OF); return;
	case 0x72: i_cond_jump(cpu, CF); return;
	case 0x73: i_cond_jump(cpu, !CF); return;
	case 0x74: i_cond_jump(cpu, ZF); return;
	case 0x75: i_cond_jump(cpu, !ZF); return;
	case 0x76: i_cond_jump(cpu, CF || ZF); return;
	case 0x77: i_cond_jump(cpu, !(CF || ZF)); return;
	case 0x78: i_cond_jump(cpu, SF); return;
	case 0x79: i_cond_jump(cpu, !SF); return;
	case 0x7a: i_cond_jump(cpu, PF); return;
	case 0x7b: i_cond_jump(cpu, !PF); return;
	case 0x7c: i_cond_jump(cpu, SF != OF); return;
	case 0x7d: i_cond_jump(cpu, SF == OF); return;
	case 0x7e: i_cond_jump(cpu, ZF || (SF != OF)); return;
	case 0x7f: i_cond_jump(cpu, (SF == OF) && !ZF); return;
	case 0x80: case 0x82: {
		m = i_fetch(cpu); dst = i_get_rm_b(cpu, m);
		src = (op == 0x80) ? i_fetch(cpu) : (uint8_t)(int8_t)i_fetch(cpu);
		if (m >= 0xc0) CLKS(4, 4, 2, 5); else if ((m & 0x38) == 0x38) CLKS(13, 13, 6, 10); else CLKS(18, 18, 7, 12);
		dst = nec_alub(cpu, (m >> 3) & 7, dst, src);
		if ((m & 0x38) != 0x38) i_putback_b(cpu, m, dst);
		return;
	}
	case 0x81: case 0x83: {
		m = i_fetch(cpu); dst = i_get_rm_w(cpu, m);
		src = (op == 0x81) ? i_fetchw(cpu) : (uint16_t)(int16_t)(int8_t)i_fetch(cpu);
		if (m >= 0xc0) CLKS(4, 4, 2, 6);
		else if ((m & 0x38) == 0x38) CLKW(17, 17, 8, 13, 17, 13, 6, 13, cpu->EA);
		else CLKW(26, 26, 11, 17, 26, 18, 7, 17, cpu->EA);
		dst = nec_aluw(cpu, (m >> 3) & 7, dst, src);
		if ((m & 0x38) != 0x38) i_putback_w(cpu, m, dst);
		return;
	}
	case 0x84: m = i_fetch(cpu); src = REG_B(m); dst = i_get_rm_b(cpu, m); nec_andb(cpu, dst, src); CLKM(m, 2, 2, 2, 4, 10, 10, 6, 11); return;
	case 0x85: m = i_fetch(cpu); src = REG_W(m); dst = i_get_rm_w(cpu, m); nec_andw(cpu, dst, src); CLKR(m, 14, 14, 8, 13, 14, 10, 6, 13, 2, 4, cpu->EA); return;
	case 0x86: m = i_fetch(cpu); src = REG_B(m); dst = i_get_rm_b(cpu, m); REG_B(m) = (uint8_t)dst; i_putback_b(cpu, m, src); CLKM(m, 3, 3, 3, 3, 16, 18, 8, 13); return;
	case 0x87: m = i_fetch(cpu); src = REG_W(m); dst = i_get_rm_w(cpu, m); REG_W(m) = (uint16_t)dst; i_putback_w(cpu, m, src); CLKR(m, 24, 24, 12, 17, 24, 16, 8, 17, 3, 3, cpu->EA); return;
	case 0x88: m = i_fetch(cpu); src = REG_B(m); i_put_rm_b(cpu, m, src); CLKM(m, 2, 2, 2, 2, 9, 9, 3, 7); return;
	case 0x89: m = i_fetch(cpu); src = REG_W(m); i_put_rm_w(cpu, m, src); CLKR(m, 13, 13, 5, 9, 13, 9, 3, 9, 2, 2, cpu->EA); return;
	case 0x8a: m = i_fetch(cpu); src = i_get_rm_b(cpu, m); REG_B(m) = (uint8_t)src; CLKM(m, 2, 2, 2, 2, 11, 11, 5, 9); return;
	case 0x8b: m = i_fetch(cpu); src = i_get_rm_w(cpu, m); REG_W(m) = (uint16_t)src; CLKR(m, 15, 15, 7, 11, 15, 11, 5, 11, 2, 2, cpu->EA); return;
	case 0x8c: {
		static const uint8_t seg_of[4] = { DS1, PS, SS, DS0 };
		m = i_fetch(cpu);
		if (m & 0x20) return;   /* invalid register: MAME logs */
		i_put_rm_w(cpu, m, S(seg_of[(m >> 3) & 3]));
		CLKR(m, 14, 14, 5, 10, 14, 10, 3, 10, 2, 3, cpu->EA);
		return;
	}
	case 0x8d:
		m = i_fetch(cpu);
		if (m < 0xc0) { i_ea(cpu, m); REG_W(m) = cpu->EO; }
		CLKS(4, 4, 2, 5);
		return;
	case 0x8e: {
		static const uint8_t seg_of[4] = { DS1, PS, SS, DS0 };
		m = i_fetch(cpu); src = i_get_rm_w(cpu, m);
		CLKR(m, 15, 15, 7, 13, 15, 11, 5, 13, 2, 4, cpu->EA);
		if (!(m & 0x20)) S(seg_of[(m >> 3) & 3]) = (uint16_t)src;
		cpu->no_interrupt = 1;
		return;
	}
	case 0x8f: { m = i_fetch(cpu); uint16_t v = nec_pop(cpu); i_put_rm_w(cpu, m, v); CLKS(21, 21, 21, 19); return; }
	case 0x90: CLKS(3, 3, 3, 4); return;
	case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: {
		uint16_t t = W(nec_wreg_of[op & 7]); W(nec_wreg_of[op & 7]) = W(AW); W(AW) = t; CLKS(3, 3, 3, 4); return;
	}
	case 0x98: B(AH) = (B(AL) & 0x80) ? 0xff : 0; CLKS(2, 2, 2, 3); return;
	case 0x99: W(DW) = (B(AH) & 0x80) ? 0xffff : 0; CLKS(4, 4, 4, 8); return;
	case 0x9a:
		tmp = i_fetchw(cpu); tmp2 = i_fetchw(cpu);
		nec_push(cpu, S(PS)); nec_push(cpu, cpu->ip);
		cpu->ip = (uint16_t)tmp; S(PS) = (uint16_t)tmp2; CHANGE_PC;
		CLKW(29, 29, 13, 38, 29, 21, 9, 38, W(SP));
		return;
	case 0x9b: if (!cpu->poll_state) { cpu->ip--; } CLK(5); return;
	case 0x9c: nec_pushf(cpu); return;
	case 0x9d:
		tmp = nec_pop(cpu); nec_expand_flags(cpu, tmp); CLKS(12, 8, 5, 14);
		if (cpu->TF) nec_trap_flag(cpu);
		return;
	case 0x9e: tmp = (nec_compress_flags(cpu) & 0xff00) | (B(AH) & 0xd5); nec_expand_flags(cpu, tmp); CLKS(3, 3, 2, 3); return;
	case 0x9f: B(AH) = (uint8_t)(nec_compress_flags(cpu) & 0xff); CLKS(3, 3, 2, 2); return;
	case 0xa0: tmp = i_fetchw(cpu); B(AL) = GETMEMB(DS0, tmp); CLKS(10, 10, 5, 9); return;
	case 0xa1: tmp = i_fetchw(cpu); W(AW) = GETMEMW(DS0, tmp); CLKW(14, 14, 7, 11, 14, 10, 5, 11, tmp); return;
	case 0xa2: tmp = i_fetchw(cpu); PUTMEMB(DS0, tmp, B(AL)); CLKS(9, 9, 3, 7); return;
	case 0xa3: tmp = i_fetchw(cpu); PUTMEMW(DS0, tmp, W(AW)); CLKW(13, 13, 5, 9, 13, 9, 3, 9, tmp); return;
	case 0xa4: case 0xa5: case 0xa6: case 0xa7: case 0xaa: case 0xab: case 0xac: case 0xad: case 0xae: case 0xaf:
		nec_string_once(cpu, op); return;
	case 0xa8: src = i_fetch(cpu); nec_andb(cpu, B(AL), src); CLKS(4, 4, 2, 5); return;
	case 0xa9: src = i_fetchw(cpu); nec_andw(cpu, W(AW), src); CLKS(4, 4, 2, 6); return;
	case 0xb0: case 0xb1: case 0xb2: case 0xb3: case 0xb4: case 0xb5: case 0xb6: case 0xb7:
		B(nec_breg_of[op & 7]) = i_fetch(cpu); CLKS(4, 4, 2, 5); return;
	case 0xb8: case 0xb9: case 0xba: case 0xbb: case 0xbc: case 0xbd: case 0xbe: case 0xbf:
		W(nec_wreg_of[op & 7]) = i_fetchw(cpu); CLKS(4, 4, 2, 6); return;
	case 0xc0: case 0xc1: case 0xd0: case 0xd1: case 0xd2: case 0xd3:
		i_shift_group(cpu, op); return;
	case 0xc2: tmp = i_fetchw(cpu); cpu->ip = nec_pop(cpu); W(SP) += (uint16_t)tmp; CHANGE_PC; CLKS(24, 24, 10, 20); return;
	case 0xc3: cpu->ip = nec_pop(cpu); CHANGE_PC; CLKS(19, 19, 10, 20); return;
	case 0xc4: case 0xc5: {
		m = i_fetch(cpu); uint16_t t = (uint16_t)i_get_rm_w(cpu, m);
		REG_W(m) = t;
		S(op == 0xc4 ? DS1 : DS0) = NEXT_RM_W();
		CLKW(26, 26, 14, 22, 26, 18, 10, 22, cpu->EA);
		return;
	}
	case 0xc6:
		m = i_fetch(cpu);
		if (m >= 0xc0) RM_B(m) = i_fetch(cpu); else { i_ea(cpu, m); WR8(cpu->EA, i_fetch(cpu)); }
		if (m >= 0xc0) CLKS(4, 4, 4, 5); else CLKS(11, 11, 11, 8);
		return;
	case 0xc7:
		m = i_fetch(cpu);
		if (m >= 0xc0) RM_W(m) = i_fetchw(cpu); else { i_ea(cpu, m); uint16_t v = i_fetchw(cpu); WR16(cpu->EA, v); }
		if (m >= 0xc0) CLKS(4, 4, 4, 6); else CLKS(15, 15, 15, 8);
		return;
	case 0xc8: {
		uint32_t nb = i_fetch(cpu);
		CLKS(23, 23, 23, 27);
		nb += (uint32_t)i_fetch(cpu) << 8;
		uint32_t level = i_fetch(cpu);
		nec_push(cpu, W(BP));
		W(BP) = W(SP);
		W(SP) -= (uint16_t)nb;
		for (uint32_t i = 1; i < level; i++) {
			nec_push(cpu, GETMEMW(SS, (uint16_t)(W(BP) - i * 2)));
			CLKS(16, 16, 16, 19);
		}
		if (level) nec_push(cpu, W(BP));
		return;
	}
	case 0xc9: W(SP) = W(BP); W(BP) = nec_pop(cpu); CLKS(8, 8, 8, 12); return;
	case 0xca: tmp = i_fetchw(cpu); cpu->ip = nec_pop(cpu); S(PS) = nec_pop(cpu); W(SP) += (uint16_t)tmp; CHANGE_PC; CLKS(32, 32, 16, 30); return;
	case 0xcb: cpu->ip = nec_pop(cpu); S(PS) = nec_pop(cpu); CHANGE_PC; CLKS(29, 29, 16, 29); return;
	case 0xcc: nec_interrupt(cpu, 3, NEC_SRC_BRK); CLKS(50, 50, 24, 55); return;
	case 0xcd: tmp = i_fetch(cpu); nec_interrupt(cpu, tmp, NEC_SRC_BRK); CLKS(50, 50, 24, 56); return;
	case 0xce: if (OF) { nec_interrupt(cpu, 4, NEC_SRC_BRK); CLKS(52, 52, 26, 55); } else CLK(3); return;
	case 0xcf:
		cpu->ip = nec_pop(cpu); S(PS) = nec_pop(cpu);
		tmp = nec_pop(cpu); nec_expand_flags(cpu, tmp); CLKS(12, 8, 5, 14);
		if (cpu->TF) nec_trap_flag(cpu);
		CHANGE_PC;
		CLKS(39, 39, 19, 45);
		return;
	case 0xd4:
		(void)i_fetch(cpu);
		B(AH) = B(AL) / 10; B(AL) %= 10; NEC_SZPF_W(W(AW));
		CLKS(15, 15, 12, 19);
		return;
	case 0xd5:
		(void)i_fetch(cpu);
		B(AL) = (uint8_t)(B(AL) + B(AH) * 10); NEC_SZPF_B(B(AL));
		B(AH) = 0;
		CLKS(7, 7, 8, 20);
		return;
	case 0xd6: B(AL) = CF ? 0xff : 0x00; CLK(3); return;
	case 0xd7: tmp = (W(BW) + B(AL)) & 0xffff; B(AL) = GETMEMB(DS0, tmp); CLKS(9, 9, 5, 10); return;
	case 0xd8: case 0xd9: case 0xda: case 0xdb: case 0xdc: case 0xdd: case 0xde: case 0xdf:
		m = i_fetch(cpu); (void)i_get_rm_b(cpu, m); CLK(2); return;
	case 0xe0: { int8_t d = (int8_t)i_fetch(cpu); W(CW)--; if (!ZF && W(CW)) { cpu->ip = (uint16_t)(cpu->ip + d); CLKS(14, 14, 6, 17); } else CLKS(5, 5, 3, 8); return; }
	case 0xe1: { int8_t d = (int8_t)i_fetch(cpu); W(CW)--; if (ZF && W(CW)) { cpu->ip = (uint16_t)(cpu->ip + d); CLKS(14, 14, 6, 17); } else CLKS(5, 5, 3, 8); return; }
	case 0xe2: { int8_t d = (int8_t)i_fetch(cpu); W(CW)--; if (W(CW)) { cpu->ip = (uint16_t)(cpu->ip + d); CLKS(13, 13, 6, 17); } else CLKS(5, 5, 3, 8); return; }
	case 0xe3: { int8_t d = (int8_t)i_fetch(cpu); if (W(CW) == 0) { cpu->ip = (uint16_t)(cpu->ip + d); CLKS(13, 13, 6, 15); } else CLKS(5, 5, 3, 8); return; }
	case 0xe4: tmp = i_fetch(cpu); B(AL) = IN8(tmp); CLKS(9, 9, 5, 14); return;
	case 0xe5: tmp = i_fetch(cpu); W(AW) = IN16(tmp); CLKW(13, 13, 7, 16, 13, 9, 5, 16, tmp); return;
	case 0xe6: tmp = i_fetch(cpu); OUT8(tmp, B(AL)); CLKS(8, 8, 3, 10); return;
	case 0xe7: tmp = i_fetch(cpu); OUT16(tmp, W(AW)); CLKW(12, 12, 5, 10, 12, 8, 3, 10, tmp); return;
	case 0xe8: tmp = i_fetchw(cpu); nec_push(cpu, cpu->ip); cpu->ip = (uint16_t)(cpu->ip + (int16_t)tmp); CHANGE_PC; CLKS(24, 24, 24, 22); return;
	case 0xe9: tmp = i_fetchw(cpu); cpu->ip = (uint16_t)(cpu->ip + (int16_t)tmp); CHANGE_PC; CLKS(15, 15, 15, 12); return;
	case 0xea: tmp = i_fetchw(cpu); tmp2 = i_fetchw(cpu); S(PS) = (uint16_t)tmp2; cpu->ip = (uint16_t)tmp; CHANGE_PC; CLKS(27, 27, 27, 15); return;
	case 0xeb: { int d = (int8_t)i_fetch(cpu); CLK(12); cpu->ip = (uint16_t)(cpu->ip + d); return; }
	case 0xec: B(AL) = IN8(W(DW)); CLKS(8, 8, 5, 13); return;
	case 0xed: W(AW) = IN16(W(DW)); CLKW(12, 12, 7, 15, 12, 8, 5, 15, W(DW)); return;
	case 0xee: OUT8(W(DW), B(AL)); CLKS(8, 8, 3, 9); return;
	case 0xef: OUT16(W(DW), W(AW)); CLKW(12, 12, 5, 9, 12, 8, 3, 9, W(DW)); return;
	case 0xf0: cpu->no_interrupt = 1; CLK(2); return;
#if NEC_V25
	case 0xf1: tmp = i_fetch(cpu); nec_interrupt(cpu, tmp, NEC_SRC_BRKS); CLKS(50, 50, 24, 56); return;
#endif
	case 0xf2: i_rep(cpu, 2); return;
	case 0xf3: i_rep(cpu, 3); return;
	case 0xf4: cpu->halted = 1; cpu->icount = 0; return;
	case 0xf5: cpu->CarryVal = !CF; CLK(2); return;
	case 0xf6: {
		m = i_fetch(cpu); tmp = i_get_rm_b(cpu, m);
		switch (m & 0x38) {
		case 0x00: tmp &= i_fetch(cpu); cpu->CarryVal = cpu->OverVal = cpu->AuxVal = 0; NEC_SZPF_B(tmp); if (m >= 0xc0) CLKS(4, 4, 4, 7); else CLKS(11, 11, 11, 14); break;
		case 0x08: break;
		case 0x10: i_putback_b(cpu, m, ~tmp); if (m >= 0xc0) CLKS(2, 2, 2, 5); else CLKS(16, 16, 16, 14); break;
		case 0x18: i_putback_b(cpu, m, nec_subb(cpu, 0, tmp)); if (m >= 0xc0) CLKS(2, 2, 2, 5); else CLKS(16, 16, 16, 14); break;
		case 0x20: nec_mulu8(cpu, tmp); CLKM(m, 30, 30, 8, 24, 36, 36, 12, 29); break;
		case 0x28: nec_mul8(cpu, tmp); CLKM(m, 47, 47, 8, 31, 57, 53, 12, 36); break;
		case 0x30: nec_divu8(cpu, tmp); CLKM(m, 25, 25, 11, 31, 35, 31, 15, 36); break;
		case 0x38: nec_div8(cpu, tmp); CLKM(m, 43, 43, 17, 46, 53, 49, 20, 51); break;
		}
		return;
	}
	case 0xf7: {
		m = i_fetch(cpu); tmp = i_get_rm_w(cpu, m);
		switch (m & 0x38) {
		case 0x00: tmp2 = i_fetchw(cpu); tmp &= tmp2; cpu->CarryVal = cpu->OverVal = cpu->AuxVal = 0; NEC_SZPF_W(tmp); CLK((m >= 0xc0) ? 4 : 11); break;
		case 0x08: break;
		case 0x10: i_putback_w(cpu, m, ~tmp); if (m >= 0xc0) CLKS(2, 2, 2, 5); else CLKS(16, 16, 16, 18); break;
		case 0x18: i_putback_w(cpu, m, nec_subw(cpu, 0, tmp)); if (m >= 0xc0) CLKS(2, 2, 2, 5); else CLKS(16, 16, 16, 18); break;
		case 0x20: nec_mulu16(cpu, tmp); CLKM(m, 30, 30, 12, 32, 36, 36, 16, 37); break;
		case 0x28: nec_mul16(cpu, tmp); CLKM(m, 47, 47, 12, 39, 57, 53, 16, 46); break;
		case 0x30: nec_divu16(cpu, tmp); CLKM(m, 25, 25, 19, 39, 35, 31, 23, 46); break;
		case 0x38: nec_div16(cpu, tmp); CLKM(m, 43, 43, 24, 54, 53, 49, 28, 61); break;
		}
		return;
	}
	case 0xf8: cpu->CarryVal = 0; CLK(2); return;
	case 0xf9: cpu->CarryVal = 1; CLK(2); return;
	case 0xfa: cpu->IF = 0; CLKS(2, 2, 2, 4); return;
	case 0xfb: cpu->IF = 1; CLKS(2, 2, 2, 12); return;
	case 0xfc: cpu->DF = 0; CLK(2); return;
	case 0xfd: cpu->DF = 1; CLK(2); return;
	case 0xfe: {
		m = i_fetch(cpu); tmp = i_get_rm_b(cpu, m);
		switch (m & 0x38) {
		case 0x00: i_putback_b(cpu, m, nec_incb(cpu, tmp)); CLKM(m, 2, 2, 2, 5, 16, 16, 7, 14); break;
		case 0x08: i_putback_b(cpu, m, nec_decb(cpu, tmp)); CLKM(m, 2, 2, 2, 5, 16, 16, 7, 14); break;
		default: break;
		}
		return;
	}
	case 0xff: {
		m = i_fetch(cpu); tmp = i_get_rm_w(cpu, m);
		switch (m & 0x38) {
		case 0x00: i_putback_w(cpu, m, nec_incw(cpu, tmp)); CLKM(m, 2, 2, 2, 2, 24, 16, 7, 18); break;
		case 0x08: i_putback_w(cpu, m, nec_decw(cpu, tmp)); CLKM(m, 2, 2, 2, 2, 24, 16, 7, 18); break;
		case 0x10: nec_push(cpu, cpu->ip); cpu->ip = (uint16_t)tmp; CHANGE_PC; if (m >= 0xc0) CLKS(16, 16, 16, 22); else CLKS(20, 20, 20, 29); break;
		case 0x18: {
			uint16_t t1 = S(PS);
			S(PS) = NEXT_RM_W();
			nec_push(cpu, t1); nec_push(cpu, cpu->ip);
			cpu->ip = (uint16_t)tmp; CHANGE_PC;
			if (m >= 0xc0) CLKS(16, 16, 16, 38); else CLKS(26, 26, 26, 39);
			break;
		}
		case 0x20: cpu->ip = (uint16_t)tmp; CHANGE_PC; CLK(13); break;
		case 0x28: cpu->ip = (uint16_t)tmp; S(PS) = NEXT_RM_W(); CHANGE_PC; CLK(15); break;
		case 0x30:
			if (m >= 0xc0 && (m & 7) == 4) nec_push(cpu, W(SP)); else nec_push(cpu, (uint16_t)tmp);
			CLK(4);
			break;
		default: break;
		}
		return;
	}
	default:
		/* 63, 66, 67, f1 (V33), d6.. invalid: i_invalid */
		CLK(10);
		return;
	}
}

/* one instruction (MAME execute_run body without the interrupt dispatch) */
void NEC_FN(_step)(NecCpu *cpu)
{
	cpu->prev_ip = cpu->ip;
	ilen = 0;
	nec_insn_begin(cpu);
	if (cpu->rep_params) {
		nec_cont_rep(cpu);
	} else {
		i_execute(cpu, i_fetchop(cpu));
	}
	nec_insn_end(cpu, ilen);
}

/* ---- dispatch -------------------------------------------------------------- */

static inline NecUnitFn i_lookup(NecCpu *cpu, uint32_t lin)
{
	if (!cpu->dispatch || lin < cpu->code_lo || lin >= cpu->code_hi)
		return 0;
	NecUnitFn *page = cpu->dispatch[(lin >> 8) & 0xfff];
	return page ? page[lin & 0xff] : 0;
}

/* Register a recompiled unit entry (called by the generated table). */
void NEC_FN(_register)(NecCpu *cpu, uint32_t lin, NecUnitFn fn)
{
	if (!cpu->dispatch) {
		cpu->dispatch = (NecUnitFn **)calloc(4096, sizeof(NecUnitFn *));
		cpu->code_lo = 0xffffffffu;
		cpu->code_hi = 0;
	}
	NecUnitFn **slot = &cpu->dispatch[(lin >> 8) & 0xfff];
	if (!*slot)
		*slot = (NecUnitFn *)calloc(256, sizeof(NecUnitFn));
	(*slot)[lin & 0xff] = fn;
	if (lin < cpu->code_lo) cpu->code_lo = lin;
	if (lin + 1 > cpu->code_hi) cpu->code_hi = lin + 1;
}

/* Forget every registered unit (another program is put in the ROM's place). */
void NEC_FN(_clear_units)(NecCpu *cpu)
{
	if (!cpu->dispatch) return;
	for (int i = 0; i < 4096; i++) free(cpu->dispatch[i]);
	free(cpu->dispatch);
	cpu->dispatch = 0;
	cpu->code_lo = cpu->code_hi = 0;
}

int NEC_FN(_use_recompiled) = 1;

/* Run one timeslice of `cycles` cycles (MAME execute_run with a fresh
 * icount); returns the cycles actually run: fewer if the slice was aborted
 * (nec_abort_slice), more by the last instruction's overshoot. */
int NEC_FN(_run)(NecCpu *cpu, int cycles)
{
	cpu->icount = cycles;
	cpu->slice_cycles = cycles;
	uint32_t fall = 0xffffffffu;   /* where the last interpreted instruction fell through to */
	if (cpu->halted) {
		cpu->icount = 0;
	} else {
		while (cpu->icount > 0) {
			NEC_IRQ_CHECK(cpu);
			if (cpu->no_interrupt)
				cpu->no_interrupt--;
			if (cpu->rep_params) {
				NEC_FN(_step)(cpu);
			} else {
				if (cpu->on_hook && (NEC_PC(cpu) == cpu->hook_pc || (NEC_PC(cpu) == cpu->hook_pc2 && cpu->hook_pc2))) cpu->on_hook(cpu);
				NecUnitFn fn = NEC_FN(_use_recompiled) ? i_lookup(cpu, NEC_PC(cpu)) : 0;
				uint32_t lin = NEC_PC(cpu);
				if (fn) {
					fn(cpu);
					fall = 0xffffffffu;
				} else {
					if (cpu->on_interp_miss && lin != fall)
						cpu->on_interp_miss(cpu, lin);
					cpu->interp_steps++;
					NEC_FN(_step)(cpu);
					fall = (NEC_PC(cpu) == lin + (uint32_t)ilen) ? NEC_PC(cpu) : 0xffffffffu;
				}
			}
			if (cpu->halted) {
				if (cpu->icount > 0) cpu->icount = 0;
				break;
			}
		}
	}
	int32_t ran = cpu->slice_cycles - cpu->icount;
	cpu->total_cycles += (uint64_t)ran;
	return ran;
}

/* MAME abort_timeslice(): stop after the current instruction */
void NEC_FN(_abort_slice)(NecCpu *cpu)
{
	if (cpu->icount > 0) {
		cpu->slice_cycles -= cpu->icount;
		cpu->icount = 0;
	}
}
