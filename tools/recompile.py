"""Translate Hook's main (V33) and sound (V35) programs to C.

    python tools/recompile.py [--rom PATH] [--set hook|hooku|hookj] [--check] [--cpu main|sound|all]

The C is made from the player's own ROM set and written to src/ (never
committed). Each version of the game is translated on its own: World
(`hook`: src/main, src/sound), US (`hooku`: src/mainu; its sound program is
World's) and Japan (`hookj`: src/mainj, src/soundj). The game uses whichever
matches the ROM set it is given, and runs anything else in its interpreter. Code reached only through computed jumps is found from the seed
files in seeds/ (addresses only, no ROM data), which the runtime extends:
every address the fallback interpreter runs is logged to
<user dir>/coverage_<cpu>.txt; `--import-coverage FILE` merges one.
"""
from __future__ import annotations

import argparse
import os
import sys
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)

from hook_rom import load_regions, default_rom_path, guess_set, MAIN_ROM_SIZE  # noqa: E402
from necrecomp.program import Program  # noqa: E402
from necrecomp.jumptables import (find_jump_tables, plausible_code, find_imm_pointers,  # noqa: E402
                                  find_after_terminators)
from hook_sound_decrypt import HOOK_DECRYPTION_TABLE  # noqa: E402

HEADER_MAIN = """/* Hook (Irem M92) main program, NEC V33 - translated to C by tools/recompile.py
 * from the player's own ROM set. Do not edit; do not distribute. */
#define NEC_V25 0
#include "nec_ops.h"
#include "v33.h"
#ifdef _MSC_VER
#pragma warning(disable: 4102 4244 4146 4018 4554 4189 4101)
#endif
"""
HEADER_SOUND = """/* Hook (Irem M92) sound program, NEC V35 - translated to C by tools/recompile.py
 * from the player's own ROM set. Do not edit; do not distribute. */
#define NEC_V25 1
#include "nec_ops.h"
#include "v35.h"
#ifdef _MSC_VER
#pragma warning(disable: 4102 4244 4146 4018 4554 4189 4101)
#endif
"""


def read_seeds(path):
    out = []
    if not os.path.exists(path):
        return out
    for line in open(path):
        line = line.split("#", 1)[0].strip()
        if line:
            out.append(int(line, 16))
    return out


# what each version's translations are called (None: the World one serves)
NAMES = {"hook": ("main", "sound"), "hooku": ("mainu", None), "hookj": ("mainj", "soundj")}


def main_program(rom: bytes, name: str = "main") -> Program:
    def rd(a):
        if a < MAIN_ROM_SIZE:
            return rom[a]
        if 0xC0000 <= a < 0xD0000:
            return rom[a - 0xC0000]
        if 0xFFFF0 <= a <= 0xFFFFF:
            return rom[0x7FFF0 + (a - 0xFFFF0)]
        return None
    p = Program(name, rd, v25=False)
    p.add_root(0xFFFF0, 0xFFFF)
    for v in range(256):
        off = rom[v * 4] | (rom[v * 4 + 1] << 8)
        seg = rom[v * 4 + 2] | (rom[v * 4 + 3] << 8)
        if plausible_code(p, (seg << 4) + off):
            p.add_root((seg << 4) + off, seg)
    for a in read_seeds(os.path.join(ROOT, "seeds", name + ".txt")):
        p.add_root(a)
    return p


def sound_program(rom: bytes, name: str = "sound") -> Program:
    def rd(a):
        if a < 0x20000:
            return rom[a]
        if 0xFFFF0 <= a <= 0xFFFFF:
            return rom[0x1FFF0 + (a - 0xFFFF0)]
        return None
    p = Program(name, rd, v25=True, decrypt=bytes(HOOK_DECRYPTION_TABLE))
    p.add_root(0xFFFF0, 0xFFFF)
    for v in range(256):
        off = rom[v * 4] | (rom[v * 4 + 1] << 8)
        seg = rom[v * 4 + 2] | (rom[v * 4 + 3] << 8)
        if (seg << 4) + off < 0x20000 and plausible_code(p, (seg << 4) + off):
            p.add_root((seg << 4) + off, seg)
    for a in read_seeds(os.path.join(ROOT, "seeds", name + ".txt")):
        p.add_root(a)
    return p


# The places where the main program checks an X against the screen's edges, by their bytes (the three versions have them
# at different addresses): the numbers there are read from the program in place as it runs, not built into the C, so that
# widescreen can move them out (runtime/native/ng_wide.c, `limits`, has the same list). (bytes, offsets of the numbers,
# how many times it is there)
SOFT_LIMITS = [
    ("833e2200107c0b813e2200f0017f03", (4, 11), 1),    # the actors' script player: no further out than these
    ("833e2200687f0ef7063a000080", (4,), 1),           # the players, while the camera is held
    ("813e220098017c0ef7063a000080", (4,), 1),
    ("833e2200787f06c70622007800", (4, 11), 1),   # the players, always: 24 dots inside the picture
    ("813e220088017c06c70622008801", (4, 12), 1),
    ("833e2200787c", (4,), 2),   # ... and in their throws
    ("813e220088017f", (4,), 2),
    ("833e22007874", (4,), 1),   # ... and stopped there
    ("813e2200880174", (4,), 1),
    ("833e2200207f06c70622002000", (4, 11), 1),   # the enemies' steps
    ("813e2200e0017c06c7062200e001", (4, 12), 1),
    ("813e2200c0017309833e22004072", (4, 12), 1),   # things that are over once out of sight
    ("813e2200c001730bf8cb833e22004072", (4, 14), 1),
    ("833e2200407303", (4,), 1),
    ("833e2200507c", (4,), 1),
    ("813e2200b0017e", (4,), 1),
    ("813e2200b001730b", (4,), 1),
    ("833e22005072", (4,), 1),
    ("833e22006872", (4,), 2),                         # the enemies' looking for someone to hit
    ("813e2200980177", (4,), 2),
    ("3d80007c0d3d80017f08", (1, 6), 1),               # ... and the place to stand they pick beside one
    ("817e2280007f02f9c3", (3,), 1),                   # the camera waits for a player this far behind
    ("817e2280017c02f9c3", (3,), 1),
    ("813e220080017609c70622008001", (4, 12), 3),      # the bosses' steps
    ("813e220080007306c70622008000", (4, 12), 3),
    ("813e220080017c15", (4,), 1), ("813e220080007f05", (4,), 1),
    ("813e220080017313", (4,), 1), ("813e220080007208", (4,), 1),
    ("3d600072e03da00173db", (1, 6), 1),
]


def soft_limits(p: Program, rom: bytes):
    """the addresses (in the program) of the numbers to be read as it runs"""
    for text, offs, times in SOFT_LIMITS:
        pat = bytes.fromhex(text)
        at, n = rom.find(pat, 0, 0x20000), 0
        while at >= 0:
            n += 1
            p.emitter.soft.update(at + o for o in offs)
            at = rom.find(pat, at + 1, 0x20000)
        if n != times:
            raise SystemExit(f"[{p.name}] {text}: found {n} times, not {times}")


def build(p: Program, header: str, out_dir: str, check: bool, rom: bytes, aggressive: bool = True, crc_size: int = 0):
    t0 = time.time()
    # 1. trusted discovery: direct flow, jump tables, far pointers built by code, seeds
    for _ in range(300):
        p.discover()
        new = (find_jump_tables(p) | (find_imm_pointers(p) if aggressive else set())) - set(p.insns)
        if not new:
            break
        for a in new:
            p.add_root(a)
    # 2. routines that follow others (after a jump or return), inside the code area
    #    the trusted passes found (a wrong guess only adds code: an address's
    #    translation is right whenever the CPU reaches it)
    lows = [a for a in p.insns if a < 0xF0000]
    limit = ((max(lows) + 0xFFF) & ~0xFFF) if lows else 0
    for _ in range(300 if aggressive else 0):
        new = (find_after_terminators(p, limit=limit) | find_jump_tables(p) | find_imm_pointers(p)) - set(p.insns)
        if not new:
            break
        for a in new:
            p.add_root(a)
        p.discover()
    p.form_units()
    n = len(p.insns)
    print(f"[{p.name}] {n} instructions, {len(p.units)} units, {len(p.leaders)} entries, "
          f"{len(p.interp)} left to the interpreter, {len(p.indirect)} computed jumps/calls "
          f"({time.time() - t0:.1f}s)")
    if p.bad:
        print(f"[{p.name}] {len(p.bad)} undecodable targets: " +
              ", ".join(f"{a:05x}" for a in sorted(p.bad)[:10]))
    for a in sorted(p.interp)[:40]:
        print(f"[{p.name}]   interp {a:05x}: {p.insns[a].note}")
    if check:
        return
    files = p.emit_c(out_dir, header, rom_crc=zlib.crc32(rom[:crc_size]) & 0xFFFFFFFF)
    left = sorted(p.emitter.soft - p.emitter.soft_used)
    if left:   # (the interpreter reads them from the program too)
        print(f"[{p.name}] limits in code left to the interpreter: " + ", ".join(f"{a:05x}" for a in left))
    print(f"[{p.name}] wrote {len(files)} files to {out_dir}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rom", default=None)
    ap.add_argument("--set", default=None, choices=["hook", "hooku", "hookj"],
                    help="which version to translate (default: from the file's name or contents)")
    ap.add_argument("--check", action="store_true", help="analyse only, write nothing")
    ap.add_argument("--cpu", default="all", choices=["main", "sound", "all"])
    ap.add_argument("--out", default=os.path.join(ROOT, "src"))
    ap.add_argument("--import-coverage", nargs="*", default=[],
                    help="coverage files written by the game; their addresses become seeds")
    a = ap.parse_args()
    for cov in a.import_coverage:
        import_coverage(cov)
    rom = a.rom or default_rom_path()
    set_name = a.set or guess_set(rom)
    regions = load_regions(rom, set_name)
    main_name, sound_name = NAMES[set_name]
    if a.cpu in ("main", "all"):
        prog = main_program(regions["maincpu"], main_name)
        soft_limits(prog, bytes(regions["maincpu"]))
        build(prog, HEADER_MAIN, os.path.join(a.out, main_name), a.check,
              regions["maincpu"], crc_size=MAIN_ROM_SIZE)
    if a.cpu in ("sound", "all") and sound_name:
        build(sound_program(regions["soundcpu"], sound_name), HEADER_SOUND, os.path.join(a.out, sound_name), a.check,
              regions["soundcpu"], aggressive=False,   # the sound driver is small and reached entirely through its tables
              crc_size=0x20000)


def import_coverage(path):
    """coverage_main.txt / coverage_sound.txt -> seeds/<cpu>.txt"""
    name = os.path.basename(path)
    cpu = os.path.splitext(name)[0].replace("coverage_", "")   # main, mainu, mainj, sound, soundj
    seeds_path = os.path.join(ROOT, "seeds", cpu + ".txt")
    have = set(read_seeds(seeds_path))
    add = []
    for line in open(path):
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        v = int(line, 16)
        if v not in have:
            have.add(v)
            add.append(v)
    if add:
        os.makedirs(os.path.dirname(seeds_path), exist_ok=True)
        with open(seeds_path, "a") as fh:
            for v in sorted(add):
                fh.write(f"{v:05x}\n")
    print(f"{path}: {len(add)} new {cpu} seeds")


if __name__ == "__main__":
    main()
