"""Hook (Irem M92, 1992) ROM set identity and loading.

The player supplies their own MAME `hook` set (World).  Files are matched by
CRC32 (names differ between MAME versions), then verified by SHA-1 and laid
out into the regions MAME's m92.cpp ROM_START(hook) describes.

Nothing in this repository contains ROM data.
"""
from __future__ import annotations

import hashlib
import os
import zipfile
import zlib
from dataclasses import dataclass


@dataclass(frozen=True)
class RomFile:
    region: str
    offset: int
    size: int
    crc: int
    sha1: str
    interleave: str  # "byte_hi", "byte_lo" (ROM_LOAD16_BYTE) or "plain"


# ROM_START( hook ) from MAME src/mame/irem/m92.cpp
HOOK_FILES = [
    RomFile("maincpu", 0x000001, 0x040000, 0x40189FF6, "ed86a566f0f47c03dd0628cda8b31a167788116c", "byte"),
    RomFile("maincpu", 0x000000, 0x040000, 0x14567690, "74ddc300e81b006fdc57a4a86f5f178a30732dd8", "byte"),
    RomFile("maincpu", 0x080001, 0x020000, 0x264BA1F0, "49ecf9b3e5375629607fb747abe264406065580b", "byte"),
    RomFile("maincpu", 0x080000, 0x020000, 0xF9913731, "be7871d6843e76f66fae6b501c5ee83ccc366463", "byte"),
    RomFile("soundcpu", 0x00001, 0x10000, 0x86A4E56E, "61163010e713be64368a4126f17d33cbdcf0c5ed", "byte"),
    RomFile("soundcpu", 0x00000, 0x10000, 0x10FD9676, "1b51181a8f0711997e107e9a8b8f44341d08ea81", "byte"),
    RomFile("gfx1", 0x000000, 0x040000, 0xDEC63DCF, "e9869110f832d782c460b123928b042c65fdf8bd", "plain"),
    RomFile("gfx1", 0x040000, 0x040000, 0xE4EB0B92, "159da3ec973490a153c69c96c1373cf4e0290736", "plain"),
    RomFile("gfx1", 0x080000, 0x040000, 0xA52B320B, "1522562239bb3b93ef552c47445daa4ee021495c", "plain"),
    RomFile("gfx1", 0x0C0000, 0x040000, 0x7EF67731, "af0b0ee6e1c06af04c609af7e077d4a7d76d8817", "plain"),
    RomFile("gfx2", 0x000000, 0x100000, 0xCCCEAC30, "16e2b4393840344debe869034135feead7450184", "plain"),
    RomFile("gfx2", 0x100000, 0x100000, 0x8AC8DA67, "a9b962cb0bc0d8bc3bda8a0ed1ce06641d666b41", "plain"),
    RomFile("gfx2", 0x200000, 0x100000, 0x8847AF9A, "f82cdbd640fac373136219422172ca9fbf5d1830", "plain"),
    RomFile("gfx2", 0x300000, 0x100000, 0x239E877E, "445e1096619c4e3a2d5b50a645fd45bd7c501590", "plain"),
    RomFile("irem", 0x000000, 0x080000, 0x88CD0212, "789532f5544b5d024d8af60eb8a5c133ae0d19d4", "plain"),
]

REGION_SIZES = {
    "maincpu": 0x100000,
    "soundcpu": 0x20000,
    "gfx1": 0x100000,
    "gfx2": 0x400000,
    "irem": 0x80000,
}

# The main program occupies 0x00000-0xBFFFF of the V33's map (m92_map); the
# rest of the region is 0xFF fill (only 0xC0000 bytes are loaded).
MAIN_ROM_SIZE = 0xC0000


def default_rom_path() -> str:
    here = os.path.dirname(os.path.abspath(__file__))
    for cand in (os.path.join(here, "..", "rom", "hook.zip"),
                 r"C:\emulation\roms\arcade\hook.zip"):
        if os.path.exists(cand):
            return os.path.normpath(cand)
    raise FileNotFoundError("hook.zip not found: put it in rom/ or pass --rom")


def load_regions(zip_path: str) -> dict[str, bytes]:
    by_crc: dict[int, bytes] = {}
    with zipfile.ZipFile(zip_path) as z:
        for info in z.infolist():
            if info.is_dir():
                continue
            by_crc[info.CRC & 0xFFFFFFFF] = z.read(info)
    regions = {name: bytearray(b"\xff" * size) for name, size in REGION_SIZES.items()}
    missing = []
    for f in HOOK_FILES:
        data = by_crc.get(f.crc)
        if data is None:
            missing.append(f"{f.region}@{f.offset:06x} crc {f.crc:08x}")
            continue
        if len(data) != f.size or hashlib.sha1(data).hexdigest() != f.sha1:
            raise ValueError(f"ROM crc {f.crc:08x} has the wrong size or SHA-1")
        reg = regions[f.region]
        if f.interleave == "byte":
            reg[f.offset:f.offset + 2 * f.size:2] = data
        else:
            reg[f.offset:f.offset + f.size] = data
    if missing:
        raise FileNotFoundError("ROM set incomplete; missing: " + ", ".join(missing))
    return {k: bytes(v) for k, v in regions.items()}


def region_crc(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


if __name__ == "__main__":
    import argparse
    ap = argparse.ArgumentParser(description="Verify a Hook ROM set and optionally dump its regions")
    ap.add_argument("--rom", default=None)
    ap.add_argument("--dump", default=None, help="directory to write region .bin files into")
    a = ap.parse_args()
    regs = load_regions(a.rom or default_rom_path())
    for k, v in regs.items():
        print(f"{k:9s} {len(v):#08x} crc32 {region_crc(v):08x}")
    if a.dump:
        os.makedirs(a.dump, exist_ok=True)
        for k, v in regs.items():
            with open(os.path.join(a.dump, k + ".bin"), "wb") as fh:
                fh.write(v)
