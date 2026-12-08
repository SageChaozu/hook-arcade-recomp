"""Code discovery, unit formation and C output for one CPU's program."""
from __future__ import annotations

import os
from collections import deque
from dataclasses import dataclass, field
from typing import Callable, Optional

from .decoder import Decoder, DecodeError, Insn, disasm_text
from .emitter import Emitter, Unsupported

# flows that end straight-line execution (no fallthrough)
NO_FALLTHROUGH = {"jmp", "ret", "retf", "iret", "ijmp", "ifjmp", "fjmp", "retrbi"}
# flows whose next instruction is reached through the dispatcher
RESUME_VIA_DISPATCH = {"call", "fcall", "icall", "ifcall", "int", "hlt"}


@dataclass
class Unit:
    root: int
    insns: list = field(default_factory=list)   # addresses, sorted


class Program:
    def __init__(self, name: str, read_byte: Callable[[int], Optional[int]], v25: bool = False,
                 decrypt: Optional[bytes] = None, cs_of_root: Optional[dict] = None):
        self.name = name
        self.read_byte = read_byte
        self.v25 = v25
        self.dec = Decoder(read_byte, v25=v25, decrypt=decrypt)
        self.emitter = Emitter(v25)
        self.insns: dict[int, Insn] = {}
        self.roots: set[int] = set()
        self.leaders: set[int] = set()
        self.interp: set[int] = set()       # instructions left to the interpreter
        self.bad: dict[int, str] = {}
        self.indirect: list[Insn] = []
        self.owner: dict[int, int] = {}
        self.units: dict[int, Unit] = {}
        self.seg_of: dict[int, set] = {}     # code segment values seen per address

    # ------------------------------------------------------------ discovery
    def add_root(self, lin: int, cs: Optional[int] = None):
        if not 0 <= lin <= 0xFFFFF:   # (a guess that wrapped: no code can be there)
            return
        self.roots.add(lin)
        if cs is not None:
            self.seg_of.setdefault(lin, set()).add(cs)

    def discover(self):
        work = deque(sorted(self.roots))
        self.leaders |= self.roots
        while work:
            a = work.popleft()
            if a in self.insns or a in self.bad or not 0 <= a <= 0xFFFFF:   # (a branch guessed from data can wrap)
                continue
            try:
                ins = self.dec.decode(a)
            except DecodeError as e:
                self.bad[a] = str(e)
                continue
            self.insns[a] = ins
            # can the emitter translate it?
            if ins.flow == "interp":
                self.interp.add(a)
            else:
                try:
                    self.emitter.emit(ins, _NullCtx())
                except Unsupported as e:
                    ins.flow = "interp"
                    ins.note = str(e)
                    self.interp.add(a)
            succ = []
            f = ins.flow
            if f == "interp":
                succ.append(ins.next)
                self.leaders.add(ins.next)
            elif f in ("jcc", "loop", "btclr"):
                tgt = ins.target if f != "btclr" else ins.next + ins.imm3
                succ += [tgt, ins.next]
                self.leaders |= {tgt, ins.next}
            elif f == "jmp":
                succ.append(ins.target)
                self.leaders.add(ins.target)
            elif f == "call":
                self.add_root(ins.target)
                succ += [ins.target, ins.next]
                self.leaders |= {ins.target, ins.next}
            elif f in ("fcall", "fjmp"):
                seg, off = ins.far
                t = ((seg << 4) + off)
                self.add_root(t, seg)
                succ.append(t)
                self.leaders.add(t)
                if f == "fcall":
                    succ.append(ins.next)
                    self.leaders.add(ins.next)
            elif f in ("icall", "ifcall"):
                self.indirect.append(ins)
                succ.append(ins.next)
                self.leaders.add(ins.next)
            elif f in ("ijmp", "ifjmp"):
                self.indirect.append(ins)
            elif f in ("int", "into", "div", "chkind", "hlt"):
                succ.append(ins.next)
                self.leaders.add(ins.next)
            elif f in ("ret", "retf", "iret", "retrbi"):
                pass
            else:   # next
                succ.append(ins.next)
                if ins.rep is not None:
                    self.leaders.add(a)
                    self.leaders.add(ins.next)
                # instructions after which a pending interrupt may be taken
                if ins.op in (0xFB, 0x9D, 0xE6, 0xE7, 0xEE, 0xEF) or (self.v25 and ins.op == 0x0F and ins.sub == 0x92):
                    self.leaders.add(ins.next)
            for s in succ:
                if s not in self.insns:
                    work.append(s)
        # an instruction left to the interpreter must not be a dispatch entry
        self.leaders -= self.interp
        self.leaders &= set(self.insns)

    # ------------------------------------------------------------ units
    def form_units(self):
        order = sorted(self.roots & set(self.insns))
        # roots that are interp instructions get no unit; their successors do
        for r in sorted(self.leaders):
            if r not in order:
                order.append(r)
        for r in order:
            if r in self.owner or r in self.interp:
                continue
            u = Unit(root=r)
            work = deque([r])
            while work:
                a = work.popleft()
                if a in self.owner or a not in self.insns or a in self.interp:
                    continue
                self.owner[a] = r
                u.insns.append(a)
                ins = self.insns[a]
                f = ins.flow
                nxt = []
                if f in ("jcc", "loop"):
                    nxt = [ins.target, ins.next]
                elif f == "btclr":
                    nxt = [ins.next + ins.imm3, ins.next]
                elif f == "jmp":
                    nxt = [ins.target]
                elif f in NO_FALLTHROUGH:
                    nxt = []
                else:
                    nxt = [ins.next]
                for n in nxt:
                    if n not in self.owner:
                        work.append(n)
            u.insns.sort()
            self.units[r] = u
        # a fallthrough or branch into another unit enters it through the dispatcher
        for a, ins in self.insns.items():
            if a not in self.owner:
                continue
            f = ins.flow
            succ = []
            if f in ("jcc", "loop"):
                succ = [ins.target, ins.next]
            elif f == "btclr":
                succ = [ins.next + ins.imm3, ins.next]
            elif f == "jmp":
                succ = [ins.target]
            elif f not in NO_FALLTHROUGH:
                succ = [ins.next]
            for s in succ:
                if s in self.owner and self.owner[s] != self.owner[a]:
                    self.leaders.add(s)

    # ------------------------------------------------------------ emission
    def _inhibits_interrupt(self, ins) -> bool:
        if ins.op in (0x17, 0xF0):
            return True
        if ins.op == 0x8E:
            return True
        if self.v25 and ins.op == 0x0F and ins.sub == 0x92:
            return True
        return False

    def emit_c(self, out_dir: str, header: str, units_per_file: int = 200, rom_crc: int = 0):
        self.after_no_int = {i.next for i in self.insns.values() if self._inhibits_interrupt(i)}
        os.makedirs(out_dir, exist_ok=True)
        for fn in os.listdir(out_dir):
            if fn.endswith(".c") and fn.startswith(self.name + "_"):
                os.remove(os.path.join(out_dir, fn))
        roots = sorted(self.units)
        files = []
        entries = []
        for i in range(0, len(roots), units_per_file):
            chunk = roots[i:i + units_per_file]
            path = os.path.join(out_dir, f"{self.name}_{i // units_per_file:03d}.c")
            with open(path, "w", newline="\n") as fh:
                fh.write(header)
                for r in chunk:
                    fh.write(self._emit_unit(self.units[r], entries))
            files.append(path)
        # dispatch table
        path = os.path.join(out_dir, f"{self.name}_units.c")
        with open(path, "w", newline="\n") as fh:
            fh.write(header)
            for r in roots:
                fh.write(f"void {self._fname(r)}(NecCpu *cpu);\n")
            fh.write("\nstatic const struct { uint32_t lin; NecUnitFn fn; } entries[] = {\n")
            for lin, r in sorted(entries):
                fh.write(f"\t{{ 0x{lin:05x}, {self._fname(r)} }},\n")
            fh.write("};\n\n")
            reg = "v35_register" if self.v25 else "v33_register"
            fh.write(f"const unsigned hook_{self.name}_unit_count = {len(roots)};\n")
            fh.write("/* the program these were made from: they are used only for it */\n")
            fh.write(f"const uint32_t hook_{self.name}_rom_crc = 0x{rom_crc:08x};\n")
            fh.write(f"void hook_{self.name}_register_units(NecCpu *cpu)\n{{\n")
            fh.write(f"\tfor (unsigned i = 0; i < sizeof(entries) / sizeof(entries[0]); i++)\n")
            fh.write(f"\t\t{reg}(cpu, entries[i].lin, entries[i].fn);\n}}\n")
        files.append(path)
        return files

    def _fname(self, r: int) -> str:
        return f"{self.name}_{r:05x}"

    def _emit_unit(self, u: Unit, entries: list) -> str:
        own = set(u.insns)
        lines = []
        fname = self._fname(u.root)
        unit_entries = [a for a in u.insns if a in self.leaders]
        if u.root not in unit_entries:
            unit_entries.insert(0, u.root)
        lines.append(f"\nvoid {fname}(NecCpu *cpu)\n{{")
        lines.append("\tswitch (NEC_PC(cpu)) {")
        for a in unit_entries:
            lines.append(f"\tcase 0x{a:05x}: goto L_{a:05x};")
            entries.append((a, u.root))
        lines.append(f"\tdefault: nec_bad_entry(cpu, \"{fname}\"); return;")
        lines.append("\t}")
        labels_needed = set(unit_entries)
        body = []
        ctx = _Ctx(self, own)
        for idx, a in enumerate(u.insns):
            ins = self.insns[a]
            ctx.cur = ins
            body.append(("label", a))
            body.append(("comment", f"{a:05x}: {disasm_text(ins)}{('  ; ' + ins.note) if ins.note else ''}"))
            code = self.emitter.emit(ins, ctx)
            if a in self.after_no_int:
                # MAME decrements m_no_interrupt before the next instruction
                code.insert(0, "cpu->no_interrupt = 0;")
            body.append(("code", code))
            # fallthrough to the next instruction
            if ins.flow not in NO_FALLTHROUGH:
                nxt_emitted = u.insns[idx + 1] if idx + 1 < len(u.insns) else None
                if ins.flow in RESUME_VIA_DISPATCH:
                    pass   # the code already returned to the dispatcher
                elif nxt_emitted != ins.next:
                    body.append(("code", ctx.fallthrough(ins.next)))
        labels_needed |= ctx.goto_targets
        out = []
        for kind, v in body:
            if kind == "label":
                if v in labels_needed:
                    out.append(f"L_{v:05x}:")
            elif kind == "comment":
                out.append(f"\t/* {v} */")
            else:
                out.append("\t{")
                for l in v:
                    out.append("\t\t" + l)
                out.append("\t}")
        lines.extend(out)
        lines.append("}")
        return "\n".join(lines) + "\n"


class _NullCtx:
    def branch(self, target, ip_expr):
        return ["return;"]

    def exit_ip(self):
        return ["return;"]

    def irq_window(self, nxt):
        return []

    def fallthrough(self, nxt):
        return []


class _Ctx:
    def __init__(self, prog: Program, own: set):
        self.prog = prog
        self.own = own
        self.goto_targets = set()
        self.cur = None

    def branch(self, target, ip_expr):
        if target in self.own and target not in self.prog.interp:
            self.goto_targets.add(target)
            return [f"NEC_BUDGET_EXIT(0x{target:05x});", f"goto L_{target:05x};"]
        return [f"cpu->ip = {ip_expr};", "return;"]

    def exit_ip(self):
        return ["return;"]

    def irq_window(self, nxt):
        return [f"NEC_IRQ_WINDOW(0x{nxt:05x});"]

    def fallthrough(self, nxt):
        if nxt in self.own and nxt not in self.prog.interp:
            self.goto_targets.add(nxt)
            return [f"goto L_{nxt:05x};"]
        return [f"NEC_EXIT(0x{nxt:05x});"]
