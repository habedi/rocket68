#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "disasm.h"
#include "loader.h"
#include "m68k.h"
#include "test_m68k.h"

static u32 watched_bus_address = 0;
static int watched_bus_hits = 0;
static M68kCpu* nested_exception_cpu = NULL;

static int regression_wait_bus_watch(M68kCpu* cpu, u32 address, M68kSize size, bool is_write) {
    (void)cpu;
    (void)size;
    (void)is_write;
    if (address == watched_bus_address) {
        watched_bus_hits++;
    }
    return 0;
}

static void regression_nested_exception_cb(M68kCpu* cpu, u32 new_pc) {
    (void)cpu;
    (void)new_pc;
    if (nested_exception_cpu != NULL) {
        m68k_read_16(nested_exception_cpu, 0x1000);
    }
}

void test_regression_postinc_predec_byte(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    cpu.a_regs[0].l = 0x100;
    memory[0x100] = 0x42;
    m68k_write_16(&cpu, 0, 0x1018);
    m68k_step(&cpu);

    assert((cpu.d_regs[0].l & 0xFF) == 0x42);
    assert(cpu.a_regs[0].l == 0x101);

    cpu.a_regs[1].l = 0x110;
    memory[0x10F] = 0x55;
    m68k_write_16(&cpu, 2, 0x1221);
    m68k_step(&cpu);

    assert((cpu.d_regs[1].l & 0xFF) == 0x55);
    assert(cpu.a_regs[1].l == 0x10F);

    cpu.a_regs[7].l = 0x200;
    memory[0x200] = 0xAA;
    m68k_write_16(&cpu, 4, 0x141F);
    m68k_step(&cpu);

    assert((cpu.d_regs[2].l & 0xFF) == 0xAA);
    assert(cpu.a_regs[7].l == 0x202);

    printf("Regression: Postinc/predec byte test passed!\n");
}

void test_regression_reset_vectors(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    m68k_write_32(&cpu, 0x00, 0x00000400);
    m68k_write_32(&cpu, 0x04, 0x00000100);

    m68k_reset(&cpu);

    assert(cpu.a_regs[7].l == 0x400);
    assert(cpu.pc == 0x100);
    assert(cpu.sr == 0x2700);

    printf("Regression: Reset vectors test passed!\n");
}

void test_regression_jmp_dispatch(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    cpu.a_regs[0].l = 0x200;
    m68k_write_16(&cpu, 0, 0x4ED0);
    m68k_step(&cpu);

    assert(cpu.pc == 0x200);

    cpu.pc = 0x10;
    m68k_write_16(&cpu, 0x10, 0x4EF8);
    m68k_write_16(&cpu, 0x12, 0x0100);
    m68k_step(&cpu);

    assert(cpu.pc == 0x100);

    printf("Regression: JMP dispatch test passed!\n");
}

void test_regression_div_by_zero(void) {
    M68kCpu cpu;
    u8 memory[4096];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    cpu.a_regs[7].l = 0x1000;

    m68k_write_32(&cpu, 5 * 4, 0x300);

    cpu.d_regs[0].l = 0;
    cpu.d_regs[1].l = 100;
    m68k_write_16(&cpu, 0, 0x82C0);
    m68k_step(&cpu);

    assert(cpu.pc == 0x300);

    printf("Regression: Div-by-zero exception test passed!\n");
}

void test_regression_addx_subx_zflag(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    cpu.sr |= M68K_SR_Z;
    cpu.sr |= M68K_SR_X;

    cpu.d_regs[0].l = 0;
    cpu.d_regs[1].l = 0;

    m68k_write_16(&cpu, 0, 0xD380);
    m68k_step(&cpu);
    assert(cpu.d_regs[1].l == 1);
    assert((cpu.sr & M68K_SR_Z) == 0);

    cpu.sr |= M68K_SR_Z;
    cpu.sr &= ~M68K_SR_X;

    cpu.d_regs[0].l = 0;
    cpu.d_regs[1].l = 0;
    m68k_write_16(&cpu, 2, 0xD380);
    m68k_step(&cpu);
    assert(cpu.d_regs[1].l == 0);
    assert((cpu.sr & M68K_SR_Z) != 0);

    cpu.sr &= ~M68K_SR_Z;
    cpu.sr &= ~M68K_SR_X;
    cpu.d_regs[0].l = 0;
    cpu.d_regs[1].l = 0;
    m68k_write_16(&cpu, 4, 0xD380);
    m68k_step(&cpu);
    assert((cpu.sr & M68K_SR_Z) == 0);

    printf("Regression: ADDX/SUBX Z-flag test passed!\n");
}

void test_regression_sbcd(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    cpu.d_regs[0].l = 0x01;
    cpu.d_regs[1].l = 0x10;
    cpu.sr &= ~M68K_SR_X;

    m68k_write_16(&cpu, 0, 0x8300);
    m68k_step(&cpu);
    assert((cpu.d_regs[1].l & 0xFF) == 0x09);

    cpu.d_regs[0].l = 0x01;
    cpu.d_regs[1].l = 0x00;
    cpu.sr &= ~M68K_SR_X;
    m68k_write_16(&cpu, 2, 0x8300);
    m68k_step(&cpu);
    assert((cpu.d_regs[1].l & 0xFF) == 0x99);
    assert((cpu.sr & M68K_SR_C) != 0);
    assert((cpu.sr & M68K_SR_X) != 0);

    printf("Regression: SBCD borrow test passed!\n");
}

void test_regression_nbcd(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    cpu.d_regs[0].l = 0x00;
    cpu.sr &= ~M68K_SR_X;

    m68k_write_16(&cpu, 0, 0x4800);
    m68k_step(&cpu);
    assert((cpu.d_regs[0].l & 0xFF) == 0x00);
    assert((cpu.sr & M68K_SR_C) == 0);

    cpu.d_regs[0].l = 0x01;
    cpu.sr &= ~M68K_SR_X;
    m68k_write_16(&cpu, 2, 0x4800);
    m68k_step(&cpu);
    assert((cpu.d_regs[0].l & 0xFF) == 0x99);
    assert((cpu.sr & M68K_SR_C) != 0);

    printf("Regression: NBCD test passed!\n");
}

void test_regression_stop_privilege(void) {
    M68kCpu cpu;
    u8 memory[4096];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    m68k_write_32(&cpu, 8 * 4, 0x300);

    cpu.sr = 0x0000;
    cpu.pc = 0x100;
    cpu.a_regs[7].l = 0x1000;

    m68k_write_16(&cpu, 0x100, 0x4E72);
    m68k_write_16(&cpu, 0x102, 0x2700);

    m68k_step(&cpu);

    assert(cpu.pc == 0x300);

    printf("Regression: STOP privilege test passed!\n");
}

void test_regression_ext_dispatch(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    cpu.d_regs[0].l = 0x00000080;

    m68k_write_16(&cpu, 0, 0x4880);
    m68k_step(&cpu);

    assert((cpu.d_regs[0].l & 0xFFFF) == 0xFF80);

    cpu.d_regs[1].l = 0x00008000;

    m68k_write_16(&cpu, 2, 0x48C1);
    m68k_step(&cpu);

    assert(cpu.d_regs[1].l == 0xFFFF8000);

    printf("Regression: EXT dispatch test passed!\n");
}

void test_regression_no_spurious_ea_read_on_write(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));
    m68k_set_wait_bus_callback(&cpu, regression_wait_bus_watch);

    cpu.a_regs[0].l = 0x200;
    watched_bus_address = 0x200;
    watched_bus_hits = 0;

    // MOVE.B #$12,(A0)
    m68k_write_16(&cpu, 0x0000, 0x10BC);
    m68k_write_16(&cpu, 0x0002, 0x0012);
    m68k_step(&cpu);

    assert(cpu.exception_thrown == 0);
    assert(memory[0x200] == 0x12);
    assert(watched_bus_hits == 1);

    m68k_set_wait_bus_callback(&cpu, NULL);
    printf("Regression: No spurious EA read on write test passed!\n");
}

void test_regression_stop_rte_resume_pc(void) {
    M68kCpu cpu;
    u8 memory[4096];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    cpu.pc = 0x100;
    cpu.sr = 0x2700;
    cpu.a_regs[7].l = 0x1000;
    cpu.ssp = 0x1000;

    // STOP #$2700
    m68k_write_16(&cpu, 0x100, 0x4E72);
    m68k_write_16(&cpu, 0x102, 0x2700);
    // IRQ7 autovector handler: RTE
    m68k_write_32(&cpu, 31 * 4, 0x300);
    m68k_write_16(&cpu, 0x300, 0x4E73);

    m68k_step(&cpu);
    assert(cpu.stopped == true);
    assert(cpu.pc == 0x104);

    m68k_set_irq(&cpu, 7);
    m68k_step(&cpu);
    assert(cpu.stopped == false);
    assert(cpu.pc == 0x300);

    m68k_set_irq(&cpu, 0);
    m68k_step(&cpu);
    assert(cpu.pc == 0x104);

    printf("Regression: STOP/RTE resume PC test passed!\n");
}

void test_regression_execute_wakes_stopped_cpu_on_irq(void) {
    M68kCpu cpu;
    u8 memory[4096];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    cpu.pc = 0x100;
    cpu.sr = 0x2700;
    cpu.a_regs[7].l = 0x1000;
    cpu.ssp = 0x1000;

    // STOP #$2700
    m68k_write_16(&cpu, 0x100, 0x4E72);
    m68k_write_16(&cpu, 0x102, 0x2700);
    m68k_write_32(&cpu, 31 * 4, 0x300);

    m68k_step(&cpu);
    assert(cpu.stopped == true);

    // Normalize cycle accounting before execute().
    m68k_end_timeslice(&cpu);

    m68k_set_irq(&cpu, 7);
    int cycles_used = m68k_execute(&cpu, 44);

    assert(cycles_used > 0);
    assert(cpu.stopped == false);
    assert(cpu.pc == 0x300);

    printf("Regression: execute() wakes stopped CPU on IRQ test passed!\n");
}

void test_regression_exception_guards_are_per_instance(void) {
    M68kCpu cpu1;
    M68kCpu cpu2;
    u8 memory1[256];
    u8 memory2[256];
    memset(memory1, 0, sizeof(memory1));
    memset(memory2, 0, sizeof(memory2));
    m68k_init(&cpu1, memory1, sizeof(memory1));
    m68k_init(&cpu2, memory2, sizeof(memory2));

    cpu1.sr = 0x2700;
    cpu2.sr = 0x2700;
    cpu1.a_regs[7].l = 0x80;
    cpu2.a_regs[7].l = 0x80;
    cpu1.ssp = 0x80;
    cpu2.ssp = 0x80;

    m68k_write_32(&cpu1, 2 * 4, 0x40);
    m68k_write_32(&cpu2, 2 * 4, 0x40);

    nested_exception_cpu = &cpu2;
    m68k_set_pc_changed_callback(&cpu1, regression_nested_exception_cb);
    m68k_read_16(&cpu1, 0x1000);

    m68k_set_pc_changed_callback(&cpu1, NULL);
    nested_exception_cpu = NULL;

    assert(cpu1.exception_thrown == 2);
    assert(cpu2.exception_thrown == 2);

    printf("Regression: Exception guards are per-instance test passed!\n");
}

void test_regression_masked_irq_does_not_exit_stop(void) {
    M68kCpu cpu;
    u8 memory[4096];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    cpu.pc = 0x100;
    cpu.sr = 0x2700;
    cpu.a_regs[7].l = 0x1000;
    cpu.ssp = 0x1000;

    m68k_write_16(&cpu, 0x100, 0x4E72);
    m68k_write_16(&cpu, 0x102, 0x2700);
    m68k_write_16(&cpu, 0x104, 0x4E71);

    m68k_step(&cpu);
    assert(cpu.stopped == true);
    assert(cpu.pc == 0x104);

    m68k_set_irq(&cpu, 1);
    m68k_step(&cpu);

    assert(cpu.stopped == true);
    assert(cpu.pc == 0x104);
    assert(cpu.exception_thrown == 0);

    printf("Regression: Masked IRQ does not exit STOP test passed!\n");
}

void test_regression_interrupt_stacks_original_sr(void) {
    M68kCpu cpu;
    u8 memory[4096];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    cpu.pc = 0x100;
    cpu.sr = 0x2000;
    cpu.a_regs[7].l = 0x1000;
    cpu.ssp = 0x1000;

    m68k_write_16(&cpu, 0x100, 0x4E71);
    m68k_write_32(&cpu, (24 + 4) * 4, 0x500);

    m68k_set_irq(&cpu, 4);
    m68k_step(&cpu);

    assert(cpu.pc == 0x500);
    assert(cpu.a_regs[7].l == 0x0FFA);

    u16 saved_sr = ((u16)memory[cpu.a_regs[7].l] << 8) | memory[cpu.a_regs[7].l + 1];
    assert(saved_sr == 0x2000);
    assert((cpu.sr & 0x2700) == 0x2400);

    printf("Regression: Interrupt stacks original SR test passed!\n");
}

void test_regression_clr_illegal_mode_traps(void) {
    M68kCpu cpu;
    u8 memory[4096];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    cpu.pc = 0x0000;
    cpu.sr = 0x2700;
    cpu.a_regs[0].l = 0x2222;
    cpu.a_regs[7].l = 0x1000;
    cpu.ssp = 0x1000;

    m68k_write_32(&cpu, 4 * 4, 0x300);
    m68k_write_16(&cpu, 0x0000, 0x4248);

    m68k_step(&cpu);

    assert(cpu.exception_thrown == 4);
    assert(cpu.pc == 0x300);
    assert(m68k_read_16(&cpu, 0x0000) == 0x4248);

    printf("Regression: CLR illegal mode traps test passed!\n");
}

static void dummy_reset_cb(M68kCpu* cpu) { (void)cpu; }

void test_regression_set_context_preserves_callbacks(void) {
    M68kCpu cpu1;
    M68kCpu cpu2;
    u8 memory1[1024];
    u8 memory2[1024];
    memset(memory1, 0, sizeof(memory1));
    memset(memory2, 0, sizeof(memory2));
    m68k_init(&cpu1, memory1, sizeof(memory1));
    m68k_init(&cpu2, memory2, sizeof(memory2));

    m68k_set_reset_callback(&cpu2, dummy_reset_cb);

    cpu1.d_regs[0].l = 0xCAFE;
    cpu1.pc = 0x200;
    cpu1.sr = 0x2700;

    unsigned int ctx_size = m68k_context_size();
    u8* buf = malloc(ctx_size);
    m68k_get_context(&cpu1, buf);
    m68k_set_context(&cpu2, buf);
    free(buf);

    assert(cpu2.d_regs[0].l == 0xCAFE);
    assert(cpu2.pc == 0x200);
    assert(cpu2.memory == memory2);
    assert(cpu2.reset_cb == dummy_reset_cb);

    printf("Regression: set_context preserves callbacks test passed!\n");
}

void test_regression_ori_ccr_preserves_upper_bits(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    cpu.sr = 0x0000;
    // ORI to CCR: bits outside CCR (5-7) are ignored.
    m68k_write_16(&cpu, 0, 0x003C);
    m68k_write_16(&cpu, 2, 0x00E0);
    m68k_step(&cpu);
    assert((cpu.sr & 0x00FF) == 0x00);

    printf("Regression: ORI to CCR preserves upper bits test passed!\n");
}

void test_regression_eori_ccr_preserves_upper_bits(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    cpu.sr = 0x00FF;
    // EORI to CCR: bits outside CCR (5-7) are ignored.
    m68k_write_16(&cpu, 0, 0x0A3C);
    m68k_write_16(&cpu, 2, 0x00E0);
    m68k_step(&cpu);
    assert((cpu.sr & 0x00FF) == 0xFF);

    printf("Regression: EORI to CCR preserves upper bits test passed!\n");
}

void test_regression_divu_overflow_n_flag(void) {
    M68kCpu cpu;
    u8 memory[4096];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));
    cpu.a_regs[7].l = 0x1000;

    m68k_write_32(&cpu, 5 * 4, 0x300);

    // DIVU.W D0, D1: D1 / D0
    // D1 = 0x00020000 (131072), D0 = 1 => quotient = 131072 > 0xFFFF -> overflow
    cpu.d_regs[0].l = 1;
    cpu.d_regs[1].l = 0x00020000;
    cpu.sr = 0;
    // DIVU D0, D1: 1000 001 011 000 000 = 0x82C0
    m68k_write_16(&cpu, 0, 0x82C0);
    m68k_step(&cpu);

    assert((cpu.sr & M68K_SR_V) != 0);
    // 68000 sets N alongside V on divide overflow.
    assert((cpu.sr & M68K_SR_N) != 0);

    printf("Regression: DIVU overflow N flag test passed!\n");
}

void test_regression_divs_overflow_n_flag(void) {
    M68kCpu cpu;
    u8 memory[4096];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));
    cpu.a_regs[7].l = 0x1000;

    m68k_write_32(&cpu, 5 * 4, 0x300);

    // DIVS.W D0, D1: D1 / D0
    // D1 = 0x00020000 (131072 signed), D0 = 1 => quotient = 131072, overflows s16
    cpu.d_regs[0].l = 1;
    cpu.d_regs[1].l = 0x00020000;
    cpu.sr = 0;
    // DIVS D0, D1: 1000 001 111 000 000 = 0x83C0
    m68k_write_16(&cpu, 0, 0x83C0);
    m68k_step(&cpu);

    assert((cpu.sr & M68K_SR_V) != 0);
    // 68000 sets N alongside V on divide overflow.
    assert((cpu.sr & M68K_SR_N) != 0);

    printf("Regression: DIVS overflow N flag test passed!\n");
}

void test_regression_chk_only_modifies_n(void) {
    M68kCpu cpu;
    u8 memory[4096];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));
    cpu.a_regs[7].l = 0x1000;
    cpu.sr = 0x2700;

    m68k_write_32(&cpu, 6 * 4, 0x500);

    // CHK D0, D1: 0100 001 110 000 000 = 0x4380
    // D1 = 5 (src), D0 = 10 (bound) => 5 >= 0 && 5 <= 10 => no exception
    cpu.d_regs[0].l = 10;
    cpu.d_regs[1].l = 5;
    cpu.sr = 0x2700 | M68K_SR_Z | M68K_SR_V | M68K_SR_C;
    m68k_write_16(&cpu, 0, 0x4380);
    m68k_step(&cpu);

    // CHK updates N and clears Z/V/C while preserving X.
    assert((cpu.sr & M68K_SR_Z) == 0);
    assert((cpu.sr & M68K_SR_V) == 0);
    assert((cpu.sr & M68K_SR_C) == 0);
    assert((cpu.sr & M68K_SR_N) == 0);

    printf("Regression: CHK only modifies N test passed!\n");
}

void test_regression_dbcc_cycle_count(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    /* DBRA D0, loop back to start with D0=1 => two iterations */
    cpu.d_regs[0].l = 1;
    /* 51C8 FFFE = DBF D0, displacement -2 from ext word => target 0x0000 */
    m68k_write_16(&cpu, 0, 0x51C8);
    m68k_write_16(&cpu, 2, 0xFFFE);
    m68k_end_timeslice(&cpu);

    /* First iteration: branch taken (counter 1->0, not expired) = 10 cycles */
    int cycles1 = m68k_execute(&cpu, 10);
    assert(cycles1 == 10);
    assert(cpu.pc == 0x0000);
    assert((cpu.d_regs[0].l & 0xFFFF) == 0);

    /* Second iteration: counter 0->FFFF, expired = 14 cycles */
    int cycles2 = m68k_execute(&cpu, 14);
    assert(cycles2 == 14);
    assert(cpu.pc == 0x0004);
    assert((cpu.d_regs[0].l & 0xFFFF) == 0xFFFF);

    printf("Regression: DBcc cycle count test passed!\n");
}

void test_regression_bcc_not_taken_cycles(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    /* BEQ.B $+4 when Z=0 (not taken) should cost 8 cycles */
    cpu.sr = 0x2700 & ~M68K_SR_Z; /* Z clear */
    /* 6702 = BEQ.B $+4 (byte displacement 2) */
    m68k_write_16(&cpu, 0, 0x6702);
    m68k_write_16(&cpu, 2, 0x4E71); /* NOP as fallthrough */
    m68k_end_timeslice(&cpu);

    int cycles = m68k_execute(&cpu, 8);
    assert(cycles == 8);
    assert(cpu.pc == 0x0002); /* fell through, not branched */

    printf("Regression: Bcc not-taken cycles test passed!\n");
}

void test_regression_bsr_cycles(void) {
    M68kCpu cpu;
    u8 memory[4096];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));
    cpu.a_regs[7].l = 0x1000;
    cpu.ssp = 0x1000;

    /* BSR.B $+8 (byte displacement 6) should cost 18 cycles */
    /* 6106 = BSR.B displacement=6 => target = PC+2+6 = 8 */
    m68k_write_16(&cpu, 0, 0x6106);
    m68k_write_16(&cpu, 8, 0x4E71); /* NOP at target */
    m68k_end_timeslice(&cpu);

    int cycles = m68k_execute(&cpu, 18);
    assert(cycles == 18);
    assert(cpu.pc == 0x0008); /* branched to target */

    printf("Regression: BSR cycles test passed!\n");
}

void test_regression_scc_register_cycles(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    /* ST D0 (condition true = always) should cost 6 cycles */
    /* 50C0 = ST D0 */
    m68k_write_16(&cpu, 0, 0x50C0);
    m68k_end_timeslice(&cpu);
    int cycles_true = m68k_execute(&cpu, 6);
    assert(cycles_true == 6);
    assert((cpu.d_regs[0].l & 0xFF) == 0xFF);

    /* SF D1 (condition false = never) should cost 4 cycles */
    /* 51C1 = SF D1 */
    m68k_write_16(&cpu, 2, 0x51C1);
    m68k_end_timeslice(&cpu);
    int cycles_false = m68k_execute(&cpu, 4);
    assert(cycles_false == 4);
    assert((cpu.d_regs[1].l & 0xFF) == 0x00);

    printf("Regression: Scc register cycles test passed!\n");
}

void test_regression_addq_long_dn_cycles(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    /* ADDQ.L #1,D0 should cost 8 cycles (long to Dn) */
    /* 5280 = ADDQ.L #1,D0 */
    m68k_write_16(&cpu, 0, 0x5280);
    m68k_end_timeslice(&cpu);
    int cycles = m68k_execute(&cpu, 8);
    assert(cycles == 8);
    assert(cpu.d_regs[0].l == 1);

    printf("Regression: ADDQ.L Dn cycles test passed!\n");
}

void test_regression_subq_an_cycles(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));
    cpu.a_regs[0].l = 0x100;

    /* SUBQ.W #1,A0 should cost 8 cycles (any size to An) */
    /* 5348 = SUBQ.W #1,A0 */
    m68k_write_16(&cpu, 0, 0x5348);
    m68k_end_timeslice(&cpu);
    int cycles = m68k_execute(&cpu, 8);
    assert(cycles == 8);
    assert(cpu.a_regs[0].l == 0xFF);

    printf("Regression: SUBQ An cycles test passed!\n");
}

void test_regression_shift_register_cycles(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));
    cpu.d_regs[0].l = 0xFF;

    /* ASL.W #4,D0 should cost 6 + 2*4 = 14 cycles */
    /* E940 = ASL.W #4,D0 */
    m68k_write_16(&cpu, 0, 0xE940);
    m68k_end_timeslice(&cpu);
    int cycles = m68k_execute(&cpu, 14);
    assert(cycles == 14);
    assert((cpu.d_regs[0].l & 0xFFFF) == 0x0FF0);

    printf("Regression: Shift register cycles test passed!\n");
}

static int clr_read_hit = 0;
static u8 clr_read_value = 0;

static u8 clr_test_read8(M68kCpu* cpu, u32 address) {
    (void)cpu;
    if (address == 0x200) {
        clr_read_hit++;
        return clr_read_value;
    }
    return 0;
}

static void clr_test_write8(M68kCpu* cpu, u32 address, u8 value) {
    (void)cpu;
    (void)address;
    (void)value;
}

static u16 clr_test_read16(M68kCpu* cpu, u32 address) {
    (void)cpu;
    if (address == 0x200) {
        clr_read_hit++;
        return clr_read_value;
    }
    /* Instruction fetches from ROM area */
    if (address < 0x100) {
        return (u16)(cpu->memory[address] << 8) | cpu->memory[address + 1];
    }
    return 0;
}

static void clr_test_write16(M68kCpu* cpu, u32 address, u16 value) {
    (void)cpu;
    (void)address;
    (void)value;
}

void test_regression_clr_memory_reads_before_write(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    m68k_set_read8_callback(&cpu, clr_test_read8);
    m68k_set_write8_callback(&cpu, clr_test_write8);
    m68k_set_read16_callback(&cpu, clr_test_read16);
    m68k_set_write16_callback(&cpu, clr_test_write16);

    /* CLR.B $200 should read address $200 before writing 0 (68000 behavior) */
    /* 4239 0000 0200 = CLR.B $00000200.L */
    cpu.memory[0] = 0x42;
    cpu.memory[1] = 0x39;
    cpu.memory[2] = 0x00;
    cpu.memory[3] = 0x00;
    cpu.memory[4] = 0x02;
    cpu.memory[5] = 0x00;
    clr_read_hit = 0;
    clr_read_value = 0x42;

    m68k_step(&cpu);

    /* The read callback should have been hit for the read-before-write */
    assert(clr_read_hit >= 1);

    m68k_set_read8_callback(&cpu, NULL);
    m68k_set_write8_callback(&cpu, NULL);
    m68k_set_read16_callback(&cpu, NULL);
    m68k_set_write16_callback(&cpu, NULL);

    printf("Regression: CLR memory reads before write test passed!\n");
}

void test_regression_movem_predec_writes_initial_an(void) {
    M68kCpu cpu;
    u8 memory[4096];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    /* MOVEM.L A0,-(A0): should write the INITIAL value of A0, not decremented */
    cpu.a_regs[0].l = 0x200;

    /* 48E0 0080 encodes MOVEM.L A0,-(A0). The reversed mask uses bit 7 for A0. */
    m68k_write_16(&cpu, 0, 0x48E0);
    m68k_write_16(&cpu, 2, 0x0080);
    m68k_step(&cpu);

    /* A0 should now be 0x1FC (decremented by 4 for one long register) */
    assert(cpu.a_regs[0].l == 0x1FC);

    /* The value written to memory at 0x1FC should be the INITIAL 0x200, not 0x1FC */
    u32 stored = ((u32)memory[0x1FC] << 24) | ((u32)memory[0x1FD] << 16) |
                 ((u32)memory[0x1FE] << 8) | (u32)memory[0x1FF];
    assert(stored == 0x200);

    printf("Regression: MOVEM predec writes initial An test passed!\n");
}

void test_regression_move_predec_dest_cycles(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    int before, after, cycles;

    /* MOVE.W D0,-(A0): 8 M68K cycles per M68000 manual.
     * The -(An) destination overlaps the predecrement with the write,
     * saving 2 cycles vs the generic EA table cost. */
    cpu.d_regs[0].l = 0x1234;
    cpu.a_regs[0].l = 0x200;

    /* 3100 = MOVE.W D0,-(A0) */
    m68k_write_16(&cpu, 0, 0x3100);

    before = m68k_cycles_run(&cpu);
    m68k_step(&cpu);
    after = m68k_cycles_run(&cpu);
    cycles = after - before;
    assert(cycles == 8);
    assert(cpu.a_regs[0].l == 0x1FE);
    assert(m68k_read_16(&cpu, 0x1FE) == 0x1234);

    /* MOVE.L D0,-(A0): 12 M68K cycles per M68000 manual. */
    cpu.pc = 0;
    cpu.a_regs[0].l = 0x200;
    m68k_write_16(&cpu, 0, 0x2100);

    before = m68k_cycles_run(&cpu);
    m68k_step(&cpu);
    cycles = m68k_cycles_run(&cpu) - before;
    assert(cycles == 12);

    /* MOVE.W (A1),-(A0): 12 M68K cycles per M68000 manual.
     * Opcode: 00 11 000 100 010 001 = 0x3111 */
    cpu.pc = 0;
    cpu.a_regs[0].l = 0x200;
    cpu.a_regs[1].l = 0x100;
    m68k_write_16(&cpu, 0x100, 0x5678);
    m68k_write_16(&cpu, 0, 0x3111);

    before = m68k_cycles_run(&cpu);
    m68k_step(&cpu);
    cycles = m68k_cycles_run(&cpu) - before;
    assert(cycles == 12);

    printf("Regression: MOVE predecrement destination cycle count test passed!\n");
}

void test_regression_write_oob_triggers_bus_error(void) {
    M68kCpu cpu;
    u8 memory[256];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));
    cpu.sr = 0x2700;
    cpu.a_regs[7].l = 0x80;

    m68k_write_32(&cpu, 2 * 4, 0x40);

    // Write to address beyond memory_size should trigger bus error
    m68k_write_8(&cpu, 0x200, 0x42);
    assert(cpu.exception_thrown == 2);

    printf("Regression: Write OOB triggers bus error test passed!\n");
}

static u32 captured_fetch_addr = 0;

static u16 regression_capture_fetch_cb(M68kCpu* cpu, u32 address) {
    (void)cpu;
    captured_fetch_addr = address;
    return 0x4E71; /* NOP */
}

static u16 regression_flat_read16_cb(M68kCpu* cpu, u32 address) {
    if (address + 1 < cpu->memory_size) {
        return (u16)((cpu->memory[address] << 8) | cpu->memory[address + 1]);
    }
    return 0;
}

static int regression_wait_two_cycles(M68kCpu* cpu, u32 address, M68kSize size, bool is_write) {
    (void)cpu;
    (void)address;
    (void)size;
    (void)is_write;
    return 2;
}

void test_regression_group0_abort_after_prior_exception(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    m68k_write_32(&cpu, 0x00, 0x8000);   /* initial SSP */
    m68k_write_32(&cpu, 0x04, 0x1000);   /* initial PC */
    m68k_write_32(&cpu, 3 * 4, 0x4000);  /* address error handler */
    m68k_write_32(&cpu, 32 * 4, 0x2000); /* TRAP #0 handler */
    m68k_reset(&cpu);

    m68k_write_16(&cpu, 0x1000, 0x4E40); /* TRAP #0 */
    m68k_write_16(&cpu, 0x2000, 0x3010); /* MOVE.W (A0),D0 with odd A0 */
    cpu.a_regs[0].l = 0x2001;
    cpu.d_regs[0].l = 0xDEADBEEF;

    m68k_step(&cpu);
    assert(cpu.pc == 0x2000);

    /* The address error must abort the MOVE even though an earlier
     * exception was taken in a previous step. */
    m68k_step(&cpu);
    assert(cpu.pc == 0x4000);
    assert(cpu.d_regs[0].l == 0xDEADBEEF);

    printf("Regression: group-0 abort after prior exception test passed!\n");
}

void test_regression_illegal_4afc_traps(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    m68k_write_32(&cpu, 0x00, 0x8000);
    m68k_write_32(&cpu, 0x04, 0x1000);
    m68k_write_32(&cpu, 4 * 4, 0x3000); /* illegal instruction handler */
    m68k_reset(&cpu);

    m68k_write_16(&cpu, 0x1000, 0x4AFC); /* ILLEGAL */
    m68k_write_16(&cpu, 0x1002, 0x00AB);
    cpu.d_regs[0].l = 0x11111111;
    m68k_step(&cpu);

    assert(cpu.pc == 0x3000);
    assert(cpu.d_regs[0].l == 0x11111111);
    /* The stacked return address is the ILLEGAL instruction itself. */
    assert(m68k_read_32(&cpu, cpu.a_regs[7].l + 2) == 0x1000);

    printf("Regression: ILLEGAL 0x4AFC traps test passed!\n");
}

void test_regression_tas_invalid_ea_traps(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    m68k_write_32(&cpu, 0x00, 0x8000);
    m68k_write_32(&cpu, 0x04, 0x1000);
    m68k_write_32(&cpu, 4 * 4, 0x3000);
    m68k_reset(&cpu);

    m68k_write_16(&cpu, 0x1000, 0x4AC8); /* TAS A0 (invalid EA) */
    cpu.a_regs[0].l = 0x12345678;
    u8 before = memory[0];
    m68k_step(&cpu);

    assert(cpu.pc == 0x3000);
    assert(memory[0] == before); /* no stray write to address 0 */

    printf("Regression: TAS invalid EA traps test passed!\n");
}

void test_regression_set_context_preserves_memory_callbacks(void) {
    M68kCpu cpu1;
    M68kCpu cpu2;
    u8 memory1[1024];
    u8 memory2[1024];
    memset(memory1, 0, sizeof(memory1));
    memset(memory2, 0, sizeof(memory2));
    m68k_init(&cpu1, memory1, sizeof(memory1));
    m68k_init(&cpu2, memory2, sizeof(memory2));

    m68k_set_read16_callback(&cpu2, regression_flat_read16_cb);
    m68k_set_write8_callback(&cpu2, NULL);

    unsigned int ctx_size = m68k_context_size();
    u8* buf = malloc(ctx_size);
    m68k_get_context(&cpu1, buf); /* cpu1 has no callbacks installed */
    m68k_set_context(&cpu2, buf);
    free(buf);

    assert(cpu2.read16_cb == regression_flat_read16_cb);

    printf("Regression: set_context preserves memory callbacks test passed!\n");
}

void test_regression_fetch_callback_gets_masked_address(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    m68k_set_read16_callback(&cpu, regression_capture_fetch_cb);
    cpu.pc = 0xFF000100; /* upper byte must be masked off the bus */
    captured_fetch_addr = 0xFFFFFFFF;
    m68k_step(&cpu);

    assert(captured_fetch_addr == 0x00000100);

    printf("Regression: fetch callback gets masked address test passed!\n");
}

void test_regression_movem_mem_to_reg_no_spurious_read(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    m68k_write_16(&cpu, 0x1000, 0x4CD0); /* MOVEM.L (A0),D0-D1 */
    m68k_write_16(&cpu, 0x1002, 0x0003);
    m68k_write_32(&cpu, 0x2000, 0xAAAAAAAA);
    m68k_write_32(&cpu, 0x2004, 0xBBBBBBBB);
    cpu.pc = 0x1000;
    cpu.a_regs[0].l = 0x2000;

    watched_bus_address = 0x2000;
    watched_bus_hits = 0;
    m68k_set_wait_bus_callback(&cpu, regression_wait_bus_watch);
    m68k_step(&cpu);
    m68k_set_wait_bus_callback(&cpu, NULL);

    assert(cpu.d_regs[0].l == 0xAAAAAAAA);
    assert(cpu.d_regs[1].l == 0xBBBBBBBB);
    assert(cpu.a_regs[0].l == 0x2000);
    /* The first element must be read exactly once. */
    assert(watched_bus_hits == 1);

    printf("Regression: MOVEM mem-to-reg no spurious read test passed!\n");
}

void test_regression_odd_data_access_with_callback_raises_address_error(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    m68k_write_32(&cpu, 0x00, 0x8000);
    m68k_write_32(&cpu, 0x04, 0x1000);
    m68k_write_32(&cpu, 3 * 4, 0x4000); /* address error handler */
    m68k_reset(&cpu);

    m68k_write_16(&cpu, 0x1000, 0x3010); /* MOVE.W (A0),D0 with odd A0 */
    cpu.a_regs[0].l = 0x2001;
    cpu.d_regs[0].l = 0xDEADBEEF;

    m68k_set_read16_callback(&cpu, regression_flat_read16_cb);
    m68k_step(&cpu);
    m68k_set_read16_callback(&cpu, NULL);

    assert(cpu.pc == 0x4000);
    assert(cpu.d_regs[0].l == 0xDEADBEEF);

    printf("Regression: odd data access with callback raises address error test passed!\n");
}

void test_regression_alu_long_abs_source_cycles(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    /* ADD.L $2000.W,D0: 6 base + 12 EA = 18 cycles on hardware. */
    m68k_write_16(&cpu, 0x1000, 0xD0B8);
    m68k_write_16(&cpu, 0x1002, 0x2000);
    cpu.pc = 0x1000;
    m68k_end_timeslice(&cpu);

    int cycles = m68k_execute(&cpu, 18);
    assert(cpu.pc == 0x1004);
    assert(cycles == 18);

    printf("Regression: ADD.L absolute source cycles test passed!\n");
}

void test_regression_control_flow_ea_cycles(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    /* LEA (A0),A1 = 4 cycles */
    m68k_write_16(&cpu, 0x1000, 0x43D0);
    cpu.pc = 0x1000;
    cpu.a_regs[0].l = 0x2000;
    m68k_end_timeslice(&cpu);
    int cycles = m68k_execute(&cpu, 4);
    assert(cpu.a_regs[1].l == 0x2000);
    assert(cycles == 4);

    /* JMP 256(A0) = 10 cycles */
    memset(memory, 0, sizeof(memory));
    m68k_write_16(&cpu, 0x1000, 0x4EE8);
    m68k_write_16(&cpu, 0x1002, 0x0100);
    cpu.pc = 0x1000;
    cpu.a_regs[0].l = 0x2000;
    m68k_end_timeslice(&cpu);
    cycles = m68k_execute(&cpu, 10);
    assert(cpu.pc == 0x2100);
    assert(cycles == 10);

    /* JSR (A0) = 16 cycles */
    memset(memory, 0, sizeof(memory));
    m68k_write_16(&cpu, 0x1000, 0x4E90);
    cpu.pc = 0x1000;
    cpu.a_regs[0].l = 0x2000;
    cpu.a_regs[7].l = 0x8000;
    m68k_end_timeslice(&cpu);
    cycles = m68k_execute(&cpu, 16);
    assert(cpu.pc == 0x2000);
    assert(cycles == 16);

    /* PEA (A0) = 12 cycles */
    memset(memory, 0, sizeof(memory));
    m68k_write_16(&cpu, 0x1000, 0x4850);
    cpu.pc = 0x1000;
    cpu.a_regs[0].l = 0x2000;
    cpu.a_regs[7].l = 0x8000;
    m68k_end_timeslice(&cpu);
    cycles = m68k_execute(&cpu, 12);
    assert(m68k_read_32(&cpu, 0x7FFC) == 0x2000);
    assert(cycles == 12);

    printf("Regression: control flow EA cycles test passed!\n");
}

void test_regression_disasm_cmpi_eori(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    m68k_write_16(&cpu, 0x100, 0x0C40); /* CMPI.W #$1234,D0 */
    m68k_write_16(&cpu, 0x102, 0x1234);
    m68k_write_16(&cpu, 0x104, 0x0A40); /* EORI.W #$1234,D0 */
    m68k_write_16(&cpu, 0x106, 0x1234);

    char buf[128];
    m68k_disasm(&cpu, 0x100, buf, sizeof(buf));
    assert(strstr(buf, "CMPI") != NULL);
    m68k_disasm(&cpu, 0x104, buf, sizeof(buf));
    assert(strstr(buf, "EORI") != NULL);

    printf("Regression: disasm CMPI/EORI test passed!\n");
}

void test_regression_disasm_is_side_effect_free(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    m68k_write_16(&cpu, 0x100, 0x4E71); /* NOP */
    m68k_set_wait_bus_callback(&cpu, regression_wait_two_cycles);

    char buf[128];
    int cycles_before = m68k_cycles_remaining(&cpu);
    m68k_disasm(&cpu, 0x100, buf, sizeof(buf));
    assert(m68k_cycles_remaining(&cpu) == cycles_before);
    m68k_set_wait_bus_callback(&cpu, NULL);

    /* Disassembling past the end of memory must not fault the CPU. */
    u32 sp_before = cpu.a_regs[7].l;
    u32 pc_before = cpu.pc;
    m68k_disasm(&cpu, 0x20000, buf, sizeof(buf));
    assert(cpu.a_regs[7].l == sp_before);
    assert(cpu.pc == pc_before);
    assert(cpu.exception_thrown == 0);

    printf("Regression: disasm is side-effect free test passed!\n");
}

void test_regression_shift_memory_invalid_mode_traps(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    m68k_write_32(&cpu, 0x00, 0x8000);
    m68k_write_32(&cpu, 0x04, 0x1000);
    m68k_write_32(&cpu, 4 * 4, 0x3000);
    m68k_reset(&cpu);

    m68k_write_16(&cpu, 0x1000, 0xE0C0); /* memory-form ASR with mode 0 (invalid) */
    cpu.d_regs[0].l = 0xFFFF;
    u8 before0 = memory[0];
    u8 before1 = memory[1];
    m68k_step(&cpu);

    assert(cpu.pc == 0x3000);
    assert(memory[0] == before0); /* no stray write to address 0 */
    assert(memory[1] == before1);

    printf("Regression: shift memory invalid mode traps test passed!\n");
}

static u32 captured_pc_change = 0;

static void regression_pc_changed_cb(M68kCpu* cpu, u32 new_pc) {
    (void)cpu;
    captured_pc_change = new_pc;
}

static int regression_autovector_ack_cb(M68kCpu* cpu, int level) {
    (void)cpu;
    (void)level;
    return (int)M68K_INT_ACK_AUTOVECTOR;
}

void test_regression_loader_oob_is_harmless(void) {
    M68kCpu cpu;
    u8 memory[256];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));
    cpu.sr = 0x2700;
    cpu.a_regs[7].l = 0x80;
    m68k_set_pc_changed_callback(&cpu, regression_pc_changed_cb);
    captured_pc_change = 0;

    const char* filename = "test_oob.srec";
    FILE* f = fopen(filename, "w");
    assert(f != NULL);
    fprintf(f, "S1040080ABD0\n");   /* one byte 0xAB at 0x80 (in range) */
    fprintf(f, "S10502001234B2\n"); /* two bytes at 0x200 (out of range) */
    fprintf(f, "S9030010EC\n");     /* entry point 0x10 */
    fclose(f);

    bool success = m68k_load_srec(&cpu, filename);
    remove(filename);

    assert(success);
    assert(memory[0x80] == 0xAB);
    /* Out-of-range records must not run the CPU bus-error machinery. */
    assert(cpu.exception_thrown == 0);
    assert(cpu.a_regs[7].l == 0x80);
    /* The entry point goes through m68k_set_pc, so the hook fires. */
    assert(cpu.pc == 0x10);
    assert(captured_pc_change == 0x10);

    const char* binname = "test_oob.bin";
    f = fopen(binname, "wb");
    assert(f != NULL);
    u8 data[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    fwrite(data, 1, sizeof(data), f);
    fclose(f);

    success = m68k_load_bin(&cpu, binname, 0xFC, NULL); /* runs past the 256-byte end */
    remove(binname);

    assert(success);
    assert(memory[0xFC] == 1);
    assert(memory[0xFF] == 4);
    assert(cpu.exception_thrown == 0);
    assert(cpu.a_regs[7].l == 0x80);

    printf("Regression: loader out-of-range is harmless test passed!\n");
}

void test_regression_irq_level_triggered_with_ack_callback(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));
    m68k_set_int_ack_callback(&cpu, regression_autovector_ack_cb);

    cpu.pc = 0x100;
    cpu.sr = 0x2000; /* supervisor, mask 0 */
    cpu.a_regs[7].l = 0x1000;
    cpu.ssp = 0x1000;

    m68k_write_16(&cpu, 0x100, 0x4E71); /* NOP */
    m68k_write_16(&cpu, 0x102, 0x4E71); /* NOP */
    m68k_write_32(&cpu, 28 * 4, 0x500); /* level 4 autovector */
    m68k_write_16(&cpu, 0x500, 0x4E73); /* RTE */

    m68k_set_irq(&cpu, 4);
    m68k_step(&cpu);
    assert(cpu.pc == 0x500);
    /* With an INT ACK callback the line is level-held until the host
     * clears it. */
    assert(cpu.irq_level == 4);

    m68k_step(&cpu); /* RTE, mask drops back to 0 */
    assert(cpu.pc == 0x100);

    m68k_step(&cpu); /* line still asserted: interrupt taken again */
    assert(cpu.pc == 0x500);

    m68k_set_irq(&cpu, 0);
    m68k_step(&cpu); /* RTE */
    m68k_step(&cpu); /* NOP runs, no further interrupt */
    assert(cpu.pc == 0x102);

    printf("Regression: level-triggered IRQ with ACK callback test passed!\n");
}

void test_regression_nmi_is_edge_triggered(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));
    m68k_set_int_ack_callback(&cpu, regression_autovector_ack_cb);

    cpu.pc = 0x100;
    cpu.sr = 0x2000; /* supervisor, mask 0 */
    cpu.a_regs[7].l = 0x1000;
    cpu.ssp = 0x1000;

    m68k_write_16(&cpu, 0x100, 0x4E71); /* NOP */
    m68k_write_16(&cpu, 0x102, 0x4E71); /* NOP */
    m68k_write_32(&cpu, 31 * 4, 0x600); /* level 7 autovector */
    m68k_write_16(&cpu, 0x600, 0x4E73); /* RTE */

    m68k_set_irq(&cpu, 7);
    m68k_step(&cpu);
    assert(cpu.pc == 0x600);
    assert(cpu.irq_level == 7); /* line still held */

    m68k_step(&cpu); /* RTE, mask drops back to 0 */
    assert(cpu.pc == 0x100);

    /* A held level 7 line must not retrigger without a new edge. */
    m68k_step(&cpu);
    assert(cpu.pc == 0x102);

    /* A new 0 -> 7 transition triggers again. */
    m68k_set_irq(&cpu, 0);
    m68k_set_irq(&cpu, 7);
    m68k_step(&cpu);
    assert(cpu.pc == 0x600);

    printf("Regression: NMI is edge triggered test passed!\n");
}

void test_regression_irq_autoclear_without_ack_callback(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    cpu.pc = 0x100;
    cpu.sr = 0x2000;
    cpu.a_regs[7].l = 0x1000;
    cpu.ssp = 0x1000;

    m68k_write_16(&cpu, 0x100, 0x4E71);
    m68k_write_32(&cpu, 28 * 4, 0x500);

    m68k_set_irq(&cpu, 4);
    m68k_step(&cpu);
    assert(cpu.pc == 0x500);
    /* Without an INT ACK callback the request clears automatically. */
    assert(cpu.irq_level == 0);

    printf("Regression: IRQ auto-clear without ACK callback test passed!\n");
}

void test_regression_movem_cycles(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    /* MOVEM.L (A0),D0-D1 = 12 + 8 * 2 = 28 cycles */
    m68k_write_16(&cpu, 0x1000, 0x4CD0);
    m68k_write_16(&cpu, 0x1002, 0x0003);
    cpu.pc = 0x1000;
    cpu.a_regs[0].l = 0x2000;
    m68k_end_timeslice(&cpu);
    int cycles = m68k_execute(&cpu, 28);
    assert(cycles == 28);

    /* MOVEM.W D0-D3,-(A0) = 8 + 4 * 4 = 24 cycles */
    memset(memory, 0, sizeof(memory));
    m68k_write_16(&cpu, 0x1000, 0x48A0);
    m68k_write_16(&cpu, 0x1002, 0xF000);
    cpu.pc = 0x1000;
    cpu.a_regs[0].l = 0x2000;
    m68k_end_timeslice(&cpu);
    cycles = m68k_execute(&cpu, 24);
    assert(cpu.a_regs[0].l == 0x2000 - 8);
    assert(cycles == 24);

    /* MOVEM.W $2000.W,D0 = 16 + 4 = 20 cycles */
    memset(memory, 0, sizeof(memory));
    m68k_write_16(&cpu, 0x1000, 0x4CB8);
    m68k_write_16(&cpu, 0x1002, 0x0001);
    m68k_write_16(&cpu, 0x1004, 0x2000);
    cpu.pc = 0x1000;
    m68k_end_timeslice(&cpu);
    cycles = m68k_execute(&cpu, 20);
    assert(cpu.pc == 0x1006);
    assert(cycles == 20);

    printf("Regression: MOVEM cycles test passed!\n");
}

void test_regression_exception_latch_is_per_instruction(void) {
    M68kCpu cpu;
    u8 memory[4096];
    int cycles;

    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    cpu.sr = 0x2000;
    cpu.a_regs[7].l = 0x1000;
    cpu.ssp = 0x1000;

    m68k_write_32(&cpu, 5 * 4, 0x300);        /* zero divide vector */
    m68k_write_32(&cpu, (24 + 4) * 4, 0x400); /* level 4 autovector */

    cpu.pc = 0x100;
    cpu.d_regs[0].l = 0;
    cpu.d_regs[1].l = 100;
    m68k_write_16(&cpu, 0x100, 0x82C0); /* DIVU.W D0,D1 */
    m68k_end_timeslice(&cpu);
    cycles = m68k_execute(&cpu, 38);
    assert(cpu.pc == 0x300);
    assert(cycles == 38);

    cpu.pc = 0x200;
    m68k_write_16(&cpu, 0x200, 0x4E71); /* NOP */
    m68k_end_timeslice(&cpu);
    cycles = m68k_execute(&cpu, 4);
    assert(cpu.pc == 0x202);
    assert(cycles == 4);

    cpu.pc = 0x100;
    m68k_write_16(&cpu, 0x100, 0x4E71); /* NOP */
    m68k_set_irq(&cpu, 4);
    m68k_end_timeslice(&cpu);
    cycles = m68k_execute(&cpu, 44);
    assert(cpu.pc == 0x400);
    assert(cycles == 44);

    cpu.pc = 0x100;
    cpu.d_regs[0].l = 0;
    cpu.d_regs[1].l = 100;
    m68k_write_16(&cpu, 0x100, 0x82C0); /* DIVU.W D0,D1 */
    m68k_end_timeslice(&cpu);
    cycles = m68k_execute(&cpu, 38);
    assert(cpu.pc == 0x300);
    assert(cycles == 38);

    printf("Regression: Exception latch is per instruction test passed!\n");
}

void test_regression_moves_mem_to_reg_and_validation(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));
    m68k_set_model(&cpu, M68K_MODEL_68010);

    m68k_write_32(&cpu, 0x00, 0x8000);
    m68k_write_32(&cpu, 0x04, 0x1000);
    m68k_write_32(&cpu, 4 * 4, 0x3000); /* illegal instruction handler */
    m68k_reset(&cpu);

    /* MOVES.W (A0),A1 must read the memory operand once and sign-extend
     * the loaded word into A1. */
    m68k_write_16(&cpu, 0x1000, 0x0E50);
    m68k_write_16(&cpu, 0x1002, 0x9000); /* A1, from EA */
    m68k_write_16(&cpu, 0x2000, 0x8001);
    cpu.a_regs[0].l = 0x2000;
    cpu.a_regs[1].l = 0;

    watched_bus_address = 0x2000;
    watched_bus_hits = 0;
    m68k_set_wait_bus_callback(&cpu, regression_wait_bus_watch);
    m68k_step(&cpu);
    m68k_set_wait_bus_callback(&cpu, NULL);

    assert(watched_bus_hits == 1);
    assert(cpu.a_regs[1].l == 0xFFFF8001u);

    /* MOVES with a non-memory alterable EA (mode 0) must trap on vector 4. */
    cpu.pc = 0x1004;
    m68k_write_16(&cpu, 0x1004, 0x0E40); /* mode 0 */
    m68k_write_16(&cpu, 0x1006, 0x1000);
    m68k_step(&cpu);
    assert(cpu.pc == 0x3000);

    /* MOVES with non-zero reserved bits in the extension word must trap
     * before modifying (An)+. */
    cpu.pc = 0x1008;
    cpu.a_regs[0].l = 0x2000;
    m68k_write_16(&cpu, 0x1008, 0x0E58); /* MOVES.W (A0)+ */
    m68k_write_16(&cpu, 0x100A, 0x1001); /* low bit non-zero */
    m68k_step(&cpu);
    assert(cpu.pc == 0x3000);
    assert(cpu.a_regs[0].l == 0x2000);

    printf("Regression: MOVES mem-to-reg and validation test passed!\n");
}

void test_regression_extb_is_illegal_on_68000(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    m68k_write_32(&cpu, 0x00, 0x8000);
    m68k_write_32(&cpu, 0x04, 0x1000);
    m68k_write_32(&cpu, 4 * 4, 0x3000);
    m68k_reset(&cpu);

    /* 0x49C0 (EXTB.L D0 on 68020+) is illegal on 68000 and 68010. */
    cpu.d_regs[0].l = 0x00000080;
    m68k_write_16(&cpu, 0x1000, 0x49C0);
    m68k_step(&cpu);
    assert(cpu.pc == 0x3000);
    assert(cpu.d_regs[0].l == 0x00000080);

    char buf[64];
    m68k_disasm(&cpu, 0x1000, buf, sizeof(buf));
    assert(strstr(buf, "???") != NULL);

    printf("Regression: EXTB.L is illegal on 68000 test passed!\n");
}

void test_regression_illegal_ea_modes_trap(void) {
    M68kCpu cpu;
    u8 memory[65536];
    /* Encodings that use invalid addressing modes on the 68000:
     * - 0x4EC0: JMP D0 (control only)
     * - 0x4ED8: JMP (A0)+ (control only)
     * - 0x43C0: LEA D0, A1 (control only)
     * - 0x4840 is SWAP, 0x4848 is BKPT, 0x4858: PEA (A0)+ (control only)
     * - 0x4898: MOVEM.W D0, (A0)+ (reg-to-mem with postinc is invalid)
     * - 0x48BA: MOVEM.W D0, d16(PC) (reg-to-mem with PC-rel is invalid)
     * - 0x5208: ADDQ.B #1, A0 (byte to An is invalid)
     * - 0x5308: SUBQ.B #1, A0 (byte to An is invalid)
     * - 0x1040: MOVEA.B D0, A0 (byte to An is invalid)
     * - 0x4408: NEG.B A0 (data alterable only)
     * - 0x4608: NOT.B A0 (data alterable only)
     * - 0x4008: NEGX.B A0 (data alterable only)
     * - 0x4808: NBCD A0 (data alterable only)
     * - 0x50C8 is DBT, 0x50FA: ST d16(PC) (data alterable only)
     * - 0x0808: BTST #n, A0 (An is invalid for BTST)
     * - 0x08C8: BSET #n, A0 (data alterable only)
     * - 0x0648: ADDI.W #n, A0 (data alterable only)
     * - 0x0248: ANDI.W #n, A0 (data alterable only)
     */
    static const u16 invalid_opcodes[] = {
        0x4EC0, 0x4ED8, 0x43C0, 0x4858, 0x4898, 0x48BA, 0x5208, 0x5308, 0x1040,
        0x4408, 0x4608, 0x4008, 0x4808, 0x50FA, 0x0808, 0x08C8, 0x0648, 0x0248,
    };

    for (size_t i = 0; i < sizeof(invalid_opcodes) / sizeof(invalid_opcodes[0]); i++) {
        memset(memory, 0, sizeof(memory));
        m68k_init(&cpu, memory, sizeof(memory));
        m68k_write_32(&cpu, 0x00, 0x8000);
        m68k_write_32(&cpu, 0x04, 0x1000);
        m68k_write_32(&cpu, 4 * 4, 0x3000);
        m68k_reset(&cpu);

        m68k_write_16(&cpu, 0x1000, invalid_opcodes[i]);
        m68k_write_16(&cpu, 0x1002, 0x0001);
        cpu.a_regs[0].l = 0x2000;
        m68k_step(&cpu);

        assert(cpu.exception_thrown == 4);
        assert(cpu.pc == 0x3000);
        assert(cpu.a_regs[0].l == 0x2000);
    }

    printf("Regression: illegal EA modes trap test passed!\n");
}

void test_regression_target_bus_error_on_control_flow(void) {
    M68kCpu cpu;
    u8 memory[65536];

    /* JMP (A0) to 0xFFFF0000 (outside 64 KB bound memory) must raise a
     * Bus Error (vector 2) during the JMP step itself. */
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));
    m68k_write_32(&cpu, 0x00, 0x8000);
    m68k_write_32(&cpu, 0x04, 0x0100);
    m68k_write_32(&cpu, 2 * 4, 0x0400); /* bus error handler */
    m68k_write_16(&cpu, 0x0100, 0x2078); /* MOVE.L ($0108).W, A0 */
    m68k_write_16(&cpu, 0x0102, 0x0108);
    m68k_write_16(&cpu, 0x0104, 0x4ED0); /* JMP (A0) */
    m68k_write_32(&cpu, 0x0108, 0xFFFF0000u);
    m68k_reset(&cpu);

    m68k_step(&cpu);
    assert(cpu.a_regs[0].l == 0xFFFF0000u);
    assert(cpu.pc == 0x0104);

    m68k_step(&cpu);
    assert(cpu.exception_thrown == 2);
    assert(cpu.pc == 0x0400);
    assert(cpu.a_regs[7].l == 0x8000 - 14);
    assert(m68k_read_32(&cpu, cpu.a_regs[7].l + 2) == 0xFFFF0000u);

    /* JSR (A0) to an out-of-bounds even address must fault before
     * pushing the return address. */
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));
    m68k_write_32(&cpu, 0x00, 0x8000);
    m68k_write_32(&cpu, 0x04, 0x0100);
    m68k_write_32(&cpu, 2 * 4, 0x0400);
    m68k_write_16(&cpu, 0x0100, 0x4E90); /* JSR (A0) */
    m68k_reset(&cpu);
    cpu.a_regs[0].l = 0x00020000u;

    m68k_step(&cpu);
    assert(cpu.exception_thrown == 2);
    assert(cpu.pc == 0x0400);
    assert(cpu.a_regs[7].l == 0x8000 - 14);

    printf("Regression: target bus error on control flow test passed!\n");
}

void test_regression_group0_fault_suppresses_trace(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    m68k_write_32(&cpu, 0x00, 0x8000);
    m68k_write_32(&cpu, 0x04, 0x0100);
    m68k_write_32(&cpu, 3 * 4, 0x0400); /* address error handler */
    m68k_write_32(&cpu, 9 * 4, 0x0500); /* trace handler */
    m68k_write_16(&cpu, 0x0100, 0x4ED0); /* JMP (A0) */
    m68k_reset(&cpu);

    cpu.sr |= 0x8000; /* enable trace */
    cpu.a_regs[0].l = 0x0201; /* odd target */
    m68k_step(&cpu);

    /* Address error must take vector 3 and not be overwritten by trace (vector 9). */
    assert(cpu.exception_thrown == 3);
    assert(cpu.pc == 0x0400);
    assert(cpu.a_regs[7].l == 0x8000 - 14);

    printf("Regression: group-0 fault suppresses trace test passed!\n");
}

static unsigned regression_fc_log[64];
static size_t regression_fc_count;

static void regression_record_fc(M68kCpu* cpu, unsigned fc) {
    (void)cpu;
    assert(regression_fc_count < sizeof(regression_fc_log) / sizeof(regression_fc_log[0]));
    regression_fc_log[regression_fc_count++] = fc;
}

void test_regression_68010_bus_behavior(void) {
    M68kCpu cpu;
    u8 memory[4096] = {0};
    m68k_init(&cpu, memory, sizeof(memory));
    m68k_set_model(&cpu, M68K_MODEL_68010);
    m68k_write_32(&cpu, 0, 0x800);
    m68k_write_32(&cpu, 4, 0x100);
    m68k_write_32(&cpu, 4 * 4, 0x400);
    m68k_write_16(&cpu, 0x100, 0x4E7B); /* MOVEC D0,SFC */
    m68k_write_16(&cpu, 0x102, 0x0000);
    m68k_write_16(&cpu, 0x104, 0x4E7B); /* MOVEC D1,DFC */
    m68k_write_16(&cpu, 0x106, 0x1001);
    m68k_write_16(&cpu, 0x108, 0x0E68); /* MOVES.W (0,A0),D2 */
    m68k_write_16(&cpu, 0x10A, 0x2000);
    m68k_write_16(&cpu, 0x10C, 0);
    m68k_write_16(&cpu, 0x10E, 0x0E50); /* MOVES.W D2,(A0) */
    m68k_write_16(&cpu, 0x110, 0x2800);
    m68k_write_16(&cpu, 0x112, 0x4250); /* CLR.W (A0) */
    m68k_write_16(&cpu, 0x114, 0x40D0); /* MOVE SR,(A0) */
    m68k_write_16(&cpu, 0x116, 0x42D0); /* MOVE CCR,(A0) */
    m68k_write_16(&cpu, 0x118, 0x4848); /* BKPT #0 */
    m68k_write_16(&cpu, 0x300, 0x1234);
    m68k_reset(&cpu);
    cpu.d_regs[0].l = 0xFFFFFFF9;
    cpu.d_regs[1].l = 0xFFFFFFFA;
    cpu.a_regs[0].l = 0x300;

    m68k_step(&cpu);
    m68k_step(&cpu);
    regression_fc_count = 0;
    m68k_set_fc_callback(&cpu, regression_record_fc);
    m68k_step(&cpu);
    assert(cpu.d_regs[2].l == 0x1234);
    assert(regression_fc_count == 4);
    assert(regression_fc_log[0] == M68K_FC_SUPV_PROG);
    assert(regression_fc_log[1] == M68K_FC_SUPV_PROG);
    assert(regression_fc_log[2] == M68K_FC_SUPV_PROG);
    assert(regression_fc_log[3] == M68K_FC_USER_DATA);
    assert(cpu.sfc == 1 && cpu.dfc == 2);

    regression_fc_count = 0;
    m68k_step(&cpu);
    assert(regression_fc_count == 3);
    assert(regression_fc_log[2] == M68K_FC_USER_PROG);

    for (int i = 0; i < 3; i++) {
        regression_fc_count = 0;
        m68k_step(&cpu);
        assert(regression_fc_count == 2);
        assert(regression_fc_log[1] == M68K_FC_SUPV_DATA);
    }

    regression_fc_count = 0;
    m68k_step(&cpu);
    assert(regression_fc_log[1] == M68K_FC_INT_ACK);
    assert(cpu.pc == 0x400);
    assert(cpu.exception_thrown == 4);
}

static u16 regression_68010_retry_fetch(M68kCpu* cpu, u32 address) {
    return address == 0x1000 ? 0x702A : regression_flat_read16_cb(cpu, address);
}

void test_regression_68010_format8(void) {
    M68kCpu cpu;
    u8 memory[4096] = {0};
    m68k_init(&cpu, memory, sizeof(memory));
    m68k_set_model(&cpu, M68K_MODEL_68010);
    m68k_write_32(&cpu, 0, 0x800);
    m68k_write_32(&cpu, 4, 0x1000);
    m68k_write_32(&cpu, 2 * 4, 0x400);
    m68k_write_32(&cpu, 3 * 4, 0x400);
    m68k_write_32(&cpu, 14 * 4, 0x500);
    m68k_write_16(&cpu, 0x400, 0x4E73); /* RTE */
    m68k_write_16(&cpu, 0x100, 0x3080); /* MOVE.W D0,(A0) */
    m68k_reset(&cpu);

    m68k_step(&cpu);
    u32 sp = cpu.a_regs[7].l;
    assert(cpu.pc == 0x400);
    assert(sp == 0x800 - 58);
    assert(m68k_read_16(&cpu, sp) == 0x2700);
    assert(m68k_read_32(&cpu, sp + 2) == 0x1000);
    assert(m68k_read_16(&cpu, sp + 6) == 0x8008);
    assert(m68k_read_16(&cpu, sp + 8) == (0x2080 | M68K_FC_SUPV_PROG));
    assert(m68k_read_32(&cpu, sp + 10) == 0x1000);

    m68k_step(&cpu);
    assert(cpu.a_regs[7].l == 0x800);
    assert(cpu.pc == 0x1000);
    m68k_set_read16_callback(&cpu, regression_68010_retry_fetch);
    m68k_step(&cpu);
    assert(cpu.d_regs[0].l == 42);
    assert(cpu.pc == 0x1002);

    m68k_set_pc(&cpu, 0x100);
    cpu.a_regs[0].l = 0x301;
    m68k_step(&cpu);
    sp = cpu.a_regs[7].l;
    assert(cpu.pc == 0x400);
    assert(sp == 0x800 - 58);
    assert(m68k_read_16(&cpu, sp + 6) == 0x800C);
    assert(m68k_read_16(&cpu, sp + 8) == M68K_FC_SUPV_DATA);
    assert(m68k_read_32(&cpu, sp + 10) == 0x301);
    assert(m68k_read_16(&cpu, sp + 16) == 42);

    m68k_write_32(&cpu, sp + 10, 0x300); /* Correct the odd address in the frame. */
    m68k_step(&cpu);
    assert(cpu.pc == 0x102 && cpu.a_regs[7].l == 0x800);
    assert(m68k_read_16(&cpu, 0x300) == 42);

    /* Corrupt the internal word so RTE must reject the next frame. */
    m68k_set_pc(&cpu, 0x100);
    m68k_step(&cpu);
    sp = cpu.a_regs[7].l;
    m68k_write_16(&cpu, sp + 26, 0xFFFF);
    m68k_step(&cpu);
    assert(cpu.pc == 0x500);
    assert(cpu.a_regs[7].l == sp - 8);
    assert(m68k_read_16(&cpu, sp + 6) == 0x800C);
}

static u16 regression_68010_rte_read(M68kCpu* cpu, u32 address) {
    if (address >= 0x800 && address < 0x83A) {
        u8 offset = (u8)(address - 0x800);
        cpu->memory[0x610 + cpu->memory[0x600]++] = offset;
        if (offset == cpu->memory[0x601]) {
            m68k_raise_bus_error(cpu);
            return 0;
        }
    }
    return regression_flat_read16_cb(cpu, address);
}

static u32 regression_68010_rte_read_long(M68kCpu* cpu, u32 address) {
    u32 high = regression_68010_rte_read(cpu, address);
    if (address == 0x802) {
        cpu->memory[0x602]++;
        if (cpu->memory[0x601] == 2) return 0;
    }
    return (high << 16) | regression_68010_rte_read(cpu, address + 2);
}

void test_regression_68010_rte_frame_reads(void) {
    const u8 fault_offsets[] = {0xFF, 2, 26, 56, 8, 12, 54, 56, 56, 0, 4, 6, 2};
    const u8 expected_reads[] = {
        0, 2, 4, 6, 26, 56, 8, 10, 12, 16, 20, 24,
        28, 30, 32, 34, 36, 38, 40, 42, 44, 46, 48, 50, 52, 54,
    };
    const u8 expected_count[] = {26, 2, 5, 6, 7, 9, 26, 5, 4, 1, 3, 4, 2};
    for (unsigned i = 0; i < sizeof(fault_offsets); i++) {
        M68kCpu cpu;
        u8 memory[4096] = {0}, original_frame[58];
        m68k_init(&cpu, memory, sizeof(memory));
        m68k_set_model(&cpu, M68K_MODEL_68010);
        m68k_write_32(&cpu, 0, 0x800);
        m68k_write_32(&cpu, 4, 0x100);
        m68k_write_32(&cpu, 8, 0x400);
        m68k_write_32(&cpu, 14 * 4, 0x500);
        m68k_write_16(&cpu, 0x100, 0x4E73); /* RTE */
        m68k_write_16(&cpu, 0x400, 0x4E73); /* Bus-error handler. */
        m68k_write_16(&cpu, 0x800, M68K_SR_Z);
        m68k_write_32(&cpu, 0x802, 0x200);
        m68k_write_16(&cpu, 0x806, i == 8 ? 0 : 0x8008);
        m68k_write_16(&cpu, 0x81A, i == 7 ? 0x0401 : 1); /* Version and opcode retry tag. */
        memcpy(original_frame, memory + 0x800, sizeof(original_frame));
        m68k_reset(&cpu);
        cpu.usp = 0x900;
        memory[0x601] = fault_offsets[i];
        m68k_set_read16_callback(&cpu, regression_68010_rte_read);
        if (i == 12) m68k_set_read32_callback(&cpu, regression_68010_rte_read_long);

        m68k_step(&cpu);
        assert(memory[0x600] == expected_count[i]);
        assert(memcmp(memory + 0x610, expected_reads, expected_count[i]) == 0);
        assert(memcmp(memory + 0x800, original_frame, sizeof(original_frame)) == 0);
        if (i == 0 || i == 8) {
            assert(cpu.pc == 0x200 && cpu.sr == M68K_SR_Z && cpu.a_regs[7].l == 0x900);
            assert(cpu.ssp == (i == 0 ? 0x83A : 0x808) && !cpu.halted);
        } else if (i <= 3 || i >= 9) {
            assert(cpu.pc == 0x400 && cpu.exception_thrown == 2 && cpu.a_regs[7].l == 0x800 - 58);
            assert(m68k_read_32(&cpu, cpu.a_regs[7].l + 10) == 0x800u + fault_offsets[i]);
            assert(cpu.sr == 0x2700 && !cpu.halted);

            u32 fault_sp = cpu.a_regs[7].l;
            unsigned done = expected_count[i];
            if (fault_offsets[i] != 0) m68k_write_16(&cpu, 0x800, M68K_SR_N);
            if (i == 2) {
                m68k_write_16(&cpu, fault_sp + 20, 1);
                m68k_write_16(&cpu, fault_sp + 8, m68k_read_16(&cpu, fault_sp + 8) | 0x8000);
            } else if (i == 3) {
                m68k_step(&cpu); /* The probe faults a second time. */
                assert(!cpu.halted && cpu.pc == 0x400 && cpu.a_regs[7].l == fault_sp);
                assert(memory[0x600] == done + 1 && memory[0x610 + done++] == 56);
            }
            if (i != 2) memory[0x601] = 0xFF;
            m68k_step(&cpu);
            unsigned first_replayed = expected_count[i] - (i != 2);
            unsigned remaining = sizeof(expected_reads) - first_replayed;
            assert(memory[0x600] == done + remaining);
            assert(memcmp(memory + 0x610 + done, expected_reads + first_replayed, remaining) == 0);
            assert(cpu.pc == 0x200 && cpu.sr == M68K_SR_Z && cpu.a_regs[7].l == 0x900);
            assert(cpu.ssp == 0x83A && !cpu.halted);
            assert(memory[0x602] == (i == 12 ? 2 : 0));
        } else if (i == 7) {
            assert(cpu.pc == 0x500 && cpu.exception_thrown == 14 && cpu.a_regs[7].l == 0x7F8);
            assert(cpu.sr == 0x2700 && !cpu.halted);
        } else {
            assert(cpu.halted && cpu.exception_thrown == 0);
            assert(cpu.a_regs[7].l == 0x800 && cpu.sr == 0x2700);
            assert(!cpu.in_bus_error && !cpu.fault_trap_active);
        }
    }
}

static u16 regression_68010_read_source(M68kCpu* cpu, u32 address) {
    if (address == 0x200) cpu->memory[0x600]++;
    return regression_flat_read16_cb(cpu, address);
}

static u8 regression_68010_read_source_byte(M68kCpu* cpu, u32 address) {
    if (address == 0x200) cpu->memory[0x600]++;
    return cpu->memory[address];
}

static bool regression_68010_can_write(M68kCpu* cpu, u32 address) {
    if (address != 0x300) return true;
    cpu->memory[0x601]++;
    if (cpu->memory[0x602]) return true;
    m68k_raise_bus_error(cpu);
    return false;
}

static void regression_68010_write_destination_byte(M68kCpu* cpu, u32 address, u8 value) {
    assert(address < cpu->memory_size);
    if (regression_68010_can_write(cpu, address)) cpu->memory[address] = value;
}

static void regression_68010_write_destination(M68kCpu* cpu, u32 address, u16 value) {
    assert(address + 1 < cpu->memory_size);
    if (!regression_68010_can_write(cpu, address)) return;
    cpu->memory[address] = (u8)(value >> 8);
    cpu->memory[address + 1] = (u8)value;
}

void test_regression_68010_move_write_restart(void) {
    const u16 opcodes[] = {0x3298, 0x32D8, 0x1298}; /* MOVE.W/B (A0)+,(A1) or (A1)+ */
    for (unsigned i = 0; i < sizeof(opcodes) / sizeof(opcodes[0]); i++) {
        bool software_write = i == 1;
        bool byte_write = i == 2;
        u32 next_source = byte_write ? 0x201 : 0x202;
        M68kCpu cpu;
        u8 memory[4096] = {0};
        m68k_init(&cpu, memory, sizeof(memory));
        m68k_set_model(&cpu, M68K_MODEL_68010);
        m68k_write_32(&cpu, 0, 0x800);
        m68k_write_32(&cpu, 4, 0x100);
        m68k_write_32(&cpu, 2 * 4, 0x400);
        m68k_write_16(&cpu, 0x100, opcodes[i]);
        m68k_write_16(&cpu, 0x200, 0x8123);
        m68k_write_16(&cpu, 0x400, 0x4E73); /* RTE */
        m68k_reset(&cpu);
        cpu.a_regs[0].l = 0x200;
        cpu.a_regs[1].l = 0x300;
        cpu.usp = 0x900;
        m68k_set_sr(&cpu, 0);
        m68k_set_read8_callback(&cpu, regression_68010_read_source_byte);
        m68k_set_read16_callback(&cpu, regression_68010_read_source);
        m68k_set_write8_callback(&cpu, regression_68010_write_destination_byte);
        m68k_set_write16_callback(&cpu, regression_68010_write_destination);

        m68k_step(&cpu);
        u32 sp = cpu.a_regs[7].l;
        assert(cpu.pc == 0x400 && sp == 0x800 - 58);
        assert(cpu.a_regs[0].l == next_source && cpu.a_regs[1].l == 0x300);
        assert(memory[0x600] == 1 && memory[0x601] == 1);
        assert(m68k_read_32(&cpu, sp + 10) == 0x300);
        assert(m68k_read_16(&cpu, sp + 16) == (byte_write ? 0x81 : 0x8123));

        if (!software_write) {
            m68k_step(&cpu); /* The retried bus cycle faults again. */
            assert(cpu.pc == 0x400 && cpu.a_regs[7].l == sp);
            assert(memory[0x600] == 1 && memory[0x601] == 2);
        }
        memory[0x602] = 1;
        m68k_write_16(&cpu, 0x200, 0x5555);
        if (software_write) {
            m68k_write_16(&cpu, 0x300, m68k_read_16(&cpu, sp + 16));
            m68k_write_16(&cpu, sp + 8, m68k_read_16(&cpu, sp + 8) | 0x8000);
        }

        m68k_step(&cpu);
        assert(cpu.pc == 0x102 && cpu.a_regs[7].l == 0x900 && cpu.ssp == 0x800);
        assert(cpu.a_regs[0].l == next_source);
        assert(cpu.a_regs[1].l == (software_write ? 0x302 : 0x300));
        assert(memory[0x600] == 1 && memory[0x601] == (software_write ? 2 : 3));
        assert(m68k_read_16(&cpu, 0x300) == (byte_write ? 0x8100 : 0x8123));
        assert(cpu.sr == M68K_SR_N);
    }
}

static u32 regression_68010_read_long_source(M68kCpu* cpu, u32 address) {
    if (address == 0x200) cpu->memory[0x610]++;
    return ((u32)regression_flat_read16_cb(cpu, address) << 16) |
           regression_flat_read16_cb(cpu, address + 2);
}

static void regression_68010_write_long_word(M68kCpu* cpu, u32 address, u16 value) {
    if (address == 0x300 || address == 0x302) {
        unsigned half = (address - 0x300) / 2;
        cpu->memory[0x611 + half]++;
        if (cpu->memory[0x613] & (1u << half)) {
            m68k_raise_bus_error(cpu);
            return;
        }
    }
    assert(address + 1 < cpu->memory_size);
    cpu->memory[address] = (u8)(value >> 8);
    cpu->memory[address + 1] = (u8)value;
}

static void regression_68010_write_long_aggregate(M68kCpu* cpu, u32 address, u32 value) {
    assert(address == 0x300);
    cpu->memory[0x614]++;
    cpu->memory[address] = (u8)(value >> 24);
    cpu->memory[address + 1] = (u8)(value >> 16);
    cpu->memory[address + 2] = (u8)(value >> 8);
    cpu->memory[address + 3] = (u8)value;
}

void test_regression_68010_move_long_write_restart(void) {
    for (unsigned i = 0; i < 5; i++) {
        bool reverse = (i & 1) != 0;
        bool fault_first = (i & 2) != 0;
        M68kCpu cpu;
        u8 memory[4096] = {0};
        m68k_init(&cpu, memory, sizeof(memory));
        m68k_set_model(&cpu, M68K_MODEL_68010);
        m68k_write_32(&cpu, 0, 0x800);
        m68k_write_32(&cpu, 4, 0x100);
        m68k_write_32(&cpu, 2 * 4, 0x400);
        m68k_write_16(&cpu, 0x100, reverse ? 0x2318 : 0x22D8); /* MOVE.L (A0)+,-(A1) or (A1)+ */
        m68k_write_32(&cpu, 0x200, 0x80001234);
        m68k_write_16(&cpu, 0x400, 0x4E73); /* RTE */
        m68k_reset(&cpu);
        cpu.a_regs[0].l = 0x200;
        cpu.a_regs[1].l = reverse ? 0x304 : 0x300;
        m68k_set_read32_callback(&cpu, regression_68010_read_long_source);
        m68k_set_write16_callback(&cpu, regression_68010_write_long_word);

        if (i == 4) {
            m68k_set_write32_callback(&cpu, regression_68010_write_long_aggregate);
            m68k_step(&cpu);
            assert(cpu.pc == 0x102 && cpu.a_regs[1].l == 0x304);
            assert(memory[0x614] == 1 && memory[0x611] == 0 && memory[0x612] == 0);
            assert(m68k_read_32(&cpu, 0x300) == 0x80001234);
            continue;
        }

        unsigned first = reverse;
        unsigned second = 1 - first;
        memory[0x613] = fault_first ? 3 : 1u << second;
        m68k_step(&cpu);
        u32 sp = cpu.a_regs[7].l;
        assert(cpu.pc == 0x400 && sp == 0x800 - 58);
        assert(cpu.a_regs[0].l == 0x204 && cpu.a_regs[1].l == (reverse ? 0x304 : 0x300));
        if (fault_first) {
            assert(m68k_read_32(&cpu, sp + 10) == 0x300 + first * 2);
            assert(m68k_read_16(&cpu, sp + 16) == (reverse ? 0x1234 : 0x8000));
            assert(memory[0x611 + first] == 1 && memory[0x611 + second] == 0);
            memory[0x613] = 1u << second;
            if (reverse) {
                m68k_write_16(&cpu, 0x302, m68k_read_16(&cpu, sp + 16));
                m68k_write_16(&cpu, sp + 8, m68k_read_16(&cpu, sp + 8) | 0x8000);
            }
            m68k_step(&cpu);
            assert(cpu.pc == 0x400 && cpu.a_regs[7].l == sp);
            assert(cpu.a_regs[1].l == (reverse ? 0x304 : 0x300));
        }

        assert(m68k_read_32(&cpu, sp + 10) == 0x300 + second * 2);
        assert(m68k_read_16(&cpu, sp + 16) == (reverse ? 0x8000 : 0x1234));
        assert(memory[0x610] == 1 && memory[0x611 + first] == (fault_first ? 2 : 1));
        assert(memory[0x611 + second] == 1);

        /* The completed half is a side effect that survives the retry. */
        m68k_write_32(&cpu, 0x200, 0);
        memory[0x613] = 0;
        m68k_step(&cpu);
        assert(cpu.pc == 0x102 && cpu.a_regs[7].l == 0x800);
        assert(cpu.a_regs[0].l == 0x204 && cpu.a_regs[1].l == (reverse ? 0x300 : 0x304));
        assert(memory[0x610] == 1 && memory[0x611 + first] == (fault_first ? 2 : 1));
        assert(memory[0x611 + second] == 2);
        assert(m68k_read_32(&cpu, 0x300) == 0x80001234);
        assert((cpu.sr & 0xF) == M68K_SR_N);
    }
}

static u16 regression_68010_read_move_word(M68kCpu* cpu, u32 address) {
    if (address == 0x102) cpu->memory[0x623]++;
    if (address == 0x200 || address == 0x202) {
        unsigned half = (address - 0x200) / 2;
        cpu->memory[0x620 + half]++;
        if (cpu->memory[0x622] & (1u << half)) {
            m68k_raise_bus_error(cpu);
            return 0;
        }
    }
    return regression_flat_read16_cb(cpu, address);
}

void test_regression_68010_move_source_restart(void) {
    for (unsigned software_first_word = 0; software_first_word < 2; software_first_word++) {
        M68kCpu cpu;
        u8 memory[4096] = {0};
        m68k_init(&cpu, memory, sizeof(memory));
        m68k_set_model(&cpu, M68K_MODEL_68010);
        m68k_write_32(&cpu, 0, 0x800);
        m68k_write_32(&cpu, 4, 0x100);
        m68k_write_32(&cpu, 2 * 4, 0x400);
        m68k_write_16(&cpu, 0x100, 0x2298); /* MOVE.L (A0)+,(A1) */
        m68k_write_32(&cpu, 0x200, 0x80001234);
        m68k_write_16(&cpu, 0x400, 0x4E73); /* RTE */
        m68k_reset(&cpu);
        cpu.a_regs[0].l = 0x200;
        cpu.a_regs[1].l = 0x300;
        m68k_set_read16_callback(&cpu, regression_68010_read_move_word);
        m68k_set_write16_callback(&cpu, regression_68010_write_long_word);

        memory[0x622] = software_first_word ? 3 : 2;
        m68k_step(&cpu);
        u32 sp = cpu.a_regs[7].l;
        assert(cpu.pc == 0x400 && sp == 0x800 - 58);
        assert(cpu.a_regs[0].l == 0x200 && m68k_read_32(&cpu, 0x300) == 0);
        assert(memory[0x620] == 1);
        if (software_first_word) {
            assert(memory[0x621] == 0 && m68k_read_32(&cpu, sp + 10) == 0x200);
            m68k_write_16(&cpu, sp + 20, 0x9000);
            m68k_write_16(&cpu, sp + 8, m68k_read_16(&cpu, sp + 8) | 0x8000);
            m68k_step(&cpu);
            assert(cpu.pc == 0x400 && cpu.a_regs[7].l == sp);
            assert(cpu.a_regs[0].l == 0x200);
        }
        assert(memory[0x620] == 1 && memory[0x621] == 1);
        assert(m68k_read_32(&cpu, sp + 10) == 0x202);
        assert(m68k_read_16(&cpu, sp + 8) == (0x1080 | M68K_FC_SUPV_DATA));

        m68k_write_16(&cpu, 0x200, 0);
        memory[0x622] = 0;
        if (!software_first_word) {
            memory[0x613] = 2;
            m68k_step(&cpu);
            assert(cpu.pc == 0x400 && cpu.a_regs[7].l == sp);
            assert(cpu.a_regs[0].l == 0x204);
            assert(m68k_read_32(&cpu, sp + 10) == 0x302);
            assert(memory[0x611] == 1 && memory[0x612] == 1);
            memory[0x613] = 0;
        }
        m68k_step(&cpu);
        assert(cpu.pc == 0x102 && cpu.a_regs[7].l == 0x800);
        assert(cpu.a_regs[0].l == 0x204 && cpu.a_regs[1].l == 0x300);
        assert(memory[0x620] == 1 && memory[0x621] == 2);
        assert(memory[0x611] == 1 && memory[0x612] == (software_first_word ? 1 : 2));
        assert(m68k_read_32(&cpu, 0x300) == (software_first_word ? 0x90001234 : 0x80001234));
        assert((cpu.sr & 0xF) == M68K_SR_N);
    }
}

static u8 regression_68010_read_move_byte(M68kCpu* cpu, u32 address) {
    assert(address == 0x200);
    cpu->memory[0x624]++;
    if (cpu->memory[0x622]) m68k_raise_bus_error(cpu);
    return cpu->memory[address];
}

void test_regression_68010_move_source_addressing(void) {
    M68kCpu cpu;
    u8 memory[4096] = {0};
    m68k_init(&cpu, memory, sizeof(memory));
    m68k_set_model(&cpu, M68K_MODEL_68010);
    m68k_write_32(&cpu, 0, 0x800);
    m68k_write_32(&cpu, 4, 0x100);
    m68k_write_32(&cpu, 2 * 4, 0x400);
    m68k_write_16(&cpu, 0x100, 0x337A); /* MOVE.W ($FE,PC),(2,A1) */
    m68k_write_16(&cpu, 0x102, 0x00FE);
    m68k_write_16(&cpu, 0x104, 2);
    m68k_write_16(&cpu, 0x106, 0x1098); /* MOVE.B (A0)+,(A0) */
    m68k_write_16(&cpu, 0x200, 0x8123);
    m68k_write_16(&cpu, 0x400, 0x4E73); /* RTE */
    m68k_reset(&cpu);
    cpu.a_regs[0].l = 0x200;
    cpu.a_regs[1].l = 0x300;
    m68k_set_read16_callback(&cpu, regression_68010_read_move_word);
    m68k_set_read8_callback(&cpu, regression_68010_read_move_byte);

    memory[0x622] = 1;
    m68k_step(&cpu);
    u32 sp = cpu.a_regs[7].l;
    assert(cpu.pc == 0x400 && sp == 0x800 - 58);
    assert(m68k_read_32(&cpu, sp + 10) == 0x200);
    assert(m68k_read_16(&cpu, sp + 8) == (0x1080 | M68K_FC_SUPV_PROG));
    memory[0x622] = 0;
    m68k_step(&cpu);
    assert(cpu.pc == 0x106 && cpu.a_regs[7].l == 0x800);
    assert(m68k_read_16(&cpu, 0x302) == 0x8123);
    assert(memory[0x620] == 2 && memory[0x623] == 1);

    memory[0x622] = 1;
    m68k_step(&cpu);
    assert(cpu.pc == 0x400 && cpu.a_regs[0].l == 0x200);
    assert(m68k_read_16(&cpu, cpu.a_regs[7].l + 8) == (0x1180 | M68K_FC_SUPV_DATA));
    memory[0x622] = 0;
    m68k_step(&cpu);
    assert(cpu.pc == 0x108 && cpu.a_regs[7].l == 0x800);
    assert(cpu.a_regs[0].l == 0x201 && memory[0x201] == 0x81 && memory[0x624] == 2);
}

void test_regression_68010_loop_mode(void) {
    M68kCpu cpu;
    u8 memory[4096] = {0};
    m68k_init(&cpu, memory, sizeof(memory));
    m68k_set_model(&cpu, M68K_MODEL_68010);
    m68k_write_32(&cpu, 0, 0x800);
    m68k_write_32(&cpu, 4, 0x100);
    m68k_write_16(&cpu, 0x100, 0x32D8); /* MOVE.W (A0)+,(A1)+ */
    m68k_write_16(&cpu, 0x102, 0x51C8); /* DBRA D0,$100 */
    m68k_write_16(&cpu, 0x104, 0xFFFC);
    m68k_write_16(&cpu, 0x106, 0x4E71);
    m68k_write_32(&cpu, (24 + 1) * 4, 0x400);
    m68k_write_16(&cpu, 0x200, 0x1234);
    m68k_write_16(&cpu, 0x202, 0x5678);
    m68k_reset(&cpu);
    cpu.a_regs[0].l = 0x200;
    cpu.a_regs[1].l = 0x300;
    cpu.d_regs[0].l = 1;
    m68k_set_sr(&cpu, M68K_SR_S);

    m68k_step(&cpu);
    m68k_step(&cpu);
    u8 blob[512];
    size_t len = m68k_serialize(&cpu, blob, sizeof(blob));
    assert(len != 0);
    m68k_set_pc(&cpu, 0x106);
    assert(m68k_deserialize(&cpu, blob, len));
    m68k_write_16(&cpu, 0x100, 0x4E71);
    m68k_write_16(&cpu, 0x102, 0x4E71);
    int before_loop = m68k_cycles_run(&cpu);
    m68k_step(&cpu);
    m68k_set_irq(&cpu, 1);
    m68k_step(&cpu);
    assert(m68k_read_16(&cpu, 0x302) == 0x5678);
    assert(cpu.d_regs[0].l == 0xFFFF);
    assert(cpu.pc == 0x106);
    assert(m68k_cycles_run(&cpu) - before_loop == 18);
    m68k_step(&cpu);
    assert(cpu.pc == 0x400);
    assert(m68k_read_32(&cpu, cpu.a_regs[7].l + 2) == 0x106);
}

static u16 regression_68010_read_loop_word(M68kCpu* cpu, u32 address) {
    if (address >= 0x100 && address <= 0x104) cpu->memory[0x630]++;
    if (address == 0x204) cpu->memory[0x631]++;
    if (address == 0x206) {
        cpu->memory[0x632]++;
        if (cpu->memory[0x633]) {
            m68k_raise_bus_error(cpu);
            return 0;
        }
    }
    return regression_flat_read16_cb(cpu, address);
}

static void regression_68010_write_loop_word(M68kCpu* cpu, u32 address, u16 value) {
    if (address == 0x304) cpu->memory[0x634]++;
    if (address == 0x306) {
        cpu->memory[0x635]++;
        if (cpu->memory[0x636]) {
            m68k_raise_bus_error(cpu);
            return;
        }
    }
    assert(address + 1 < cpu->memory_size);
    cpu->memory[address] = (u8)(value >> 8);
    cpu->memory[address + 1] = (u8)value;
}

void test_regression_68010_loop_mode_restart(void) {
    M68kCpu cpu;
    u8 memory[4096] = {0};
    m68k_init(&cpu, memory, sizeof(memory));
    m68k_set_model(&cpu, M68K_MODEL_68010);
    m68k_write_32(&cpu, 0, 0x800);
    m68k_write_32(&cpu, 4, 0x100);
    m68k_write_32(&cpu, 2 * 4, 0x400);
    m68k_write_32(&cpu, 25 * 4, 0x500);
    m68k_write_16(&cpu, 0x100, 0x22D8); /* MOVE.L (A0)+,(A1)+ */
    m68k_write_16(&cpu, 0x102, 0x51C8); /* DBRA D0,$100 */
    m68k_write_16(&cpu, 0x104, 0xFFFC);
    m68k_write_16(&cpu, 0x106, 0x4E71); /* NOP */
    m68k_write_16(&cpu, 0x400, 0x4E73); /* RTE */
    m68k_write_32(&cpu, 0x200, 0x12345678);
    m68k_write_32(&cpu, 0x204, 0x89ABCDEF);
    m68k_write_32(&cpu, 0x208, 0xCAFEBABE);
    m68k_reset(&cpu);
    m68k_set_sr(&cpu, M68K_SR_S);
    cpu.a_regs[0].l = 0x200;
    cpu.a_regs[1].l = 0x300;
    cpu.d_regs[0].l = 2;
    m68k_set_read16_callback(&cpu, regression_68010_read_loop_word);
    m68k_set_write16_callback(&cpu, regression_68010_write_loop_word);

    m68k_step(&cpu);
    m68k_step(&cpu);
    assert(cpu.pc == 0x100 && cpu.d_regs[0].l == 1);
    assert(m68k_read_32(&cpu, 0x300) == 0x12345678);
    unsigned code_reads = memory[0x630];

    memory[0x633] = 1;
    m68k_step(&cpu);
    u32 sp = cpu.a_regs[7].l;
    assert(cpu.pc == 0x400 && sp == 0x800 - 58);
    assert(cpu.a_regs[0].l == 0x204 && m68k_read_32(&cpu, sp + 10) == 0x206);
    assert(memory[0x631] == 1 && memory[0x632] == 1);

    /* The handler changes the backing code and the first source word. */
    m68k_write_16(&cpu, 0x100, 0x4E71);
    m68k_write_16(&cpu, 0x102, 0x4E71);
    m68k_write_16(&cpu, 0x104, 0);
    m68k_write_16(&cpu, 0x204, 0);
    memory[0x633] = 0;
    memory[0x636] = 1;
    m68k_step(&cpu);
    assert(cpu.pc == 0x400 && cpu.a_regs[7].l == sp);
    assert(cpu.a_regs[0].l == 0x208 && cpu.a_regs[1].l == 0x304);
    assert(m68k_read_32(&cpu, sp + 10) == 0x306);
    assert(memory[0x631] == 1 && memory[0x632] == 2);

    memory[0x636] = 0;
    m68k_step(&cpu);
    assert(cpu.pc == 0x102 && cpu.a_regs[7].l == 0x800);
    assert(cpu.a_regs[0].l == 0x208 && cpu.a_regs[1].l == 0x308);
    assert(memory[0x634] == 1 && memory[0x635] == 2);
    assert(m68k_read_32(&cpu, 0x304) == 0x89ABCDEF);

    m68k_step(&cpu);
    assert(cpu.pc == 0x100 && cpu.d_regs[0].l == 0);
    m68k_step(&cpu);
    m68k_set_irq(&cpu, 1);
    m68k_step(&cpu);
    assert(cpu.pc == 0x106 && cpu.d_regs[0].l == 0xFFFF);
    assert(m68k_read_32(&cpu, 0x308) == 0xCAFEBABE);
    assert(memory[0x630] == code_reads);
    m68k_step(&cpu);
    assert(cpu.pc == 0x500);
}

static u16 regression_68010_movem_read(M68kCpu* cpu, u32 address) {
    if (address >= 0x200 && address <= 0x20A) {
        cpu->memory[0x640 + (address - 0x200) / 2]++;
        if (address == 0x206 && cpu->memory[0x646]) {
            m68k_raise_bus_error(cpu);
            return 0;
        }
    }
    return regression_flat_read16_cb(cpu, address);
}

static void regression_68010_movem_write(M68kCpu* cpu, u32 address, u16 value) {
    if (address >= 0x300 && address <= 0x30A) {
        cpu->memory[0x648 + (address - 0x300) / 2]++;
        if (address == 0x300u + cpu->memory[0x647] && cpu->memory[0x646]) {
            m68k_raise_bus_error(cpu);
            return;
        }
    }
    assert(address + 1 < cpu->memory_size);
    cpu->memory[address] = (u8)(value >> 8);
    cpu->memory[address + 1] = (u8)value;
}

void test_regression_68010_movem_restart(void) {
    for (unsigned load = 0; load < 2; load++) {
        M68kCpu cpu;
        u8 memory[4096] = {0};
        m68k_init(&cpu, memory, sizeof(memory));
        m68k_set_model(&cpu, M68K_MODEL_68010);
        m68k_write_32(&cpu, 0, 0x800);
        m68k_write_32(&cpu, 4, 0x100);
        m68k_write_32(&cpu, 2 * 4, 0x400);
        /* MOVEM.L (A0)+,D0-D1/A0 or MOVEM.W D0-D2,-(A0). */
        m68k_write_16(&cpu, 0x100, load ? 0x4CD8 : 0x48A0);
        m68k_write_16(&cpu, 0x102, load ? 0x0103 : 0xE000);
        m68k_write_32(&cpu, 0x200, 0x12345678);
        m68k_write_32(&cpu, 0x204, 0x89ABCDEF);
        m68k_write_32(&cpu, 0x208, 0x55555555);
        m68k_write_16(&cpu, 0x400, 0x4E73); /* RTE */
        m68k_reset(&cpu);
        cpu.a_regs[0].l = load ? 0x200 : 0x306;
        cpu.d_regs[0].l = 0x1234;
        cpu.d_regs[1].l = 0x5678;
        cpu.d_regs[2].l = 0x9ABC;
        m68k_set_read16_callback(&cpu, regression_68010_movem_read);
        m68k_set_write16_callback(&cpu, regression_68010_movem_write);

        memory[0x646] = 1;
        memory[0x647] = 2;
        m68k_step(&cpu);
        u32 sp = cpu.a_regs[7].l;
        assert(cpu.pc == 0x400 && sp == 0x800 - 58);
        assert(m68k_read_32(&cpu, sp + 10) == (load ? 0x206 : 0x302));
        assert(cpu.a_regs[0].l == (load ? 0x200 : 0x306));
        if (load) {
            assert(cpu.d_regs[0].l == 0x12345678 && cpu.d_regs[1].l == 0x5678);
            assert(memory[0x640] == 1 && memory[0x641] == 1);
            assert(memory[0x642] == 1 && memory[0x643] == 1 && memory[0x644] == 0);
            m68k_write_32(&cpu, 0x200, 0);
            m68k_write_16(&cpu, 0x204, 0);
            /* A second fault must preserve the same point in the register list. */
            m68k_step(&cpu);
            assert(cpu.pc == 0x400 && cpu.a_regs[7].l == sp);
            assert(cpu.d_regs[0].l == 0x12345678 && cpu.d_regs[1].l == 0x5678);
            memory[0x646] = 0;
        } else {
            assert(memory[0x648] == 0 && memory[0x649] == 1 && memory[0x64A] == 1);
            assert(m68k_read_16(&cpu, 0x304) == 0x9ABC);
            memory[0x646] = 0;
            m68k_write_16(&cpu, 0x302, m68k_read_16(&cpu, sp + 16));
            m68k_write_16(&cpu, sp + 8, m68k_read_16(&cpu, sp + 8) | 0x8000);
        }

        m68k_step(&cpu);
        assert(cpu.pc == 0x104 && cpu.a_regs[7].l == 0x800);
        if (load) {
            assert(cpu.d_regs[0].l == 0x12345678 && cpu.d_regs[1].l == 0x89ABCDEF);
            assert(cpu.a_regs[0].l == 0x20C);
            assert(memory[0x640] == 1 && memory[0x641] == 1 && memory[0x642] == 1);
            assert(memory[0x643] == 3 && memory[0x644] == 1 && memory[0x645] == 1);
        } else {
            assert(cpu.a_regs[0].l == 0x300);
            assert(memory[0x648] == 1 && memory[0x649] == 2 && memory[0x64A] == 1);
            assert(m68k_read_32(&cpu, 0x300) == 0x12345678);
        }
    }
}

void test_regression_68010_movem_long_store_restart(void) {
    M68kCpu cpu;
    u8 memory[4096] = {0};
    m68k_init(&cpu, memory, sizeof(memory));
    m68k_set_model(&cpu, M68K_MODEL_68010);
    m68k_write_32(&cpu, 0, 0x800);
    m68k_write_32(&cpu, 4, 0x100);
    m68k_write_32(&cpu, 2 * 4, 0x400);
    m68k_write_16(&cpu, 0x100, 0x48E0); /* MOVEM.L D0-D1/A0,-(A0) */
    m68k_write_16(&cpu, 0x102, 0xC080);
    m68k_write_16(&cpu, 0x104, 0x48D1); /* MOVEM.L D0,(A1) */
    m68k_write_16(&cpu, 0x106, 1);
    m68k_write_16(&cpu, 0x400, 0x4E73); /* RTE */
    m68k_reset(&cpu);
    cpu.a_regs[0].l = 0x30C;
    cpu.d_regs[0].l = 0x12345678;
    cpu.d_regs[1].l = 0x89ABCDEF;
    m68k_set_write16_callback(&cpu, regression_68010_movem_write);

    memory[0x646] = 1;
    memory[0x647] = 6;
    m68k_step(&cpu);
    u32 sp = cpu.a_regs[7].l;
    assert(cpu.pc == 0x400 && sp == 0x800 - 58 && cpu.a_regs[0].l == 0x30C);
    assert(m68k_read_32(&cpu, 0x308) == 0x30C);
    assert(m68k_read_32(&cpu, sp + 10) == 0x306 && m68k_read_16(&cpu, sp + 16) == 0xCDEF);
    assert(memory[0x64A] == 0 && memory[0x64B] == 1 && memory[0x64C] == 1 && memory[0x64D] == 1);

    /* Both words of the active transfer come from the frame once the store has started. */
    cpu.d_regs[1].l = 0;
    memory[0x647] = 4;
    m68k_step(&cpu);
    assert(cpu.pc == 0x400 && cpu.a_regs[7].l == sp && cpu.a_regs[0].l == 0x30C);
    assert(m68k_read_32(&cpu, sp + 10) == 0x304 && m68k_read_16(&cpu, sp + 16) == 0x89AB);

    memory[0x646] = 0;
    m68k_step(&cpu);
    assert(cpu.pc == 0x104 && cpu.a_regs[7].l == 0x800 && cpu.a_regs[0].l == 0x300);
    assert(m68k_read_32(&cpu, 0x300) == 0x12345678);
    assert(m68k_read_32(&cpu, 0x304) == 0x89ABCDEF);
    assert(m68k_read_32(&cpu, 0x308) == 0x30C);
    assert(memory[0x648] == 1 && memory[0x649] == 1 && memory[0x64A] == 2 && memory[0x64B] == 2);
    assert(memory[0x64C] == 1 && memory[0x64D] == 1);

    cpu.a_regs[1].l = 0x300;
    cpu.d_regs[0].l = 0xAABBCCDD;
    m68k_set_write32_callback(&cpu, regression_68010_write_long_aggregate);
    m68k_step(&cpu);
    assert(cpu.pc == 0x108 && memory[0x614] == 1);
    assert(m68k_read_32(&cpu, 0x300) == 0xAABBCCDD);
    assert(memory[0x648] == 1 && memory[0x649] == 1);
}

static u8 regression_68010_tas_read(M68kCpu* cpu, u32 address) {
    assert(address == 0x200);
    cpu->memory[0x650]++;
    if (cpu->memory[0x652] == 1) m68k_raise_bus_error(cpu);
    return cpu->memory[address];
}

static void regression_68010_tas_write(M68kCpu* cpu, u32 address, u8 value) {
    assert(address == 0x200);
    cpu->memory[0x651]++;
    if (cpu->memory[0x652] == 2) {
        m68k_raise_bus_error(cpu);
        return;
    }
    cpu->memory[address] = value;
}

static int regression_68010_tas_block_write(M68kCpu* cpu) {
    cpu->memory[0x653]++;
    return 0;
}

void test_regression_68010_tas_restart(void) {
    for (unsigned scenario = 0; scenario < 4; scenario++) {
        bool fault_on_write = scenario == 0;
        bool software_complete = scenario == 2;
        bool block_write = scenario == 3;
        M68kCpu cpu;
        u8 memory[4096] = {0};
        m68k_init(&cpu, memory, sizeof(memory));
        m68k_set_model(&cpu, M68K_MODEL_68010);
        m68k_write_32(&cpu, 0, 0x800);
        m68k_write_32(&cpu, 4, 0x100);
        m68k_write_32(&cpu, 2 * 4, 0x400);
        m68k_write_16(&cpu, 0x100, 0x4ADF); /* TAS (A7)+ */
        m68k_write_16(&cpu, 0x400, 0x4E73); /* RTE */
        m68k_reset(&cpu);
        cpu.usp = 0x200;
        m68k_set_sr(&cpu, M68K_SR_X);
        m68k_set_read8_callback(&cpu, regression_68010_tas_read);
        m68k_set_write8_callback(&cpu, regression_68010_tas_write);

        memory[0x652] = fault_on_write ? 2 : 1;
        m68k_step(&cpu);
        u32 sp = cpu.a_regs[7].l;
        assert(cpu.pc == 0x400 && sp == 0x800 - 58);
        assert(cpu.usp == (fault_on_write ? 0x202 : 0x200));
        assert(m68k_read_32(&cpu, sp + 10) == 0x200);
        u16 ssw = m68k_read_16(&cpu, sp + 8);
        assert(ssw == (M68K_FC_USER_DATA | 0x0900 | (fault_on_write ? 0 : 0x1080)));
        assert(memory[0x650] == 1 && memory[0x651] == (fault_on_write ? 1 : 0));

        if (fault_on_write) {
            assert(m68k_read_16(&cpu, sp) == (M68K_SR_X | M68K_SR_Z));
            assert(m68k_read_16(&cpu, sp + 16) == 0x80);
            memory[0x200] = 0x81;
            m68k_step(&cpu); /* The retry reads the byte again, then faults on the write. */
            assert(cpu.pc == 0x400 && cpu.a_regs[7].l == sp && cpu.usp == 0x202);
            assert(memory[0x650] == 2 && memory[0x651] == 2);
            assert(m68k_read_16(&cpu, sp) == (M68K_SR_X | M68K_SR_N));
            assert(m68k_read_16(&cpu, sp + 16) == 0x81);
            assert(m68k_read_16(&cpu, sp + 20) == 0x81);
        } else if (software_complete) {
            memory[0x200] = 0x82;
            m68k_write_16(&cpu, sp, M68K_SR_X);
            m68k_write_16(&cpu, sp + 20, 2);
            m68k_write_16(&cpu, sp + 8, ssw | 0x8000);
        }

        if (block_write) m68k_set_tas_callback(&cpu, regression_68010_tas_block_write);
        memory[0x652] = 0;
        m68k_step(&cpu);
        assert(cpu.pc == 0x102 && cpu.a_regs[7].l == 0x202 && cpu.ssp == 0x800);
        assert(cpu.sr == (M68K_SR_X | (fault_on_write ? M68K_SR_N :
                                     software_complete ? 0 : M68K_SR_Z)));
        const u8 expected_bytes[] = {0x81, 0x80, 0x82, 0x00};
        assert(memory[0x200] == expected_bytes[scenario]);
        assert(memory[0x650] == (fault_on_write ? 3 : software_complete ? 1 : 2));
        assert(memory[0x651] == (fault_on_write ? 3 : !software_complete && !block_write));
        assert(memory[0x653] == block_write);
    }
}

void test_regression_save_state_preserves_model(void) {
    M68kCpu cpu1;
    M68kCpu cpu2;
    u8 memory1[4096];
    u8 memory2[4096];
    memset(memory1, 0, sizeof(memory1));
    memset(memory2, 0, sizeof(memory2));
    m68k_init(&cpu1, memory1, sizeof(memory1));
    m68k_init(&cpu2, memory2, sizeof(memory2));

    m68k_set_model(&cpu1, M68K_MODEL_68010);
    u8 blob[512];
    size_t len = m68k_serialize(&cpu1, blob, sizeof(blob));
    assert(len > 0);
    assert(m68k_deserialize(&cpu2, blob, len));
    assert(m68k_get_model(&cpu2) == M68K_MODEL_68010);

    printf("Regression: save state preserves model test passed!\n");
}

void test_regression_loader_validates_hex_and_count(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0x55, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    const char* srec_file = "test_invalid_hex.srec";
    FILE* f = fopen(srec_file, "w");
    assert(f != NULL);
    /* S3 record with count=2 (smaller than 4-byte address + 1-byte checksum). */
    fprintf(f, "S3020000FD\n");
    /* S1 record with non-hex digits 'ZZ' that would otherwise parse as 0x00. */
    fprintf(f, "S1040010ZZEF\n");
    fclose(f);

    assert(m68k_load_srec(&cpu, srec_file));
    remove(srec_file);
    assert(memory[0x10] == 0x55);

    const char* ihex_file = "test_invalid_hex.hex";
    f = fopen(ihex_file, "w");
    assert(f != NULL);
    /* Intel HEX record with non-hex digits 'ZZ'. */
    fprintf(f, ":01002000ZZDF\n");
    fprintf(f, ":00000001FF\n");
    fclose(f);

    assert(m68k_load_ihex(&cpu, ihex_file));
    remove(ihex_file);
    assert(memory[0x20] == 0x55);

    printf("Regression: loader validates hex and count test passed!\n");
}

/* The marker proves that reporting a fault returns to the host callback. */
static void callback_bus_fault(M68kCpu* cpu) {
    m68k_raise_bus_error(cpu);
    cpu->memory[0x300]++;
}

static u8 fault_read8(M68kCpu* cpu, u32 address) {
    if (address >= cpu->memory_size) {
        callback_bus_fault(cpu);
        return 0xFF;
    }
    return cpu->memory[address];
}
static u16 fault_read16(M68kCpu* cpu, u32 address) {
    if (address + 1 >= cpu->memory_size) {
        callback_bus_fault(cpu);
        return 0xFFFF;
    }
    return (u16)((cpu->memory[address] << 8) | cpu->memory[address + 1]);
}
static u32 fault_read32(M68kCpu* cpu, u32 address) {
    if (address + 3 >= cpu->memory_size) {
        callback_bus_fault(cpu);
        return 0xFFFFFFFF;
    }
    return ((u32)fault_read16(cpu, address) << 16) | fault_read16(cpu, address + 2);
}
static void fault_write8(M68kCpu* cpu, u32 address, u8 value) {
    if (address >= cpu->memory_size) {
        callback_bus_fault(cpu);
        return;
    }
    cpu->memory[address] = value;
}
static void fault_write16(M68kCpu* cpu, u32 address, u16 value) {
    if (address + 1 >= cpu->memory_size) {
        callback_bus_fault(cpu);
        return;
    }
    cpu->memory[address] = (u8)(value >> 8);
    cpu->memory[address + 1] = (u8)value;
}
static void fault_write32(M68kCpu* cpu, u32 address, u32 value) {
    if (address + 3 >= cpu->memory_size) {
        callback_bus_fault(cpu);
        return;
    }
    fault_write16(cpu, address, (u16)(value >> 16));
    fault_write16(cpu, address + 2, (u16)value);
}

static u16 double_fault_read(M68kCpu* cpu, u32 address) {
    cpu->memory[0x300]++;
    if (address == 0x200 || (address == 0x400 && cpu->memory[0x301] == 2)) {
        m68k_raise_bus_error(cpu);
        return 0;
    }
    return (u16)((cpu->memory[address] << 8) | cpu->memory[address + 1]);
}

static u32 double_fault_vector(M68kCpu* cpu, u32 address) {
    cpu->memory[0x302]++;
    if ((address == 8 && cpu->memory[0x301] == 1) ||
        (address == 0 && cpu->memory[0x301] == 3)) {
        m68k_raise_bus_error(cpu);
        return 0;
    }
    const u8* p = cpu->memory + address;
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

static void double_fault_interrupt_stack(M68kCpu* cpu, u32 address, u16 value) {
    if (address == 0x7FE && cpu->memory[0x303]++ == 0) {
        m68k_raise_bus_error(cpu);
        return;
    }
    fault_write16(cpu, address, value);
}

void test_regression_68010_double_fault(void) {
    for (unsigned scenario = 0; scenario < 6; scenario++) {
        M68kCpu cpu, restored;
        u8 memory[4096] = {0}, blob[256];
        m68k_init(&cpu, memory, sizeof(memory));
        m68k_set_model(&cpu, M68K_MODEL_68010);
        m68k_write_32(&cpu, 0, 0x800);
        m68k_write_32(&cpu, 4, 0x100);
        m68k_write_32(&cpu, 8, 0x400);
        m68k_write_32(&cpu, 12, 0x400);
        m68k_write_32(&cpu, 31 * 4, 0x500);
        m68k_write_16(&cpu, 0x100, 0x3010); /* MOVE.W (A0),D0 */
        m68k_write_16(&cpu, 0x400, 0x7001); /* MOVEQ #1,D0 */
        m68k_write_16(&cpu, 0x500, 0x7002); /* MOVEQ #2,D0 */
        m68k_reset(&cpu);
        cpu.a_regs[0].l = scenario == 4 ? 0x201 : 0x200;
        m68k_set_read16_callback(&cpu, double_fault_read);
        m68k_set_read32_callback(&cpu, double_fault_vector);
        memory[0x301] = (u8)scenario;

        if (scenario == 0) {
            cpu.a_regs[7].l = 0x2000;
            m68k_set_write16_callback(&cpu, fault_write16);
        } else if (scenario == 4) {
            cpu.a_regs[7].l = 0x801;
        }
        if (scenario == 3) {
            m68k_reset(&cpu);
            assert(memory[0x302] == 1); /* Stop before reading the initial PC. */
        } else {
            if (scenario == 5) {
                m68k_set_write16_callback(&cpu, double_fault_interrupt_stack);
                m68k_set_irq(&cpu, 7);
                memory[0x301] = 2;
            }
            m68k_step(&cpu);
            if (scenario == 2 || scenario == 5) {
                assert(cpu.pc == 0x400);
                assert(memory[0x302] == 1); /* Only the bus-error vector was read. */
                assert(cpu.exception_thrown == 2);
                size_t length = m68k_serialize(&cpu, blob, sizeof(blob));
                assert(length && m68k_deserialize(&cpu, blob, length));
                m68k_set_irq(&cpu, 7);
                m68k_step(&cpu); /* Fault during the first handler fetch. */
                assert(cpu.pc == 0x400);
            } else if (scenario == 0 || scenario == 4) {
                assert(cpu.a_regs[7].l == (scenario == 0 ? 0x1FFE : 0x7FF));
                assert(memory[0x302] == 0); /* Stop before fetching the vector. */
            }
        }

        const u8 reads = memory[0x300], vectors = memory[0x302];
        const u32 pc = cpu.pc, sp = cpu.a_regs[7].l;
        assert(cpu.halted);
        m68k_set_irq(&cpu, 7);
        m68k_execute(&cpu, 500);
        assert(cpu.pc == pc && cpu.a_regs[7].l == sp && cpu.d_regs[0].l == 0);
        assert(memory[0x300] == reads && memory[0x302] == vectors);
        assert(cpu.exception_depth == 0 && cpu.nmi_pending);

        size_t length = m68k_serialize(&cpu, blob, sizeof(blob));
        m68k_init(&restored, memory, sizeof(memory));
        assert(length && m68k_deserialize(&restored, blob, length));
        assert(restored.halted);
        m68k_step(&restored);
        assert(restored.pc == pc && restored.a_regs[7].l == sp && restored.nmi_pending);

        memory[0x301] = 0;
        m68k_write_16(&restored, 0x100, 0x7003); /* MOVEQ #3,D0 */
        m68k_reset(&restored);
        m68k_step(&restored);
        assert(restored.pc == 0x102 && restored.d_regs[0].l == 3);
    }
}

void test_regression_callback_bus_error(void) {
    /* MOVE.B/W/L (A0),D0, MOVE.B/W/L D0,(A0), and an opcode fetch. */
    const u16 opcodes[] = {0x1010, 0x3010, 0x2010, 0x1080, 0x3080, 0x2080, 0};
    for (unsigned i = 0; i < sizeof(opcodes) / sizeof(opcodes[0]); i++) {
        M68kCpu flat, host;
        u8 flat_mem[4096] = {0}, host_mem[4096];
        m68k_init(&flat, flat_mem, sizeof(flat_mem));
        flat.sr = 0x2700;
        flat.pc = i == 6 ? 0xFFFF1000u : 0x100;
        flat.a_regs[0].l = 0xFFFF1000u;
        flat.a_regs[7].l = 0x800;
        flat.d_regs[0].l = 0x12345678;
        m68k_write_32(&flat, 8, 0x400);
        m68k_write_16(&flat, 0x100, opcodes[i]);
        memcpy(host_mem, flat_mem, sizeof(host_mem));
        m68k_init(&host, host_mem, sizeof(host_mem));
        m68k_set_context(&host, &flat);
        m68k_set_read8_callback(&host, fault_read8);
        m68k_set_read16_callback(&host, fault_read16);
        m68k_set_read32_callback(&host, fault_read32);
        m68k_set_write8_callback(&host, fault_write8);
        m68k_set_write16_callback(&host, fault_write16);
        m68k_set_write32_callback(&host, fault_write32);
        m68k_step(&host);
        assert(host_mem[0x300] == 1);
        assert(flat.exception_thrown == 0);
        m68k_step(&flat);
        assert(host.exception_thrown == 2);
        assert(host.pc == 0x400);
        assert(host.a_regs[7].l == 0x800 - 14);
        assert(host.d_regs[0].l == 0x12345678);
        assert(host.sr == flat.sr);
        assert(host.cycles_remaining == flat.cycles_remaining);
        assert(memcmp(host_mem + 0x800 - 14, flat_mem + 0x800 - 14, 14) == 0);
        host_mem[0x300] = 0;
        assert(memcmp(host_mem, flat_mem, sizeof(host_mem)) == 0);
        /* A successful subsequent access must not inherit the fault. */
        assert(m68k_read_16(&host, 0x100) == opcodes[i]);
    }
    /* Recursive reports during bus-error stacking follow the existing guard. */
    M68kCpu cpu;
    u8 memory[4096] = {0};
    m68k_init(&cpu, memory, sizeof(memory));
    cpu.sr = 0x2700;
    cpu.a_regs[7].l = 0x2000;
    m68k_write_32(&cpu, 8, 0x400);
    m68k_set_write16_callback(&cpu, fault_write16);
    m68k_set_write32_callback(&cpu, fault_write32);
    m68k_set_read8_callback(&cpu, fault_read8);
    m68k_raise_bus_error(&cpu); /* Outside a callback, this is a no-op. */
    assert(m68k_read_8(&cpu, 0) == 0);
    assert(cpu.exception_thrown == 0);
    m68k_set_read16_callback(&cpu, fault_read16);
    char line[128];
    m68k_disasm(&cpu, 0x3000, line, sizeof(line));
    assert(cpu.exception_thrown == 0);
    assert(cpu.memory_callback_state == 0);
    memory[0x300] = 0;
    assert(m68k_read_8(&cpu, 0x3000) == 0);
    assert(cpu.exception_thrown == 2);
    assert(cpu.pc == 0x400);
    assert(cpu.exception_depth == 0);
    assert(!cpu.in_bus_error);
    assert(cpu.memory_callback_state == 0);
    assert(memory[0x300] == 6);
    printf("Regression: callback bus error test passed!\n");
}
