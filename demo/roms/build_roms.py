#!/usr/bin/env python3
"""Build Rocket 68 Computer (R68-1) demo ROMs and manifest.json."""

from __future__ import annotations

import argparse
import json
import math
import os
import struct
from pathlib import Path
from typing import Dict, List, Optional, Tuple


# Compact 8x8 monochrome ASCII bitmap font for characters 0x20..0x7E.
# Each glyph is 8 bytes (MSB = leftmost pixel).
FONT_8X8_RAW: Dict[int, Tuple[int, ...]] = {
    0x20: (0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00),  # ' '
    0x21: (0x18, 0x18, 0x18, 0x18, 0x18, 0x00, 0x18, 0x00),  # '!'
    0x22: (0x66, 0x66, 0x24, 0x00, 0x00, 0x00, 0x00, 0x00),  # '"'
    0x23: (0x24, 0x7E, 0x24, 0x24, 0x7E, 0x24, 0x00, 0x00),  # '#'
    0x24: (0x18, 0x3E, 0x58, 0x3C, 0x1A, 0x7C, 0x18, 0x00),  # '$'
    0x25: (0x62, 0x64, 0x08, 0x10, 0x26, 0x46, 0x00, 0x00),  # '%'
    0x26: (0x30, 0x48, 0x30, 0x4A, 0x44, 0x3A, 0x00, 0x00),  # '&'
    0x27: (0x18, 0x18, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00),  # '\''
    0x28: (0x0C, 0x18, 0x30, 0x30, 0x18, 0x0C, 0x00, 0x00),  # '('
    0x29: (0x30, 0x18, 0x0C, 0x0C, 0x18, 0x30, 0x00, 0x00),  # ')'
    0x2A: (0x00, 0x42, 0x24, 0x7E, 0x24, 0x42, 0x00, 0x00),  # '*'
    0x2B: (0x00, 0x18, 0x18, 0x7E, 0x18, 0x18, 0x00, 0x00),  # '+'
    0x2C: (0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x30, 0x00),  # ','
    0x2D: (0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0x00),  # '-'
    0x2E: (0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x00),  # '.'
    0x2F: (0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x00, 0x00),  # '/'
    0x30: (0x3C, 0x66, 0x6E, 0x76, 0x66, 0x3C, 0x00, 0x00),  # '0'
    0x31: (0x18, 0x38, 0x18, 0x18, 0x18, 0x7E, 0x00, 0x00),  # '1'
    0x32: (0x3C, 0x66, 0x0C, 0x18, 0x30, 0x7E, 0x00, 0x00),  # '2'
    0x33: (0x3C, 0x66, 0x1C, 0x06, 0x66, 0x3C, 0x00, 0x00),  # '3'
    0x34: (0x0C, 0x1C, 0x3C, 0x6C, 0x7E, 0x0C, 0x00, 0x00),  # '4'
    0x35: (0x7E, 0x60, 0x7C, 0x06, 0x66, 0x3C, 0x00, 0x00),  # '5'
    0x36: (0x3C, 0x60, 0x7C, 0x66, 0x66, 0x3C, 0x00, 0x00),  # '6'
    0x37: (0x7E, 0x06, 0x0C, 0x18, 0x30, 0x30, 0x00, 0x00),  # '7'
    0x38: (0x3C, 0x66, 0x3C, 0x66, 0x66, 0x3C, 0x00, 0x00),  # '8'
    0x39: (0x3C, 0x66, 0x3E, 0x06, 0x0C, 0x38, 0x00, 0x00),  # '9'
    0x3A: (0x00, 0x18, 0x18, 0x00, 0x18, 0x18, 0x00, 0x00),  # ':'
    0x3B: (0x00, 0x18, 0x18, 0x00, 0x18, 0x18, 0x30, 0x00),  # ';'
    0x3C: (0x0C, 0x18, 0x30, 0x18, 0x0C, 0x00, 0x00, 0x00),  # '<'
    0x3D: (0x00, 0x00, 0x7E, 0x00, 0x7E, 0x00, 0x00, 0x00),  # '='
    0x3E: (0x30, 0x18, 0x0C, 0x18, 0x30, 0x00, 0x00, 0x00),  # '>'
    0x3F: (0x3C, 0x66, 0x0C, 0x18, 0x00, 0x18, 0x00, 0x00),  # '?'
    0x40: (0x3C, 0x66, 0x6E, 0x6A, 0x60, 0x3C, 0x00, 0x00),  # '@'
    0x41: (0x18, 0x3C, 0x66, 0x7E, 0x66, 0x66, 0x00, 0x00),  # 'A'
    0x42: (0x7C, 0x66, 0x7C, 0x66, 0x66, 0x7C, 0x00, 0x00),  # 'B'
    0x43: (0x3C, 0x66, 0x60, 0x60, 0x66, 0x3C, 0x00, 0x00),  # 'C'
    0x44: (0x78, 0x6C, 0x66, 0x66, 0x6C, 0x78, 0x00, 0x00),  # 'D'
    0x45: (0x7E, 0x60, 0x7C, 0x60, 0x60, 0x7E, 0x00, 0x00),  # 'E'
    0x46: (0x7E, 0x60, 0x7C, 0x60, 0x60, 0x60, 0x00, 0x00),  # 'F'
    0x47: (0x3C, 0x66, 0x60, 0x6E, 0x66, 0x3E, 0x00, 0x00),  # 'G'
    0x48: (0x66, 0x66, 0x7E, 0x66, 0x66, 0x66, 0x00, 0x00),  # 'H'
    0x49: (0x3C, 0x18, 0x18, 0x18, 0x18, 0x3C, 0x00, 0x00),  # 'I'
    0x4A: (0x1E, 0x0C, 0x0C, 0x0C, 0x6C, 0x38, 0x00, 0x00),  # 'J'
    0x4B: (0x66, 0x6C, 0x78, 0x6C, 0x66, 0x66, 0x00, 0x00),  # 'K'
    0x4C: (0x60, 0x60, 0x60, 0x60, 0x60, 0x7E, 0x00, 0x00),  # 'L'
    0x4D: (0x63, 0x77, 0x7F, 0x6B, 0x63, 0x63, 0x00, 0x00),  # 'M'
    0x4E: (0x66, 0x76, 0x7E, 0x6E, 0x66, 0x66, 0x00, 0x00),  # 'N'
    0x4F: (0x3C, 0x66, 0x66, 0x66, 0x66, 0x3C, 0x00, 0x00),  # 'O'
    0x50: (0x7C, 0x66, 0x66, 0x7C, 0x60, 0x60, 0x00, 0x00),  # 'P'
    0x51: (0x3C, 0x66, 0x66, 0x6A, 0x6C, 0x36, 0x00, 0x00),  # 'Q'
    0x52: (0x7C, 0x66, 0x66, 0x7C, 0x6C, 0x66, 0x00, 0x00),  # 'R'
    0x53: (0x3C, 0x60, 0x3C, 0x06, 0x06, 0x3C, 0x00, 0x00),  # 'S'
    0x54: (0x7E, 0x18, 0x18, 0x18, 0x18, 0x18, 0x00, 0x00),  # 'T'
    0x55: (0x66, 0x66, 0x66, 0x66, 0x66, 0x3C, 0x00, 0x00),  # 'U'
    0x56: (0x66, 0x66, 0x66, 0x3C, 0x3C, 0x18, 0x00, 0x00),  # 'V'
    0x57: (0x63, 0x63, 0x6B, 0x7F, 0x77, 0x63, 0x00, 0x00),  # 'W'
    0x58: (0x66, 0x3C, 0x18, 0x3C, 0x66, 0x66, 0x00, 0x00),  # 'X'
    0x59: (0x66, 0x66, 0x3C, 0x18, 0x18, 0x18, 0x00, 0x00),  # 'Y'
    0x5A: (0x7E, 0x0C, 0x18, 0x30, 0x60, 0x7E, 0x00, 0x00),  # 'Z'
    0x5B: (0x3C, 0x30, 0x30, 0x30, 0x30, 0x3C, 0x00, 0x00),  # '['
    0x5C: (0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x00, 0x00),  # '\\'
    0x5D: (0x3C, 0x0C, 0x0C, 0x0C, 0x0C, 0x3C, 0x00, 0x00),  # ']'
    0x5E: (0x18, 0x3C, 0x66, 0x00, 0x00, 0x00, 0x00, 0x00),  # '^'
    0x5F: (0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7E, 0x00),  # '_'
    0x60: (0x30, 0x18, 0x0C, 0x00, 0x00, 0x00, 0x00, 0x00),  # '`'
    0x61: (0x00, 0x3C, 0x06, 0x3E, 0x66, 0x3E, 0x00, 0x00),  # 'a'
    0x62: (0x60, 0x7C, 0x66, 0x66, 0x66, 0x7C, 0x00, 0x00),  # 'b'
    0x63: (0x00, 0x3C, 0x60, 0x60, 0x60, 0x3C, 0x00, 0x00),  # 'c'
    0x64: (0x06, 0x3E, 0x66, 0x66, 0x66, 0x3E, 0x00, 0x00),  # 'd'
    0x65: (0x00, 0x3C, 0x66, 0x7E, 0x60, 0x3C, 0x00, 0x00),  # 'e'
    0x66: (0x1C, 0x30, 0x7C, 0x30, 0x30, 0x30, 0x00, 0x00),  # 'f'
    0x67: (0x00, 0x3E, 0x66, 0x66, 0x3E, 0x06, 0x3C, 0x00),  # 'g'
    0x68: (0x60, 0x7C, 0x66, 0x66, 0x66, 0x66, 0x00, 0x00),  # 'h'
    0x69: (0x18, 0x00, 0x38, 0x18, 0x18, 0x3C, 0x00, 0x00),  # 'i'
    0x6A: (0x0C, 0x00, 0x1C, 0x0C, 0x0C, 0x6C, 0x38, 0x00),  # 'j'
    0x6B: (0x60, 0x66, 0x6C, 0x78, 0x6C, 0x66, 0x00, 0x00),  # 'k'
    0x6C: (0x38, 0x18, 0x18, 0x18, 0x18, 0x3C, 0x00, 0x00),  # 'l'
    0x6D: (0x00, 0x6C, 0x7E, 0x6A, 0x6A, 0x6A, 0x00, 0x00),  # 'm'
    0x6E: (0x00, 0x7C, 0x66, 0x66, 0x66, 0x66, 0x00, 0x00),  # 'n'
    0x6F: (0x00, 0x3C, 0x66, 0x66, 0x66, 0x3C, 0x00, 0x00),  # 'o'
    0x70: (0x00, 0x7C, 0x66, 0x66, 0x7C, 0x60, 0x60, 0x00),  # 'p'
    0x71: (0x00, 0x3E, 0x66, 0x66, 0x3E, 0x06, 0x06, 0x00),  # 'q'
    0x72: (0x00, 0x6C, 0x76, 0x60, 0x60, 0x60, 0x00, 0x00),  # 'r'
    0x73: (0x00, 0x3E, 0x60, 0x3C, 0x06, 0x7C, 0x00, 0x00),  # 's'
    0x74: (0x30, 0x7C, 0x30, 0x30, 0x30, 0x1C, 0x00, 0x00),  # 't'
    0x75: (0x00, 0x66, 0x66, 0x66, 0x66, 0x3E, 0x00, 0x00),  # 'u'
    0x76: (0x00, 0x66, 0x66, 0x66, 0x3C, 0x18, 0x00, 0x00),  # 'v'
    0x77: (0x00, 0x63, 0x63, 0x6B, 0x7F, 0x36, 0x00, 0x00),  # 'w'
    0x78: (0x00, 0x66, 0x3C, 0x18, 0x3C, 0x66, 0x00, 0x00),  # 'x'
    0x79: (0x00, 0x66, 0x66, 0x3E, 0x06, 0x3C, 0x00, 0x00),  # 'y'
    0x7A: (0x00, 0x7E, 0x0C, 0x18, 0x30, 0x7E, 0x00, 0x00),  # 'z'
    0x7B: (0x1C, 0x30, 0x60, 0x30, 0x1C, 0x00, 0x00, 0x00),  # '{'
    0x7C: (0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x00, 0x00),  # '|'
    0x7D: (0x38, 0x0C, 0x06, 0x0C, 0x38, 0x00, 0x00, 0x00),  # '}'
    0x7E: (0x00, 0x32, 0x4C, 0x00, 0x00, 0x00, 0x00, 0x00),  # '~'
}


def font_bytes() -> bytes:
    out = bytearray()
    for code in range(0x20, 0x7F):
        out.extend(FONT_8X8_RAW[code])
    return bytes(out)


# Effective address helpers: return (mode, reg, extra_words)
def ea_dn(reg: int) -> Tuple[int, int, List[int]]:
    return (0, reg & 7, [])


def ea_an(reg: int) -> Tuple[int, int, List[int]]:
    return (1, reg & 7, [])


def ea_ind(reg: int) -> Tuple[int, int, List[int]]:
    return (2, reg & 7, [])


def ea_postinc(reg: int) -> Tuple[int, int, List[int]]:
    return (3, reg & 7, [])


def ea_predec(reg: int) -> Tuple[int, int, List[int]]:
    return (4, reg & 7, [])


def ea_disp(reg: int, disp: int) -> Tuple[int, int, List[int]]:
    return (5, reg & 7, [disp & 0xFFFF])


def ea_index(reg: int, idx_reg: int, idx_is_a: bool = False, idx_long: bool = False, disp: int = 0) -> Tuple[int, int, List[int]]:
    ext = ((1 if idx_is_a else 0) << 15) | ((idx_reg & 7) << 12) | ((1 if idx_long else 0) << 11) | (disp & 0xFF)
    return (6, reg & 7, [ext])


def ea_abs_w(addr: int) -> Tuple[int, int, List[int]]:
    return (7, 0, [addr & 0xFFFF])


def ea_abs_l(addr: int) -> Tuple[int, int, List[int]]:
    return (7, 1, [(addr >> 16) & 0xFFFF, addr & 0xFFFF])


def ea_imm_w(val: int) -> Tuple[int, int, List[int]]:
    return (7, 4, [val & 0xFFFF])


def ea_imm_l(val: int) -> Tuple[int, int, List[int]]:
    return (7, 4, [(val >> 16) & 0xFFFF, val & 0xFFFF])


COND_CODES = {
    "T": 0x0,
    "F": 0x1,
    "HI": 0x2,
    "LS": 0x3,
    "CC": 0x4,
    "HS": 0x4,
    "CS": 0x5,
    "LO": 0x5,
    "NE": 0x6,
    "EQ": 0x7,
    "VC": 0x8,
    "VS": 0x9,
    "PL": 0xA,
    "MI": 0xB,
    "GE": 0xC,
    "LT": 0xD,
    "GT": 0xE,
    "LE": 0xF,
}

SIZE_BITS = {"B": 0, "W": 1, "L": 2}
MOVE_SIZE_BITS = {"B": 1, "W": 3, "L": 2}


class Asm68k:
    """Two-pass Motorola 68000 symbolic assembler."""

    def __init__(self) -> None:
        self.ops: List[Tuple] = []
        self.labels: Dict[str, int] = {}
        self.pass_num: int = 1
        self.pc: int = 0
        self.buf = bytearray()

    def _emit_b(self, val: int) -> None:
        if self.pass_num == 2:
            self.buf.append(val & 0xFF)
        self.pc += 1

    def _emit_w(self, val: int) -> None:
        if self.pass_num == 2:
            self.buf.extend(struct.pack(">H", val & 0xFFFF))
        self.pc += 2

    def _emit_l(self, val: int) -> None:
        if self.pass_num == 2:
            self.buf.extend(struct.pack(">I", val & 0xFFFFFFFF))
        self.pc += 4

    def _emit_words(self, words: List[int]) -> None:
        for w in words:
            self._emit_w(w)

    def _resolve(self, target) -> int:
        if isinstance(target, int):
            return target
        if self.pass_num == 1:
            return self.labels.get(target, self.pc + 4)
        if target not in self.labels:
            raise KeyError(f"Undefined label: {target}")
        return self.labels[target]

    def label(self, name: str) -> None:
        self.ops.append(("label", name))

    def org(self, addr: int) -> None:
        self.ops.append(("org", addr))

    def align(self, boundary: int = 2) -> None:
        self.ops.append(("align", boundary))

    def dc_b(self, *vals: int) -> None:
        self.ops.append(("dc_b", vals))

    def dc_w(self, *vals) -> None:
        self.ops.append(("dc_w", vals))

    def dc_l(self, *vals) -> None:
        self.ops.append(("dc_l", vals))

    def dc_bytes(self, data: bytes) -> None:
        self.ops.append(("dc_bytes", data))

    def asciz(self, text: str) -> None:
        self.ops.append(("dc_bytes", text.encode("ascii") + b"\x00"))

    def emit_vectors(
        self,
        ssp: int,
        entry: str,
        irq2: Optional[str] = None,
        irq4: Optional[str] = None,
        default_vec: str = "default_rte",
    ) -> None:
        self.dc_l(ssp, entry)
        for vec in range(2, 64):
            if vec == 26 and irq2 is not None:
                self.dc_l(irq2)
            elif vec == 28 and irq4 is not None:
                self.dc_l(irq4)
            else:
                self.dc_l(default_vec)

    # Instruction emitters
    def nop(self) -> None:
        self.ops.append(("w", 0x4E71))

    def rts(self) -> None:
        self.ops.append(("w", 0x4E75))

    def rte(self) -> None:
        self.ops.append(("w", 0x4E73))

    def stop(self, sr: int = 0x2000) -> None:
        self.ops.append(("w_imm16", 0x4E72, sr))

    def move_sr_ea(self, ea: Tuple[int, int, List[int]]) -> None:
        mode, reg, extra = ea
        self.ops.append(("ea", 0x40C0 | (mode << 3) | reg, extra))

    def move_to_sr(self, ea: Tuple[int, int, List[int]]) -> None:
        mode, reg, extra = ea
        self.ops.append(("ea", 0x46C0 | (mode << 3) | reg, extra))

    def moveq(self, imm8: int, dn: int) -> None:
        self.ops.append(("w", 0x7000 | ((dn & 7) << 9) | (imm8 & 0xFF)))

    def move(self, size: str, src: Tuple[int, int, List[int]], dst: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = src
        dm, dr, d_ex = dst
        sz = MOVE_SIZE_BITS[size]
        op = (sz << 12) | ((dr & 7) << 9) | ((dm & 7) << 6) | ((sm & 7) << 3) | (sr & 7)
        self.ops.append(("ea2", op, s_ex, d_ex))

    def movea(self, size: str, src: Tuple[int, int, List[int]], an: int) -> None:
        sm, sr, s_ex = src
        sz = 3 if size == "W" else 2
        op = (sz << 12) | ((an & 7) << 9) | (1 << 6) | ((sm & 7) << 3) | (sr & 7)
        self.ops.append(("ea", op, s_ex))

    def lea(self, target_or_ea, an: int) -> None:
        if isinstance(target_or_ea, str):
            self.ops.append(("lea_lbl", target_or_ea, an))
        else:
            sm, sr, s_ex = target_or_ea
            op = 0x41C0 | ((an & 7) << 9) | ((sm & 7) << 3) | (sr & 7)
            self.ops.append(("ea", op, s_ex))

    def pea(self, ea: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = ea
        self.ops.append(("ea", 0x4840 | (sm << 3) | sr, s_ex))

    def movem_save(self, size: str, d_mask: int, a_mask: int, ea: Tuple[int, int, List[int]]) -> None:
        # d_mask: bit i = Di, a_mask: bit i = Ai. Reverses mask automatically for -(An).
        sm, sr, s_ex = ea
        sz = 1 if size == "L" else 0
        mask16 = ((a_mask & 0xFF) << 8) | (d_mask & 0xFF)
        if sm == 4:
            rev = 0
            for i in range(16):
                if mask16 & (1 << i):
                    rev |= 1 << (15 - i)
            mask16 = rev
        op = 0x4880 | (sz << 6) | (sm << 3) | sr
        self.ops.append(("ea_mask", op, mask16, s_ex))

    def movem_restore(self, size: str, d_mask: int, a_mask: int, ea: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = ea
        sz = 1 if size == "L" else 0
        mask16 = ((a_mask & 0xFF) << 8) | (d_mask & 0xFF)
        op = 0x4C80 | (sz << 6) | (sm << 3) | sr
        self.ops.append(("ea_mask", op, mask16, s_ex))

    def clr(self, size: str, ea: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = ea
        op = 0x4200 | (SIZE_BITS[size] << 6) | (sm << 3) | sr
        self.ops.append(("ea", op, s_ex))

    def tst(self, size: str, ea: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = ea
        op = 0x4A00 | (SIZE_BITS[size] << 6) | (sm << 3) | sr
        self.ops.append(("ea", op, s_ex))

    def neg(self, size: str, ea: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = ea
        op = 0x4400 | (SIZE_BITS[size] << 6) | (sm << 3) | sr
        self.ops.append(("ea", op, s_ex))

    def ext(self, size: str, dn: int) -> None:
        opmode = 2 if size == "W" else 3
        self.ops.append(("w", 0x4800 | (opmode << 6) | (dn & 7)))

    def swap(self, dn: int) -> None:
        self.ops.append(("w", 0x4840 | (dn & 7)))

    def add(self, size: str, src: Tuple[int, int, List[int]], dn: int, to_mem: bool = False) -> None:
        sm, sr, s_ex = src
        opmode = SIZE_BITS[size] | (4 if to_mem else 0)
        op = 0xD000 | ((dn & 7) << 9) | (opmode << 6) | (sm << 3) | sr
        self.ops.append(("ea", op, s_ex))

    def adda(self, size: str, src: Tuple[int, int, List[int]], an: int) -> None:
        sm, sr, s_ex = src
        opmode = 3 if size == "W" else 7
        op = 0xD000 | ((an & 7) << 9) | (opmode << 6) | (sm << 3) | sr
        self.ops.append(("ea", op, s_ex))

    def sub(self, size: str, src: Tuple[int, int, List[int]], dn: int, to_mem: bool = False) -> None:
        sm, sr, s_ex = src
        opmode = SIZE_BITS[size] | (4 if to_mem else 0)
        op = 0x9000 | ((dn & 7) << 9) | (opmode << 6) | (sm << 3) | sr
        self.ops.append(("ea", op, s_ex))

    def suba(self, size: str, src: Tuple[int, int, List[int]], an: int) -> None:
        sm, sr, s_ex = src
        opmode = 3 if size == "W" else 7
        op = 0x9000 | ((an & 7) << 9) | (opmode << 6) | (sm << 3) | sr
        self.ops.append(("ea", op, s_ex))

    def addq(self, size: str, imm: int, ea: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = ea
        data = imm & 7
        op = 0x5000 | (data << 9) | (SIZE_BITS[size] << 6) | (sm << 3) | sr
        self.ops.append(("ea", op, s_ex))

    def subq(self, size: str, imm: int, ea: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = ea
        data = imm & 7
        op = 0x5100 | (data << 9) | (SIZE_BITS[size] << 6) | (sm << 3) | sr
        self.ops.append(("ea", op, s_ex))

    def addi(self, size: str, imm: int, ea: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = ea
        op = 0x0600 | (SIZE_BITS[size] << 6) | (sm << 3) | sr
        imm_words = [(imm >> 16) & 0xFFFF, imm & 0xFFFF] if size == "L" else [imm & 0xFFFF]
        self.ops.append(("ea2", op, imm_words, s_ex))

    def subi(self, size: str, imm: int, ea: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = ea
        op = 0x0400 | (SIZE_BITS[size] << 6) | (sm << 3) | sr
        imm_words = [(imm >> 16) & 0xFFFF, imm & 0xFFFF] if size == "L" else [imm & 0xFFFF]
        self.ops.append(("ea2", op, imm_words, s_ex))

    def cmp(self, size: str, src: Tuple[int, int, List[int]], dn: int) -> None:
        sm, sr, s_ex = src
        op = 0xB000 | ((dn & 7) << 9) | (SIZE_BITS[size] << 6) | (sm << 3) | sr
        self.ops.append(("ea", op, s_ex))

    def cmpi(self, size: str, imm: int, ea: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = ea
        op = 0x0C00 | (SIZE_BITS[size] << 6) | (sm << 3) | sr
        imm_words = [(imm >> 16) & 0xFFFF, imm & 0xFFFF] if size == "L" else [imm & 0xFFFF]
        self.ops.append(("ea2", op, imm_words, s_ex))

    def and_(self, size: str, src: Tuple[int, int, List[int]], dn: int, to_mem: bool = False) -> None:
        sm, sr, s_ex = src
        opmode = SIZE_BITS[size] | (4 if to_mem else 0)
        op = 0xC000 | ((dn & 7) << 9) | (opmode << 6) | (sm << 3) | sr
        self.ops.append(("ea", op, s_ex))

    def andi(self, size: str, imm: int, ea: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = ea
        op = 0x0200 | (SIZE_BITS[size] << 6) | (sm << 3) | sr
        imm_words = [(imm >> 16) & 0xFFFF, imm & 0xFFFF] if size == "L" else [imm & 0xFFFF]
        self.ops.append(("ea2", op, imm_words, s_ex))

    def or_(self, size: str, src: Tuple[int, int, List[int]], dn: int, to_mem: bool = False) -> None:
        sm, sr, s_ex = src
        opmode = SIZE_BITS[size] | (4 if to_mem else 0)
        op = 0x8000 | ((dn & 7) << 9) | (opmode << 6) | (sm << 3) | sr
        self.ops.append(("ea", op, s_ex))

    def ori(self, size: str, imm: int, ea: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = ea
        op = 0x0000 | (SIZE_BITS[size] << 6) | (sm << 3) | sr
        imm_words = [(imm >> 16) & 0xFFFF, imm & 0xFFFF] if size == "L" else [imm & 0xFFFF]
        self.ops.append(("ea2", op, imm_words, s_ex))

    def eor(self, size: str, dn: int, dst: Tuple[int, int, List[int]]) -> None:
        dm, dr, d_ex = dst
        opmode = SIZE_BITS[size] | 4
        op = 0xB000 | ((dn & 7) << 9) | (opmode << 6) | (dm << 3) | dr
        self.ops.append(("ea", op, d_ex))

    def mulu(self, src: Tuple[int, int, List[int]], dn: int) -> None:
        sm, sr, s_ex = src
        op = 0xC0C0 | ((dn & 7) << 9) | (sm << 3) | sr
        self.ops.append(("ea", op, s_ex))

    def muls(self, src: Tuple[int, int, List[int]], dn: int) -> None:
        sm, sr, s_ex = src
        op = 0xC1C0 | ((dn & 7) << 9) | (sm << 3) | sr
        self.ops.append(("ea", op, s_ex))

    def divu(self, src: Tuple[int, int, List[int]], dn: int) -> None:
        sm, sr, s_ex = src
        op = 0x80C0 | ((dn & 7) << 9) | (sm << 3) | sr
        self.ops.append(("ea", op, s_ex))

    def shift_imm(self, kind: str, direction: str, size: str, count: int, dn: int) -> None:
        # kind: AS=0, LS=1, ROX=2, RO=3; direction: R=0, L=1
        kinds = {"AS": 0, "LS": 1, "ROX": 2, "RO": 3}
        dr = 1 if direction == "L" else 0
        rem = count
        while rem > 0:
            step = 8 if rem >= 8 else rem
            c = step & 7  # 8 encodes as 0 in 68k quick-shift instructions
            op = 0xE000 | (c << 9) | (dr << 8) | (SIZE_BITS[size] << 6) | (kinds[kind] << 3) | (dn & 7)
            self.ops.append(("w", op))
            rem -= step

    def lsl_imm(self, size: str, count: int, dn: int) -> None:
        self.shift_imm("LS", "L", size, count, dn)

    def lsr_imm(self, size: str, count: int, dn: int) -> None:
        self.shift_imm("LS", "R", size, count, dn)

    def asr_imm(self, size: str, count: int, dn: int) -> None:
        self.shift_imm("AS", "R", size, count, dn)

    def asl_imm(self, size: str, count: int, dn: int) -> None:
        self.shift_imm("AS", "L", size, count, dn)

    def btst_imm(self, bit: int, ea: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = ea
        self.ops.append(("ea2", 0x0800 | (sm << 3) | sr, [bit & 0xFF], s_ex))

    def btst_reg(self, bit_dn: int, ea: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = ea
        self.ops.append(("ea", 0x0100 | ((bit_dn & 7) << 9) | (sm << 3) | sr, s_ex))

    def bset_imm(self, bit: int, ea: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = ea
        self.ops.append(("ea2", 0x08C0 | (sm << 3) | sr, [bit & 0xFF], s_ex))

    def bclr_imm(self, bit: int, ea: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = ea
        self.ops.append(("ea2", 0x0880 | (sm << 3) | sr, [bit & 0xFF], s_ex))

    def bra(self, target: str) -> None:
        self.ops.append(("bcc", 0x0, target))

    def bsr(self, target: str) -> None:
        self.ops.append(("bcc", 0x1, target))

    def bcc(self, cond: str, target: str) -> None:
        self.ops.append(("bcc", COND_CODES[cond], target))

    def dbra(self, dn: int, target: str) -> None:
        self.ops.append(("dbcc", 0x1, dn, target))

    def dbcc(self, cond: str, dn: int, target: str) -> None:
        self.ops.append(("dbcc", COND_CODES[cond], dn, target))

    def jsr(self, target_or_ea) -> None:
        if isinstance(target_or_ea, str):
            self.ops.append(("jsr_lbl", target_or_ea))
        else:
            sm, sr, s_ex = target_or_ea
            self.ops.append(("ea", 0x4E80 | (sm << 3) | sr, s_ex))

    def jmp(self, ea: Tuple[int, int, List[int]]) -> None:
        sm, sr, s_ex = ea
        self.ops.append(("ea", 0x4EC0 | (sm << 3) | sr, s_ex))

    def _run_pass(self, pass_num: int) -> None:
        self.pass_num = pass_num
        self.pc = 0
        if pass_num == 2:
            self.buf = bytearray()

        for item in self.ops:
            kind = item[0]
            if kind == "label":
                name = item[1]
                if pass_num == 1:
                    if name in self.labels:
                        raise ValueError(f"Duplicate label: {name}")
                    self.labels[name] = self.pc
            elif kind == "org":
                target = item[1]
                if target < self.pc:
                    raise ValueError(f".org 0x{target:X} is behind PC 0x{self.pc:X}")
                while self.pc < target:
                    self._emit_b(0)
            elif kind == "align":
                b = item[1]
                while (self.pc % b) != 0:
                    self._emit_b(0)
            elif kind == "dc_b":
                for v in item[1]:
                    self._emit_b(v)
            elif kind == "dc_w":
                for v in item[1]:
                    self._emit_w(self._resolve(v))
            elif kind == "dc_l":
                for v in item[1]:
                    self._emit_l(self._resolve(v))
            elif kind == "dc_bytes":
                for b in item[1]:
                    self._emit_b(b)
            elif kind == "w":
                self._emit_w(item[1])
            elif kind == "w_imm16":
                self._emit_w(item[1])
                self._emit_w(item[2])
            elif kind == "ea":
                self._emit_w(item[1])
                self._emit_words(item[2])
            elif kind == "ea2":
                self._emit_w(item[1])
                self._emit_words(item[2])
                self._emit_words(item[3])
            elif kind == "ea_mask":
                self._emit_w(item[1])
                self._emit_w(item[2])
                self._emit_words(item[3])
            elif kind == "lea_lbl":
                target_addr = self._resolve(item[1])
                an = item[2]
                op = 0x41C0 | ((an & 7) << 9) | (7 << 3) | 1
                self._emit_w(op)
                self._emit_l(target_addr)
            elif kind == "jsr_lbl":
                target_addr = self._resolve(item[1])
                op = 0x4E80 | (7 << 3) | 1
                self._emit_w(op)
                self._emit_l(target_addr)
            elif kind == "bcc":
                cc, target = item[1], item[2]
                target_addr = self._resolve(target)
                disp = target_addr - (self.pc + 2)
                if -32768 <= disp <= 32767:
                    # Use 16-bit branch displacement uniformly so pass 1 and pass 2 sizes match.
                    self._emit_w(0x6000 | ((cc & 0xF) << 8))
                    self._emit_w(disp & 0xFFFF)
                else:
                    raise ValueError(f"Branch to {target} out of 16-bit range: {disp}")
            elif kind == "dbcc":
                cc, dn, target = item[1], item[2], item[3]
                target_addr = self._resolve(target)
                disp = target_addr - (self.pc + 2)
                if not (-32768 <= disp <= 32767):
                    raise ValueError(f"DBcc to {target} out of 16-bit range: {disp}")
                self._emit_w(0x50C8 | ((cc & 0xF) << 8) | (dn & 7))
                self._emit_w(disp & 0xFFFF)
            else:
                raise ValueError(f"Unknown op kind: {kind}")

    def assemble(self) -> bytes:
        self.labels.clear()
        self._run_pass(1)
        self._run_pass(2)
        return bytes(self.buf)


# Hardware addresses matching demo/src/machine.h
RAM_STACK = 0x03F000
VRAM_BASE = 0x080000
UART_DATA = 0x0F0000
UART_STATUS = 0x0F0002
UART_CTRL = 0x0F0004
TICK_CYCLES = 0x0F0010
FRAME_COUNT = 0x0F0014
TIMER_CTRL = 0x0F0018
TIMER_STATUS = 0x0F001A
KEYS_STATE = 0x0F0020
LAST_KEY = 0x0F0022
SYS_LEDS = 0x0F0030
SYS_MODEL = 0x0F0032
SYS_RNG = 0x0F0034
PALETTE_BASE = 0x0F0100


def emit_uart_puts(a: Asm68k, prefix: str) -> None:
    """Emit uart_putc (D0=byte) and uart_puts (A0=cstr)."""
    a.label(f"{prefix}_putc")
    a.move("B", ea_dn(0), ea_abs_l(UART_DATA))
    a.rts()

    a.label(f"{prefix}_puts")
    a.label(f"{prefix}_puts_lp")
    a.move("B", ea_postinc(0), ea_dn(0))
    a.bcc("EQ", f"{prefix}_puts_done")
    a.bsr(f"{prefix}_putc")
    a.bra(f"{prefix}_puts_lp")
    a.label(f"{prefix}_puts_done")
    a.rts()


def emit_draw_text(a: Asm68k, prefix: str, font_label: str) -> None:
    """Emit draw_text: A0=cstr, D0=x (px), D1=y (px), D2=fg color, D3=bg color."""
    a.label(f"{prefix}_draw_text")
    a.movem_save("L", 0xFC, 0x1C, ea_predec(7))  # D2-D7, A2-A4
    # A2 = VRAM base + y*256 + x
    a.movea("L", ea_imm_l(VRAM_BASE), 2)
    a.move("L", ea_dn(1), ea_dn(4))
    a.lsl_imm("L", 8, 4)
    a.add("L", ea_dn(4), 2)
    # Wait: add.l d4, a2 is ADDA.L
    a.ops.pop()  # remove accidental add
    a.adda("L", ea_dn(4), 2)
    a.adda("L", ea_dn(0), 2)
    a.lea(font_label, 3)

    a.label(f"{prefix}_char_lp")
    a.moveq(0, 4)
    a.move("B", ea_postinc(0), ea_dn(4))
    a.bcc("EQ", f"{prefix}_text_done")
    a.cmpi("B", 0x20, ea_dn(4))
    a.bcc("LT", f"{prefix}_space_sub")
    a.cmpi("B", 0x7E, ea_dn(4))
    a.bcc("LE", f"{prefix}_glyph_ok")
    a.label(f"{prefix}_space_sub")
    a.moveq(0x20, 4)
    a.label(f"{prefix}_glyph_ok")
    a.subi("L", 0x20, ea_dn(4))
    a.lsl_imm("L", 3, 4)
    a.movea("L", ea_an(3), 4)
    a.adda("L", ea_dn(4), 4)  # A4 = glyph[0..7]

    a.movea("L", ea_an(2), 1)  # A1 = char top-left VRAM ptr
    a.moveq(7, 5)  # 8 rows
    a.label(f"{prefix}_row_lp")
    a.move("B", ea_postinc(4), ea_dn(6))  # row bits
    a.moveq(7, 7)  # 8 cols
    a.label(f"{prefix}_col_lp")
    a.btst_reg(7, ea_dn(6))
    a.bcc("EQ", f"{prefix}_bg_px")
    a.move("B", ea_dn(2), ea_postinc(1))
    a.bra(f"{prefix}_next_col")
    a.label(f"{prefix}_bg_px")
    a.move("B", ea_dn(3), ea_postinc(1))
    a.label(f"{prefix}_next_col")
    a.dbra(7, f"{prefix}_col_lp")
    a.adda("L", ea_imm_l(256 - 8), 1)
    a.dbra(5, f"{prefix}_row_lp")

    a.adda("L", ea_imm_l(8), 2)
    a.bra(f"{prefix}_char_lp")

    a.label(f"{prefix}_text_done")
    a.movem_restore("L", 0xFC, 0x1C, ea_postinc(7))
    a.rts()


def build_plasma_rom() -> bytes:
    a = Asm68k()
    a.emit_vectors(RAM_STACK, "start", irq4="vblank_isr")

    a.label("default_rte")
    a.rte()

    # Level 4 VBlank ISR: clear pending flag, increment frame_ticks, update Knight-Rider LEDs.
    a.label("vblank_isr")
    a.movem_save("L", 0x07, 0x00, ea_predec(7))  # D0-D2
    a.move("B", ea_imm_w(1), ea_abs_l(TIMER_STATUS))
    a.addq("L", 1, ea_abs_l(0x030000))  # frame counter in RAM
    a.move("L", ea_abs_l(0x030000), ea_dn(0))
    a.lsr_imm("L", 2, 0)
    a.andi("L", 0x0F, ea_dn(0))
    a.cmpi("B", 8, ea_dn(0))
    a.bcc("LT", "led_fwd")
    a.moveq(15, 1)
    a.sub("B", ea_dn(0), 1)
    a.move("B", ea_dn(1), ea_dn(0))
    a.label("led_fwd")
    a.moveq(1, 1)
    a.ops.append(("w", 0xE129))  # LSL.B D0, D1
    a.move("B", ea_dn(1), ea_abs_l(SYS_LEDS))
    a.movem_restore("L", 0x07, 0x00, ea_postinc(7))
    a.rte()

    a.label("start")
    a.move_to_sr(ea_imm_w(0x2000))  # enable interrupts
    a.clr("L", ea_abs_l(0x030000))
    a.clr("L", ea_abs_l(0x030004))  # phase
    a.move("L", ea_imm_l(2), ea_abs_l(0x030008))  # speed
    a.clr("L", ea_abs_l(0x03000C))  # color offset
    a.move("B", ea_imm_w(1), ea_abs_l(TIMER_CTRL))

    a.lea("banner_str", 0)
    a.bsr("pl_puts")

    # Draw crisp header bar at top 16 rows
    a.movea("L", ea_imm_l(VRAM_BASE), 0)
    a.move("W", ea_imm_w(256 * 16 // 4 - 1), ea_dn(0))
    a.label("clr_top")
    a.move("L", ea_imm_l(0x01010101), ea_postinc(0))
    a.dbra(0, "clr_top")

    a.lea("title_str", 0)
    a.moveq(8, 0)
    a.moveq(4, 1)
    a.moveq(14, 2)  # yellow
    a.moveq(1, 3)   # dark blue
    a.bsr("pl_draw_text")

    # Main 128x88 plasma loop (rows 16..191 -> 88 doubled rows)
    a.label("main_loop")
    a.move("B", ea_abs_l(KEYS_STATE), ea_dn(0))
    a.btst_imm(2, ea_dn(0))  # Left
    a.bcc("EQ", "chk_right")
    a.move("L", ea_imm_l(1), ea_abs_l(0x030008))
    a.label("chk_right")
    a.btst_imm(3, ea_dn(0))  # Right
    a.bcc("EQ", "chk_up")
    a.move("L", ea_imm_l(5), ea_abs_l(0x030008))
    a.label("chk_up")
    a.btst_imm(0, ea_dn(0))  # Up
    a.bcc("EQ", "chk_dn")
    a.addq("L", 2, ea_abs_l(0x03000C))
    a.label("chk_dn")
    a.btst_imm(1, ea_dn(0))  # Down
    a.bcc("EQ", "do_plasma")
    a.subq("L", 2, ea_abs_l(0x03000C))

    a.label("do_plasma")
    a.move("L", ea_abs_l(0x030008), ea_dn(0))
    a.add("L", ea_dn(0), 0x030004)  # wait: invalid, use abs
    a.ops.pop()
    a.move("L", ea_abs_l(0x030004), ea_dn(1))
    a.add("L", ea_dn(0), 1)
    a.move("L", ea_dn(1), ea_abs_l(0x030004))

    a.lea("sine_tbl", 3)
    a.movea("L", ea_imm_l(VRAM_BASE + 16 * 256), 0)  # even row ptr
    a.movea("L", ea_imm_l(VRAM_BASE + 17 * 256), 1)  # odd row ptr
    a.move("L", ea_abs_l(0x030004), ea_dn(6))  # D6 = phase
    a.move("L", ea_abs_l(0x03000C), ea_dn(7))  # D7 = color_off
    a.moveq(87, 5)  # 88 coarse rows

    a.label("row_loop")
    # y_wave = sine[(y*3 + phase) & 255]
    a.move("L", ea_dn(5), ea_dn(2))
    a.add("L", ea_dn(5), 2)
    a.add("L", ea_dn(5), 2)
    a.add("L", ea_dn(6), 2)
    a.andi("L", 0xFF, ea_dn(2))
    a.moveq(0, 4)
    a.move("B", ea_index(3, 2), ea_dn(4))  # D4 = y_wave

    a.moveq(127, 2)  # 128 coarse cols
    a.label("col_loop")
    # x_idx = (x*2 + phase) & 255
    a.move("L", ea_dn(2), ea_dn(0))
    a.add("L", ea_dn(2), 0)
    a.add("L", ea_dn(6), 0)
    a.andi("L", 0xFF, ea_dn(0))
    a.move("B", ea_index(3, 0), ea_dn(0))  # D0 = sine[x_idx]
    a.add("B", ea_dn(4), 0)  # + y_wave
    a.add("B", ea_dn(7), 0)  # + color_off
    a.andi("W", 0xFF, ea_dn(0))
    # Map 0..255 into palette 16..231 via ((val * 216) >> 8) + 16
    a.mulu(ea_imm_w(216), 0)
    a.lsr_imm("W", 8, 0)
    a.addi("W", 16, ea_dn(0))
    # Duplicate byte into low and high byte of D0.W
    a.move("B", ea_dn(0), ea_dn(3))
    a.lsl_imm("W", 8, 0)
    a.move("B", ea_dn(3), ea_dn(0))
    a.move("W", ea_dn(0), ea_postinc(0))
    a.move("W", ea_dn(0), ea_postinc(1))
    a.dbra(2, "col_loop")

    a.adda("L", ea_imm_l(256), 0)
    a.adda("L", ea_imm_l(256), 1)
    a.dbra(5, "row_loop")
    a.bra("main_loop")

    emit_uart_puts(a, "pl")
    emit_draw_text(a, "pl", "font_tbl")

    a.label("banner_str")
    a.asciz("Rocket 68 Computer (R68-1) - Plasma Demo\r\nControls: Left/Right = speed, Up/Down = palette shift\r\n")
    a.label("title_str")
    a.asciz("ROCKET 68  PLASMA DEMO  60FPS")
    a.align(2)
    a.label("sine_tbl")
    sines = bytes(int((math.sin(2.0 * math.pi * i / 256.0) + 1.0) * 63.5) for i in range(256))
    a.dc_bytes(sines)
    a.align(2)
    a.label("font_tbl")
    a.dc_bytes(font_bytes())
    return a.assemble()


def build_monitor_rom() -> bytes:
    a = Asm68k()
    a.emit_vectors(RAM_STACK, "start", irq4="vblank_isr")

    a.label("default_rte")
    a.rte()

    # VBlank ISR: blink LED 0 every 30 frames.
    a.label("vblank_isr")
    a.movem_save("L", 0x03, 0x00, ea_predec(7))
    a.move("B", ea_imm_w(1), ea_abs_l(TIMER_STATUS))
    a.addq("L", 1, ea_abs_l(0x030000))
    a.move("L", ea_abs_l(0x030000), ea_dn(0))
    a.andi("L", 31, ea_dn(0))
    a.bcc("NE", "vb_done")
    a.move("B", ea_abs_l(SYS_LEDS), ea_dn(1))
    a.moveq(1, 0)
    a.eor("B", 0, ea_dn(1))
    a.move("B", ea_dn(1), ea_abs_l(SYS_LEDS))
    a.label("vb_done")
    a.movem_restore("L", 0x03, 0x00, ea_postinc(7))
    a.rte()

    # RAM workspace: 0x030000 frame_cnt, 0x030100..0x03017F line buffer
    a.label("start")
    a.move_to_sr(ea_imm_w(0x2000))
    a.clr("L", ea_abs_l(0x030000))
    a.move("B", ea_imm_w(1), ea_abs_l(TIMER_CTRL))
    a.bsr("draw_banner")

    a.lea("msg_banner", 0)
    a.bsr("mon_puts")
    a.bsr("cmd_info")

    a.label("prompt_loop")
    a.lea("msg_prompt", 0)
    a.bsr("mon_puts")
    a.movea("L", ea_imm_l(0x030100), 2)
    a.moveq(0, 3)  # length

    a.label("rx_wait")
    a.move("B", ea_abs_l(UART_STATUS), ea_dn(0))
    a.btst_imm(0, ea_dn(0))
    a.bcc("EQ", "rx_wait")
    a.move("B", ea_abs_l(UART_DATA), ea_dn(0))
    a.cmpi("B", 0x0D, ea_dn(0))
    a.bcc("EQ", "got_eol")
    a.cmpi("B", 0x0A, ea_dn(0))
    a.bcc("EQ", "got_eol")
    a.cmpi("B", 0x08, ea_dn(0))
    a.bcc("EQ", "got_bs")
    a.cmpi("B", 0x7F, ea_dn(0))
    a.bcc("EQ", "got_bs")
    a.cmpi("B", 0x20, ea_dn(0))
    a.bcc("LT", "rx_wait")
    a.cmpi("W", 120, ea_dn(3))
    a.bcc("GE", "rx_wait")
    a.move("B", ea_dn(0), ea_postinc(2))
    a.addq("W", 1, ea_dn(3))
    a.bsr("mon_putc")
    a.bra("rx_wait")

    a.label("got_bs")
    a.tst("W", ea_dn(3))
    a.bcc("EQ", "rx_wait")
    a.subq("L", 1, ea_an(2))
    a.subq("W", 1, ea_dn(3))
    a.lea("msg_bs", 0)
    a.bsr("mon_puts")
    a.bra("rx_wait")

    a.label("got_eol")
    a.clr("B", ea_ind(2))
    a.lea("msg_crlf", 0)
    a.bsr("mon_puts")

    # Skip leading spaces
    a.movea("L", ea_imm_l(0x030100), 2)
    a.label("skip_sp")
    a.move("B", ea_ind(2), ea_dn(0))
    a.cmpi("B", 0x20, ea_dn(0))
    a.bcc("NE", "chk_cmd")
    a.addq("L", 1, ea_an(2))
    a.bra("skip_sp")

    a.label("chk_cmd")
    a.tst("B", ea_ind(2))
    a.bcc("EQ", "prompt_loop")

    # Compare command prefix
    a.lea("kw_help", 0)
    a.bsr("match_kw")
    a.bcc("EQ", "do_help")

    a.lea("kw_info", 0)
    a.bsr("match_kw")
    a.bcc("EQ", "do_info")

    a.lea("kw_dump", 0)
    a.bsr("match_kw")
    a.bcc("EQ", "do_dump")

    a.lea("kw_poke", 0)
    a.bsr("match_kw")
    a.bcc("EQ", "do_poke")

    a.lea("kw_leds", 0)
    a.bsr("match_kw")
    a.bcc("EQ", "do_leds")

    a.lea("kw_draw", 0)
    a.bsr("match_kw")
    a.bcc("EQ", "do_draw")

    a.lea("kw_bench", 0)
    a.bsr("match_kw")
    a.bcc("EQ", "do_bench")

    a.lea("kw_clear", 0)
    a.bsr("match_kw")
    a.bcc("EQ", "do_clear")

    a.lea("msg_unknown", 0)
    a.bsr("mon_puts")
    a.bra("prompt_loop")

    a.label("do_help")
    a.lea("msg_help", 0)
    a.bsr("mon_puts")
    a.bra("prompt_loop")

    a.label("do_info")
    a.bsr("cmd_info")
    a.bra("prompt_loop")

    a.label("do_leds")
    a.bsr("parse_hex")
    a.move("B", ea_dn(0), ea_abs_l(SYS_LEDS))
    a.lea("msg_ok", 0)
    a.bsr("mon_puts")
    a.bra("prompt_loop")

    a.label("do_poke")
    a.bsr("parse_hex")
    a.movea("L", ea_dn(0), 3)
    a.bsr("parse_hex")
    a.move("B", ea_dn(0), ea_ind(3))
    a.lea("msg_ok", 0)
    a.bsr("mon_puts")
    a.bra("prompt_loop")

    a.label("do_dump")
    a.bsr("parse_hex")
    a.movea("L", ea_dn(0), 3)
    a.moveq(3, 4)  # 4 rows of 16 bytes
    a.label("dump_row")
    a.move("L", ea_an(3), ea_dn(0))
    a.bsr("put_hex32")
    a.moveq(ord(":"), 0)
    a.bsr("mon_putc")
    a.moveq(ord(" "), 0)
    a.bsr("mon_putc")
    a.moveq(15, 5)
    a.label("dump_byte")
    a.move("B", ea_postinc(3), ea_dn(0))
    a.bsr("put_hex8")
    a.moveq(ord(" "), 0)
    a.bsr("mon_putc")
    a.dbra(5, "dump_byte")
    a.lea("msg_crlf", 0)
    a.bsr("mon_puts")
    a.dbra(4, "dump_row")
    a.bra("prompt_loop")

    a.label("do_draw")
    a.bsr("draw_palette_test")
    a.lea("msg_ok", 0)
    a.bsr("mon_puts")
    a.bra("prompt_loop")

    a.label("do_clear")
    a.movea("L", ea_imm_l(VRAM_BASE), 0)
    a.move("W", ea_imm_w(256 * 192 // 4 - 1), ea_dn(0))
    a.label("clr_all")
    a.clr("L", ea_postinc(0))
    a.dbra(0, "clr_all")
    a.bsr("draw_banner")
    a.bra("prompt_loop")

    a.label("do_bench")
    a.move("L", ea_abs_l(TICK_CYCLES), ea_dn(4))
    a.move("W", ea_imm_w(9999), ea_dn(0))
    a.moveq(1, 1)
    a.moveq(3, 2)
    a.label("bench_lp")
    a.add("L", ea_dn(2), 1)
    a.eor("L", 1, ea_dn(2))
    a.dbra(0, "bench_lp")
    a.move("L", ea_abs_l(TICK_CYCLES), ea_dn(0))
    a.sub("L", ea_dn(4), 0)
    a.move("L", ea_dn(0), ea_dn(4))
    a.lea("msg_bench", 0)
    a.bsr("mon_puts")
    a.move("L", ea_dn(4), ea_dn(0))
    a.bsr("put_hex32")
    a.lea("msg_cycles_nl", 0)
    a.bsr("mon_puts")
    a.bra("prompt_loop")

    # Subroutines
    a.label("cmd_info")
    a.lea("msg_cpu", 0)
    a.bsr("mon_puts")
    a.move("W", ea_abs_l(SYS_MODEL), ea_dn(0))
    a.cmpi("W", 0x6810, ea_dn(0))
    a.bcc("EQ", "is_010")
    a.lea("msg_68000", 0)
    a.bra("pr_cpu")
    a.label("is_010")
    a.lea("msg_68010", 0)
    a.label("pr_cpu")
    a.bsr("mon_puts")
    a.lea("msg_ticks", 0)
    a.bsr("mon_puts")
    a.move("L", ea_abs_l(TICK_CYCLES), ea_dn(0))
    a.bsr("put_hex32")
    a.lea("msg_frames", 0)
    a.bsr("mon_puts")
    a.move("L", ea_abs_l(FRAME_COUNT), ea_dn(0))
    a.bsr("put_hex32")
    a.lea("msg_crlf", 0)
    a.bsr("mon_puts")
    a.rts()

    # match_kw: A0=keyword, A2=cmd line. On match Z=1 and A2 advances past keyword+spaces.
    a.label("match_kw")
    a.movea("L", ea_an(2), 1)
    a.label("mk_lp")
    a.move("B", ea_postinc(0), ea_dn(0))
    a.bcc("EQ", "mk_end")
    a.move("B", ea_postinc(1), ea_dn(1))
    a.cmp("B", ea_dn(1), 0)
    a.bcc("EQ", "mk_lp")
    a.moveq(1, 0)  # Z=0
    a.rts()
    a.label("mk_end")
    a.move("B", ea_ind(1), ea_dn(0))
    a.bcc("EQ", "mk_ok")
    a.cmpi("B", 0x20, ea_dn(0))
    a.bcc("EQ", "mk_ok")
    a.moveq(1, 0)
    a.rts()
    a.label("mk_ok")
    a.movea("L", ea_an(1), 2)
    a.moveq(0, 0)  # Z=1
    a.rts()

    # parse_hex: parses hex from A2 into D0.L, skips leading spaces.
    a.label("parse_hex")
    a.moveq(0, 0)
    a.label("ph_sp")
    a.move("B", ea_ind(2), ea_dn(1))
    a.cmpi("B", 0x20, ea_dn(1))
    a.bcc("NE", "ph_lp")
    a.addq("L", 1, ea_an(2))
    a.bra("ph_sp")
    a.label("ph_lp")
    a.move("B", ea_ind(2), ea_dn(1))
    a.cmpi("B", ord("0"), ea_dn(1))
    a.bcc("LT", "ph_done")
    a.cmpi("B", ord("9"), ea_dn(1))
    a.bcc("LE", "ph_dig")
    a.andi("B", 0xDF, ea_dn(1))
    a.cmpi("B", ord("A"), ea_dn(1))
    a.bcc("LT", "ph_done")
    a.cmpi("B", ord("F"), ea_dn(1))
    a.bcc("GT", "ph_done")
    a.subi("B", ord("A") - 10, ea_dn(1))
    a.bra("ph_acc")
    a.label("ph_dig")
    a.subi("B", ord("0"), ea_dn(1))
    a.label("ph_acc")
    a.lsl_imm("L", 4, 0)
    a.andi("L", 0x0F, ea_dn(1))
    a.or_("L", ea_dn(1), 0)
    a.addq("L", 1, ea_an(2))
    a.bra("ph_lp")
    a.label("ph_done")
    a.rts()

    a.label("put_hex32")
    a.movem_save("L", 0x06, 0x00, ea_predec(7))  # D1-D2
    a.move("L", ea_dn(0), ea_dn(1))
    a.moveq(7, 2)
    a.label("ph32_lp")
    a.move("L", ea_dn(1), ea_dn(0))
    a.ops.append(("w", 0xE198))  # ROL.L #8? No, ROL.L #4, D1:
    a.ops.pop()
    a.shift_imm("RO", "L", "L", 4, 1)
    a.move("L", ea_dn(1), ea_dn(0))
    a.andi("L", 0x0F, ea_dn(0))
    a.cmpi("B", 10, ea_dn(0))
    a.bcc("LT", "ph32_d")
    a.addi("B", ord("A") - 10, ea_dn(0))
    a.bra("ph32_emit")
    a.label("ph32_d")
    a.addi("B", ord("0"), ea_dn(0))
    a.label("ph32_emit")
    a.bsr("mon_putc")
    a.dbra(2, "ph32_lp")
    a.movem_restore("L", 0x06, 0x00, ea_postinc(7))
    a.rts()

    a.label("put_hex8")
    a.movem_save("L", 0x02, 0x00, ea_predec(7))
    a.move("L", ea_dn(0), ea_dn(1))
    a.lsr_imm("B", 4, 0)
    a.andi("L", 0x0F, ea_dn(0))
    a.bsr("put_nib")
    a.move("L", ea_dn(1), ea_dn(0))
    a.andi("L", 0x0F, ea_dn(0))
    a.bsr("put_nib")
    a.movem_restore("L", 0x02, 0x00, ea_postinc(7))
    a.rts()

    a.label("put_nib")
    a.cmpi("B", 10, ea_dn(0))
    a.bcc("LT", "pn_d")
    a.addi("B", ord("A") - 10, ea_dn(0))
    a.bra("mon_putc")
    a.label("pn_d")
    a.addi("B", ord("0"), ea_dn(0))
    a.bra("mon_putc")

    a.label("draw_banner")
    a.lea("vram_title", 0)
    a.moveq(8, 0)
    a.moveq(8, 1)
    a.moveq(14, 2)
    a.moveq(0, 3)
    a.bsr("mon_draw_text")
    a.lea("vram_sub", 0)
    a.moveq(8, 0)
    a.moveq(24, 1)
    a.moveq(11, 2)
    a.moveq(0, 3)
    a.bsr("mon_draw_text")
    a.lea("vram_hint", 0)
    a.moveq(8, 0)
    a.moveq(40, 1)
    a.moveq(7, 2)
    a.moveq(0, 3)
    a.bsr("mon_draw_text")
    a.rts()

    a.label("draw_palette_test")
    a.moveq(0, 4)  # color 0..255
    a.moveq(15, 5)  # 16 rows
    a.label("dp_r")
    a.moveq(15, 6)  # 16 cols
    a.label("dp_c")
    # Fill 8x8 tile at x=64+col*8, y=56+row*8
    a.move("L", ea_imm_l(15), ea_dn(0))
    a.sub("L", ea_dn(5), 0)
    a.lsl_imm("L", 3, 0)
    a.addi("L", 56, ea_dn(0))
    a.lsl_imm("L", 8, 0)
    a.move("L", ea_imm_l(15), ea_dn(1))
    a.sub("L", ea_dn(6), 1)
    a.lsl_imm("L", 3, 1)
    a.addi("L", 64, ea_dn(1))
    a.add("L", ea_dn(1), 0)
    a.movea("L", ea_imm_l(VRAM_BASE), 0)
    a.adda("L", ea_dn(0), 0)
    a.moveq(7, 7)
    a.label("dp_y")
    a.moveq(7, 2)
    a.label("dp_x")
    a.move("B", ea_dn(4), ea_postinc(0))
    a.dbra(2, "dp_x")
    a.adda("L", ea_imm_l(256 - 8), 0)
    a.dbra(7, "dp_y")
    a.addq("B", 1, ea_dn(4))
    a.dbra(6, "dp_c")
    a.dbra(5, "dp_r")
    a.rts()

    emit_uart_puts(a, "mon")
    emit_draw_text(a, "mon", "font_tbl")

    a.label("kw_help")
    a.asciz("help")
    a.label("kw_info")
    a.asciz("info")
    a.label("kw_dump")
    a.asciz("dump")
    a.label("kw_poke")
    a.asciz("poke")
    a.label("kw_leds")
    a.asciz("leds")
    a.label("kw_draw")
    a.asciz("draw")
    a.label("kw_bench")
    a.asciz("bench")
    a.label("kw_clear")
    a.asciz("clear")

    a.label("msg_banner")
    a.asciz("\r\nRocket 68 Monitor v1.0\r\nType 'help' for commands.\r\n")
    a.label("msg_prompt")
    a.asciz("R68> ")
    a.label("msg_bs")
    a.asciz("\b \b")
    a.label("msg_crlf")
    a.asciz("\r\n")
    a.label("msg_ok")
    a.asciz("OK\r\n")
    a.label("msg_unknown")
    a.asciz("Unknown command. Type 'help'.\r\n")
    a.label("msg_help")
    a.asciz(
        "Commands:\r\n"
        "  help            Show this list\r\n"
        "  info            Show CPU model, cycles, and frame count\r\n"
        "  dump <hex>      Dump 64 bytes from address\r\n"
        "  poke <addr> <v> Write byte to address\r\n"
        "  leds <hex>      Set 8-bit SYS_LEDS\r\n"
        "  draw            Draw 256-color palette grid in VRAM\r\n"
        "  bench           Run 10,000-iteration ALU loop\r\n"
        "  clear           Clear VRAM\r\n"
    )
    a.label("msg_cpu")
    a.asciz("CPU: ")
    a.label("msg_68000")
    a.asciz("MC68000")
    a.label("msg_68010")
    a.asciz("MC68010")
    a.label("msg_ticks")
    a.asciz("  Cycles: 0x")
    a.label("msg_frames")
    a.asciz("  Frames: 0x")
    a.label("msg_bench")
    a.asciz("10,000 ALU iterations: 0x")
    a.label("msg_cycles_nl")
    a.asciz(" cycles\r\n")
    a.label("vram_title")
    a.asciz("R68-1 SERIAL MONITOR")
    a.label("vram_sub")
    a.asciz("UART 0x0F0000  VRAM 0x080000")
    a.label("vram_hint")
    a.asciz("TYPE COMMANDS IN CONSOLE BELOW")
    a.align(2)
    a.label("font_tbl")
    a.dc_bytes(font_bytes())
    return a.assemble()


def build_mandelbrot_rom() -> bytes:
    a = Asm68k()
    a.emit_vectors(RAM_STACK, "start")

    a.label("default_rte")
    a.rte()

    # RAM vars: 0x030000 cx (-2048 = -0.5 * 4096), 0x030004 cy (0), 0x030008 step (48)
    a.label("start")
    a.move_to_sr(ea_imm_w(0x2700))
    a.lea("msg_banner", 0)
    a.bsr("mb_puts")

    a.label("reset_view")
    a.move("L", ea_imm_l((-2048) & 0xFFFFFFFF), ea_abs_l(0x030000))  # cx = -0.5
    a.clr("L", ea_abs_l(0x030004))  # cy = 0.0
    a.move("L", ea_imm_l(96), ea_abs_l(0x030008))  # step = 96/4096 (128x96 doubled)

    a.label("render")
    a.move("B", ea_imm_w(0x01), ea_abs_l(SYS_LEDS))
    a.move("L", ea_abs_l(TICK_CYCLES), ea_abs_l(0x030010))
    a.movea("L", ea_imm_l(VRAM_BASE), 0)        # A0 = even row VRAM ptr
    a.movea("L", ea_imm_l(VRAM_BASE + 256), 1)  # A1 = odd row VRAM ptr

    a.move("L", ea_abs_l(0x030008), ea_dn(6))  # D6 = step
    # start_ci = cy - 48 * step
    a.move("L", ea_dn(6), ea_dn(5))
    a.muls(ea_imm_w(48), 5)
    a.move("L", ea_abs_l(0x030004), ea_dn(7))
    a.sub("L", ea_dn(5), 7)  # D7 = ci

    a.move("W", ea_imm_w(95), ea_dn(5))  # 96 coarse rows
    a.label("mb_row")
    # start_cr = cx - 64 * step
    a.move("L", ea_dn(6), ea_dn(4))
    a.muls(ea_imm_w(64), 4)
    a.move("L", ea_abs_l(0x030000), ea_dn(3))
    a.sub("L", ea_dn(4), 3)  # D3 = cr

    a.move("W", ea_imm_w(127), ea_dn(4))  # 128 coarse cols
    a.label("mb_col")
    a.movem_save("L", 0x70, 0x00, ea_predec(7))  # save D4, D5, D6
    a.move("L", ea_dn(3), ea_dn(0))  # zr = cr
    a.move("L", ea_dn(7), ea_dn(1))  # zi = ci
    a.moveq(31, 6)  # max 32 iters

    a.label("mb_iter")
    # zr2 = (zr * zr) >> 12, zi2 = (zi * zi) >> 12
    a.move("W", ea_dn(0), ea_dn(2))
    a.muls(ea_dn(0), 2)
    a.asr_imm("L", 12, 2)  # D2 = zr2

    a.move("W", ea_dn(1), ea_dn(4))
    a.muls(ea_dn(1), 4)
    a.asr_imm("L", 12, 4)  # D4 = zi2

    a.move("L", ea_dn(2), ea_dn(5))
    a.add("L", ea_dn(4), 5)
    a.cmpi("L", 16384, ea_dn(5))  # 4.0 in 4.12
    a.bcc("GT", "mb_escaped")

    # zi_new = ((zr * zi) >> 11) + ci
    a.move("W", ea_dn(0), ea_dn(5))
    a.muls(ea_dn(1), 5)
    a.asr_imm("L", 11, 5)
    a.add("L", ea_dn(7), 5)
    a.move("L", ea_dn(5), ea_dn(1))  # zi = zi_new

    # zr_new = zr2 - zi2 + cr
    a.sub("L", ea_dn(4), 2)
    a.add("L", ea_dn(3), 2)
    a.move("L", ea_dn(2), ea_dn(0))  # zr = zr_new

    a.dbra(6, "mb_iter")
    # Inside set -> black (0)
    a.moveq(0, 0)
    a.bra("mb_plot")

    a.label("mb_escaped")
    # D6 counts down from 31..0 -> color = 16 + ((31 - D6) * 6)
    a.moveq(31, 0)
    a.sub("W", ea_dn(6), 0)
    a.mulu(ea_imm_w(6), 0)
    a.addi("W", 16, ea_dn(0))

    a.label("mb_plot")
    a.move("B", ea_dn(0), ea_dn(2))
    a.lsl_imm("W", 8, 0)
    a.move("B", ea_dn(2), ea_dn(0))
    a.move("W", ea_dn(0), ea_postinc(0))
    a.move("W", ea_dn(0), ea_postinc(1))
    a.movem_restore("L", 0x70, 0x00, ea_postinc(7))
    a.add("L", ea_dn(6), 3)  # cr += step
    a.dbra(4, "mb_col")

    a.adda("L", ea_imm_l(256), 0)
    a.adda("L", ea_imm_l(256), 1)
    a.add("L", ea_dn(6), 7)  # ci += step
    a.dbra(5, "mb_row")

    a.move("B", ea_imm_w(0x0F), ea_abs_l(SYS_LEDS))
    a.move("L", ea_abs_l(TICK_CYCLES), ea_dn(4))
    a.sub("L", ea_abs_l(0x030010), 4)
    a.lea("msg_done", 0)
    a.bsr("mb_puts")
    a.move("L", ea_dn(4), ea_dn(0))
    a.bsr("mb_put_hex32")
    a.lea("msg_nl", 0)
    a.bsr("mb_puts")

    # Wait for key press to pan/zoom/reset
    a.label("wait_key")
    a.move("B", ea_abs_l(KEYS_STATE), ea_dn(0))
    a.tst("B", ea_dn(0))
    a.bcc("EQ", "wait_key")

    a.move("L", ea_abs_l(0x030008), ea_dn(1))
    a.lsl_imm("L", 5, 1)  # pan = 32 * step
    a.btst_imm(2, ea_dn(0))  # Left
    a.bcc("EQ", "k_r")
    a.move("L", ea_abs_l(0x030000), ea_dn(2))
    a.sub("L", ea_dn(1), 2)
    a.move("L", ea_dn(2), ea_abs_l(0x030000))
    a.bra("debounce")
    a.label("k_r")
    a.btst_imm(3, ea_dn(0))  # Right
    a.bcc("EQ", "k_u")
    a.move("L", ea_abs_l(0x030000), ea_dn(2))
    a.add("L", ea_dn(1), 2)
    a.move("L", ea_dn(2), ea_abs_l(0x030000))
    a.bra("debounce")
    a.label("k_u")
    a.btst_imm(0, ea_dn(0))  # Up
    a.bcc("EQ", "k_d")
    a.move("L", ea_abs_l(0x030004), ea_dn(2))
    a.sub("L", ea_dn(1), 2)
    a.move("L", ea_dn(2), ea_abs_l(0x030004))
    a.bra("debounce")
    a.label("k_d")
    a.btst_imm(1, ea_dn(0))  # Down
    a.bcc("EQ", "k_a")
    a.move("L", ea_abs_l(0x030004), ea_dn(2))
    a.add("L", ea_dn(1), 2)
    a.move("L", ea_dn(2), ea_abs_l(0x030004))
    a.bra("debounce")
    a.label("k_a")
    a.btst_imm(4, ea_dn(0))  # Action A = zoom in 2x
    a.bcc("EQ", "k_b")
    a.move("L", ea_abs_l(0x030008), ea_dn(2))
    a.cmpi("L", 2, ea_dn(2))
    a.bcc("LE", "debounce")
    a.lsr_imm("L", 1, 2)
    a.move("L", ea_dn(2), ea_abs_l(0x030008))
    a.bra("debounce")
    a.label("k_b")
    a.btst_imm(5, ea_dn(0))  # Action B = reset
    a.bcc("EQ", "wait_key")
    a.bra("reset_view")

    a.label("debounce")
    a.bra("render")

    a.label("mb_put_hex32")
    a.movem_save("L", 0x06, 0x00, ea_predec(7))
    a.move("L", ea_dn(0), ea_dn(1))
    a.moveq(7, 2)
    a.label("mb_ph_lp")
    a.shift_imm("RO", "L", "L", 4, 1)
    a.move("L", ea_dn(1), ea_dn(0))
    a.andi("L", 0x0F, ea_dn(0))
    a.cmpi("B", 10, ea_dn(0))
    a.bcc("LT", "mb_ph_d")
    a.addi("B", ord("A") - 10, ea_dn(0))
    a.bra("mb_ph_e")
    a.label("mb_ph_d")
    a.addi("B", ord("0"), ea_dn(0))
    a.label("mb_ph_e")
    a.bsr("mb_putc")
    a.dbra(2, "mb_ph_lp")
    a.movem_restore("L", 0x06, 0x00, ea_postinc(7))
    a.rts()

    emit_uart_puts(a, "mb")

    a.label("msg_banner")
    a.asciz("Rocket 68 Mandelbrot (4.12 fixed-point)\r\nArrows/WASD = Pan, A/Space = Zoom In, B/Enter = Reset\r\n")
    a.label("msg_done")
    a.asciz("Render complete in 0x")
    a.label("msg_nl")
    a.asciz(" cycles.\r\n")
    return a.assemble()


def build_snake_rom() -> bytes:
    a = Asm68k()
    a.emit_vectors(RAM_STACK, "start", irq4="vblank_isr")

    a.label("default_rte")
    a.rte()

    # RAM layout:
    # 0x030000: vblank_flag (byte)
    # 0x030004: head_idx (word)
    # 0x030006: tail_idx (word)
    # 0x030008: dir (byte: 0=R, 1=D, 2=L, 3=U)
    # 0x03000A: apple_x (byte), 0x03000B: apple_y (byte)
    # 0x03000C: score (word)
    # 0x03000E: tick_div (byte)
    # 0x03000F: game_over (byte)
    # 0x031000..0x0317FF: ring buffer of (x, y) word pairs (1024 entries)
    # 0x032000..0x0322FF: 32x24 occupancy grid (768 bytes: 0=empty, 1=wall/snake, 2=apple)

    a.label("vblank_isr")
    a.move("B", ea_imm_w(1), ea_abs_l(TIMER_STATUS))
    a.move("B", ea_imm_w(1), ea_abs_l(0x030000))
    a.rte()

    a.label("start")
    a.move_to_sr(ea_imm_w(0x2000))
    a.move("B", ea_imm_w(1), ea_abs_l(TIMER_CTRL))
    a.lea("msg_banner", 0)
    a.bsr("sn_puts")

    a.label("new_game")
    a.clr("B", ea_abs_l(0x03000F))
    a.clr("W", ea_abs_l(0x03000C))
    a.clr("B", ea_abs_l(SYS_LEDS))
    a.clr("B", ea_abs_l(0x03000E))
    a.clr("B", ea_abs_l(0x030008))  # dir = Right

    # Clear VRAM and occupancy grid
    a.movea("L", ea_imm_l(VRAM_BASE), 0)
    a.move("W", ea_imm_w(256 * 192 // 4 - 1), ea_dn(0))
    a.label("clr_v")
    a.clr("L", ea_postinc(0))
    a.dbra(0, "clr_v")

    a.movea("L", ea_imm_l(0x032000), 0)
    a.move("W", ea_imm_w(768 // 4 - 1), ea_dn(0))
    a.label("clr_g")
    a.clr("L", ea_postinc(0))
    a.dbra(0, "clr_g")

    # Draw border walls (x=0..31, y=0..23)
    a.moveq(31, 4)
    a.label("wall_h")
    a.move("L", ea_dn(4), ea_dn(0))
    a.moveq(0, 1)
    a.moveq(8, 2)  # dark gray wall
    a.bsr("set_wall")
    a.move("L", ea_dn(4), ea_dn(0))
    a.moveq(23, 1)
    a.moveq(8, 2)
    a.bsr("set_wall")
    a.dbra(4, "wall_h")

    a.moveq(23, 4)
    a.label("wall_v")
    a.moveq(0, 0)
    a.move("L", ea_dn(4), ea_dn(1))
    a.moveq(8, 2)
    a.bsr("set_wall")
    a.moveq(31, 0)
    a.move("L", ea_dn(4), ea_dn(1))
    a.moveq(8, 2)
    a.bsr("set_wall")
    a.dbra(4, "wall_v")

    # Initial 3-segment snake at (14,12), (15,12), (16,12)
    a.move("W", ea_imm_w(2), ea_abs_l(0x030004))  # head=2
    a.clr("W", ea_abs_l(0x030006))                 # tail=0
    a.move("W", ea_imm_w((14 << 8) | 12), ea_abs_l(0x031000))
    a.move("W", ea_imm_w((15 << 8) | 12), ea_abs_l(0x031002))
    a.move("W", ea_imm_w((16 << 8) | 12), ea_abs_l(0x031004))

    a.moveq(14, 0)
    a.moveq(12, 1)
    a.moveq(2, 2)
    a.bsr("set_snake")
    a.moveq(15, 0)
    a.moveq(12, 1)
    a.moveq(2, 2)
    a.bsr("set_snake")
    a.moveq(16, 0)
    a.moveq(12, 1)
    a.moveq(10, 2)  # bright green head
    a.bsr("set_snake")

    a.bsr("spawn_apple")

    # Main loop
    a.label("game_loop")
    a.stop(0x2000)
    a.tst("B", ea_abs_l(0x030000))
    a.bcc("EQ", "game_loop")
    a.clr("B", ea_abs_l(0x030000))

    # Read keys every frame so steering feels responsive
    a.move("B", ea_abs_l(KEYS_STATE), ea_dn(0))
    a.tst("B", ea_abs_l(0x03000F))
    a.bcc("EQ", "chk_steer")
    # Game over: A/B restarts
    a.andi("B", 0x30, ea_dn(0))
    a.bcc("EQ", "game_loop")
    a.bra("new_game")

    a.label("chk_steer")
    a.move("B", ea_abs_l(0x030008), ea_dn(1))
    a.btst_imm(3, ea_dn(0))  # Right
    a.bcc("EQ", "st_d")
    a.cmpi("B", 2, ea_dn(1))
    a.bcc("EQ", "st_done")
    a.move("B", ea_imm_w(0), ea_abs_l(0x030008))
    a.bra("st_done")
    a.label("st_d")
    a.btst_imm(1, ea_dn(0))  # Down
    a.bcc("EQ", "st_l")
    a.cmpi("B", 3, ea_dn(1))
    a.bcc("EQ", "st_done")
    a.move("B", ea_imm_w(1), ea_abs_l(0x030008))
    a.bra("st_done")
    a.label("st_l")
    a.btst_imm(2, ea_dn(0))  # Left
    a.bcc("EQ", "st_u")
    a.cmpi("B", 0, ea_dn(1))
    a.bcc("EQ", "st_done")
    a.move("B", ea_imm_w(2), ea_abs_l(0x030008))
    a.bra("st_done")
    a.label("st_u")
    a.btst_imm(0, ea_dn(0))  # Up
    a.bcc("EQ", "st_done")
    a.cmpi("B", 1, ea_dn(1))
    a.bcc("EQ", "st_done")
    a.move("B", ea_imm_w(3), ea_abs_l(0x030008))
    a.label("st_done")

    # Step snake every 6 frames (10 Hz)
    a.addq("B", 1, ea_abs_l(0x03000E))
    a.cmpi("B", 6, ea_abs_l(0x03000E))
    a.bcc("LT", "game_loop")
    a.clr("B", ea_abs_l(0x03000E))

    # Load current head (x, y)
    a.movea("L", ea_imm_l(0x031000), 2)
    a.moveq(0, 3)
    a.move("W", ea_abs_l(0x030004), ea_dn(3))
    a.add("W", ea_dn(3), 3)
    a.move("W", ea_index(2, 3), ea_dn(4))  # D4 = (x<<8)|y
    a.move("W", ea_dn(4), ea_dn(0))
    a.lsr_imm("W", 8, 0)
    a.andi("L", 0xFF, ea_dn(0))  # D0 = x
    a.move("W", ea_dn(4), ea_dn(1))
    a.andi("L", 0xFF, ea_dn(1))  # D1 = y

    # Re-color old head as body green (2)
    a.moveq(2, 2)
    a.bsr("draw_tile")

    # Compute next head
    a.move("B", ea_abs_l(0x030008), ea_dn(5))
    a.cmpi("B", 0, ea_dn(5))
    a.bcc("NE", "mv_1")
    a.addq("B", 1, ea_dn(0))
    a.bra("mv_ok")
    a.label("mv_1")
    a.cmpi("B", 1, ea_dn(5))
    a.bcc("NE", "mv_2")
    a.addq("B", 1, ea_dn(1))
    a.bra("mv_ok")
    a.label("mv_2")
    a.cmpi("B", 2, ea_dn(5))
    a.bcc("NE", "mv_3")
    a.subq("B", 1, ea_dn(0))
    a.bra("mv_ok")
    a.label("mv_3")
    a.subq("B", 1, ea_dn(1))
    a.label("mv_ok")

    # Check occupancy grid at (D0, D1)
    a.bsr("grid_addr")  # A1 = grid ptr
    a.move("B", ea_ind(1), ea_dn(5))
    a.cmpi("B", 1, ea_dn(5))
    a.bcc("EQ", "hit_crash")

    # Advance head index
    a.moveq(0, 3)
    a.move("W", ea_abs_l(0x030004), ea_dn(3))
    a.addq("W", 1, ea_dn(3))
    a.andi("W", 1023, ea_dn(3))
    a.move("W", ea_dn(3), ea_abs_l(0x030004))
    a.add("W", ea_dn(3), 3)
    a.move("W", ea_dn(0), ea_dn(4))
    a.lsl_imm("W", 8, 4)
    a.or_("B", ea_dn(1), 4)
    a.movea("L", ea_imm_l(0x031000), 2)
    a.move("W", ea_dn(4), ea_index(2, 3))

    a.moveq(10, 2)  # bright green head
    a.bsr("set_snake")

    a.cmpi("B", 2, ea_dn(5))  # ate apple?
    a.bcc("EQ", "ate_apple")

    # Remove tail
    a.moveq(0, 3)
    a.move("W", ea_abs_l(0x030006), ea_dn(3))
    a.move("W", ea_dn(3), ea_dn(4))
    a.addq("W", 1, ea_dn(4))
    a.andi("W", 1023, ea_dn(4))
    a.move("W", ea_dn(4), ea_abs_l(0x030006))
    a.add("W", ea_dn(3), 3)
    a.movea("L", ea_imm_l(0x031000), 2)
    a.move("W", ea_index(2, 3), ea_dn(4))
    a.move("W", ea_dn(4), ea_dn(0))
    a.lsr_imm("W", 8, 0)
    a.andi("L", 0xFF, ea_dn(0))
    a.move("W", ea_dn(4), ea_dn(1))
    a.andi("L", 0xFF, ea_dn(1))
    a.bsr("grid_addr")
    a.clr("B", ea_ind(1))
    a.moveq(0, 2)
    a.bsr("draw_tile")
    a.bra("game_loop")

    a.label("ate_apple")
    a.addq("W", 1, ea_abs_l(0x03000C))
    a.move("W", ea_abs_l(0x03000C), ea_dn(0))
    a.move("B", ea_dn(0), ea_abs_l(SYS_LEDS))
    a.lea("msg_score", 0)
    a.bsr("sn_puts")
    a.move("W", ea_abs_l(0x03000C), ea_dn(0))
    a.bsr("sn_put_dec")
    a.lea("msg_nl", 0)
    a.bsr("sn_puts")
    a.bsr("spawn_apple")
    a.bra("game_loop")

    a.label("hit_crash")
    a.move("B", ea_imm_w(1), ea_abs_l(0x03000F))
    a.move("B", ea_imm_w(0xFF), ea_abs_l(SYS_LEDS))
    a.lea("msg_gameover", 0)
    a.bsr("sn_puts")
    a.lea("vram_gameover", 0)
    a.moveq(88, 0)
    a.moveq(88, 1)
    a.moveq(12, 2)
    a.moveq(0, 3)
    a.bsr("sn_draw_text")
    a.lea("vram_restart", 0)
    a.moveq(44, 0)
    a.moveq(104, 1)
    a.moveq(15, 2)
    a.moveq(0, 3)
    a.bsr("sn_draw_text")
    a.bra("game_loop")

    # Helpers: grid_addr (D0=x, D1=y -> A1)
    a.label("grid_addr")
    a.move("L", ea_dn(1), ea_dn(3))
    a.lsl_imm("L", 5, 3)
    a.add("L", ea_dn(0), 3)
    a.movea("L", ea_imm_l(0x032000), 1)
    a.adda("L", ea_dn(3), 1)
    a.rts()

    a.label("set_wall")
    a.bsr("grid_addr")
    a.move("B", ea_imm_w(1), ea_ind(1))
    a.bra("draw_tile")

    a.label("set_snake")
    a.bsr("grid_addr")
    a.move("B", ea_imm_w(1), ea_ind(1))
    a.bra("draw_tile")

    a.label("spawn_apple")
    a.movem_save("L", 0x0F, 0x00, ea_predec(7))
    a.label("sa_try")
    a.move("L", ea_abs_l(SYS_RNG), ea_dn(3))
    a.move("L", ea_dn(3), ea_dn(0))
    a.andi("L", 0x1F, ea_dn(0))
    a.lsr_imm("L", 8, 3)
    a.andi("L", 0x1F, ea_dn(3))
    a.cmpi("B", 24, ea_dn(3))
    a.bcc("GE", "sa_try")
    a.move("L", ea_dn(3), ea_dn(1))
    a.bsr("grid_addr")
    a.tst("B", ea_ind(1))
    a.bcc("NE", "sa_try")
    a.move("B", ea_imm_w(2), ea_ind(1))
    a.moveq(12, 2)  # bright red apple
    a.bsr("draw_tile")
    a.movem_restore("L", 0x0F, 0x00, ea_postinc(7))
    a.rts()

    # draw_tile: D0=tx (0..31), D1=ty (0..23), D2=color
    a.label("draw_tile")
    a.movem_save("L", 0x38, 0x01, ea_predec(7))  # D3-D5, A0
    a.move("L", ea_dn(1), ea_dn(3))
    a.lsl_imm("L", 11, 3)  # ty * 8 * 256
    a.move("L", ea_dn(0), ea_dn(4))
    a.lsl_imm("L", 3, 4)   # tx * 8
    a.add("L", ea_dn(4), 3)
    a.movea("L", ea_imm_l(VRAM_BASE), 0)
    a.adda("L", ea_dn(3), 0)
    a.moveq(7, 3)
    a.label("dt_y")
    a.moveq(7, 4)
    a.label("dt_x")
    a.move("B", ea_dn(2), ea_postinc(0))
    a.dbra(4, "dt_x")
    a.adda("L", ea_imm_l(256 - 8), 0)
    a.dbra(3, "dt_y")
    a.movem_restore("L", 0x38, 0x01, ea_postinc(7))
    a.rts()

    a.label("sn_put_dec")
    a.movem_save("L", 0x06, 0x00, ea_predec(7))
    a.andi("L", 0xFFFF, ea_dn(0))
    a.divu(ea_imm_w(10), 0)
    a.move("L", ea_dn(0), ea_dn(1))
    a.swap(1)  # remainder
    a.tst("W", ea_dn(0))
    a.bcc("EQ", "spd_last")
    a.bsr("sn_put_dec")
    a.label("spd_last")
    a.move("W", ea_dn(1), ea_dn(0))
    a.addi("B", ord("0"), ea_dn(0))
    a.bsr("sn_putc")
    a.movem_restore("L", 0x06, 0x00, ea_postinc(7))
    a.rts()

    emit_uart_puts(a, "sn")
    emit_draw_text(a, "sn", "font_tbl")

    a.label("msg_banner")
    a.asciz("Rocket 68 Snake\r\nControls: Arrow keys or WASD to steer, A/B to restart\r\n")
    a.label("msg_score")
    a.asciz("Score: ")
    a.label("msg_gameover")
    a.asciz("Game Over! Press Space or Enter to restart.\r\n")
    a.label("msg_nl")
    a.asciz("\r\n")
    a.label("vram_gameover")
    a.asciz("GAME OVER")
    a.label("vram_restart")
    a.asciz("PRESS A OR B TO RESTART")
    a.align(2)
    a.label("font_tbl")
    a.dc_bytes(font_bytes())
    return a.assemble()


def main() -> None:
    parser = argparse.ArgumentParser(description="Build Rocket 68 Computer demo ROMs.")
    parser.add_argument("--out-dir", default="site/demo/roms", help="Output directory for ROMs and manifest.json")
    args = parser.parse_args()

    out_dir = Path(args.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    roms = [
        (
            "monitor",
            "R68 Monitor",
            "monitor.bin",
            "Interactive serial ROM monitor with hex dump, poke, LEDs, and ALU bench.",
            "Type 'help' in the Serial Console below",
            8,
            68000,
            build_monitor_rom(),
        ),
        (
            "plasma",
            "Plasma Demo",
            "plasma.bin",
            "Animated 60 FPS multi-wave plasma with VBlank IRQ and LED scanner.",
            "Left/Right: wave speed, Up/Down: palette shift",
            8,
            68000,
            build_plasma_rom(),
        ),
        (
            "mandelbrot",
            "Mandelbrot Set",
            "mandelbrot.bin",
            "256x192 fixed-point Mandelbrot fractal rendered on the 68k CPU.",
            "Arrows/WASD: pan, A/Space: zoom in, B/Enter: reset view",
            16,
            68000,
            build_mandelbrot_rom(),
        ),
        (
            "snake",
            "68k Snake",
            "snake.bin",
            "Playable 32x24 grid Snake game driven by VBlank IRQ and SYS_RNG.",
            "Arrows/WASD: steer, A/B: restart after game over",
            8,
            68000,
            build_snake_rom(),
        ),
    ]

    manifest = []
    for rom_id, name, filename, summary, controls, clock_mhz, model, data in roms:
        path = out_dir / filename
        path.write_bytes(data)
        manifest.append(
            {
                "id": rom_id,
                "name": name,
                "file": filename,
                "size": len(data),
                "summary": summary,
                "controls": controls,
                "defaultClockMhz": clock_mhz,
                "defaultModel": model,
            }
        )
        print(f"Built {path} ({len(data)} bytes)")

    manifest_path = out_dir / "manifest.json"
    manifest_path.write_text(json.dumps({"roms": manifest}, indent=2) + "\n", encoding="utf-8")
    print(f"Wrote {manifest_path}")


if __name__ == "__main__":
    main()
