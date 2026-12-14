# Third-party notices

The project's own code is under the MIT License (`LICENSE`). The parts below keep their own licences.

This project contains no ROM data and nothing extracted from ROMs. The C the
recompiler writes (`src/`) is made from the player's own ROM set and is not
part of the repository.

## MAME (BSD-3-Clause)

The hardware behaviour reproduced here follows MAME's source code, and parts
are close translations of it:

- `runtime/cpu/nec_ops.h`, `nec_interp.inc`, `v33.c`, `v35.c` — the NEC V33 /
  V35 instruction semantics, cycle tables, prefetch model and V25/V35
  peripherals of `src/devices/cpu/nec/` (Bryan McPhail, Alex W. Jackson and
  contributors).
- `runtime/m92/m92.c`, `m92_video.c` — `src/mame/irem/m92.cpp`, `m92_v.cpp`
  (Bryan McPhail), `src/devices/machine/pic8259.cpp` (Wilbert Pol),
  `gen_latch.cpp`, and MAME's tilemap/drawgfx semantics.
- `runtime/m92/m92_sound.c` — `src/devices/sound/iremga20.cpp` (Acho A. Tang,
  R. Belmont, Valley Bell).
- `runtime/m92/hook_sound_decrypt.h`, `tools/hook_sound_decrypt.py` — the
  sound CPU's opcode table from `src/mame/irem/irem_cpu.cpp` (Bryan McPhail).

    Copyright (c) the MAME team and contributors.
    Redistribution and use in source and binary forms, with or without
    modification, are permitted provided that the following conditions are
    met: (1) Redistributions of source code must retain the above copyright
    notice, this list of conditions and the following disclaimer. (2)
    Redistributions in binary form must reproduce the above copyright notice,
    this list of conditions and the following disclaimer in the documentation
    and/or other materials provided with the distribution. (3) Neither the
    name of the copyright holder nor the names of its contributors may be
    used to endorse or promote products derived from this software without
    specific prior written permission.
    THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS
    IS" AND ANY EXPRESS OR IMPLIED WARRANTIES ... ARE DISCLAIMED.

## ymfm (BSD-3-Clause)

`third_party/ymfm/` — Aaron Giles's Yamaha FM sound cores (the YM2151).
See `third_party/ymfm/LICENSE`. **Modified** (marked "hook-arcade-recomp" in
the source) so that a saved state restores the chip exactly: the operator
register caches, the prepare schedule and the noise-LFO waveform table (which
the chip rewrites as it runs) are saved, restoring no longer forces a prepare
pass, and operator caches start zeroed. Rollback netplay depends on this.

## rcheevos (MIT)

`third_party/rcheevos/` — RetroAchievements' client library, version 12.5.0,
unmodified (`include/` and `src/`). Copyright (c) 2018 RetroAchievements.org.
See `third_party/rcheevos/LICENSE`. The achievement sets themselves are on
retroachievements.org and are fetched while playing; none are in this project.

## SDL2 (zlib license)

The SDL2 library, downloaded at build time (not in the repository).

## The 5x7 font

`ports/sdl2/overlay.c` uses the classic 5x7 "glcdfont" glyph table.

## stb (public domain / MIT)

`third_party/stb/` — Sean Barrett's `stb_truetype.h`, `stb_image.h` and
`stb_vorbis.c` (fonts, the optional title picture and music). Public domain
(or MIT, at your choice), see the end of each file.

## Fonts (SIL Open Font License 1.1)

`assets/fonts/` — the menus' fonts, each with its licence beside it:
Pirata One (Rodrigo Fuenzalida, Nicolas Massi), IM FELL English SC (Igino
Marini), Alegreya Sans SC (Huerta Tipográfica), Lilita One (Juan Montoreano).

## The menus' art and music

The title screen's drawn night, the menus, the pirate jig and the notes of
the title theme are original to this project. The game's pictures, the
chickens, and the instruments and samples the title theme is played with are
taken from the user's own ROM set at run time and are not distributed.
