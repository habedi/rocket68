#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "disasm.h"
#include "loader.h"
#include "m68k.h"

void run_loader_tests(void);

void test_load_srec(void) {
    M68kCpu cpu;
    u8 memory[65536];
    m68k_init(&cpu, memory, sizeof(memory));

    // Create a temporary S-Record file
    const char* filename = "test.srec";
    FILE* f = fopen(filename, "w");
    if (!f) {
        perror("Failed to create test S-Record file");
        return;
    }
    // S0 Header
    fprintf(f, "S00600004844521B\n");
    // S1 Data: Addr 0x1000, Data 12 34 56 78 (4 bytes). Count = 2 (Addr) + 4 (Data) + 1 (Check) = 7
    // Checksum: 0xFF - ((07 + 10 + 00 + 12 + 34 + 56 + 78) & 0xFF) = 0xD4
    fprintf(f, "S107100012345678D4\n");
    // S2 Data (24-bit addr 0x002000, 1 byte 0x9A): Count = 3 + 1 + 1 = 5
    // Checksum: 0xFF - ((05 + 00 + 20 + 00 + 9A) & 0xFF) = 0x40
    fprintf(f, "S2050020009A40\n");
    // S3 Data (32-bit addr 0x00003000, 1 byte 0xBC): Count = 4 + 1 + 1 = 6
    // Checksum: 0xFF - ((06 + 00 + 00 + 30 + 00 + BC) & 0xFF) = 0x0D
    fprintf(f, "S30600003000BC0D\n");
    // S9 Termination: Entry 0x1000
    // Count = 2 (Addr) + 1 (Check) = 3
    fprintf(f, "S9031000EC\n");
    fclose(f);

    bool success = m68k_load_srec(&cpu, filename);
    assert(success);

    // Check Memory
    assert(memory[0x1000] == 0x12);
    assert(memory[0x1001] == 0x34);
    assert(memory[0x1002] == 0x56);
    assert(memory[0x1003] == 0x78);
    assert(memory[0x2000] == 0x9A);
    assert(memory[0x3000] == 0xBC);

    // Check Entry Point
    assert(cpu.pc == 0x1000);

    /* Also test S7 (32-bit entry) and S8 (24-bit entry) termination records */
    f = fopen(filename, "w");
    assert(f != NULL);
    fprintf(f, "S70500002000DA\n");
    fclose(f);
    assert(m68k_load_srec(&cpu, filename));
    assert(cpu.pc == 0x2000);

    f = fopen(filename, "w");
    assert(f != NULL);
    fprintf(f, "S804003000CB\n");
    fclose(f);
    assert(m68k_load_srec(&cpu, filename));
    assert(cpu.pc == 0x3000);

    // Cleanup
    remove(filename);

    printf("S-Record Loader test passed!\n");
}

void test_load_bin(void) {
    M68kCpu cpu;
    u8 memory[65536];
    m68k_init(&cpu, memory, sizeof(memory));

    const char* filename = "test.bin";
    FILE* f = fopen(filename, "wb");
    if (!f) {
        perror("Failed to create test binary file");
        return;
    }
    u8 data[] = {0xAA, 0xBB, 0xCC, 0xDD};
    fwrite(data, 1, sizeof(data), f);
    fclose(f);

    u32 size = 0xDEADBEEF;
    bool success = m68k_load_bin(&cpu, filename, 0x2000, &size);
    assert(success);
    assert(size == 4);

    assert(memory[0x2000] == 0xAA);
    assert(memory[0x2001] == 0xBB);
    assert(memory[0x2002] == 0xCC);
    assert(memory[0x2003] == 0xDD);

    /* A NULL size pointer is allowed. */
    success = m68k_load_bin(&cpu, filename, 0x3000, NULL);
    assert(success);
    assert(memory[0x3000] == 0xAA);
    assert(memory[0x3003] == 0xDD);

    remove(filename);
    printf("Binary Loader test passed!\n");
}

void test_load_bin_size_reporting(void) {
    M68kCpu cpu;
    u8 memory[256];
    m68k_init(&cpu, memory, sizeof(memory));

    /* An empty file loads successfully with a size of zero. */
    const char* filename = "test_empty.bin";
    FILE* f = fopen(filename, "wb");
    if (!f) {
        perror("Failed to create test binary file");
        return;
    }
    fclose(f);

    u32 size = 0xDEADBEEF;
    bool success = m68k_load_bin(&cpu, filename, 0x10, &size);
    remove(filename);
    assert(success);
    assert(size == 0);

    /* An open failure returns false and reports a size of zero. */
    size = 0xDEADBEEF;
    success = m68k_load_bin(&cpu, "no_such_file.bin", 0x10, &size);
    assert(!success);
    assert(size == 0);

    /* A load that runs past bound memory reports the bytes written. */
    filename = "test_trunc.bin";
    f = fopen(filename, "wb");
    if (!f) {
        perror("Failed to create test binary file");
        return;
    }
    u8 data[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    fwrite(data, 1, sizeof(data), f);
    fclose(f);

    size = 0xDEADBEEF;
    success = m68k_load_bin(&cpu, filename, 0xFC, &size); /* runs past the 256-byte end */
    remove(filename);
    assert(success);
    assert(size == 4);
    assert(memory[0xFC] == 1);
    assert(memory[0xFF] == 4);

    printf("Binary Loader size reporting test passed!\n");
}

void test_load_bin_boundaries(void) {
    M68kCpu cpu;
    u8 memory[256];
    m68k_init(&cpu, memory, sizeof(memory));

    const char* filename = "test_bounds.bin";
    FILE* f = fopen(filename, "wb");
    if (!f) {
        perror("Failed to create test binary file");
        return;
    }
    u8 data[4] = {0x11, 0x22, 0x33, 0x44};
    fwrite(data, 1, sizeof(data), f);
    fclose(f);

    /* An exact fit against the end of bound memory is not a truncation. */
    u32 size = 0xDEADBEEF;
    bool success = m68k_load_bin(&cpu, filename, 0xFC, &size);
    assert(success);
    assert(size == 4);
    assert(memory[0xFC] == 0x11);
    assert(memory[0xFF] == 0x44);

    /* A start address already outside bound memory writes nothing. */
    size = 0xDEADBEEF;
    success = m68k_load_bin(&cpu, filename, 0x100, &size);
    assert(success);
    assert(size == 0);

    /* Addresses are masked to the 24-bit bus, so the high byte is ignored. */
    memset(memory, 0, sizeof(memory));
    size = 0xDEADBEEF;
    success = m68k_load_bin(&cpu, filename, 0x01000010, &size);
    assert(success);
    assert(size == 4);
    assert(memory[0x10] == 0x11);
    assert(memory[0x13] == 0x44);

    remove(filename);
    printf("Binary Loader boundary test passed!\n");
}

void test_load_bin_large_file(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    /* A file larger than the loader's internal read buffer exercises size
     * accumulation across multiple read chunks. */
    enum { LARGE_SIZE = 5000 };
    const char* filename = "test_large.bin";
    FILE* f = fopen(filename, "wb");
    if (!f) {
        perror("Failed to create test binary file");
        return;
    }
    for (int i = 0; i < LARGE_SIZE; i++) fputc(i & 0xFF, f);
    fclose(f);

    u32 size = 0xDEADBEEF;
    bool success = m68k_load_bin(&cpu, filename, 0x100, &size);
    remove(filename);
    assert(success);
    assert(size == LARGE_SIZE);
    assert(memory[0x100] == 0x00);
    assert(memory[0x100 + 1024] == (1024 & 0xFF));
    assert(memory[0x100 + LARGE_SIZE - 1] == ((LARGE_SIZE - 1) & 0xFF));
    assert(memory[0x100 + LARGE_SIZE] == 0x00);

    printf("Binary Loader large-file test passed!\n");
}

void test_load_srec_robustness(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));
    u32 old_pc = cpu.pc;

    const char* filename = "test_robust.srec";
    FILE* f = fopen(filename, "w");
    if (!f) {
        perror("Failed to create test S-Record file");
        return;
    }
    /* A count field larger than the line is reported and skipped. */
    fprintf(f, "S1FF100012\n");
    /* An unknown record type is reported and skipped. The checksum is
     * valid so the unknown-type path is the one exercised. */
    fprintf(f, "S407100012345678D4\n");
    /* A non-record line is ignored. */
    fprintf(f, "not an s-record\n");
    /* An S5 record-count record is ignored. */
    fprintf(f, "S5030001FB\n");
    /* Lowercase hex digits are accepted; one byte 0xAB at 0x20fe.
     * Checksum: 0xFF - ((04 + 20 + FE + AB) & 0xFF) = 0x32. */
    fprintf(f, "S10420feab32\n");
    /* No terminator record, so the PC stays untouched. */
    fclose(f);

    bool success = m68k_load_srec(&cpu, filename);
    remove(filename);

    assert(success);
    assert(memory[0x20FE] == 0xAB);
    /* The malformed and unknown records must not have written anything. */
    assert(memory[0x1000] == 0x00);
    assert(cpu.pc == old_pc);

    /* An open failure returns false. */
    assert(!m68k_load_srec(&cpu, "no_such_file.srec"));

    printf("S-Record Loader robustness test passed!\n");
}

void test_load_srec_checksum(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    const char* filename = "test_checksum.srec";
    FILE* f = fopen(filename, "w");
    if (!f) {
        perror("Failed to create test S-Record file");
        return;
    }
    /* Valid record: one byte 0xAB at 0x0080. Sum 04+00+80+AB = 0x2F, so
     * the checksum is 0xFF - 0x2F = 0xD0. */
    fprintf(f, "S1040080ABD0\n");
    /* Corrupted checksum: the correct value for this record is 0xC0.
     * The record must be reported and skipped. */
    fprintf(f, "S1040090ABCF\n");
    fclose(f);

    bool success = m68k_load_srec(&cpu, filename);
    remove(filename);

    assert(success);
    assert(memory[0x80] == 0xAB);
    assert(memory[0x90] == 0x00);

    printf("S-Record checksum test passed!\n");
}

void test_load_srec_max_length(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    const char* filename = "test_max_length.srec";
    FILE* f = fopen(filename, "wb");
    assert(f != NULL);
    /* The count field is one byte, so a record holds at most 255 bytes after
     * it: 514 characters plus the line ending. */
    for (unsigned int count = 253; count <= 255; count++) {
        unsigned int addr = 0x1000 + (count - 253) * 0x100;
        unsigned int sum = count + (addr >> 8) + (addr & 0xFF);
        fprintf(f, "S1%02X%04X", count, addr);
        for (unsigned int i = 0; i < count - 3; i++) {
            unsigned int val = (i + 1) & 0xFF;
            sum += val;
            fprintf(f, "%02X", val);
        }
        fprintf(f, "%02X\r\n", 0xFF - (sum & 0xFF));
    }
    fclose(f);

    bool success = m68k_load_srec(&cpu, filename);
    remove(filename);

    assert(success);
    for (unsigned int count = 253; count <= 255; count++) {
        unsigned int addr = 0x1000 + (count - 253) * 0x100;
        for (unsigned int i = 0; i < count - 3; i++) {
            assert(memory[addr + i] == ((i + 1) & 0xFF));
        }
        assert(memory[addr + count - 3] == 0x00);
    }

    printf("S-Record maximum-length test passed!\n");
}

void test_load_ihex(void) {
    M68kCpu cpu;
    u8 memory[65536];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));

    const char* filename = "test.hex";
    FILE* f = fopen(filename, "w");
    if (!f) {
        perror("Failed to create test Intel HEX file");
        return;
    }
    /* Four data bytes at 0x0100: 12 34 56 78.
     * Checksum: two's complement of (04+01+00+00+12+34+56+78). */
    fprintf(f, ":0401000012345678E7\n");
    /* Extended linear address 0x0000 (upper 16 bits), checksum F8. */
    fprintf(f, ":020000040000FA\n");
    /* Two bytes at 0x2000 via the base: AB CD.
     * Checksum: -(02+20+00+00+AB+CD) = 66. */
    fprintf(f, ":02200000ABCD66\n");
    /* A corrupted checksum is reported and the record skipped. */
    fprintf(f, ":02300000ABCD00\n");
    /* Start linear address 0x00001000 sets PC. Checksum E7. */
    fprintf(f, ":0400000500001000E7\n");
    /* Extended segment address 0x0300 (base = 0x3000) and 1 byte 0x5A at offset 0x0010. */
    fprintf(f, ":020000020300F9\n");
    fprintf(f, ":010010005A95\n");
    /* Start segment address CS=0x0100, IP=0x0000 -> PC = 0x1000. */
    fprintf(f, ":0400000301000000F8\n");
    /* Out-of-bounds data address (base 0x00010000 -> 0x10000 >= 65536). */
    fprintf(f, ":020000040001F9\n");
    fprintf(f, ":01000000AA55\n");
    /* Malformed/unsupported records that must be reported and skipped. */
    fprintf(f, "missing_colon\n");
    fprintf(f, ":01\n");
    fprintf(f, ":0Z000000FF\n");
    fprintf(f, ":040000001122\n");
    fprintf(f, ":0100000200FD\n");
    fprintf(f, ":0100000400FB\n");
    fprintf(f, ":0100000300FC\n");
    fprintf(f, ":0100000500FA\n");
    fprintf(f, ":00000006FA\n");
    /* End of file. */
    fprintf(f, ":00000001FF\n");
    /* Trailing record after EOF to cover post-EOF loop exit. */
    fprintf(f, ":01000000AA55\n");
    fclose(f);

    bool success = m68k_load_ihex(&cpu, filename);
    remove(filename);

    assert(success);
    assert(memory[0x100] == 0x12);
    assert(memory[0x101] == 0x34);
    assert(memory[0x102] == 0x56);
    assert(memory[0x103] == 0x78);
    assert(memory[0x2000] == 0xAB);
    assert(memory[0x2001] == 0xCD);
    assert(memory[0x3000] == 0x00);
    assert(memory[0x3010] == 0x5A);
    assert(cpu.pc == 0x1000);

    /* File without an EOF record reaches normal end-of-file return. */
    f = fopen(filename, "w");
    assert(f != NULL);
    fprintf(f, ":010200007786\n");
    fclose(f);
    assert(m68k_load_ihex(&cpu, filename));
    remove(filename);
    assert(memory[0x200] == 0x77);

    /* An open failure returns false. */
    assert(!m68k_load_ihex(&cpu, "no_such_file.hex"));

    printf("Intel HEX Loader test passed!\n");
}

void test_disasm(void) {
    M68kCpu cpu;
    u8 memory[1024];
    m68k_init(&cpu, memory, sizeof(memory));

    // Write some opcodes
    m68k_write_16(&cpu, 0, 0xD040);  // ADD.W D0, D0.

    m68k_write_16(&cpu, 2, 0x4E75);

    char buf[64];
    int len = m68k_disasm(&cpu, 0, buf, sizeof(buf));
    (void)len;
    printf("Disasm 0: %s\n", buf);
    assert(strstr(buf, "ADD"));

    len = m68k_disasm(&cpu, 2, buf, sizeof(buf));
    printf("Disasm 2: %s\n", buf);
    assert(strstr(buf, "RTS"));
}

void test_disasm_full(void) {
    M68kCpu cpu;
    u8 memory[1024];
    m68k_init(&cpu, memory, sizeof(memory));
    char buf[64];

    // 1. MOVE.L #$12345678, D0
    m68k_write_16(&cpu, 0, 0x203C);
    m68k_write_32(&cpu, 2, 0x12345678);
    m68k_disasm(&cpu, 0, buf, sizeof(buf));
    printf("Disasm MOVE.L: %s\n", buf);
    assert(strstr(buf, "MOVE.L"));
    assert(strstr(buf, "#$12345678"));
    assert(strstr(buf, "D0"));

    // 2. MOVE.W (A0), (A1)+
    m68k_write_16(&cpu, 6, 0x32D0);  // 00 11 001 011 010 000
    m68k_disasm(&cpu, 6, buf, sizeof(buf));
    printf("Disasm MOVE.W: %s\n", buf);
    assert(strstr(buf, "MOVE.W"));
    assert(strstr(buf, "(A0)"));
    assert(strstr(buf, "(A1)+"));

    // 3. BRA $14 from PC 8 with displacement 10: 8 + 2 + 10 = 20.
    m68k_write_16(&cpu, 8, 0x600A);
    m68k_disasm(&cpu, 8, buf, sizeof(buf));
    printf("Disasm BRA: %s\n", buf);
    assert(strstr(buf, "BRA"));
    // Target = 8 + 2 + 10 = 20 = $14
    assert(strstr(buf, "$14"));

    // 4. ADDQ.L #1, D0
    // 0101 001 0 10 000 000 -> 5280
    m68k_write_16(&cpu, 10, 0x5280);
    m68k_disasm(&cpu, 10, buf, sizeof(buf));
    printf("Disasm ADDQ: %s\n", buf);
    assert(strstr(buf, "ADDQ"));
    assert(strstr(buf, "#1"));

    // 5. ABCD D0, D1
    m68k_write_16(&cpu, 12, 0xC300);
    m68k_disasm(&cpu, 12, buf, sizeof(buf));
    printf("Disasm ABCD: %s\n", buf);
    assert(strstr(buf, "ABCD"));

    // 6. CHK (A0), D1
    // 0100 001 110 010 000 -> 4390
    m68k_write_16(&cpu, 14, 0x4390);
    m68k_disasm(&cpu, 14, buf, sizeof(buf));
    printf("Disasm CHK: %s\n", buf);
    assert(strstr(buf, "CHK"));
}

void test_disasm_supervisor_ops(void) {
    M68kCpu cpu;
    u8 memory[1024];
    memset(memory, 0, sizeof(memory));
    m68k_init(&cpu, memory, sizeof(memory));
    char buf[64];

    /* MOVEC D0, VBR */
    m68k_write_16(&cpu, 0, 0x4E7B);
    m68k_write_16(&cpu, 2, 0x0801);
    int len = m68k_disasm(&cpu, 0, buf, sizeof(buf));
    assert(len == 4);
    assert(strstr(buf, "MOVEC"));
    assert(strstr(buf, "D0"));
    assert(strstr(buf, "VBR"));

    /* MOVEC SFC, A2 */
    m68k_write_16(&cpu, 0, 0x4E7A);
    m68k_write_16(&cpu, 2, 0xA000);
    m68k_disasm(&cpu, 0, buf, sizeof(buf));
    assert(strstr(buf, "MOVEC"));
    assert(strstr(buf, "SFC"));
    assert(strstr(buf, "A2"));

    /* MOVEC DFC, D1 and MOVEC USP, A0 */
    m68k_write_16(&cpu, 0, 0x4E7A);
    m68k_write_16(&cpu, 2, 0x1001);
    m68k_disasm(&cpu, 0, buf, sizeof(buf));
    assert(strstr(buf, "DFC"));
    m68k_write_16(&cpu, 0, 0x4E7A);
    m68k_write_16(&cpu, 2, 0x8800);
    m68k_disasm(&cpu, 0, buf, sizeof(buf));
    assert(strstr(buf, "USP"));

    /* RTD #8 */
    m68k_write_16(&cpu, 0, 0x4E74);
    m68k_write_16(&cpu, 2, 0x0008);
    len = m68k_disasm(&cpu, 0, buf, sizeof(buf));
    assert(len == 4);
    assert(strstr(buf, "RTD"));
    assert(strstr(buf, "#8"));

    /* BKPT #3 */
    m68k_write_16(&cpu, 0, 0x484B);
    len = m68k_disasm(&cpu, 0, buf, sizeof(buf));
    assert(len == 2);
    assert(strstr(buf, "BKPT"));
    assert(strstr(buf, "#3"));

    /* MOVES.w (A1), D4 */
    m68k_write_16(&cpu, 0, 0x0E51);
    m68k_write_16(&cpu, 2, 0x4000);
    len = m68k_disasm(&cpu, 0, buf, sizeof(buf));
    assert(len == 4);
    assert(strstr(buf, "MOVES.W"));
    assert(strstr(buf, "(A1)"));
    assert(strstr(buf, "D4"));

    /* MOVES.l A5, (A2)+ */
    m68k_write_16(&cpu, 0, 0x0E9A);
    m68k_write_16(&cpu, 2, 0xD800);
    m68k_disasm(&cpu, 0, buf, sizeof(buf));
    assert(strstr(buf, "MOVES.L"));
    assert(strstr(buf, "A5"));
    assert(strstr(buf, "(A2)+"));

    /* MOVE from CCR */
    m68k_write_16(&cpu, 0, 0x42C0);
    m68k_disasm(&cpu, 0, buf, sizeof(buf));
    assert(strstr(buf, "MOVE"));
    assert(strstr(buf, "CCR"));
    assert(strstr(buf, "D0"));

    printf("Disasm supervisor ops test passed!\n");
}

void test_io(void) {
    M68kCpu cpu;
    u8 memory[1024];
    m68k_init(&cpu, memory, sizeof(memory));

    printf("Testing I/O (Expect 'A'): ");
    m68k_write_8(&cpu, 0xE00000, 'A');
    printf("\n");
}

// Expose for the main test runner
void run_loader_tests(void) {
    test_load_srec();
    test_load_bin();
    test_load_bin_size_reporting();
    test_load_bin_boundaries();
    test_load_bin_large_file();
    test_load_srec_robustness();
    test_load_srec_checksum();
    test_load_srec_max_length();
    test_load_ihex();
    test_disasm();
    test_disasm_full();
    test_disasm_supervisor_ops();
    test_io();
}
