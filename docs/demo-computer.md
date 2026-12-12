# Rocket 68 Computer Demo

The Rocket 68 Computer (R68-1) is a fantasy Motorola 68000 and 68010 microcomputer compiled to WebAssembly with Zig and hosted directly in the browser.

[Launch the Rocket 68 Computer Demo](../demo/)

## Overview

The demo pairs the unmodified Rocket 68 CPU core and disassembler with a self-contained virtual machine (`demo/src/machine.c`) that exposes:

- Main RAM: 256 KB from `0x000000` to `0x03FFFF`, including the 68k vector table at `0x000000`.
- Indexed framebuffer: 256 by 192 pixels (48 KB) at `0x080000` to `0x08BFFF` with a 256-entry RGB palette at `0x0F0100`.
- Serial UART: TX and RX FIFOs at `0x0F0000` with optional Level 2 autovectored interrupts.
- Frame timer: 60 Hz VBlank counter and Level 4 autovectored interrupt source at `0x0F0010` to `0x0F001A`.
- Input and system registers: directional and action key state, 8 front-panel LEDs, CPU model ID (`0x6800` or `0x6810`), and a hardware PRNG.

## Built-in Demo ROMs

All four built-in ROMs are assembled from Python using `demo/roms/build_roms.py` without requiring an external 68k cross-compiler:

- R68 Monitor (default): interactive serial ROM monitor supporting `help`, `info`, `dump`, `poke`, `leds`, `draw`, `bench`, and `clear`.
- Plasma Demo: animated 60 Hz multi-wave plasma with VBlank LED scanning and keyboard speed and palette controls.
- Mandelbrot Set: 256 by 192 fixed-point Mandelbrot renderer with pan, zoom, and cycle-count reporting.
- 68k Snake: playable 32 by 24 grid Snake game driven by the VBlank timer and `SYS_RNG`.

You can also upload your own Motorola 68000 or 68010 raw binary (`.bin`) or S-record (`.srec`, `.s19`, `.mot`) files using the Load dialog.

## Running Locally

Build and serve the demo locally with:

```bash
make demo-serve
```

Then open `http://127.0.0.1:8085/demo/` in your browser (or override the port with `make demo-serve DEMO_PORT=<port>`).
