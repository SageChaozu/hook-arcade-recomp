/* v33.h - the main CPU (NEC V33, uPD70136) */
#ifndef HOOK_V33_H
#define HOOK_V33_H
#include "nec.h"
#ifdef __cplusplus
extern "C" {
#endif

void v33_init(NecCpu *cpu, NecBus *bus);
void v33_reset(NecCpu *cpu);
int v33_run(NecCpu *cpu, int cycles);
void v33_abort_slice(NecCpu *cpu);
void v33_step(NecCpu *cpu);
void v33_set_irq_line(NecCpu *cpu, int state);
void v33_set_nmi_line(NecCpu *cpu, int state);
void v33_register(NecCpu *cpu, uint32_t lin, NecUnitFn fn);
extern int v33_use_recompiled;

/* the generated program (src/main) */
void hook_main_register_units(NecCpu *cpu);
extern const unsigned hook_main_unit_count;

#ifdef __cplusplus
}
#endif
#endif
