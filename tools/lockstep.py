"""Check the port against MAME, frame for frame.

    python tools/lockstep.py --mame C:\\path\\to\\mame.exe [--rom hook.zip]
        [--seconds 240] [--seed 1] [--players 1] [--every 1200] [--attract]
        [--port-arg=--renderer --port-arg=board ...]

Writes an input script (tools/make_inputs.py), plays it in MAME through
tools/mame/inputs.lua and in the port headless, and compares the pictures at
every `--every` frames (MAME's frame N is the port's N + 1). Placeholders for
the PAL dumps MAME lists but doesn't use are made in a scratch rompath if the
set lacks them (MAME then only warns about their checksums).
"""
import argparse
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from imgcmp import read_png, read_ppm, diff  # noqa: E402
from hook_rom import default_rom_path, guess_set  # noqa: E402

PALS = ["m92_a-3m-.ic11", "m92_a-7j-.ic41", "m92_a-9j-.ic51", "m92_d-3j-c.ic26", "m92_d-3p-.ic29"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mame", required=True)
    ap.add_argument("--rom", default=None)
    ap.add_argument("--port", default=os.path.join(ROOT, "build", "bin", "hook_console.exe"))
    ap.add_argument("--seconds", type=int, default=240)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--players", type=int, default=1)
    ap.add_argument("--every", type=int, default=1200)
    ap.add_argument("--attract", action="store_true", help="no inputs: the attract mode")
    ap.add_argument("--work", default=None)
    ap.add_argument("--port-arg", action="append", default=[],
                    help="passed on to the port (repeat it: --port-arg=--sound --port-arg=board)")
    a = ap.parse_args()
    rom = os.path.abspath(a.rom or default_rom_path())
    set_name = guess_set(rom)   # hook, hooku or hookj (MAME finds a clone's other files in hook.zip beside it)
    work = a.work or tempfile.mkdtemp(prefix="hook_lockstep_")
    os.makedirs(work, exist_ok=True)
    frames = a.seconds * 60
    snaps = list(range(a.every, frames + 1, a.every))
    script = os.path.join(work, "inputs.txt")
    if a.attract:
        with open(script, "w") as fh:
            fh.write("1 ffff 007f ffff\n")
    else:
        subprocess.run([sys.executable, os.path.join(HERE, "make_inputs.py"), script, "--seconds", str(a.seconds),
                        "--seed", str(a.seed), "--players", str(a.players)], check=True)
    # MAME
    pal_dir = os.path.join(work, "mamerom", "hook")
    os.makedirs(pal_dir, exist_ok=True)
    for p in PALS:
        path = os.path.join(pal_dir, p)
        if not os.path.exists(path):
            with open(path, "wb") as fh:
                fh.write(b"\0" * 0x117)
    env = dict(os.environ, HOOK_INPUTS=script, HOOK_SNAP_FRAMES=",".join(map(str, snaps)), HOOK_SNAP_DIR=work)
    rompath = os.path.join(work, "mamerom") + ";" + os.path.dirname(rom)
    print(f"MAME: {frames} frames ...")
    subprocess.run([a.mame, set_name, "-rompath", rompath, "-autoboot_script", os.path.join(HERE, "mame", "inputs.lua"),
                    "-nothrottle", "-sound", "none", "-video", "none", "-skip_gameinfo", "-nowindow"],
                   env=env, cwd=work, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    # the port
    print(f"port: {frames} frames ...")
    subprocess.run([a.port, "--rom", rom, "--headless", "--frames", str(frames + 2), "--inputs", script] + a.port_arg + [
                    "--dump-frames", ",".join(str(f + 1) for f in snaps), "--dump-dir", work], check=True)
    bad = 0
    for f in snaps:
        mp, pp = os.path.join(work, f"mame_{f}.png"), os.path.join(work, f"hook_{f + 1}.ppm")
        if not os.path.exists(mp) or not os.path.exists(pp):
            print(f"frame {f}: missing {'MAME' if not os.path.exists(mp) else 'port'} picture")
            bad += 1
            continue
        d = diff(read_png(mp)[2], read_ppm(pp)[2])
        print(f"frame {f:6d}: {'identical' if d == 0 else f'differs (mean {d:.3f})'}")
        bad += d != 0
    print(f"{len(snaps) - bad} of {len(snaps)} frames identical  ({work})")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
