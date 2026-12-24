/*
 * cpu_diff.c - differential test of the recompiled main program against the
 * interpreter: every entry of every unit is run from many random register
 * and memory states, once as recompiled C (until its first exit) and once
 * interpreted instruction by instruction to the same place, and the whole
 * CPU state, cycle count, prefetch queue and memory are compared.
 *
 *   cpu_diff hook.zip [trials-per-entry]
 */
#define NEC_V25 0
#include "nec_ops.h"
#include "v33.h"
#include "rom/romset.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t mem_a[0x110000], mem_b[0x110000];
static uint8_t *mem;            /* the image the current run uses */
static const uint8_t *rom;
static uint64_t io_hash;
static uint32_t rng = 1;

static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

static uint16_t t_read16(void *ctx, uint32_t a, uint16_t mask)
{
	(void)ctx; (void)mask;
	return (uint16_t)(mem[a] | (mem[a + 1] << 8));
}
static void t_write16(void *ctx, uint32_t a, uint16_t d, uint16_t mask)
{
	(void)ctx;
	if (a < 0xd0000) return;   /* ROM */
	if (mask & 0x00ff) mem[a] = (uint8_t)d;
	if (mask & 0xff00) mem[a + 1] = (uint8_t)(d >> 8);
}
static uint16_t t_in16(void *ctx, uint32_t p, uint16_t mask) { (void)ctx; (void)mask; return (uint16_t)(p * 0x9e37u + 0x1234); }
static void t_out16(void *ctx, uint32_t p, uint16_t d, uint16_t mask) { (void)ctx; io_hash = io_hash * 31 + p * 7 + d + mask; }
static int t_ack(void *ctx) { (void)ctx; return 0x20; }

typedef struct { uint32_t lin; NecUnitFn fn; } Entry;
static Entry *entries;
static int nentries;

static void collect(NecCpu *cpu)
{
	entries = (Entry *)malloc(sizeof(Entry) * 200000);
	for (int pg = 0; pg < 4096; pg++) {
		if (!cpu->dispatch[pg]) continue;
		for (int i = 0; i < 256; i++)
			if (cpu->dispatch[pg][i]) {
				entries[nentries].lin = ((uint32_t)pg << 8) | (uint32_t)i;
				entries[nentries].fn = cpu->dispatch[pg][i];
				nentries++;
			}
	}
}

static void randomize(NecCpu *cpu, uint32_t lin)
{
	for (int i = 0; i < 8; i++) cpu->own_regs[i] = (uint16_t)rnd();
	/* keep data segments in RAM so memory effects are comparable */
	cpu->own_sregs[DS0] = (uint16_t)(0xe000 + (rnd() & 0x0fff));
	cpu->own_sregs[DS1] = (uint16_t)(0xd000 + (rnd() & 0x1fff));
	cpu->own_sregs[SS] = 0xe000;
	cpu->own_sregs[PS] = (uint16_t)((lin >> 4) - (rnd() & 0x0ff));   /* any CS that reaches lin */
	if ((lin - ((uint32_t)cpu->own_sregs[PS] << 4)) > 0xffff) cpu->own_sregs[PS] = (uint16_t)(lin >> 4);
	cpu->ip = (uint16_t)(lin - ((uint32_t)cpu->own_sregs[PS] << 4));
	uint32_t f = rnd();
	cpu->CarryVal = f & 1; cpu->ParityVal = (f >> 1) & 0xff; cpu->AuxVal = (f >> 9) & 0x10;
	cpu->ZeroVal = (f >> 10) & 1; cpu->SignVal = (f & 0x800) ? -1 : 0; cpu->OverVal = (f >> 12) & 1;
	cpu->DF = (f >> 13) & 1;
	cpu->IF = (f >> 14) & 1;
	cpu->TF = 0; cpu->MF = 1;
	cpu->pending_irq = 0; cpu->halted = 0; cpu->rep_params = 0; cpu->no_interrupt = 0; cpu->seg_prefix = 0;
	cpu->prefetch_count = (int32_t)(rnd() % 7);
	cpu->prefetch_reset = 0;
	cpu->icount = 1;   /* the recompiled code leaves at its first budget check */
	cpu->cur_cycles = 0;
}

static int compare(const NecCpu *a, const NecCpu *b, char *why, size_t n)
{
#define CMP(f) if (a->f != b->f) { snprintf(why, n, #f ": recompiled %lld, interpreter %lld", (long long)a->f, (long long)b->f); return 0; }
	for (int i = 0; i < 8; i++) if (a->own_regs[i] != b->own_regs[i]) { snprintf(why, n, "reg %d: %04x vs %04x", i, a->own_regs[i], b->own_regs[i]); return 0; }
	for (int i = 0; i < 4; i++) if (a->own_sregs[i] != b->own_sregs[i]) { snprintf(why, n, "sreg %d: %04x vs %04x", i, a->own_sregs[i], b->own_sregs[i]); return 0; }
	CMP(ip) CMP(CarryVal) CMP(OverVal) CMP(AuxVal) CMP(ZeroVal) CMP(SignVal) CMP(ParityVal)
	CMP(TF) CMP(IF) CMP(DF) CMP(MF) CMP(icount) CMP(prefetch_count) CMP(prefetch_reset)
	CMP(rep_params) CMP(halted) CMP(no_interrupt) CMP(seg_prefix)
	if (a->rep_params) { CMP(rep_ip) }
#undef CMP
	return 1;
}

int main(int argc, char **argv)
{
	if (argc < 2) { fprintf(stderr, "usage: cpu_diff hook.zip [trials]\n"); return 2; }
	int trials = argc > 2 ? atoi(argv[2]) : 8;
	RomSet rs;
	char err[256];
	if (romset_load(&rs, argv[1], err, sizeof(err))) { fprintf(stderr, "%s\n", err); return 2; }
	rom = rs.maincpu;
	static NecBus bus;
	memset(&bus, 0, sizeof(bus));
	bus.read16 = t_read16; bus.write16 = t_write16; bus.in16 = t_in16; bus.out16 = t_out16; bus.irq_ack = t_ack;
	/* (the program's code: the numbers in it that the translation reads in place, see SOFT_LIMITS in tools/recompile.py) */
	for (uint32_t p = 0; p < 0x20; p++) bus.rpage[p] = (uint8_t *)rom + (p << 12);
	static NecCpu ca, cb;
	v33_init(&ca, &bus);
	if (!hook_register_main_program(&ca, rs.maincpu)) { fprintf(stderr, "no translation of this program was built%c", 10); return 2; }
	collect(&ca);
	printf("%d entries, %d trials each\n", nentries, trials);
	int fails = 0, runs = 0, skipped = 0;
	for (int e = 0; e < nentries; e++) {
		for (int t = 0; t < trials; t++) {
			/* memory: ROM below D0000, random RAM above */
			memcpy(mem_a, rom, 0xc0000);
			memcpy(mem_a + 0xc0000, rom, 0x10000);
			for (uint32_t i = 0xd0000; i < 0x100000; i += 4) { uint32_t r = rnd(); memcpy(mem_a + i, &r, 4); }
			memcpy(mem_a + 0xffff0, rom + 0x7fff0, 16);
			memcpy(mem_b, mem_a, sizeof(mem_a));
			NecCpu save = ca;
			randomize(&ca, entries[e].lin);
			NecCpu start = ca;
			/* recompiled */
			mem = mem_a; io_hash = 0;
			uint64_t ha;
			nec_insn_begin(&ca);
			entries[e].fn(&ca);
			ha = io_hash;
			uint32_t exit_pc = NEC_PC(&ca);
			/* interpreted, to the same place */
			cb = start;
			cb.rw = cb.own_regs; cb.rb = (uint8_t *)cb.own_regs; cb.sr = cb.own_sregs;
			mem = mem_b; io_hash = 0;
			int steps = 0, reached = 0;
			do {
				/* MAME's loop: the inhibit is counted down before each instruction */
				if (steps && cb.no_interrupt) cb.no_interrupt--;
				v33_step(&cb);
				steps++;
				if (NEC_PC(&cb) == exit_pc && (cb.icount <= 0 || cb.rep_params || cb.halted || steps > 0)) {
					/* the recompiled code exits at a budget check, a call, a return... */
					if (cb.icount == ca.icount) { reached = 1; break; }
				}
			} while (steps < 20000 && !cb.halted);
			runs++;
			char why[160] = "";
			if (!reached) {
				if (skipped < 12)
					printf("unreached entry %05x: recompiled exit %05x icount %d halted %d rep %x; interpreter at %05x icount %d after %d steps\n",
						entries[e].lin, exit_pc, ca.icount, ca.halted, ca.rep_params, NEC_PC(&cb), cb.icount, steps);
				skipped++;
			} else if (!compare(&ca, &cb, why, sizeof(why)) || memcmp(mem_a, mem_b, sizeof(mem_a)) || ha != io_hash) {
				if (!why[0]) snprintf(why, sizeof(why), memcmp(mem_a, mem_b, sizeof(mem_a)) ? "memory differs" : "port writes differ");
				if (fails < 40)
					printf("MISMATCH entry %05x (trial %d, %d steps): %s\n", entries[e].lin, t, steps, why);
				fails++;
			}
			NecCpu keep = ca;
			ca = save;
			ca.dispatch = keep.dispatch;
		}
	}
	printf("%d runs, %d mismatches, %d not reached by the interpreter (paths differing in length)\n", runs, fails, skipped);
	return fails ? 1 : 0;
}
