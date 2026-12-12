/**
 * @file ops_arith.c
 * @brief Arithmetic opcode implementations.
 */
#include "m68k_internal.h"

void m68k_exec_add(M68kCpu* cpu, u16 opcode) {
    int reg_idx = (opcode >> 9) & 0x7;
    int opmode = (opcode >> 6) & 0x7;
    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;

    M68kSize size;
    bool dir_reg_to_ea = false;

    switch (opmode) {
        case 0:
            size = SIZE_BYTE;
            break;
        case 1:
            size = SIZE_WORD;
            break;
        case 2:
            size = SIZE_LONG;
            break;
        case 3:
            size = SIZE_WORD;
            break;
        case 4:
            size = SIZE_BYTE;
            dir_reg_to_ea = true;
            break;
        case 5:
            size = SIZE_WORD;
            dir_reg_to_ea = true;
            break;
        case 6:
            size = SIZE_LONG;
            dir_reg_to_ea = true;
            break;
        case 7:
            size = SIZE_LONG;
            break;
        default:
            return;
    }

    if (opmode == 3 || opmode == 7) {
        if (mode == 7 && reg > 4) {
            m68k_exception(cpu, 4);
            return;
        }
        M68kEA ea = m68k_calc_ea(cpu, mode, reg, size);
        u32 src = ea.value;
        if (size == SIZE_WORD) src = (s32)(s16)src;

        cpu->a_regs[reg_idx].l += src;
        return;
    }

    if ((dir_reg_to_ea && (mode < 2 || (mode == 7 && reg > 1))) ||
        (!dir_reg_to_ea && ((mode == 1 && size == SIZE_BYTE) || (mode == 7 && reg > 4)))) {
        m68k_exception(cpu, 4);
        return;
    }

    M68kEA ea = m68k_calc_ea(cpu, mode, reg, size);
    u32 src, dest, result;

    if (dir_reg_to_ea) {
        src = cpu->d_regs[reg_idx].l;
        dest = ea.value;
        result = dest + src;

        if (ea.is_reg && !ea.is_addr) {
            u32 mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;
            cpu->d_regs[ea.reg_num].l = (cpu->d_regs[ea.reg_num].l & ~mask) | (result & mask);
        } else if (ea.is_reg && ea.is_addr) {
        } else {
            m68k_write_size(cpu, ea.address, result, size);
        }
    } else {
        src = ea.value;
        dest = cpu->d_regs[reg_idx].l;
        result = dest + src;

        u32 mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;
        cpu->d_regs[reg_idx].l = (dest & ~mask) | (result & mask);
    }

    update_flags_add(cpu, src, dest, result, size);
}

void m68k_exec_sub(M68kCpu* cpu, u16 opcode) {
    int reg_idx = (opcode >> 9) & 0x7;
    int opmode = (opcode >> 6) & 0x7;
    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;

    M68kSize size;
    bool dir_reg_to_ea = false;

    switch (opmode) {
        case 0:
            size = SIZE_BYTE;
            break;
        case 1:
            size = SIZE_WORD;
            break;
        case 2:
            size = SIZE_LONG;
            break;
        case 3:
            size = SIZE_WORD;
            break;
        case 4:
            size = SIZE_BYTE;
            dir_reg_to_ea = true;
            break;
        case 5:
            size = SIZE_WORD;
            dir_reg_to_ea = true;
            break;
        case 6:
            size = SIZE_LONG;
            dir_reg_to_ea = true;
            break;
        case 7:
            size = SIZE_LONG;
            break;
        default:
            return;
    }

    if (opmode == 3 || opmode == 7) {
        if (mode == 7 && reg > 4) {
            m68k_exception(cpu, 4);
            return;
        }
        M68kEA ea = m68k_calc_ea(cpu, mode, reg, size);
        u32 src = ea.value;
        if (size == SIZE_WORD) src = (s32)(s16)src;

        cpu->a_regs[reg_idx].l -= src;
        return;
    }

    if ((dir_reg_to_ea && (mode < 2 || (mode == 7 && reg > 1))) ||
        (!dir_reg_to_ea && ((mode == 1 && size == SIZE_BYTE) || (mode == 7 && reg > 4)))) {
        m68k_exception(cpu, 4);
        return;
    }

    M68kEA ea = m68k_calc_ea(cpu, mode, reg, size);
    u32 src, dest, result;

    if (dir_reg_to_ea) {
        src = cpu->d_regs[reg_idx].l;
        dest = ea.value;
        result = dest - src;

        if (ea.is_reg && !ea.is_addr) {
            u32 mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;
            cpu->d_regs[ea.reg_num].l = (cpu->d_regs[ea.reg_num].l & ~mask) | (result & mask);
        } else {
            m68k_write_size(cpu, ea.address, result, size);
        }
    } else {
        src = ea.value;
        dest = cpu->d_regs[reg_idx].l;
        result = dest - src;

        u32 mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;
        cpu->d_regs[reg_idx].l = (dest & ~mask) | (result & mask);
    }

    update_flags_sub(cpu, src, dest, result, size);
}

void m68k_exec_addq(M68kCpu* cpu, u16 opcode) {
    int data = (opcode >> 9) & 0x7;
    if (data == 0) data = 8;

    int size_bits = (opcode >> 6) & 0x3;
    M68kSize size;
    if (size_bits == 0)
        size = SIZE_BYTE;
    else if (size_bits == 1)
        size = SIZE_WORD;
    else if (size_bits == 2)
        size = SIZE_LONG;
    else
        return;

    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;

    if (mode == 1) {
        if (size == SIZE_BYTE) {
            m68k_exception(cpu, 4);
            return;
        }

        u32 val = cpu->a_regs[reg].l;
        cpu->a_regs[reg].l = val + data;
        return;
    }

    if (mode == 7 && reg > 1) {
        m68k_exception(cpu, 4);
        return;
    }

    M68kEA ea = m68k_calc_ea(cpu, mode, reg, size);
    u32 src = data;
    u32 dest = ea.value;
    u32 result = dest + src;

    if (ea.is_reg && !ea.is_addr) {
        u32 mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;
        cpu->d_regs[ea.reg_num].l = (cpu->d_regs[ea.reg_num].l & ~mask) | (result & mask);
    } else {
        m68k_write_size(cpu, ea.address, result, size);
    }

    update_flags_add(cpu, src, dest, result, size);
}

void m68k_exec_subq(M68kCpu* cpu, u16 opcode) {
    int data = (opcode >> 9) & 0x7;
    if (data == 0) data = 8;

    int size_bits = (opcode >> 6) & 0x3;
    M68kSize size;
    if (size_bits == 0)
        size = SIZE_BYTE;
    else if (size_bits == 1)
        size = SIZE_WORD;
    else if (size_bits == 2)
        size = SIZE_LONG;
    else
        return;

    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;

    if (mode == 1) {
        if (size == SIZE_BYTE) {
            m68k_exception(cpu, 4);
            return;
        }

        u32 val = cpu->a_regs[reg].l;
        cpu->a_regs[reg].l = val - data;
        return;
    }

    if (mode == 7 && reg > 1) {
        m68k_exception(cpu, 4);
        return;
    }

    M68kEA ea = m68k_calc_ea(cpu, mode, reg, size);
    u32 src = data;
    u32 dest = ea.value;
    u32 result = dest - src;

    if (ea.is_reg && !ea.is_addr) {
        u32 mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;
        cpu->d_regs[ea.reg_num].l = (cpu->d_regs[ea.reg_num].l & ~mask) | (result & mask);
    } else {
        m68k_write_size(cpu, ea.address, result, size);
    }

    update_flags_sub(cpu, src, dest, result, size);
}

/* Reads a -(An) operand for ADDX and SUBX per 68000 microcode measured
 * against the corpus: long operands read low word first and commit the
 * decrement only after the full read, while byte and word operands
 * commit before the read. A faulted ADDX or SUBX pushes the instruction
 * address plus 4. */
static u32 addx_read_predec(M68kCpu* cpu, int reg, M68kSize size) {
    if (size == SIZE_LONG) {
        u32 base = cpu->a_regs[reg].l - 4;
        u32 lo = m68k_read_16(cpu, base + 2);
        u32 hi = m68k_read_16(cpu, base);
        cpu->a_regs[reg].l = base;
        return (hi << 16) | lo;
    }
    u32 step = (size == SIZE_BYTE) ? ((reg == 7) ? 2u : 1u) : 2u;
    cpu->a_regs[reg].l -= step;
    return m68k_read_size(cpu, cpu->a_regs[reg].l, size);
}

void m68k_exec_addx(M68kCpu* cpu, u16 opcode) {
    int rx = (opcode >> 9) & 0x7;
    int size_bits = (opcode >> 6) & 0x3;
    int rm = (opcode >> 3) & 0x1;
    int ry = opcode & 0x7;

    M68kSize size;
    if (size_bits == 0)
        size = SIZE_BYTE;
    else if (size_bits == 1)
        size = SIZE_WORD;
    else if (size_bits == 2)
        size = SIZE_LONG;
    else
        return;

    u32 src, dest;

    if (rm) {
        cpu->fault_pc = cpu->pc + 2;
        cpu->fault_pc_valid = true;
        /* The costs are spent in stages, so a faulted source read has
         * consumed 6 cycles and a faulted destination read 10 or 14; the
         * dispatch charge covers the rest on success. */
        cpu->cycles_remaining -= 6;
        src = addx_read_predec(cpu, ry, size);
        cpu->cycles_remaining -= (size == SIZE_LONG) ? 8 : 4;
        dest = addx_read_predec(cpu, rx, size);
    } else {
        src = cpu->d_regs[ry].l;
        dest = cpu->d_regs[rx].l;
    }

    u32 x = (cpu->sr & M68K_SR_X) ? 1 : 0;
    u32 result = dest + src + x;

    if (rm) {
        m68k_write_size(cpu, cpu->a_regs[rx].l, result, size);
    } else {
        u32 mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;
        cpu->d_regs[rx].l = (cpu->d_regs[rx].l & ~mask) | (result & mask);
    }

    bool old_z = (cpu->sr & M68K_SR_Z) != 0;
    update_flags_add(cpu, src, dest, result, size);

    u32 value_mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;
    if ((result & value_mask) != 0) {
        cpu->sr &= ~M68K_SR_Z;
    } else if (old_z) {
        cpu->sr |= M68K_SR_Z;
    } else {
        cpu->sr &= ~M68K_SR_Z;
    }
}

void m68k_exec_subx(M68kCpu* cpu, u16 opcode) {
    int rx = (opcode >> 9) & 0x7;
    int size_bits = (opcode >> 6) & 0x3;
    int rm = (opcode >> 3) & 0x1;
    int ry = opcode & 0x7;

    M68kSize size;
    if (size_bits == 0)
        size = SIZE_BYTE;
    else if (size_bits == 1)
        size = SIZE_WORD;
    else if (size_bits == 2)
        size = SIZE_LONG;
    else
        return;

    u32 src, dest;

    if (rm) {
        cpu->fault_pc = cpu->pc + 2;
        cpu->fault_pc_valid = true;
        /* The costs are spent in stages, so a faulted source read has
         * consumed 6 cycles and a faulted destination read 10 or 14; the
         * dispatch charge covers the rest on success. */
        cpu->cycles_remaining -= 6;
        src = addx_read_predec(cpu, ry, size);
        cpu->cycles_remaining -= (size == SIZE_LONG) ? 8 : 4;
        dest = addx_read_predec(cpu, rx, size);
    } else {
        src = cpu->d_regs[ry].l;
        dest = cpu->d_regs[rx].l;
    }

    u32 x = (cpu->sr & M68K_SR_X) ? 1 : 0;
    u32 result = dest - src - x;

    if (rm) {
        m68k_write_size(cpu, cpu->a_regs[rx].l, result, size);
    } else {
        u32 mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;
        cpu->d_regs[rx].l = (cpu->d_regs[rx].l & ~mask) | (result & mask);
    }

    bool old_z = (cpu->sr & M68K_SR_Z) != 0;
    update_flags_sub(cpu, src, dest, result, size);

    u32 value_mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;
    if ((result & value_mask) != 0) {
        cpu->sr &= ~M68K_SR_Z;
    } else if (old_z) {
        cpu->sr |= M68K_SR_Z;
    } else {
        cpu->sr &= ~M68K_SR_Z;
    }
}

void m68k_exec_mul(M68kCpu* cpu, u16 opcode) {
    int reg_idx = (opcode >> 9) & 0x7;
    int opmode = (opcode >> 6) & 0x7;
    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;

    bool is_signed = (opmode == 7);

    if (mode == 1 || (mode == 7 && reg > 4)) {
        m68k_exception(cpu, 4);
        return;
    }

    M68kSize size = SIZE_WORD;
    M68kEA ea = m68k_calc_ea(cpu, mode, reg, size);

    u32 op1 = cpu->d_regs[reg_idx].l & 0xFFFF;
    u32 op2 = ea.value & 0xFFFF;
    u32 result;

    if (is_signed) {
        s32 s1 = (s32)(s16)op1;
        s32 s2 = (s32)(s16)op2;
        result = (u32)(s1 * s2);
    } else {
        result = op1 * op2;
    }

    if (cpu->model == M68K_MODEL_68010) {
        cpu->cycles_remaining -= (is_signed && (op2 & 0x8000)) ? 42 : 40;
    } else {
        /* 68000 multiply timing is data dependent: 2 * (17 + n) + 4, where n
         * counts one bits in the operand for MULU, and bit transitions for
         * MULS. */
        u16 d = is_signed ? (u16)((op2 << 1) ^ op2) : (u16)op2;
        int m = 17;
        for (; d; d >>= 1) {
            if (d & 1) m++;
        }
        cpu->cycles_remaining -= 2 * m + 4;
    }

    cpu->d_regs[reg_idx].l = result;

    update_flags_logic(cpu, result, SIZE_LONG);
}

void m68k_exec_div(M68kCpu* cpu, u16 opcode) {
    int reg_idx = (opcode >> 9) & 0x7;
    int opmode = (opcode >> 6) & 0x7;
    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;

    bool is_signed = (opmode == 7);

    if (mode == 1 || (mode == 7 && reg > 4)) {
        m68k_exception(cpu, 4);
        return;
    }

    M68kSize size = SIZE_WORD;
    M68kEA ea = m68k_calc_ea(cpu, mode, reg, size);

    u32 divisor_raw = ea.value & 0xFFFF;
    u32 dividend = cpu->d_regs[reg_idx].l;

    if (divisor_raw == 0) {
        if (cpu->model == M68K_MODEL_68010) {
            cpu->sr &= ~(M68K_SR_N | M68K_SR_Z | M68K_SR_V | M68K_SR_C);
            if (is_signed) {
                cpu->sr |= M68K_SR_Z;
            } else {
                s16 d = (s16)(dividend >> 16);
                if (d < 0) cpu->sr |= M68K_SR_N;
                if (d == 0) cpu->sr |= M68K_SR_Z;
            }
        }
        m68k_exception(cpu, 5);
        return;
    }

    if (is_signed) {
        int64_t s_dividend = (int64_t)(s32)dividend;
        int64_t s_divisor = (int64_t)(s16)divisor_raw;
        int64_t s_quot = s_dividend / s_divisor;
        int64_t s_rem = s_dividend % s_divisor;

        if (cpu->model == M68K_MODEL_68010) {
            s32 sd = (s32)dividend;
            s16 sv = (s16)divisor_raw;
            u32 adividend = (sd < 0) ? (u32)(-(int64_t)sd) : (u32)sd;
            u32 advisor = (sv < 0) ? (u32)(-(s32)sv) : (u32)sv;
            if ((adividend >> 16) >= advisor) {
                cpu->cycles_remaining -= 16;
            } else {
                cpu->cycles_remaining -= (sd < 0) ? 120 : 118;
            }
        } else {
            /* DIVS timing per 68000 microcode, measured by the corpus. */
            s32 sd = (s32)dividend;
            s16 sv = (s16)divisor_raw;
            int m = (sd < 0) ? 7 : 6;
            u32 adividend = (sd < 0) ? (u32)(-(int64_t)sd) : (u32)sd;
            u32 advisor = (sv < 0) ? (u32)(-(s32)sv) : (u32)sv;
            if ((adividend >> 16) >= advisor) {
                cpu->cycles_remaining -= (m + 2) * 2;
            } else {
                m += 55;
                if (sv >= 0) m += (sd < 0) ? 1 : -1;
                u32 aquot = adividend / advisor;
                for (int i = 0; i < 15; i++) {
                    if ((s16)aquot >= 0) m++;
                    aquot <<= 1;
                }
                cpu->cycles_remaining -= 2 * m;
            }
        }

        if (s_quot < -32768 || s_quot > 32767) {
            cpu->sr &= ~(M68K_SR_Z | M68K_SR_C | M68K_SR_N | M68K_SR_V);
            cpu->sr |= M68K_SR_V | M68K_SR_N;
            return;
        }

        u32 quotient = (u32)s_quot & 0xFFFF;
        u32 remainder = (u32)s_rem & 0xFFFF;
        cpu->d_regs[reg_idx].l = (remainder << 16) | quotient;

        cpu->sr &= ~(M68K_SR_N | M68K_SR_Z | M68K_SR_V | M68K_SR_C);
        if (quotient & 0x8000) cpu->sr |= M68K_SR_N;
        if (quotient == 0) cpu->sr |= M68K_SR_Z;
    } else {
        u32 quotient = dividend / divisor_raw;
        u32 remainder = dividend % divisor_raw;

        if (cpu->model == M68K_MODEL_68010) {
            if ((dividend >> 16) >= divisor_raw) {
                cpu->cycles_remaining -= 8;
            } else {
                int m = 78;
                u32 d = dividend;
                u32 hdivisor = divisor_raw << 16;
                for (int i = 0; i < 15; i++) {
                    if ((s32)d < 0) {
                        d <<= 1;
                        d -= hdivisor;
                    } else {
                        d <<= 1;
                        if (d >= hdivisor) {
                            d -= hdivisor;
                        }
                        m += 2;
                    }
                }
                cpu->cycles_remaining -= m;
            }
        } else {
            /* DIVU timing per 68000 microcode: 10 on overflow, otherwise a
             * per-quotient-bit walk of the restoring division. */
            if ((dividend >> 16) >= divisor_raw) {
                cpu->cycles_remaining -= 10;
            } else {
                int m = 38;
                u32 d = dividend;
                u32 hdivisor = divisor_raw << 16;
                for (int i = 0; i < 15; i++) {
                    if ((s32)d < 0) {
                        d <<= 1;
                        d -= hdivisor;
                    } else {
                        d <<= 1;
                        if (d >= hdivisor) {
                            d -= hdivisor;
                            m += 1;
                        } else {
                            m += 2;
                        }
                    }
                }
                cpu->cycles_remaining -= 2 * m;
            }
        }

        if (quotient > 0xFFFF) {
            cpu->sr &= ~(M68K_SR_Z | M68K_SR_C | M68K_SR_N | M68K_SR_V);
            cpu->sr |= M68K_SR_V | M68K_SR_N;
            return;
        }

        cpu->d_regs[reg_idx].l = (remainder << 16) | (quotient & 0xFFFF);

        cpu->sr &= ~(M68K_SR_N | M68K_SR_Z | M68K_SR_V | M68K_SR_C);
        if (quotient & 0x8000) cpu->sr |= M68K_SR_N;
        if (quotient == 0) cpu->sr |= M68K_SR_Z;
    }
}

void m68k_exec_cmp(M68kCpu* cpu, u16 opcode) {
    int reg_idx = (opcode >> 9) & 0x7;
    int opmode = (opcode >> 6) & 0x7;
    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;

    M68kSize size;
    if (opmode == 0)
        size = SIZE_BYTE;
    else if (opmode == 1)
        size = SIZE_WORD;
    else if (opmode == 2)
        size = SIZE_LONG;
    else if (opmode == 3)
        size = SIZE_WORD;
    else if (opmode == 7)
        size = SIZE_LONG;
    else if (opmode >= 4 && opmode <= 6 && mode == 1) {
        if (opmode == 4)
            size = SIZE_BYTE;
        else if (opmode == 5)
            size = SIZE_WORD;
        else
            size = SIZE_LONG;

        int step = (size == SIZE_BYTE) ? 1 : (size == SIZE_WORD) ? 2 : 4;

        /* A faulted CMPM pushes the instruction address plus 4. The
         * source increment commits one word at a time before each read,
         * so a faulted long source read leaves the register advanced by
         * 2; the destination commits only after its read. */
        cpu->fault_pc = cpu->pc + 2;
        cpu->fault_pc_valid = true;
        /* The lead-in cost is spent before the first read. */
        cpu->cycles_remaining -= 4;

        u32 src_addr = cpu->a_regs[reg].l;
        u32 src_val;
        if (size == SIZE_LONG) {
            cpu->a_regs[reg].l += 2;
            src_val = m68k_read_size(cpu, src_addr, size);
            cpu->a_regs[reg].l += 2;
        } else {
            cpu->a_regs[reg].l += (reg == 7 && size == SIZE_BYTE) ? 2 : step;
            src_val = m68k_read_size(cpu, src_addr, size);
        }

        cpu->cycles_remaining -= (size == SIZE_LONG) ? 8 : 4;
        u32 dest_addr = cpu->a_regs[reg_idx].l;
        u32 dest_val = m68k_read_size(cpu, dest_addr, size);
        cpu->a_regs[reg_idx].l += (reg_idx == 7 && size == SIZE_BYTE) ? 2 : step;

        u32 result = dest_val - src_val;
        update_flags_cmp(cpu, src_val, dest_val, result, size);
        return;
    } else {
        m68k_exception(cpu, 4);
        return;
    }

    if ((mode == 1 && size == SIZE_BYTE && opmode != 3 && opmode != 7) || (mode == 7 && reg > 4)) {
        m68k_exception(cpu, 4);
        return;
    }

    M68kEA ea = m68k_calc_ea(cpu, mode, reg, size);
    u32 src = ea.value;
    u32 dest;

    if (opmode == 3 || opmode == 7) {
        dest = cpu->a_regs[reg_idx].l;
        if (size == SIZE_WORD) src = (s32)(s16)src;
        u32 result = dest - src;
        update_flags_cmp(cpu, src, dest, result, SIZE_LONG);
    } else {
        dest = cpu->d_regs[reg_idx].l;
        if (size == SIZE_BYTE) {
            src &= 0xFF;
            dest &= 0xFF;
        } else if (size == SIZE_WORD) {
            src &= 0xFFFF;
            dest &= 0xFFFF;
        }

        u32 result = dest - src;
        update_flags_cmp(cpu, src, dest, result, size);
    }
}

void m68k_exec_cmpi(M68kCpu* cpu, u16 opcode) {
    int size_bits = (opcode >> 6) & 0x3;
    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;
    M68kSize size;

    if (size_bits == 0)
        size = SIZE_BYTE;
    else if (size_bits == 1)
        size = SIZE_WORD;
    else if (size_bits == 2)
        size = SIZE_LONG;
    else
        return;

    if (mode == 1 || (mode == 7 && reg > (cpu->model >= M68K_MODEL_68010 ? 3 : 1))) {
        m68k_exception(cpu, 4);
        return;
    }

    u32 src;
    if (size == SIZE_LONG) {
        u32 high = m68k_fetch(cpu);
        u32 low = m68k_fetch(cpu);
        src = (high << 16) | low;
    } else {
        u32 val = m68k_fetch(cpu);
        if (size == SIZE_BYTE) val &= 0xFF;
        src = val;
    }

    /* The immediate fetch cost is spent before EA resolution, so it
     * survives a faulted operand access. */
    cpu->cycles_remaining -= (((opcode >> 6) & 0x3) == 2) ? 8 : 4;
    M68kEA ea = m68k_calc_ea(cpu, mode, reg, size);
    u32 dest = ea.value;

    u32 result = dest - src;
    update_flags_cmp(cpu, src, dest, result, size);
}

void m68k_exec_neg(M68kCpu* cpu, u16 opcode) {
    int size_bits = (opcode >> 6) & 0x3;
    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;
    M68kSize size;

    switch (size_bits) {
        case 0:
            size = SIZE_BYTE;
            break;
        case 1:
            size = SIZE_WORD;
            break;
        case 2:
            size = SIZE_LONG;
            break;
        default:
            return;
    }

    if (mode == 1 || (mode == 7 && reg > 1)) {
        m68k_exception(cpu, 4);
        return;
    }

    M68kEA ea = m68k_calc_ea(cpu, mode, reg, size);
    u32 src = ea.value;
    u32 result = 0 - src;

    if (ea.is_reg && !ea.is_addr) {
        u32 mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;
        cpu->d_regs[ea.reg_num].l = (cpu->d_regs[ea.reg_num].l & ~mask) | (result & mask);
    } else {
        m68k_write_size(cpu, ea.address, result, size);
    }

    update_flags_sub(cpu, src, 0, result, size);
}

void m68k_exec_ext(M68kCpu* cpu, u16 opcode) {
    int opmode = (opcode >> 6) & 0x7;
    int reg = opcode & 0x7;
    M68kSize size, result_size;

    if (opmode == 2) {
        size = SIZE_BYTE;
        result_size = SIZE_WORD;
    } else if (opmode == 3) {
        size = SIZE_WORD;
        result_size = SIZE_LONG;
    } else {
        return;
    }

    u32 val = cpu->d_regs[reg].l;
    u32 result;

    if (size == SIZE_BYTE) {
        result = (s32)(s8)(val & 0xFF);
    } else {
        result = (s32)(s16)(val & 0xFFFF);
    }

    if (result_size == SIZE_WORD) {
        cpu->d_regs[reg].l = (cpu->d_regs[reg].l & 0xFFFF0000) | (result & 0xFFFF);
        update_flags_logic(cpu, result & 0xFFFF, SIZE_WORD);
    } else {
        cpu->d_regs[reg].l = result;
        update_flags_logic(cpu, result, SIZE_LONG);
    }
}

void m68k_exec_abcd(M68kCpu* cpu, u16 opcode) {
    int rx = (opcode >> 9) & 0x7;
    int rm = (opcode >> 3) & 0x1;
    int ry = opcode & 0x7;

    u32 src, dest;

    if (rm) {
        cpu->a_regs[ry].l--;
        if (ry == 7) cpu->a_regs[ry].l--;
        src = m68k_read_8(cpu, cpu->a_regs[ry].l);

        cpu->a_regs[rx].l--;
        if (rx == 7) cpu->a_regs[rx].l--;
        dest = m68k_read_8(cpu, cpu->a_regs[rx].l);
    } else {
        src = cpu->d_regs[ry].l & 0xFF;
        dest = cpu->d_regs[rx].l & 0xFF;
    }

    u32 x = (cpu->sr & M68K_SR_X) ? 1 : 0;
    u32 bin_res = (src & 0xFF) + (dest & 0xFF) + x;
    u32 low_add = (src & 0x0F) + (dest & 0x0F) + x;
    u32 res = bin_res;
    if (low_add > 9) res += 6;
    bool c_out = bin_res > 0xFF;
    bool c_flag = c_out || (res > 0xFF) || ((res & 0xF0) > 0x90);
    if (c_flag) res += 0x60;

    u8 result = (u8)res;
    bool v_flag = ((~bin_res & result) & 0x80) != 0;

    cpu->sr &= ~(M68K_SR_N | M68K_SR_V | M68K_SR_C | M68K_SR_X);
    if (result & 0x80) cpu->sr |= M68K_SR_N;
    if (v_flag) cpu->sr |= M68K_SR_V;
    if (c_flag) cpu->sr |= M68K_SR_C | M68K_SR_X;

    if (result != 0) cpu->sr &= ~M68K_SR_Z;

    if (rm) {
        m68k_write_8(cpu, cpu->a_regs[rx].l, result);
    } else {
        cpu->d_regs[rx].l = (cpu->d_regs[rx].l & 0xFFFFFF00) | result;
    }
}

void m68k_exec_sbcd(M68kCpu* cpu, u16 opcode) {
    int rx = (opcode >> 9) & 0x7;
    int rm = (opcode >> 3) & 0x1;
    int ry = opcode & 0x7;

    u32 src, dst;

    if (rm) {
        cpu->a_regs[ry].l--;
        if (ry == 7) cpu->a_regs[ry].l--;
        src = m68k_read_8(cpu, cpu->a_regs[ry].l);

        cpu->a_regs[rx].l--;
        if (rx == 7) cpu->a_regs[rx].l--;
        dst = m68k_read_8(cpu, cpu->a_regs[rx].l);
    } else {
        src = cpu->d_regs[ry].l & 0xFF;
        dst = cpu->d_regs[rx].l & 0xFF;
    }

    u32 x = (cpu->sr & M68K_SR_X) ? 1 : 0;
    u32 bin_res = (dst & 0xFF) - (src & 0xFF) - x;
    u32 res = bin_res;
    int low_sub = (dst & 0x0F) - (src & 0x0F) - x;
    if (low_sub < 0) {
        res -= 6;
    }
    bool c_flag_sub = ((int)bin_res < 0);
    if (c_flag_sub) {
        res -= 0x60;
    }
    bool c_flag_sr = c_flag_sub || ((int)res < 0);

    u8 result = (u8)(res & 0xFF);
    u32 raw_res = bin_res & 0xFF;
    bool v_flag = ((~result & raw_res) & 0x80) != 0;
    if (v_flag && ((~src & dst) & 0x80) != 0 && c_flag_sr) {
        v_flag = false;
    }

    cpu->sr &= ~(M68K_SR_N | M68K_SR_V | M68K_SR_C | M68K_SR_X);
    if (result & 0x80) cpu->sr |= M68K_SR_N;
    if (v_flag) cpu->sr |= M68K_SR_V;
    if (c_flag_sr) cpu->sr |= M68K_SR_C | M68K_SR_X;

    if (result != 0) cpu->sr &= ~M68K_SR_Z;

    if (rm) {
        m68k_write_8(cpu, cpu->a_regs[rx].l, result);
    } else {
        cpu->d_regs[rx].l = (cpu->d_regs[rx].l & 0xFFFFFF00) | result;
    }
}

void m68k_exec_nbcd(M68kCpu* cpu, u16 opcode) {
    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;

    if (mode == 1 || (mode == 7 && reg > 1)) {
        m68k_exception(cpu, 4);
        return;
    }

    M68kEA ea = m68k_calc_ea(cpu, mode, reg, SIZE_BYTE);
    u32 dest = ea.value & 0xFF;
    u32 x = (cpu->sr & M68K_SR_X) ? 1 : 0;
    u32 bin_res = 0 - (dest & 0xFF) - x;
    u32 res = bin_res;
    int low_sub = 0 - (dest & 0x0F) - x;
    if (low_sub < 0) {
        res -= 6;
    }
    bool c_flag_sub = ((int)bin_res < 0);
    if (c_flag_sub) {
        res -= 0x60;
    }
    bool c_flag_sr = c_flag_sub || ((int)res < 0);

    u8 result = (u8)(res & 0xFF);
    u32 raw_res = bin_res & 0xFF;

    cpu->sr &= ~(M68K_SR_N | M68K_SR_V | M68K_SR_C | M68K_SR_X);
    if (result & 0x80) cpu->sr |= M68K_SR_N;

    bool v_flag = ((~result & raw_res) & 0x80) != 0;
    if (v_flag) cpu->sr |= M68K_SR_V;

    if (c_flag_sr) cpu->sr |= M68K_SR_C | M68K_SR_X;

    if (result != 0) cpu->sr &= ~M68K_SR_Z;

    if (ea.is_reg && !ea.is_addr) {
        cpu->d_regs[ea.reg_num].l = (cpu->d_regs[ea.reg_num].l & 0xFFFFFF00) | result;
    } else {
        m68k_write_8(cpu, ea.address, result);
    }
}

void m68k_exec_addi(M68kCpu* cpu, u16 opcode) {
    int size_bits = (opcode >> 6) & 0x3;
    M68kSize size;
    switch (size_bits) {
        case 0:
            size = SIZE_BYTE;
            break;
        case 1:
            size = SIZE_WORD;
            break;
        case 2:
            size = SIZE_LONG;
            break;
        default:
            return;
    }

    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;
    if (mode == 1 || (mode == 7 && reg > 1)) {
        m68k_exception(cpu, 4);
        return;
    }

    u32 imm;
    if (size == SIZE_BYTE) {
        imm = m68k_fetch(cpu) & 0xFF;
    } else if (size == SIZE_WORD) {
        imm = m68k_fetch(cpu);
    } else {
        imm = ((u32)m68k_fetch(cpu) << 16) | m68k_fetch(cpu);
    }

    /* The immediate fetch cost is spent before EA resolution, so it
     * survives a faulted operand access. */
    cpu->cycles_remaining -= (((opcode >> 6) & 0x3) == 2) ? 8 : 4;
    M68kEA ea = m68k_calc_ea(cpu, mode, reg, size);
    u32 dest = ea.value;
    u32 result = dest + imm;

    if (ea.is_reg && !ea.is_addr) {
        u32 mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;
        cpu->d_regs[ea.reg_num].l = (cpu->d_regs[ea.reg_num].l & ~mask) | (result & mask);
    } else {
        m68k_write_size(cpu, ea.address, result, size);
    }

    update_flags_add(cpu, imm, dest, result, size);
}

void m68k_exec_subi(M68kCpu* cpu, u16 opcode) {
    int size_bits = (opcode >> 6) & 0x3;
    M68kSize size;
    switch (size_bits) {
        case 0:
            size = SIZE_BYTE;
            break;
        case 1:
            size = SIZE_WORD;
            break;
        case 2:
            size = SIZE_LONG;
            break;
        default:
            return;
    }

    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;
    if (mode == 1 || (mode == 7 && reg > 1)) {
        m68k_exception(cpu, 4);
        return;
    }

    u32 imm;
    if (size == SIZE_BYTE) {
        imm = m68k_fetch(cpu) & 0xFF;
    } else if (size == SIZE_WORD) {
        imm = m68k_fetch(cpu);
    } else {
        imm = ((u32)m68k_fetch(cpu) << 16) | m68k_fetch(cpu);
    }

    /* The immediate fetch cost is spent before EA resolution, so it
     * survives a faulted operand access. */
    cpu->cycles_remaining -= (((opcode >> 6) & 0x3) == 2) ? 8 : 4;
    M68kEA ea = m68k_calc_ea(cpu, mode, reg, size);
    u32 dest = ea.value;
    u32 result = dest - imm;

    if (ea.is_reg && !ea.is_addr) {
        u32 mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;
        cpu->d_regs[ea.reg_num].l = (cpu->d_regs[ea.reg_num].l & ~mask) | (result & mask);
    } else {
        m68k_write_size(cpu, ea.address, result, size);
    }

    update_flags_sub(cpu, imm, dest, result, size);
}

void m68k_exec_negx(M68kCpu* cpu, u16 opcode) {
    int size_bits = (opcode >> 6) & 0x3;
    M68kSize size;
    switch (size_bits) {
        case 0:
            size = SIZE_BYTE;
            break;
        case 1:
            size = SIZE_WORD;
            break;
        case 2:
            size = SIZE_LONG;
            break;
        default:
            return;
    }

    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;
    if (mode == 1 || (mode == 7 && reg > 1)) {
        m68k_exception(cpu, 4);
        return;
    }
    M68kEA ea = m68k_calc_ea(cpu, mode, reg, size);
    u32 src = ea.value;
    u32 x = (cpu->sr & M68K_SR_X) ? 1 : 0;
    u32 result = 0 - src - x;

    if (ea.is_reg && !ea.is_addr) {
        u32 mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;
        cpu->d_regs[ea.reg_num].l = (cpu->d_regs[ea.reg_num].l & ~mask) | (result & mask);
    } else {
        m68k_write_size(cpu, ea.address, result, size);
    }

    u32 msb_mask = (size == SIZE_BYTE) ? 0x80 : (size == SIZE_WORD) ? 0x8000 : 0x80000000;
    u32 value_mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;

    bool old_z = (cpu->sr & M68K_SR_Z) != 0;
    cpu->sr &= ~(M68K_SR_N | M68K_SR_Z | M68K_SR_V | M68K_SR_C | M68K_SR_X);

    if (result & msb_mask) cpu->sr |= M68K_SR_N;

    if ((result & value_mask) != 0) {
        /* Z is cleared if result is non-zero, otherwise unchanged */
    } else if (old_z) {
        cpu->sr |= M68K_SR_Z;
    }

    /* V: overflow if sign changed unexpectedly.
     * For 0 - src - X: overflow when src had MSB set and result also has MSB set
     * (negating the most-negative value), adjusted for the X borrow. */
    bool sm = (src & msb_mask) != 0;
    bool rm = (result & msb_mask) != 0;
    if (sm && rm) cpu->sr |= M68K_SR_V;

    /* C/X: borrow occurred if (masked) src or result has MSB set */
    if (sm || rm) {
        cpu->sr |= M68K_SR_C;
        cpu->sr |= M68K_SR_X;
    }
}
