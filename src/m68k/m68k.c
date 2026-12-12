/**
 * @file m68k.c
 * @brief Core CPU state, memory access, execution, and exception handling.
 */
#include <stdio.h>
#include <string.h>

#include "m68k_internal.h"

enum { MEMORY_CALLBACK_IDLE, MEMORY_CALLBACK_ACTIVE, MEMORY_CALLBACK_FAILED };

void m68k_init(M68kCpu* cpu, u8* memory, u32 memory_size) {
    memset(cpu, 0, sizeof(M68kCpu));
    cpu->memory = memory;
    cpu->memory_size = memory_size;
    cpu->irq_level = 0;
    cpu->usp = 0;
    cpu->stopped = false;
    cpu->trace_pending = false;
    cpu->in_address_error = false;
    cpu->in_bus_error = false;
    cpu->fault_program_access = false;
    cpu->fault_valid = false;
    cpu->group0_fault = false;
    cpu->fault_trap_active = false;
    cpu->memory_callback_state = MEMORY_CALLBACK_IDLE;
}

void m68k_reset(M68kCpu* cpu) {
    for (int i = 0; i < 8; i++) {
        cpu->d_regs[i].l = 0;
        cpu->a_regs[i].l = 0;
    }
    cpu->sr = 0x2700;
    cpu->usp = 0;
    cpu->stopped = false;
    cpu->halted = false;
    cpu->fault_handler_pending = false;
    cpu->trace_pending = false;
    cpu->exception_thrown = 0;
    cpu->irq_level = 0;
    cpu->nmi_pending = false;
    cpu->in_address_error = false;
    cpu->in_bus_error = false;
    cpu->fault_program_access = false;
    cpu->fault_valid = false;
    cpu->group0_fault = false;
    cpu->fault_trap_active = false;
    cpu->exception_depth = 0;
    cpu->memory_callback_state = MEMORY_CALLBACK_IDLE;
    cpu->ppc = 0;
    cpu->ir = 0;
    cpu->loop_active = false;
    cpu->loop_prefetched = false;
    cpu->moves_access = false;
    cpu->fault_restart = 0;
    cpu->vbr = 0; /* Reset clears the vector base on 68010-class parts. */

    /* A reset vector fault halts the 68010 without building a frame. */
    cpu->in_bus_error = cpu->model == M68K_MODEL_68010;
    u32 sp = m68k_read_32(cpu, 0);
    if (!cpu->halted) {
        cpu->a_regs[7].l = sp;
        u32 pc = m68k_read_32(cpu, 4);
        if (!cpu->halted) cpu->pc = pc;
    }
    cpu->in_bus_error = false;
}

void m68k_set_pc(M68kCpu* cpu, u32 pc) {
    cpu->loop_active = false;
    cpu->loop_prefetched = false;
    cpu->pc = pc;
    if (cpu->pc_changed_cb) cpu->pc_changed_cb(cpu, pc);
}

u32 m68k_get_pc(M68kCpu* cpu) { return cpu->pc; }

void m68k_set_model(M68kCpu* cpu, M68kModel model) {
    if (cpu->model != model) {
        cpu->loop_active = false;
        cpu->loop_prefetched = false;
        cpu->model = model;
    }
}

M68kModel m68k_get_model(M68kCpu* cpu) { return cpu->model; }

void m68k_set_dr(M68kCpu* cpu, int reg, u32 value) {
    if (reg >= 0 && reg < 8) {
        cpu->d_regs[reg].l = value;
    }
}

u32 m68k_get_dr(M68kCpu* cpu, int reg) {
    if (reg >= 0 && reg < 8) {
        return cpu->d_regs[reg].l;
    }
    return 0;
}

void m68k_set_ar(M68kCpu* cpu, int reg, u32 value) {
    if (reg >= 0 && reg < 8) {
        cpu->a_regs[reg].l = value;
    }
}

u32 m68k_get_ar(M68kCpu* cpu, int reg) {
    if (reg >= 0 && reg < 8) {
        return cpu->a_regs[reg].l;
    }
    return 0;
}

static inline u32 mask_address_24(u32 address) { return address & 0x00FFFFFFu; }

static bool is_valid_address(M68kCpu* cpu, u32 address) { return address < cpu->memory_size; }

void m68k_set_wait_bus_callback(M68kCpu* cpu, M68kWaitBusCallback callback) {
    cpu->wait_bus = callback;
}

void m68k_set_int_ack_callback(M68kCpu* cpu, M68kIntAckCallback callback) {
    cpu->int_ack = callback;
}

void m68k_set_fc_callback(M68kCpu* cpu, M68kFcCallback callback) { cpu->fc_cb = callback; }

void m68k_set_instr_hook_callback(M68kCpu* cpu, M68kInstrHookCallback callback) {
    cpu->instr_hook_cb = callback;
}

void m68k_set_pc_changed_callback(M68kCpu* cpu, M68kPcChangedCallback callback) {
    cpu->pc_changed_cb = callback;
}

void m68k_set_reset_callback(M68kCpu* cpu, M68kResetCallback callback) { cpu->reset_cb = callback; }

void m68k_set_tas_callback(M68kCpu* cpu, M68kTasCallback callback) { cpu->tas_cb = callback; }

void m68k_set_illg_callback(M68kCpu* cpu, M68kIllgCallback callback) { cpu->illg_cb = callback; }
void m68k_set_read8_callback(M68kCpu* cpu, M68kRead8Callback callback) { cpu->read8_cb = callback; }
void m68k_set_read16_callback(M68kCpu* cpu, M68kRead16Callback callback) {
    cpu->read16_cb = callback;
}
void m68k_set_read32_callback(M68kCpu* cpu, M68kRead32Callback callback) {
    cpu->read32_cb = callback;
}
void m68k_set_write8_callback(M68kCpu* cpu, M68kWrite8Callback callback) {
    cpu->write8_cb = callback;
}
void m68k_set_write16_callback(M68kCpu* cpu, M68kWrite16Callback callback) {
    cpu->write16_cb = callback;
}
void m68k_set_write32_callback(M68kCpu* cpu, M68kWrite32Callback callback) {
    cpu->write32_cb = callback;
}

static inline unsigned int current_fc(const M68kCpu* cpu, bool is_program, bool is_write) {
    if (!is_program && cpu->moves_access) return (is_write ? cpu->dfc : cpu->sfc) & 7;
    bool is_supervisor = (cpu->sr & M68K_SR_S) != 0;
    /* PC-relative operand reads assert program space on real hardware. */
    is_program = is_program || cpu->operand_program_space;
    if (is_supervisor) {
        return is_program ? M68K_FC_SUPV_PROG : M68K_FC_SUPV_DATA;
    }
    return is_program ? M68K_FC_USER_PROG : M68K_FC_USER_DATA;
}

static inline void set_fc(M68kCpu* cpu, bool is_program, bool is_write) {
    if (cpu->fc_cb) cpu->fc_cb(cpu, current_fc(cpu, is_program, is_write));
}

#define AERR_INSTRUCTION_NO 0x08u
#define AERR_MODE_READ 0x10u

static inline void capture_access_fault(M68kCpu* cpu, u32 address, bool is_write, bool is_program,
                                        M68kSize size, u32 value) {
    u16 fc = (u16)(current_fc(cpu, is_program, is_write) & 0x7u);
    u16 rw = (u16)(is_write ? 0u : AERR_MODE_READ);

    cpu->fault_address = address;
    /* The frame IR and the undefined SSW bits reflect the CPU's internal
     * bus at fault time. That is usually the opcode, but instructions can
     * latch a different word (for example a prefetch overlapping a
     * predecrement write) through fault_bus_word. */
    cpu->fault_ir = cpu->fault_bus_word_valid ? cpu->fault_bus_word : cpu->ir;
    cpu->fault_ssw = (u16)((cpu->fault_ir & 0xFFE0u) | rw | fc);
    if (cpu->model == M68K_MODEL_68010) {
        cpu->fault_ssw = fc;
        if (!is_write) cpu->fault_ssw |= is_program ? 0x2080u : 0x1080u;
        if (size == SIZE_BYTE) cpu->fault_ssw |= M68K_FORMAT8_SSW_BYTE;
        if (m68k_tas_restart(cpu->fault_restart)) cpu->fault_ssw |= M68K_FORMAT8_SSW_RMW;
        cpu->fault_output = (u16)(size == SIZE_LONG ? value >> 16 : value);
    }
    cpu->fault_program_access = is_program;
    cpu->fault_valid = true;
    cpu->group0_fault = true;
}

void m68k_raise_illegal_ea(M68kCpu* cpu) {
    m68k_exception(cpu, 4);
    if (cpu->fault_trap_active && cpu->exception_depth == 0) {
        longjmp(cpu->fault_trap, 1);
    }
}

void m68k_raise_odd_target_fault(M68kCpu* cpu, u32 target, u32 fault_pc) {
    /* The fault address is the raw target, the access is a program-space
     * read, and the frame IR holds the opcode. Exception processing
     * costs 50 cycles on top of the instruction's own timing. */
    cpu->bus_trace_mode = M68K_BUS_TRACE_OFF;
    cpu->cycles_remaining -= cpu->model == M68K_MODEL_68010 ? 126 : 50;
    capture_access_fault(cpu, target, false, true, SIZE_WORD, 0);
    cpu->fault_pc = fault_pc;
    cpu->fault_pc_valid = true;
    cpu->in_address_error = true;
    m68k_exception(cpu, 3);
    cpu->in_address_error = false;
}

bool m68k_is_unmapped_target(M68kCpu* cpu, u32 target) {
    if (cpu->read16_cb != NULL) return false;
    u32 fetch_addr = mask_address_24(target);
    return !is_valid_address(cpu, fetch_addr) || !is_valid_address(cpu, fetch_addr + 1);
}

void m68k_raise_bus_target_fault(M68kCpu* cpu, u32 target, u32 fault_pc) {
    cpu->bus_trace_mode = M68K_BUS_TRACE_OFF;
    cpu->cycles_remaining -= cpu->model == M68K_MODEL_68010 ? 126 : 50;
    capture_access_fault(cpu, target, false, true, SIZE_WORD, 0);
    cpu->fault_pc = fault_pc;
    cpu->fault_pc_valid = true;
    cpu->in_bus_error = true;
    m68k_exception(cpu, 2);
    cpu->in_bus_error = false;
}

static inline void abort_faulted_instruction(M68kCpu* cpu) {
    /* The 68010 ends exception processing before unwinding on a double fault.
     * The 68000 keeps the outer exception active through its remaining accesses. */
    if (cpu->fault_trap_active && cpu->group0_fault && cpu->exception_depth == 0) {
        longjmp(cpu->fault_trap, 1);
    }
}

static void raise_access_fault(M68kCpu* cpu, int vector, u32 address, bool is_write,
                               bool is_program, M68kSize size, u32 value) {
    if (cpu->halted) return;
    if (cpu->model == M68K_MODEL_68010 && (cpu->in_bus_error || cpu->in_address_error ||
                                           (is_program && cpu->fault_handler_pending))) {
        cpu->halted = true;
        cpu->fault_handler_pending = false;
        cpu->exception_depth = 0;
        cpu->in_address_error = false;
        cpu->in_bus_error = false;
        cpu->group0_fault = true;
        abort_faulted_instruction(cpu);
        return;
    }
    bool* active = vector == 2 ? &cpu->in_bus_error : &cpu->in_address_error;
    if (*active) return;
    const bool replaces_exception = cpu->model == M68K_MODEL_68010 && cpu->exception_depth != 0;
    if (replaces_exception) cpu->exception_thrown = 0;
    capture_access_fault(cpu, address, is_write, is_program, size, value);
    *active = true;
    m68k_exception(cpu, vector);
    *active = false;
    if (replaces_exception) cpu->exception_depth = 0;
    abort_faulted_instruction(cpu);
}

void m68k_raise_bus_error(M68kCpu* cpu) {
    if (cpu->memory_callback_state == MEMORY_CALLBACK_ACTIVE) {
        cpu->memory_callback_state = MEMORY_CALLBACK_FAILED;
    }
}

static inline bool finish_memory_callback(M68kCpu* cpu, u32 address, bool is_write, bool is_program,
                                          M68kSize size, u32 value) {
    bool failed = cpu->memory_callback_state == MEMORY_CALLBACK_FAILED;
    cpu->memory_callback_state = MEMORY_CALLBACK_IDLE;
    if (failed) raise_access_fault(cpu, 2, address, is_write, is_program, size, value);
    return failed;
}

static inline void apply_wait_bus(M68kCpu* cpu, u32 address, M68kSize size, bool is_write) {
    if (cpu->wait_bus) {
        int wait = cpu->wait_bus(cpu, address, size, is_write);
        if (wait > 0) cpu->cycles_remaining -= wait;
    }
}

static inline void record_read_word(M68kCpu* cpu, u16 word) {
    if (cpu->replay_cache_count < 6) {
        cpu->replay_cache[cpu->replay_cache_count++] = word;
    } else {
        cpu->replay_cache_count = 7;
    }
    cpu->replay_cycle++;
}

static inline void record_read_long(M68kCpu* cpu, u32 val) {
    if (cpu->replay_cache_count <= 4) {
        cpu->replay_cache[cpu->replay_cache_count++] = (u16)(val >> 16);
        cpu->replay_cache[cpu->replay_cache_count++] = (u16)val;
    } else {
        cpu->replay_cache_count = 7;
    }
    cpu->replay_cycle++;
}

u8 m68k_read_8(M68kCpu* cpu, u32 address) {
    u32 raw_address = address;
    if (cpu->bus_trace_mode == M68K_BUS_TRACE_REPLAY) {
        if (cpu->replay_cycle < cpu->replay_target_cycle) {
            cpu->replay_cycle++;
            return cpu->replay_cache_idx < cpu->replay_cache_count
                       ? (u8)cpu->replay_cache[cpu->replay_cache_idx++]
                       : 0;
        }
        cpu->bus_trace_mode = M68K_BUS_TRACE_RECORD;
        cpu->replay_cache_count = cpu->replay_cache_idx;
        if (cpu->replay_completed) {
            u16 w = cpu->replay_supplied;
            record_read_word(cpu, w);
            return (u8)w;
        }
        raw_address = cpu->replay_fault_address;
    }
    address = mask_address_24(raw_address);
    apply_wait_bus(cpu, address, SIZE_BYTE, false);
    set_fc(cpu, false, false);
    if (cpu->read8_cb) {
        cpu->memory_callback_state = MEMORY_CALLBACK_ACTIVE;
        u8 value = cpu->read8_cb(cpu, address);
        if (finish_memory_callback(cpu, raw_address, false, false, SIZE_BYTE, 0)) return 0;
        if (cpu->bus_trace_mode) record_read_word(cpu, value);
        return value;
    }
    if (is_valid_address(cpu, address)) {
        u8 value = cpu->memory[address];
        if (cpu->bus_trace_mode) record_read_word(cpu, value);
        return value;
    }
    raise_access_fault(cpu, 2, raw_address, false, false, SIZE_BYTE, 0);
    return 0;
}

u16 m68k_read_16(M68kCpu* cpu, u32 address) {
    u32 raw_address = address;
    if (cpu->bus_trace_mode == M68K_BUS_TRACE_REPLAY) {
        if (cpu->replay_cycle < cpu->replay_target_cycle) {
            cpu->replay_cycle++;
            return cpu->replay_cache_idx < cpu->replay_cache_count
                       ? cpu->replay_cache[cpu->replay_cache_idx++]
                       : 0;
        }
        cpu->bus_trace_mode = M68K_BUS_TRACE_RECORD;
        cpu->replay_cache_count = cpu->replay_cache_idx;
        if (cpu->replay_completed) {
            u16 w = cpu->replay_supplied;
            record_read_word(cpu, w);
            return w;
        }
        raw_address = cpu->replay_fault_address;
    }
    address = mask_address_24(raw_address);
    apply_wait_bus(cpu, address, SIZE_WORD, false);
    set_fc(cpu, false, false);
    if ((address & 1) && (!cpu->in_address_error || cpu->model == M68K_MODEL_68010)) {
        raise_access_fault(cpu, 3, raw_address, false, false, SIZE_WORD, 0);
        return 0;
    }
    if (cpu->read16_cb) {
        cpu->memory_callback_state = MEMORY_CALLBACK_ACTIVE;
        u16 value = cpu->read16_cb(cpu, address);
        if (finish_memory_callback(cpu, raw_address, false, false, SIZE_WORD, 0)) return 0;
        if (cpu->bus_trace_mode) record_read_word(cpu, value);
        return value;
    }
    if (is_valid_address(cpu, address) && is_valid_address(cpu, address + 1)) {
        u16 value = (u16)((cpu->memory[address] << 8) | cpu->memory[address + 1]);
        if (cpu->bus_trace_mode) record_read_word(cpu, value);
        return value;
    }
    raise_access_fault(cpu, 2, raw_address, false, false, SIZE_WORD, 0);
    return 0;
}

u32 m68k_read_32(M68kCpu* cpu, u32 address) {
    u32 raw_address = address;
    if (cpu->bus_trace_mode) {
        if (!cpu->read32_cb) {
            u32 high = m68k_read_16(cpu, raw_address);
            return (high << 16) | m68k_read_16(cpu, raw_address + 2);
        }
        if (cpu->bus_trace_mode == M68K_BUS_TRACE_REPLAY) {
            if (cpu->replay_cycle < cpu->replay_target_cycle) {
                u32 high = cpu->replay_cache_idx < cpu->replay_cache_count
                               ? cpu->replay_cache[cpu->replay_cache_idx++]
                               : 0;
                u32 low = cpu->replay_cache_idx < cpu->replay_cache_count
                              ? cpu->replay_cache[cpu->replay_cache_idx++]
                              : 0;
                cpu->replay_cycle++;
                return (high << 16) | low;
            }
            cpu->bus_trace_mode = M68K_BUS_TRACE_RECORD;
            cpu->replay_cache_count = cpu->replay_cache_idx;
            raw_address = cpu->replay_fault_address;
        }
    }
    address = mask_address_24(raw_address);
    apply_wait_bus(cpu, address, SIZE_LONG, false);
    set_fc(cpu, false, false);
    if ((address & 1) && (!cpu->in_address_error || cpu->model == M68K_MODEL_68010)) {
        raise_access_fault(cpu, 3, raw_address, false, false, SIZE_LONG, 0);
        return 0;
    }
    if (cpu->read32_cb) {
        bool trace = cpu->bus_trace_mode != M68K_BUS_TRACE_OFF;
        if (trace) cpu->replay_aggregate = true;
        cpu->memory_callback_state = MEMORY_CALLBACK_ACTIVE;
        u32 value = cpu->read32_cb(cpu, address);
        bool failed = finish_memory_callback(cpu, raw_address, false, false, SIZE_LONG, 0);
        if (trace) {
            cpu->replay_aggregate = false;
            if (!failed) record_read_long(cpu, value);
        }
        return failed ? 0 : value;
    }
    if (is_valid_address(cpu, address) && is_valid_address(cpu, address + 3)) {
        return ((u32)cpu->memory[address] << 24) | ((u32)cpu->memory[address + 1] << 16) |
               ((u32)cpu->memory[address + 2] << 8) | (u32)cpu->memory[address + 3];
    }
    raise_access_fault(cpu, 2, raw_address, false, false, SIZE_LONG, 0);
    return 0;
}

void m68k_write_8(M68kCpu* cpu, u32 address, u8 value) {
    u32 raw_address = address;
    if (cpu->bus_trace_mode == M68K_BUS_TRACE_REPLAY) {
        if (cpu->replay_cycle < cpu->replay_target_cycle) {
            cpu->replay_cycle++;
            return;
        }
        cpu->bus_trace_mode = M68K_BUS_TRACE_RECORD;
        cpu->replay_cache_count = cpu->replay_cache_idx;
        if (cpu->replay_completed) {
            cpu->replay_cycle++;
            return;
        }
        raw_address = cpu->replay_fault_address;
    }
    address = mask_address_24(raw_address);
    apply_wait_bus(cpu, address, SIZE_BYTE, true);
    set_fc(cpu, false, true);
    if (cpu->write8_cb) {
        cpu->memory_callback_state = MEMORY_CALLBACK_ACTIVE;
        cpu->write8_cb(cpu, address, value);
        if (!finish_memory_callback(cpu, raw_address, true, false, SIZE_BYTE, value) &&
            cpu->bus_trace_mode) {
            cpu->replay_cycle++;
        }
        return;
    }
    if (address < cpu->memory_size) {
        cpu->memory[address] = value;
        if (cpu->bus_trace_mode) cpu->replay_cycle++;
    } else {
        raise_access_fault(cpu, 2, raw_address, true, false, SIZE_BYTE, value);
    }
}

void m68k_write_16(M68kCpu* cpu, u32 address, u16 value) {
    u32 raw_address = address;
    if (cpu->bus_trace_mode == M68K_BUS_TRACE_REPLAY) {
        if (cpu->replay_cycle < cpu->replay_target_cycle) {
            cpu->replay_cycle++;
            return;
        }
        cpu->bus_trace_mode = M68K_BUS_TRACE_RECORD;
        cpu->replay_cache_count = cpu->replay_cache_idx;
        if (cpu->replay_completed) {
            cpu->replay_cycle++;
            return;
        }
        raw_address = cpu->replay_fault_address;
    }
    address = mask_address_24(raw_address);
    apply_wait_bus(cpu, address, SIZE_WORD, true);
    set_fc(cpu, false, true);
    if ((address & 1) && (!cpu->in_address_error || cpu->model == M68K_MODEL_68010)) {
        raise_access_fault(cpu, 3, raw_address, true, false, SIZE_WORD, value);
        return;
    }
    if (cpu->write16_cb) {
        cpu->memory_callback_state = MEMORY_CALLBACK_ACTIVE;
        cpu->write16_cb(cpu, address, value);
        if (!finish_memory_callback(cpu, raw_address, true, false, SIZE_WORD, value) &&
            cpu->bus_trace_mode) {
            cpu->replay_cycle++;
        }
        return;
    }
    if (is_valid_address(cpu, address) && is_valid_address(cpu, address + 1)) {
        cpu->memory[address] = (value >> 8) & 0xFF;
        cpu->memory[address + 1] = value & 0xFF;
        if (cpu->bus_trace_mode) cpu->replay_cycle++;
    } else {
        raise_access_fault(cpu, 2, raw_address, true, false, SIZE_WORD, value);
    }
}

void m68k_write_32(M68kCpu* cpu, u32 address, u32 value) {
    u32 raw_address = address;
    if (cpu->bus_trace_mode) {
        if (!cpu->write32_cb) {
            m68k_write_16(cpu, raw_address, (u16)(value >> 16));
            m68k_write_16(cpu, raw_address + 2, (u16)value);
            return;
        }
        if (cpu->bus_trace_mode == M68K_BUS_TRACE_REPLAY) {
            if (cpu->replay_cycle < cpu->replay_target_cycle) {
                cpu->replay_cycle++;
                return;
            }
            cpu->bus_trace_mode = M68K_BUS_TRACE_RECORD;
            cpu->replay_cache_count = cpu->replay_cache_idx;
            raw_address = cpu->replay_fault_address;
        }
    }
    address = mask_address_24(raw_address);
    apply_wait_bus(cpu, address, SIZE_LONG, true);
    set_fc(cpu, false, true);
    if ((address & 1) && (!cpu->in_address_error || cpu->model == M68K_MODEL_68010)) {
        raise_access_fault(cpu, 3, raw_address, true, false, SIZE_LONG, value);
        return;
    }
    if (cpu->write32_cb) {
        bool trace = cpu->bus_trace_mode != M68K_BUS_TRACE_OFF;
        if (trace) cpu->replay_aggregate = true;
        cpu->memory_callback_state = MEMORY_CALLBACK_ACTIVE;
        cpu->write32_cb(cpu, address, value);
        bool failed = finish_memory_callback(cpu, raw_address, true, false, SIZE_LONG, value);
        if (trace) {
            cpu->replay_aggregate = false;
            if (!failed) cpu->replay_cycle++;
        }
        return;
    }
    if (is_valid_address(cpu, address) && is_valid_address(cpu, address + 3)) {
        cpu->memory[address] = (value >> 24) & 0xFF;
        cpu->memory[address + 1] = (value >> 16) & 0xFF;
        cpu->memory[address + 2] = (value >> 8) & 0xFF;
        cpu->memory[address + 3] = value & 0xFF;
    } else {
        raise_access_fault(cpu, 2, raw_address, true, false, SIZE_LONG, value);
    }
}

u16 m68k_fetch(M68kCpu* cpu) {
    u32 raw_fetch_addr = cpu->pc;
    if (cpu->bus_trace_mode == M68K_BUS_TRACE_REPLAY) {
        if (cpu->replay_cycle < cpu->replay_target_cycle) {
            cpu->replay_cycle++;
            cpu->pc += 2;
            return cpu->replay_cache_idx < cpu->replay_cache_count
                       ? cpu->replay_cache[cpu->replay_cache_idx++]
                       : 0;
        }
        cpu->bus_trace_mode = M68K_BUS_TRACE_RECORD;
        cpu->replay_cache_count = cpu->replay_cache_idx;
        if (cpu->replay_completed) {
            u16 w = cpu->replay_supplied;
            record_read_word(cpu, w);
            cpu->pc += 2;
            return w;
        }
        raw_fetch_addr = cpu->replay_fault_address;
    }
    set_fc(cpu, true, false);
    u32 fetch_addr = mask_address_24(raw_fetch_addr);
    apply_wait_bus(cpu, fetch_addr, SIZE_WORD, false);
    u16 opcode = 0;

    if ((fetch_addr & 1) && (!cpu->in_address_error || cpu->model == M68K_MODEL_68010)) {
        raise_access_fault(cpu, 3, raw_fetch_addr, false, true, SIZE_WORD, 0);
        return 0;
    }
    if (cpu->read16_cb) {
        cpu->memory_callback_state = MEMORY_CALLBACK_ACTIVE;
        opcode = cpu->read16_cb(cpu, fetch_addr);
        if (finish_memory_callback(cpu, raw_fetch_addr, false, true, SIZE_WORD, 0)) return 0;
    } else {
        if (is_valid_address(cpu, fetch_addr) && is_valid_address(cpu, fetch_addr + 1)) {
            opcode = (u16)((cpu->memory[fetch_addr] << 8) | cpu->memory[fetch_addr + 1]);
        } else if (!cpu->in_bus_error || cpu->model == M68K_MODEL_68010) {
            raise_access_fault(cpu, 2, raw_fetch_addr, false, true, SIZE_WORD, 0);
            return 0;
        }
    }

    if (cpu->bus_trace_mode) record_read_word(cpu, opcode);
    cpu->pc += 2;
    return opcode;
}

u32 fetch_extension(M68kCpu* cpu) { return m68k_fetch(cpu); }

u32 m68k_read_size(M68kCpu* cpu, u32 address, M68kSize size) {
    if (size == SIZE_BYTE) return m68k_read_8(cpu, address);
    if (size == SIZE_WORD) return m68k_read_16(cpu, address);
    if (size == SIZE_LONG) return m68k_read_32(cpu, address);
    return 0;
}

void m68k_write_size(M68kCpu* cpu, u32 address, u32 value, M68kSize size) {
    if (size == SIZE_BYTE)
        m68k_write_8(cpu, address, (u8)value);
    else if (size == SIZE_WORD)
        m68k_write_16(cpu, address, (u16)value);
    else if (size == SIZE_LONG)
        m68k_write_32(cpu, address, value);
}

/* PC value pushed in a group-0 frame when the operand access faults,
 * measured per addressing mode against the SingleStepTests corpus. The
 * offsets are relative to the prefetch position when EA resolution
 * starts, so second operands (for example after immediate words) shift
 * accordingly. */
static void set_fault_pc(M68kCpu* cpu, int mode, int reg, M68kSize size) {
    u32 offset;
    switch (mode) {
        case 2:
        case 3:
        case 5:
        case 6:
            offset = 0;
            break;
        case 4:
            /* Word accesses take an extra prefetch advance before the
             * operand read; long accesses fault on the first word. */
            offset = (size == SIZE_LONG) ? 0 : 2;
            break;
        case 7:
            if (reg == 1) {
                offset = 4;
            } else if (reg == 0) {
                offset = 2;
            } else if (reg == 2 || reg == 3) {
                offset = 0;
            } else {
                return;
            }
            break;
        default:
            return;
    }
    cpu->fault_pc = cpu->pc + offset;
    cpu->fault_pc_valid = true;
}

static M68kEA m68k_calc_ea_ex(M68kCpu* cpu, int mode, int reg, M68kSize size, bool fetch_value) {
    M68kEA ea = {0};

    set_fault_pc(cpu, mode, reg, size);

    switch (mode) {
        case 0:
            ea.is_reg = true;
            ea.reg_num = reg;
            ea.is_addr = false;
            ea.value = cpu->d_regs[reg].l;
            break;
        case 1:
            ea.is_reg = true;
            ea.reg_num = reg;
            ea.is_addr = true;
            ea.value = cpu->a_regs[reg].l;
            break;
        case 2:
            ea.address = cpu->a_regs[reg].l;
            if (fetch_value) ea.value = m68k_read_size(cpu, ea.address, size);
            break;
        case 3:
            ea.address = cpu->a_regs[reg].l;
            /* Byte and word increments commit before the operand bus
             * cycle and survive an address error; long increments do
             * not, matching hardware measured through the corpus. A
             * faulted read longjmps out, so ordering encodes the rule. */
            if (fetch_value && size == SIZE_LONG) {
                ea.value = m68k_read_size(cpu, ea.address, size);
                cpu->a_regs[reg].l += size;
            } else {
                cpu->a_regs[reg].l += (size == SIZE_BYTE && reg == 7) ? 2 : size;
                if (fetch_value) ea.value = m68k_read_size(cpu, ea.address, size);
            }
            break;
        case 4:

            cpu->a_regs[reg].l -= (size == SIZE_BYTE && reg == 7) ? 2 : size;
            ea.address = cpu->a_regs[reg].l;
            if (fetch_value) ea.value = m68k_read_size(cpu, ea.address, size);
            break;
        case 5: {
            s16 disp = (s16)fetch_extension(cpu);
            ea.address = cpu->a_regs[reg].l + disp;
            if (fetch_value) ea.value = m68k_read_size(cpu, ea.address, size);
        } break;
        case 7:
            switch (reg) {
                case 0:
                    ea.address = (s32)(s16)fetch_extension(cpu);
                    if (fetch_value) ea.value = m68k_read_size(cpu, ea.address, size);
                    break;
                case 1: {
                    u32 high = fetch_extension(cpu);
                    u32 low = fetch_extension(cpu);
                    ea.address = (high << 16) | low;
                    if (fetch_value) ea.value = m68k_read_size(cpu, ea.address, size);
                } break;
                case 4:
                    if (size == SIZE_LONG) {
                        u32 high = fetch_extension(cpu);
                        u32 low = fetch_extension(cpu);
                        ea.value = (high << 16) | low;
                    } else {
                        ea.value = fetch_extension(cpu);
                        if (size == SIZE_BYTE) ea.value &= 0xFF;
                    }
                    ea.is_reg = true;
                    break;
                case 2: {
                    s16 disp = (s16)fetch_extension(cpu);
                    ea.address = (cpu->pc - 2) + disp;
                    if (fetch_value) {
                        cpu->operand_program_space = true;
                        ea.value = m68k_read_size(cpu, ea.address, size);
                        cpu->operand_program_space = false;
                    }
                } break;
                case 3: {
                    u16 ext = fetch_extension(cpu);
                    u32 pc_base = (cpu->pc - 2);
                    s8 disp8 = (s8)(ext & 0xFF);
                    int xn_reg_num = (ext >> 12) & 0x7;
                    int xn_is_addr = (ext >> 15) & 0x1;
                    int xn_is_long = (ext >> 11) & 0x1;

                    u32 xn_val = xn_is_addr ? cpu->a_regs[xn_reg_num].l : cpu->d_regs[xn_reg_num].l;
                    if (!xn_is_long) {
                        xn_val = (s32)(s16)(xn_val & 0xFFFF);
                    }

                    ea.address = pc_base + xn_val + disp8;
                    if (fetch_value) {
                        cpu->operand_program_space = true;
                        ea.value = m68k_read_size(cpu, ea.address, size);
                        cpu->operand_program_space = false;
                    }
                } break;
                default:
                    /* Mode 7 with register 5-7 is never a valid
                     * encoding; real hardware takes the illegal
                     * instruction exception. */
                    m68k_raise_illegal_ea(cpu);
                    break;
            }
            break;
        case 6: {
            u16 ext = fetch_extension(cpu);
            s8 disp8 = (s8)(ext & 0xFF);
            int xn_reg_num = (ext >> 12) & 0x7;
            int xn_is_addr = (ext >> 15) & 0x1;
            int xn_is_long = (ext >> 11) & 0x1;

            u32 xn_val = xn_is_addr ? cpu->a_regs[xn_reg_num].l : cpu->d_regs[xn_reg_num].l;
            if (!xn_is_long) {
                xn_val = (s32)(s16)(xn_val & 0xFFFF);
            }

            ea.address = cpu->a_regs[reg].l + xn_val + disp8;
            if (fetch_value) ea.value = m68k_read_size(cpu, ea.address, size);
        } break;
    }
    return ea;
}

M68kEA m68k_calc_ea(M68kCpu* cpu, int mode, int reg, M68kSize size) {
    /* A long operand faults on its first word, so only the word share
     * of the EA cost is spent before the read; the remainder is charged
     * after the read succeeds. */
    int full = m68k_ea_cycles(mode, reg, size);
    int pre = (size == SIZE_LONG) ? m68k_ea_cycles(mode, reg, SIZE_WORD) : full;
    cpu->cycles_remaining -= pre;
    M68kEA ea = m68k_calc_ea_ex(cpu, mode, reg, size, true);
    cpu->cycles_remaining -= full - pre;
    return ea;
}

M68kEA m68k_calc_ea_addr(M68kCpu* cpu, int mode, int reg, M68kSize size) {
    cpu->cycles_remaining -= m68k_ea_cycles(mode, reg, size);
    return m68k_calc_ea_ex(cpu, mode, reg, size, false);
}

/* EA calculation times for control-flow instructions.  LEA and PEA share one
 * profile, JMP and JSR another; PEA and JSR add their push cost separately.
 * Index: (An), d16(An), d8(An,Xn), abs.W, abs.L, d16(PC), d8(PC,Xn). */
static const int lea_ea_cycles[7] = {4, 8, 12, 8, 12, 8, 12};
static const int jmp_ea_cycles[7] = {8, 10, 14, 10, 12, 10, 14};

int m68k_control_ea_cycles(int mode, int reg, bool is_jmp) {
    int idx;
    switch (mode) {
        case 2:
            idx = 0;
            break;
        case 5:
            idx = 1;
            break;
        case 6:
            idx = 2;
            break;
        case 7:
            switch (reg) {
                case 0:
                    idx = 3;
                    break;
                case 1:
                    idx = 4;
                    break;
                case 2:
                    idx = 5;
                    break;
                case 3:
                    idx = 6;
                    break;
                default:
                    return 0;
            }
            break;
        default:
            return 0;
    }
    return is_jmp ? jmp_ea_cycles[idx] : lea_ea_cycles[idx];
}

M68kEA m68k_calc_ea_ctl(M68kCpu* cpu, int mode, int reg, bool is_jmp) {
    /* Control addressing modes are (An), d16(An), d8(An,Xn), (xxx).W,
     * (xxx).L, d16(PC), and d8(PC,Xn). Any other mode traps as an
     * illegal instruction. */
    if (mode < 2 || mode == 3 || mode == 4 || (mode == 7 && reg > 3)) {
        m68k_raise_illegal_ea(cpu);
        return (M68kEA){0};
    }
    cpu->cycles_remaining -= m68k_control_ea_cycles(mode, reg, is_jmp);
    return m68k_calc_ea_ex(cpu, mode, reg, SIZE_LONG, false);
}

M68kEA m68k_calc_ea_addr_nocost(M68kCpu* cpu, int mode, int reg, M68kSize size) {
    return m68k_calc_ea_ex(cpu, mode, reg, size, false);
}

/* MOVEM lead-in times before the 4 (word) or 8 (long) cycles per register. */
int m68k_movem_ea_cycles(int mode, int reg, bool mem_to_reg) {
    switch (mode) {
        case 2:
            return mem_to_reg ? 12 : 8;
        case 3:
            return 12; /* (An)+ is memory-to-register only */
        case 4:
            return 8; /* -(An) is register-to-memory only */
        case 5:
            return mem_to_reg ? 16 : 12;
        case 6:
            return mem_to_reg ? 18 : 14;
        case 7:
            switch (reg) {
                case 0:
                    return mem_to_reg ? 16 : 12;
                case 1:
                    return mem_to_reg ? 20 : 16;
                case 2:
                    return 16; /* d16(PC), memory-to-register only */
                case 3:
                    return 18; /* d8(PC,Xn), memory-to-register only */
                default:
                    return 0;
            }
        default:
            return 0;
    }
}

void update_flags_add(M68kCpu* cpu, u32 src, u32 dest, u32 result, M68kSize size) {
    cpu->sr &= ~(M68K_SR_N | M68K_SR_Z | M68K_SR_V | M68K_SR_C | M68K_SR_X);

    u32 msb_mask = (size == SIZE_BYTE) ? 0x80 : (size == SIZE_WORD) ? 0x8000 : 0x80000000;

    if (result & msb_mask) cpu->sr |= M68K_SR_N;

    u32 value_mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;
    if ((result & value_mask) == 0) cpu->sr |= M68K_SR_Z;

    bool sm = (src & msb_mask) != 0;
    bool dm = (dest & msb_mask) != 0;
    bool rm = (result & msb_mask) != 0;

    if ((sm && dm && !rm) || (!sm && !dm && rm)) cpu->sr |= M68K_SR_V;

    if ((sm && dm) || (!rm && dm) || (sm && !rm)) {
        cpu->sr |= M68K_SR_C;
        cpu->sr |= M68K_SR_X;
    }
}

void update_flags_sub(M68kCpu* cpu, u32 src, u32 dest, u32 result, M68kSize size) {
    cpu->sr &= ~(M68K_SR_N | M68K_SR_Z | M68K_SR_V | M68K_SR_C | M68K_SR_X);

    u32 msb_mask = (size == SIZE_BYTE) ? 0x80 : (size == SIZE_WORD) ? 0x8000 : 0x80000000;
    u32 value_mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;

    if (result & msb_mask) cpu->sr |= M68K_SR_N;

    if ((result & value_mask) == 0) cpu->sr |= M68K_SR_Z;

    bool sm = (src & msb_mask) != 0;
    bool dm = (dest & msb_mask) != 0;
    bool rm = (result & msb_mask) != 0;

    if ((!sm && dm && !rm) || (sm && !dm && rm)) cpu->sr |= M68K_SR_V;

    if ((sm && !dm) || (rm && !dm) || (sm && rm)) {
        cpu->sr |= M68K_SR_C;
        cpu->sr |= M68K_SR_X;
    }
}

void update_flags_cmp(M68kCpu* cpu, u32 src, u32 dest, u32 result, M68kSize size) {
    cpu->sr &= ~(M68K_SR_N | M68K_SR_Z | M68K_SR_V | M68K_SR_C);

    u32 msb_mask = (size == SIZE_BYTE) ? 0x80 : (size == SIZE_WORD) ? 0x8000 : 0x80000000;
    u32 value_mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;

    if (result & msb_mask) cpu->sr |= M68K_SR_N;

    if ((result & value_mask) == 0) cpu->sr |= M68K_SR_Z;

    bool sm = (src & msb_mask) != 0;
    bool dm = (dest & msb_mask) != 0;
    bool rm = (result & msb_mask) != 0;

    if ((!sm && dm && !rm) || (sm && !dm && rm)) cpu->sr |= M68K_SR_V;

    if ((sm && !dm) || (rm && !dm) || (sm && rm)) {
        cpu->sr |= M68K_SR_C;
    }
}

void update_flags_logic(M68kCpu* cpu, u32 result, M68kSize size) {
    cpu->sr &= ~(M68K_SR_N | M68K_SR_Z | M68K_SR_V | M68K_SR_C);

    u32 msb_mask = (size == SIZE_BYTE) ? 0x80 : (size == SIZE_WORD) ? 0x8000 : 0x80000000;
    u32 value_mask = (size == SIZE_BYTE) ? 0xFF : (size == SIZE_WORD) ? 0xFFFF : 0xFFFFFFFF;

    if (result & msb_mask) cpu->sr |= M68K_SR_N;
    if ((result & value_mask) == 0) cpu->sr |= M68K_SR_Z;
}

void m68k_push_32(M68kCpu* cpu, u32 value) {
    cpu->a_regs[7].l -= 4;
    m68k_write_32(cpu, cpu->a_regs[7].l, value);
}

u32 m68k_pop_32(M68kCpu* cpu) {
    u32 value = m68k_read_32(cpu, cpu->a_regs[7].l);
    cpu->a_regs[7].l += 4;
    return value;
}

void m68k_push_16(M68kCpu* cpu, u16 value) {
    cpu->a_regs[7].l -= 2;
    m68k_write_16(cpu, cpu->a_regs[7].l, value);
}

u16 m68k_pop_16(M68kCpu* cpu) {
    u16 value = m68k_read_16(cpu, cpu->a_regs[7].l);
    cpu->a_regs[7].l += 2;
    return value;
}

void m68k_set_sr(M68kCpu* cpu, u16 new_sr) {
    new_sr &= 0xA71F;
    bool old_s = (cpu->sr & M68K_SR_S) != 0;
    bool new_s = (new_sr & M68K_SR_S) != 0;

    if (old_s != new_s) {
        if (new_s) {
            cpu->usp = cpu->a_regs[7].l;
            cpu->a_regs[7].l = cpu->ssp;
        } else {
            cpu->ssp = cpu->a_regs[7].l;
            cpu->a_regs[7].l = cpu->usp;
        }
    }
    cpu->sr = new_sr;
}

void m68k_exception(M68kCpu* cpu, int vector) {
    /* The illegal opcode callback may claim the instruction: a nonzero
     * return suppresses the exception and execution continues after the
     * opcode. Line-A and line-F take their own vectors and bypass this. */
    if (vector == 4 && cpu->illg_cb && cpu->illg_cb(cpu, cpu->ir) != 0) {
        return;
    }
    if (cpu->exception_thrown == 0) {
        cpu->exception_thrown = vector;
    }
    // A host memory access or interrupt can enter exception processing outside the step trap.
    const bool owns_trap = cpu->model == M68K_MODEL_68010 && !cpu->fault_trap_active;
    if (owns_trap) {
        if (setjmp(cpu->fault_trap) != 0) {
            cpu->fault_trap_active = false;
            return;
        }
        cpu->fault_trap_active = true;
    }
    cpu->exception_depth++;
    const u8 trace_mode = cpu->bus_trace_mode;
    cpu->bus_trace_mode = M68K_BUS_TRACE_OFF;
    const u16 restart = cpu->fault_restart;
    const bool movem = (restart & M68K_FORMAT8_MOVEM) != 0;
    const bool rte = (restart & M68K_FORMAT8_RTE) != 0;
    const u32 writeback =
        (rte || movem || (restart & M68K_FORMAT8_WRITEBACK)) ? cpu->fault_writeback : 0;
    cpu->moves_access = false;
    cpu->fault_restart = 0;
    if (cpu->model == M68K_MODEL_68010) cpu->operand_program_space = false;

    /* Snapshot A0-A7 diffs before m68k_set_sr swaps A7 between USP and SSP. */
    u8 replay_mod_count = 0;
    u8 replay_an0_reg = 0;
    u8 replay_an1_reg = 0;
    u32 replay_an0_val = 0;
    u32 replay_an1_val = 0;
    if ((vector == 2 || vector == 3) && cpu->model == M68K_MODEL_68010 &&
        trace_mode == M68K_BUS_TRACE_RECORD) {
        for (u8 i = 0; i < 8; i++) {
            if (cpu->a_regs[i].l != cpu->replay_a_regs[i]) {
                if (replay_mod_count == 0) {
                    replay_an0_reg = i;
                    replay_an0_val = cpu->replay_a_regs[i];
                } else if (replay_mod_count == 1) {
                    replay_an1_reg = i;
                    replay_an1_val = cpu->replay_a_regs[i];
                }
                replay_mod_count++;
            }
        }
    }

    u16 old_sr = cpu->sr;
    u32 old_pc = cpu->pc;
    if (vector == 4 || vector == 8 || vector == 10 || vector == 11) {
        old_pc = cpu->ppc;
    }
    if ((vector == 2 || vector == 3) && cpu->fault_pc_valid) {
        old_pc = cpu->fault_pc;
    }

    m68k_set_sr(cpu, (cpu->sr | M68K_SR_S) & ~0x8000);

    if ((vector == 2 || vector == 3) && cpu->model == M68K_MODEL_68010) {
        const u32 address = cpu->fault_address;
        const u16 ssw = cpu->fault_ssw;
        const u16 output = cpu->fault_output;
        const bool opcode_fetch = cpu->fault_program_access && !cpu->fault_pc_valid &&
                                  address == cpu->ppc && address == cpu->pc;
        const bool use_replay = !opcode_fetch && restart == 0 &&
                                trace_mode == M68K_BUS_TRACE_RECORD && cpu->replay_cycle < 16 &&
                                cpu->replay_cache_count <= 6 && replay_mod_count <= 2;

        if (use_replay) {
            const u16 internal =
                (u16)(M68K_FORMAT8_REPLAY | (cpu->loop_active ? M68K_FORMAT8_LOOP : 0) |
                      (cpu->fault_program_access ? M68K_FORMAT8_REPLAY_IF : 0) |
                      (cpu->replay_aggregate ? M68K_FORMAT8_REPLAY_AGGREGATE : 0) |
                      ((u16)cpu->replay_cache_count << M68K_FORMAT8_REPLAY_CACHE_SHIFT) |
                      (cpu->replay_cycle & M68K_FORMAT8_REPLAY_CYCLE_MASK));
            const u16 meta =
                (u16)(0x2000u | (((u16)(cpu->replay_ccr & 0x1Fu)) << 8) |
                      (replay_mod_count >= 1 ? (0x0008u | replay_an0_reg) : 0u) |
                      (replay_mod_count == 2 ? (0x0080u | ((u16)replay_an1_reg << 4)) : 0u));
            const u16 loop_dbcc = cpu->loop_active ? cpu->loop_dbcc : 0;

            for (int i = 5; i >= 0; i--) {
                m68k_push_16(cpu, cpu->replay_cache[i]);
            }
            m68k_push_32(cpu, replay_an1_val);
            m68k_push_32(cpu, replay_an0_val);
            m68k_push_16(cpu, meta);
            m68k_push_16(cpu, loop_dbcc);
            m68k_push_32(cpu, cpu->replay_ppc);
            m68k_push_16(cpu, cpu->replay_opcode);
            m68k_push_16(cpu, internal);
        } else {
            const bool move_read = (restart & M68K_FORMAT8_MOVE_READ) != 0;
            const bool move_long = (restart & M68K_FORMAT8_MOVE_LONG) != 0;
            const bool has_next = (restart & M68K_FORMAT8_MOVE_NEXT) != 0;
            const u32 next_address = (rte || has_next) ? cpu->fault_next_address : 0;
            const u16 next_word =
                (rte || movem || has_next || (move_read && move_long)) ? cpu->fault_next_word : 0;
            const u16 move_flags = (move_long && !move_read) ? cpu->fault_move_flags : 0;
            const bool tas = m68k_tas_restart(restart);
            const u16 transfer_opcode =
                (move_read || movem || tas) ? cpu->fault_transfer_opcode : 0;
            const u16 movem_mask = movem ? cpu->fault_movem_mask : 0;
            const bool save_loop = restart != 0 && cpu->loop_active;
            const u32 loop_pc = save_loop ? cpu->loop_pc : 0;
            const u16 loop_body = save_loop ? cpu->loop_body : 0;
            const u16 loop_dbcc = save_loop ? cpu->loop_dbcc : 0;

            for (int offset = M68K_FORMAT8_MOVEM_MASK + 2; offset < M68K_FORMAT8_SIZE;
                 offset += 2) {
                m68k_push_16(cpu, 0);
            }
            m68k_push_16(cpu, movem_mask);
            m68k_push_16(cpu, loop_dbcc);
            m68k_push_16(cpu, loop_body);
            m68k_push_16(cpu, (u16)loop_pc);
            m68k_push_16(cpu, (u16)(loop_pc >> 16));
            m68k_push_16(cpu, transfer_opcode);
            m68k_push_16(cpu, next_word);
            m68k_push_16(cpu, (u16)next_address);
            m68k_push_16(cpu, (u16)(next_address >> 16));
            m68k_push_16(cpu, move_flags);
            m68k_push_16(cpu, (u16)writeback);
            m68k_push_16(cpu, (u16)(writeback >> 16));
            m68k_push_16(cpu, opcode_fetch ? M68K_FORMAT8_RESTART_OPCODE
                                           : restart | (save_loop ? M68K_FORMAT8_LOOP : 0));
        }
        const u16 input_word =
            (!use_replay && m68k_tas_restart(restart)) ? cpu->fault_next_word : 0;
        m68k_push_16(cpu, 0); /* Instruction input buffer. */
        cpu->a_regs[7].l -= 2;
        m68k_push_16(cpu, input_word);
        cpu->a_regs[7].l -= 2;
        m68k_push_16(cpu, output);
        cpu->a_regs[7].l -= 2;
        m68k_push_32(cpu, address);
        m68k_push_16(cpu, ssw);
        m68k_push_16(cpu, (u16)(0x8000 | vector * 4));
        m68k_push_32(cpu, old_pc);
        m68k_push_16(cpu, old_sr);
        cpu->replay_aggregate = false;
    } else if (vector == 2 || vector == 3) {
        // 68000 bus/address errors use a 14-byte stack frame.
        const u16 ir = cpu->fault_valid ? cpu->fault_ir : cpu->ir;
        const u32 fault_address = cpu->fault_valid ? cpu->fault_address : 0;
        const u16 ssw = cpu->fault_valid ? cpu->fault_ssw : 0;

        // Mirror Musashi 68000 frame write sequence.
        m68k_push_32(cpu, old_pc);
        m68k_push_16(cpu, old_sr);
        m68k_push_16(cpu, ir);
        m68k_push_32(cpu, fault_address);
        m68k_push_16(cpu, ssw);
    } else {
        /* The 68010 pushes a format 0 frame with a format/vector word. */
        if (cpu->model >= M68K_MODEL_68010) {
            m68k_push_16(cpu, (u16)(vector * 4));
        }
        m68k_push_32(cpu, old_pc);
        m68k_push_16(cpu, old_sr);
    }
    cpu->fault_program_access = false;
    cpu->fault_valid = false;
    cpu->fault_pc_valid = false;
    cpu->fault_bus_word_valid = false;
    cpu->operand_program_space = false;

    u32 vector_addr = m68k_read_32(cpu, cpu->vbr + (u32)vector * 4);

    if (cpu->model == M68K_MODEL_68010 && (vector == 2 || vector == 3)) {
        cpu->fault_handler_pending = true;
    }
    m68k_set_pc(cpu, vector_addr);
    cpu->exception_depth--;
    if (owns_trap) cpu->fault_trap_active = false;
}

void m68k_set_irq(M68kCpu* cpu, int level) {
    if (level == 7 && cpu->irq_level != 7) {
        cpu->nmi_pending = true;
    }
    cpu->irq_level = level;
}

static bool check_interrupts(M68kCpu* cpu) {
    if (cpu->irq_level == 0) return false;

    int current_level = (cpu->sr >> 8) & 0x7;

    /* Levels 1-6 are level-sensitive against the SR mask.  Level 7 is
     * edge-sensitive: only a latched transition to 7 is serviced. */
    bool take = (cpu->irq_level == 7) ? cpu->nmi_pending : (cpu->irq_level > current_level);

    if (take) {
        int serviced_level = cpu->irq_level;
        int vector;

        /* The acknowledge bus cycle drives FC = 7 on real hardware, for
         * vectored and autovectored responses alike. */
        if (cpu->fc_cb) {
            cpu->fc_cb(cpu, M68K_FC_INT_ACK);
        }

        if (cpu->int_ack) {
            int ack = cpu->int_ack(cpu, serviced_level);
            if (ack == (int)M68K_INT_ACK_AUTOVECTOR) {
                vector = 24 + serviced_level;
            } else if (ack == (int)M68K_INT_ACK_SPURIOUS) {
                vector = 24;
            } else {
                vector = ack & 0xFF;
            }
        } else {
            vector = 24 + serviced_level;
        }

        m68k_exception(cpu, vector);
        if (cpu->model == M68K_MODEL_68010 && cpu->group0_fault) {
            cpu->stopped = false;
            return true;
        }
        cpu->sr &= ~0x0700;
        cpu->sr |= (serviced_level << 8);
        cpu->nmi_pending = false;
        /* Without an INT ACK callback the request clears automatically.
         * With one installed the line is level-held by the host. */
        if (!cpu->int_ack) {
            cpu->irq_level = 0;
        }
        cpu->stopped = false;

        return true;
    }
    return false;
}

/* 68000 base cycle cost for ALU-class instructions (ADD, SUB, CMP, AND, OR, EOR,
 * NEG, NOT, CLR, etc.).  The real 68000 charges extra cycles for .L operations
 * and for memory-destination (read-modify-write) access patterns.
 *
 * dir: 0 = <ea> to register, 1 = register to <ea> (memory r/m/w)
 * size: SIZE_BYTE, SIZE_WORD, SIZE_LONG
 * ea_mode: addressing mode of the <ea> operand (0=Dn, 1=An, 2+=memory)
 */
/* Immediate ALU (ADDI, SUBI, ANDI, ORI, EORI) base cost by size and
 * destination kind; EA cycles for memory destinations add separately. */
static int imm_alu_cycles(u16 opcode, bool is_68010) {
    bool is_long = ((opcode >> 6) & 0x3) == 2;
    bool reg_dest = (opcode & 0x38) == 0;
    if (reg_dest) {
        return is_long ? (is_68010 ? 6 : 8) : 4;
    }
    return is_long ? 12 : 8;
}

static int alu_base_cycles(int dir, M68kSize size, int ea_mode, int ea_reg, bool is_68010) {
    if (dir == 0) {
        /* <ea> to Dn: B/W = 4, L = 8 (6 on 68010) if ea is Dn/An/#imm, else 6 */
        if (size == SIZE_LONG) {
            return (ea_mode <= 1 || (ea_mode == 7 && ea_reg == 4)) ? (is_68010 ? 6 : 8) : 6;
        }
        return 4;
    } else {
        /* Dn to <ea>: register destinations time like the register
         * direction; memory is B/W = 8, L = 12 plus EA cycles. */
        if (ea_mode == 0) {
            return (size == SIZE_LONG) ? (is_68010 ? 6 : 8) : 4;
        }
        return (size == SIZE_LONG) ? 12 : 8;
    }
}

static int loop_body_cycle_delta(u16 opcode) {
    unsigned family = opcode >> 12;
    unsigned opmode = (opcode >> 6) & 7;
    unsigned mode = (opcode >> 3) & 7;
    unsigned size = (opcode >> 6) & 3;
    switch (family) {
        case 1:
        case 2:
        case 3:
            return ((opcode >> 6) & 7) == 4 ? 2 : 4;
        case 4:
            if ((opcode & 0xFF00) == 0x4200) return 4;                 /* CLR */
            if ((opcode & 0xFF00) == 0x4A00) return size == 2 ? 0 : 2; /* TST */
            if ((opcode & 0xFFC0) == 0x4800) return 0;                 /* NBCD */
            return 2;                                                  /* NEG, NEGX, NOT */
        case 8:
        case 12:
            if (opmode == 4 && mode == 1) return 0; /* SBCD, ABCD */
            return (opcode & 0x0100) ? 2 : -2;
        case 9:
        case 13:
            if (opmode == 3 || opmode == 7) return opmode == 7 ? -2 : 0;            /* SUBA, ADDA */
            if ((opcode & 0x0130) == 0x0100 && mode == 1) return size == 2 ? 4 : 2; /* SUBX, ADDX */
            return (opcode & 0x0100) ? 2 : -2;
        case 11:
            if (opmode == 3 || opmode == 7) return 2;                                /* CMPA */
            if (opmode >= 4 && opmode <= 6 && mode == 1) return opmode == 6 ? 2 : 4; /* CMPM */
            if (opmode >= 4 && opmode <= 6) return 2;                                /* EOR */
            return opmode == 2 ? 0 : 2;                                              /* CMP */
        case 14:
            return 0;
        default:
            return 4;
    }
}

static inline int m68k_dispatch_opcode(M68kCpu* cpu, u16 opcode, bool is_68010) {
    int cycles = 4;

    if ((opcode & 0xF000) == 0x0000) {
        int top4 = (opcode >> 8) & 0xF;

        /* Immediate ALU encodings with size code 3 belong to later
         * family members and are illegal here. */
        if (((opcode >> 6) & 0x3) == 3 && (top4 == 0x0 || top4 == 0x2 || top4 == 0x4 ||
                                           top4 == 0x6 || top4 == 0xA || top4 == 0xC)) {
            m68k_exception(cpu, 4);
            cycles = 34;
            goto done;
        }

        if (top4 == 0x0E) {
            /* A later-family instruction is illegal on the 68000, and
             * size code 3 is invalid on any model. */
            if (cpu->model < M68K_MODEL_68010 || ((opcode >> 6) & 0x3) == 3) {
                m68k_exception(cpu, 4);
                cycles = 34;
                goto done;
            }
            m68k_exec_moves(cpu, opcode);
            {
                static const int moves_base[8] = {0, 0, 14, 16, 14, 12, 14, 12};
                cycles = moves_base[(opcode >> 3) & 7];
            }
            goto done;
        }

        if (top4 == 0x00) {
            m68k_exec_ori(cpu, opcode);
            /* The CCR/SR forms take 20 cycles (16 on 68010). */
            cycles = ((opcode & 0xFFBF) == 0x003C) ? (is_68010 ? 16 : 20)
                                                   : imm_alu_cycles(opcode, is_68010);
            goto done;
        }

        if (top4 == 0x02) {
            m68k_exec_andi(cpu, opcode);
            cycles = ((opcode & 0xFFBF) == 0x023C) ? (is_68010 ? 16 : 20)
                                                   : imm_alu_cycles(opcode, is_68010);
            goto done;
        }

        if (top4 == 0x04) {
            m68k_exec_subi(cpu, opcode);
            cycles = imm_alu_cycles(opcode, is_68010);
            goto done;
        }

        if (top4 == 0x06) {
            m68k_exec_addi(cpu, opcode);
            cycles = imm_alu_cycles(opcode, is_68010);
            goto done;
        }

        if (top4 == 0x0A) {
            m68k_exec_eori(cpu, opcode);
            cycles = ((opcode & 0xFFBF) == 0x0A3C) ? (is_68010 ? 16 : 20)
                                                   : imm_alu_cycles(opcode, is_68010);
            goto done;
        }

        if (top4 == 0x0C) {
            m68k_exec_cmpi(cpu, opcode);
            if (((opcode >> 6) & 0x3) == 2) {
                cycles = ((opcode & 0x38) == 0) ? (is_68010 ? 4 : 6) : 4;
            } else {
                cycles = 4;
            }
            goto done;
        }

        if (top4 == 0x08) {
            int subop = (opcode >> 6) & 0x3;
            /* Register destinations charge 2 extra cycles when the bit
             * number (modulo 32) is 16 or higher; the bit number is in
             * the immediate word, still unfetched at this point. */
            bool breg = (opcode & 0x38) == 0;
            int bhi = breg ? (int)((m68k_peek_word(cpu, cpu->pc) & 31) >= 16) : 0;
            switch (subop) {
                case 0:
                    m68k_exec_btst(cpu, opcode);
                    /* BTST #, Dn is 10; the memory forms are 8 plus EA. */
                    cycles = breg ? 10 : 8;
                    goto done;
                case 1:
                    m68k_exec_bchg(cpu, opcode);
                    cycles = breg ? (10 + 2 * bhi) : 12;
                    goto done;
                case 2:
                    m68k_exec_bclr(cpu, opcode);
                    cycles = breg ? (12 + 2 * bhi) : 12;
                    goto done;
                case 3:
                    m68k_exec_bset(cpu, opcode);
                    cycles = breg ? (10 + 2 * bhi) : 12;
                    goto done;
            }
        }

        if (opcode & 0x0100) {
            int mode = (opcode >> 3) & 0x7;

            if (mode == 1) {
                m68k_exec_movep(cpu, opcode);
                cycles = ((opcode >> 6) & 0x1) ? 24 : 16; /* long=24, word=16 */
                goto done;
            }

            int subop = (opcode >> 6) & 0x3;
            /* Register-destination bit ops charge 2 extra cycles when
             * the bit number (modulo 32) is 16 or higher. Read the bit
             * source before the handler can modify it. */
            int bit_hi = (int)((cpu->d_regs[(opcode >> 9) & 0x7].l & 31) >= 16);
            bool reg_dest = (opcode & 0x38) == 0;
            bool imm_dest = (opcode & 0x3F) == 0x3C;
            switch (subop) {
                case 0:
                    m68k_exec_btst(cpu, opcode);
                    /* BTST Dn, Dn is 6, BTST Dn, #data is 10 (8 on 68010),
                     * and the memory forms are 4 plus EA. */
                    cycles = reg_dest ? 6 : ((imm_dest && !is_68010) ? 6 : 4);
                    goto done;
                case 1:
                    m68k_exec_bchg(cpu, opcode);
                    cycles = reg_dest ? (6 + 2 * bit_hi) : 8;
                    goto done;
                case 2:
                    m68k_exec_bclr(cpu, opcode);
                    cycles = reg_dest ? (8 + 2 * bit_hi) : (is_68010 ? 10 : 8);
                    goto done;
                case 3:
                    m68k_exec_bset(cpu, opcode);
                    cycles = reg_dest ? (6 + 2 * bit_hi) : 8;
                    goto done;
            }
        }
    }

    if ((opcode & 0xC000) == 0x0000) {
        int size_bits = (opcode >> 12) & 0x3;
        if (size_bits != 0) {
            m68k_exec_move(cpu, opcode);
            /* The M68000 overlaps the predecrement with the write
             * for MOVE to -(An), saving 2 cycles vs the generic EA
             * cost charged inside m68k_calc_ea_addr. */
            int dest_mode = (opcode >> 6) & 0x7;
            cycles = (dest_mode == 4) ? (((opcode >> 12) & 0x3) == 2 ? 2 : 0) : 4;
            goto done;
        }
    }

    if ((opcode & 0xF000) == 0x4000) {
        if (opcode == 0x4E70) {
            m68k_exec_reset(cpu, opcode);
            cycles = is_68010 ? 130 : 132;
            goto done;
        }
        if (opcode == 0x4E71) {
            cycles = 4;
            goto done;
        }
        if (opcode == 0x4E72) {
            m68k_exec_stop(cpu, opcode);
            cycles = 4;
            goto done;
        }
        if (opcode == 0x4E73) {
            m68k_exec_rte(cpu, opcode);
            cycles = is_68010 ? 24 : 20;
            goto done;
        }
        if (opcode == 0x4E75) {
            m68k_exec_rts(cpu, opcode);
            cycles = 16;
            goto done;
        }
        if (opcode == 0x4E76) {
            m68k_exec_trapv(cpu, opcode);
            cycles = 4;
            goto done;
        }
        if (opcode == 0x4E77) {
            m68k_exec_rtr(cpu, opcode);
            cycles = 20;
            goto done;
        }

        if (opcode == 0x4E74) {
            /* A later-family instruction is illegal on the 68000. */
            if (cpu->model < M68K_MODEL_68010) {
                m68k_exception(cpu, 4);
                cycles = 34;
                goto done;
            }
            m68k_exec_rtd(cpu, opcode);
            cycles = 16;
            goto done;
        }
        if (opcode == 0x4E7A || opcode == 0x4E7B) {
            /* A later-family instruction is illegal on the 68000. */
            if (cpu->model < M68K_MODEL_68010) {
                m68k_exception(cpu, 4);
                cycles = 34;
                goto done;
            }
            m68k_exec_movec(cpu, opcode);
            cycles = (opcode & 1) ? 10 : 12;
            goto done;
        }

        if ((opcode & 0xFFF8) == 0x4848) {
            /* A later-family instruction is illegal on the 68000. */
            if (cpu->model < M68K_MODEL_68010) {
                m68k_exception(cpu, 4);
                cycles = 34;
                goto done;
            }
            m68k_exec_bkpt(cpu, opcode);
            cycles = 4;
            goto done;
        }

        if ((opcode & 0xFFF0) == 0x4E40) {
            m68k_exec_trap(cpu, opcode);
            cycles = is_68010 ? 38 : 34;
            goto done;
        }

        if ((opcode & 0xFFF0) == 0x4E60) {
            m68k_exec_move_usp(cpu, opcode);
            cycles = is_68010 ? 6 : 4;
            goto done;
        }

        if ((opcode & 0xFFC0) == 0x4E80) {
            m68k_exec_jmp(cpu, opcode);
            /* JSR push cost; control-flow EA timing adds the rest. A
             * faulted target skips the push and its cost. */
            cycles = (cpu->exception_thrown == 2 || cpu->exception_thrown == 3) ? 0 : 8;
            goto done;
        }

        if ((opcode & 0xFFC0) == 0x4EC0) {
            m68k_exec_jmp(cpu, opcode);
            cycles = 0; /* JMP cost is entirely in the control-flow EA timing */
            goto done;
        }

        if ((opcode & 0xFFC0) == 0x40C0) {
            m68k_exec_move_sr(cpu, opcode);
            cycles = ((opcode & 0x38) == 0) ? (is_68010 ? 4 : 6) : (is_68010 ? 6 : 8);
            goto done;
        }

        if ((opcode & 0xFFC0) == 0x44C0) {
            m68k_exec_move_ccr(cpu, opcode);
            cycles = 12;
            goto done;
        }

        if ((opcode & 0xFFC0) == 0x46C0) {
            m68k_exec_move_sr(cpu, opcode);
            cycles = 12;
            goto done;
        }

        if ((opcode & 0xF1C0) == 0x4180) {
            m68k_exec_chk(cpu, opcode);
            cycles = is_68010 ? 8 : 10;
            goto done;
        }

        if ((opcode & 0xF1C0) == 0x41C0) {
            m68k_exec_lea(cpu, opcode);
            cycles = 0; /* LEA timing is entirely EA-mode dependent */
            goto done;
        }

        if ((opcode & 0xFB80) == 0x4880) {
            int mode = (opcode >> 3) & 0x7;
            if (mode == 0) {
                m68k_exec_ext(cpu, opcode);
                cycles = 4;
                goto done;
            }
            m68k_exec_movem(cpu, opcode);
            cycles = 0; /* handler charges the MOVEM lead-in and per-register cost */
            goto done;
        }

        if ((opcode & 0xFFF8) == 0x4E50) {
            m68k_exec_link(cpu, opcode);
            cycles = 16;
            goto done;
        }

        if ((opcode & 0xFFF8) == 0x4E58) {
            m68k_exec_unlk(cpu, opcode);
            cycles = 8;
            goto done;
        }

        if ((opcode & 0xFFC0) == 0x4AC0) {
            m68k_exec_tas(cpu, opcode);
            /* TAS: 4 on a register, 10 plus EA on memory (with 68010 per-EA adjustments). */
            if (is_68010) {
                static const int tas_base[8] = {4, 4, 12, 14, 12, 10, 12, 10};
                cycles = tas_base[(opcode >> 3) & 7];
            } else {
                cycles = ((opcode & 0x38) == 0) ? 4 : 10;
            }
            goto done;
        }

        if ((opcode & 0xFFC0) == 0x4800) {
            m68k_exec_nbcd(cpu, opcode);
            cycles = ((opcode & 0x38) == 0) ? 6 : 8;
            goto done;
        }

        if ((opcode & 0xFFC0) == 0x4840) {
            int mode = (opcode >> 3) & 0x7;
            if (mode == 0) {
                m68k_exec_swap(cpu, opcode);
                cycles = 4;
            } else {
                m68k_exec_pea(cpu, opcode);
                cycles = 8; /* PEA push cost; control-flow EA timing adds the rest */
            }
            goto done;
        }

        if ((opcode & 0xFF00) == 0x4A00) {
            m68k_exec_tst(cpu, opcode);
            cycles = 4;
            goto done;
        }

        if ((opcode & 0xFF00) == 0x4000) {
            m68k_exec_negx(cpu, opcode);
            {
                int un_mode = (opcode >> 3) & 0x7;
                M68kSize un_sz = ((opcode >> 6) & 3) == 2   ? SIZE_LONG
                                 : ((opcode >> 6) & 3) == 1 ? SIZE_WORD
                                                            : SIZE_BYTE;
                cycles =
                    (un_mode == 0) ? (un_sz == SIZE_LONG ? 6 : 4) : (un_sz == SIZE_LONG ? 12 : 8);
            }
            goto done;
        }

        if ((opcode & 0xFFC0) == 0x42C0) {
            /* MOVE from CCR exists on the 68010 only. */
            if (cpu->model < M68K_MODEL_68010) {
                m68k_exception(cpu, 4);
                cycles = 34;
            } else {
                m68k_exec_move_sr(cpu, opcode);
                cycles = ((opcode & 0x38) == 0) ? 4 : 6;
            }
            goto done;
        }

        if ((opcode & 0xFF00) == 0x4200) {
            m68k_exec_clr(cpu, opcode);
            {
                int cl_mode = (opcode >> 3) & 0x7;
                M68kSize cl_sz = ((opcode >> 6) & 3) == 2   ? SIZE_LONG
                                 : ((opcode >> 6) & 3) == 1 ? SIZE_WORD
                                                            : SIZE_BYTE;
                if (is_68010) {
                    cycles = 4;
                    if ((cl_mode == 0 && cl_sz == SIZE_LONG) || cl_mode == 6) cycles += 2;
                } else {
                    cycles = (cl_mode == 0) ? (cl_sz == SIZE_LONG ? 6 : 4)
                                            : (cl_sz == SIZE_LONG ? 12 : 8);
                }
            }
            goto done;
        }

        if ((opcode & 0xFF00) == 0x4400) {
            m68k_exec_neg(cpu, opcode);
            {
                int ng_mode = (opcode >> 3) & 0x7;
                M68kSize ng_sz = ((opcode >> 6) & 3) == 2   ? SIZE_LONG
                                 : ((opcode >> 6) & 3) == 1 ? SIZE_WORD
                                                            : SIZE_BYTE;
                cycles =
                    (ng_mode == 0) ? (ng_sz == SIZE_LONG ? 6 : 4) : (ng_sz == SIZE_LONG ? 12 : 8);
            }
            goto done;
        }

        if ((opcode & 0xFF00) == 0x4600) {
            m68k_exec_not(cpu, opcode);
            {
                int nt_mode = (opcode >> 3) & 0x7;
                M68kSize nt_sz = ((opcode >> 6) & 3) == 2   ? SIZE_LONG
                                 : ((opcode >> 6) & 3) == 1 ? SIZE_WORD
                                                            : SIZE_BYTE;
                cycles =
                    (nt_mode == 0) ? (nt_sz == SIZE_LONG ? 6 : 4) : (nt_sz == SIZE_LONG ? 12 : 8);
            }
            goto done;
        }
    }

    if ((opcode & 0xF000) == 0x5000) {
        if ((opcode & 0x00C0) == 0x00C0) {
            int mode = (opcode >> 3) & 0x7;
            if (mode == 1) {
                m68k_exec_dbcc(cpu, opcode);
                cycles = 0; /* handler already deducts 10/12/14 */
                goto done;
            } else {
                m68k_exec_scc(cpu, opcode);
                cycles = 0; /* handler deducts 4/6/8 */
                goto done;
            }
        }
        bool is_sub = (opcode & 0x0100) != 0;
        if (is_sub)
            m68k_exec_subq(cpu, opcode);
        else
            m68k_exec_addq(cpu, opcode);
        {
            int aq_mode = (opcode >> 3) & 0x7;
            int aq_size = (opcode >> 6) & 0x3;
            if (aq_mode == 1) {
                cycles = 8; /* An: always 8 */
            } else if (aq_mode == 0 && aq_size == 2) {
                cycles = 8; /* Dn long: 8 */
            } else if (aq_mode == 0) {
                cycles = 4; /* Dn byte/word: 4 */
            } else {
                /* Memory: 8 plus EA; the long surcharge lives in the EA
                 * cost, but read-modify-write adds 4 more for long. */
                cycles = (aq_size == 2) ? 12 : 8;
            }
        }
        goto done;
    }

    if ((opcode & 0xF000) == 0x6000) {
        m68k_exec_bcc(cpu, opcode);
        cycles = 0; /* handler deducts 8/10/12/18 */
        goto done;
    }

    if ((opcode & 0xF100) == 0x7000) {
        m68k_exec_moveq(cpu, opcode);
        cycles = 4;
        goto done;
    }

    if ((opcode & 0xF000) == 0x8000) {
        int opmode = (opcode >> 6) & 0x7;
        int mode = (opcode >> 3) & 0x7;
        if (opmode == 3 || opmode == 7) {
            m68k_exec_div(cpu, opcode);
            cycles = 0; /* data-dependent, charged in the handler */
            goto done;
        } else if (opmode == 4 && (mode == 0 || mode == 1)) {
            m68k_exec_sbcd(cpu, opcode);
            cycles = (mode == 1) ? 18 : 6;
            goto done;
        } else {
            m68k_exec_or(cpu, opcode);
            {
                int or_dir = (opcode >> 8) & 1;
                M68kSize or_sz = (opmode <= 2) ? ((opmode == 0)   ? SIZE_BYTE
                                                  : (opmode == 1) ? SIZE_WORD
                                                                  : SIZE_LONG)
                                               : ((opmode == 4)   ? SIZE_BYTE
                                                  : (opmode == 5) ? SIZE_WORD
                                                                  : SIZE_LONG);
                cycles = alu_base_cycles(or_dir, or_sz, mode, opcode & 0x7, is_68010);
            }
            goto done;
        }
    }

    if ((opcode & 0xF000) == 0x9000) {
        int opmode = (opcode >> 6) & 0x7;
        int mode = (opcode >> 3) & 0x7;
        if ((opmode >= 4 && opmode <= 6) && (mode == 0 || mode == 1)) {
            m68k_exec_subx(cpu, opcode);
            M68kSize sxsz = (opmode == 4) ? SIZE_BYTE : (opmode == 5) ? SIZE_WORD : SIZE_LONG;
            cycles = (mode == 1) ? ((sxsz == SIZE_LONG) ? 16 : 8)
                                 : ((sxsz == SIZE_LONG) ? (is_68010 ? 6 : 8) : 4);
            goto done;
        }
        m68k_exec_sub(cpu, opcode);
        {
            int sub_dir = (opcode >> 8) & 1;
            M68kSize sub_sz = (opmode <= 2) ? ((opmode == 0)   ? SIZE_BYTE
                                               : (opmode == 1) ? SIZE_WORD
                                                               : SIZE_LONG)
                                            : ((opmode == 4)   ? SIZE_BYTE
                                               : (opmode == 5) ? SIZE_WORD
                                                               : SIZE_LONG);
            if (opmode == 3 || opmode == 7) {
                /* SUBA: word = 8; long = 8 for register or immediate
                 * sources and 6 for memory sources. */
                if (opmode == 7) {
                    cycles = (mode <= 1 || (mode == 7 && (opcode & 0x7) == 4)) ? 8 : 6;
                } else {
                    cycles = 8;
                }
            } else {
                cycles = alu_base_cycles(sub_dir, sub_sz, mode, opcode & 0x7, is_68010);
            }
        }
        goto done;
    }

    if ((opcode & 0xF000) == 0xB000) {
        int opmode = (opcode >> 6) & 0x7;
        int mode = (opcode >> 3) & 0x7;
        bool is_cmpm = (opmode >= 4 && opmode <= 6 && mode == 1);
        bool is_eor = (opmode >= 4 && opmode <= 6 && !is_cmpm);
        if (is_eor) {
            m68k_exec_eor(cpu, opcode);
            {
                M68kSize eor_sz = (opmode == 4) ? SIZE_BYTE : (opmode == 5) ? SIZE_WORD : SIZE_LONG;
                cycles = alu_base_cycles(1, eor_sz, mode, opcode & 0x7,
                                         is_68010); /* EOR is always Dn to <ea> */
            }
        } else {
            m68k_exec_cmp(cpu, opcode);
            if (opmode == 3 || opmode == 7) {
                /* CMPA: always 6 */
                cycles = 6;
            } else if (is_cmpm) {
                cycles = (opmode == 6) ? 8 : 4;
            } else {
                M68kSize cmp_sz = (opmode == 0) ? SIZE_BYTE : (opmode == 1) ? SIZE_WORD : SIZE_LONG;
                /* CMP is <ea> to Dn (read only, no writeback). On 68010,
                 * memory sources take 4 + EA instead of 6 + EA. */
                cycles = (cmp_sz == SIZE_LONG &&
                          (!is_68010 || mode <= 1 || (mode == 7 && (opcode & 0x7) == 4)))
                             ? 6
                             : 4;
            }
        }
        goto done;
    }

    if ((opcode & 0xF000) == 0xC000) {
        int opmode = (opcode >> 6) & 0x7;
        int mode = (opcode >> 3) & 0x7;
        if (opmode == 3 || opmode == 7) {
            m68k_exec_mul(cpu, opcode);
            cycles = 0; /* data-dependent, charged in the handler */
            goto done;
        } else if (opmode == 4 && (mode == 0 || mode == 1)) {
            m68k_exec_abcd(cpu, opcode);
            cycles = (mode == 1) ? 18 : 6;
            goto done;
        } else if ((opmode == 5 && ((opcode >> 3) & 0x1F) == 0x08) ||
                   (opmode == 5 && ((opcode >> 3) & 0x1F) == 0x09) ||
                   (opmode == 6 && ((opcode >> 3) & 0x1F) == 0x11)) {
            m68k_exec_exg(cpu, opcode);
            cycles = 6;
            goto done;
        } else {
            m68k_exec_and(cpu, opcode);
            {
                int and_dir = (opcode >> 8) & 1;
                M68kSize and_sz = (opmode <= 2) ? ((opmode == 0)   ? SIZE_BYTE
                                                   : (opmode == 1) ? SIZE_WORD
                                                                   : SIZE_LONG)
                                                : ((opmode == 4)   ? SIZE_BYTE
                                                   : (opmode == 5) ? SIZE_WORD
                                                                   : SIZE_LONG);
                cycles = alu_base_cycles(and_dir, and_sz, mode, opcode & 0x7, is_68010);
            }
            goto done;
        }
    }

    if ((opcode & 0xF000) == 0xD000) {
        int opmode = (opcode >> 6) & 0x7;
        int mode = (opcode >> 3) & 0x7;
        if ((opmode >= 4 && opmode <= 6) && (mode == 0 || mode == 1)) {
            m68k_exec_addx(cpu, opcode);
            M68kSize axsz = (opmode == 4) ? SIZE_BYTE : (opmode == 5) ? SIZE_WORD : SIZE_LONG;
            cycles = (mode == 1) ? ((axsz == SIZE_LONG) ? 16 : 8)
                                 : ((axsz == SIZE_LONG) ? (is_68010 ? 6 : 8) : 4);
            goto done;
        }
        m68k_exec_add(cpu, opcode);
        {
            int add_dir = (opcode >> 8) & 1;
            M68kSize add_sz = (opmode <= 2) ? ((opmode == 0)   ? SIZE_BYTE
                                               : (opmode == 1) ? SIZE_WORD
                                                               : SIZE_LONG)
                                            : ((opmode == 4)   ? SIZE_BYTE
                                               : (opmode == 5) ? SIZE_WORD
                                                               : SIZE_LONG);
            if (opmode == 3 || opmode == 7) {
                /* ADDA: word = 8; long = 8 for register or immediate
                 * sources and 6 for memory sources. */
                if (opmode == 7) {
                    cycles = (mode <= 1 || (mode == 7 && (opcode & 0x7) == 4)) ? 8 : 6;
                } else {
                    cycles = 8;
                }
            } else {
                cycles = alu_base_cycles(add_dir, add_sz, mode, opcode & 0x7, is_68010);
            }
        }
        goto done;
    }

    if ((opcode & 0xF000) == 0xE000) {
        if ((opcode & 0x00C0) == 0x00C0) {
            cycles = 8; /* memory shift: 8 + EA (EA already charged) */
        } else {
            /* Register shift: 6 + 2n where n is the shift count. The
             * count register is read before execution, since the shift
             * may target the same register. */
            int sh_count;
            bool sh_ir = ((opcode >> 5) & 0x1) != 0;
            if (sh_ir) {
                sh_count = (int)(cpu->d_regs[(opcode >> 9) & 0x7].l & 63);
            } else {
                sh_count = (opcode >> 9) & 0x7;
                if (sh_count == 0) sh_count = 8;
            }
            int sh_size = (opcode >> 6) & 0x3;
            cycles = (sh_size == 2 ? 8 : 6) + 2 * sh_count;
        }
        m68k_exec_shift(cpu, opcode);
        goto done;
    }

    if ((opcode & 0xF000) == 0xA000) {
        m68k_exception(cpu, 10);
    } else if ((opcode & 0xF000) == 0xF000) {
        m68k_exception(cpu, 11);
    } else {
        m68k_exception(cpu, 4);
    }
    cycles = 34;

done:
    return cycles;
}

void m68k_replay_instruction(M68kCpu* cpu, u16 opcode) {
    int saved_cycles = cpu->cycles_remaining;
    (void)m68k_dispatch_opcode(cpu, opcode, true);
    cpu->bus_trace_mode = M68K_BUS_TRACE_OFF;
    if (!cpu->exception_thrown) {
        cpu->cycles_remaining = saved_cycles;
        if ((cpu->pc & 1) && !cpu->in_address_error && !cpu->fault_handler_pending) {
            m68k_raise_odd_target_fault(cpu, cpu->pc, cpu->ppc + 2);
        }
    } else {
        cpu->loop_active = false;
    }
}

void m68k_step_ex(M68kCpu* cpu, bool check_exceptions) {
    bool is_68010 = cpu->model == M68K_MODEL_68010;

    // These are re-entrancy guards for access helpers, not architectural state.
    cpu->exception_thrown = 0;
    cpu->in_address_error = false;
    cpu->in_bus_error = false;
    cpu->fault_program_access = false;
    cpu->fault_valid = false;
    cpu->group0_fault = false;
    cpu->fault_trap_active = false;
    cpu->bus_trace_mode = M68K_BUS_TRACE_OFF;

    if (cpu->halted) {
        cpu->cycles_remaining -= 4;
        return;
    }

    if (cpu->stopped) {
        if (check_exceptions && check_interrupts(cpu)) {
            cpu->cycles_remaining -= is_68010 ? 46 : 44;
            return;
        }
        cpu->cycles_remaining -= 4;
        return;
    }

    if (cpu->loop_active &&
        ((cpu->sr & 0x8000) || (cpu->pc != cpu->loop_pc && cpu->pc != cpu->loop_pc + 2))) {
        cpu->loop_active = false;
        cpu->loop_prefetched = false;
    }
    /* A loop polls interrupts after DBcc, with the body as the next instruction. */
    if (check_exceptions && !cpu->fault_handler_pending &&
        (!cpu->loop_active || cpu->pc == cpu->loop_pc) && check_interrupts(cpu)) {
        cpu->cycles_remaining -= is_68010 ? 46 : 44;
        return;
    }

    bool trace_active = (cpu->sr & 0x8000) != 0;

    if (cpu->instr_hook_cb) {
        cpu->instr_hook_cb(cpu, cpu->pc);
    }

    if (setjmp(cpu->fault_trap) != 0) {
        cpu->fault_trap_active = false;
        cpu->bus_trace_mode = M68K_BUS_TRACE_OFF;
        /* Group-0 exception processing costs 50 cycles, plus the 4-cycle
         * base of the aborted instruction, measured by the corpus. An
         * abort for an illegal encoding charges the illegal cost. */
        if (is_68010) {
            cpu->cycles_remaining -= cpu->group0_fault ? 126 : 38;
        } else {
            cpu->cycles_remaining -= cpu->group0_fault ? 54 : 34;
        }
        return;
    }
    cpu->fault_trap_active = true;

    cpu->ppc = cpu->pc;
    /* fault_bus_word_valid and operand_program_space are cleared on both
     * their success paths and in m68k_exception, so only the fault PC
     * latch needs a per-instruction reset. */
    cpu->fault_pc_valid = false;
    bool loop_body = cpu->loop_active && cpu->pc == cpu->loop_pc;
    u16 opcode;
    if (cpu->loop_active || (cpu->loop_prefetched && cpu->pc == cpu->loop_pc)) {
        opcode = cpu->pc == cpu->loop_pc ? cpu->loop_body : cpu->loop_dbcc;
        cpu->pc += 2;
    } else {
        opcode = m68k_fetch(cpu);
        cpu->fault_handler_pending = false;
    }
    cpu->loop_prefetched = false;
    if (cpu->group0_fault) {
        cpu->fault_trap_active = false;
        cpu->cycles_remaining -= is_68010 ? 126 : 54;
        return;
    }
    cpu->ir = opcode;

    if (is_68010) {
        cpu->replay_opcode = opcode;
        cpu->replay_ppc = cpu->ppc;
        cpu->replay_ccr = (u8)(cpu->sr & 0x1Fu);
        cpu->replay_cycle = 0;
        cpu->replay_cache_count = 0;
        cpu->replay_aggregate = false;
        for (int i = 0; i < 8; i++) cpu->replay_a_regs[i] = cpu->a_regs[i].l;
        cpu->bus_trace_mode = M68K_BUS_TRACE_RECORD;
    }

    int cycles = m68k_dispatch_opcode(cpu, opcode, is_68010);
    cpu->bus_trace_mode = M68K_BUS_TRACE_OFF;
    cpu->fault_trap_active = false;

    /* Group-2 exceptions raised during execution replace the normal
     * instruction cost with the exception processing cost, measured by
     * the corpus. TRAP and illegal opcodes charge at their dispatch
     * sites instead. */
    switch (cpu->exception_thrown) {
        case 4: /* illegal instruction */
            if (!is_68010) {
                cycles = 34;
            } else if ((opcode & 0xFFF8) == 0x4848) {
                cycles = 42;
            } else {
                cycles = (opcode == 0x4E7A) ? 46 : ((opcode == 0x4E7B) ? 44 : 38);
            }
            break;
        case 5: /* zero divide */
            cycles = is_68010 ? 42 : 38;
            break;
        case 6: /* CHK, charged in the handler */
            cycles = 0;
            break;
        case 7: /* TRAPV */
            cycles = is_68010 ? 40 : 34;
            break;
        case 8: /* privilege violation */
            cycles = is_68010 ? 38 : 34;
            break;
        case 10: /* line A */
        case 11: /* line F */
            if (is_68010) cycles = 38;
            break;
        case 14: /* format error */
            if (is_68010) cycles = 50;
            break;
        default:
            break;
    }

    if ((cpu->pc & 1) && !cpu->in_address_error && !cpu->fault_handler_pending) {
        /* A control-flow transfer to an odd address faults on the target
         * prefetch. Most instructions push the instruction address plus
         * 2; JSR and BSR raise the fault themselves with their own
         * pushed-PC values before this check runs. */
        m68k_raise_odd_target_fault(cpu, cpu->pc, cpu->ppc + 2);
    }

    if (!cpu->group0_fault && check_exceptions && trace_active && !cpu->stopped &&
        (!is_68010 || !cpu->exception_thrown)) {
        m68k_exception(cpu, 9);
        if (is_68010) cpu->cycles_remaining -= 38;
    }
    cpu->cycles_remaining -= cycles;
    if (loop_body && !cpu->exception_thrown) cpu->cycles_remaining += loop_body_cycle_delta(opcode);
}

void m68k_step(M68kCpu* cpu) { m68k_step_ex(cpu, true); }

int m68k_execute(M68kCpu* cpu, int cycles_requested) {
    cpu->cycles_remaining += cycles_requested;
    cpu->target_cycles += cycles_requested;

    int start_cycles_run = m68k_cycles_run(cpu);

    while (cpu->cycles_remaining > 0) {
        m68k_step(cpu);
    }

    return m68k_cycles_run(cpu) - start_cycles_run;
}

int m68k_cycles_run(M68kCpu* cpu) { return cpu->target_cycles - cpu->cycles_remaining; }

int m68k_cycles_remaining(M68kCpu* cpu) { return cpu->cycles_remaining; }

void m68k_modify_timeslice(M68kCpu* cpu, int cycles) {
    cpu->cycles_remaining += cycles;
    cpu->target_cycles += cycles;
}

void m68k_end_timeslice(M68kCpu* cpu) {
    cpu->target_cycles = cpu->target_cycles - cpu->cycles_remaining;
    cpu->cycles_remaining = 0;
}

unsigned int m68k_context_size(void) { return sizeof(M68kCpu); }

void m68k_get_context(M68kCpu* cpu, void* dst) {
    if (dst) {
        memcpy(dst, cpu, sizeof(M68kCpu));
    }
}

void m68k_set_context(M68kCpu* cpu, const void* src) {
    if (src) {
        u8* old_memory = cpu->memory;
        u32 old_memory_size = cpu->memory_size;
        jmp_buf old_fault_trap;
        memcpy(old_fault_trap, cpu->fault_trap, sizeof(jmp_buf));
        bool old_fault_trap_active = cpu->fault_trap_active;
        M68kWaitBusCallback old_wait_bus = cpu->wait_bus;
        M68kIntAckCallback old_int_ack = cpu->int_ack;
        M68kFcCallback old_fc_cb = cpu->fc_cb;
        M68kInstrHookCallback old_instr_hook_cb = cpu->instr_hook_cb;
        M68kPcChangedCallback old_pc_changed_cb = cpu->pc_changed_cb;
        M68kResetCallback old_reset_cb = cpu->reset_cb;
        M68kTasCallback old_tas_cb = cpu->tas_cb;
        M68kIllgCallback old_illg_cb = cpu->illg_cb;
        M68kRead8Callback old_read8_cb = cpu->read8_cb;
        M68kRead16Callback old_read16_cb = cpu->read16_cb;
        M68kRead32Callback old_read32_cb = cpu->read32_cb;
        M68kWrite8Callback old_write8_cb = cpu->write8_cb;
        M68kWrite16Callback old_write16_cb = cpu->write16_cb;
        M68kWrite32Callback old_write32_cb = cpu->write32_cb;

        memcpy(cpu, src, sizeof(M68kCpu));

        cpu->memory_callback_state = MEMORY_CALLBACK_IDLE;
        cpu->memory = old_memory;
        cpu->memory_size = old_memory_size;
        memcpy(cpu->fault_trap, old_fault_trap, sizeof(jmp_buf));
        cpu->fault_trap_active = old_fault_trap_active;
        cpu->wait_bus = old_wait_bus;
        cpu->int_ack = old_int_ack;
        cpu->fc_cb = old_fc_cb;
        cpu->instr_hook_cb = old_instr_hook_cb;
        cpu->pc_changed_cb = old_pc_changed_cb;
        cpu->reset_cb = old_reset_cb;
        cpu->tas_cb = old_tas_cb;
        cpu->illg_cb = old_illg_cb;
        cpu->read8_cb = old_read8_cb;
        cpu->read16_cb = old_read16_cb;
        cpu->read32_cb = old_read32_cb;
        cpu->write8_cb = old_write8_cb;
        cpu->write16_cb = old_write16_cb;
        cpu->write32_cb = old_write32_cb;
    }
}

/* Portable save states use a versioned, tagged, big-endian format so
 * blobs survive compiler, ABI, and host-architecture changes. Unknown
 * tags are skipped on restore for forward compatibility. */

#define M68K_STATE_VERSION 1u

enum {
    M68K_TAG_DREGS = 1,
    M68K_TAG_AREGS = 2,
    M68K_TAG_PC = 3,
    M68K_TAG_SR = 4,
    M68K_TAG_USP = 5,
    M68K_TAG_SSP = 6,
    M68K_TAG_VBR = 7,
    M68K_TAG_SFC = 8,
    M68K_TAG_DFC = 9,
    M68K_TAG_FLAGS = 10,
    M68K_TAG_DECODE = 11,
    M68K_TAG_CYCLES = 12,
    M68K_TAG_MODEL = 13,
    M68K_TAG_LOOP = 14,
    M68K_TAG_FAULT_STATE = 15
};

static void state_put_16(u8* p, u16 v) {
    p[0] = (u8)(v >> 8);
    p[1] = (u8)v;
}

static void state_put_32(u8* p, u32 v) {
    p[0] = (u8)(v >> 24);
    p[1] = (u8)(v >> 16);
    p[2] = (u8)(v >> 8);
    p[3] = (u8)v;
}

static u16 state_get_16(const u8* p) { return (u16)((p[0] << 8) | p[1]); }

static u32 state_get_32(const u8* p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
}

static u8* state_field(u8* p, u8 tag, u8 len) {
    p[0] = tag;
    p[1] = len;
    return p + 2;
}

size_t m68k_serialize(const M68kCpu* cpu, u8* buffer, size_t capacity) {
    /* Header 8, register blocks 2 + 32 each, and the scalar fields. */
    const bool save_loop = cpu->loop_active || cpu->loop_prefetched;
    const bool save_fault_state = cpu->halted || cpu->fault_handler_pending;
    const size_t need = 8 + (2 + 32) * 2 + (2 + 4) * 6 + (2 + 2) + (2 + 4) + (2 + 6) + (2 + 8) +
                        (2 + 4) + (save_loop ? 2 + 10 : 0) + (save_fault_state ? 2 + 2 : 0);

    if (buffer == NULL) return need;
    if (capacity < need) return 0;

    u8* p = buffer;
    p[0] = 'R';
    p[1] = '6';
    p[2] = '8';
    p[3] = 'S';
    state_put_16(p + 4, M68K_STATE_VERSION);
    state_put_16(p + 6, 0);
    p += 8;

    p = state_field(p, M68K_TAG_DREGS, 32);
    for (int i = 0; i < 8; i++, p += 4) state_put_32(p, cpu->d_regs[i].l);
    p = state_field(p, M68K_TAG_AREGS, 32);
    for (int i = 0; i < 8; i++, p += 4) state_put_32(p, cpu->a_regs[i].l);

    p = state_field(p, M68K_TAG_PC, 4);
    state_put_32(p, cpu->pc);
    p += 4;
    p = state_field(p, M68K_TAG_SR, 2);
    state_put_16(p, cpu->sr);
    p += 2;
    p = state_field(p, M68K_TAG_USP, 4);
    state_put_32(p, cpu->usp);
    p += 4;
    p = state_field(p, M68K_TAG_SSP, 4);
    state_put_32(p, cpu->ssp);
    p += 4;
    p = state_field(p, M68K_TAG_VBR, 4);
    state_put_32(p, cpu->vbr);
    p += 4;
    p = state_field(p, M68K_TAG_SFC, 4);
    state_put_32(p, cpu->sfc);
    p += 4;
    p = state_field(p, M68K_TAG_DFC, 4);
    state_put_32(p, cpu->dfc);
    p += 4;

    p = state_field(p, M68K_TAG_FLAGS, 4);
    p[0] = cpu->stopped ? 1 : 0;
    p[1] = (u8)cpu->irq_level;
    p[2] = cpu->nmi_pending ? 1 : 0;
    p[3] = cpu->trace_pending ? 1 : 0;
    p += 4;

    p = state_field(p, M68K_TAG_DECODE, 6);
    state_put_16(p, cpu->ir);
    state_put_32(p + 2, cpu->ppc);
    p += 6;

    p = state_field(p, M68K_TAG_CYCLES, 8);
    state_put_32(p, (u32)cpu->target_cycles);
    state_put_32(p + 4, (u32)cpu->cycles_remaining);
    p += 8;

    p = state_field(p, M68K_TAG_MODEL, 4);
    state_put_32(p, (u32)cpu->model);
    p += 4;

    if (save_loop) {
        p = state_field(p, M68K_TAG_LOOP, 10);
        state_put_32(p, cpu->loop_pc);
        state_put_16(p + 4, cpu->loop_body);
        state_put_16(p + 6, cpu->loop_dbcc);
        p[8] = cpu->loop_active;
        p[9] = cpu->loop_prefetched;
        p += 10;
    }

    if (save_fault_state) {
        p = state_field(p, M68K_TAG_FAULT_STATE, 2);
        *p++ = cpu->halted;
        *p++ = cpu->fault_handler_pending;
    }
    return (size_t)(p - buffer);
}

bool m68k_deserialize(M68kCpu* cpu, const u8* buffer, size_t length) {
    if (buffer == NULL || length < 8) return false;
    if (buffer[0] != 'R' || buffer[1] != '6' || buffer[2] != '8' || buffer[3] != 'S') return false;
    if (state_get_16(buffer + 4) != M68K_STATE_VERSION) return false;

    const u8* p = buffer + 8;
    const u8* end = buffer + length;

    cpu->halted = false;
    cpu->fault_handler_pending = false;
    cpu->loop_active = false;
    cpu->loop_prefetched = false;
    while (p < end) {
        if ((size_t)(end - p) < 2) return false;
        u8 tag = p[0];
        u8 len = p[1];
        p += 2;
        if ((size_t)(end - p) < len) return false;

        switch (tag) {
            case M68K_TAG_DREGS:
                if (len != 32) return false;
                for (int i = 0; i < 8; i++) cpu->d_regs[i].l = state_get_32(p + i * 4);
                break;
            case M68K_TAG_AREGS:
                if (len != 32) return false;
                for (int i = 0; i < 8; i++) cpu->a_regs[i].l = state_get_32(p + i * 4);
                break;
            case M68K_TAG_PC:
                if (len != 4) return false;
                cpu->pc = state_get_32(p);
                break;
            case M68K_TAG_SR:
                if (len != 2) return false;
                cpu->sr = state_get_16(p);
                break;
            case M68K_TAG_USP:
                if (len != 4) return false;
                cpu->usp = state_get_32(p);
                break;
            case M68K_TAG_SSP:
                if (len != 4) return false;
                cpu->ssp = state_get_32(p);
                break;
            case M68K_TAG_VBR:
                if (len != 4) return false;
                cpu->vbr = state_get_32(p);
                break;
            case M68K_TAG_SFC:
                if (len != 4) return false;
                cpu->sfc = state_get_32(p);
                break;
            case M68K_TAG_DFC:
                if (len != 4) return false;
                cpu->dfc = state_get_32(p);
                break;
            case M68K_TAG_FLAGS:
                if (len != 4) return false;
                cpu->stopped = p[0] != 0;
                cpu->irq_level = p[1];
                cpu->nmi_pending = p[2] != 0;
                cpu->trace_pending = p[3] != 0;
                break;
            case M68K_TAG_DECODE:
                if (len != 6) return false;
                cpu->ir = state_get_16(p);
                cpu->ppc = state_get_32(p + 2);
                break;
            case M68K_TAG_CYCLES:
                if (len != 8) return false;
                cpu->target_cycles = (int)state_get_32(p);
                cpu->cycles_remaining = (int)state_get_32(p + 4);
                break;
            case M68K_TAG_MODEL: {
                if (len != 4) return false;
                u32 model = state_get_32(p);
                if (model > (u32)M68K_MODEL_68010) return false;
                cpu->model = (M68kModel)model;
                break;
            }
            case M68K_TAG_LOOP:
                if (len != 10) return false;
                cpu->loop_pc = state_get_32(p);
                cpu->loop_body = state_get_16(p + 4);
                cpu->loop_dbcc = state_get_16(p + 6);
                cpu->loop_active = p[8] != 0;
                cpu->loop_prefetched = p[9] != 0;
                break;
            case M68K_TAG_FAULT_STATE:
                if (len != 2) return false;
                cpu->halted = p[0] != 0;
                cpu->fault_handler_pending = p[1] != 0;
                break;
            default:
                break; /* unknown tags are skipped */
        }
        p += len;
    }

    /* Transient fault latches never restore as active. */
    cpu->moves_access = false;
    cpu->fault_restart = 0;
    cpu->memory_callback_state = MEMORY_CALLBACK_IDLE;
    cpu->exception_thrown = 0;
    cpu->fault_valid = false;
    cpu->fault_pc_valid = false;
    cpu->fault_bus_word_valid = false;
    cpu->operand_program_space = false;
    cpu->group0_fault = false;
    cpu->fault_trap_active = false;
    cpu->in_address_error = false;
    cpu->in_bus_error = false;

    return true;
}
