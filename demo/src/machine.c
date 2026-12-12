/**
 * @file machine.c
 * @brief Portable Rocket 68 fantasy microcomputer (R68-1) implementation.
 */
#include "machine.h"

#include <string.h>

static void r68_update_irq(R68Machine* m) {
    int level = 0;
    if ((m->timer_ctrl & 1u) && (m->timer_status & 1u)) {
        level = 4;
    } else if ((m->uart_ctrl & 1u) && (m->uart_rx_count > 0u)) {
        level = 2;
    }
    m68k_set_irq(&m->cpu, level);
}

static int r68_int_ack(M68kCpu* cpu, int level) {
    (void)cpu;
    (void)level;
    return M68K_INT_ACK_AUTOVECTOR;
}

static u32 r68_pack_rgba(u32 rgb) {
    u32 r = (rgb >> 16) & 0xFFu;
    u32 g = (rgb >> 8) & 0xFFu;
    u32 b = rgb & 0xFFu;
    return 0xFF000000u | (b << 16) | (g << 8) | r;
}

static u32 r68_xorshift32(R68Machine* m) {
    u32 x = m->rng_state;
    if (x == 0u) {
        x = 0x6D2B79F5u;
    }
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    if (!m->peeking) {
        m->rng_state = x;
    }
    return x;
}

static void r68_uart_tx_push(R68Machine* m, u8 byte) {
    if (m->uart_tx_count == R68_UART_TX_CAP) {
        m->uart_tx_head = (m->uart_tx_head + 1u) % R68_UART_TX_CAP;
        m->uart_tx_count--;
    }
    m->uart_tx[m->uart_tx_tail] = byte;
    m->uart_tx_tail = (m->uart_tx_tail + 1u) % R68_UART_TX_CAP;
    m->uart_tx_count++;
}

static u8 r68_uart_rx_pop(R68Machine* m) {
    if (m->uart_rx_count == 0u) {
        return 0u;
    }
    u8 val = m->uart_rx[m->uart_rx_head];
    if (!m->peeking) {
        m->uart_rx_head = (m->uart_rx_head + 1u) % R68_UART_RX_CAP;
        m->uart_rx_count--;
        r68_update_irq(m);
    }
    return val;
}

static void r68_reset_peripherals(R68Machine* m) {
    m->uart_tx_head = 0u;
    m->uart_tx_tail = 0u;
    m->uart_tx_count = 0u;
    m->uart_rx_head = 0u;
    m->uart_rx_tail = 0u;
    m->uart_rx_count = 0u;

    m->uart_ctrl = 0u;
    m->timer_ctrl = 0u;
    m->timer_status = 0u;
    m->keys_state = 0u;
    m->last_key = 0u;
    m->leds = 0u;
    m->rng_state = 0x6D2B79F5u;
    m->frame_count = 0u;
    m->total_cycles = 0u;
    m->slice_start_cycles = 0;
    m->in_execute = false;

    memset(m->vram, 0, sizeof(m->vram));
    r68_load_default_palette(m);
    for (u32 i = 0; i < R68_VRAM_SIZE; i++) {
        m->rgba_fb[i] = m->palette_rgba[0];
    }
    m->fb_dirty = true;
    m->palette_dirty = false;
    m68k_set_irq(&m->cpu, 0);
}

static uint64_t r68_live_cycles(const R68Machine* m) {
    uint64_t cycles = m->total_cycles;
    if (m->in_execute) {
        int delta = m68k_cycles_run((M68kCpu*)&m->cpu) - m->slice_start_cycles;
        if (delta > 0) {
            cycles += (uint64_t)(u32)delta;
        }
    }
    return cycles;
}

static u32 r68_mmio_read_long_reg(R68Machine* m, u32 addr) {
    if (addr == R68_REG_TICK_CYCLES) {
        return (u32)(r68_live_cycles(m) & 0xFFFFFFFFu);
    }
    if (addr == R68_REG_FRAME_COUNT) {
        return m->frame_count;
    }
    if (addr == R68_REG_SYS_RNG) {
        return r68_xorshift32(m);
    }
    if (addr >= R68_REG_PALETTE_BASE && addr < R68_REG_PALETTE_BASE + R68_PALETTE_SIZE) {
        u32 idx = (addr - R68_REG_PALETTE_BASE) >> 2;
        return m->palette_rgb[idx];
    }
    return 0xFFFFFFFFu;
}

static u8 r68_mmio_read8(R68Machine* m, u32 addr) {
    switch (addr) {
        case R68_REG_UART_DATA:
            return r68_uart_rx_pop(m);
        case R68_REG_UART_STATUS: {
            u8 status = 0x02u; /* TX ready */
            if (m->uart_rx_count > 0u) {
                status |= 0x01u;
            }
            return status;
        }
        case R68_REG_UART_CTRL:
            return m->uart_ctrl;
        case R68_REG_TIMER_CTRL:
            return m->timer_ctrl;
        case R68_REG_TIMER_STATUS:
            return m->timer_status;
        case R68_REG_KEYS_STATE:
            return m->keys_state;
        case R68_REG_LAST_KEY:
            return m->last_key;
        case R68_REG_SYS_LEDS:
            return m->leds;
        case R68_REG_SYS_MODEL:
            return 0x68u;
        case R68_REG_SYS_MODEL + 1u:
            return (m->cpu.model == M68K_MODEL_68010) ? 0x10u : 0x00u;
        default:
            break;
    }

    if (addr >= R68_REG_TICK_CYCLES && addr < R68_REG_TICK_CYCLES + 4u) {
        u32 val = (u32)(r68_live_cycles(m) & 0xFFFFFFFFu);
        u32 shift = (3u - (addr - R68_REG_TICK_CYCLES)) * 8u;
        return (u8)((val >> shift) & 0xFFu);
    }
    if (addr >= R68_REG_FRAME_COUNT && addr < R68_REG_FRAME_COUNT + 4u) {
        u32 shift = (3u - (addr - R68_REG_FRAME_COUNT)) * 8u;
        return (u8)((m->frame_count >> shift) & 0xFFu);
    }
    if (addr >= R68_REG_SYS_RNG && addr < R68_REG_SYS_RNG + 4u) {
        u32 val = r68_xorshift32(m);
        u32 shift = (3u - (addr - R68_REG_SYS_RNG)) * 8u;
        return (u8)((val >> shift) & 0xFFu);
    }
    if (addr >= R68_REG_PALETTE_BASE && addr < R68_REG_PALETTE_BASE + R68_PALETTE_SIZE) {
        u32 off = addr - R68_REG_PALETTE_BASE;
        u32 idx = off >> 2;
        u32 shift = (3u - (off & 3u)) * 8u;
        return (u8)((m->palette_rgb[idx] >> shift) & 0xFFu);
    }
    return 0xFFu;
}

static void r68_mmio_write8(R68Machine* m, u32 addr, u8 val) {
    switch (addr) {
        case R68_REG_UART_DATA:
            r68_uart_tx_push(m, val);
            return;
        case R68_REG_UART_CTRL:
            m->uart_ctrl = val & 0x01u;
            r68_update_irq(m);
            return;
        case R68_REG_TIMER_CTRL:
            m->timer_ctrl = val & 0x01u;
            r68_update_irq(m);
            return;
        case R68_REG_TIMER_STATUS:
            m->timer_status &= (u8)~0x01u;
            r68_update_irq(m);
            return;
        case R68_REG_SYS_LEDS:
            m->leds = val;
            return;
        default:
            break;
    }

    if (addr >= R68_REG_PALETTE_BASE && addr < R68_REG_PALETTE_BASE + R68_PALETTE_SIZE) {
        u32 off = addr - R68_REG_PALETTE_BASE;
        u32 idx = off >> 2;
        u32 shift = (3u - (off & 3u)) * 8u;
        u32 mask = ~(0xFFu << shift);
        m->palette_rgb[idx] = (m->palette_rgb[idx] & mask) | ((u32)val << shift);
        m->palette_rgba[idx] = r68_pack_rgba(m->palette_rgb[idx]);
        m->palette_dirty = true;
    }
}

static u8 r68_bus_read8(M68kCpu* cpu, u32 address) {
    R68Machine* m = (R68Machine*)cpu->memory;
    u32 addr = address & 0x00FFFFFFu;

    if (addr < R68_RAM_SIZE) {
        return m->ram[addr];
    }
    if (addr >= R68_VRAM_BASE && addr < R68_VRAM_BASE + R68_VRAM_SIZE) {
        return m->vram[addr - R68_VRAM_BASE];
    }
    if (addr >= R68_MMIO_BASE && addr < R68_REG_PALETTE_BASE + R68_PALETTE_SIZE) {
        return r68_mmio_read8(m, addr);
    }
    return 0xFFu;
}

static u16 r68_bus_read16(M68kCpu* cpu, u32 address) {
    R68Machine* m = (R68Machine*)cpu->memory;
    u32 addr = address & 0x00FFFFFFu;

    if (addr + 1u < R68_RAM_SIZE) {
        return (u16)(((u16)m->ram[addr] << 8) | m->ram[addr + 1u]);
    }
    if (addr >= R68_VRAM_BASE && addr + 1u < R68_VRAM_BASE + R68_VRAM_SIZE) {
        u32 off = addr - R68_VRAM_BASE;
        return (u16)(((u16)m->vram[off] << 8) | m->vram[off + 1u]);
    }
    if (addr == R68_REG_SYS_MODEL) {
        return (m->cpu.model == M68K_MODEL_68010) ? 0x6810u : 0x6800u;
    }
    return (u16)(((u16)r68_bus_read8(cpu, addr) << 8) | r68_bus_read8(cpu, addr + 1u));
}

static u32 r68_bus_read32(M68kCpu* cpu, u32 address) {
    R68Machine* m = (R68Machine*)cpu->memory;
    u32 addr = address & 0x00FFFFFFu;

    if (addr + 3u < R68_RAM_SIZE) {
        return ((u32)m->ram[addr] << 24) | ((u32)m->ram[addr + 1u] << 16) |
               ((u32)m->ram[addr + 2u] << 8) | (u32)m->ram[addr + 3u];
    }
    if (addr >= R68_VRAM_BASE && addr + 3u < R68_VRAM_BASE + R68_VRAM_SIZE) {
        u32 off = addr - R68_VRAM_BASE;
        return ((u32)m->vram[off] << 24) | ((u32)m->vram[off + 1u] << 16) |
               ((u32)m->vram[off + 2u] << 8) | (u32)m->vram[off + 3u];
    }
    if ((addr & 3u) == 0u &&
        (addr == R68_REG_TICK_CYCLES || addr == R68_REG_FRAME_COUNT || addr == R68_REG_SYS_RNG ||
         (addr >= R68_REG_PALETTE_BASE && addr + 3u < R68_REG_PALETTE_BASE + R68_PALETTE_SIZE))) {
        return r68_mmio_read_long_reg(m, addr);
    }
    return ((u32)r68_bus_read16(cpu, addr) << 16) | (u32)r68_bus_read16(cpu, addr + 2u);
}

static void r68_bus_write8(M68kCpu* cpu, u32 address, u8 value) {
    R68Machine* m = (R68Machine*)cpu->memory;
    u32 addr = address & 0x00FFFFFFu;

    if (addr < R68_RAM_SIZE) {
        m->ram[addr] = value;
        return;
    }
    if (addr >= R68_VRAM_BASE && addr < R68_VRAM_BASE + R68_VRAM_SIZE) {
        u32 off = addr - R68_VRAM_BASE;
        m->vram[off] = value;
        m->rgba_fb[off] = m->palette_rgba[value];
        m->fb_dirty = true;
        return;
    }
    if (addr >= R68_MMIO_BASE && addr < R68_REG_PALETTE_BASE + R68_PALETTE_SIZE) {
        r68_mmio_write8(m, addr, value);
    }
}

static void r68_bus_write16(M68kCpu* cpu, u32 address, u16 value) {
    R68Machine* m = (R68Machine*)cpu->memory;
    u32 addr = address & 0x00FFFFFFu;

    if (addr + 1u < R68_RAM_SIZE) {
        m->ram[addr] = (u8)(value >> 8);
        m->ram[addr + 1u] = (u8)(value & 0xFFu);
        return;
    }
    if (addr >= R68_VRAM_BASE && addr + 1u < R68_VRAM_BASE + R68_VRAM_SIZE) {
        u32 off = addr - R68_VRAM_BASE;
        u8 hi = (u8)(value >> 8);
        u8 lo = (u8)(value & 0xFFu);
        m->vram[off] = hi;
        m->vram[off + 1u] = lo;
        m->rgba_fb[off] = m->palette_rgba[hi];
        m->rgba_fb[off + 1u] = m->palette_rgba[lo];
        m->fb_dirty = true;
        return;
    }
    r68_bus_write8(cpu, addr, (u8)(value >> 8));
    r68_bus_write8(cpu, addr + 1u, (u8)(value & 0xFFu));
}

static void r68_bus_write32(M68kCpu* cpu, u32 address, u32 value) {
    R68Machine* m = (R68Machine*)cpu->memory;
    u32 addr = address & 0x00FFFFFFu;

    if (addr + 3u < R68_RAM_SIZE) {
        m->ram[addr] = (u8)(value >> 24);
        m->ram[addr + 1u] = (u8)(value >> 16);
        m->ram[addr + 2u] = (u8)(value >> 8);
        m->ram[addr + 3u] = (u8)(value & 0xFFu);
        return;
    }
    if (addr >= R68_VRAM_BASE && addr + 3u < R68_VRAM_BASE + R68_VRAM_SIZE) {
        u32 off = addr - R68_VRAM_BASE;
        u8 b0 = (u8)(value >> 24);
        u8 b1 = (u8)(value >> 16);
        u8 b2 = (u8)(value >> 8);
        u8 b3 = (u8)(value & 0xFFu);
        m->vram[off] = b0;
        m->vram[off + 1u] = b1;
        m->vram[off + 2u] = b2;
        m->vram[off + 3u] = b3;
        m->rgba_fb[off] = m->palette_rgba[b0];
        m->rgba_fb[off + 1u] = m->palette_rgba[b1];
        m->rgba_fb[off + 2u] = m->palette_rgba[b2];
        m->rgba_fb[off + 3u] = m->palette_rgba[b3];
        m->fb_dirty = true;
        return;
    }
    if ((addr & 3u) == 0u && addr >= R68_REG_PALETTE_BASE &&
        addr + 3u < R68_REG_PALETTE_BASE + R68_PALETTE_SIZE) {
        u32 idx = (addr - R68_REG_PALETTE_BASE) >> 2;
        m->palette_rgb[idx] = value;
        m->palette_rgba[idx] = r68_pack_rgba(value);
        m->palette_dirty = true;
        return;
    }
    r68_bus_write16(cpu, addr, (u16)(value >> 16));
    r68_bus_write16(cpu, addr + 2u, (u16)(value & 0xFFFFu));
}

void r68_load_default_palette(R68Machine* m) {
    static const u32 ega16[16] = {
        0x000000u, 0x0B1538u, 0x1E8C45u, 0x1EA5B8u, 0xC82829u, 0x9C3FB8u, 0xD9822Bu, 0xB8C0CCu,
        0x3C4252u, 0x3A7BFFu, 0x4CE86Cu, 0x4CE8FFu, 0xFF5555u, 0xEE72FFu, 0xFFD23Fu, 0xFFFFFFu,
    };

    for (u32 i = 0; i < 16u; i++) {
        m->palette_rgb[i] = ega16[i];
        m->palette_rgba[i] = r68_pack_rgba(ega16[i]);
    }

    /* 216-color smooth HSV rainbow ramp for Plasma and Mandelbrot. */
    for (u32 i = 0; i < 216u; i++) {
        u32 idx = 16u + i;
        u32 sector = (i * 6u) / 216u;
        u32 rem = ((i * 6u) % 216u) * 255u / 215u;
        u32 r = 0u;
        u32 g = 0u;
        u32 b = 0u;
        switch (sector % 6u) {
            case 0:
                r = 255u;
                g = rem;
                b = 32u;
                break;
            case 1:
                r = 255u - rem;
                g = 255u;
                b = 48u;
                break;
            case 2:
                r = 32u;
                g = 255u;
                b = rem;
                break;
            case 3:
                r = 32u;
                g = 255u - rem;
                b = 255u;
                break;
            case 4:
                r = rem;
                g = 48u;
                b = 255u;
                break;
            default:
                r = 255u;
                g = 32u;
                b = 255u - rem;
                break;
        }
        u32 rgb = (r << 16) | (g << 8) | b;
        m->palette_rgb[idx] = rgb;
        m->palette_rgba[idx] = r68_pack_rgba(rgb);
    }

    /* 24-step grayscale ramp at 232..255. */
    for (u32 i = 0; i < 24u; i++) {
        u32 idx = 232u + i;
        u32 v = (i * 255u) / 23u;
        u32 rgb = (v << 16) | (v << 8) | v;
        m->palette_rgb[idx] = rgb;
        m->palette_rgba[idx] = r68_pack_rgba(rgb);
    }

    m->palette_dirty = true;
}

void r68_sync_framebuffer(R68Machine* m) {
    if (!m->palette_dirty) {
        return;
    }
    for (u32 i = 0; i < R68_VRAM_SIZE; i++) {
        m->rgba_fb[i] = m->palette_rgba[m->vram[i]];
    }
    m->palette_dirty = false;
    m->fb_dirty = true;
}

void r68_machine_init(R68Machine* m, M68kModel model) {
    memset(m, 0, sizeof(*m));
    m68k_init(&m->cpu, (u8*)m, (u32)sizeof(*m));
    m68k_set_model(&m->cpu, model);

    m68k_set_read8_callback(&m->cpu, r68_bus_read8);
    m68k_set_read16_callback(&m->cpu, r68_bus_read16);
    m68k_set_read32_callback(&m->cpu, r68_bus_read32);
    m68k_set_write8_callback(&m->cpu, r68_bus_write8);
    m68k_set_write16_callback(&m->cpu, r68_bus_write16);
    m68k_set_write32_callback(&m->cpu, r68_bus_write32);
    m68k_set_int_ack_callback(&m->cpu, r68_int_ack);

    r68_reset_peripherals(m);
}

void r68_machine_reset(R68Machine* m) {
    M68kModel model = m->cpu.model;
    r68_reset_peripherals(m);
    m68k_set_model(&m->cpu, model);
    m68k_reset(&m->cpu);
}

void r68_machine_set_model(R68Machine* m, M68kModel model) {
    m68k_set_model(&m->cpu, model);
}

u32 r68_machine_run_frame(R68Machine* m, u32 cycles_budget) {
    if (cycles_budget == 0u) {
        return 0u;
    }

    m->slice_start_cycles = m68k_cycles_run(&m->cpu);
    m->in_execute = true;
    int used = m68k_execute(&m->cpu, (int)cycles_budget);
    m->in_execute = false;
    if (used > 0) {
        m->total_cycles += (uint64_t)(u32)used;
    }

    m->frame_count++;
    m->timer_status |= 0x01u;
    r68_update_irq(m);
    r68_sync_framebuffer(m);
    return (used > 0) ? (u32)used : 0u;
}

int r68_machine_step(R68Machine* m) {
    m->slice_start_cycles = m68k_cycles_run(&m->cpu);
    m->in_execute = true;
    int used = m68k_execute(&m->cpu, 1);
    m->in_execute = false;
    if (used > 0) {
        m->total_cycles += (uint64_t)(u32)used;
    }
    r68_sync_framebuffer(m);
    return used;
}

void r68_uart_rx_push(R68Machine* m, u8 byte) {
    if (m->uart_rx_count == R68_UART_RX_CAP) {
        m->uart_rx_head = (m->uart_rx_head + 1u) % R68_UART_RX_CAP;
        m->uart_rx_count--;
    }
    m->uart_rx[m->uart_rx_tail] = byte;
    m->uart_rx_tail = (m->uart_rx_tail + 1u) % R68_UART_RX_CAP;
    m->uart_rx_count++;
    r68_update_irq(m);
}

u32 r68_uart_tx_read(R68Machine* m, u8* out, u32 max_len) {
    u32 n = 0u;
    while (n < max_len && m->uart_tx_count > 0u) {
        out[n++] = m->uart_tx[m->uart_tx_head];
        m->uart_tx_head = (m->uart_tx_head + 1u) % R68_UART_TX_CAP;
        m->uart_tx_count--;
    }
    return n;
}

u8 r68_peek8(R68Machine* m, u32 addr) {
    m->peeking = true;
    u8 val = r68_bus_read8(&m->cpu, addr);
    m->peeking = false;
    return val;
}

int r68_disasm(R68Machine* m, u32 pc, char* buf, int buf_size) {
    if (!buf || buf_size <= 0) {
        return 0;
    }
    m->peeking = true;
    int used = m68k_disasm(&m->cpu, pc, buf, buf_size);
    m->peeking = false;
    return used;
}

static void r68_write_guest_byte(R68Machine* m, u32 addr, u8 val) {
    addr &= 0x00FFFFFFu;
    if (addr < R68_RAM_SIZE) {
        m->ram[addr] = val;
    } else if (addr >= R68_VRAM_BASE && addr < R68_VRAM_BASE + R68_VRAM_SIZE) {
        u32 off = addr - R68_VRAM_BASE;
        m->vram[off] = val;
        m->rgba_fb[off] = m->palette_rgba[val];
        m->fb_dirty = true;
    }
}

u32 r68_load_bin_buf(R68Machine* m, const u8* data, u32 len, u32 dst_addr, bool auto_reset) {
    if (!data || len == 0u) {
        return 0u;
    }

    u32 base = dst_addr & 0x00FFFFFFu;
    u32 written = 0u;

    if (base < R68_RAM_SIZE) {
        u32 avail = R68_RAM_SIZE - base;
        written = (len < avail) ? len : avail;
        memcpy(&m->ram[base], data, written);
    } else if (base >= R68_VRAM_BASE && base < R68_VRAM_BASE + R68_VRAM_SIZE) {
        u32 off = base - R68_VRAM_BASE;
        u32 avail = R68_VRAM_SIZE - off;
        written = (len < avail) ? len : avail;
        for (u32 i = 0; i < written; i++) {
            m->vram[off + i] = data[i];
            m->rgba_fb[off + i] = m->palette_rgba[data[i]];
        }
        m->fb_dirty = true;
    }

    if (auto_reset && written > 0u) {
        if (base == 0u) {
            r68_machine_reset(m);
        } else {
            M68kModel model = m->cpu.model;
            r68_reset_peripherals(m);
            m68k_set_model(&m->cpu, model);
            m->cpu.stopped = false;
            m->cpu.halted = false;
            m68k_set_sr(&m->cpu, 0x2000u);
            m68k_set_ar(&m->cpu, 7, 0x03F000u);
            m68k_set_pc(&m->cpu, base);
        }
    }
    return written;
}

static int r68_hex_nibble(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return -1;
}

static bool r68_hex_byte(const char* p, u8* out) {
    int hi = r68_hex_nibble(p[0]);
    int lo = r68_hex_nibble(p[1]);
    if (hi < 0 || lo < 0) {
        return false;
    }
    *out = (u8)((hi << 4) | lo);
    return true;
}

u32 r68_load_srec_buf(R68Machine* m, const u8* data, u32 len) {
    if (!data || len == 0u) {
        return 0u;
    }

    u32 total_bytes = 0u;
    bool wrote_vectors = false;
    bool has_start = false;
    u32 start_addr = 0u;
    u32 first_data_addr = 0u;
    bool has_first_data = false;

    u32 pos = 0u;
    while (pos < len) {
        while (pos < len && (data[pos] == '\r' || data[pos] == '\n' || data[pos] == ' ' || data[pos] == '\t')) {
            pos++;
        }
        if (pos >= len) {
            break;
        }

        u32 line_start = pos;
        while (pos < len && data[pos] != '\r' && data[pos] != '\n') {
            pos++;
        }
        u32 line_len = pos - line_start;
        while (line_len > 0u && (data[line_start + line_len - 1u] == ' ' || data[line_start + line_len - 1u] == '\t')) {
            line_len--;
        }
        if (line_len < 4u || data[line_start] != 'S') {
            continue;
        }

        const char* line = (const char*)&data[line_start];
        char rtype = line[1];
        u8 byte_count = 0u;
        if (!r68_hex_byte(&line[2], &byte_count) || byte_count < 3u) {
            continue;
        }
        if (line_len < 4u + (u32)byte_count * 2u) {
            continue;
        }

        u8 raw[260];
        u32 sum = byte_count;
        bool bad = false;
        for (u32 i = 0u; i < byte_count; i++) {
            if (!r68_hex_byte(&line[4u + i * 2u], &raw[i])) {
                bad = true;
                break;
            }
            if (i + 1u < byte_count) {
                sum += raw[i];
            }
        }
        if (bad) {
            continue;
        }

        u8 expected_chk = (u8)(~sum & 0xFFu);
        if (raw[byte_count - 1u] != expected_chk) {
            continue;
        }

        u32 addr_bytes = 0u;
        bool is_data = false;
        bool is_start = false;
        switch (rtype) {
            case '0':
                continue;
            case '1':
                addr_bytes = 2u;
                is_data = true;
                break;
            case '2':
                addr_bytes = 3u;
                is_data = true;
                break;
            case '3':
                addr_bytes = 4u;
                is_data = true;
                break;
            case '5':
            case '6':
                continue;
            case '7':
                addr_bytes = 4u;
                is_start = true;
                break;
            case '8':
                addr_bytes = 3u;
                is_start = true;
                break;
            case '9':
                addr_bytes = 2u;
                is_start = true;
                break;
            default:
                continue;
        }

        if ((u32)byte_count < addr_bytes + 1u) {
            continue;
        }

        u32 addr = 0u;
        for (u32 i = 0u; i < addr_bytes; i++) {
            addr = (addr << 8) | raw[i];
        }

        if (is_data) {
            u32 data_len = (u32)byte_count - addr_bytes - 1u;
            if (!has_first_data && data_len > 0u) {
                first_data_addr = addr;
                has_first_data = true;
            }
            for (u32 i = 0u; i < data_len; i++) {
                u32 dst = (addr + i) & 0x00FFFFFFu;
                if (dst < 8u) {
                    wrote_vectors = true;
                }
                r68_write_guest_byte(m, dst, raw[addr_bytes + i]);
                total_bytes++;
            }
        } else if (is_start) {
            start_addr = addr & 0x00FFFFFFu;
            has_start = true;
        }
    }

    if (total_bytes == 0u) {
        return 0u;
    }

    if (wrote_vectors && !has_start) {
        r68_machine_reset(m);
    } else {
        M68kModel model = m->cpu.model;
        r68_reset_peripherals(m);
        m68k_set_model(&m->cpu, model);
        m->cpu.stopped = false;
        m->cpu.halted = false;
        m68k_set_sr(&m->cpu, 0x2000u);
        m68k_set_ar(&m->cpu, 7, 0x03F000u);
        m68k_set_pc(&m->cpu, has_start ? start_addr : first_data_addr);
    }

    return total_bytes;
}
