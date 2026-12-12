const FB_WIDTH = 256;
const FB_HEIGHT = 192;
const FB_BYTES = FB_WIDTH * FB_HEIGHT * 4;

const KEY_BITS = {
  up: 1 << 0,
  down: 1 << 1,
  left: 1 << 2,
  right: 1 << 3,
  a: 1 << 4,
  b: 1 << 5,
};

const el = {
  romSelect: document.getElementById("rom-select"),
  modelSelect: document.getElementById("model-select"),
  clockSelect: document.getElementById("clock-select"),
  btnRun: document.getElementById("btn-run"),
  btnStep: document.getElementById("btn-step"),
  btnReset: document.getElementById("btn-reset"),
  btnUpload: document.getElementById("btn-upload"),
  btnHardware: document.getElementById("btn-hardware"),
  btnTheme: document.getElementById("btn-theme"),
  btnClearTerm: document.getElementById("btn-clear-term"),
  screen: document.getElementById("screen"),
  statusPill: document.getElementById("status-pill"),
  statusText: document.getElementById("status-text"),
  fpsReadout: document.getElementById("fps-readout"),
  mhzReadout: document.getElementById("mhz-readout"),
  ledsStrip: document.getElementById("leds-strip"),
  ledsHex: document.getElementById("leds-hex"),
  romHint: document.getElementById("rom-hint"),
  terminalRegion: document.getElementById("terminal-region"),
  terminalOutput: document.getElementById("terminal-output"),
  uartForm: document.getElementById("uart-form"),
  uartInput: document.getElementById("uart-input"),
  cyclesReadout: document.getElementById("cycles-readout"),
  flagsStrip: document.getElementById("flags-strip"),
  regsGrid: document.getElementById("regs-grid"),
  pcBadge: document.getElementById("pc-badge"),
  disasmOutput: document.getElementById("disasm-output"),
  memForm: document.getElementById("mem-form"),
  memAddr: document.getElementById("mem-addr"),
  memOutput: document.getElementById("mem-output"),
  hardwareDialog: document.getElementById("hardware-dialog"),
  uploadDialog: document.getElementById("upload-dialog"),
  uploadForm: document.getElementById("upload-form"),
  fileInput: document.getElementById("file-input"),
  binAddr: document.getElementById("bin-addr"),
};

const ctx = el.screen.getContext("2d", { alpha: false });
const imageData = ctx.createImageData(FB_WIDTH, FB_HEIGHT);
const decoder = new TextDecoder("utf-8", { fatal: false });

const state = {
  wasmBytes: null,
  instance: null,
  exports: null,
  memory: null,
  cachedBuffer: null,
  u8View: null,
  manifest: [],
  currentRomData: null,
  currentRomMode: "bin",
  currentBinAddr: 0,
  running: true,
  trapped: false,
  clockMhz: 8,
  model: 68000,
  keysMask: 0,
  memBase: 0x000000,
  prevRegs: null,
  lastTimestamp: 0,
  accumMs: 0,
  cyclesInWindow: 0,
  framesInWindow: 0,
  lastTelemetryMs: 0,
  lastInspectorMs: 0,
  termText: "",
};

function createWasiImports() {
  return {
    wasi_snapshot_preview1: {
      args_sizes_get: (argcPtr, argvBufSizePtr) => {
        if (state.memory) {
          const dv = new DataView(state.memory.buffer);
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
}

function refreshViews() {
  if (!state.memory || state.cachedBuffer !== state.memory.buffer) {
    state.cachedBuffer = state.memory.buffer;
    state.u8View = new Uint8Array(state.cachedBuffer);
  }
}

async function instantiateWasm() {
  if (!state.wasmBytes) {
    const resp = await fetch("./rocket68_demo.wasm");
    if (!resp.ok) {
      throw new Error(`Failed to fetch rocket68_demo.wasm: ${resp.status}`);
    }
    state.wasmBytes = await resp.arrayBuffer();
  }
  const result = await WebAssembly.instantiate(state.wasmBytes, createWasiImports());
  state.instance = result.instance;
  state.exports = result.instance.exports;
  state.memory = state.exports.memory;
  state.cachedBuffer = null;
  refreshViews();
  state.exports.r68_init(state.model);
  state.trapped = false;
}

function appendTerminal(text) {
  if (!text) return;
  let next = state.termText;
  for (let i = 0; i < text.length; i++) {
    const ch = text[i];
    if (ch === "\r") continue;
    if (ch === "\b") {
      if (next.length > 0 && next[next.length - 1] !== "\n") {
        next = next.slice(0, -1);
      }
      continue;
    }
    next += ch;
  }
  if (next.length > 16384) {
    next = next.slice(next.length - 16384);
  }
  state.termText = next;
  el.terminalOutput.textContent = next;
  el.terminalRegion.scrollTop = el.terminalRegion.scrollHeight;
}

function flushUart() {
  const ex = state.exports;
  let count = ex.r68_uart_tx_count();
  while (count > 0) {
    const read = ex.r68_uart_tx_read(Math.min(count, 4096));
    if (read === 0) break;
    refreshViews();
    const ptr = ex.r68_get_tx_buf_ptr();
    const chunk = decoder.decode(state.u8View.subarray(ptr, ptr + read));
    appendTerminal(chunk);
    count = ex.r68_uart_tx_count();
  }
}

function flushFramebuffer(force = false) {
  const ex = state.exports;
  if (!force && !ex.r68_fb_consume_dirty()) return;
  refreshViews();
  const ptr = ex.r68_get_rgba_fb_ptr();
  imageData.data.set(state.u8View.subarray(ptr, ptr + FB_BYTES));
  ctx.putImageData(imageData, 0, 0);
}

function updateLeds() {
  const leds = state.exports.r68_get_leds() & 0xff;
  el.ledsHex.textContent = `0x${leds.toString(16).toUpperCase().padStart(2, "0")}`;
  for (const node of el.ledsStrip.children) {
    const bit = Number(node.dataset.bit);
    node.classList.toggle("on", (leds & (1 << bit)) !== 0);
  }
}

function updateStatusPill() {
  const flags = state.exports.r68_get_status_flags();
  const pill = el.statusPill;
  pill.className = "status-pill";
  if (state.trapped) {
    el.statusText.textContent = "TRAP";
    pill.classList.add("status-halted");
  } else if (flags & 2) {
    el.statusText.textContent = "HALTED";
    pill.classList.add("status-halted");
  } else if (flags & 1) {
    el.statusText.textContent = state.running ? "STOP/IRQ" : "PAUSED";
    pill.classList.add(state.running ? "status-running" : "status-paused");
  } else if (state.running) {
    el.statusText.textContent = "RUNNING";
    pill.classList.add("status-running");
  } else {
    el.statusText.textContent = "PAUSED";
    pill.classList.add("status-paused");
  }
  el.btnRun.textContent = state.running ? "Pause" : "Run";
}

function applyTheme(theme) {
  const isDark = theme === "dark";
  if (isDark) {
    document.documentElement.dataset.theme = "dark";
  } else {
    delete document.documentElement.dataset.theme;
  }
  el.btnTheme.setAttribute("aria-checked", String(isDark));
  try {
    localStorage.setItem("r68-theme", isDark ? "dark" : "bright");
  } catch {
    // Ignore storage errors in restricted contexts.
  }
}

function initTheme() {
  let saved = null;
  try {
    saved = localStorage.getItem("r68-theme");
  } catch {
    saved = null;
  }
  if (saved === "dark" || saved === "bright") {
    applyTheme(saved);
  } else if (window.matchMedia && window.matchMedia("(prefers-color-scheme: dark)").matches) {
    applyTheme("dark");
  } else {
    applyTheme("bright");
  }
}

function hex32(val) {
  return (val >>> 0).toString(16).toUpperCase().padStart(8, "0");
}

function hex16(val) {
  return (val & 0xffff).toString(16).toUpperCase().padStart(4, "0");
}

function hex8(val) {
  return (val & 0xff).toString(16).toUpperCase().padStart(2, "0");
}

function updateInspector(highlightChanges = false) {
  const ex = state.exports;
  const lo = ex.r68_get_cycles_lo() >>> 0;
  const hi = ex.r68_get_cycles_hi() >>> 0;
  const totalCycles = hi * 4294967296 + lo;
  el.cyclesReadout.textContent = `${totalCycles.toLocaleString()} cycles`;

  const sr = ex.r68_get_sr();
  const ipl = (sr >> 8) & 7;
  const flagDefs = [
    ["T", (sr & 0x8000) !== 0],
    ["S", (sr & 0x2000) !== 0],
    [`IPL:${ipl}`, ipl > 0],
    ["X", (sr & 0x0010) !== 0],
    ["N", (sr & 0x0008) !== 0],
    ["Z", (sr & 0x0004) !== 0],
    ["V", (sr & 0x0002) !== 0],
    ["C", (sr & 0x0001) !== 0],
  ];
  el.flagsStrip.innerHTML = flagDefs
    .map(([name, on]) => `<span class="flag-chip${on ? " set" : ""}">${name}</span>`)
    .join("");

  const regs = [];
  for (let i = 0; i < 8; i++) regs.push([`D${i}`, hex32(ex.r68_get_dreg(i))]);
  for (let i = 0; i < 8; i++) regs.push([`A${i}`, hex32(ex.r68_get_areg(i))]);
  const pc = ex.r68_get_pc();
  regs.push(["PC", hex32(pc)]);
  regs.push(["SR", hex16(sr)]);
  regs.push(["USP", hex32(ex.r68_get_usp())]);
  regs.push(["SSP", hex32(ex.r68_get_ssp())]);
  if (state.model === 68010) {
    regs.push(["VBR", hex32(ex.r68_get_vbr())]);
  }

  el.pcBadge.textContent = `PC 0x${hex32(pc)}`;
  el.regsGrid.innerHTML = regs
    .map(([name, val]) => {
      const changed = highlightChanges && state.prevRegs && state.prevRegs[name] !== val;
      return `<div class="reg-row${changed ? " changed" : ""}"><span class="reg-name">${name}</span><span>${val}</span></div>`;
    })
    .join("");

  const nextPrev = {};
  for (const [name, val] of regs) nextPrev[name] = val;
  state.prevRegs = nextPrev;

  // Disassemble 10 instructions from PC
  let dpc = pc >>> 0;
  const lines = [];
  for (let i = 0; i < 10; i++) {
    const used = ex.r68_disasm_at(dpc);
    refreshViews();
    const ptr = ex.r68_get_disasm_ptr();
    let end = ptr;
    while (end < ptr + 128 && state.u8View[end] !== 0) end++;
    const text = decoder.decode(state.u8View.subarray(ptr, end));
    const marker = i === 0 ? ">" : " ";
    lines.push(`${marker} ${hex32(dpc)}: ${text}`);
    dpc = (dpc + (used > 0 ? used : 2)) >>> 0;
  }
  el.disasmOutput.textContent = lines.join("\n");

  // Dump 128 bytes from memBase
  const base = state.memBase & 0x00fffff0;
  const dumpLines = [];
  for (let row = 0; row < 8; row++) {
    const addr = (base + row * 16) >>> 0;
    let hexPart = "";
    let ascPart = "";
    for (let col = 0; col < 16; col++) {
      const b = ex.r68_peek8((addr + col) >>> 0);
      hexPart += hex8(b) + (col === 7 ? "  " : " ");
      ascPart += b >= 0x20 && b <= 0x7e ? String.fromCharCode(b) : ".";
    }
    dumpLines.push(`${hex32(addr)}: ${hexPart} |${ascPart}|`);
  }
  el.memOutput.textContent = dumpLines.join("\n");
}

function handleTrap(err) {
  state.running = false;
  state.trapped = true;
  appendTerminal(`\n[CPU TRAP] ${err.message} (Press Reset to recover)\n`);
  updateStatusPill();
}

function loadBytesIntoMachine(bytes, mode, binAddr) {
  const ex = state.exports;
  const maxScratch = ex.r68_get_scratch_size();
  if (bytes.length > maxScratch) {
    appendTerminal(`\n[ERROR] File exceeds ${maxScratch} byte staging buffer.\n`);
    return false;
  }
  refreshViews();
  const ptr = ex.r68_get_scratch_ptr();
  state.u8View.set(bytes, ptr);
  const loaded = mode === "srec" ? ex.r68_load_srec(bytes.length) : ex.r68_load_bin(binAddr >>> 0, bytes.length, 1);
  if (loaded === 0) {
    appendTerminal("\n[ERROR] Failed to load program bytes.\n");
    return false;
  }
  state.currentRomData = bytes;
  state.currentRomMode = mode;
  state.currentBinAddr = binAddr >>> 0;
  state.prevRegs = null;
  state.cyclesInWindow = 0;
  state.framesInWindow = 0;
  flushUart();
  flushFramebuffer(true);
  updateLeds();
  updateStatusPill();
  updateInspector(false);
  return true;
}

async function selectBuiltinRom(romId) {
  const entry = state.manifest.find((r) => r.id === romId) || state.manifest[0];
  if (!entry) return;
  const resp = await fetch(`./roms/${entry.file}`);
  if (!resp.ok) {
    appendTerminal(`\n[ERROR] Could not fetch ${entry.file}\n`);
    return;
  }
  const bytes = new Uint8Array(await resp.arrayBuffer());
  state.clockMhz = entry.defaultClockMhz || 8;
  state.model = entry.defaultModel || 68000;
  el.clockSelect.value = String(state.clockMhz);
  el.modelSelect.value = String(state.model);
  el.romHint.textContent = `${entry.summary} Controls: ${entry.controls}`;

  if (state.trapped) {
    await instantiateWasm();
  }
  state.exports.r68_set_model(state.model);
  state.termText = "";
  el.terminalOutput.textContent = "";
  loadBytesIntoMachine(bytes, "bin", 0x000000);
  state.running = true;
  updateStatusPill();
}

async function resetMachine() {
  if (state.trapped) {
    await instantiateWasm();
  }
  state.exports.r68_set_model(state.model);
  if (state.currentRomData) {
    loadBytesIntoMachine(state.currentRomData, state.currentRomMode, state.currentBinAddr);
  } else {
    state.exports.r68_reset();
    flushFramebuffer(true);
    updateLeds();
    updateInspector(false);
  }
  state.running = true;
  updateStatusPill();
}

function sendUartText(str) {
  const ex = state.exports;
  for (let i = 0; i < str.length; i++) {
    ex.r68_uart_rx_push(str.charCodeAt(i) & 0xff);
  }
}

function setKeyBit(bit, down) {
  if (down) {
    state.keysMask |= bit;
  } else {
    state.keysMask &= ~bit;
  }
  if (state.exports && !state.trapped) {
    state.exports.r68_set_keys(state.keysMask);
  }
}

function mapDomKeyToMask(key) {
  switch (key) {
    case "ArrowUp":
    case "w":
    case "W":
      return KEY_BITS.up;
    case "ArrowDown":
    case "s":
    case "S":
      return KEY_BITS.down;
    case "ArrowLeft":
    case "a":
    case "A":
      return KEY_BITS.left;
    case "ArrowRight":
    case "d":
    case "D":
      return KEY_BITS.right;
    case " ":
    case "z":
    case "Z":
      return KEY_BITS.a;
    case "Enter":
    case "x":
    case "X":
      return KEY_BITS.b;
    default:
      return 0;
  }
}

function frameLoop(now) {
  if (!state.lastTimestamp) {
    state.lastTimestamp = now;
    state.lastTelemetryMs = now;
    state.lastInspectorMs = now;
  }
  const dt = Math.min(now - state.lastTimestamp, 50);
  state.lastTimestamp = now;

  if (state.running && !state.trapped && state.exports) {
    state.accumMs += dt;
    const frameMs = 1000 / 60;
    const budget = Math.round((state.clockMhz * 1_000_000) / 60);
    let ran = 0;
    while (state.accumMs >= frameMs && ran < 3) {
      try {
        const used = state.exports.r68_run_frame(budget);
        state.cyclesInWindow += used;
        state.framesInWindow += 1;
      } catch (err) {
        handleTrap(err);
        break;
      }
      state.accumMs -= frameMs;
      ran++;
    }

    if (!state.trapped && ran > 0) {
      flushUart();
      flushFramebuffer(false);
      updateLeds();
      if (now - state.lastInspectorMs >= 66) {
        state.lastInspectorMs = now;
        updateInspector(false);
      }
    }
  }

  if (now - state.lastTelemetryMs >= 500) {
    const elapsedSec = (now - state.lastTelemetryMs) / 1000;
    const fps = state.framesInWindow / elapsedSec;
    const mhz = state.cyclesInWindow / (elapsedSec * 1_000_000);
    el.fpsReadout.textContent = `${Math.round(fps)} FPS`;
    el.mhzReadout.textContent = `${mhz.toFixed(2)} MHz`;
    state.framesInWindow = 0;
    state.cyclesInWindow = 0;
    state.lastTelemetryMs = now;
  }

  requestAnimationFrame(frameLoop);
}

function bindEvents() {
  el.romSelect.addEventListener("change", () => {
    selectBuiltinRom(el.romSelect.value);
  });

  el.modelSelect.addEventListener("change", () => {
    state.model = Number(el.modelSelect.value);
    if (state.exports && !state.trapped) {
      state.exports.r68_set_model(state.model);
      updateInspector(false);
    }
  });

  el.clockSelect.addEventListener("change", () => {
    state.clockMhz = Number(el.clockSelect.value);
  });

  el.btnRun.addEventListener("click", () => {
    if (state.trapped) return;
    state.running = !state.running;
    updateStatusPill();
    if (!state.running) {
      updateInspector(false);
    }
  });

  el.btnStep.addEventListener("click", () => {
    if (state.trapped || !state.exports) return;
    state.running = false;
    try {
      state.exports.r68_step();
      flushUart();
      flushFramebuffer(false);
      updateLeds();
      updateStatusPill();
      updateInspector(true);
    } catch (err) {
      handleTrap(err);
    }
  });

  el.btnReset.addEventListener("click", () => {
    resetMachine();
  });

  el.btnClearTerm.addEventListener("click", () => {
    state.termText = "";
    el.terminalOutput.textContent = "";
  });

  el.uartForm.addEventListener("submit", (ev) => {
    ev.preventDefault();
    const text = el.uartInput.value;
    if (state.exports && !state.trapped) {
      sendUartText(text + "\r");
    }
    el.uartInput.value = "";
  });

  el.terminalRegion.addEventListener("keydown", (ev) => {
    if (!state.exports || state.trapped) return;
    if (ev.key === "Enter") {
      ev.preventDefault();
      sendUartText("\r");
    } else if (ev.key === "Backspace") {
      ev.preventDefault();
      sendUartText("\b");
    } else if (ev.key.length === 1 && !ev.ctrlKey && !ev.metaKey) {
      ev.preventDefault();
      sendUartText(ev.key);
    }
  });

  window.addEventListener("keydown", (ev) => {
    if (document.activeElement === el.uartInput || document.activeElement === el.memAddr) {
      return;
    }
    if (document.activeElement === el.terminalRegion) {
      return;
    }
    const bit = mapDomKeyToMask(ev.key);
    if (bit) {
      ev.preventDefault();
      setKeyBit(bit, true);
      if (ev.key.length === 1 && state.exports && !state.trapped) {
        state.exports.r68_set_last_key(ev.key.charCodeAt(0));
      }
    }
  });

  window.addEventListener("keyup", (ev) => {
    const bit = mapDomKeyToMask(ev.key);
    if (bit) {
      setKeyBit(bit, false);
    }
  });

  for (const btn of document.querySelectorAll(".pad-btn")) {
    const bit = KEY_BITS[btn.dataset.key];
    const press = (ev) => {
      ev.preventDefault();
      btn.classList.add("active");
      setKeyBit(bit, true);
    };
    const release = () => {
      btn.classList.remove("active");
      setKeyBit(bit, false);
    };
    btn.addEventListener("pointerdown", press);
    btn.addEventListener("pointerup", release);
    btn.addEventListener("pointerleave", release);
    btn.addEventListener("pointercancel", release);
  }

  el.memForm.addEventListener("submit", (ev) => {
    ev.preventDefault();
    const parsed = parseInt(el.memAddr.value.trim(), 16);
    if (!Number.isNaN(parsed)) {
      state.memBase = parsed >>> 0;
      updateInspector(false);
    }
  });

  for (const btn of document.querySelectorAll(".mem-jump")) {
    btn.addEventListener("click", () => {
      state.memBase = parseInt(btn.dataset.addr, 16) >>> 0;
      el.memAddr.value = `0x${hex32(state.memBase).slice(2)}`;
      updateInspector(false);
    });
  }

  el.btnHardware.addEventListener("click", () => {
    el.hardwareDialog.showModal();
  });

  el.btnTheme.addEventListener("click", () => {
    const next = document.documentElement.dataset.theme === "dark" ? "bright" : "dark";
    applyTheme(next);
  });

  el.btnUpload.addEventListener("click", () => {
    el.uploadDialog.showModal();
  });

  el.uploadForm.addEventListener("submit", async (ev) => {
    ev.preventDefault();
    const file = el.fileInput.files?.[0];
    if (!file) return;
    const bytes = new Uint8Array(await file.arrayBuffer());
    const nameLower = file.name.toLowerCase();
    const isSrec = nameLower.endsWith(".srec") || nameLower.endsWith(".s19") || nameLower.endsWith(".s28") || nameLower.endsWith(".s37") || nameLower.endsWith(".mot");
    const addr = parseInt(el.binAddr.value.trim(), 16) || 0;

    if (state.trapped) {
      await instantiateWasm();
    }
    state.exports.r68_set_model(state.model);
    state.termText = "";
    el.terminalOutput.textContent = "";
    if (loadBytesIntoMachine(bytes, isSrec ? "srec" : "bin", addr)) {
      el.romHint.textContent = `Loaded custom ${isSrec ? "S-record" : "binary"}: ${file.name} (${bytes.length} bytes)`;
      state.running = true;
      updateStatusPill();
      el.uploadDialog.close();
    }
  });
}

async function boot() {
  initTheme();
  try {
    await instantiateWasm();
    const manifestResp = await fetch("./roms/manifest.json");
    if (!manifestResp.ok) {
      throw new Error(`Failed to fetch manifest.json: ${manifestResp.status}`);
    }
    const manifestJson = await manifestResp.json();
    state.manifest = manifestJson.roms || [];
    el.romSelect.innerHTML = state.manifest
      .map((rom) => `<option value="${rom.id}">${rom.name}</option>`)
      .join("");

    bindEvents();
    if (state.manifest.length > 0) {
      await selectBuiltinRom(state.manifest[0].id);
    }
    requestAnimationFrame(frameLoop);
  } catch (err) {
    appendTerminal(`[BOOT ERROR] ${err.message}\n`);
    state.trapped = true;
    state.running = false;
    el.statusText.textContent = "ERROR";
    el.statusPill.className = "status-pill status-halted";
  }
}

boot();
