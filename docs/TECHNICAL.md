# Hook Recompiled: technical notes

How the port works and how it is checked. Players do not need any of this: see the [README](../README.md).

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
| Driver | `tools/recompile.py` | Builds both programs from your ROM set into `src/main/` and `src/sound/` (US: `src/mainu/`; Japan: `src/mainj/` and `src/soundj/`) |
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

## Plus mode internals

PLAY offers the arcade game as it was, or **Plus**: the same game with its
rules changed. Plus never alters the translated program: it works on a
private copy of the program ROM's tables and scripts (made from your ROM set
when the game starts) and on the game's memory between frames, the same way
on every machine, so Plus games rewind, save, play back as replays and play
online like arcade ones. Its options (PLUS OPTIONS; the host's apply online):

The New Moves option in full:  Plus plays in the manner of Streets of Rage 2: Attack, Jump, and **Special**, which is Attack + Jump together (the third button is only a shortcut for the two). The game's combo is as it always was. What is added: **three routes out of the combo**, each of three hits, chosen by how the stick is held as you press Attack at the combo's last hit before its ending (tapping or mashing) and at each hit after. **Forward, the rush**: a hop and a kick, a blow down from above, and the **launcher**, which throws who it hits across the screen (as if a player had picked them up and thrown them), knocking over whoever is in the way. **Up, the air**: a rising blow that takes them up with you, blows in the air that keep them there, and one that drives them down into the floor. **Down, the ground**: a sweep that takes their feet away, a blow on them where they lie, and one that lifts them off the floor again. The routes link: change the way the stick is held between hits and the chain goes on with the first hit of a route it has not been through yet (rush, then ground, then air is eleven hits after the combo's three); once in the air it is the air route to its end. Who is put in the air or on the floor this way can be fought there, by these hits and by the game's own (in the arcade game one thrown or floored cannot be touched): ten hits at the most, then they fall and nothing reaches them until they are on their feet. These hits can also strike an enemy still reeling from the one before (the game's own cannot), and catch one the combo has already knocked into the air, so the chain holds. Each character has its own nine: Peter Pan's dagger, Rufio's two blades, Ace's mace, Pockets's feet, and all of Thudbutt. **Special** is the game's Special Attack as ever: it takes 9 of the 50 health when it hits, never the last 3, and cannot be begun at 3 or under. **Forward + Special** is the roll, the move a player comes back into the game with (it launches too), at the same price and by the same rule, standing or as any hit lands. **The super bar**, under each player's health bar, builds as hits land (twice as fast when health is low); with it full, **holding Special** (a tap is the ordinary move) makes the Special Attack the **EX Special Attack** and spends the bar: everyone on the screen is thrown outward and loses 24 of health (a Special Attack's blow takes 4 to 10, by the character), your hits land three times as hard while it lasts, and whoever that finishes is thrown and done for as they land; and there is more of whatever the character's move brings on (a swarm of Thudbutt's beavers, Rufio's cart trailing fire, and so on: these extras are drawn over the picture; the blows are Plus's). A press a moment early is remembered and comes out when the hit lands. The new hits are made when the game starts from each character's own pictures (some forty of each one's poses). Each hit is staged as a fighting game stages one: drawn back, the blow with its path drawn the way the game draws its own, the blow held (eight frames or more before the next may begin, so a chain goes at the pace of the game's own combo), and back; a figure that goes up or comes down does it along a curve in small steps, over a shadow on the floor, and put in sprite tiles the game leaves empty; their boxes go into free program ROM, and their scripts into a copy of the players' script segment that the board reads at C0000, where the real one has no room (`ports/sdl2/plus_art.c`)

How the game's memory, scripts and tables were worked out is written at the
top of `ports/sdl2/game.c` and `ports/sdl2/plus.c`.

**How the randomizer works.** Nothing of the program's code changes. Who comes in a scene is data the game reads:
a list of arrivals per scene (scroll position, side, depth, flags), each naming a 16-entry "who" table (one to four
players by four ranks) whose entries are spawn records: a script to start and the bytes it is handed. Each script
begins by setting the newcomer's kind (`FD 5A 00 kind`): 0-17 are the six pirate families (three strengths each),
18-26 pirates with entrances of their own, 27-36 the bosses, 65 the things to pick up. Plus writes new who tables
into free space of its private copy of the program and points arrivals at them: another family for each pirate
coming the ordinary way (only records the game itself uses for a pirate walking in from the screen's edge are
handed out), so a group's size, place and timing stay the game's. The choices come from the seed through a hash
of (seed, what is being decided, scene, arrival), so turning one part off leaves the others as they were. Kinds are
recognised by what the scripts say, not by address, so the same works on the World, US and Japanese sets, whose
lists differ. The seed travels in the rules (35 bits; `PlusRules.seed`), so
replays and online games agree. Checked by scripted runs (`sweep` in the demo scripts plays the whole game): with
several seeds on each set every stage plays through (`HOOK_DEBUG_SCENES=1` prints each scene as it begins, and
who is about every 6000 frames; `HOOK_PLUS_DEBUG_SCENE=N` prints what the randomizer changed in scene N). What those
runs taught, and the randomizer keeps to: only pirates who walk in from the screen's edge on the floor are changed
(those dropped from a deck come by records made for it, and an ordinary pirate put there stands up on the deck for
ever); the strongest of the sixth family is never handed out (he waits where he arrives for the screen to move, and
off the screen that is a screen waiting on him); a thing to pick up is swapped only for another the same script
brings (the script is how it comes: lying about, out of a crate, in someone's hands).

## Practice

`practice.c`. A practice session is a Plus session (moves as chosen, everything else off) with its own hook into
the program copy (`plus_install_hook`). It writes one arrival list in free space of segment 5040, bringing the
dummy (kind 6, the robed pirate: one of the game's own spawn records for him, found by the `FD 5A 00 kind` scripts
as the randomizer does), and points all 16 scenes at it. Then it plays the attract screen, character select and map
headless (the map's scene is poked at RAM 2E), walks right until the dummy has arrived, and puts the two in place.
A save state of that moment is what **Reset Training** loads, and what the demo searches from. The screen is held
by the game's own scroll limits: scroll X is RAM 64, and the scroll routine (linear 0A635-0A6FE) never takes it past
RAM A5DA to the right or 7E to the left, the limits the game sets for a fight that must be won first. Both are set
to where practice began, every frame. The panels are drawn into the game's 320x240 picture by `practice_art.c` from
`practice_view()`, after the HUD, as the Plus super bar is.

**The dummy.** A pirate counts down to his next move at +47 and only stands meanwhile. Held from the moment he
arrives, he never walks, turns or attacks, but every hit reaction still plays (flinch, fall, throw, getting up).
The robed pirate is the one that stands cleanly (the first sort crouches now and then while waiting) and can be
thrown (the fourth can't). Bosses ignore +47. Pointing an enemy's decision table (+44) at an empty one stops
their choices, but leaves them repeating their last script, an attack included, so that was dropped along with
bosses and mobs. A dummy who has lain or stood 150 frames unhit (the hit serial at +58 unchanged) out of reach or
off the screen (which shows x 96 to 416) is put back in front of the player.

**Combos** are steps of keys (the stick relative to facing, A, J; `~` holds) and the state names that show the step
landed (the player's state name at +0A, `*` matches any). The attack serial at +54 changes with every attack, so the
same move twice counts twice. The judge (`jfeed`) follows the player's presses and moves frame by frame and confirms
hits on the dummy, as modern fighting games do, without changing the game. Each step is timed from the one before.
A plain-blow step ("A") begins when a new move that is one of the chain's blows (SUB1-3, LEN1-2) begins (the state
name changes) within 4 frames of a press of A with the stick at rest. Every other step (a special, a route move, a
roll, the EX Special Attack) begins only when its named move comes out, so pressing A+J when the Special doesn't
come out doesn't count. A and J pressed up to 2 frames apart count as one press. The step's named move counts
however it came: by a game-buffered press, or by a serial change for the
same move twice. A serial change alone is never credited to a press, because some moves (Plus's AIR 2) swing twice
by themselves. So Pockets' second jab pressed a little late (SUB2 rather than the chain's LEN1) still counts. A hit
is the dummy's health (+6E) going down, which blows, specials, Plus moves and throws all do, or his last-hit serial
(+58) changing. Each hit belongs to the earliest step begun that hasn't connected. An attack step that hasn't
connected once the next step has run 3 frames (`JGRACE`), or once the player has rested 6 frames, is MISSED. The
dummy, held idle, never blocks, so a blow that does no harm is a miss. From the first hit, the dummy's hurt byte
(+1C: 0 standing at rest, FE reeling, FF in the air or down, 2 landing or lying) must not be 0 on the floor for 2
frames before the last hit lands; if it is, the next step was TOO LATE, as is too long doing nothing. A press that
begins another move is judged 2 frames later (the second button of a pair may still be coming). If it begins the
first step's move, it starts a new try; otherwise it is the WRONG BUTTON, except for the Special Attack that begins
an EX Special Attack. Moves that follow on with no press of their own are ignored. The combo lands when its last step
connects. Measured with `HOOK_PRACTICE_WINDOW=1`: every press of every preset can come at least 8 frames late or
early relative to the one before (most 14 to 23), and holding buttons 5 frames still lands. A press earlier than the
game accepts is simply not taken, since the game has no input buffer for it. Combo into a Toss was removed: after
blows, the game throws only on the one frame the dummy comes free. A landed combo sends the sound board command 0x30
(the game's coin chime) through `m92_sound_command`. Practice has no timer: after every frame `hide_timer` clears
the top playfield's tile row at screen rows 225-232, which holds only the TIME label and bar (CREDIT is on the row
below), and the bamboo band on the playfield behind shows through.
The **demo** finds its own timing with the same judge. From the saved state it tries each step at successive frame
offsets, running the game headless and loading states (the judge's state is copied with each save), until the step
is begun and the step before has connected, or for the last step until the combo lands. It then plays the inputs it
found, after a 3-2-1 countdown at the starting positions with no input (the snapshot is reloaded when the count
ends). The dives in, and "Two Hits into a Special" for fighters whose Special comes too late, were removed: they
weren't real combos. A combo with an EX Special Attack step refills the super bar whenever no EX Special Attack is
running. **Recording** writes a step each time a move begins from a
press. A press is remembered until a move takes it, as the game itself buffers one, and a move that follows from the
last within a few frames, with no press of its own, renames that step. `--practice c,s,m` (fighter, scene, Plus moves) starts a session
headless. `HOOK_PRACTICE_VALIDATE=1` demos every combo and prints how far each got, and `HOOK_PRACTICE_DEMO=n`
plays one (with `HOOK_PRACTICE_RECTEST=1`, recording it too). `HOOK_PRACTICE_COMBO=n` selects combo n to try. `HOOK_PRACTICE_WINDOW=1`, with the validate switch, prints how
many frames early or late each press of each demo can come and the combo still land.

## Display aids

Hit boxes, enemy health, inputs and state names (`game.c` `game_draw_overlay`, `enemy_bar.c`) are drawn over the
finished picture and read the game's memory only, so each player chooses their own, online too. They show in every kind
of game: Arcade, Plus, Training, Practice, online and replays (`display_aids` in `main.c`). Only
while a stage is played: the root
task (E000A, letters swapped in pairs) is `STGE11`..`STGE64` or `STAGCL`, not `STARTE` (the map), `PSEL`, `SAIGO`
(the ending) or `DEMOG1` (the attract mode's game, which reports all four players in); the same on all three versions.
**Enemy health** is in the manner of Final Fight: an enemy remembers the kind of whoever hit it last at +0x57 (the
players' kinds are their characters, which no two share), so a fall in its health (+0x6e) is that player's hit. Its
face is as big as the HUD's portraits (10 dots, 12 with the frame): a 16-dot square about its head, shrunk by the pen
most of each part has (ties to the darker, keeping the outlines). The head is the first four rows at least 8 dots
wide near the line of its legs. The face it keeps is from its picture once it has stood 12 frames in a walking or
standing state (the game's own names: `T1FUT`, `T1_SIT`, `TK2`, `TEKI4`...), unhit and in steady colours; the others
of its kind in that stage have it from then on (kinds mean other enemies in another stage). Until then the best face
its pictures have given stands in, so every enemy has one; a face mostly near black (a hit's flash) is never taken.
A panel follows only the enemy that was hit, not the next to come into its place. Barrels, knives, rocks and the like
(`TK8`, `TK9`, `KNIFE`, `IWA`, `TORI`, `BOMATR`) have no panel. Enemies are watched once a frame the game runs
(`enemy_bar_tick`); frames played again online are not watched twice. The panel shows under that player's HUD
portrait (found where the game draws the health bar) for 300 frames.

## The colour editor

The colours are put on by the port, not by the game: once a frame is drawn, the dots that came from a player's own
sixteen palette entries are given the set's colours instead, following the game's own flashes and fades. Nothing of
the game's memory is touched, so they are there in every mode (arcade, Plus, training, online, replays) and a game
played in them is the same game. The choice sits between your controls and the game, which only sees the button come
a little later. Online, each player's colours are told to the others beside the game (late or lost, nothing but the
look changes); a replay keeps who wore what and when.

## The title screen's art and music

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

## High scores and replays

- **High scores kept**: the game's five "BEST 3 PLAYERS" tables (work RAM
  EA6AD) are saved to `hook.hi` and put back after boot, as MAME's hiscore
  plugin does.
- **Replays**: every game is recorded from the reset (inputs as they change,
  the DIP switches and high score tables it started with; rewinding trims the
  recording, loading a state ends it). REPLAYS in the menu saves the current
  game to `replays/` or plays one back, frame for frame.
- **Replays for MAME** (`mame_export.c`, Replays > Export for MAME, or
  `hook_console --export-mame NAME|all`): arcade replays only, to `replays/mame/`.
  - `NAME.inp`: MAME's input recording, version 3.0. A 64-byte header, then
    zlib: for each frame its start time (s32 seconds, s64 attoseconds; MAME
    checks it, and frame k starts at k x 16663201666320000 as), a u32 speed,
    and for each port in name order (COINS_DSW3, DSW, P1_P2, P3_P4) a u32
    default (the DIP switches are in it) and u32 pressed bits.
  - `NAME.lua`: an autoboot script that sets the DIP switches before the
    first frame, puts back the high score tables when the game has installed
    its own, and plays the inputs as `tools/mame/inputs.lua` does.
  - The port's inputs for its frame k (0-based) are MAME's frame k + 1.
    Checked in MAME 0.289: two-player and Japanese-set games, changed Lives
    switch, saved high scores; both files give pictures identical to the port's.

## Online play: how it works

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

## The three versions

World (`hook`), US (`hooku`) and Japan (`hookj`) differ in their main program (the US one in about 17 KB, mostly
text; the Japanese one is laid out anew) and, for Japan, the sound program; the graphics and samples are shared.

- **Translation.** Each version's programs are translated on their own (`recompile.py --set`, or from the zip's
  name). Each translation keeps the CRC32 of the program it was made from (`hook_<name>_rom_crc`), and
  `runtime/m92/m92_programs.c` registers only the one whose CRC matches the ROM loaded. Anything else, or a version
  whose translation wasn't built, runs in the interpreter, which is slower but right. The seeds are per version too
  (`seeds/mainu.txt`, `seeds/mainj.txt`; the coverage files are named the same way).
- **Checked.** `cpu_diff` passes on all three (0 mismatches), and `lockstep.py` (it takes MAME's set name from the
  zip) shows the attract mode and five minutes of two-player play pixel-identical to MAME 0.289 for `hooku` and
  `hookj`. `net_test ... stages 2 7` plays the whole game online on each.
- **What the port reads.** RAM objects, the fighters' tables (segment 2040) and the free ROM space Plus writes into
  are at the same places in all three. Japan moves some of the routines the port names and its high score table
  (EA6B7 instead of EA6AD). `game.c` tells the layout from the program (`game_layout`) and translates World's
  routine offsets (`game_routine`): each Japanese one was found as the unique match of the 32 bytes that begin it in
  World's, or of the calls Japan's own scripts make. Plus builds byte-for-byte the same moves on all three
  (`HOOK_PLUS_DEBUG`).
- **Title pictures.** The attract modes run on their own times. `art.c` keeps how much later each picture is: the
  US ones match World's exactly; the Japanese ones match but for Japan's own colours.
- **Files.** Save states (`HOOKST02`) and replays (a `VERS` tag at the end) name their version, and are refused by
  another. Older files are World's.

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
  `--play-replay NAME` plays one (both used to check replays are exact);
  `--export-mame NAME|all` writes them for MAME (`replays/mame/`).
- `net_test hook.zip [players] [frames] [latency_ms] [loss_%]` plays an online
  game between complete boards in one process; `net_test hook.zip selftest N`
  checks that a board loading its own states matches one that never does;
  `net_test hook.zip punch` checks joining through a join-back code.
- With `-DHOOK_ROM=C:\path\to\hook.zip`, `ctest` runs the differential test, a
  headless boot, the rollback self-test and the netplay tests (2, 3 and 4
  players). These take about 2½ minutes with `ctest -j4`.
- The `long` tests (`loop_world_2p` to `loop_jp_4p`) play the whole game
  online, through the ending and round again to stage 1, with 2, 3 and 4
  players on each version. They need `hooku.zip` and `hookj.zip` beside
  `hook.zip`, or `-DHOOK_ROM_US=` / `-DHOOK_ROM_JP=`; a version not found is
  left out. All nine together take about 14 minutes with `ctest -L long -j9`;
  or skip them with `ctest -LE long`.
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
