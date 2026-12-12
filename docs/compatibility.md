# Compatibility Notes

This page lists current compatibility notes and scope limits based on the current codebase.

## CPU Model Scope

- `m68k_set_model` selects the CPU profile per instance; the default is `M68K_MODEL_68000`.
- On the 68000 profile the later-family instructions (`MOVEC`, `MOVES`, `RTD`, and `BKPT`) raise illegal-instruction exceptions, matching real hardware.
- The 68010 profile enables `MOVEC`, `MOVES`, `RTD`, `BKPT`, `MOVE from CCR`, and PC-relative `CMPI` addressing modes. It requires supervisor mode for `MOVE from SR`.
- The 68010 uses format 0 for ordinary exceptions and a 58-byte format 8 frame for bus and address errors. `RTE` can retry or software-complete opcode fetches, instruction extension-word fetches, stack pushes and pops, and memory operand reads, writes, and read-modify-write cycles across all 68010 instructions, including either word of a split longword transfer. A suspended `MOVEM` retains the remaining register mask and leaves earlier transfers intact. A handler can complete a supported bus cycle and set the frame's rerun bit; for a data read it supplies the value in the frame's data input buffer, and for an instruction fetch it supplies the value in the frame's instruction input buffer. Aggregate 32-bit callback faults can be retried with the rerun bit clear, while setting the rerun bit on an aggregate 32-bit callback fault raises vector 14.
- A 68010 `TAS` bus fault sets the read-modify-write bit in the format 8 frame. Unless the handler completes the entire operation and sets the rerun bit, `RTE` repeats the read and write at the saved operand address. A fault after the read preserves the postincrement already applied. The host receives separate byte read and write callbacks.
- The 68010 halts if a second fault interrupts bus or address error stacking, vector fetch, or the handler's first opcode fetch. A fault while loading the reset vectors also halts the CPU. This halt survives save and restore, ignores interrupts, and clears on `m68k_reset()`.
- For a format 8 `RTE`, the 68010 checks the internal version and probes the last word at SP + 56. A bus error before or during the probe takes vector 2 and stacks a new frame below the original. Returning from that handler resumes at the failed read and preserves the frame words already read. A handler can supply a failed word read through the data input buffer and rerun bit. An aggregate 32-bit PC read can be retried as a whole. A bus error while reading the remaining frame halts the CPU with the original frame still on the stack.
- Eligible one-word instructions can run in a DBcc loop without repeated instruction fetches. Loop state survives save and restore. A fault during a loop-mode body saves the buffered loop words in the format 8 frame so `RTE` can resume the loop without refetching them.
- 68010 instruction and DBcc loop-mode timing match 68010 hardware, verified against Moira. Internal words in format 8 frames remain approximate.

## Address Space and Memory Model

- All memory accesses are against one flat memory buffer (`cpu->memory`, `cpu->memory_size`).
- Addresses are masked to 24-bit (`address & 0x00FFFFFF`) before bounds checks.
- Per-access host memory callbacks (`m68k_set_read8_callback` and related setters) can replace flat-buffer access for each width; see the API reference for details.

## Callback Behavior Notes

- `fc_callback` is emitted for memory reads, memory writes, and instruction fetches. On the 68010, `MOVES` uses SFC for its operand read and DFC for its operand write. Instruction and extension fetches retain the program function code.
- On the 68010, `BKPT` emits `M68K_FC_CPU_SPACE` before taking the illegal-instruction exception.
- The interrupt acknowledge path emits the FC callback with `M68K_FC_INT_ACK` before the vector is resolved, for vectored and autovectored responses alike.
- `pc_changed_callback` is triggered when PC is changed through `m68k_set_pc`.
- Direct PC writes (for example, in `m68k_reset` and `m68k_fetch`) do not call `pc_changed_callback`.
- `reset_callback` is tied to execution of the `RESET` instruction, not to `m68k_reset()`.
- `illg_callback` fires before an illegal-instruction exception (vector 4); a nonzero return suppresses the exception. Line-A and line-F opcodes (vectors 10 and 11) do not invoke it.

## Group-0 Exception Frames

- Address-error and bus-error frames model 68000 microcode behavior measured against the SingleStepTests corpus.
- The pushed PC follows per-addressing-mode offsets from the instruction start, not the number of extension words consumed.
- Postincrement commits before the operand read for byte and word reads, but not for long reads; predecrement always commits on reads. On destination writes, predecrement commits for byte and word only, and postincrement commits only after a successful write.
- MOVE with a predecrement destination pushes the next prefetch word in the frame IR slot, and a long write to a predecrement destination goes low word first.
- The condition codes visible after a faulted MOVE.l write depend on the source kind and destination mode, matching corpus measurements.
- PC-relative operand reads assert program space in the frame status word and the FC callback, including MOVEM transfers.
- Control-flow transfers to an odd or unmapped address fault on the target prefetch as a program-space read; most push the instruction address plus 2, JSR pushes the PC after EA resolution without pushing a return address, BSR pushes the return address and frames the target itself, and DBcc suppresses the counter writeback.
- MOVE from SR reads its memory destination before writing, so an odd destination faults as a read.
- UNLK reads the frame pointer before moving the stack pointer, so a faulted UNLK leaves both registers unchanged.
- The JSON corpus passes 127/127 files in every mode, including `ROCKET68_JSON_STRICT=1` and `ROCKET68_JSON_CYCLES=1` combined.
- Instruction timing is data dependent where the hardware is, including shift counts, multiply operand bits, the division microcode walk, and the CHK trap paths.
- Exception timing models the microcode stages, so a faulted instruction has spent exactly the cycles the hardware had spent at the fault point.

## Control Registers and Exception Base

- `VBR`, `SFC`, and `DFC` fields exist and are accessible through `MOVEC`.
- Exception vector fetch uses `VBR + vector * 4`; `m68k_reset` clears `VBR` to zero, matching 68010-class reset behavior, so the base is zero unless a program moves it.
- `MOVES` drives SFC on operand reads and DFC on operand writes.

## Context Save/Restore Format

- `m68k_get_context` / `m68k_set_context` copy raw `M68kCpu` struct bytes.
- The raw blob format should be treated as build-dependent (compiler/ABI/version sensitive), not a stable cross-version interchange format.
- `m68k_serialize` / `m68k_deserialize` provide the portable alternative: a versioned, tagged, big-endian format covering architectural state only.
- Both restore paths preserve the destination instance memory binding and installed callbacks.

## Loader and Disassembler Notes

- `m68k_load_srec` and `m68k_load_bin` return `false` only when file open fails.
- `m68k_load_bin` reports the number of bytes written into emulated memory through its optional `size_out` argument; a load that runs past bound memory still returns `true`, and the reported size reveals the truncation.
- `m68k_load_srec` reports malformed lines and continues parsing.
- S-record checksums are validated; a record whose checksum does not match is reported to `stderr` and skipped, and parsing continues with the next record.
- `m68k_load_ihex` loads Intel HEX files with the same skip-and-report policy; extended segment and linear base records are honored, and start address records set the PC.
- Loaders write directly into bound flat memory; they do not run emulated bus cycles, invoke host memory callbacks, or raise bus errors. When a record reaches an out-of-range address, the first out-of-range byte is reported to `stderr`, the rest of that record is skipped, and parsing continues with the next record.
- S-record entry records (`S7/S8/S9`) set the program counter through `m68k_set_pc`.
- `m68k_disasm` covers every instruction the executor implements, including MOVES, MOVEC, RTD, BKPT, and MOVE from CCR; `???` output marks encodings that are not valid instructions.
- The executor and the disassembler agree on the full opcode space: every encoding the executor accepts disassembles to a mnemonic, and structurally invalid encodings (invalid EA fields, invalid MOVE destinations, unknown MOVEC control registers, later-family size codes) raise illegal-instruction exceptions as real hardware does.

## JSON Compatibility Harness

- The JSON compatibility runner (`tests/test_json.c`) has a relaxed default for exception-path state checks.
- Tests skipped under the relaxed default are counted and reported per file.
- Strict exception-path checking is available with `ROCKET68_JSON_STRICT=1`.
- Per-test cycle count verification is available with `ROCKET68_JSON_CYCLES=1`.
- This behavior is test-harness policy, not a runtime core API toggle.
