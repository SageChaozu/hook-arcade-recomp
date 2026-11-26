# Hook Recompiled

A native Windows port of **Hook** (Irem, 1992, the M92 arcade board), made by
translating the arcade program into C ahead of time: a *static recompilation*.
The game's own code runs as compiled C on a model of the board, with an SDL2
window, sound, controllers and the conveniences of a PC port.

You need your own ROM set: MAME's `hook` (World). No ROMs, and nothing made
from them, are part of this repository.

**Status: playable, verified against MAME.** Both CPUs' programs translate to C
(44,700 main-CPU and 1,500 sound-CPU instructions, found statically); the attract
mode and scripted gameplay run with **no instruction left to the fallback
interpreter**, and the picture is **pixel-identical to MAME 0.289** at every
frame checked (attract mode to frame 9,000; scripted one- and two-player games
of four and five minutes, inputs fed identically to both). Every entry point of
the recompiled code is also checked against the interpreter from random
states (26,722 runs, no differences).

## How it works

The M92 board has two CPUs, neither a 68000: an **NEC V33** (an x86-like
16-bit CPU, 9 MHz) runs the game, and an **NEC V35** with Irem's opcode
encryption (7.16 MHz) runs the sound program, driving a **YM2151** and the
**Irem GA20** PCM chip.

| Part | Where | What it does |
|---|---|---|
| Recompiler | `tools/necrecomp/` | Decodes V33/V35 code exactly as MAME's core fetches it (decrypting the V35's opcodes), finds code by recursive traversal from the reset and interrupt vectors, recovers jump tables (`ps:[reg+table]` and the sound driver's table-dispatch helper), groups blocks into C functions and emits C |
| Driver | `tools/recompile.py` | Builds both programs from your ROM set into `src/main/` and `src/sound/` |
| CPU core | `runtime/cpu/` | The V33/V35 semantics as shared C helpers (`nec_ops.h`): MAME's lazy flags, its cycle tables and prefetch model, REP loops that yield when the time slice ends. The same helpers back a small interpreter (`nec_interp.inc`) used for anything not translated |
| Board | `runtime/m92/` | Memory/port maps, the 8259 interrupt controller, sound latches, the GA21/GA22 video (3 playfields, rowscroll, priority groups, sprites, palette DMA), the V35's peripherals, YM2151 (ymfm) and GA20, scheduled like MAME (attosecond time, slices between timer events) |
| Port | `ports/sdl2/` | The window, input, audio, menu, save states, rewind |

The generated C looks like this (one C function per routine, labels at
branch targets, one block per instruction):

```c
	/* 0040b: ff 1e 00 00 */                     /* call far [0000] */
	{
		nec_insn_begin(cpu);
		uint16_t eo = (uint16_t)(0x0000);
		uint32_t ea = SEGBASE(DS0) + eo;
		uint32_t t = RD16(ea);
		uint16_t t1 = S(PS);
		S(PS) = RD16((ea - eo) + (uint16_t)(eo + 2));
		nec_push(cpu, t1); nec_push(cpu, IPOF2(0x0040f, t1)); cpu->ip = (uint16_t)t; CHANGE_PC;
		CLK(26);
		nec_insn_end(cpu, 4);
		return;
	}
```

Control between functions goes through a dispatcher keyed by linear address,
so calls, returns, computed jumps and the game's task switching all work
without a native call stack. Code reached only through computed jumps (the
game's task scheduler calls through RAM) is found by heuristics that look for
far pointers the code builds (an offset stored next to the code segment's
value, as a task is started) and for routines that follow other routines; a
wrong guess only adds C, since an address's translation is right whenever the
CPU does reach it. Statically this finds 7,655 of the 7,657 entry points that
play found at run time. Anything still missed runs in the interpreter and is
logged to `coverage_main.txt` / `coverage_sound.txt`; `--import-coverage`
turns those into seeds (`seeds/*.txt`, addresses only) for the next
translation.

## Building (Windows 11)

Requirements: Python 3.10+, CMake 3.20+, Visual Studio 2022 or newer (C/C++),
and SDL2's development package.

```powershell
# SDL2: the official VC development package, unpacked as build/downloads/sdl2
#   https://github.com/libsdl-org/SDL/releases  (SDL2-devel-2.32.x-VC.zip)

python tools/recompile.py --rom C:\path\to\hook.zip     # writes src/main, src/sound
cmake -S . -B build/msvc
cmake --build build/msvc --config Release               # build/bin/hook.exe
```

Run `build/bin/hook.exe`. On the first run, drop `hook.zip` on the window (it is
copied beside the program), or pass `--rom PATH`, or set `rom =` in `hook.ini`.

## Playing

| | Player 1 keys | Player 2 keys | Gamepad |
|---|---|---|---|
| Move | arrows | I J K L | d-pad / left stick |
| Attack | Z | U | A (or X) |
| Jump | X | O | B (or Y) |
| Start / coin | 1 / 5 | 2 / 6 | Start / Back |

Players 3 and 4 have keypad and number keys by default; up to four
controllers are assigned in the order they're connected. All keys can be
rebound in the menu (CONTROLS).

| Hotkey | |
|---|---|
| Esc (or the pad's Guide button) | menu: states, video, audio, game settings (DIP switches), controls, reset |
| F5 / F7 / F6 | save state / load state / next slot (10 slots, Shift+F6 previous) |
| Tab (hold) | fast forward |
| Backspace (hold) | rewind (10 seconds by default) |
| P or F1 / F8 | pause / one frame |
| F3 | reset |
| F11 or Alt+Enter | fullscreen |
| F12 | screenshot (`screenshots/`) |
| F4 | frame rate |
| F2 (hold at boot) / 9 | the board's test mode / service coin |

Settings (`hook.ini`, written on exit): window scale, fullscreen, integer
scaling, smoothing, scanlines, volume, audio latency, the DIP switches (lives,
difficulty, demo sounds, 2/4-player cabinet, coinage, free play), autofire.

- **High scores kept**: the game's five "BEST 3 PLAYERS" tables (work RAM
  EA6AD) are saved to `hook.hi` and put back after boot, as MAME's hiscore
  plugin does.
- **Replays**: every game is recorded from the reset (inputs as they change,
  the DIP switches and high score tables it started with; rewinding trims the
  recording, loading a state ends it). REPLAYS in the menu saves the current
  game to `replays/` or plays one back, frame for frame.
- **Save states** (10 slots) and **rewind** (a ring of states, 10 s default).
- **Crash log**: `hook_crash.txt` with the native stack and both CPUs' state.

## Checking it

- `build/bin/cpu_diff.exe hook.zip [trials]` — every entry of every recompiled
  function, from random register/memory states, against the interpreter:
  registers, lazy flags, cycle count, prefetch queue, memory and port writes.
- `hook_console.exe --headless --frames N [--inputs script.txt]
  [--dump-frames a-b --dump-dir DIR] [--wav out.wav]` runs without a window,
  writing frames and the audio.
- `python tools/lockstep.py --mame C:\path\to\mame.exe [--seconds 300 --seed 7
  --players 2 --every 1800]` plays the same generated input script in MAME
  (`tools/mame/inputs.lua`) and in the port, and compares the pictures
  (MAME numbers frames from 0: its frame N is the port's N+1).
- `hook_console.exe --headless ... --record` saves the run as a replay;
  `--play-replay NAME` plays one (both used to check replays are exact).
- With `-DHOOK_ROM=C:\path\to\hook.zip`, `ctest` runs the differential test and
  a headless boot.
- `hook.exe --interp` runs everything in the interpreter, for comparison.

## Layout

```
tools/            recompiler (necrecomp/), ROM set identity, input scripts, MAME scripts
runtime/cpu/      V33/V35 semantics, interpreter, dispatcher
runtime/m92/      the board: memory, PIC, video, sound
runtime/rom/      ROM set loader (zip, matched by CRC32)
ports/sdl2/       the Windows/SDL2 frontend
seeds/            extra entry points found at run time (addresses only)
tests/            differential CPU test
third_party/ymfm  YM2151 core (BSD-3-Clause)
```

Packaging: `tools/make_release.ps1` after a Release build writes
`dist/Hook-<version>-win64.zip` (the program, SDL2.dll, a player README and the
notices). The executable contains the program translated from the ROM set it
was built from; whether it may be distributed is for you to decide.

See `NOTICES.md` for the third-party code this builds on (MAME's NEC core and
M92 driver, ymfm, SDL2).
