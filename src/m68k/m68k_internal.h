/**
 * @file m68k_internal.h
 * @brief Internal declarations for opcode handlers and core helpers.
 */
#ifndef M68K_INTERNAL_H
#define M68K_INTERNAL_H

#include <stdbool.h>

#include "../../include/m68k.h"

/** @brief Effective-address resolution result used by opcode handlers. */
typedef struct
{
    u32 value; /**< Loaded EA value. */
    u32 address; /**< Computed EA address when applicable. */
    bool is_reg; /**< True when EA targets a register. */
    int reg_num; /**< Register index for register EAs. */
    bool is_addr; /**< True when register EA is an address register. */
} M68kEA;

u8 m68k_read_8(M68kCpu* cpu, u32 address);
u16 m68k_read_16(M68kCpu* cpu, u32 address);
u32 m68k_read_32(M68kCpu* cpu, u32 address);

#define m68k_read(cpu, addr, type) \
    _Generic((type), u8: m68k_read_8, u16: m68k_read_16, u32: m68k_read_32)(cpu, addr)

void m68k_write_8(M68kCpu* cpu, u32 address, u8 value);
void m68k_write_16(M68kCpu* cpu, u32 address, u16 value);
void m68k_write_32(M68kCpu* cpu, u32 address, u32 value);

#define m68k_write(cpu, addr, value) \
    _Generic((value), u8: m68k_write_8, u16: m68k_write_16, u32: m68k_write_32)(cpu, addr, value)

u32 m68k_read_size(M68kCpu* cpu, u32 address, M68kSize size);
void m68k_write_size(M68kCpu* cpu, u32 address, u32 value, M68kSize size);

enum {
    M68K_BUS_TRACE_OFF = 0,
    M68K_BUS_TRACE_RECORD = 1,
    M68K_BUS_TRACE_REPLAY = 2
};

enum {
    M68K_FORMAT8_SIZE = 58,
    M68K_FORMAT8_VERSION_MASK = 0x3C00,
    M68K_FORMAT8_DATA_INPUT = 20,
    M68K_FORMAT8_INSTR_INPUT = 24,
    M68K_FORMAT8_INTERNAL = 26,
    M68K_FORMAT8_WRITEBACK_VALUE = 28,
    M68K_FORMAT8_MOVE_CCR = 32,
    M68K_FORMAT8_NEXT_ADDRESS = 34,
    M68K_FORMAT8_NEXT_WORD = 38,
    M68K_FORMAT8_TRANSFER_OPCODE = 40,
    M68K_FORMAT8_LOOP_PC = 42,
    M68K_FORMAT8_LOOP_BODY = 46,
    M68K_FORMAT8_LOOP_DBCC = 48,
    M68K_FORMAT8_MOVEM_MASK = 50,
    M68K_FORMAT8_RESTART_OPCODE = 1,
    M68K_FORMAT8_TAS = 4,
    M68K_FORMAT8_MOVE_WRITE = 0x10,
    M68K_FORMAT8_MOVE_LONG = 0x20,
    M68K_FORMAT8_MOVE_NEXT = 0x40,
    M68K_FORMAT8_MOVE_READ = 0x80,
    M68K_FORMAT8_LOOP = 0x100,
    M68K_FORMAT8_MOVEM = 0x200,
    M68K_FORMAT8_RTE = 0x4000,
    M68K_FORMAT8_RTE_STAGE = 7,
    M68K_FORMAT8_RTE_AGGREGATE = 8,
    M68K_FORMAT8_MOVEM_SECOND = 1,
    M68K_FORMAT8_WRITEBACK = 8,
    M68K_FORMAT8_SSW_RR = 0x8000,
    M68K_FORMAT8_SSW_RMW = 0x0800,
    M68K_FORMAT8_SSW_BYTE = 0x0100,
    M68K_FORMAT8_REPLAY = 0x8000,
    M68K_FORMAT8_REPLAY_IF = 0x0200,
    M68K_FORMAT8_REPLAY_AGGREGATE = 0x0080,
    M68K_FORMAT8_REPLAY_CACHE_SHIFT = 4,
    M68K_FORMAT8_REPLAY_CACHE_MASK = 0x0070,
    M68K_FORMAT8_REPLAY_CYCLE_MASK = 0x000F,
    M68K_FORMAT8_REPLAY_OPCODE = 28,
    M68K_FORMAT8_REPLAY_PPC = 30,
    M68K_FORMAT8_REPLAY_LOOP_DBCC = 34,
    M68K_FORMAT8_REPLAY_META = 36,
    M68K_FORMAT8_REPLAY_AN0 = 38,
    M68K_FORMAT8_REPLAY_AN1 = 42,
    M68K_FORMAT8_REPLAY_CACHE = 46
};

static inline bool m68k_tas_restart(u16 restart) {
    return (restart & ~M68K_FORMAT8_WRITEBACK) == M68K_FORMAT8_TAS;
}

u16 m68k_fetch(M68kCpu * cpu);
u32 fetch_extension(M68kCpu * cpu);
M68kEA m68k_calc_ea(M68kCpu* cpu, int mode, int reg, M68kSize size);
M68kEA m68k_calc_ea_addr(M68kCpu* cpu, int mode, int reg, M68kSize size);
M68kEA m68k_calc_ea_ctl(M68kCpu* cpu, int mode, int reg, bool is_jmp);
M68kEA m68k_calc_ea_addr_nocost(M68kCpu* cpu, int mode, int reg, M68kSize size);
static const int m68k_ea_cycle_table[12][2] = {
    {0, 0},   {0, 0},  {4, 8},   {4, 8},  {6, 10},  {8, 12},
    {10, 14}, {8, 12}, {12, 16}, {8, 12}, {10, 14}, {4, 8},
};

static inline int m68k_ea_cycles(int mode, int reg, M68kSize size) {
    int idx;
    if (mode <= 6) {
        idx = mode;
    } else {
        switch (reg) {
            case 0:
                idx = 7;
                break;
            case 1:
                idx = 8;
                break;
            case 2:
                idx = 9;
                break;
            case 3:
                idx = 10;
                break;
            case 4:
                idx = 11;
                break;
            default:
                return 0;
        }
    }
    return m68k_ea_cycle_table[idx][size == SIZE_LONG ? 1 : 0];
}

/* Reads a word without wait states, faults, or cycle cost. Used to model
 * internal prefetch latches in fault frames. */
static inline u16 m68k_peek_word(M68kCpu* cpu, u32 address) {
    address &= 0x00FFFFFFu;
    if (cpu->read16_cb) {
        return cpu->read16_cb(cpu, address);
    }
    if (cpu->memory && address + 1 < cpu->memory_size) {
        return (u16)((cpu->memory[address] << 8) | cpu->memory[address + 1]);
    }
    return 0;
}
int m68k_control_ea_cycles(int mode, int reg, bool is_jmp);
int m68k_movem_ea_cycles(int mode, int reg, bool mem_to_reg);

void m68k_push_32(M68kCpu* cpu, u32 value);
u32 m68k_pop_32(M68kCpu * cpu);
void m68k_push_16(M68kCpu* cpu, u16 value);
u16 m68k_pop_16(M68kCpu * cpu);

#include <stdnoreturn.h>

bool m68k_check_condition(M68kCpu* cpu, int condition);

void m68k_exception(M68kCpu* cpu, int vector);
void m68k_raise_odd_target_fault(M68kCpu* cpu, u32 target, u32 fault_pc);
void m68k_raise_bus_target_fault(M68kCpu* cpu, u32 target, u32 fault_pc);
bool m68k_is_unmapped_target(M68kCpu* cpu, u32 target);
void m68k_raise_illegal_ea(M68kCpu* cpu);

void update_flags_logic(M68kCpu* cpu, u32 result, M68kSize size);
void update_flags_add(M68kCpu* cpu, u32 src, u32 dest, u32 result, M68kSize size);
void update_flags_sub(M68kCpu* cpu, u32 src, u32 dest, u32 result, M68kSize size);
void update_flags_cmp(M68kCpu* cpu, u32 src, u32 dest, u32 result, M68kSize size);

void m68k_exec_add(M68kCpu* cpu, u16 opcode);
void m68k_exec_addq(M68kCpu* cpu, u16 opcode);
void m68k_exec_addx(M68kCpu* cpu, u16 opcode);
void m68k_exec_addi(M68kCpu* cpu, u16 opcode);
void m68k_exec_sub(M68kCpu* cpu, u16 opcode);
void m68k_exec_subq(M68kCpu* cpu, u16 opcode);
void m68k_exec_subx(M68kCpu* cpu, u16 opcode);
void m68k_exec_subi(M68kCpu* cpu, u16 opcode);
void m68k_exec_mul(M68kCpu* cpu, u16 opcode);
void m68k_exec_div(M68kCpu* cpu, u16 opcode);
void m68k_exec_cmp(M68kCpu* cpu, u16 opcode);
void m68k_exec_cmpi(M68kCpu* cpu, u16 opcode);
void m68k_exec_neg(M68kCpu* cpu, u16 opcode);
void m68k_exec_negx(M68kCpu* cpu, u16 opcode);
void m68k_exec_ext(M68kCpu* cpu, u16 opcode);
void m68k_exec_abcd(M68kCpu* cpu, u16 opcode);
void m68k_exec_sbcd(M68kCpu* cpu, u16 opcode);
void m68k_exec_nbcd(M68kCpu* cpu, u16 opcode);

void m68k_exec_move(M68kCpu* cpu, u16 opcode);
void m68k_finish_move_write(M68kCpu* cpu, u32 address, u16 value, M68kSize size, bool completed);
void m68k_finish_move_read(M68kCpu* cpu, u32 address, u16 input, bool completed);
void m68k_exec_moveq(M68kCpu* cpu, u16 opcode);
void m68k_exec_movem(M68kCpu* cpu, u16 opcode);
bool m68k_movem_valid(u16 opcode);
void m68k_transfer_movem(M68kCpu* cpu, u32 address, u16 word, bool resumed, bool completed);
void m68k_exec_movep(M68kCpu* cpu, u16 opcode);
void m68k_exec_lea(M68kCpu* cpu, u16 opcode);
void m68k_exec_pea(M68kCpu* cpu, u16 opcode);
void m68k_exec_exg(M68kCpu* cpu, u16 opcode);
void m68k_exec_swap(M68kCpu* cpu, u16 opcode);
void m68k_exec_link(M68kCpu* cpu, u16 opcode);
void m68k_exec_unlk(M68kCpu* cpu, u16 opcode);
void m68k_exec_move_sr(M68kCpu* cpu, u16 opcode);
void m68k_exec_move_usp(M68kCpu* cpu, u16 opcode);
void m68k_exec_move_ccr(M68kCpu* cpu, u16 opcode);
void m68k_exec_moves(M68kCpu* cpu, u16 opcode);

void m68k_exec_and(M68kCpu* cpu, u16 opcode);
void m68k_exec_or(M68kCpu* cpu, u16 opcode);
void m68k_exec_eor(M68kCpu* cpu, u16 opcode);
void m68k_exec_not(M68kCpu* cpu, u16 opcode);
void m68k_exec_clr(M68kCpu* cpu, u16 opcode);
void m68k_exec_tst(M68kCpu* cpu, u16 opcode);
void m68k_exec_shift(M68kCpu* cpu, u16 opcode);
void m68k_exec_andi(M68kCpu* cpu, u16 opcode);
void m68k_exec_ori(M68kCpu* cpu, u16 opcode);
void m68k_exec_eori(M68kCpu* cpu, u16 opcode);
void m68k_exec_tas(M68kCpu* cpu, u16 opcode);
void m68k_transfer_tas(M68kCpu* cpu, u32 address, bool completed);

void m68k_exec_btst(M68kCpu* cpu, u16 opcode);
void m68k_exec_bset(M68kCpu* cpu, u16 opcode);
void m68k_exec_bclr(M68kCpu* cpu, u16 opcode);
void m68k_exec_bchg(M68kCpu* cpu, u16 opcode);

void m68k_exec_bcc(M68kCpu* cpu, u16 opcode);
void m68k_exec_dbcc(M68kCpu* cpu, u16 opcode);
void m68k_exec_scc(M68kCpu* cpu, u16 opcode);
void m68k_exec_jmp(M68kCpu* cpu, u16 opcode);
void m68k_exec_rts(M68kCpu* cpu, u16 opcode);
void m68k_exec_trap(M68kCpu* cpu, u16 opcode);
void m68k_exec_rte(M68kCpu* cpu, u16 opcode);
void m68k_exec_chk(M68kCpu* cpu, u16 opcode);
void m68k_exec_trapv(M68kCpu* cpu, u16 opcode);
void m68k_exec_rtr(M68kCpu* cpu, u16 opcode);
void m68k_exec_stop(M68kCpu* cpu, u16 opcode);
void m68k_exec_reset(M68kCpu* cpu, u16 opcode);
void m68k_exec_movec(M68kCpu* cpu, u16 opcode);
void m68k_exec_rtd(M68kCpu* cpu, u16 opcode);
void m68k_exec_bkpt(M68kCpu* cpu, u16 opcode);
void m68k_replay_instruction(M68kCpu* cpu, u16 opcode);

#endif
