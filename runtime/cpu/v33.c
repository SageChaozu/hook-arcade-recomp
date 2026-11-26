/* v33.c - NEC V33 core: reset, interrupt lines, interpreter and dispatcher */
#define NEC_V25 0
#include "nec_ops.h"
#include "v33.h"
#include <string.h>

const uint8_t nec_parity_table[256] = {
#define P2(n) n, n ^ 1, n ^ 1, n
#define P4(n) P2(n), P2(n ^ 1), P2(n ^ 1), P2(n)
#define P6(n) P4(n), P4(n ^ 1), P4(n ^ 1), P4(n)
	P6(1), P6(0), P6(0), P6(1)
#undef P2
#undef P4
#undef P6
};

void nec_fatal(NecCpu *cpu, const char *what)
{
	fprintf(stderr, "NEC fatal at %04x:%04x: %s\n", cpu->sr ? cpu->sr[1] : 0, cpu->ip, what);
	fflush(stderr);
	abort();
}

void nec_trap_flag(NecCpu *cpu)
{
	static int told;
	if (!told++) fprintf(stderr, "NEC: trap flag set at %04x:%04x (single step is not emulated)\n", cpu->sr[1], cpu->ip);
}

void nec_bad_entry(NecCpu *cpu, const char *unit)
{
	fprintf(stderr, "recompiled unit %s entered at %05x, which is not one of its entries\n", unit, NEC_PC(cpu));
	nec_fatal(cpu, "bad unit entry");
}

/* external_int() of nec.cpp */
static inline void v33_irq_check(NecCpu *cpu)
{
	if (cpu->pending_irq && cpu->no_interrupt == 0) {
		if (cpu->pending_irq & NEC_NMI_IRQ) {
			nec_interrupt(cpu, 2, NEC_SRC_NMI);
			cpu->pending_irq &= ~NEC_NMI_IRQ;
		} else if (cpu->IF) {
			nec_interrupt(cpu, (unsigned)-1, NEC_SRC_IRQ);
			cpu->irq_state = 0;
			cpu->pending_irq &= ~NEC_INT_IRQ;
		}
	}
}
#define NEC_IRQ_CHECK(cpu) v33_irq_check(cpu)
#define NEC_PREFIX v33
#include "nec_interp.inc"

void v33_init(NecCpu *cpu, NecBus *bus)
{
	memset(cpu, 0, sizeof(*cpu));
	cpu->rw = cpu->own_regs;
	cpu->rb = (uint8_t *)cpu->own_regs;
	cpu->sr = cpu->own_sregs;
	cpu->bus = bus;
	cpu->chip = NEC_TYPE_V33;
	cpu->prefetch_size = 6;
	cpu->prefetch_cycles = 1;
}

void v33_reset(NecCpu *cpu)
{
	memset(cpu->own_regs, 0, sizeof(cpu->own_regs));
	cpu->ip = 0; cpu->prev_ip = 0; cpu->rep_ip = 0;
	cpu->TF = 0; cpu->IF = 0; cpu->DF = 0; cpu->MF = 1;
	cpu->SignVal = 0; cpu->AuxVal = 0; cpu->OverVal = 0; cpu->ZeroVal = 1; cpu->CarryVal = 0; cpu->ParityVal = 1;
	cpu->pending_irq = 0; cpu->nmi_state = 0; cpu->irq_state = 0; cpu->poll_state = 1;
	cpu->halted = 0; cpu->rep_params = 0; cpu->no_interrupt = 0;
	cpu->seg_prefix = 0; cpu->prefix_base = 0;
	cpu->sr[PS] = 0xffff; cpu->sr[SS] = 0; cpu->sr[DS0] = 0; cpu->sr[DS1] = 0;
	cpu->prefetch_count = 0;
	cpu->prefetch_reset = 1;   /* CHANGE_PC */
	cpu->icount = 0;
}

void v33_set_irq_line(NecCpu *cpu, int state)
{
	cpu->irq_state = (uint32_t)state;
	if (!state)
		cpu->pending_irq &= ~NEC_INT_IRQ;
	else {
		cpu->pending_irq |= NEC_INT_IRQ;
		cpu->halted = 0;
	}
}

void v33_set_nmi_line(NecCpu *cpu, int state)
{
	if ((int)cpu->nmi_state == state) return;
	cpu->nmi_state = (uint32_t)state;
	if (state) {
		cpu->pending_irq |= NEC_NMI_IRQ;
		cpu->halted = 0;
	}
}
