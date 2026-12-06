/**
 * @file ops_bit.c
 * @brief Bit manipulation opcode implementations.
 */
#include "m68k_internal.h"

static u32 get_bit_mask(int bit_num, bool is_register) {
    if (is_register) {
        return 1u << (bit_num & 31);
    } else {
        return 1u << (bit_num & 7);
    }
}

void m68k_exec_btst(M68kCpu* cpu, u16 opcode) {
    bool is_dynamic = (opcode & 0x0100) != 0;
    int bit_num;
    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;

    if (mode == 1 || (mode == 7 && (reg > 4 || (!is_dynamic && reg == 4)))) {
        m68k_exception(cpu, 4);
        return;
    }

    if (is_dynamic) {
        int dn = (opcode >> 9) & 0x7;
        bit_num = cpu->d_regs[dn].l;
    } else {
        bit_num = m68k_fetch(cpu) & 0xFF;
    }

    bool is_register = (mode == 0);
    u32 mask = get_bit_mask(bit_num, is_register);

    u32 data;
    if (is_register) {
        data = cpu->d_regs[reg].l;
    } else {
        M68kEA ea = m68k_calc_ea(cpu, mode, reg, SIZE_BYTE);
        data = ea.value & 0xFF;
    }

    if (data & mask)
        cpu->sr &= ~M68K_SR_Z;
    else
        cpu->sr |= M68K_SR_Z;
}

void m68k_exec_bset(M68kCpu* cpu, u16 opcode) {
    bool is_dynamic = (opcode & 0x0100) != 0;
    int bit_num;
    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;

    if (mode == 1 || (mode == 7 && reg > 1)) {
        m68k_exception(cpu, 4);
        return;
    }

    if (is_dynamic) {
        int dn = (opcode >> 9) & 0x7;
        bit_num = cpu->d_regs[dn].l;
    } else {
        bit_num = m68k_fetch(cpu) & 0xFF;
    }

    bool is_register = (mode == 0);
    u32 mask = get_bit_mask(bit_num, is_register);

    if (is_register) {
        u32 data = cpu->d_regs[reg].l;

        if (data & mask)
            cpu->sr &= ~M68K_SR_Z;
        else
            cpu->sr |= M68K_SR_Z;
        cpu->d_regs[reg].l = data | mask;
    } else {
        M68kEA ea = m68k_calc_ea(cpu, mode, reg, SIZE_BYTE);
        u8 data = ea.value & 0xFF;
        if (data & mask)
            cpu->sr &= ~M68K_SR_Z;
        else
            cpu->sr |= M68K_SR_Z;
        m68k_write_8(cpu, ea.address, data | mask);
    }
}

void m68k_exec_bclr(M68kCpu* cpu, u16 opcode) {
    bool is_dynamic = (opcode & 0x0100) != 0;
    int bit_num;
    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;

    if (mode == 1 || (mode == 7 && reg > 1)) {
        m68k_exception(cpu, 4);
        return;
    }

    if (is_dynamic) {
        int dn = (opcode >> 9) & 0x7;
        bit_num = cpu->d_regs[dn].l;
    } else {
        bit_num = m68k_fetch(cpu) & 0xFF;
    }

    bool is_register = (mode == 0);
    u32 mask = get_bit_mask(bit_num, is_register);

    if (is_register) {
        u32 data = cpu->d_regs[reg].l;
        if (data & mask)
            cpu->sr &= ~M68K_SR_Z;
        else
            cpu->sr |= M68K_SR_Z;
        cpu->d_regs[reg].l = data & ~mask;
    } else {
        M68kEA ea = m68k_calc_ea(cpu, mode, reg, SIZE_BYTE);
        u8 data = ea.value & 0xFF;
        if (data & mask)
            cpu->sr &= ~M68K_SR_Z;
        else
            cpu->sr |= M68K_SR_Z;
        m68k_write_8(cpu, ea.address, data & ~mask);
    }
}

void m68k_exec_bchg(M68kCpu* cpu, u16 opcode) {
    bool is_dynamic = (opcode & 0x0100) != 0;
    int bit_num;
    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;

    if (mode == 1 || (mode == 7 && reg > 1)) {
        m68k_exception(cpu, 4);
        return;
    }

    if (is_dynamic) {
        int dn = (opcode >> 9) & 0x7;
        bit_num = cpu->d_regs[dn].l;
    } else {
        bit_num = m68k_fetch(cpu) & 0xFF;
    }

    bool is_register = (mode == 0);
    u32 mask = get_bit_mask(bit_num, is_register);

    if (is_register) {
        u32 data = cpu->d_regs[reg].l;
        if (data & mask)
            cpu->sr &= ~M68K_SR_Z;
        else
            cpu->sr |= M68K_SR_Z;
        cpu->d_regs[reg].l = data ^ mask;
    } else {
        M68kEA ea = m68k_calc_ea(cpu, mode, reg, SIZE_BYTE);
        u8 data = ea.value & 0xFF;
        if (data & mask)
            cpu->sr &= ~M68K_SR_Z;
        else
            cpu->sr |= M68K_SR_Z;
        m68k_write_8(cpu, ea.address, data ^ mask);
    }
}

static bool tas_allow_write(M68kCpu* cpu, u8 data) {
    update_flags_logic(cpu, data, SIZE_BYTE);
    return !cpu->tas_cb || cpu->tas_cb(cpu) != 0;
}

void m68k_transfer_tas(M68kCpu* cpu, u32 address, bool completed) {
    cpu->ir = cpu->fault_transfer_opcode;
    cpu->fault_next_word = 0;
    u8 data = completed ? 0 : m68k_read_8(cpu, address);

    if (cpu->fault_restart & M68K_FORMAT8_WRITEBACK) {
        cpu->a_regs[cpu->ir & 7].l = cpu->fault_writeback;
        cpu->fault_restart &= ~M68K_FORMAT8_WRITEBACK;
    }
    if (!completed) {
        cpu->fault_next_word = data;
        if (tas_allow_write(cpu, data)) m68k_write_8(cpu, address, data | 0x80);
    }
    cpu->fault_restart = 0;
}

void m68k_exec_tas(M68kCpu* cpu, u16 opcode) {
    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;

    /* Only data alterable EAs are valid. This also covers 0x4AFC (ILLEGAL). */
    if (mode == 1 || (mode == 7 && reg > 1)) {
        m68k_exception(cpu, 4);
        return;
    }

    if (cpu->model == M68K_MODEL_68010 && mode >= 2) {
        M68kEA ea = m68k_calc_ea_addr(cpu, mode == 3 ? 2 : mode, reg, SIZE_BYTE);
        cpu->fault_restart = M68K_FORMAT8_TAS;
        cpu->fault_transfer_opcode = opcode;
        cpu->fault_pc = cpu->pc;
        cpu->fault_pc_valid = true;
        // Postincrement commits after the read, even if the write then faults.
        if (mode == 3) {
            cpu->fault_restart |= M68K_FORMAT8_WRITEBACK;
            cpu->fault_writeback = ea.address + (reg == 7 ? 2 : 1);
        }
        m68k_transfer_tas(cpu, ea.address, false);
        return;
    }

    M68kEA ea = m68k_calc_ea(cpu, mode, reg, SIZE_BYTE);
    u8 data = (u8)ea.value;
    if (tas_allow_write(cpu, data)) {
        data |= 0x80;
        if (ea.is_reg) {
            cpu->d_regs[ea.reg_num].l = (cpu->d_regs[ea.reg_num].l & 0xFFFFFF00) | data;
        } else {
            m68k_write_8(cpu, ea.address, data);
        }
    }
}
