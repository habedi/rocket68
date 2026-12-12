/**
 * @file ops_control.c
 * @brief Control-flow and privileged opcode implementations.
 */
#include "m68k_internal.h"

bool m68k_check_condition(M68kCpu* cpu, int condition) {
    bool c = (cpu->sr & M68K_SR_C) != 0;
    bool v = (cpu->sr & M68K_SR_V) != 0;
    bool z = (cpu->sr & M68K_SR_Z) != 0;
    bool n = (cpu->sr & M68K_SR_N) != 0;

    switch (condition) {
        case 0:
            return true;
        case 1:
            return false;
        case 2:
            return !c && !z;
        case 3:
            return c || z;
        case 4:
            return !c;
        case 5:
            return c;
        case 6:
            return !z;
        case 7:
            return z;
        case 8:
            return !v;
        case 9:
            return v;
        case 10:
            return !n;
        case 11:
            return n;
        case 12:
            return (n && v) || (!n && !v);
        case 13:
            return (n && !v) || (!n && v);
        case 14:
            return (n && v && !z) || (!n && !v && !z);
        case 15:
            return z || (n && !v) || (!n && v);
        default:
            return false;
    }
}

void m68k_exec_bcc(M68kCpu* cpu, u16 opcode) {
    int cond = (opcode >> 8) & 0xF;
    s32 disp = (s8)(opcode & 0xFF);
    bool is_word = (opcode & 0xFF) == 0;

    if (is_word) {
        disp = (s16)m68k_fetch(cpu);
    }

    if (cond == 1) {
        /* BSR */
        u32 target = is_word ? (cpu->pc - 2) + disp : cpu->pc + disp;
        m68k_push_32(cpu, cpu->pc);
        /* BSR pushes the return address before the target prefetch
         * faults, and the pushed frame PC is the odd target itself. */
        if (target & 1) {
            m68k_raise_odd_target_fault(cpu, target, target);
            cpu->cycles_remaining -= 18;
            return;
        }
        if (m68k_is_unmapped_target(cpu, target)) {
            m68k_raise_bus_target_fault(cpu, target, target);
            cpu->cycles_remaining -= 18;
            return;
        }
        m68k_set_pc(cpu, target);
        cpu->cycles_remaining -= 18;
    } else if (m68k_check_condition(cpu, cond)) {
        /* Bcc taken */
        u32 target = is_word ? (cpu->pc - 2) + disp : cpu->pc + disp;
        if (m68k_is_unmapped_target(cpu, target) && !(target & 1)) {
            m68k_raise_bus_target_fault(cpu, target, cpu->ppc + 2);
            cpu->cycles_remaining -= 10;
            return;
        }
        m68k_set_pc(cpu, target);
        cpu->cycles_remaining -= 10;
    } else {
        /* Bcc not taken */
        int cycles = is_word ? 12 : 8;
        cpu->cycles_remaining -= cycles - (cpu->model == M68K_MODEL_68010 ? 2 : 0);
    }
}

static bool loop_memory_mode(unsigned mode) { return mode >= 2 && mode <= 4; }

static bool can_loop(u16 opcode) {
    unsigned src = (opcode >> 3) & 7;
    unsigned dest = (opcode >> 6) & 7;
    unsigned family = opcode >> 12;
    unsigned size = (opcode >> 6) & 3;

    /* Only the single-word memory forms in the 68010 loop-mode table qualify. */
    switch (family) {
        case 1:
        case 2:
        case 3:
            if (!loop_memory_mode(dest)) return false;
            if (src < 2) return family != 1 || src == 0;
            return loop_memory_mode(src);
        case 4:
            if (!loop_memory_mode(src)) return false;
            if ((opcode & 0xFFC0) == 0x4800) return true; /* NBCD */
            if (size == 3) return false;
            switch ((opcode >> 8) & 15) {
                case 0:  /* NEGX */
                case 2:  /* CLR */
                case 4:  /* NEG */
                case 6:  /* NOT */
                case 10: /* TST */
                    return true;
                default:
                    return false;
            }
        case 8: /* OR, SBCD */
        case 9: /* SUB, SUBA, SUBX */
        case 11: /* CMP, CMPA, EOR, CMPM */
        case 12: /* AND, ABCD */
        case 13: /* ADD, ADDA, ADDX */
            if (loop_memory_mode(src)) {
                return size != 3 || family == 9 || family == 11 || family == 13;
            }
            if (src != 1 || dest < 4 || size == 3) return false;
            return family == 9 || family == 11 || family == 13 ||
                   ((family == 8 || family == 12) && size == 0);
        case 14:
            return (opcode & 0x08C0) == 0x00C0 && loop_memory_mode(src);
        default:
            return false;
    }
}

static int loop_exit_delay(u16 body) {
    if ((body & 0xFF00) == 0x4200 && ((body >> 6) & 3) != 3) return 4; /* CLR */
    if ((body & 0xFFC0) == 0x4A80) return 0; /* TST.L */
    if ((body & 0xF000) == 0x2000 && (((body >> 3) & 7) >= 2 || ((body >> 6) & 7) == 4)) return 0;
    return 2;
}

void m68k_exec_dbcc(M68kCpu* cpu, u16 opcode) {
    int condition = (opcode >> 8) & 0xF;
    int reg = opcode & 0x7;
    bool is_68010 = cpu->model == M68K_MODEL_68010;
    bool looping = is_68010 && cpu->loop_active;
    s16 displacement = -4;
    if (looping) {
        cpu->pc += 2;
    } else {
        displacement = (s16)m68k_fetch(cpu);
    }

    if (m68k_check_condition(cpu, condition)) {
        cpu->loop_active = false;
        cpu->cycles_remaining -= is_68010 ? (looping ? 12 : 10) : 12;
        return;
    }

    u16 val = cpu->d_regs[reg].l & 0xFFFF;
    val--;

    if (val != 0xFFFF) {
        u32 target = (cpu->pc - 2) + displacement;
        /* A faulted loop branch suppresses the counter writeback and
         * pushes the instruction address plus 4. */
        if (target & 1) {
            cpu->cycles_remaining -= 10;
            m68k_raise_odd_target_fault(cpu, target, cpu->pc);
            return;
        }
        if (!looping && m68k_is_unmapped_target(cpu, target)) {
            cpu->cycles_remaining -= 10;
            m68k_raise_bus_target_fault(cpu, target, cpu->pc);
            return;
        }
        cpu->d_regs[reg].l = (cpu->d_regs[reg].l & 0xFFFF0000) | val;
        cpu->cycles_remaining -= looping ? 6 : 10;
        if (looping) {
            cpu->pc = target;
            if (cpu->pc_changed_cb) cpu->pc_changed_cb(cpu, target);
        } else {
            m68k_set_pc(cpu, target);
            if (is_68010 && displacement == -4 && !(cpu->sr & 0x8000) && cpu->pc == target) {
                cpu->bus_trace_mode = M68K_BUS_TRACE_OFF;
                cpu->ppc = target;
                u16 body = m68k_fetch(cpu);
                bool eligible = can_loop(body);
                if (eligible) m68k_fetch(cpu);
                cpu->pc = target;
                cpu->loop_pc = target;
                cpu->loop_body = body;
                cpu->loop_dbcc = opcode;
                cpu->loop_prefetched = true;
                cpu->loop_active = eligible;
            }
        }
    } else {
        cpu->d_regs[reg].l = (cpu->d_regs[reg].l & 0xFFFF0000) | val;
        cpu->loop_active = false;
        cpu->cycles_remaining -= is_68010 ? (looping ? 8 + loop_exit_delay(cpu->loop_body) : 16) : 14;
    }
}

void m68k_exec_scc(M68kCpu* cpu, u16 opcode) {
    int condition = (opcode >> 8) & 0xF;
    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;

    if (mode == 1 || (mode == 7 && reg > 1)) {
        m68k_exception(cpu, 4);
        return;
    }

    bool result = m68k_check_condition(cpu, condition);
    u8 val = result ? 0xFF : 0x00;

    M68kEA ea = m68k_calc_ea_addr(cpu, mode, reg, SIZE_BYTE);
    if (ea.is_reg && !ea.is_addr) {
        cpu->d_regs[ea.reg_num].l = (cpu->d_regs[ea.reg_num].l & 0xFFFFFF00) | val;
        cpu->cycles_remaining -= (cpu->model == M68K_MODEL_68010) ? 4 : (result ? 6 : 4);
    } else {
        m68k_write_8(cpu, ea.address, val);
        if (cpu->model == M68K_MODEL_68010) {
            static const int scc_extra[8] = {0, 0, 6, 8, 6, 4, 6, 4};
            cpu->cycles_remaining -= scc_extra[mode];
        } else {
            cpu->cycles_remaining -= 8;
        }
    }
}

void m68k_exec_jmp(M68kCpu* cpu, u16 opcode) {
    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;

    bool is_jsr = ((opcode >> 6) & 1) == 0;

    M68kEA ea = m68k_calc_ea_ctl(cpu, mode, reg, true);

    if (is_jsr) {
        /* JSR faults on the target prefetch before pushing the return
         * address, and the pushed frame PC is the PC after EA
         * resolution. */
        if (ea.address & 1) {
            m68k_raise_odd_target_fault(cpu, ea.address, cpu->pc);
            return;
        }
        if (m68k_is_unmapped_target(cpu, ea.address)) {
            m68k_raise_bus_target_fault(cpu, ea.address, cpu->pc);
            return;
        }
        m68k_push_32(cpu, cpu->pc);
    } else if (!(ea.address & 1) && m68k_is_unmapped_target(cpu, ea.address)) {
        m68k_raise_bus_target_fault(cpu, ea.address, cpu->ppc + 2);
        return;
    }

    m68k_set_pc(cpu, ea.address);
}

void m68k_exec_rts(M68kCpu* cpu, u16 opcode) {
    (void)opcode;
    m68k_set_pc(cpu, m68k_pop_32(cpu));
}

void m68k_exec_trap(M68kCpu* cpu, u16 opcode) {
    int vector = 32 + (opcode & 0xF);
    m68k_exception(cpu, vector);
}

static u32 rte_read_long(M68kCpu* cpu, u32 address) {
    if (cpu->read32_cb) return m68k_read_32(cpu, address);
    u32 high = m68k_read_16(cpu, address);
    return (high << 16) | m68k_read_16(cpu, address + 2);
}

enum {
    RTE_SR, RTE_PC_HIGH, RTE_PC_LOW, RTE_FORMAT, RTE_INTERNAL, RTE_PROBE
};

static void rte_read_header(M68kCpu* cpu, u32 sp, u16 header[RTE_PROBE + 1], u16 retry,
                            u32 fault_address, bool completed, u16 supplied_word) {
    static const u8 offsets[] = {0, 2, 4, 6, M68K_FORMAT8_INTERNAL, M68K_FORMAT8_SIZE - 2};
    const unsigned first = retry & M68K_FORMAT8_RTE_STAGE;
    for (unsigned stage = first; stage <= RTE_PROBE; stage++) {
        if (stage == RTE_INTERNAL && header[RTE_FORMAT] >> 12 != 8) break;
        if (stage == RTE_PROBE && (header[RTE_INTERNAL] & M68K_FORMAT8_VERSION_MASK)) break;

        bool retry_cycle = retry && stage == first;
        u32 address = retry_cycle ? fault_address : sp + offsets[stage];
        bool aggregate = stage == RTE_PC_HIGH &&
                         (retry_cycle ? (retry & M68K_FORMAT8_RTE_AGGREGATE) != 0 : cpu->read32_cb != NULL);
        if (retry_cycle && completed) {
            header[stage] = supplied_word;
            continue;
        }

        // The format 8 frame carries the words already read by the suspended RTE.
        cpu->fault_writeback = ((u32)header[RTE_SR] << 16) | header[RTE_FORMAT];
        cpu->fault_next_address = ((u32)header[RTE_PC_HIGH] << 16) | header[RTE_PC_LOW];
        cpu->fault_next_word = header[RTE_INTERNAL];
        cpu->fault_restart = (u16)(M68K_FORMAT8_RTE | stage | (aggregate ? M68K_FORMAT8_RTE_AGGREGATE : 0));
        if (aggregate) {
            u32 pc = m68k_read_32(cpu, address);
            header[RTE_PC_HIGH] = (u16)(pc >> 16);
            header[RTE_PC_LOW] = (u16)pc;
            stage++;
        } else {
            header[stage] = m68k_read_16(cpu, address);
        }
        cpu->fault_restart = 0;
    }
}

void m68k_exec_rte(M68kCpu* cpu, u16 opcode) {
    (void)opcode;
    if (!(cpu->sr & M68K_SR_S)) {
        cpu->pc -= 2;
        m68k_exception(cpu, 8);
        return;
    }

    /* Validate the 68010 frame before committing any register changes. */
    if (cpu->model >= M68K_MODEL_68010) {
        cpu->bus_trace_mode = M68K_BUS_TRACE_OFF;
        u16 header[RTE_PROBE + 1] = {0};
        u16 retry = 0, supplied_word = 0;
        u32 sp, fault_address = 0;
        bool completed = false;
    read_frame:
        sp = cpu->a_regs[7].l;
        rte_read_header(cpu, sp, header, retry, fault_address, completed, supplied_word);
        u16 new_sr = header[RTE_SR];
        u32 new_pc = ((u32)header[RTE_PC_HIGH] << 16) | header[RTE_PC_LOW];
        u16 fmt = header[RTE_FORMAT] >> 12;
        unsigned frame_size = 8;
        u16 ssw = 0;
        u16 restart = 0;
        u32 address = 0;
        u16 transfer_word = 0;
        u32 writeback = 0;
        u32 next_address = 0;
        u16 next_word = 0;
        u16 move_flags = 0;
        u16 transfer_opcode = 0;
        u16 movem_mask = 0;
        bool movem = false;
        bool tas = false;
        u32 loop_pc = 0;
        u16 loop_body = 0;
        u16 loop_dbcc = 0;
        bool saved_loop = false;
        bool move_read = false;
        bool move_write = false;
        bool rte = false;
        bool is_replay = false;
        bool opcode_sw_complete = false;
        u16 iib = 0;
        u16 dib = 0;
        u16 replay_opcode = 0;
        u32 replay_ppc = 0;
        u16 replay_loop_dbcc = 0;
        u16 replay_meta = 0;
        u32 replay_an0_val = 0;
        u32 replay_an1_val = 0;
        u16 replay_cache[6] = {0};
        if (fmt == 8) {
            restart = header[RTE_INTERNAL];
            if (restart & M68K_FORMAT8_VERSION_MASK) goto format_error;

            /* After the probe, a frame read fault takes the double bus-fault path. */
            cpu->in_bus_error = true;
            ssw = m68k_read_16(cpu, sp + 8);
            address = rte_read_long(cpu, sp + 10);
            u16 words[M68K_FORMAT8_SIZE / 2];
            for (unsigned offset = 16; offset < M68K_FORMAT8_SIZE - 2; offset += 2) {
                if (offset == 18 || offset == 22 || offset == M68K_FORMAT8_INTERNAL) continue;
                words[offset / 2] = m68k_read_16(cpu, sp + offset);
            }
            cpu->in_bus_error = false;

            iib = words[M68K_FORMAT8_INSTR_INPUT / 2];
            dib = words[M68K_FORMAT8_DATA_INPUT / 2];
            saved_loop = (restart & M68K_FORMAT8_LOOP) != 0;
            restart &= ~M68K_FORMAT8_LOOP;
            is_replay = (restart & M68K_FORMAT8_REPLAY) != 0;
            if (is_replay) {
                unsigned cache_count =
                    (restart & M68K_FORMAT8_REPLAY_CACHE_MASK) >> M68K_FORMAT8_REPLAY_CACHE_SHIFT;
                bool replay_if = (restart & M68K_FORMAT8_REPLAY_IF) != 0;
                bool replay_agg = (restart & M68K_FORMAT8_REPLAY_AGGREGATE) != 0;
                replay_opcode = words[M68K_FORMAT8_REPLAY_OPCODE / 2];
                replay_ppc = ((u32)words[M68K_FORMAT8_REPLAY_PPC / 2] << 16) |
                             words[M68K_FORMAT8_REPLAY_PPC / 2 + 1];
                replay_loop_dbcc = words[M68K_FORMAT8_REPLAY_LOOP_DBCC / 2];
                replay_meta = words[M68K_FORMAT8_REPLAY_META / 2];
                replay_an0_val = ((u32)words[M68K_FORMAT8_REPLAY_AN0 / 2] << 16) |
                                 words[M68K_FORMAT8_REPLAY_AN0 / 2 + 1];
                replay_an1_val = ((u32)words[M68K_FORMAT8_REPLAY_AN1 / 2] << 16) |
                                 words[M68K_FORMAT8_REPLAY_AN1 / 2 + 1];
                for (unsigned i = 0; i < 5; i++) {
                    replay_cache[i] = words[M68K_FORMAT8_REPLAY_CACHE / 2 + i];
                }
                replay_cache[5] = header[RTE_PROBE];
                bool has_an0 = (replay_meta & 0x0008u) != 0;
                bool has_an1 = (replay_meta & 0x0080u) != 0;
                unsigned an0_reg = replay_meta & 7u;
                unsigned an1_reg = (replay_meta >> 4) & 7u;
                bool valid_replay = cache_count <= 6 &&
                                    ((restart & M68K_FORMAT8_REPLAY_CYCLE_MASK) != 0 || cache_count == 0) &&
                                    (replay_meta & 0xE000u) == 0x2000u &&
                                    !(has_an1 && (!has_an0 || an0_reg == an1_reg)) &&
                                    !(replay_agg && (ssw & M68K_FORMAT8_SSW_RR)) &&
                                    (!replay_if || (ssw & 0x2080u) == 0x2080u) &&
                                    (replay_ppc & 1u) == 0 &&
                                    (!saved_loop || ((replay_loop_dbcc & 0xF0F8u) == 0x50C8u &&
                                                     can_loop(replay_opcode)));
                if (!valid_replay) goto format_error;
                frame_size = M68K_FORMAT8_SIZE;
            } else {
                movem = !saved_loop && (restart & ~M68K_FORMAT8_MOVEM_SECOND) == M68K_FORMAT8_MOVEM;
                tas = !saved_loop && m68k_tas_restart(restart);
                const unsigned stage = restart & M68K_FORMAT8_RTE_STAGE;
                const bool aggregate = (restart & M68K_FORMAT8_RTE_AGGREGATE) != 0;
                rte = !saved_loop &&
                      (restart & ~(M68K_FORMAT8_RTE_STAGE | M68K_FORMAT8_RTE_AGGREGATE)) ==
                          M68K_FORMAT8_RTE &&
                      stage <= RTE_PROBE && (new_sr & M68K_SR_S) && (ssw & 0x3880) == 0x1080 &&
                      (!aggregate || (stage == RTE_PC_HIGH && !(ssw & M68K_FORMAT8_SSW_RR)));
                u16 move_tag = restart & ~(M68K_FORMAT8_MOVE_LONG | M68K_FORMAT8_MOVE_NEXT);
                move_write = move_tag == M68K_FORMAT8_MOVE_WRITE ||
                             (move_tag & ~7u) == (M68K_FORMAT8_MOVE_WRITE | M68K_FORMAT8_WRITEBACK);
                move_read = move_tag == M68K_FORMAT8_MOVE_READ ||
                            (move_tag & ~7u) == (M68K_FORMAT8_MOVE_READ | M68K_FORMAT8_WRITEBACK);
                if ((restart & M68K_FORMAT8_MOVE_NEXT) && !(restart & M68K_FORMAT8_MOVE_LONG)) {
                    move_read = false;
                    move_write = false;
                }
                transfer_opcode = words[M68K_FORMAT8_TRANSFER_OPCODE / 2];
                if (move_read) {
                    unsigned source = transfer_opcode & 0x3F;
                    unsigned size_bits = transfer_opcode >> 12;
                    unsigned dest_mode = (transfer_opcode >> 6) & 7;
                    unsigned dest_reg = (transfer_opcode >> 9) & 7;
                    move_read = source >= 0x10 && source <= 0x3B && size_bits >= 1 && size_bits <= 3 &&
                                (size_bits == 2) == ((restart & M68K_FORMAT8_MOVE_LONG) != 0) &&
                                (dest_mode != 7 || dest_reg <= 1) && (dest_mode != 1 || size_bits != 1);
                }
                if (movem) {
                    movem_mask = words[M68K_FORMAT8_MOVEM_MASK / 2];
                    movem = m68k_movem_valid(transfer_opcode) && movem_mask != 0 &&
                            (!(restart & M68K_FORMAT8_MOVEM_SECOND) || (transfer_opcode & 0x0040));
                }
                if (tas) {
                    unsigned ea = transfer_opcode & 0x3F;
                    const u16 cycle = M68K_FORMAT8_SSW_RMW | M68K_FORMAT8_SSW_BYTE;
                    tas = (transfer_opcode & 0xFFC0) == 0x4AC0 && ea >= 0x10 && ea <= 0x39 &&
                          (!(restart & M68K_FORMAT8_WRITEBACK) || (ea >> 3) == 3) &&
                          (ssw & cycle) == cycle;
                }
                opcode_sw_complete = !saved_loop && restart == M68K_FORMAT8_RESTART_OPCODE &&
                                     (ssw & M68K_FORMAT8_SSW_RR) != 0 &&
                                     (ssw & 0x2080u) == 0x2080u;
                if (move_read || move_write || movem || tas || rte || opcode_sw_complete ||
                    (!saved_loop && restart == M68K_FORMAT8_RESTART_OPCODE &&
                     !(ssw & M68K_FORMAT8_SSW_RR))) {
                    frame_size = M68K_FORMAT8_SIZE;
                    bool load = rte || move_read || (movem && (transfer_opcode & 0x0400));
                    transfer_word = words[(load ? M68K_FORMAT8_DATA_INPUT : 16) / 2];
                    writeback = ((u32)words[M68K_FORMAT8_WRITEBACK_VALUE / 2] << 16) |
                                words[M68K_FORMAT8_WRITEBACK_VALUE / 2 + 1];
                    move_flags = words[M68K_FORMAT8_MOVE_CCR / 2];
                    next_address = ((u32)words[M68K_FORMAT8_NEXT_ADDRESS / 2] << 16) |
                                   words[M68K_FORMAT8_NEXT_ADDRESS / 2 + 1];
                    next_word = words[M68K_FORMAT8_NEXT_WORD / 2];
                    loop_pc = ((u32)words[M68K_FORMAT8_LOOP_PC / 2] << 16) |
                              words[M68K_FORMAT8_LOOP_PC / 2 + 1];
                    loop_body = words[M68K_FORMAT8_LOOP_BODY / 2];
                    loop_dbcc = words[M68K_FORMAT8_LOOP_DBCC / 2];
                }
            }
        }
        bool invalid_loop = saved_loop && !is_replay &&
                            ((loop_pc & 1) || (loop_dbcc & 0xF0F8) != 0x50C8 ||
                             loop_body < 0x1000 || loop_body >= 0x4000 ||
                             !can_loop(loop_body) ||
                             (move_read && loop_body != transfer_opcode));
        if ((fmt != 0 && frame_size == 8) || invalid_loop) goto format_error;
        cpu->a_regs[7].l = sp + frame_size;
        m68k_set_sr(cpu, new_sr);
        if (is_replay) {
            if (replay_meta & 0x0008u) cpu->a_regs[replay_meta & 7u].l = replay_an0_val;
            if (replay_meta & 0x0080u) cpu->a_regs[(replay_meta >> 4) & 7u].l = replay_an1_val;
            for (int i = 0; i < 8; i++) cpu->replay_a_regs[i] = cpu->a_regs[i].l;
            cpu->replay_ccr = (u8)((replay_meta >> 8) & 0x1Fu);
            cpu->sr = (cpu->sr & ~0x1Fu) | cpu->replay_ccr;
            cpu->replay_opcode = replay_opcode;
            cpu->replay_ppc = replay_ppc;
            cpu->replay_target_cycle = (u8)(restart & M68K_FORMAT8_REPLAY_CYCLE_MASK);
            cpu->replay_cycle = 0;
            cpu->replay_cache_idx = 0;
            cpu->replay_cache_count =
                (u8)((restart & M68K_FORMAT8_REPLAY_CACHE_MASK) >> M68K_FORMAT8_REPLAY_CACHE_SHIFT);
            for (int i = 0; i < 6; i++) cpu->replay_cache[i] = replay_cache[i];
            cpu->replay_fault_address = address;
            cpu->replay_completed = (ssw & M68K_FORMAT8_SSW_RR) != 0;
            cpu->replay_supplied = (restart & M68K_FORMAT8_REPLAY_IF) ? iib : dib;
            cpu->replay_aggregate = false;
            cpu->ppc = replay_ppc;
            cpu->pc = replay_ppc + 2;
            cpu->ir = replay_opcode;
            if (saved_loop && !(new_sr & 0x8000)) {
                cpu->loop_pc = replay_ppc;
                cpu->loop_body = replay_opcode;
                cpu->loop_dbcc = replay_loop_dbcc;
                cpu->loop_active = true;
                cpu->loop_prefetched = false;
            }
            cpu->bus_trace_mode = M68K_BUS_TRACE_REPLAY;
            m68k_replay_instruction(cpu, replay_opcode);
            new_pc = cpu->pc;
        } else if (opcode_sw_complete) {
            cpu->ppc = new_pc;
            cpu->pc = new_pc + 2;
            cpu->ir = iib;
            cpu->replay_opcode = iib;
            cpu->replay_ppc = new_pc;
            cpu->replay_ccr = (u8)(cpu->sr & 0x1Fu);
            cpu->replay_cycle = 0;
            cpu->replay_cache_count = 0;
            cpu->replay_aggregate = false;
            for (int i = 0; i < 8; i++) cpu->replay_a_regs[i] = cpu->a_regs[i].l;
            cpu->bus_trace_mode = M68K_BUS_TRACE_RECORD;
            m68k_replay_instruction(cpu, iib);
            new_pc = cpu->pc;
        } else if (rte) {
            cpu->pc = new_pc;
            retry = restart;
            fault_address = address;
            completed = (ssw & M68K_FORMAT8_SSW_RR) != 0;
            supplied_word = transfer_word;
            header[RTE_SR] = (u16)(writeback >> 16);
            header[RTE_FORMAT] = (u16)writeback;
            header[RTE_PC_HIGH] = (u16)(next_address >> 16);
            header[RTE_PC_LOW] = (u16)next_address;
            header[RTE_INTERNAL] = next_word;
            cpu->cycles_remaining -= completed ? 86 : 88;
            goto read_frame;
        }
        if (move_read || move_write || movem || tas) {
            // A second fault must stack the suspended instruction after the RTE frame is popped.
            cpu->pc = new_pc;
            if (saved_loop && new_pc == loop_pc + 2 && !(new_sr & 0x8000)) {
                cpu->loop_pc = loop_pc;
                cpu->loop_body = loop_body;
                cpu->loop_dbcc = loop_dbcc;
                cpu->loop_active = true;
                cpu->loop_prefetched = false;
                cpu->ir = loop_body;
            }
            cpu->fault_restart = restart;
            cpu->fault_writeback = writeback;
            cpu->fault_next_address = next_address;
            cpu->fault_next_word = next_word;
            cpu->fault_move_flags = move_flags;
            bool completed = (ssw & M68K_FORMAT8_SSW_RR) != 0;
            if (tas) {
                cpu->fault_transfer_opcode = transfer_opcode;
                m68k_transfer_tas(cpu, address, completed);
            } else if (movem) {
                cpu->fault_transfer_opcode = transfer_opcode;
                cpu->fault_movem_mask = movem_mask;
                m68k_transfer_movem(cpu, address, transfer_word, true, completed);
            } else if (move_read) {
                cpu->fault_transfer_opcode = transfer_opcode;
                m68k_finish_move_read(cpu, address, transfer_word, completed);
                new_pc = cpu->pc;
            } else {
                M68kSize size = ssw & M68K_FORMAT8_SSW_BYTE ? SIZE_BYTE : SIZE_WORD;
                m68k_finish_move_write(cpu, address, transfer_word, size, completed);
            }
        }
        if (frame_size == M68K_FORMAT8_SIZE) {
            cpu->cycles_remaining -= (ssw & M68K_FORMAT8_SSW_RR) ? 86 : 88;
        }
        if (cpu->loop_active) {
            if (cpu->pc_changed_cb) cpu->pc_changed_cb(cpu, new_pc);
        } else {
            m68k_set_pc(cpu, new_pc);
        }
        return;

    format_error:
        cpu->pc -= 2;
        m68k_exception(cpu, 14);
        return;
    }

    u16 new_sr = m68k_pop_16(cpu);
    u32 new_pc = m68k_pop_32(cpu);
    m68k_set_sr(cpu, new_sr);
    m68k_set_pc(cpu, new_pc);
}

void m68k_exec_chk(M68kCpu* cpu, u16 opcode) {
    int reg_idx = (opcode >> 9) & 0x7;
    int mode = (opcode >> 3) & 0x7;
    int reg = opcode & 0x7;

    if (mode == 1 || (mode == 7 && reg > 4)) {
        m68k_exception(cpu, 4);
        return;
    }

    M68kEA ea = m68k_calc_ea(cpu, mode, reg, SIZE_WORD);
    s16 src = (s16)(cpu->d_regs[reg_idx].l & 0xFFFF);
    s16 bound = (s16)ea.value;

    cpu->sr &= ~(M68K_SR_N | M68K_SR_Z | M68K_SR_V | M68K_SR_C);
    if (src < 0) {
        cpu->sr |= M68K_SR_N;
    }

    if (src >= 0 && src <= bound) {
        return;
    }

    /* The greater-than-bound path costs 38 cycles. The negative path
     * costs 40, except that the microcode re-checks the raw N flag of
     * bound minus value without overflow correction and takes the
     * 38-cycle path when it is set. The dispatch charge is suppressed. */
    int trap_cost;
    if (cpu->model == M68K_MODEL_68010) {
        trap_cost = (src > bound) ? 42 : 44;
    } else {
        u16 rdiff = (u16)((u16)bound - (u16)src);
        trap_cost = (src > bound) ? 38 : ((rdiff & 0x8000) ? 38 : 40);
    }
    cpu->cycles_remaining -= trap_cost;
    m68k_exception(cpu, 6);
}

void m68k_exec_trapv(M68kCpu* cpu, u16 opcode) {
    (void)opcode;
    if (cpu->sr & M68K_SR_V) {
        m68k_exception(cpu, 7);
    }
}

void m68k_exec_rtr(M68kCpu* cpu, u16 opcode) {
    (void)opcode;
    u16 ccr = m68k_pop_16(cpu);
    u32 return_pc = m68k_pop_32(cpu);

    cpu->sr = (cpu->sr & 0xFF00) | (ccr & 0x1F);
    m68k_set_pc(cpu, return_pc);
}

void m68k_exec_stop(M68kCpu* cpu, u16 opcode) {
    (void)opcode;

    if (!(cpu->sr & M68K_SR_S)) {
        cpu->pc -= 2;
        m68k_exception(cpu, 8);
        return;
    }

    u16 imm = m68k_fetch(cpu);
    m68k_set_sr(cpu, imm);
    cpu->stopped = true;
}

void m68k_exec_reset(M68kCpu* cpu, u16 opcode) {
    (void)opcode;
    if (!(cpu->sr & M68K_SR_S)) {
        cpu->pc -= 2;
        m68k_exception(cpu, 8);
        return;
    }

    if (cpu->reset_cb) {
        cpu->reset_cb(cpu);
    }
}

void m68k_exec_movec(M68kCpu* cpu, u16 opcode) {
    (void)opcode;
    if (!(cpu->sr & M68K_SR_S)) {
        cpu->pc -= 2;
        m68k_exception(cpu, 8);
        return;
    }

    u16 ext = m68k_fetch(cpu);
    bool is_addr = (ext >> 15) & 1;
    int reg_num = (ext >> 12) & 0x7;
    int ctrl_reg = ext & 0xFFF;

    u32* gpr = is_addr ? &cpu->a_regs[reg_num].l : &cpu->d_regs[reg_num].l;

    bool to_ctrl = (opcode & 1) != 0;

    /* An undefined control register raises an illegal instruction
     * exception on real hardware. */
    if (ctrl_reg != 0x000 && ctrl_reg != 0x001 && ctrl_reg != 0x800 && ctrl_reg != 0x801) {
        m68k_exception(cpu, 4);
        return;
    }

    if (to_ctrl) {
        switch (ctrl_reg) {
            case 0x000:
                cpu->sfc = *gpr & 7;
                break;
            case 0x001:
                cpu->dfc = *gpr & 7;
                break;
            case 0x800:
                cpu->usp = *gpr;
                break;
            default:
                cpu->vbr = *gpr;
                break;
        }
    } else {
        switch (ctrl_reg) {
            case 0x000:
                *gpr = cpu->sfc & 7;
                break;
            case 0x001:
                *gpr = cpu->dfc & 7;
                break;
            case 0x800:
                *gpr = cpu->usp;
                break;
            default:
                *gpr = cpu->vbr;
                break;
        }
    }
}

void m68k_exec_rtd(M68kCpu* cpu, u16 opcode) {
    (void)opcode;
    s16 disp = (s16)m68k_fetch(cpu);
    u32 ret_addr = m68k_pop_32(cpu);
    cpu->a_regs[7].l += disp;
    m68k_set_pc(cpu, ret_addr);
}

void m68k_exec_bkpt(M68kCpu* cpu, u16 opcode) {
    (void)opcode;
    if (cpu->fc_cb) cpu->fc_cb(cpu, M68K_FC_CPU_SPACE);
    m68k_exception(cpu, 4);
}
