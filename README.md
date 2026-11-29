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

Run `build/bin/hook.exe`. On start it looks for `hook.zip` where people keep it
(the path remembered last time, beside the program, `rom/` or `roms/` there, and
your Downloads, Desktop and Documents). If it finds none, a welcome screen opens
and **the file browser pops up by itself**, as in SOR2 New Era: pick `hook.zip`,
or any file in a folder of its unzipped ROMs. Dropping the zip on the window
works too. The choice is remembered (`rom =` in `hook.ini`); `--rom PATH` uses
that path and nothing else.

## Playing

| | Player 1 keys | Player 2 keys | Gamepad |
|---|---|---|---|
| Move | arrows | I J K L | d-pad / left stick |
| Attack | Z | U | A (or X) |
| Jump | X | O | B |
| Special (Plus games with New Moves: Attack + Jump at once) | C | P | Y or a shoulder button |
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
| F2 | hit boxes on / off |
| 9 | service coin |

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
- **High scores page** on the title screen: the three best of each of the
  five characters, for the arcade game and for Plus (which keeps its own, in
  `hook_plus.hi`).

### Training, and what can be shown over the game

TRAINING on the title screen starts a game in which your health, your lives
and the stage's clock are held (each can be let go in the pause menu's
Training page). The same page has *Untouchable* (the enemies' hits pass
through you) and *Training Dummies* (the enemies cannot be beaten, so you can
practise on the same ones as long as you like, and the stage waits). No
scores are kept and no replay is recorded. Save states, rewind, pause and
one-frame stepping work as in any game.

In any game, online ones too, the pause menu's *Training & Display* page
shows over the picture (they only show: nothing in the game is changed):

- **Hit boxes** (also F2): blue where a player can be hit, green where an
  enemy can, red what is hitting; the flat boxes are their footprints on the
  floor (the game tests across, depth and height).
- **Enemy health** as a number over each head.
- **Inputs**: each player's stick and buttons as the game read them.
- **State names**: the game's own name for what each one is doing
  (`P1_MOV`, `T1_SIT`...).

### Plus

PLAY offers the arcade game as it was, or **Plus**: the same game with its
rules changed. Plus never alters the translated program: it works on a
private copy of the program ROM's tables and scripts (made from your ROM set
when the game starts) and on the game's memory between frames, the same way
on every machine, so Plus games rewind, save, play back as replays and play
online like arcade ones. Its options (PLUS OPTIONS; the host's apply online):

| Option | |
|---|---|
| Game Speed | normal, or turbo: 9, 5 or 3 frames of the game to every 8, 4 or 2 of the display (+12%, +25%, +50%). The music and the effects keep their own tempo and pitch: the sound board's clock is slowed against the game's by as much as the game is quickened |
| Enemy Health | 100%, 150%, 200%, 300% |
| Enemy Damage | what their hits take: 100%, 150%, 200% |
| Enemy Haste | how soon they decide on their next move: normal, quick, relentless |
| Player Power | what your hits take: 100%, 125%, 150%, 75% |
| New Moves | Plus plays in the manner of Streets of Rage 2: Attack, Jump, and **Special**, which is Attack + Jump together (the third button is only a shortcut for the two). The game's combo is as it always was. What is added: **three routes out of the combo**, each of three hits, chosen by how the stick is held as you press Attack at the combo's last hit before its ending (tapping or mashing) and at each hit after. **Forward, the rush**: a hop and a kick, a blow down from above, and the **launcher**, which throws who it hits across the screen (as if a player had picked them up and thrown them), knocking over whoever is in the way. **Up, the air**: a rising blow that takes them up with you, blows in the air that keep them there, and one that drives them down into the floor. **Down, the ground**: a sweep that takes their feet away, a blow on them where they lie, and one that lifts them off the floor again. The routes link: change the way the stick is held between hits and the chain goes on with the first hit of a route it has not been through yet (rush, then ground, then air is eleven hits after the combo's three); once in the air it is the air route to its end. Who is put in the air or on the floor this way can be fought there, by these hits and by the game's own (in the arcade game one thrown or floored cannot be touched): ten hits at the most, then they fall and nothing reaches them until they are on their feet. These hits can also strike an enemy still reeling from the one before (the game's own cannot), and catch one the combo has already knocked into the air, so the chain holds. Each character has its own nine: Peter Pan's dagger, Rufio's two blades, Ace's mace, Pockets's feet, and all of Thudbutt. **Special** is the game's Special Attack as ever: it takes 9 of the 50 health when it hits, never the last 3, and cannot be begun at 3 or under. **Forward + Special** is the roll, the move a player comes back into the game with (it launches too), at the same price and by the same rule, standing or as any hit lands. **The super bar**, under each player's health bar, builds as hits land (twice as fast when health is low); with it full, **holding Special** (a tap is the ordinary move) makes the Special Attack the **EX Special Attack** and spends the bar: everyone on the screen is thrown outward and loses 24 of health (a Special Attack's blow takes 4 to 10, by the character), your hits land three times as hard while it lasts, and whoever that finishes is thrown and done for as they land; and there is more of whatever the character's move brings on (a swarm of Thudbutt's beavers, Rufio's cart trailing fire, and so on: these extras are drawn over the picture; the blows are Plus's). A press a moment early is remembered and comes out when the hit lands. The new hits are made when the game starts from each character's own pictures (some forty of each one's poses). Each hit is staged as a fighting game stages one: drawn back, the blow with its path drawn the way the game draws its own, the blow held (eight frames or more before the next may begin, so a chain goes at the pace of the game's own combo), and back; a figure that goes up or comes down does it along a curve in small steps, over a shadow on the floor, and put in sprite tiles the game leaves empty; their boxes go into free program ROM, and their scripts into a copy of the players' script segment that the board reads at C0000, where the real one has no room (`ports/sdl2/plus_art.c`) |
| New and Updated Levels | on: the stages are longer. Stages 2 to 5 have a scene or two with a stretch of their own map let in again where it repeats (the palisade and the forest, the ship's deck, the beach, the long corridor of the ship: 1024 dots each, so those stages are about half as long again), with the scene's own enemies coming again and two new fights. Stage 6 is as it was. The first stage is twice as long. The pirate town's street has a second ship pulled up on the wharf (the first one's hull seen in a mirror and painted blue under a sand-coloured awning, with a new name board: NO CLOCKS, for the Captain who cannot bear their ticking), and the tavern has more of its long room before the bar. Each has two new fights where the screen stops until they are won, and winning one gives time back. |
| Stages | the game's, or the boss rush: of each stage only its last scene, where its boss waits, with the pirates on the way at a quarter of their health and the bosses at half as much again |

How the game's memory, scripts and tables were worked out is written at the
top of `ports/sdl2/game.c` and `ports/sdl2/plus.c`.
- **Crash log**: `hook_crash.txt` with the native stack and both CPUs' state.

**How the longer levels are made.** Nothing of the program's code changes, and no art is in this repository. A
scene's layout is data the game reads: who arrives at which scroll position, where the screen stops, how many
enemies at a time, and the map itself, a row of columns of 4 x 4-tile blocks read through pointers the game keeps in
its memory. Plus writes longer lists into free space of its private copy of the program and steers the map pointers
before each frame (from the scroll position alone, so replays, loaded states and online rollback agree). The new
stretch is put together at run time from your ROM's own tiles: columns as they are, mirrored, or in other colours (a
palette swap into colour sets the scene leaves unused, made each frame from the scene's own so that they fade with
it), plus one board lettered over existing plank tiles. It is made for the World set (`hook`); with another set the
option does nothing. Checked by scripted runs only (a player that walks the stage and fights, `sweep` in the demo
scripts): every stage plays through to its boss and on to the next, the tavern's wall breaks when it is hit, and two
runs give identical memory. Recordings of those runs were made for looking over each stage by eye. A stretch is a multiple of 16 columns, the width of video memory: the game draws a few
things (that wall as it breaks) straight into it at a fixed place.

### Colors

**Colors** on the main menu is a colour editor. Each of the five characters is drawn with fifteen colours;
a *colour set* is another fifteen for it. There are the game's own, six made of them when your ROM set is loaded
(Crimson, Royal, Emerald, Gold, Violet, Shadow: the arcade game has no second set of its own, since it never lets
two players take the same character), and up to eight of your own for each character. To make one, choose a set to
start from and **Make My Own From These**; then pick a part (it winks white on the pictures, so you can see what it
is the colour of) and set its red, green and blue as the arcade board counts them (0 to 31), or turn the hue, the
brightness or the saturation of the whole set at once (of everything, or of the clothes only: skin, hair and
leather left alone). Give it a name. Your sets are kept in `colors.cfg` beside the program.

In a game, the colours come after the character: on the game's own select screen (at the start, or joining a game
going on), the button that takes your character opens **its colours** over its card. Left and right go through them,
the button takes them, jump goes back to the characters. No two players can be in the same colours of the same
character. What you took last time comes up first.

The colours are put on by the port, not by the game: once a frame is drawn, the dots that came from a player's own
sixteen palette entries are given the set's colours instead, following the game's own flashes and fades. Nothing of
the game's memory is touched, so they are there in every mode (arcade, Plus, training, online, replays) and a game
played in them is the same game. The choice sits between your controls and the game, which only sees the button come
a little later. Online, each player's colours are told to the others beside the game (late or lost, nothing but the
look changes); a replay keeps who wore what and when.

## The launcher

The program opens on a title screen with arcade-style menus: PLAY (arcade or
Plus), PLAY ONLINE, TRAINING, HIGH SCORES, REPLAYS, SETTINGS (where the ROM
set is chosen: a file dialog, or drop the zip anywhere on the window), QUIT. Keyboard, game pad (D-pad or left stick, held
directions repeat) and mouse all work. Esc in a game, or Start+Back on a pad,
opens the in-game menu (the game pauses; online it can't). The game itself
does not run until it is started.

The title arrives as the game's own map of Neverland, browned like an old
treasure map: Captain Hook's arm swings in and his hook slashes it twice and
stabs it in time with the music; the cuts catch fire, and the map tears and
burns away to the menu while the hook settles in the corner (any key skips
it). The title screen's pictures and music come from **your** ROM set, at run time,
the first time the menu opens (about half a minute in the background), and are
kept beside the program in `art_cache.bin` and `title_music_cache.bin`:

- the backdrop goes round a drawn, pixel-art Neverland night and the game's
  own stages (its board renders the attract mode with only some video layers
  on: no score bar, nobody in them), with the game's logo (its ragged edges
  torn and singed to sit on them) and Captain Hook's hook from the title;
- with the title theme (below), the stage 1 boss's chickens now and then run across the menus (the first
  flies past the logo as the title comes up), clucking; sometimes one stops,
  hops up and crows. Their voices are the samples the boss tune plays;
- the music is an original pirate jig made for this port. There is also a
  title theme written for this port, not offered in the settings for now (it
  is to be unlocked; with it, chickens run past the menus): inspired by the stage 1
  boss tune (the Butcher and his chickens) and played by the game's own sound
  chips with the game's own instruments. The notes are in
  `ports/sdl2/theme.c`: a fanfare the chickens answer, a heroic theme in G
  minor over the boss tune's walking bass riff, a bridge in the boss tune's
  manner (a plucked lead trading bars with the chickens), and the theme again
  in harmony. The sounds come from the ROM set: the board's sound CPU plays a
  few seconds of three tunes unheard while its writes to the YM2151 are taken
  down, and the instruments are read out of that (the title tune's brass and
  strings, the boss tune's bass and plucked lead, the select tune's hi-hats);
  the drums, timpani and chickens are samples the GA20 plays. A YM2151 (ymfm)
  and a GA20 of its own then play the piece. The music can also be turned off.

None of the game's pictures or music is in the repository or in the program.
An `assets/title.png` or `assets/music.ogg` of your own replaces the backdrop
or the music. Debugging: `--music-wav` (the jig), `--title-wav FILE` (the
title theme; `HOOK_TITLE_SOLO=mask` for some of its parts only), `--title-video
FILE.mkv SECONDS` (the title screen recorded with its sound, frame by frame;
`HOOK_VIDEO_CHICKENS=seconds` sends a crowing flock that often), `--jukebox-wav
FILE SECONDS TUNE`, `--chip-dump FILE SECONDS TUNE` (a tune's chip writes as
text), `--log-sound`, `--sprites FRAME DIR`, `--layers MASK`, `--dsw HEX`.

### Which ROM set you have, in words

The launcher names the set you loaded two ways:

```
ROM SET: HOOK (WORLD)  [HOOK]          <- the title, and MAME's short name
CHECK WORDS: PLANK SILVER SILVER       <- to read out to a friend
ID E39F-1C67 - VERIFIED                <- a checksum of all 15 ROMs
```

Two players have the same set exactly when their check words match, so friends
can compare over voice chat before trying to connect. A file that isn't a usable
set gets a plain explanation instead of a CRC: *"hooku.zip holds Hook (US)
(MAME's 'hooku'). This version plays Hook (World)..."*, *"...is missing 2 of
Hook's 15 ROMs (hook_-sh0-.ic27, hook_-c2-.ic2)..."*, *"...has no Hook ROMs in
it (another game?)"*.

## Online play

Up to four players (the cabinet setting: 2 or 4, the host chooses), with
rollback netcode, **no server and no accounts**:

1. One player chooses PLAY ONLINE → HOST A GAME and gets a **game code** like
   `K7QX2-M4RT9-VW3PZ` (C copies it). The code holds the host's public address
   and port, found with STUN. The router is asked to open a port by itself:
   by UPnP (searched for on the adapter the internet is reached by, for every
   kind of gateway device, every answer tried; if it will not give the game's
   port it is asked for a few others) and, failing that, by NAT-PMP. The lobby
   says plainly what came of it, and what was tried. It also tells apart the
   two cases no code can get round: a provider that shares one address among
   many customers, and a router that gives every connection a different port
   (a strict NAT); then a friend should host.
2. Friends choose JOIN WITH A GAME CODE and paste it (Ctrl+V). The same code
   also finds the host on the same LAN (by broadcast). An address
   (`192.168.1.5`) works too.
   **HOST PORT** on the Play Online page chooses the port to host on: left and
   right go through ones a router may already let through (Xbox Live 3074,
   Steam 27015, Terraria and Unreal 7777, Minecraft 25565, PlayStation 3478,
   EA 3659, Battle.net 6112, and a high one), Enter types any other. If Windows
   asks about the firewall the first time you host, choose Allow.
3. **If a friend can't connect** (the router didn't open the port), the joiner's
   screen shows a **join-back code** after a few seconds. The host picks ADD A
   FRIEND'S JOIN-BACK CODE and types it: both sides then send to each other at
   once, which opens a direct path through most home routers (UDP hole
   punching) — no port forwarding.
4. The lobby lists the players and the host's ROM check words (green when they
   match yours). A joiner with a different set is refused with both sets named:
   *"YOUR ROM SETS DIFFER. HOST: HOOK (WORLD) - PLANK SILVER SILVER. YOU: ..."*.
5. The host sets the cabinet and the game settings and starts. Everyone's board
   resets with the host's DIP switches; high scores aren't restored online, so
   all boards start the same.

How it plays: every peer runs the same deterministic board. Inputs are sent
with a small delay (INPUT DELAY: 1 to 4 frames, or **Auto**, which picks it from
the worst ping in the lobby when the game starts: about the time the others'
controls take to arrive, one more with three or four players); when a remote
input arrives late, the game rolls back to that frame (a save state per frame)
and runs forward with the real input. The frames run again are not drawn
(drawing is two thirds of a frame's work, and nobody sees them), so a
correction costs about a third of what it did. The host relays inputs, so
joiners only talk to the host. Every 120 frames the peers compare a checksum of a confirmed state
and report a desync rather than play on apart. Save states, rewind, pause and
fast forward are off during online games; the menu doesn't pause.

Tested with `net_test` (several complete boards in one process over real
sockets, at real speed): 2 and 4 players, up to 250 ms latency and 10% packet
loss, by the arcade rules and by Plus's (new moves on, with and without turbo:
the `netplay_plus` test); all checksums agree; and the hole-punch path. It
prints how long each peer's tick took: with two players the worst was under
11 ms of the frame's 16.7, with no stalls. Four players on a bad line (150 ms,
8% loss) did stall now and then (about 40 frames in 3000): raise the input
delay there. Not yet tried between two machines over the internet. Settings:
`[online]` in `hook.ini` (`name`, `net_port` — 7845 by default, `net_delay` —
0 is Auto).

Privacy: hosting asks a public STUN server (Google's or Cloudflare's) for your
public address, and the game code contains that address; share codes only with
people you'd give your IP address to.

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
- `net_test hook.zip [players] [frames] [latency_ms] [loss_%]` plays an online
  game between complete boards in one process; `net_test hook.zip selftest N`
  checks that a board loading its own states matches one that never does;
  `net_test hook.zip punch` checks joining through a join-back code.
- With `-DHOOK_ROM=C:\path\to\hook.zip`, `ctest` runs the differential test, a
  headless boot, the rollback self-test and the netplay tests.
- `hook.exe --interp` runs everything in the interpreter, for comparison.

## Layout

```
tools/            recompiler (necrecomp/), ROM set identity, input scripts, MAME scripts
runtime/cpu/      V33/V35 semantics, interpreter, dispatcher
runtime/m92/      the board: memory, PIC, video, sound
runtime/rom/      ROM set loader (zip, matched by CRC32)
ports/sdl2/       the Windows/SDL2 frontend (launcher.c: the screens before the game)
ports/sdl2/net/   online play: UDP, STUN/UPnP, game codes, lobby, rollback
seeds/            extra entry points found at run time (addresses only)
tests/            differential CPU test, netplay and rollback tests
third_party/ymfm  YM2151 core (BSD-3-Clause)
```

Packaging: `tools/make_release.ps1` after a Release build writes
`dist/Hook-<version>-win64.zip` (the program, SDL2.dll, a player README and the
notices). The executable contains the program translated from the ROM set it
was built from; whether it may be distributed is for you to decide.

See `NOTICES.md` for the third-party code this builds on (MAME's NEC core and
M92 driver, ymfm, SDL2).
