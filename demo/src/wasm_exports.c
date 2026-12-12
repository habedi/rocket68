/**
 * @file wasm_exports.c
 * @brief WebAssembly export bridge for the Rocket 68 Computer demo.
 */
#include "machine.h"

#include <string.h>

#ifdef __wasm__
#define R68_EXPORT(name) __attribute__((export_name(#name)))
#else
#define R68_EXPORT(name)
#endif

static R68Machine g_machine;
static u8 g_scratch[512u * 1024u];
static u8 g_tx_buf[R68_UART_TX_CAP];
static char g_disasm_buf[128];

R68_EXPORT(r68_init)
void r68_init(u32 model) {
    M68kModel m = (model == 68010u || model == 1u) ? M68K_MODEL_68010 : M68K_MODEL_68000;
    r68_machine_init(&g_machine, m);
}

R68_EXPORT(r68_reset)
void r68_reset(void) {
    r68_machine_reset(&g_machine);
}

R68_EXPORT(r68_set_model)
void r68_set_model(u32 model) {
    M68kModel m = (model == 68010u || model == 1u) ? M68K_MODEL_68010 : M68K_MODEL_68000;
    r68_machine_set_model(&g_machine, m);
}

R68_EXPORT(r68_get_model)
u32 r68_get_model(void) {
    return (g_machine.cpu.model == M68K_MODEL_68010) ? 68010u : 68000u;
}

R68_EXPORT(r68_run_frame)
u32 r68_run_frame(u32 cycles_budget) {
    return r68_machine_run_frame(&g_machine, cycles_budget);
}

R68_EXPORT(r68_step)
u32 r68_step(void) {
    int used = r68_machine_step(&g_machine);
    return (used > 0) ? (u32)used : 0u;
}

R68_EXPORT(r68_get_ram_ptr)
u32 r68_get_ram_ptr(void) {
    return (u32)(uintptr_t)g_machine.ram;
}

R68_EXPORT(r68_get_ram_size)
u32 r68_get_ram_size(void) {
    return R68_RAM_SIZE;
}

R68_EXPORT(r68_get_vram_ptr)
u32 r68_get_vram_ptr(void) {
    return (u32)(uintptr_t)g_machine.vram;
}

R68_EXPORT(r68_get_rgba_fb_ptr)
u32 r68_get_rgba_fb_ptr(void) {
    return (u32)(uintptr_t)g_machine.rgba_fb;
}

R68_EXPORT(r68_get_scratch_ptr)
u32 r68_get_scratch_ptr(void) {
    return (u32)(uintptr_t)g_scratch;
}

R68_EXPORT(r68_get_scratch_size)
u32 r68_get_scratch_size(void) {
    return (u32)sizeof(g_scratch);
}

R68_EXPORT(r68_load_bin)
u32 r68_load_bin(u32 dst_addr, u32 len, u32 auto_reset) {
    if (len > (u32)sizeof(g_scratch)) {
        len = (u32)sizeof(g_scratch);
    }
    return r68_load_bin_buf(&g_machine, g_scratch, len, dst_addr, auto_reset != 0u);
}

R68_EXPORT(r68_load_srec)
u32 r68_load_srec(u32 len) {
    if (len > (u32)sizeof(g_scratch)) {
        len = (u32)sizeof(g_scratch);
    }
    return r68_load_srec_buf(&g_machine, g_scratch, len);
}

R68_EXPORT(r68_uart_rx_push)
void r68_uart_rx_push_byte(u32 byte) {
    r68_uart_rx_push(&g_machine, (u8)(byte & 0xFFu));
}

R68_EXPORT(r68_uart_tx_count)
u32 r68_uart_tx_count(void) {
    return g_machine.uart_tx_count;
}

R68_EXPORT(r68_uart_tx_read)
u32 r68_uart_tx_read_buf(u32 max_len) {
    if (max_len > (u32)sizeof(g_tx_buf)) {
        max_len = (u32)sizeof(g_tx_buf);
    }
    return r68_uart_tx_read(&g_machine, g_tx_buf, max_len);
}

R68_EXPORT(r68_get_tx_buf_ptr)
u32 r68_get_tx_buf_ptr(void) {
    return (u32)(uintptr_t)g_tx_buf;
}

R68_EXPORT(r68_set_keys)
void r68_set_keys(u32 mask) {
    g_machine.keys_state = (u8)(mask & 0xFFu);
}

R68_EXPORT(r68_set_last_key)
void r68_set_last_key(u32 ascii) {
    g_machine.last_key = (u8)(ascii & 0xFFu);
}

R68_EXPORT(r68_get_leds)
u32 r68_get_leds(void) {
    return g_machine.leds;
}

R68_EXPORT(r68_get_frame_count)
u32 r68_get_frame_count(void) {
    return g_machine.frame_count;
}

R68_EXPORT(r68_fb_consume_dirty)
u32 r68_fb_consume_dirty(void) {
    if (!g_machine.fb_dirty) {
        return 0u;
    }
    g_machine.fb_dirty = false;
    return 1u;
}

R68_EXPORT(r68_get_dreg)
u32 r68_get_dreg(u32 idx) {
    if (idx >= 8u) {
        return 0u;
    }
    return m68k_get_dr(&g_machine.cpu, (int)idx);
}

R68_EXPORT(r68_get_areg)
u32 r68_get_areg(u32 idx) {
    if (idx >= 8u) {
        return 0u;
    }
    return m68k_get_ar(&g_machine.cpu, (int)idx);
}

R68_EXPORT(r68_get_pc)
u32 r68_get_pc(void) {
    return m68k_get_pc(&g_machine.cpu);
}

R68_EXPORT(r68_get_sr)
u32 r68_get_sr(void) {
    return g_machine.cpu.sr;
}

R68_EXPORT(r68_get_usp)
u32 r68_get_usp(void) {
    return (g_machine.cpu.sr & M68K_SR_S) ? g_machine.cpu.usp : g_machine.cpu.a_regs[7].l;
}

R68_EXPORT(r68_get_ssp)
u32 r68_get_ssp(void) {
    return (g_machine.cpu.sr & M68K_SR_S) ? g_machine.cpu.a_regs[7].l : g_machine.cpu.ssp;
}

R68_EXPORT(r68_get_vbr)
u32 r68_get_vbr(void) {
    return g_machine.cpu.vbr;
}

R68_EXPORT(r68_get_cycles_lo)
u32 r68_get_cycles_lo(void) {
    return (u32)(g_machine.total_cycles & 0xFFFFFFFFu);
}

R68_EXPORT(r68_get_cycles_hi)
u32 r68_get_cycles_hi(void) {
    return (u32)((g_machine.total_cycles >> 32) & 0xFFFFFFFFu);
}

R68_EXPORT(r68_get_status_flags)
u32 r68_get_status_flags(void) {
    u32 flags = 0u;
    if (g_machine.cpu.stopped) {
        flags |= 1u << 0;
    }
    if (g_machine.cpu.halted) {
        flags |= 1u << 1;
    }
    return flags;
}

R68_EXPORT(r68_peek8)
u32 r68_wasm_peek8(u32 addr) {
    return r68_peek8(&g_machine, addr);
}

R68_EXPORT(r68_disasm_at)
u32 r68_disasm_at(u32 pc) {
    memset(g_disasm_buf, 0, sizeof(g_disasm_buf));
    int used = r68_disasm(&g_machine, pc, g_disasm_buf, (int)sizeof(g_disasm_buf));
    return (used > 0) ? (u32)used : 0u;
}

R68_EXPORT(r68_get_disasm_ptr)
u32 r68_get_disasm_ptr(void) {
    return (u32)(uintptr_t)g_disasm_buf;
}
