"""NEC V33 / V35 instruction decoder for the static recompiler.

Decodes exactly the bytes MAME's NEC core fetches for each instruction
(fetchop for opcode and prefix bytes, which the V35 decrypts in secure mode;
fetch for everything else) and classifies control flow.
"""
from __future__ import annotations

from dataclasses import dataclass, field
from typing import Callable, Optional

SEG_PREFIX = {0x26: "DS1", 0x2E: "PS", 0x36: "SS", 0x3E: "DS0"}
REP_KIND = {0x64: 0, 0x65: 1, 0xF2: 2, 0xF3: 3}   # REPNC, REPC, REPNE, REPE
STRING_OPS = set(range(0x6C, 0x70)) | {0xA4, 0xA5, 0xA6, 0xA7, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF}

# ops followed by a ModRM byte (main table)
MODRM_OPS = set()
for base in range(0x00, 0x40, 8):
    MODRM_OPS |= {base, base + 1, base + 2, base + 3}
MODRM_OPS |= {0x62, 0x69, 0x6B, 0x80, 0x81, 0x82, 0x83}
MODRM_OPS |= set(range(0x84, 0x90))
MODRM_OPS |= {0xC0, 0xC1, 0xC4, 0xC5, 0xC6, 0xC7, 0xD0, 0xD1, 0xD2, 0xD3}
MODRM_OPS |= set(range(0xD8, 0xE0))
MODRM_OPS |= {0xF6, 0xF7, 0xFE, 0xFF}

IMM8_OPS = {0x04, 0x0C, 0x14, 0x1C, 0x24, 0x2C, 0x34, 0x3C, 0x6A, 0xA8, 0xCD, 0xD4, 0xD5,
            0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xEB} | set(range(0x70, 0x80)) | set(range(0xB0, 0xB8))
IMM16_OPS = {0x05, 0x0D, 0x15, 0x1D, 0x25, 0x2D, 0x35, 0x3D, 0x68, 0xA0, 0xA1, 0xA2, 0xA3, 0xA9,
             0xC2, 0xCA, 0xE8, 0xE9} | set(range(0xB8, 0xC0))


class DecodeError(Exception):
    pass


@dataclass
class Insn:
    addr: int
    length: int = 0
    raw: bytes = b""
    # prefix structure, in execution order: list of ("seg", name) / ("rep", kind)
    prefixes: list = field(default_factory=list)
    rep: Optional[int] = None        # REP kind applying to a string op
    rep_seg: Optional[str] = None    # seg prefix consumed by start_rep
    rep_ignored: bool = False        # REP before a non-string op (the op runs once)
    op: int = 0
    sub: Optional[int] = None        # 0F second byte
    modrm: Optional[int] = None
    disp: int = 0                    # EA displacement (sign handled per mod)
    imm: int = 0
    imm2: int = 0
    imm3: int = 0
    nimm: int = 0
    # control flow
    flow: str = "next"   # next jmp jcc loop call ret ijmp icall fjmp fcall retf iret int hlt interp
    target: Optional[int] = None
    far: Optional[tuple] = None      # (seg, off) of far jmp / call
    ip_rel: Optional[int] = None     # relative displacement of near branches
    note: str = ""

    @property
    def next(self) -> int:
        return self.addr + self.length

    @property
    def has_mem(self) -> bool:
        return self.modrm is not None and self.modrm < 0xC0


class Decoder:
    def __init__(self, read_byte: Callable[[int], int], v25: bool = False,
                 decrypt: Optional[bytes] = None):
        self.read_byte = read_byte
        self.v25 = v25
        self.decrypt = decrypt

    def decode(self, addr: int) -> Insn:
        ins = Insn(addr=addr)
        pos = [addr]
        raw = bytearray()

        def fetch() -> int:
            b = self.read_byte(pos[0])
            if b is None:
                raise DecodeError(f"{pos[0]:05x}: outside code")
            raw.append(b)
            pos[0] += 1
            return b

        def fetchop() -> int:
            b = fetch()
            if self.decrypt is not None:
                b = self.decrypt[b]
            return b

        def fetchw() -> int:
            lo = fetch()
            return lo | (fetch() << 8)

        op = fetchop()
        # segment prefixes (i_es & co: each executes the next opcode)
        while True:
            if op in SEG_PREFIX:
                ins.prefixes.append(("seg", SEG_PREFIX[op]))
                op = fetchop()
                continue
            if op in REP_KIND:
                kind = REP_KIND[op]
                nxt = fetchop()
                seg = None
                if nxt in SEG_PREFIX:
                    seg = SEG_PREFIX[nxt]
                    nxt = fetchop()
                if nxt in STRING_OPS:
                    ins.rep = kind
                    ins.rep_seg = seg
                    op = nxt
                    break
                # REP before anything else: the op executes once, with the
                # seg prefix start_rep consumed still in effect
                ins.prefixes.append(("rep", kind))
                if seg:
                    ins.prefixes.append(("seg", seg))
                ins.rep_ignored = True
                op = nxt
                if op in SEG_PREFIX or op in REP_KIND:
                    continue
                break
            break
        ins.op = op

        def modrm_ea():
            m = fetch()
            ins.modrm = m
            mod, rm = m >> 6, m & 7
            if op == 0x8C and (m & 0x20):
                # MAME's i_mov_wsreg logs an invalid segment register and
                # returns before PutRMWord: the displacement is never fetched
                return
            if mod == 0 and rm == 6:
                ins.disp = fetchw()
            elif mod == 1:
                d = fetch()
                ins.disp = d - 256 if d & 0x80 else d
            elif mod == 2:
                d = fetchw()
                ins.disp = d - 65536 if d & 0x8000 else d

        if op == 0x0F:
            sub = fetch()
            ins.sub = sub
            if not self.v25:
                if 0x10 <= sub <= 0x17 or sub in (0x28, 0x2A, 0x31, 0x33):
                    modrm_ea()
                elif 0x18 <= sub <= 0x1F or sub in (0x39, 0x3B):
                    modrm_ea()
                    ins.imm = fetch()
                elif sub in (0xE0, 0xF0):
                    ins.flow = "interp"
                    ins.note = "BRKXA/RETXA"
            else:
                if 0x10 <= sub <= 0x17 or sub in (0x28, 0x2A, 0x2D, 0x94, 0x95):
                    modrm_ea()
                elif 0x18 <= sub <= 0x1F:
                    modrm_ea()
                    ins.imm = fetch()
                elif sub in (0x31, 0x33):
                    ins.imm = fetch()
                elif sub == 0x9C:
                    ins.imm = fetch()
                    ins.imm2 = fetch()
                    d = fetch()
                    ins.imm3 = d - 256 if d & 0x80 else d
                    ins.flow = "btclr"
                elif sub in (0x91,):
                    ins.flow = "retrbi"
                elif sub == 0x94:
                    pass
                elif sub == 0x9E:
                    ins.flow = "interp"
                    ins.note = "STOP"
                if sub in (0x2D, 0x94):
                    ins.flow = "interp"     # register bank switches: interpreter
                    ins.note = "bankswitch"
        elif op in MODRM_OPS:
            modrm_ea()
            if op in (0x80, 0x82, 0x83, 0x6B, 0xC0, 0xC1, 0xC6):
                ins.imm = fetch()
            elif op in (0x81, 0x69, 0xC7):
                ins.imm = fetchw()
            elif op == 0xF6 and (ins.modrm & 0x38) == 0x00:
                ins.imm = fetch()
            elif op == 0xF7 and (ins.modrm & 0x38) == 0x00:
                ins.imm = fetchw()
        elif op in IMM8_OPS:
            ins.imm = fetch()
        elif op in IMM16_OPS:
            ins.imm = fetchw()
        elif op == 0xC8:
            ins.imm = fetchw()
            ins.imm2 = fetch()
        elif op in (0x9A, 0xEA):
            ins.imm = fetchw()
            ins.imm2 = fetchw()
        elif self.v25 and op in (0x63, 0xF1):
            ins.imm = fetch()

        ins.length = pos[0] - addr
        ins.raw = bytes(raw)
        self._classify(ins)
        return ins

    def _classify(self, ins: Insn):
        op = ins.op
        nxt = ins.addr + ins.length
        if ins.flow != "next":
            return

        def rel8(v):
            return v - 256 if v & 0x80 else v

        if 0x70 <= op <= 0x7F:
            ins.flow = "jcc"
            ins.ip_rel = rel8(ins.imm)
        elif op in (0xE0, 0xE1, 0xE2, 0xE3):
            ins.flow = "loop"
            ins.ip_rel = rel8(ins.imm)
        elif op == 0xEB:
            ins.flow = "jmp"
            ins.ip_rel = rel8(ins.imm)
        elif op == 0xE9:
            ins.flow = "jmp"
            ins.ip_rel = ins.imm - 65536 if ins.imm & 0x8000 else ins.imm
        elif op == 0xE8:
            ins.flow = "call"
            ins.ip_rel = ins.imm - 65536 if ins.imm & 0x8000 else ins.imm
        elif op == 0xEA:
            ins.flow = "fjmp"
            ins.far = (ins.imm2, ins.imm)
        elif op == 0x9A:
            ins.flow = "fcall"
            ins.far = (ins.imm2, ins.imm)
        elif op in (0xC2, 0xC3):
            ins.flow = "ret"
        elif op in (0xCA, 0xCB):
            ins.flow = "retf"
        elif op == 0xCF:
            ins.flow = "iret"
        elif op in (0xCC, 0xCD) or (self.v25 and op in (0x63, 0xF1)):
            ins.flow = "int"
        elif op == 0xCE:
            ins.flow = "into"
        elif op == 0xF4:
            ins.flow = "hlt"
        elif op == 0x62:
            ins.flow = "chkind"
        elif op == 0xFF and ins.modrm is not None:
            r = (ins.modrm >> 3) & 7
            if r == 2:
                ins.flow = "icall"
            elif r == 3:
                ins.flow = "ifcall"
            elif r == 4:
                ins.flow = "ijmp"
            elif r == 5:
                ins.flow = "ifjmp"
        elif op in (0xF6, 0xF7) and ins.modrm is not None and (ins.modrm & 0x38) in (0x30, 0x38):
            ins.flow = "div"
        elif op == 0x9B:
            ins.flow = "interp"   # WAIT (poll): rare, interpreter
            ins.note = "WAIT"
        elif op == 0x0F and not self.v25 and ins.sub == 0xFF:
            pass
        if ins.ip_rel is not None:
            # assumes no IP wrap within the code segment
            ins.target = nxt + ins.ip_rel


def disasm_text(ins: Insn) -> str:
    return " ".join(f"{b:02x}" for b in ins.raw)
