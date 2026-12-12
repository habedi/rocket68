/**
 * @file machine.h
 * @brief Portable Rocket 68 fantasy microcomputer (R68-1) hardware definition.
 */
#ifndef R68_MACHINE_H
#define R68_MACHINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "rocket68.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Main RAM base address. */
#define R68_RAM_BASE 0x000000u
/** @brief Main RAM size in bytes (256 KB). */
#define R68_RAM_SIZE (256u * 1024u)

/** @brief Framebuffer width in pixels. */
#define R68_FB_WIDTH 256u
/** @brief Framebuffer height in pixels. */
#define R68_FB_HEIGHT 192u
/** @brief Indexed VRAM base address. */
#define R68_VRAM_BASE 0x080000u
/** @brief Indexed VRAM size in bytes (48 KB). */
#define R68_VRAM_SIZE (R68_FB_WIDTH * R68_FB_HEIGHT)

/** @brief Memory-mapped I/O base address. */
#define R68_MMIO_BASE 0x0F0000u

/** @brief UART data register (R/W byte). */
#define R68_REG_UART_DATA 0x0F0000u
/** @brief UART status register (R byte: bit 0 RX ready, bit 1 TX ready). */
#define R68_REG_UART_STATUS 0x0F0002u
/** @brief UART control register (R/W byte: bit 0 RX Level 2 IRQ enable). */
#define R68_REG_UART_CTRL 0x0F0004u

/** @brief Cycle counter register (R long, big-endian). */
#define R68_REG_TICK_CYCLES 0x0F0010u
/** @brief Frame counter register (R long, big-endian). */
#define R68_REG_FRAME_COUNT 0x0F0014u
/** @brief Timer control register (R/W byte: bit 0 VBlank Level 4 IRQ enable). */
#define R68_REG_TIMER_CTRL 0x0F0018u
/** @brief Timer status register (R/W byte: bit 0 VBlank pending, write clears). */
#define R68_REG_TIMER_STATUS 0x0F001Au

/** @brief Directional and action key bitmask (R byte). */
#define R68_REG_KEYS_STATE 0x0F0020u
/** @brief Most recent ASCII key pressed (R byte). */
#define R68_REG_LAST_KEY 0x0F0022u

/** @brief Front-panel 8-LED output register (R/W byte). */
#define R68_REG_SYS_LEDS 0x0F0030u
/** @brief Active CPU model identifier (R word: 0x6800 or 0x6810). */
#define R68_REG_SYS_MODEL 0x0F0032u
/** @brief Xorshift32 PRNG output register (R long). */
#define R68_REG_SYS_RNG 0x0F0034u

/** @brief 256-entry RGB palette base address (0x0F0100..0x0F04FF). */
#define R68_REG_PALETTE_BASE 0x0F0100u
/** @brief Palette region size in bytes. */
#define R68_PALETTE_SIZE (256u * 4u)

/** @brief UART TX ring buffer capacity. */
#define R68_UART_TX_CAP 4096u
/** @brief UART RX ring buffer capacity. */
#define R68_UART_RX_CAP 256u

/** @brief Key bitmask bits for R68_REG_KEYS_STATE. */
#define R68_KEY_UP (1u << 0)
#define R68_KEY_DOWN (1u << 1)
#define R68_KEY_LEFT (1u << 2)
#define R68_KEY_RIGHT (1u << 3)
#define R68_KEY_A (1u << 4)
#define R68_KEY_B (1u << 5)

/**
 * @brief Complete state for one Rocket 68 Computer (R68-1) instance.
 */
typedef struct {
    M68kCpu cpu;
    u8 ram[R68_RAM_SIZE];
    u8 vram[R68_VRAM_SIZE];
    u32 palette_rgb[256];
    u32 palette_rgba[256];
    u32 rgba_fb[R68_VRAM_SIZE];

    u8 uart_tx[R68_UART_TX_CAP];
    u32 uart_tx_head;
    u32 uart_tx_tail;
    u32 uart_tx_count;

    u8 uart_rx[R68_UART_RX_CAP];
    u32 uart_rx_head;
    u32 uart_rx_tail;
    u32 uart_rx_count;

    u8 uart_ctrl;
    u8 timer_ctrl;
    u8 timer_status;
    u8 keys_state;
    u8 last_key;
    u8 leds;

    u32 rng_state;
    u32 frame_count;
    uint64_t total_cycles;
    int slice_start_cycles;
    bool in_execute;

    bool fb_dirty;
    bool palette_dirty;
    bool peeking;
} R68Machine;

/** @brief Initialize a machine instance with the given CPU model. */
void r68_machine_init(R68Machine* m, M68kModel model);

/** @brief Reset peripherals, framebuffer state, and CPU from reset vectors. */
void r68_machine_reset(R68Machine* m);

/** @brief Switch CPU model (M68K_MODEL_68000 or M68K_MODEL_68010). */
void r68_machine_set_model(R68Machine* m, M68kModel model);

/** @brief Load the default 256-color palette into the machine. */
void r68_load_default_palette(R68Machine* m);

/** @brief Flush palette changes into rgba_fb when palette_dirty is set. */
void r68_sync_framebuffer(R68Machine* m);

/** @brief Run one 60 Hz frame for up to cycles_budget cycles and assert VBlank. */
u32 r68_machine_run_frame(R68Machine* m, u32 cycles_budget);

/** @brief Execute a single instruction and synchronize framebuffer state. */
int r68_machine_step(R68Machine* m);

/** @brief Push one incoming byte into the UART RX FIFO and update IRQ state. */
void r68_uart_rx_push(R68Machine* m, u8 byte);

/** @brief Pop up to max_len bytes from the UART TX FIFO. */
u32 r68_uart_tx_read(R68Machine* m, u8* out, u32 max_len);

/** @brief Side-effect-free byte read for memory inspection. */
u8 r68_peek8(R68Machine* m, u32 addr);

/** @brief Side-effect-free instruction disassembly at pc. */
int r68_disasm(R68Machine* m, u32 pc, char* buf, int buf_size);

/** @brief Load a raw binary buffer into RAM/VRAM. */
u32 r68_load_bin_buf(R68Machine* m, const u8* data, u32 len, u32 dst_addr, bool auto_reset);

/** @brief Load a Motorola S-record buffer into RAM/VRAM and reset/jump to entry. */
u32 r68_load_srec_buf(R68Machine* m, const u8* data, u32 len);

#ifdef __cplusplus
}
#endif

#endif
