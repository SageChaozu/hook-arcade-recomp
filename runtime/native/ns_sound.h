/* ns_sound.h - layer 2: Hook's sound driver as native code.
 *
 * The sound board's CPU (a V35) runs Irem's sound driver ("Rev 3.45 M92"): it takes one-byte
 * commands from the main CPU, runs tunes and effects as a list of tasks on the YM2151's timer, and
 * plays them on the YM2151 and the GA20. This is that driver written in C. It keeps its state where
 * the V35's program kept it (the board's 16 KB of sound RAM, laid out the same), reads the tunes,
 * effects, instruments and tables from the sound ROM at run time, and writes the chips' registers
 * as the program does, so it sounds the same; the board's RAM and the native driver's can be
 * compared byte for byte (M92Sound.twin).
 *
 * What it does not copy is the CPU's timing: a tick's work happens at the instant the timer fires,
 * where the V35 spreads it over the few hundred microseconds the program takes.
 */
#ifndef HOOK_NS_SOUND_H
#define HOOK_NS_SOUND_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct M92Sound;

/* the V35 program is the driver this knows (World's and the US version's; not yet Japan's) */
int ns_supported(const uint8_t *sound_rom);

/* the board's sound CPU, time since its reset (attoseconds): when its program has set the YM2151's
 * timer going, and when it answers the main CPU (its one message, 0, the end of its start-up) */
#define NS_BOOT_TIMER_ATTOS 3436190949837271LL
#define NS_BOOT_ANSWER_ATTOS 3451695713710891LL

/* the program's start-up: RAM, task lists, YM2151 registers and timer (at NS_BOOT_TIMER_ATTOS) */
void ns_boot(struct M92Sound *s);
/* its end: the answer to the main CPU (at NS_BOOT_ANSWER_ATTOS) */
void ns_boot_answer(struct M92Sound *s, int latch_seen);
/* the sound latch's interrupt: a command in */
void ns_command(struct M92Sound *s, uint8_t command);
/* the YM2151's interrupt, at the time the board's program takes it (NS_IRQ_LATENCY after the timer): a timer
 * tick, or (busy: the last tick's work still running) only counted. Returns when the work ends */
#define NS_IRQ_LATENCY_ATTOS 36700000000000LL
#define NS_TIMER_SLIP_ATTOS 1028000000000LL   /* 1.03 us: the board's ticks come every 4006.01 us, not 4004.98 */
int64_t ns_timer_irq(struct M92Sound *s, int busy);
/* the board's V35 after its start-up, idle in its main loop (so the board can take over) */
void ns_seed_v35(struct M92Sound *s);
/* the V35 is idle in its main loop, no interrupt being served (the native driver can take over) */
int ns_v35_idle(struct M92Sound *s);

/* the driver's RAM, for readers (sound RAM offsets) */
#define NS_TUNE_ACTIVE 0x00a     /* slot 0's byte 0x0a: the tune playing (its command number), 0 none */
#define NS_MUSIC_STATE 0x040     /* the music task's state: 1 idle, 8 starting, 9 playing, 10 ending */

#ifdef __cplusplus
}
#endif
#endif
