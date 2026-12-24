"""C emitter: one decoded NEC instruction -> C statements.

The C uses the helpers of runtime/cpu/nec_ops.h, so the recompiled program
and the fallback interpreter share their semantics; everything that the
interpreter computes from fetched bytes is folded to constants here.
"""
from __future__ import annotations

from .decoder import Insn, STRING_OPS

WREG = ["AW", "CW", "DW", "BW", "SP", "BP", "IX", "IY"]
BREG = ["AL", "CL", "DL", "BL", "AH", "CH", "DH", "BH"]
SREG_OF = ["DS1", "PS", "SS", "DS0"]
ALU_B = ["nec_addb", "nec_orb", "nec_adcb", "nec_sbbb", "nec_andb", "nec_subb", "nec_xorb", "nec_subb"]
ALU_W = ["nec_addw", "nec_orw", "nec_adcw", "nec_sbbw", "nec_andw", "nec_subw", "nec_xorw", "nec_subw"]
JCC = ["OF", "!OF", "CF", "!CF", "ZF", "!ZF", "(CF || ZF)", "!(CF || ZF)",
       "SF", "!SF", "PF", "!PF", "(SF != OF)", "(SF == OF)", "(ZF || (SF != OF))", "((SF == OF) && !ZF)"]
MNEMONIC_JCC = ["bv", "bnv", "bc", "bnc", "be", "bne", "bnh", "bh", "bn", "bp", "bpe", "bpo", "blt", "bge", "ble", "bgt"]


class Unsupported(Exception):
    pass


class Emitter:
    def __init__(self, v25: bool):
        self.v25 = v25
        self.soft = set()        # addresses of numbers read from the program as it runs (see soft_imm)
        self.soft_used = set()

    # cycle column: V33, or V30 for the V35 (MAME)
    def col(self, v20, v30, v33, v25):
        return v30 if self.v25 else v33

    # ---------------------------------------------------------------- operands
    def _prefix_base(self, ins: Insn):
        seg = None
        for kind, val in ins.prefixes:
            if kind == "seg":
                seg = val
        if ins.rep_seg:
            seg = ins.rep_seg
        return seg

    def ea_setup(self, ins: Insn, out: list):
        """emit eo/ea locals for the instruction's memory operand"""
        m = ins.modrm
        mod, rm = m >> 6, m & 7
        seg = "DS0"
        if mod == 0 and rm == 6:
            off = f"0x{ins.disp & 0xffff:04x}"
        else:
            parts = {0: "W(BW) + W(IX)", 1: "W(BW) + W(IY)", 2: "W(BP) + W(IX)", 3: "W(BP) + W(IY)",
                     4: "W(IX)", 5: "W(IY)", 6: "W(BP)", 7: "W(BW)"}[rm]
            if rm in (2, 3, 6):
                seg = "SS"
            if mod in (1, 2) and ins.disp:
                d = ins.disp
                off = f"{parts} {'+' if d >= 0 else '-'} {abs(d)}"
            else:
                off = parts
        pseg = self._prefix_base(ins)
        base = f"SEGBASE({pseg})" if pseg and seg in ("DS0", "SS") else f"SEGBASE({seg})"
        out.append(f"uint16_t eo = (uint16_t)({off});")
        out.append(f"uint32_t ea = {base} + eo;")

    def rm(self, ins: Insn, word: bool):
        """(read expression, write template) of the r/m operand"""
        m = ins.modrm
        if m >= 0xC0:
            r = f"W({WREG[m & 7]})" if word else f"B({BREG[m & 7]})"
            return r, (lambda v, r=r: f"{r} = ({'uint16_t' if word else 'uint8_t'})({v});")
        if word:
            return "RD16(ea)", (lambda v: f"WR16(ea, {v});")
        return "RD8(ea)", (lambda v: f"WR8(ea, {v});")

    def reg(self, ins: Insn, word: bool):
        r = (ins.modrm >> 3) & 7
        return f"W({WREG[r]})" if word else f"B({BREG[r]})"

    def clkm(self, ins, a, b, c, d, am, bm, cm, dm):
        if ins.modrm >= 0xC0:
            return f"CLK({self.col(a, b, c, d)});"
        return f"CLK({self.col(am, bm, cm, dm)});"

    def clkw(self, ao, bo, co, do, ae, be, ce, de, addr):
        o, e = self.col(ao, bo, co, do), self.col(ae, be, ce, de)
        if isinstance(addr, int):
            return f"CLK({o if addr & 1 else e});"
        if o == e:
            return f"CLK({o});"
        return f"CLK(({addr}) & 1 ? {o} : {e});"

    def clkr(self, ins, ao, bo, co, do, ae, be, ce, de, vall, v25all):
        if ins.modrm >= 0xC0:
            return f"CLK({vall});"
        return self.clkw(ao, bo, co, do, ae, be, ce, de, "ea")

    def soft_imm(self, ins: Insn, text: str, sign8: bool = False) -> str:
        """the instruction's number as C: `text`, or, for one of self.soft (addresses of numbers that may be changed in
        the program in place), read from there (it is the instruction's last one or two bytes)"""
        at = ins.next - (1 if sign8 else 2)
        if at not in self.soft:
            return text
        self.soft_used.add(at)
        return f"NEC_PROG8S(0x{at:05x})" if sign8 else f"NEC_PROG16(0x{at:05x})"

    # ---------------------------------------------------------------- main
    def emit(self, ins: Insn, ctx) -> list:
        """C lines for the instruction's semantics, ending with
        nec_insn_end; control transfers are appended by ctx callbacks:
            ctx.branch(target_lin, ip_expr) -> lines (goto or exit)
            ctx.exit_ip() -> lines that return with cpu->ip already set
        """
        out = []
        out.append("nec_insn_begin(cpu);")
        uses_helper_prefix = False
        # standalone seg prefixes cost CLK(2) each; start_rep's consumed seg too
        n_seg = sum(1 for k, _ in ins.prefixes if k == "seg") + (1 if ins.rep_seg else 0)
        pseg = self._prefix_base(ins)
        if n_seg:
            out.append(f"CLK({2 * n_seg});")
        needs_cpu_prefix = pseg is not None and (
            ins.op in STRING_OPS or (ins.op == 0x0F and ins.sub in (0x20, 0x22, 0x26, 0x31, 0x33, 0x39, 0x3B)))
        if needs_cpu_prefix:
            out.append(f"cpu->seg_prefix = 1; cpu->prefix_base = SEGBASE({pseg});")
            uses_helper_prefix = True
        body = self._body(ins, ctx)
        out.extend(body)
        return out

    def _end(self, ins):
        return f"nec_insn_end(cpu, {ins.length});"

    def _body(self, ins: Insn, ctx) -> list:
        op = ins.op
        o = []
        end = self._end(ins)
        nxt = ins.next
        col = self.col

        def fin(extra=None):
            if extra:
                o.extend(extra)
            o.append(end)

        # ---- ALU r/m families
        if op < 0x40 and (op & 7) < 6 and op not in (0x26, 0x2E, 0x36, 0x3E, 0x27, 0x2F, 0x37, 0x3F,
                                                     0x06, 0x07, 0x0E, 0x0F, 0x16, 0x17, 0x1E, 0x1F):
            alu = op >> 3
            form = op & 7
            if form in (0, 1, 2, 3):
                word = bool(form & 1)
                if ins.has_mem:
                    self.ea_setup(ins, o)
                rmr, rmw = self.rm(ins, word)
                rg = self.reg(ins, word)
                fn = (ALU_W if word else ALU_B)[alu]
                if form in (0, 1):   # r/m <- r/m op reg
                    o.append(f"uint32_t d = {rmr};")
                    if alu == 7:
                        o.append(f"{fn}(cpu, d, {rg});")
                    else:
                        o.append(rmw(f"{fn}(cpu, d, {rg})"))
                    if word:
                        o.append(self.clkr(ins, 24, 24, 11, 15, 24, 16, 7, 15, 2, 2) if alu != 7 else
                                 self.clkr(ins, 15, 15, 8, 11, 15, 11, 6, 11, 2, 2))
                    else:
                        o.append(self.clkm(ins, 2, 2, 2, 2, 16, 16, 7, 11) if alu != 7 else
                                 self.clkm(ins, 2, 2, 2, 2, 11, 11, 6, 9))
                else:                # reg <- reg op r/m
                    o.append(f"uint32_t s = {rmr};")
                    if alu == 7:
                        o.append(f"{fn}(cpu, {rg}, s);")
                    else:
                        o.append(f"{rg} = ({'uint16_t' if word else 'uint8_t'}){fn}(cpu, {rg}, s);")
                    if word:
                        o.append(self.clkr(ins, 15, 15, 8, 11, 15, 11, 6, 11, 2, 2))
                    else:
                        o.append(self.clkm(ins, 2, 2, 2, 2, 11, 11, 6, 9))
            elif form == 4:
                fn = ALU_B[alu]
                if alu == 7:
                    o.append(f"{fn}(cpu, B(AL), 0x{ins.imm:02x});")
                else:
                    o.append(f"B(AL) = (uint8_t){fn}(cpu, B(AL), 0x{ins.imm:02x});")
                o.append(f"CLK({col(4, 4, 2, 5)});")
            elif form == 5:
                fn = ALU_W[alu]
                if alu == 7:
                    o.append(f"{fn}(cpu, W(AW), {self.soft_imm(ins, f'0x{ins.imm:04x}')});")
                else:
                    o.append(f"W(AW) = (uint16_t){fn}(cpu, W(AW), 0x{ins.imm:04x});")
                o.append(f"CLK({col(4, 4, 2, 6)});")
            fin()
            return o

        if op in (0x06, 0x0E, 0x16, 0x1E):
            sr = {0x06: "DS1", 0x0E: "PS", 0x16: "SS", 0x1E: "DS0"}[op]
            fin([f"nec_push(cpu, S({sr}));", f"CLK({col(12, 8, 3, 11)});"])
            return o
        if op in (0x07, 0x17, 0x1F):
            sr = {0x07: "DS1", 0x17: "SS", 0x1F: "DS0"}[op]
            o.append(f"S({sr}) = nec_pop(cpu);")
            o.append(f"CLK({col(12, 8, 5, 13)});")
            if op == 0x17:
                o.append("cpu->no_interrupt = 1;")
            fin()
            return o
        if op == 0x0F:
            return self._op0f(ins, ctx, o, end)
        if op in (0x27, 0x2F):
            fin([f"nec_adj4(cpu, {6 if op == 0x27 else -6}, {0x60 if op == 0x27 else -0x60});", f"CLK({col(3, 3, 2, 9)});"])
            return o
        if op in (0x37, 0x3F):
            fin([f"nec_adjb(cpu, {6 if op == 0x37 else -6}, {1 if op == 0x37 else -1});", f"CLK({col(7, 7, 4, 17)});"])
            return o
        if 0x40 <= op <= 0x4F:
            r = WREG[op & 7]
            fn = "nec_incw" if op < 0x48 else "nec_decw"
            fin([f"W({r}) = (uint16_t){fn}(cpu, W({r}));", "CLK(2);"])
            return o
        if 0x50 <= op <= 0x57:
            fin([f"nec_push(cpu, W({WREG[op & 7]}));", f"CLK({col(12, 8, 3, 10)});"])
            return o
        if 0x58 <= op <= 0x5F:
            fin([f"{{ uint16_t v = nec_pop(cpu); W({WREG[op & 7]}) = v; }}", f"CLK({col(12, 8, 5, 12)});"])
            return o
        if op == 0x60:
            fin(["{ unsigned t = W(SP);",
                 "nec_push(cpu, W(AW)); nec_push(cpu, W(CW)); nec_push(cpu, W(DW)); nec_push(cpu, W(BW));",
                 "nec_push(cpu, (uint16_t)t); nec_push(cpu, W(BP)); nec_push(cpu, W(IX)); nec_push(cpu, W(IY)); }",
                 f"CLK({col(67, 35, 20, 82)});"])
            return o
        if op == 0x61:
            fin(["W(IY) = nec_pop(cpu); W(IX) = nec_pop(cpu); W(BP) = nec_pop(cpu); (void)nec_pop(cpu);",
                 "W(BW) = nec_pop(cpu); W(DW) = nec_pop(cpu); W(CW) = nec_pop(cpu); W(AW) = nec_pop(cpu);",
                 f"CLK({col(75, 43, 22, 82)});"])
            return o
        if op == 0x62:   # CHKIND (may trap)
            if ins.has_mem:
                self.ea_setup(ins, o)
                o.append("int16_t lo = (int16_t)RD16(ea);")
                o.append("int16_t hi = (int16_t)RD16((ea - eo) + (uint16_t)(eo + 2));")
            else:
                raise Unsupported("chkind reg form")
            o.append(f"int16_t t = (int16_t){self.reg(ins, True)};")
            o.append(f"cpu->ip = IPOF(0x{nxt:05x});")
            o.append("int trap = (t < lo || t > hi);")
            o.append("if (trap) nec_interrupt(cpu, 5, NEC_SRC_BRK);")
            o.append(f"CLK({col(20, 20, 20, 29)});")
            o.append(end)
            o.append("if (trap) return;")
            return o
        if op == 0x68:
            fin([f"nec_push(cpu, 0x{ins.imm:04x});", self.clkw(12, 12, 5, 14, 12, 8, 5, 14, "W(SP)")])
            return o
        if op == 0x6A:
            v = (ins.imm - 256 if ins.imm & 0x80 else ins.imm) & 0xFFFF
            fin([f"nec_push(cpu, 0x{v:04x});", self.clkw(11, 11, 5, 13, 11, 7, 3, 13, "W(SP)")])
            return o
        if op in (0x69, 0x6B):
            if ins.has_mem:
                self.ea_setup(ins, o)
            rmr, _ = self.rm(ins, True)
            imm = ins.imm if op == 0x69 else ((ins.imm - 256 if ins.imm & 0x80 else ins.imm) & 0xFFFF)
            o.append(f"uint32_t s = {rmr};")
            o.append(f"{self.reg(ins, True)} = nec_imul16(cpu, s, 0x{imm:04x});")
            if op == 0x69:
                o.append(self.clkm(ins, 42, 42, 12, 40, 52, 48, 16, 47))
            else:
                o.append(self.clkm(ins, 34, 34, 12, 39, 44, 40, 16, 46))
            fin()
            return o
        if op in STRING_OPS:
            if ins.rep is not None:
                o.append(f"cpu->prev_ip = IPOF(0x{ins.addr:05x}); cpu->ip = IPOF(0x{nxt:05x});")
                o.append(f"int more = nec_rep(cpu, {ins.rep}, 0x{op:02x});")
                o.append(end)
                o.append("if (more) return;")
                return o
            fin([f"nec_string_once(cpu, 0x{op:02x});"] +
                (["cpu->seg_prefix = 0;"] if self._prefix_base(ins) else []))
            return o
        if 0x70 <= op <= 0x7F:
            o.append("CHANGE_PC;")
            o.append(f"if ({JCC[op & 15]}) {{")
            o.append(f"\tCLK({col(10, 10, 3, 15) if not self.v25 else 10});")
            o.append("\tCHANGE_PC;")
            o.append("\t" + end)
            o.extend("\t" + l for l in ctx.branch(ins.target, f"(uint16_t)(IPOF(0x{nxt:05x}) + {ins.ip_rel})"))
            o.append("}")
            o.append(f"CLK({col(4, 4, 3, 8)});")
            o.append(end)
            return o
        if op in (0x80, 0x81, 0x82, 0x83):
            word = op in (0x81, 0x83)
            if ins.has_mem:
                self.ea_setup(ins, o)
            rmr, rmw = self.rm(ins, word)
            if op == 0x80:
                src = ins.imm
            elif op == 0x82:
                src = ins.imm & 0xFF   # (BYTE)(int8_t)fetch()
            elif op == 0x81:
                src = ins.imm
            else:
                src = (ins.imm - 256 if ins.imm & 0x80 else ins.imm) & 0xFFFF
            alu = (ins.modrm >> 3) & 7
            fn = (ALU_W if word else ALU_B)[alu]
            if ins.modrm >= 0xC0:
                o.append(f"CLK({col(4, 4, 2, 5) if not word else col(4, 4, 2, 6)});")
            elif alu == 7:
                o.append(f"CLK({col(13, 13, 6, 10)});" if not word else self.clkw(17, 17, 8, 13, 17, 13, 6, 13, "ea"))
            else:
                o.append(f"CLK({col(18, 18, 7, 12)});" if not word else self.clkw(26, 26, 11, 17, 26, 18, 7, 17, "ea"))
            o.append(f"uint32_t d = {rmr};")
            imm = self.soft_imm(ins, f"0x{src:04x}", op == 0x83) if word else f"0x{src:02x}"
            if alu == 7:
                o.append(f"{fn}(cpu, d, {imm});")
            else:
                o.append(rmw(f"{fn}(cpu, d, {imm})"))
            fin()
            return o
        if op in (0x84, 0x85):
            word = op == 0x85
            if ins.has_mem:
                self.ea_setup(ins, o)
            rmr, _ = self.rm(ins, word)
            o.append(f"{'nec_andw' if word else 'nec_andb'}(cpu, {rmr}, {self.reg(ins, word)});")
            o.append(self.clkr(ins, 14, 14, 8, 13, 14, 10, 6, 13, 2, 4) if word else self.clkm(ins, 2, 2, 2, 4, 10, 10, 6, 11))
            fin()
            return o
        if op in (0x86, 0x87):
            word = op == 0x87
            if ins.has_mem:
                self.ea_setup(ins, o)
            rmr, rmw = self.rm(ins, word)
            rg = self.reg(ins, word)
            o.append(f"uint32_t s = {rg}; uint32_t d = {rmr};")
            o.append(f"{rg} = ({'uint16_t' if word else 'uint8_t'})d;")
            o.append(rmw("s"))
            o.append(self.clkr(ins, 24, 24, 12, 17, 24, 16, 8, 17, 3, 3) if word else self.clkm(ins, 3, 3, 3, 3, 16, 18, 8, 13))
            fin()
            return o
        if op in (0x88, 0x89, 0x8A, 0x8B):
            word = op & 1
            if ins.has_mem:
                self.ea_setup(ins, o)
            rmr, rmw = self.rm(ins, bool(word))
            rg = self.reg(ins, bool(word))
            if op in (0x88, 0x89):
                o.append(rmw(rg))
                o.append(self.clkr(ins, 13, 13, 5, 9, 13, 9, 3, 9, 2, 2) if word else self.clkm(ins, 2, 2, 2, 2, 9, 9, 3, 7))
            else:
                o.append(f"{rg} = {rmr};")
                o.append(self.clkr(ins, 15, 15, 7, 11, 15, 11, 5, 11, 2, 2) if word else self.clkm(ins, 2, 2, 2, 2, 11, 11, 5, 9))
            fin()
            return o
        if op == 0x8C:
            if ins.modrm & 0x20:
                fin()
                return o
            if ins.has_mem:
                self.ea_setup(ins, o)
            _, rmw = self.rm(ins, True)
            o.append(rmw(f"S({SREG_OF[(ins.modrm >> 3) & 3]})"))
            o.append(self.clkr(ins, 14, 14, 5, 10, 14, 10, 3, 10, 2, 3))
            fin()
            return o
        if op == 0x8D:
            if ins.has_mem:
                self.ea_setup(ins, o)
                o.append("(void)ea;")
                o.append(f"{self.reg(ins, True)} = eo;")
            o.append(f"CLK({col(4, 4, 2, 5)});")
            fin()
            return o
        if op == 0x8E:
            if ins.has_mem:
                self.ea_setup(ins, o)
            rmr, _ = self.rm(ins, True)
            o.append(f"uint16_t s = {rmr};")
            o.append(self.clkr(ins, 15, 15, 7, 13, 15, 11, 5, 13, 2, 4))
            if not (ins.modrm & 0x20):
                sr = SREG_OF[(ins.modrm >> 3) & 3]
                o.append(f"S({sr}) = s;")
                if sr == "PS":
                    raise Unsupported("mov ps")
            o.append("cpu->no_interrupt = 1;")
            fin()
            return o
        if op == 0x8F:
            o.append("uint16_t v = nec_pop(cpu);")
            if ins.has_mem:
                self.ea_setup(ins, o)
            _, rmw = self.rm(ins, True)
            o.append(rmw("v"))
            o.append(f"CLK({col(21, 21, 21, 19)});")
            fin()
            return o
        if op == 0x90:
            fin([f"CLK({col(3, 3, 3, 4)});"])
            return o
        if 0x91 <= op <= 0x97:
            r = WREG[op & 7]
            fin([f"{{ uint16_t t = W({r}); W({r}) = W(AW); W(AW) = t; }}", f"CLK({col(3, 3, 3, 4)});"])
            return o
        if op == 0x98:
            fin(["B(AH) = (B(AL) & 0x80) ? 0xff : 0;", f"CLK({col(2, 2, 2, 3)});"])
            return o
        if op == 0x99:
            fin(["W(DW) = (B(AH) & 0x80) ? 0xffff : 0;", f"CLK({col(4, 4, 4, 8)});"])
            return o
        if op == 0x9A:
            seg, off = ins.far
            o.append(f"nec_push(cpu, S(PS)); nec_push(cpu, IPOF(0x{nxt:05x}));")
            o.append(f"cpu->ip = 0x{off:04x}; S(PS) = 0x{seg:04x}; CHANGE_PC;")
            o.append(self.clkw(29, 29, 13, 38, 29, 21, 9, 38, "W(SP)"))
            o.append(end)
            o.extend(ctx.exit_ip())
            return o
        if op == 0x9C:
            fin(["nec_pushf(cpu);"])
            return o
        if op == 0x9D:
            o.append("{ uint32_t t = nec_pop(cpu); nec_expand_flags(cpu, t); }")
            o.append(f"CLK({col(12, 8, 5, 14)});")
            o.append("if (cpu->TF) nec_trap_flag(cpu);")
            fin()
            o.extend(ctx.irq_window(nxt))
            return o
        if op == 0x9E:
            fin(["{ uint32_t t = (nec_compress_flags(cpu) & 0xff00) | (B(AH) & 0xd5); nec_expand_flags(cpu, t); }",
                 f"CLK({col(3, 3, 2, 3)});"])
            return o
        if op == 0x9F:
            fin(["B(AH) = (uint8_t)(nec_compress_flags(cpu) & 0xff);", f"CLK({col(3, 3, 2, 2)});"])
            return o
        if op in (0xA0, 0xA1, 0xA2, 0xA3):
            pseg = self._prefix_base(ins) or "DS0"
            a = f"SEGBASE({pseg}) + 0x{ins.imm:04x}"
            if op == 0xA0:
                o.extend([f"B(AL) = RD8({a});", f"CLK({col(10, 10, 5, 9)});"])
            elif op == 0xA1:
                o.extend([f"W(AW) = RD16({a});", self.clkw(14, 14, 7, 11, 14, 10, 5, 11, ins.imm)])
            elif op == 0xA2:
                o.extend([f"WR8({a}, B(AL));", f"CLK({col(9, 9, 3, 7)});"])
            else:
                o.extend([f"WR16({a}, W(AW));", self.clkw(13, 13, 5, 9, 13, 9, 3, 9, ins.imm)])
            fin()
            return o
        if op == 0xA8:
            fin([f"nec_andb(cpu, B(AL), 0x{ins.imm:02x});", f"CLK({col(4, 4, 2, 5)});"])
            return o
        if op == 0xA9:
            fin([f"nec_andw(cpu, W(AW), 0x{ins.imm:04x});", f"CLK({col(4, 4, 2, 6)});"])
            return o
        if 0xB0 <= op <= 0xB7:
            fin([f"B({BREG[op & 7]}) = 0x{ins.imm:02x};", f"CLK({col(4, 4, 2, 5)});"])
            return o
        if 0xB8 <= op <= 0xBF:
            fin([f"W({WREG[op & 7]}) = 0x{ins.imm:04x};", f"CLK({col(4, 4, 2, 6)});"])
            return o
        if op in (0xC0, 0xC1, 0xD0, 0xD1, 0xD2, 0xD3):
            word = op & 1
            if ins.has_mem:
                self.ea_setup(ins, o)
            rmr, rmw = self.rm(ins, bool(word))
            o.append(f"uint32_t v = {rmr};")
            clk = {0xC0: (7, 7, 2, 9, 19, 19, 6, 16), 0xC1: (7, 7, 2, 9, 27, 19, 6, 20),
                   0xD0: (6, 6, 2, 8, 16, 16, 7, 17), 0xD1: (6, 6, 2, 8, 24, 16, 7, 21),
                   0xD2: (7, 7, 2, 11, 19, 19, 6, 20), 0xD3: (7, 7, 2, 11, 27, 19, 6, 24)}[op]
            o.append(self.clkm(ins, *clk))
            operation = (ins.modrm >> 3) & 7
            if op in (0xD0, 0xD1):
                o.append(f"uint32_t r; if (nec_shift(cpu, v, {operation}, 1, {word}, 1, &r)) {{ {rmw('r')} }}")
            elif op in (0xC0, 0xC1):
                if ins.imm:
                    o.append(f"uint32_t r; if (nec_shift(cpu, v, {operation}, {ins.imm}, {word}, 0, &r)) {{ {rmw('r')} }}")
                else:
                    o.append("(void)v;")
            else:
                o.append(f"unsigned n = B(CL); uint32_t r;")
                o.append(f"if (n && nec_shift(cpu, v, {operation}, n, {word}, 0, &r)) {{ {rmw('r')} }}")
            fin()
            return o
        if op in (0xC2, 0xC3):
            o.append("cpu->ip = nec_pop(cpu);")
            if op == 0xC2:
                o.append(f"W(SP) += 0x{ins.imm:04x};")
            o.append("CHANGE_PC;")
            o.append(f"CLK({col(24, 24, 10, 20) if op == 0xC2 else col(19, 19, 10, 20)});")
            o.append(end)
            o.extend(ctx.exit_ip())
            return o
        if op in (0xC4, 0xC5):
            if not ins.has_mem:
                raise Unsupported("les/lds reg form")
            self.ea_setup(ins, o)
            o.append(f"uint16_t t = RD16(ea); {self.reg(ins, True)} = t;")
            o.append(f"S({'DS1' if op == 0xC4 else 'DS0'}) = RD16((ea - eo) + (uint16_t)(eo + 2));")
            o.append(self.clkw(26, 26, 14, 22, 26, 18, 10, 22, "ea"))
            fin()
            return o
        if op in (0xC6, 0xC7):
            word = op == 0xC7
            if ins.has_mem:
                self.ea_setup(ins, o)
            _, rmw = self.rm(ins, word)
            o.append(rmw(self.soft_imm(ins, f"0x{ins.imm:04x}") if word else f"0x{ins.imm:02x}"))
            if ins.modrm >= 0xC0:
                o.append(f"CLK({col(4, 4, 4, 5) if not word else col(4, 4, 4, 6)});")
            else:
                o.append(f"CLK({col(11, 11, 11, 8) if not word else col(15, 15, 15, 8)});")
            fin()
            return o
        if op == 0xC8:
            nb, level = ins.imm, ins.imm2
            o.append(f"CLK({col(23, 23, 23, 27)});")
            o.append("nec_push(cpu, W(BP)); W(BP) = W(SP);")
            o.append(f"W(SP) -= 0x{nb:04x};")
            for i in range(1, level):
                o.append(f"nec_push(cpu, GETMEMW(SS, (uint16_t)(W(BP) - {i * 2}))); CLK({col(16, 16, 16, 19)});")
            if level:
                o.append("nec_push(cpu, W(BP));")
            fin()
            return o
        if op == 0xC9:
            fin(["W(SP) = W(BP); W(BP) = nec_pop(cpu);", f"CLK({col(8, 8, 8, 12)});"])
            return o
        if op in (0xCA, 0xCB):
            o.append("cpu->ip = nec_pop(cpu); S(PS) = nec_pop(cpu);")
            if op == 0xCA:
                o.append(f"W(SP) += 0x{ins.imm:04x};")
            o.append("CHANGE_PC;")
            o.append(f"CLK({col(32, 32, 16, 30) if op == 0xCA else col(29, 29, 16, 29)});")
            o.append(end)
            o.extend(ctx.exit_ip())
            return o
        if op in (0xCC, 0xCD) or (self.v25 and op in (0x63, 0xF1)):
            num = 3 if op == 0xCC else ins.imm
            src = {0xCC: "NEC_SRC_BRK", 0xCD: "NEC_SRC_BRK", 0x63: "NEC_SRC_BRKN", 0xF1: "NEC_SRC_BRKS"}[op]
            o.append(f"cpu->ip = IPOF(0x{nxt:05x});")
            o.append(f"nec_interrupt(cpu, 0x{num:02x}, {src});")
            o.append(f"CLK({col(50, 50, 24, 55) if op == 0xCC else col(50, 50, 24, 56)});")
            o.append(end)
            o.extend(ctx.exit_ip())
            return o
        if op == 0xCE:
            o.append(f"cpu->ip = IPOF(0x{nxt:05x});")
            o.append(f"if (OF) {{ nec_interrupt(cpu, 4, NEC_SRC_BRK); CLK({col(52, 52, 26, 55)}); {end} return; }}")
            o.append("CLK(3);")
            fin()
            return o
        if op == 0xCF:
            o.append("cpu->ip = nec_pop(cpu); S(PS) = nec_pop(cpu);")
            o.append("{ uint32_t t = nec_pop(cpu); nec_expand_flags(cpu, t); }")
            o.append(f"CLK({col(12, 8, 5, 14)});")
            o.append("if (cpu->TF) nec_trap_flag(cpu);")
            o.append("CHANGE_PC;")
            o.append(f"CLK({col(39, 39, 19, 45)});")
            o.append(end)
            o.extend(ctx.exit_ip())
            return o
        if op == 0xD4:
            fin(["B(AH) = B(AL) / 10; B(AL) %= 10; NEC_SZPF_W(W(AW));", f"CLK({col(15, 15, 12, 19)});"])
            return o
        if op == 0xD5:
            fin(["B(AL) = (uint8_t)(B(AL) + B(AH) * 10); NEC_SZPF_B(B(AL)); B(AH) = 0;", f"CLK({col(7, 7, 8, 20)});"])
            return o
        if op == 0xD6:
            fin(["B(AL) = CF ? 0xff : 0x00;", "CLK(3);"])
            return o
        if op == 0xD7:
            pseg = self._prefix_base(ins) or "DS0"
            fin([f"B(AL) = RD8(SEGBASE({pseg}) + ((W(BW) + B(AL)) & 0xffff));", f"CLK({col(9, 9, 5, 10)});"])
            return o
        if 0xD8 <= op <= 0xDF:
            if ins.has_mem:
                self.ea_setup(ins, o)
                o.append("(void)RD8(ea);")
            fin(["CLK(2);"])
            return o
        if op in (0xE0, 0xE1, 0xE2, 0xE3):
            if op == 0xE3:
                cond = "W(CW) == 0"
                o.append(f"if ({cond}) {{")
                o.append(f"\tCLK({col(13, 13, 6, 15)});")
            else:
                o.append("W(CW)--;")
                cond = {0xE0: "!ZF && W(CW)", 0xE1: "ZF && W(CW)", 0xE2: "W(CW)"}[op]
                o.append(f"if ({cond}) {{")
                o.append(f"\tCLK({col(14, 14, 6, 17) if op != 0xE2 else col(13, 13, 6, 17)});")
            o.append("\t" + end)
            o.extend("\t" + l for l in ctx.branch(ins.target, f"(uint16_t)(IPOF(0x{nxt:05x}) + {ins.ip_rel})"))
            o.append("}")
            o.append(f"CLK({col(5, 5, 3, 8)});")
            o.append(end)
            return o
        if op in (0xE4, 0xE5, 0xE6, 0xE7, 0xEC, 0xED, 0xEE, 0xEF):
            port = f"0x{ins.imm:02x}" if op < 0xEC else "W(DW)"
            pimm = ins.imm if op < 0xEC else "W(DW)"
            if op == 0xE4:
                o.extend([f"B(AL) = IN8({port});", f"CLK({col(9, 9, 5, 14)});"])
            elif op == 0xE5:
                o.extend([f"W(AW) = IN16({port});", self.clkw(13, 13, 7, 16, 13, 9, 5, 16, pimm)])
            elif op == 0xE6:
                o.extend([f"OUT8({port}, B(AL));", f"CLK({col(8, 8, 3, 10)});"])
            elif op == 0xE7:
                o.extend([f"OUT16({port}, W(AW));", self.clkw(12, 12, 5, 10, 12, 8, 3, 10, pimm)])
            elif op == 0xEC:
                o.extend([f"B(AL) = IN8({port});", f"CLK({col(8, 8, 5, 13)});"])
            elif op == 0xED:
                o.extend([f"W(AW) = IN16({port});", self.clkw(12, 12, 7, 15, 12, 8, 5, 15, pimm)])
            elif op == 0xEE:
                o.extend([f"OUT8({port}, B(AL));", f"CLK({col(8, 8, 3, 9)});"])
            else:
                o.extend([f"OUT16({port}, W(AW));", self.clkw(12, 12, 5, 9, 12, 8, 3, 9, pimm)])
            fin()
            if op in (0xE6, 0xE7, 0xEE, 0xEF):
                o.extend(ctx.irq_window(nxt))
            return o
        if op == 0xE8:
            o.append(f"nec_push(cpu, IPOF(0x{nxt:05x}));")
            o.append(f"cpu->ip = (uint16_t)(IPOF(0x{nxt:05x}) + {ins.ip_rel}); CHANGE_PC;")
            o.append(f"CLK({col(24, 24, 24, 22)});")
            o.append(end)
            o.extend(ctx.exit_ip())
            return o
        if op in (0xE9, 0xEB):
            if op == 0xE9:
                o.append("CHANGE_PC;")
                o.append(f"CLK({col(15, 15, 15, 12)});")
            else:
                o.append("CLK(12);")
            o.append(end)
            o.extend(ctx.branch(ins.target, f"(uint16_t)(IPOF(0x{nxt:05x}) + {ins.ip_rel})"))
            return o
        if op == 0xEA:
            seg, off = ins.far
            o.append(f"S(PS) = 0x{seg:04x}; cpu->ip = 0x{off:04x}; CHANGE_PC;")
            o.append(f"CLK({col(27, 27, 27, 15)});")
            o.append(end)
            o.extend(ctx.exit_ip())
            return o
        if op == 0xF0:
            fin(["cpu->no_interrupt = 1;", "CLK(2);"])
            return o
        if op == 0xF4:
            o.append(f"cpu->ip = IPOF(0x{nxt:05x});")
            o.append("cpu->halted = 1; cpu->icount = 0;")
            o.append(end)
            o.append("return;")
            return o
        if op == 0xF5:
            fin(["cpu->CarryVal = !CF;", "CLK(2);"])
            return o
        if op in (0xF6, 0xF7):
            word = op == 0xF7
            r = (ins.modrm >> 3) & 7
            if ins.has_mem:
                self.ea_setup(ins, o)
            rmr, rmw = self.rm(ins, word)
            o.append(f"uint32_t t = {rmr};")
            reg = ins.modrm >= 0xC0
            if r == 0:
                if word:
                    o.append(f"t &= 0x{ins.imm:04x}; cpu->CarryVal = cpu->OverVal = cpu->AuxVal = 0; NEC_SZPF_W(t);")
                    o.append(f"CLK({4 if reg else 11});")
                else:
                    o.append(f"t &= 0x{ins.imm:02x}; cpu->CarryVal = cpu->OverVal = cpu->AuxVal = 0; NEC_SZPF_B(t);")
                    o.append(f"CLK({col(4, 4, 4, 7) if reg else col(11, 11, 11, 14)});")
            elif r == 1:
                o.append("(void)t;")
            elif r == 2:
                o.append(rmw("~t"))
                o.append(f"CLK({col(2, 2, 2, 5) if reg else (col(16, 16, 16, 18) if word else col(16, 16, 16, 14))});")
            elif r == 3:
                o.append(rmw(f"{'nec_subw' if word else 'nec_subb'}(cpu, 0, t)"))
                o.append(f"CLK({col(2, 2, 2, 5) if reg else (col(16, 16, 16, 18) if word else col(16, 16, 16, 14))});")
            elif r == 4:
                o.append(f"{'nec_mulu16' if word else 'nec_mulu8'}(cpu, t);")
                o.append(self.clkm(ins, 30, 30, 12, 32, 36, 36, 16, 37) if word else self.clkm(ins, 30, 30, 8, 24, 36, 36, 12, 29))
            elif r == 5:
                o.append(f"{'nec_mul16' if word else 'nec_mul8'}(cpu, t);")
                o.append(self.clkm(ins, 47, 47, 12, 39, 57, 53, 16, 46) if word else self.clkm(ins, 47, 47, 8, 31, 57, 53, 12, 36))
            else:
                fn = {(6, False): "nec_divu8", (7, False): "nec_div8", (6, True): "nec_divu16", (7, True): "nec_div16"}[(r, word)]
                o.append(f"cpu->ip = IPOF(0x{nxt:05x});")
                o.append(f"int trap = {fn}(cpu, t);")
                if word:
                    o.append(self.clkm(ins, 25, 25, 19, 39, 35, 31, 23, 46) if r == 6 else self.clkm(ins, 43, 43, 24, 54, 53, 49, 28, 61))
                else:
                    o.append(self.clkm(ins, 25, 25, 11, 31, 35, 31, 15, 36) if r == 6 else self.clkm(ins, 43, 43, 17, 46, 53, 49, 20, 51))
                o.append(end)
                o.append("if (trap) return;")
                return o
            fin()
            return o
        if op in (0xF8, 0xF9):
            fin([f"cpu->CarryVal = {op & 1};", "CLK(2);"])
            return o
        if op == 0xFA:
            fin(["cpu->IF = 0;", f"CLK({col(2, 2, 2, 4)});"])
            return o
        if op == 0xFB:
            fin(["cpu->IF = 1;", f"CLK({col(2, 2, 2, 12)});"])
            o.extend(ctx.irq_window(nxt))
            return o
        if op in (0xFC, 0xFD):
            fin([f"cpu->DF = {op & 1};", "CLK(2);"])
            return o
        if op == 0xFE:
            r = (ins.modrm >> 3) & 7
            if ins.has_mem:
                self.ea_setup(ins, o)
            rmr, rmw = self.rm(ins, False)
            o.append(f"uint32_t t = {rmr};")
            if r in (0, 1):
                o.append(rmw(f"{'nec_incb' if r == 0 else 'nec_decb'}(cpu, t)"))
                o.append(self.clkm(ins, 2, 2, 2, 5, 16, 16, 7, 14))
            else:
                o.append("(void)t;")
            fin()
            return o
        if op == 0xFF:
            r = (ins.modrm >> 3) & 7
            if ins.has_mem:
                self.ea_setup(ins, o)
            rmr, rmw = self.rm(ins, True)
            o.append(f"uint32_t t = {rmr};")
            reg = ins.modrm >= 0xC0
            if r in (0, 1):
                o.append(rmw(f"{'nec_incw' if r == 0 else 'nec_decw'}(cpu, t)"))
                o.append(self.clkm(ins, 2, 2, 2, 2, 24, 16, 7, 18))
                fin()
                return o
            if r == 2:
                o.append(f"nec_push(cpu, IPOF(0x{nxt:05x})); cpu->ip = (uint16_t)t; CHANGE_PC;")
                o.append(f"CLK({col(16, 16, 16, 22) if reg else col(20, 20, 20, 29)});")
                o.append(end)
                o.extend(ctx.exit_ip())
                return o
            if r == 3:
                if reg:
                    raise Unsupported("call far reg")
                o.append("uint16_t t1 = S(PS);")
                o.append("S(PS) = RD16((ea - eo) + (uint16_t)(eo + 2));")
                o.append(f"nec_push(cpu, t1); nec_push(cpu, IPOF2(0x{nxt:05x}, t1)); cpu->ip = (uint16_t)t; CHANGE_PC;")
                o.append(f"CLK({col(16, 16, 16, 38) if reg else col(26, 26, 26, 39)});")
                o.append(end)
                o.extend(ctx.exit_ip())
                return o
            if r == 4:
                o.append("cpu->ip = (uint16_t)t; CHANGE_PC; CLK(13);")
                o.append(end)
                o.extend(ctx.exit_ip())
                return o
            if r == 5:
                if reg:
                    raise Unsupported("jmp far reg")
                o.append("cpu->ip = (uint16_t)t; S(PS) = RD16((ea - eo) + (uint16_t)(eo + 2)); CHANGE_PC; CLK(15);")
                o.append(end)
                o.extend(ctx.exit_ip())
                return o
            if r == 6:
                if reg and (ins.modrm & 7) == 4:
                    o.append("nec_push(cpu, W(SP));")
                else:
                    o.append("nec_push(cpu, (uint16_t)t);")
                o.append("CLK(4);")
                fin()
                return o
            o.append("(void)t;")
            fin()
            return o
        # invalid opcodes: i_invalid
        if op in (0x63, 0x66, 0x67, 0xF1, 0xD6) or (op in (0x64, 0x65, 0xF2, 0xF3)):
            fin(["CLK(10);"])
            return o
        raise Unsupported(f"opcode {op:02x}")

    def _op0f(self, ins, ctx, o, end):
        sub = ins.sub
        col = self.col
        if 0x10 <= sub <= 0x1F:
            word = sub & 1
            if ins.has_mem:
                self.ea_setup(ins, o)
            rmr, rmw = self.rm(ins, bool(word))
            clk33 = 4
            clk30 = [3, 3, 5, 5, 4, 4, 4, 4, 4, 4, 6, 6, 5, 5, 5, 5][sub & 15]
            o.append(f"uint32_t t = {rmr};")
            o.append(f"CLK({clk30 if self.v25 else clk33});")
            bit = f"(B(CL) & {0xF if word else 0x7})" if sub < 0x18 else str(ins.imm & (0xF if word else 0x7))
            kind = (sub >> 1) & 3
            if kind == 0:
                o.append(f"cpu->ZeroVal = (t & (1u << {bit})) ? 1 : 0; cpu->CarryVal = cpu->OverVal = 0;")
            else:
                opx = {1: f"t &= ~(1u << {bit});", 2: f"t |= (1u << {bit});", 3: f"t ^= (1u << {bit});"}[kind]
                o.append(opx)
                o.append(rmw("t"))
            o.append(end)
            return o
        if sub in (0x20, 0x22, 0x26):
            o.append(f"nec_bcd4s(cpu, {{0x20: 0, 0x22: 1, 0x26: 2}}[{sub}]);" if False else
                     f"nec_bcd4s(cpu, {0 if sub == 0x20 else (1 if sub == 0x22 else 2)});")
            o.append(f"CLK({col(7, 7, 2, 7)});")
            if self._prefix_base(ins):
                o.append("cpu->seg_prefix = 0;")
            o.append(end)
            return o
        if sub in (0x28, 0x2A):
            if ins.has_mem:
                self.ea_setup(ins, o)
            rmr, rmw = self.rm(ins, False)
            if sub == 0x28:
                if self.v25:
                    o.append(f"uint32_t t = {rmr}; t <<= 4; t |= B(AL) & 0xf;")
                    o.append("B(AL) = (uint8_t)((B(AL) & 0xf0) | ((t >> 8) & 0xf)); t &= 0xff;")
                    o.append(rmw("t"))
                else:
                    o.append(f"uint32_t t = ({rmr} << 4) | (B(AL) & 0x0f);")
                    o.append("B(AL) = (uint8_t)((B(AL) & 0xf0) | ((t >> 8) & 0x0f));")
                    o.append(rmw("t"))
                o.append(self.clkm(ins, 13, 13, 9, 17, 28, 28, 15, 21))
            else:
                if self.v25:
                    o.append(f"uint32_t t = {rmr}; uint32_t t2 = (B(AL) & 0xf) << 4;")
                    o.append("B(AL) = (uint8_t)((B(AL) & 0xf0) | (t & 0xf)); t = t2 | (t >> 4);")
                    o.append(rmw("t"))
                else:
                    o.append(f"uint32_t t = {rmr};")
                    o.append("uint32_t t2 = ((B(AL) & 0x0f) << 4) | (t >> 4);")
                    o.append("t = (B(AL) & 0xf0) | (t & 0x0f); B(AL) = (uint8_t)t;")
                    o.append(rmw("t2"))
                o.append(self.clkm(ins, 17, 17, 13, 21, 32, 32, 19, 27))
            o.append(end)
            return o
        if self.v25:
            if sub == 0x25:
                o.append("{ uint32_t t = (W(V25_PSW_SAVE) & 0x7000) >> 8; uint16_t *bank = cpu->rw - (cpu->RB << 4);")
                o.append("S(SS) = bank[t + SS]; W(SP) = bank[t + SP]; }")
                o.append("CLK(16);")
                o.append(end)
                return o
            if sub == 0x95:
                if ins.modrm < 0xC0:
                    raise Unsupported("movspb mem")
                o.append(f"{{ uint32_t t = (W({WREG[ins.modrm & 7]}) & 7) << 4; uint16_t *bank = cpu->rw - (cpu->RB << 4);")
                o.append("bank[t + SS] = S(SS); bank[t + SP] = W(SP); }")
                o.append("CLK(11);")
                o.append(end)
                return o
            if sub == 0x92:
                o.append("v35_fint(cpu); CLK(2); cpu->no_interrupt = 1;")
                o.append(end)
                o.extend(ctx.irq_window(ins.next))
                return o
            if sub == 0x91:
                o.append("{ uint32_t t = (W(V25_PSW_SAVE) & 0x7000) >> 12; cpu->ip = W(V25_PC_SAVE);")
                o.append("nec_expand_flags(cpu, W(V25_PSW_SAVE)); v35_set_rb(cpu, t); }")
                o.append("CHANGE_PC; CLK(12);")
                o.append(end)
                o.extend(ctx.exit_ip())
                return o
            if sub == 0x9C:
                tgt = ins.next + ins.imm3
                o.append(f"uint8_t v = v35_sfr_rd8(cpu, 0x{ins.imm:02x});")
                o.append(f"if (v & 0x{1 << (ins.imm2 & 7):02x}) {{")
                o.append(f"\tv35_sfr_wr8(cpu, 0x{ins.imm:02x}, (uint8_t)(v & ~0x{1 << (ins.imm2 & 7):02x}));")
                o.append("\tCHANGE_PC; CLK(29);")
                o.append("\t" + end)
                o.extend("\t" + l for l in ctx.branch(tgt, f"(uint16_t)(IPOF(0x{ins.next:05x}) + {ins.imm3})"))
                o.append("}")
                o.append("CLK(21);")
                o.append(end)
                return o
            if sub in (0x31, 0x33):
                o.append(end)
                return o
            o.append(end)
            return o
        # V33 only
        if sub in (0x31, 0x33, 0x39, 0x3B):
            raise Unsupported("bitfield INS/EXT")   # interpreter handles these
        if sub == 0xFF:
            o.append("CLK(50);")
            o.append(end)
            return o
        o.append(end)
        return o
