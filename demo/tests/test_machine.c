/**
 * @file test_machine.c
 * @brief Native C unit and ROM tests for the Rocket 68 Computer (R68-1).
 */
#include "machine.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void load_rom_or_fail(R68Machine* m, const char* path) {
    FILE* f = fopen(path, "rb");
    assert(f != NULL);
    u8 buf[64 * 1024];
    size_t n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    assert(n > 0);
    u32 loaded = r68_load_bin_buf(m, buf, (u32)n, 0x000000u, true);
    assert(loaded == (u32)n);
}

static void drain_uart(R68Machine* m, char* out, size_t cap) {
    u8 tmp[512];
    size_t pos = 0;
    while (m->uart_tx_count > 0 && pos + 1 < cap) {
        u32 got = r68_uart_tx_read(m, tmp, (u32)((cap - 1 - pos < sizeof(tmp)) ? (cap - 1 - pos) : sizeof(tmp)));
        if (got == 0) {
            break;
        }
        memcpy(out + pos, tmp, got);
        pos += got;
    }
    out[pos] = '\0';
}

static void test_memory_map_and_mmio(void) {
    R68Machine m;
    r68_machine_init(&m, M68K_MODEL_68000);

    /* RAM read/write big-endian */
    m68k_write_32(&m.cpu, 0x001000u, 0x12345678u);
    assert(r68_peek8(&m, 0x001000u) == 0x12u);
    assert(r68_peek8(&m, 0x001003u) == 0x78u);

    /* VRAM write updates rgba_fb */
    m68k_write_8(&m.cpu, R68_VRAM_BASE + 5u, 14u);
    assert(m.vram[5] == 14u);
    assert(m.rgba_fb[5] == m.palette_rgba[14]);
    assert(m.fb_dirty);

    /* Palette update + sync */
    m68k_write_32(&m.cpu, R68_REG_PALETTE_BASE + 14u * 4u, 0x00112233u);
    assert(m.palette_dirty);
    r68_sync_framebuffer(&m);
    assert(!m.palette_dirty);
    assert(m.rgba_fb[5] == 0xFF332211u);

    /* SYS_MODEL 68000 vs 68010 */
    assert(m68k_read_16(&m.cpu, R68_REG_SYS_MODEL) == 0x6800u);
    r68_machine_set_model(&m, M68K_MODEL_68010);
    assert(m68k_read_16(&m.cpu, R68_REG_SYS_MODEL) == 0x6810u);

    /* SYS_RNG advances on CPU read, not on peek */
    u32 rng_before = m.rng_state;
    (void)r68_peek8(&m, R68_REG_SYS_RNG);
    assert(m.rng_state == rng_before);
    u32 rng1 = m68k_read_32(&m.cpu, R68_REG_SYS_RNG);
    u32 rng2 = m68k_read_32(&m.cpu, R68_REG_SYS_RNG);
    assert(rng1 != rng2);

    /* UART RX/TX and Level 2 IRQ */
    m68k_write_8(&m.cpu, R68_REG_UART_CTRL, 1u);
    assert(m.cpu.irq_level == 0);
    r68_uart_rx_push(&m, 'A');
    assert(m.cpu.irq_level == 2);
    assert(m68k_read_8(&m.cpu, R68_REG_UART_STATUS) == 0x03u);
    assert(r68_peek8(&m, R68_REG_UART_DATA) == 'A');
    assert(m.uart_rx_count == 1u);
    assert(m68k_read_8(&m.cpu, R68_REG_UART_DATA) == 'A');
    assert(m.uart_rx_count == 0u);
    assert(m.cpu.irq_level == 0);

    /* LEDs */
    m68k_write_8(&m.cpu, R68_REG_SYS_LEDS, 0xA5u);
    assert(m.leds == 0xA5u);
}

static void test_srec_loader(void) {
    R68Machine m;
    r68_machine_init(&m, M68K_MODEL_68000);

    /* S1 record at 0x1000: NOP (4E71), STOP #$2700 (4E72 2700) -> 6 bytes, count=9, addr=1000 */
    /* sum = 0x09 + 0x10 + 0x00 + 0x4E + 0x71 + 0x4E + 0x72 + 0x27 + 0x00 = 0x1BF -> ~0xBF = 0x40 */
    const char* valid_srec =
        "S0030000FC\r\n"
        "S10910004E714E72270040\r\n"
        "S9031000EC\r\n";
    u32 n = r68_load_srec_buf(&m, (const u8*)valid_srec, (u32)strlen(valid_srec));
    assert(n == 6u);
    assert(m.cpu.pc == 0x1000u);
    assert(m.ram[0x1000] == 0x4Eu && m.ram[0x1001] == 0x71u);

    /* Bad checksum must be skipped */
    const char* bad_srec = "S10910004E714E722700FF\r\n";
    assert(r68_load_srec_buf(&m, (const u8*)bad_srec, (u32)strlen(bad_srec)) == 0u);
}

static void test_roms_execution(void) {
    R68Machine m;
    char uart_buf[4096];

    /* 1. Plasma ROM */
    r68_machine_init(&m, M68K_MODEL_68000);
    load_rom_or_fail(&m, "site/demo/roms/plasma.bin");
    for (int f = 0; f < 10; f++) {
        r68_machine_run_frame(&m, 8000000u / 60u);
    }
    drain_uart(&m, uart_buf, sizeof(uart_buf));
    assert(strstr(uart_buf, "Plasma Demo") != NULL);
    assert(!m.cpu.halted);
    assert(m.leds != 0u);

    /* 2. Monitor ROM */
    r68_machine_init(&m, M68K_MODEL_68000);
    load_rom_or_fail(&m, "site/demo/roms/monitor.bin");
    r68_machine_run_frame(&m, 8000000u / 60u);
    const char* cmds = "leds 55\rinfo\r";
    for (size_t i = 0; cmds[i] != '\0'; i++) {
        r68_uart_rx_push(&m, (u8)cmds[i]);
    }
    for (int f = 0; f < 5; f++) {
        r68_machine_run_frame(&m, 8000000u / 60u);
    }
    drain_uart(&m, uart_buf, sizeof(uart_buf));
    assert(strstr(uart_buf, "Rocket 68 Monitor") != NULL);
    assert(strstr(uart_buf, "MC68000") != NULL);
    assert(m.leds == 0x55u);

    /* 3. Mandelbrot ROM */
    r68_machine_init(&m, M68K_MODEL_68000);
    load_rom_or_fail(&m, "site/demo/roms/mandelbrot.bin");
    for (int f = 0; f < 240; f++) {
        r68_machine_run_frame(&m, 16000000u / 60u);
    }
    drain_uart(&m, uart_buf, sizeof(uart_buf));
    assert(strstr(uart_buf, "Render complete") != NULL);
    assert(!m.cpu.halted);

    /* 4. Snake ROM */
    r68_machine_init(&m, M68K_MODEL_68000);
    load_rom_or_fail(&m, "site/demo/roms/snake.bin");
    for (int f = 0; f < 10; f++) {
        r68_machine_run_frame(&m, 8000000u / 60u);
    }
    drain_uart(&m, uart_buf, sizeof(uart_buf));
    assert(strstr(uart_buf, "Rocket 68 Snake") != NULL);
    assert(!m.cpu.halted);
}

int main(void) {
    test_memory_map_and_mmio();
    test_srec_loader();
    test_roms_execution();
    printf("All R68-1 native machine tests passed.\n");
    return 0;
}
