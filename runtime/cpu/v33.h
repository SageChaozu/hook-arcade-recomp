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

/* the generated program (src/main; src/mainu and src/mainj for the US and Japanese versions) */
void hook_main_register_units(NecCpu *cpu);
extern const unsigned hook_main_unit_count;
/* registers the translation made from this program, if there is one (its name, or NULL:
 * everything then runs in the interpreter) - m92_programs.c */
const char *hook_register_main_program(NecCpu *cpu, const uint8_t *rom);

#ifdef __cplusplus
}
#endif
#endif
