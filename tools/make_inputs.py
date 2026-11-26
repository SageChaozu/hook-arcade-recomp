"""Write an input script that plays Hook for a while (for lockstep checks
against MAME and for recompiler coverage of the game's code).

    python tools/make_inputs.py out.txt [--seconds 300] [--seed 1] [--players 1]

Lines: "frame p1_p2 coins p3_p4" with the board's raw, active-low values.
"""
import argparse
import random

R, L, D, U, B2, B1 = 0x01, 0x02, 0x04, 0x08, 0x40, 0x80


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--seconds", type=int, default=300)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--players", type=int, default=1)
    a = ap.parse_args()
    rnd = random.Random(a.seed)
    lines = []
    state = {"p": 0xFFFF, "c": 0x7F, "q": 0xFFFF}

    def put(frame, p=None, c=None, q=None):
        if p is not None: state["p"] = p
        if c is not None: state["c"] = c
        if q is not None: state["q"] = q
        lines.append(f"{frame} {state['p']:04x} {state['c']:04x} {state['q']:04x}")

    put(1)
    # coins, then start, again after each continue screen
    f = 600
    for k in range(a.players):
        put(f, c=0x7F & ~0x04); put(f + 8, c=0x7F); f += 30
    put(f, c=0x7F & ~0x01); put(f + 8, c=0x7F)
    if a.players > 1:
        put(f + 20, c=0x7F & ~0x02); put(f + 28, c=0x7F)
    f += 120
    end = a.seconds * 60
    while f < end:
        # hold a direction (mostly right) with attacks and jumps mixed in
        d = rnd.choice([R, R, R, R, R | U, R | D, U, D, L, 0])
        dur = rnd.randint(20, 90)
        for t in range(0, dur, 6):
            bits = d
            r = rnd.random()
            if r < 0.45: bits |= B1
            elif r < 0.55: bits |= B2
            v = 0xFF & ~bits
            p2 = 0xFF
            if a.players > 1:
                p2 = 0xFF & ~(rnd.choice([R, L, U, D, 0]) | (B1 if rnd.random() < 0.4 else 0))
            put(f + t, p=v | (p2 << 8))
        f += dur
        if rnd.random() < 0.01:   # keep credits topped up: coin + start (continues)
            put(f, c=0x7F & ~0x04); put(f + 8, c=0x7F); put(f + 30, c=0x7F & ~0x01); put(f + 38, c=0x7F); f += 60
    with open(a.out, "w") as fh:
        fh.write("# frame p1_p2 coins p3_p4 (raw, active low)\n" + "\n".join(lines) + "\n")
    print(f"{len(lines)} lines, {end} frames")


if __name__ == "__main__":
    main()
