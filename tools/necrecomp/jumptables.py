"""Jump-table recovery for computed near jumps and calls.

Recognises `jmp/call word ptr ps:[reg + disp16]` (and the same with the
table in the code segment by default addressing through a known CS): the
table is read word by word from its start while the words are plausible code
addresses in the same segment, stopping where the table runs into code.
Anything missed is found at run time (the interpreter's coverage log).
"""
from collections import deque

from .decoder import DecodeError

# a table's entries lie near each other: one far from all the others ends it
LOCALITY = 0x2000

INVALID_V33 = {0x63, 0x66, 0x67, 0xF1, 0x9B, 0xD6, 0xF4} | set(range(0xD8, 0xE0))
INVALID_V35 = {0x66, 0x67, 0x9B, 0xD6, 0xF4} | set(range(0xD8, 0xE0))


def plausible_code(prog, start, depth=16):
    """does the code at `start` look like real code (no undefined encodings
    or instructions a game never uses along its first few instructions)?"""
    bad_ops = INVALID_V35 if prog.v25 else INVALID_V33
    a = start
    for _ in range(depth):
        try:
            ins = prog.dec.decode(a)
        except DecodeError:
            return False
        if ins.op in bad_ops:
            return False
        if ins.op == 0x0F and not prog.v25 and ins.sub not in set(range(0x10, 0x20)) | {0x20, 0x22, 0x26, 0x28, 0x2A}:
            return False
        if ins.op == 0x0F and prog.v25 and ins.sub not in set(range(0x10, 0x20)) | {0x20, 0x22, 0x25, 0x26, 0x28, 0x2A, 0x2D, 0x91, 0x92, 0x94, 0x95, 0x9C}:
            return False
        if ins.op == 0x8E and ((ins.modrm >> 3) & 7) in (1, 4, 5, 6, 7):
            return False
        if ins.op == 0x8C and ins.modrm & 0x20:
            return False
        if ins.op in (0xC4, 0xC5, 0x8D) and ins.modrm >= 0xC0:
            return False
        if ins.op == 0xFE and ((ins.modrm >> 3) & 7) > 1:
            return False
        if ins.op == 0xFF and ((ins.modrm >> 3) & 7) == 7:
            return False
        if ins.op in (0xF6, 0xF7) and ((ins.modrm >> 3) & 7) == 1:
            return False
        if len([k for k, _ in ins.prefixes if k == "seg"]) > 1 or ins.rep_ignored:
            return False
        if ins.flow not in ("next", "jcc", "loop", "call", "div"):
            return True
        a = ins.next
    return True


def propagate_cs(prog):
    """code segment values per instruction, flowing along near edges"""
    cs = {a: set(v) for a, v in prog.seg_of.items()}
    work = deque(cs.keys())
    while work:
        a = work.popleft()
        ins = prog.insns.get(a)
        if ins is None:
            continue
        mine = cs.get(a, set())
        f = ins.flow
        succ = []
        if f in ("jcc", "loop"):
            succ = [ins.target, ins.next]
        elif f == "btclr":
            succ = [ins.next + ins.imm3, ins.next]
        elif f == "jmp":
            succ = [ins.target]
        elif f == "call":
            succ = [ins.target, ins.next]
        elif f in ("ret", "retf", "iret", "ijmp", "ifjmp", "fjmp", "retrbi"):
            succ = []
        else:
            succ = [ins.next]
        for s in succ:
            if s is None:
                continue
            have = cs.setdefault(s, set())
            if not mine <= have:
                have |= mine
                work.append(s)
    return cs


def find_jump_tables(prog):
    cs_map = propagate_cs(prog)
    prog.cs_map = cs_map
    found = set()
    for ins in prog.indirect:
        if ins.flow not in ("ijmp", "icall") or ins.modrm is None:
            continue
        m = ins.modrm
        mod, rm = m >> 6, m & 7
        if mod != 2 or rm not in (4, 5, 7):   # [ix+d16], [iy+d16], [bw+d16]
            continue
        seg = None
        for kind, val in ins.prefixes:
            if kind == "seg":
                seg = val
        if seg != "PS":
            continue
        for cs in cs_map.get(ins.addr, ()):
            base_off = ins.disp & 0xFFFF
            seen_targets = []
            k = 0
            while k < 256:
                off = (base_off + 2 * k) & 0xFFFF
                lin = (cs << 4) + off
                lo, hi = prog.read_byte(lin), prog.read_byte(lin + 1)
                if lo is None or hi is None:
                    break
                tgt = (cs << 4) + (lo | (hi << 8))
                if prog.read_byte(tgt) is None or not plausible_code(prog, tgt):
                    break
                if len(seen_targets) >= 2 and min(abs(tgt - t) for t in seen_targets) > LOCALITY:
                    break
                # the table ends where code (a known instruction or a target) begins
                if k and (lin in prog.insns or any((cs << 4) + base_off < t <= lin for t in seen_targets)):
                    break
                # entries pointing into the table itself end it
                if (cs << 4) + base_off <= tgt < lin + 2:
                    break
                seen_targets.append(tgt)
                k += 1
            for t in seen_targets:
                found.add(t)
                prog.seg_of.setdefault(t, set()).add(cs)
            ins.note = f"table {(cs << 4) + base_off:05x}: {len(seen_targets)} entries"
    found |= find_helper_tables(prog)
    return found


WREG = ["AW", "CW", "DW", "BW", "SP", "BP", "IX", "IY"]


def _straight(prog, start, limit=12):
    """instructions from `start` along fallthrough, until a control transfer"""
    out = []
    a = start
    for _ in range(limit):
        ins = prog.insns.get(a)
        if ins is None:
            break
        out.append(ins)
        if ins.flow not in ("next",):
            break
        a = ins.next
    return out


def _table_helper_arg(prog, start):
    """If the code at `start` is a table dispatcher of the form
        ... add bw,<arg> ... mov <r>,ps:[bw] ... br <r>
    return the index of <arg> (the register holding the table offset)."""
    seq = _straight(prog, start)
    arg = None
    loaded = None
    for ins in seq:
        if ins.op == 0x03 and ins.modrm is not None and ins.modrm >= 0xC0 and ((ins.modrm >> 3) & 7) == 3:
            arg = ins.modrm & 7                       # add bw, reg
        elif ins.op == 0x8B and ins.modrm is not None and (ins.modrm & 0xC7) == 0x07 and \
                any(k == "seg" and v == "PS" for k, v in ins.prefixes):
            loaded = (ins.modrm >> 3) & 7             # mov reg, ps:[bw]
        elif ins.flow == "ijmp" and ins.modrm is not None and ins.modrm >= 0xC0:
            if arg is not None and loaded is not None and (ins.modrm & 7) == loaded:
                return arg
    return None


def find_helper_tables(prog):
    """tables passed to dispatch helpers: `mov <arg>, imm16` ... `call helper`"""
    cs_map = getattr(prog, "cs_map", {}) or propagate_cs(prog)
    helpers = {}
    found = set()
    calls = [i for i in prog.insns.values() if i.flow in ("call", "jmp") and i.target is not None]
    for c in calls:
        t = c.target
        if t not in helpers:
            helpers[t] = _table_helper_arg(prog, t)
        arg = helpers[t]
        if arg is None:
            continue
        # look back a few instructions in straight-line order for mov <arg>, imm16
        imm = None
        a = c.addr
        back = [x for x in range(a - 12, a) if x in prog.insns and prog.insns[x].next <= a]
        for b in sorted(back, reverse=True):
            ins = prog.insns[b]
            if ins.op == 0xB8 + arg:
                imm = ins.imm
                break
        if imm is None:
            continue
        for cs in cs_map.get(c.addr, ()):
            k = 0
            tgts = []
            while k < 256:
                lin = (cs << 4) + ((imm + 2 * k) & 0xFFFF)
                lo, hi = prog.read_byte(lin), prog.read_byte(lin + 1)
                if lo is None or hi is None:
                    break
                tgt = (cs << 4) + (lo | (hi << 8))
                if prog.read_byte(tgt) is None or (k and lin in prog.insns):
                    break
                if any((cs << 4) + imm < t <= lin for t in tgts):
                    break
                if not plausible_code(prog, tgt):
                    break
                if len(tgts) >= 2 and min(abs(tgt - t) for t in tgts) > LOCALITY:
                    break
                if (cs << 4) + imm <= tgt < lin + 2:
                    break
                tgts.append(tgt)
                k += 1
            for x in tgts:
                found.add(x)
                prog.seg_of.setdefault(x, set()).add(cs)
            c.note = f"dispatch table {(cs << 4) + imm:05x}: {len(tgts)} entries"
    return found


def find_imm_pointers(prog, depth=24, window=4):
    """Far pointers built by code: a 16-bit immediate (mov reg/mem or push)
    with the code segment's value moved within `window` instructions of it,
    as the game does when it starts a task (offset and segment stored in the
    task's header). Targets must look like plausible code. A wrong guess only
    adds code: an address's translation is right whenever the CPU reaches it."""
    segs = set()
    for v in getattr(prog, "cs_map", {}).values():
        segs |= v
    segs = {s for s in segs if s < 0xF000}
    found = set()
    addrs = sorted(prog.insns)
    index = {a: i for i, a in enumerate(addrs)}

    def imm_of(ins):
        if 0xB8 <= ins.op <= 0xBF or ins.op == 0x68 or (ins.op == 0xC7 and ins.modrm is not None):
            return ins.imm
        return None

    for a in addrs:
        ins = prog.insns[a]
        imm = imm_of(ins)
        if imm is None:
            continue
        i = index[a]
        near = [prog.insns[addrs[j]] for j in range(max(0, i - window), min(len(addrs), i + window + 1)) if j != i]
        near_imms = {imm_of(n) for n in near}
        for cs in segs:
            if cs not in near_imms:
                continue
            t = (cs << 4) + imm
            if t in prog.insns or t in found or prog.read_byte(t) is None:
                continue
            if plausible_code(prog, t, depth):
                found.add(t)
                prog.seg_of.setdefault(t, set()).add(cs)
    return found


def find_after_terminators(prog, limit=None, depth=24):
    """Code right after an unconditional jump or return that nothing reaches
    yet is usually the next routine: take it if it looks like plausible code
    (and lies below `limit`, the end of the code area)."""
    found = set()
    for ins in list(prog.insns.values()):
        if ins.flow not in ("jmp", "ret", "retf", "iret", "fjmp"):
            continue
        t = ins.next
        # skip padding
        k = 0
        while k < 16 and prog.read_byte(t) in (0x90, 0xFF, 0x00) and t not in prog.insns:
            t += 1
            k += 1
        if t in prog.insns or t in found or prog.read_byte(t) is None:
            continue
        if limit is not None and t >= limit:
            continue
        if plausible_code(prog, t, depth):
            found.add(t)
            for cs in getattr(prog, "cs_map", {}).get(ins.addr, ()):
                prog.seg_of.setdefault(t, set()).add(cs)
    return found
