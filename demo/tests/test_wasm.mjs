import assert from "node:assert/strict";
import fs from "node:fs";

const wasmBytes = fs.readFileSync("site/demo/rocket68_demo.wasm");
let wasmMemory = null;

const wasiImports = {
  wasi_snapshot_preview1: {
    args_sizes_get: (argcPtr, argvBufSizePtr) => {
      if (wasmMemory) {
        const dv = new DataView(wasmMemory.buffer);
        dv.setUint32(argcPtr, 0, true);
        dv.setUint32(argvBufSizePtr, 0, true);
      }
      return 0;
    },
    args_get: () => 0,
    proc_exit: (code) => {
      throw new Error(`WASM proc_exit(${code})`);
    },
  },
};

const { instance } = await WebAssembly.instantiate(wasmBytes, wasiImports);
const ex = instance.exports;
wasmMemory = ex.memory;

const decoder = new TextDecoder("utf-8", { fatal: false });

function readUart() {
  let text = "";
  let count = ex.r68_uart_tx_count();
  while (count > 0) {
    const got = ex.r68_uart_tx_read(Math.min(count, 4096));
    if (got === 0) break;
    const ptr = ex.r68_get_tx_buf_ptr();
    const u8 = new Uint8Array(ex.memory.buffer, ptr, got);
    text += decoder.decode(u8);
    count = ex.r68_uart_tx_count();
  }
  return text;
}

function sendUart(str) {
  for (let i = 0; i < str.length; i++) {
    ex.r68_uart_rx_push(str.charCodeAt(i) & 0xff);
  }
}

function loadRom(path, model = 68000) {
  ex.r68_init(model);
  const data = fs.readFileSync(path);
  const scratchPtr = ex.r68_get_scratch_ptr();
  assert.ok(data.length <= ex.r68_get_scratch_size());
  new Uint8Array(ex.memory.buffer, scratchPtr, data.length).set(data);
  const loaded = ex.r68_load_bin(0x000000, data.length, 1);
  assert.equal(loaded, data.length);
}

function uniqueFbColors() {
  const ptr = ex.r68_get_rgba_fb_ptr();
  const u32 = new Uint32Array(ex.memory.buffer, ptr, 256 * 192);
  const set = new Set();
  for (let i = 0; i < u32.length; i += 7) {
    set.add(u32[i]);
  }
  return set.size;
}

const manifest = JSON.parse(fs.readFileSync("site/demo/roms/manifest.json", "utf8"));
assert.equal(manifest.roms[0].id, "monitor", "R68 Monitor should be the default ROM");

// 1. Plasma Demo
loadRom("site/demo/roms/plasma.bin");
for (let f = 0; f < 10; f++) {
  ex.r68_run_frame(Math.round(8_000_000 / 60));
}
assert.ok(ex.r68_fb_consume_dirty() === 1);
assert.ok(uniqueFbColors() > 16, "Plasma should produce diverse colors");
assert.ok(readUart().includes("Plasma Demo"));
assert.equal(ex.r68_get_status_flags() & 2, 0);

// 2. R68 Monitor (on 68010!)
loadRom("site/demo/roms/monitor.bin", 68010);
ex.r68_run_frame(Math.round(8_000_000 / 60));
ex.r68_run_frame(Math.round(8_000_000 / 60));
let out = readUart();
assert.ok(out.includes("MC68010"), "Monitor info should report MC68010");
sendUart("help\rleds 3C\rpoke 80000 0F\rdump 0\rbench\r");
for (let f = 0; f < 8; f++) {
  ex.r68_run_frame(Math.round(8_000_000 / 60));
}
out = readUart();
assert.ok(out.includes("Commands:"));
const benchMatch = out.match(/10,000 ALU iterations: 0x([0-9A-F]+) cycles/);
assert.ok(benchMatch && benchMatch[1] !== "00000000", "bench should report non-zero cycles");
assert.equal(ex.r68_get_leds(), 0x3c);
assert.equal(ex.r68_peek8(0x080000), 0x0f);

// Verify bench reports non-zero cycles even when it starts and completes in a single 32 MHz frame
sendUart("bench\r");
ex.r68_run_frame(Math.round(32_000_000 / 60));
const singleFrameOut = readUart();
const singleBenchMatch = singleFrameOut.match(/10,000 ALU iterations: 0x([0-9A-F]+) cycles/);
assert.ok(
  singleBenchMatch && singleBenchMatch[1] !== "00000000",
  "single-frame 32 MHz bench should report non-zero cycles"
);

// 3. Mandelbrot Set
loadRom("site/demo/roms/mandelbrot.bin");
let mbOut = "";
for (let f = 0; f < 240; f++) {
  ex.r68_run_frame(Math.round(16_000_000 / 60));
  mbOut += readUart();
  if (mbOut.includes("Render complete")) break;
}
assert.ok(mbOut.includes("Render complete"), "Mandelbrot should finish rendering");
assert.ok(uniqueFbColors() > 10, "Mandelbrot should render multiple palette colors");

// 4. 68k Snake
loadRom("site/demo/roms/snake.bin");
for (let f = 0; f < 8; f++) {
  ex.r68_run_frame(Math.round(8_000_000 / 60));
}
assert.ok(readUart().includes("Rocket 68 Snake"));
assert.ok(uniqueFbColors() >= 4, "Snake should draw background, walls, snake, and apple");
ex.r68_set_keys(1 << 1); // Down
for (let f = 0; f < 10; f++) {
  ex.r68_run_frame(Math.round(8_000_000 / 60));
}
assert.equal(ex.r68_get_status_flags() & 2, 0);

// 5. Disassembler + S-record loader via WASM
const srec = "S10910004E714E72270040\r\nS9031000EC\r\n";
const srecBytes = new TextEncoder().encode(srec);
new Uint8Array(ex.memory.buffer, ex.r68_get_scratch_ptr(), srecBytes.length).set(srecBytes);
assert.equal(ex.r68_load_srec(srecBytes.length), 6);
assert.equal(ex.r68_get_pc(), 0x1000);
const disasmLen = ex.r68_disasm_at(0x1000);
assert.equal(disasmLen, 2);
const dPtr = ex.r68_get_disasm_ptr();
const dBytes = new Uint8Array(ex.memory.buffer, dPtr, 128);
const nul = dBytes.indexOf(0);
const disasmStr = decoder.decode(dBytes.subarray(0, nul >= 0 ? nul : 128));
assert.ok(disasmStr.includes("NOP"));

console.log("All R68-1 WASM end-to-end tests passed.");
