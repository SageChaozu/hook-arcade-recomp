/* v35.h - the sound CPU (NEC V35 with Irem's opcode encryption) */
#ifndef HOOK_V35_H
#define HOOK_V35_H
#include "nec.h"
#ifdef __cplusplus
extern "C" {
#endif

/* V25/V35 interrupt sources (MAME v25priv.ipp) */
#define V35_INTTU0 (1u << 2)
#define V35_INTTU1 (1u << 3)
#define V35_INTTU2 (1u << 4)
#define V35_INTD0 (1u << 5)
#define V35_INTD1 (1u << 6)
#define V35_INTP0 (1u << 7)
#define V35_INTP1 (1u << 8)
#define V35_INTP2 (1u << 9)
#define V35_INTSER0 (1u << 10)
#define V35_INTSR0 (1u << 11)
#define V35_INTST0 (1u << 12)
#define V35_INTSER1 (1u << 13)
#define V35_INTSR1 (1u << 14)
#define V35_INTST1 (1u << 15)
#define V35_INTTB (1u << 16)

typedef struct V35Ext {
	uint8_t iram[0x100];           /* internal RAM: 8 register banks of 16 words */
	uint8_t sfr[0x100];            /* raw values of SFRs without behaviour */
	uint32_t unmasked_irq, macro_service, bankswitch_irq;
	uint8_t priority_inttu, priority_intd, priority_intp, priority_ints0, priority_ints1;
	uint8_t IRQS, ISPR;
	uint8_t intp_state[3];
	uint8_t RAMEN, TB, PCK;
	uint32_t IDB;
	uint8_t intm, ems[3], rfm;
	uint16_t wtc;
	uint64_t tb_clocks;            /* clocks since the time base was set */
} V35Ext;

void v35_init(NecCpu *cpu, V35Ext *ext, NecBus *bus, const uint8_t *decrypt);
void v35_reset(NecCpu *cpu);
int v35_run(NecCpu *cpu, int cycles);
int v35_run_slice(NecCpu *cpu, int cycles);   /* with MAME's wake-from-HALT check */
void v35_abort_slice(NecCpu *cpu);
void v35_step(NecCpu *cpu);
void v35_set_intp(NecCpu *cpu, int line, int state);
void v35_register(NecCpu *cpu, uint32_t lin, NecUnitFn fn);
void v35_set_rb(NecCpu *cpu, unsigned bank);
void v35_fint(NecCpu *cpu);   /* FINT: the end of an interrupt (the generated sound program calls it) */
void v35_fix_pointers(NecCpu *cpu);
/* clocks of the input clock per CPU cycle (2, 4 or 8, set by PRC) */
unsigned v35_clock_divider(NecCpu *cpu);
/* advance the time base by `clocks` input clocks (raises INTTB) */
void v35_timebase(NecCpu *cpu, uint64_t clocks);
/* a special function register written as the program would (offset 0-FF in the SFR area) */
void v35_sfr_wr8(NecCpu *cpu, unsigned sfr, uint8_t d);
/* the CPU idling in a program's main loop (seg:ip, interrupts on, stack ss:sp), and whether it is there
 * with no interrupt being served or waiting: for a driver in native code that takes over from it */
void v35_set_idle(NecCpu *cpu, uint16_t seg, uint16_t ip, uint16_t ss, uint16_t sp);
int v35_is_idle(NecCpu *cpu, uint16_t seg, uint16_t ip);
extern int v35_use_recompiled;

/* the generated program (src/sound; src/soundj for the Japanese version) */
void hook_sound_register_units(NecCpu *cpu);
extern const unsigned hook_sound_unit_count;
const char *hook_register_sound_program(NecCpu *cpu, const uint8_t *rom);

#ifdef __cplusplus
}
#endif
#endif
