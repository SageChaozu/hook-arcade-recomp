/*
 * nec.h - NEC V33 / V35 CPU state shared by the recompiled code, the
 * fallback interpreter and the machine.
 *
 * The semantics follow MAME's NEC core (src/devices/cpu/nec, BSD-3-Clause,
 * Bryan McPhail and contributors) exactly, including its lazy flag storage,
 * cycle tables and prefetch-queue model, so the recompiled program can be
 * compared against MAME instruction for instruction.
 */
#ifndef HOOK_NEC_H
#define HOOK_NEC_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* MAME's chip_type values (cycle table column = chip_type / 8). */
#define NEC_TYPE_V33 0
#define NEC_TYPE_V30 8   /* the V35 uses the V30 column in MAME */

/* interrupt sources (V33 subset; the V35 adds its own in v35.h) */
#define NEC_INT_IRQ  1u
#define NEC_NMI_IRQ  2u

typedef struct NecCpu NecCpu;

/* A 16-bit data bus, as MAME's address_space for these CPUs: word accesses
 * on even addresses carry a lane mask (0x00ff low byte, 0xff00 high byte). */
typedef struct NecBus {
	/* fast path: 4 KB pages over the 24-bit space; NULL means "use handler" */
	const uint8_t *rpage[4096];
	uint8_t *wpage[4096];
	uint16_t (*read16)(void *ctx, uint32_t addr_even, uint16_t mask);
	void (*write16)(void *ctx, uint32_t addr_even, uint16_t data, uint16_t mask);
	uint16_t (*in16)(void *ctx, uint32_t port_even, uint16_t mask);
	void (*out16)(void *ctx, uint32_t port_even, uint16_t data, uint16_t mask);
	int (*irq_ack)(void *ctx);           /* returns the vector number */
	void *ctx;
} NecBus;

typedef void (*NecUnitFn)(NecCpu *cpu);

struct NecCpu {
	/* registers: for the V33 these point into own storage below; for the
	 * V35 into the current register bank of its internal RAM */
	uint16_t *rw;      /* word registers, indexed by AW..IY */
	uint8_t *rb;       /* byte view of the same storage */
	uint16_t *sr;      /* segment registers, indexed by DS1/PS/SS/DS0 */
	uint16_t own_regs[8];
	uint16_t own_sregs[4];

	uint16_t ip, prev_ip, rep_ip;

	/* lazy flags, exactly as MAME stores them */
	int32_t SignVal;
	uint32_t AuxVal, OverVal, ZeroVal, CarryVal, ParityVal;
	uint8_t TF, IF, DF, MF;

	/* V35 extra PSW bits, register bank and secure (decrypting) mode */
	uint8_t IBRK, F0, F1;
	uint8_t RB;
	uint8_t mode_state;
	const uint8_t *decrypt;   /* V35 opcode decryption table (MF == 0) */

	uint32_t pending_irq;
	uint32_t nmi_state, irq_state, poll_state;
	uint8_t no_interrupt;
	uint8_t halted;
	uint32_t rep_params;

	uint32_t prefix_base;
	uint8_t seg_prefix;
	uint32_t EA;
	uint16_t EO;

	int32_t icount;
	int32_t cur_cycles;
	int32_t prefetch_count;
	uint8_t prefetch_reset;
	uint8_t prefetch_size;
	int32_t prefetch_cycles;

	int chip;               /* NEC_TYPE_V33 or NEC_TYPE_V30 (V35) */
	uint64_t total_cycles;  /* cycles consumed since reset */
	int32_t slice_cycles;   /* cycles requested by the current nec_run */

	NecBus *bus;

	/* code dispatch: linear address -> recompiled unit (NULL: interpret) */
	NecUnitFn **dispatch;   /* [1 << 12] pages of [256] */
	uint32_t code_lo, code_hi;   /* [lo, hi) linear range the table covers */

	/* statistics / coverage of the fallback interpreter */
	uint64_t interp_steps;
	void (*on_interp_miss)(NecCpu *cpu, uint32_t linear);

	/* a native hook: called each time execution arrives at hook_pc (from the dispatcher, before the unit or
	 * instruction there runs; layer 3's game hooks). Not saved: the frontend sets it with the session's rules */
	uint32_t hook_pc, hook_pc2;   /* (either of two places: on_hook sees which by the PC; hook_pc2 0: one only) */
	void (*on_hook)(NecCpu *cpu);
	void *hook_ctx;

	/* the variant's opaque extension (V35 peripherals) */
	void *ext;
};

/* in a saved copy of a CPU: clear what belongs to this process or this build
 * (pointers, the dispatch table, statistics), so equal machines save equal
 * bytes and a state loads into any run */
static inline void nec_scrub_saved(NecCpu *c)
{
	c->rw = 0; c->rb = 0; c->sr = 0; c->bus = 0; c->dispatch = 0; c->ext = 0; c->decrypt = 0;
	c->on_interp_miss = 0; c->code_lo = c->code_hi = 0; c->interp_steps = 0;
	c->hook_pc = c->hook_pc2 = 0; c->on_hook = 0; c->hook_ctx = 0;
}

/* parity of a byte (1 = even), as MAME's parity_table */
extern const uint8_t nec_parity_table[256];

#ifdef __cplusplus
}
#endif

#endif
