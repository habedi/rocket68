#include "MoiraConfig.h"
#undef MOIRA_PRECISE_TIMING
#define MOIRA_PRECISE_TIMING true
#undef MOIRA_MIMIC_MUSASHI
#define MOIRA_MIMIC_MUSASHI false
#undef MOIRA_EMULATE_ADDRESS_ERROR
#define MOIRA_EMULATE_ADDRESS_ERROR true

#include "Moira.cpp"
#include "MoiraDebugger.cpp"

extern "C" {
#ifndef _Alignas
#define _Alignas(x) alignas(x)
#define R68_DEFINED_ALIGNAS
#endif
#include "m68k.h"
#ifdef R68_DEFINED_ALIGNAS
#undef _Alignas
#undef R68_DEFINED_ALIGNAS
#endif
}

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace {

constexpr uint32_t kMemSize = 0x10000;
constexpr uint32_t kDefaultPC = 0x1000;
constexpr uint32_t kDefaultSSP = 0x8000;
constexpr uint32_t kDefaultUSP = 0x7000;

class DiffMoiraCPU : public moira::Moira {
public:
    explicit DiffMoiraCPU(uint8_t* mem) : memory(mem) {}

    bool isLooping() const { return (flags & moira::State::LOOPING) != 0; }

protected:
    moira::u8 read8(moira::u32 addr) const override { return memory[addr & 0xFFFFu]; }

    moira::u16 read16(moira::u32 addr) const override {
        return (moira::u16)((memory[addr & 0xFFFFu] << 8) | memory[(addr + 1) & 0xFFFFu]);
    }

    moira::u16 read16OnReset(moira::u32 addr) const override { return read16(addr); }
    moira::u16 read16Dasm(moira::u32 addr) const override { return read16(addr); }

    void write8(moira::u32 addr, moira::u8 val) const override { memory[addr & 0xFFFFu] = val; }

    void write16(moira::u32 addr, moira::u16 val) const override {
        memory[addr & 0xFFFFu] = (uint8_t)((val >> 8) & 0xFFu);
        memory[(addr + 1) & 0xFFFFu] = (uint8_t)(val & 0xFFu);
    }

private:
    uint8_t* memory;
};

static void write16_be(uint8_t* mem, uint32_t addr, uint16_t val) {
    mem[addr & 0xFFFFu] = (uint8_t)(val >> 8);
    mem[(addr + 1) & 0xFFFFu] = (uint8_t)(val & 0xFFu);
}

static void write32_be(uint8_t* mem, uint32_t addr, uint32_t val) {
    write16_be(mem, addr, (uint16_t)(val >> 16));
    write16_be(mem, addr + 2, (uint16_t)(val & 0xFFFFu));
}

struct TestSetup {
    uint8_t mem[kMemSize]{};
    uint32_t d[8]{};
    uint32_t a[7]{};
    uint32_t usp = kDefaultUSP;
    uint32_t ssp = kDefaultSSP;
    uint32_t pc = kDefaultPC;
    uint16_t sr = 0x2700;
    uint32_t vbr = 0;
    uint32_t sfc = 0;
    uint32_t dfc = 0;
    uint8_t irq = 0;

    TestSetup() {
        write32_be(mem, 0, kDefaultSSP);
        write32_be(mem, 4, kDefaultPC);
        for (uint32_t v = 2; v < 48; v++) {
            uint32_t handler = 0x4000u + v * 16u;
            write32_be(mem, v * 4u, handler);
            write16_be(mem, handler, 0x4E71);     /* NOP */
            write16_be(mem, handler + 2, 0x4E71); /* NOP */
        }
    }

    void w16(uint32_t addr, uint16_t val) { write16_be(mem, addr, val); }
    void w32(uint32_t addr, uint32_t val) { write32_be(mem, addr, val); }
};

struct CpuPair {
    uint8_t r68_mem[kMemSize]{};
    uint8_t moira_mem[kMemSize]{};
    M68kCpu r68{};
    DiffMoiraCPU moira;

    explicit CpuPair(const TestSetup& s) : moira(moira_mem) {
        std::memcpy(r68_mem, s.mem, kMemSize);
        std::memcpy(moira_mem, s.mem, kMemSize);
        write32_be(moira_mem, 0, s.ssp);
        write32_be(moira_mem, 4, s.pc);

        m68k_init(&r68, r68_mem, kMemSize);
        m68k_set_model(&r68, M68K_MODEL_68010);
        m68k_reset(&r68);

        moira.setModel(moira::Model::M68010);
        moira.reset();

        /* Restore original vectors in moira_mem in case vector 0/1 is read later. */
        std::memcpy(moira_mem, s.mem, 8);

        for (int i = 0; i < 8; i++) {
            r68.d_regs[i].l = s.d[i];
            moira.setD(i, s.d[i]);
        }
        for (int i = 0; i < 7; i++) {
            r68.a_regs[i].l = s.a[i];
            moira.setA(i, s.a[i]);
        }

        r68.usp = s.usp;
        r68.ssp = s.ssp;
        m68k_set_sr(&r68, s.sr);
        r68.vbr = s.vbr;
        r68.sfc = s.sfc & 7u;
        r68.dfc = s.dfc & 7u;
        m68k_set_pc(&r68, s.pc);
        m68k_set_irq(&r68, s.irq);

        moira.setSR(s.sr);
        moira.setUSP(s.usp);
        moira.setISP(s.ssp);
        moira.setVBR(s.vbr);
        moira.setSFC(s.sfc & 7u);
        moira.setDFC(s.dfc & 7u);
        moira.setIPL(s.irq);

        r68.target_cycles = 0;
        r68.cycles_remaining = 0;
        moira.setClock(0);
    }
};

struct DiffStats {
    int total = 0;
    int mismatches = 0;
    int printed = 0;
    static constexpr int kMaxPrint = 80;

    void fail(const std::string& name, const std::string& msg) {
        mismatches++;
        if (printed < kMaxPrint) {
            std::printf("MISMATCH [%s]: %s\n", name.c_str(), msg.c_str());
            printed++;
        }
    }
};

static bool compare_state(const std::string& name, const CpuPair& p, int r68_cyc, int moira_cyc,
                          DiffStats& stats, bool check_cycles = true) {
    bool ok = true;
    char buf[512];

    if (check_cycles && r68_cyc != moira_cyc) {
        std::snprintf(buf, sizeof(buf), "cycles r68=%d moira=%d", r68_cyc, moira_cyc);
        stats.fail(name, buf);
        ok = false;
    }
    if (p.r68.pc != p.moira.getPC()) {
        std::snprintf(buf, sizeof(buf), "PC r68=0x%08X moira=0x%08X", p.r68.pc, p.moira.getPC());
        stats.fail(name, buf);
        ok = false;
    }
    uint16_t r68_sr = p.r68.sr & 0xA71Fu;
    uint16_t moira_sr = p.moira.getSR() & 0xA71Fu;
    if (r68_sr != moira_sr) {
        std::snprintf(buf, sizeof(buf), "SR r68=0x%04X moira=0x%04X", r68_sr, moira_sr);
        stats.fail(name, buf);
        ok = false;
    }
    for (int i = 0; i < 8; i++) {
        if (p.r68.d_regs[i].l != p.moira.getD(i)) {
            std::snprintf(buf, sizeof(buf), "D%d r68=0x%08X moira=0x%08X", i, p.r68.d_regs[i].l,
                          p.moira.getD(i));
            stats.fail(name, buf);
            ok = false;
            break;
        }
    }
    for (int i = 0; i < 8; i++) {
        if (p.r68.a_regs[i].l != p.moira.getA(i)) {
            std::snprintf(buf, sizeof(buf), "A%d r68=0x%08X moira=0x%08X", i, p.r68.a_regs[i].l,
                          p.moira.getA(i));
            stats.fail(name, buf);
            ok = false;
            break;
        }
    }
    if (p.r68.vbr != p.moira.getVBR() || p.r68.sfc != p.moira.getSFC() ||
        p.r68.dfc != p.moira.getDFC()) {
        std::snprintf(buf, sizeof(buf), "CTRL VBR(%X/%X) SFC(%X/%X) DFC(%X/%X)", p.r68.vbr,
                      p.moira.getVBR(), p.r68.sfc, p.moira.getSFC(), p.r68.dfc, p.moira.getDFC());
        stats.fail(name, buf);
        ok = false;
    }
    if (std::memcmp(p.r68_mem, p.moira_mem, kMemSize) != 0) {
        for (uint32_t addr = 0; addr < kMemSize; addr++) {
            if (p.r68_mem[addr] != p.moira_mem[addr]) {
                std::snprintf(buf, sizeof(buf), "MEM[0x%04X] r68=0x%02X moira=0x%02X", addr,
                              p.r68_mem[addr], p.moira_mem[addr]);
                stats.fail(name, buf);
                break;
            }
        }
        ok = false;
    }
    return ok;
}

static void compare_one(const std::string& name, const std::function<void(TestSetup&)>& setup_fn,
                        DiffStats& stats) {
    stats.total++;
    TestSetup s;
    setup_fn(s);
    CpuPair p(s);

    m68k_step(&p.r68);
    p.moira.execute();

    int r68_cyc = -p.r68.cycles_remaining;
    int moira_cyc = (int)p.moira.getClock();
    if (name == "CLR.L_Dn") {
        /* Moira's execClr<C68010> omits SYNC(2) on CLR.L Dn (MC68010 manual: 6 cycles). */
        if (r68_cyc != 6) {
            stats.fail(name, "expected 6 cycles on Rocket 68");
        }
        compare_state(name, p, r68_cyc, moira_cyc, stats, false);
        return;
    }
    compare_state(name, p, r68_cyc, moira_cyc, stats);
}

/* Suite A: Exhaustive 65,536-opcode DBcc loop-mode eligibility sweep. */
static void run_suite_a(DiffStats& stats) {
    uint8_t r68_mem[kMemSize]{};
    uint8_t moira_mem[kMemSize]{};
    write32_be(r68_mem, 0, kDefaultSSP);
    write32_be(r68_mem, 4, 0x2002);
    write16_be(r68_mem, 0x2002, 0x51C8); /* DBRA D0, -4 */
    write16_be(r68_mem, 0x2004, 0xFFFC);
    std::memcpy(moira_mem, r68_mem, kMemSize);

    M68kCpu r68{};
    m68k_init(&r68, r68_mem, kMemSize);
    m68k_set_model(&r68, M68K_MODEL_68010);

    DiffMoiraCPU moira(moira_mem);
    moira.setModel(moira::Model::M68010);

    for (uint32_t op = 0; op <= 0xFFFFu; op++) {
        if ((op & 0xF0F8u) == 0x50C8u) {
            /* Moira registers DBcc in loop[] to dispatch looping DBcc; DBcc is not a 1-word loop body. */
            continue;
        }
        stats.total++;
        write16_be(r68_mem, 0x2000, (uint16_t)op);
        write16_be(moira_mem, 0x2000, (uint16_t)op);

        m68k_reset(&r68);
        r68.d_regs[0].l = 1;
        m68k_step(&r68);

        moira.reset();
        moira.setD(0, 1);
        moira.execute();

        bool r68_loop = r68.loop_active;
        bool moira_loop = moira.isLooping();
        if (r68_loop != moira_loop) {
            char name[32];
            char msg[64];
            std::snprintf(name, sizeof(name), "SuiteA_0x%04X", op);
            std::snprintf(msg, sizeof(msg), "loop_active r68=%d moira=%d", r68_loop ? 1 : 0,
                          moira_loop ? 1 : 0);
            stats.fail(name, msg);
        }
    }
}

/* Helper to set up EA operand in memory/registers for mode/reg. */
static void setup_ea(TestSetup& s, int mode, int reg, uint32_t val, int size_bytes,
                     uint32_t& ext_pc, uint32_t mem_addr = 0x2200) {
    auto write_val = [&](uint32_t addr) {
        if (size_bytes == 1)
            s.mem[addr] = (uint8_t)val;
        else if (size_bytes == 2)
            s.w16(addr, (uint16_t)val);
        else
            s.w32(addr, val);
    };

    switch (mode) {
        case 0:
            s.d[reg] = val;
            break;
        case 1:
            s.a[reg] = val;
            break;
        case 2:
            s.a[reg] = mem_addr;
            write_val(mem_addr);
            break;
        case 3:
            s.a[reg] = mem_addr;
            write_val(mem_addr);
            break;
        case 4:
            s.a[reg] = mem_addr + (uint32_t)((reg == 7 && size_bytes == 1) ? 2 : size_bytes);
            write_val(mem_addr);
            break;
        case 5:
            s.a[reg] = mem_addr - 0x10;
            s.w16(ext_pc, 0x0010);
            ext_pc += 2;
            write_val(mem_addr);
            break;
        case 6:
            s.a[reg] = mem_addr - 0x20;
            s.d[3] = 0x0010;
            s.w16(ext_pc, 0x3010); /* (16, An, D3.W) */
            ext_pc += 2;
            write_val(mem_addr);
            break;
        case 7:
            switch (reg) {
                case 0:
                    s.w16(ext_pc, (uint16_t)mem_addr);
                    ext_pc += 2;
                    write_val(mem_addr);
                    break;
                case 1:
                    s.w32(ext_pc, mem_addr);
                    ext_pc += 4;
                    write_val(mem_addr);
                    break;
                case 2: {
                    int16_t disp = (int16_t)(mem_addr - ext_pc);
                    s.w16(ext_pc, (uint16_t)disp);
                    ext_pc += 2;
                    write_val(mem_addr);
                    break;
                }
                case 3: {
                    s.d[3] = 0x0010;
                    uint32_t target = (ext_pc + 0x20u) & 0xFFFFu;
                    int8_t disp = (int8_t)((int32_t)target - (int32_t)ext_pc - 0x10);
                    s.w16(ext_pc, (uint16_t)(0x3000u | (uint8_t)disp));
                    ext_pc += 2;
                    if (size_bytes == 1)
                        s.mem[target] = (uint8_t)val;
                    else if (size_bytes == 2)
                        s.w16(target, (uint16_t)val);
                    else
                        s.w32(target, val);
                    break;
                }
                case 4:
                    if (size_bytes == 4) {
                        s.w32(ext_pc, val);
                        ext_pc += 4;
                    } else {
                        s.w16(ext_pc, (uint16_t)(size_bytes == 1 ? (val & 0xFFu) : val));
                        ext_pc += 2;
                    }
                    break;
            }
            break;
    }
}

struct EaSpec {
    const char* name;
    int mode;
    int reg;
};

static const EaSpec kAllEas[] = {
    {"Dn", 0, 1},     {"An", 1, 1},     {"(An)", 2, 1},      {"(An)+", 3, 1},
    {"-(An)", 4, 1},  {"(d16,An)", 5, 1}, {"(d8,An,Xn)", 6, 1}, {"(xxx).W", 7, 0},
    {"(xxx).L", 7, 1}, {"(d16,PC)", 7, 2}, {"(d8,PC,Xn)", 7, 3}, {"#imm", 7, 4},
};

static bool is_mem_alterable(int mode, int reg) {
    return (mode >= 2 && mode <= 6) || (mode == 7 && reg <= 1);
}

static bool is_data_alterable(int mode, int reg) {
    return mode == 0 || is_mem_alterable(mode, reg);
}

static bool is_data_ea(int mode, int reg) { return mode != 1; }

static void run_suite_b(DiffStats& stats) {
    /* 1. Standard ALU: ADD, SUB, AND, OR, EOR (both dirs, B/W/L). */
    struct AluOp {
        const char* name;
        uint16_t base;
        bool has_ea_to_dn;
        bool has_dn_to_ea;
        bool allow_an;
    };
    const AluOp alu_ops[] = {
        {"ADD", 0xD000, true, true, true},
        {"SUB", 0x9000, true, true, true},
        {"AND", 0xC000, true, true, false},
        {"OR", 0x8000, true, true, false},
        {"EOR", 0xB000, false, true, false},
    };
    for (const auto& op : alu_ops) {
        for (int sz = 0; sz < 3; sz++) {
            int sbytes = (sz == 0) ? 1 : (sz == 1 ? 2 : 4);
            for (const auto& ea : kAllEas) {
                if (op.has_ea_to_dn && !(ea.mode == 1 && sz == 0) &&
                    (op.allow_an || ea.mode != 1)) {
                    char label[64];
                    std::snprintf(label, sizeof(label), "%s.%c_%s_to_D0", op.name, "BWL"[sz],
                                  ea.name);
                    compare_one(
                        label,
                        [&](TestSetup& s) {
                            s.d[0] = 0x12345678;
                            uint16_t opc = (uint16_t)(op.base | (0 << 9) | (sz << 6) |
                                                      (ea.mode << 3) | ea.reg);
                            s.w16(kDefaultPC, opc);
                            uint32_t ext = kDefaultPC + 2;
                            setup_ea(s, ea.mode, ea.reg, 0x11223344, sbytes, ext);
                        },
                        stats);
                }
                if (op.has_dn_to_ea &&
                    (is_mem_alterable(ea.mode, ea.reg) ||
                     (std::string(op.name) == "EOR" && ea.mode == 0))) {
                    char label[64];
                    std::snprintf(label, sizeof(label), "%s.%c_D0_to_%s", op.name, "BWL"[sz],
                                  ea.name);
                    compare_one(
                        label,
                        [&](TestSetup& s) {
                            s.d[0] = 0x12345678;
                            uint16_t opc = (uint16_t)(op.base | (0 << 9) | ((sz + 4) << 6) |
                                                      (ea.mode << 3) | ea.reg);
                            s.w16(kDefaultPC, opc);
                            uint32_t ext = kDefaultPC + 2;
                            setup_ea(s, ea.mode, ea.reg, 0x11223344, sbytes, ext);
                        },
                        stats);
                }
            }
        }
    }

    /* 2. ADDA, SUBA, CMPA (W/L, all EAs). */
    const struct {
        const char* name;
        uint16_t base;
    } addr_ops[] = {{"ADDA", 0xD0C0}, {"SUBA", 0x90C0}, {"CMPA", 0xB0C0}};
    for (const auto& op : addr_ops) {
        for (int is_l = 0; is_l < 2; is_l++) {
            int sbytes = is_l ? 4 : 2;
            uint16_t opmode = is_l ? 7u : 3u;
            for (const auto& ea : kAllEas) {
                char label[64];
                std::snprintf(label, sizeof(label), "%s.%c_%s", op.name, is_l ? 'L' : 'W', ea.name);
                compare_one(
                    label,
                    [&](TestSetup& s) {
                        s.a[0] = 0x2000;
                        uint16_t opc = (uint16_t)((op.base & 0xF000u) | (0 << 9) | (opmode << 6) |
                                                  (ea.mode << 3) | ea.reg);
                        s.w16(kDefaultPC, opc);
                        uint32_t ext = kDefaultPC + 2;
                        setup_ea(s, ea.mode, ea.reg, 0x00001234, sbytes, ext);
                    },
                    stats);
            }
        }
    }

    /* 3. Immediate ALU: ORI, ANDI, SUBI, ADDI, EORI, CMPI. */
    const struct {
        const char* name;
        uint16_t base;
        bool allow_pc;
    } imm_ops[] = {
        {"ORI", 0x0000, false},  {"ANDI", 0x0200, false}, {"SUBI", 0x0400, false},
        {"ADDI", 0x0600, false}, {"EORI", 0x0A00, false}, {"CMPI", 0x0C00, true},
    };
    for (const auto& op : imm_ops) {
        for (int sz = 0; sz < 3; sz++) {
            int sbytes = (sz == 0) ? 1 : (sz == 1 ? 2 : 4);
            for (const auto& ea : kAllEas) {
                bool valid = is_data_alterable(ea.mode, ea.reg) ||
                             (op.allow_pc && ea.mode == 7 && (ea.reg == 2 || ea.reg == 3));
                if (!valid) continue;
                char label[64];
                std::snprintf(label, sizeof(label), "%s.%c_%s", op.name, "BWL"[sz], ea.name);
                compare_one(
                    label,
                    [&](TestSetup& s) {
                        uint16_t opc =
                            (uint16_t)(op.base | (sz << 6) | (ea.mode << 3) | ea.reg);
                        s.w16(kDefaultPC, opc);
                        uint32_t ext = kDefaultPC + 2;
                        if (sz == 2) {
                            s.w32(ext, 0x11223344);
                            ext += 4;
                        } else {
                            s.w16(ext, sz == 0 ? 0x0055 : 0x1234);
                            ext += 2;
                        }
                        setup_ea(s, ea.mode, ea.reg, 0x22334455, sbytes, ext);
                    },
                    stats);
            }
        }
    }

    /* ORI/ANDI/EORI to CCR and SR. */
    for (uint16_t opc : {uint16_t(0x003C), uint16_t(0x023C), uint16_t(0x0A3C), uint16_t(0x007C),
                        uint16_t(0x027C), uint16_t(0x0A7C)}) {
        char label[32];
        std::snprintf(label, sizeof(label), "IMM_SR_0x%04X", opc);
        compare_one(
            label,
            [&](TestSetup& s) {
                s.sr = 0x2705;
                s.w16(kDefaultPC, opc);
                s.w16(kDefaultPC + 2, 0x000A);
            },
            stats);
    }

    /* 4. ADDQ / SUBQ (Dn, An, memory). */
    for (int is_sub = 0; is_sub < 2; is_sub++) {
        for (int sz = 0; sz < 3; sz++) {
            int sbytes = (sz == 0) ? 1 : (sz == 1 ? 2 : 4);
            for (const auto& ea : kAllEas) {
                if (!is_data_alterable(ea.mode, ea.reg) && !(ea.mode == 1 && sz > 0)) continue;
                char label[64];
                std::snprintf(label, sizeof(label), "%s.%c_%s", is_sub ? "SUBQ" : "ADDQ",
                              "BWL"[sz], ea.name);
                compare_one(
                    label,
                    [&](TestSetup& s) {
                        uint16_t opc = (uint16_t)(0x5000 | (3 << 9) | (is_sub << 8) | (sz << 6) |
                                                  (ea.mode << 3) | ea.reg);
                        s.w16(kDefaultPC, opc);
                        uint32_t ext = kDefaultPC + 2;
                        setup_ea(s, ea.mode, ea.reg, 0x10002000, sbytes, ext);
                    },
                    stats);
            }
        }
    }

    /* 5. ADDX / SUBX / CMPM / CMP. */
    for (int sz = 0; sz < 3; sz++) {
        int sbytes = (sz == 0) ? 1 : (sz == 1 ? 2 : 4);
        for (int is_sub = 0; is_sub < 2; is_sub++) {
            for (int rm = 0; rm < 2; rm++) {
                char label[32];
                std::snprintf(label, sizeof(label), "%sX.%c_%s", is_sub ? "SUB" : "ADD", "BWL"[sz],
                              rm ? "mem" : "reg");
                compare_one(
                    label,
                    [&](TestSetup& s) {
                        s.sr = 0x2710; /* X=1 */
                        s.d[0] = 0x11223344;
                        s.d[1] = 0x55667788;
                        s.a[0] = 0x2200 + (uint32_t)sbytes;
                        s.a[1] = 0x2300 + (uint32_t)sbytes;
                        s.w32(0x2200, 0x11223344);
                        s.w32(0x2300, 0x55667788);
                        uint16_t opc = (uint16_t)((is_sub ? 0x9100 : 0xD100) | (1 << 9) |
                                                  (sz << 6) | (rm << 3) | 0);
                        s.w16(kDefaultPC, opc);
                    },
                    stats);
            }
        }
        char clabel[32];
        std::snprintf(clabel, sizeof(clabel), "CMPM.%c", "BWL"[sz]);
        compare_one(
            clabel,
            [&](TestSetup& s) {
                s.a[0] = 0x2200;
                s.a[1] = 0x2300;
                s.w32(0x2200, 0x12345678);
                s.w32(0x2300, 0x12345678);
                s.w16(kDefaultPC, (uint16_t)(0xB108 | (1 << 9) | (sz << 6) | 0));
            },
            stats);
        for (const auto& ea : kAllEas) {
            if (ea.mode == 1 && sz == 0) continue;
            std::snprintf(clabel, sizeof(clabel), "CMP.%c_%s", "BWL"[sz], ea.name);
            compare_one(
                clabel,
                [&](TestSetup& s) {
                    s.d[0] = 0x11223344;
                    s.w16(kDefaultPC,
                          (uint16_t)(0xB000 | (0 << 9) | (sz << 6) | (ea.mode << 3) | ea.reg));
                    uint32_t ext = kDefaultPC + 2;
                    setup_ea(s, ea.mode, ea.reg, 0x11223344, sbytes, ext);
                },
                stats);
        }
    }

    /* 6. CLR, NEG, NEGX, NOT, TST. */
    const struct {
        const char* name;
        uint16_t base;
        bool allow_pc_imm;
    } unary_ops[] = {
        {"NEGX", 0x4000, false}, {"CLR", 0x4200, false}, {"NEG", 0x4400, false},
        {"NOT", 0x4600, false},  {"TST", 0x4A00, true},
    };
    for (const auto& op : unary_ops) {
        for (int sz = 0; sz < 3; sz++) {
            int sbytes = (sz == 0) ? 1 : (sz == 1 ? 2 : 4);
            for (const auto& ea : kAllEas) {
                bool valid = op.allow_pc_imm ? is_data_ea(ea.mode, ea.reg)
                                             : is_data_alterable(ea.mode, ea.reg);
                if (!valid) continue;
                char label[64];
                std::snprintf(label, sizeof(label), "%s.%c_%s", op.name, "BWL"[sz], ea.name);
                compare_one(
                    label,
                    [&](TestSetup& s) {
                        s.sr = 0x2710;
                        s.w16(kDefaultPC, (uint16_t)(op.base | (sz << 6) | (ea.mode << 3) | ea.reg));
                        uint32_t ext = kDefaultPC + 2;
                        setup_ea(s, ea.mode, ea.reg, 0x12345678, sbytes, ext);
                    },
                    stats);
            }
        }
    }

    /* 7. NBCD, TAS, Scc. */
    for (const auto& ea : kAllEas) {
        if (!is_data_alterable(ea.mode, ea.reg)) continue;
        char label[64];
        std::snprintf(label, sizeof(label), "NBCD_%s", ea.name);
        compare_one(
            label,
            [&](TestSetup& s) {
                s.w16(kDefaultPC, (uint16_t)(0x4800 | (ea.mode << 3) | ea.reg));
                uint32_t ext = kDefaultPC + 2;
                setup_ea(s, ea.mode, ea.reg, 0x25, 1, ext);
            },
            stats);

        std::snprintf(label, sizeof(label), "TAS_%s", ea.name);
        compare_one(
            label,
            [&](TestSetup& s) {
                s.w16(kDefaultPC, (uint16_t)(0x4AC0 | (ea.mode << 3) | ea.reg));
                uint32_t ext = kDefaultPC + 2;
                setup_ea(s, ea.mode, ea.reg, 0x7F, 1, ext);
            },
            stats);

        for (int cond_true = 0; cond_true < 2; cond_true++) {
            std::snprintf(label, sizeof(label), "Scc_%s_%s", cond_true ? "T" : "F", ea.name);
            compare_one(
                label,
                [&](TestSetup& s) {
                    uint16_t cond = cond_true ? 0x0u : 0x1u;
                    s.w16(kDefaultPC,
                          (uint16_t)(0x50C0 | (cond << 8) | (ea.mode << 3) | ea.reg));
                    uint32_t ext = kDefaultPC + 2;
                    setup_ea(s, ea.mode, ea.reg, 0x55, 1, ext);
                },
                stats);
        }
    }

    /* 8. Bit ops: BTST, BCHG, BCLR, BSET (static & dynamic). */
    const char* bit_names[] = {"BTST", "BCHG", "BCLR", "BSET"};
    for (int subop = 0; subop < 4; subop++) {
        for (int is_dyn = 0; is_dyn < 2; is_dyn++) {
            for (const auto& ea : kAllEas) {
                bool valid = (subop == 0) ? is_data_ea(ea.mode, ea.reg) && !(is_dyn == 0 && ea.mode == 7 && ea.reg == 4)
                                          : is_data_alterable(ea.mode, ea.reg);
                if (!valid) continue;
                for (int bitval : {3, 21}) {
                    if (ea.mode != 0 && bitval == 21) continue;
                    char label[64];
                    std::snprintf(label, sizeof(label), "%s_%s_b%d_%s", bit_names[subop],
                                  is_dyn ? "dyn" : "imm", bitval, ea.name);
                    compare_one(
                        label,
                        [&](TestSetup& s) {
                            uint16_t opc = is_dyn
                                               ? (uint16_t)(0x0100 | (2 << 9) | (subop << 6) |
                                                            (ea.mode << 3) | ea.reg)
                                               : (uint16_t)(0x0800 | (subop << 6) | (ea.mode << 3) |
                                                            ea.reg);
                            s.w16(kDefaultPC, opc);
                            uint32_t ext = kDefaultPC + 2;
                            if (is_dyn) {
                                s.d[2] = (uint32_t)bitval;
                            } else {
                                s.w16(ext, (uint16_t)bitval);
                                ext += 2;
                            }
                            setup_ea(s, ea.mode, ea.reg, 0xAAAAAAAAu, ea.mode == 0 ? 4 : 1, ext);
                        },
                        stats);
                }
            }
        }
    }

    /* 9. Shifts/rotates: register & memory. */
    for (int type = 0; type < 4; type++) {
        for (int dir = 0; dir < 2; dir++) {
            for (int sz = 0; sz < 3; sz++) {
                for (int cnt : {0, 1, 7, 16, 31}) {
                    if (cnt == 0 || cnt > 8) {
                        /* Dynamic register count */
                        char label[48];
                        std::snprintf(label, sizeof(label), "SHF_t%d_d%d_%c_dyn%d", type, dir,
                                      "BWL"[sz], cnt);
                        compare_one(
                            label,
                            [&](TestSetup& s) {
                                s.sr = 0x2710;
                                s.d[0] = 0x81234567u;
                                s.d[1] = (uint32_t)cnt;
                                s.w16(kDefaultPC, (uint16_t)(0xE020 | (1 << 9) | (dir << 8) |
                                                             (sz << 6) | (type << 3) | 0));
                            },
                            stats);
                    }
                    if (cnt >= 1 && cnt <= 8) {
                        char label[48];
                        std::snprintf(label, sizeof(label), "SHF_t%d_d%d_%c_imm%d", type, dir,
                                      "BWL"[sz], cnt);
                        compare_one(
                            label,
                            [&](TestSetup& s) {
                                s.sr = 0x2710;
                                s.d[0] = 0x81234567u;
                                s.w16(kDefaultPC, (uint16_t)(0xE000 | ((cnt & 7) << 9) | (dir << 8) |
                                                             (sz << 6) | (type << 3) | 0));
                            },
                            stats);
                    }
                }
            }
            for (const auto& ea : kAllEas) {
                if (!is_mem_alterable(ea.mode, ea.reg)) continue;
                char label[48];
                std::snprintf(label, sizeof(label), "MSHF_t%d_d%d_%s", type, dir, ea.name);
                compare_one(
                    label,
                    [&](TestSetup& s) {
                        s.sr = 0x2710;
                        s.w16(kDefaultPC,
                              (uint16_t)(0xE0C0 | (type << 9) | (dir << 8) | (ea.mode << 3) | ea.reg));
                        uint32_t ext = kDefaultPC + 2;
                        setup_ea(s, ea.mode, ea.reg, 0x8123, 2, ext);
                    },
                    stats);
            }
        }
    }

    /* 10. MULU / MULS / DIVU / DIVS. */
    for (int is_signed = 0; is_signed < 2; is_signed++) {
        for (uint16_t op2 : {uint16_t(0), uint16_t(1), uint16_t(0x5555), uint16_t(0x8000),
                             uint16_t(0xFFFF)}) {
            for (const auto& ea : kAllEas) {
                if (ea.mode == 1) continue;
                if (ea.mode != 0 && ea.mode != 2 && ea.mode != 7) continue;
                char label[48];
                std::snprintf(label, sizeof(label), "MUL%c_0x%04X_%s", is_signed ? 'S' : 'U', op2,
                              ea.name);
                compare_one(
                    label,
                    [&](TestSetup& s) {
                        s.d[0] = 0x12348765u;
                        s.w16(kDefaultPC, (uint16_t)((is_signed ? 0xC1C0 : 0xC0C0) | (0 << 9) |
                                                     (ea.mode << 3) | ea.reg));
                        uint32_t ext = kDefaultPC + 2;
                        setup_ea(s, ea.mode, ea.reg, op2, 2, ext);
                    },
                    stats);
            }
        }

        const struct {
            uint32_t dvd;
            uint16_t dvs;
            const char* tag;
        } div_cases[] = {
            {0x00010000u, 0x0003u, "norm1"},
            {0x12345678u, 0x7FFFu, "norm2"},
            {0xFFF00000u, 0xFFFDu, "neg"},
            {0x7FFF0000u, 0x0001u, "ovf"},
            {0x00050000u, 0x0000u, "div0"},
        };
        for (const auto& dc : div_cases) {
            for (const auto& ea : kAllEas) {
                if (ea.mode == 1) continue;
                if (ea.mode != 0 && ea.mode != 2 && ea.mode != 7) continue;
                char label[48];
                std::snprintf(label, sizeof(label), "DIV%c_%s_%s", is_signed ? 'S' : 'U', dc.tag,
                              ea.name);
                compare_one(
                    label,
                    [&](TestSetup& s) {
                        s.d[0] = dc.dvd;
                        s.w16(kDefaultPC, (uint16_t)((is_signed ? 0x81C0 : 0x80C0) | (0 << 9) |
                                                     (ea.mode << 3) | ea.reg));
                        uint32_t ext = kDefaultPC + 2;
                        setup_ea(s, ea.mode, ea.reg, dc.dvs, 2, ext);
                    },
                    stats);
            }
        }
    }

    /* 11. MOVE (all sizes, including -(An) destination and mem-to-mem). */
    for (int sz = 0; sz < 3; sz++) {
        uint16_t sz_bits = (sz == 0) ? 1u : (sz == 1 ? 3u : 2u);
        int sbytes = (sz == 0) ? 1 : (sz == 1 ? 2 : 4);
        for (const auto& src : kAllEas) {
            if (src.mode == 1 && sz == 0) continue;
            for (int dst_mode : {0, 2, 3, 4, 5, 7}) {
                int dst_reg = (dst_mode == 7) ? 0 : 2;
                char label[64];
                std::snprintf(label, sizeof(label), "MOVE.%c_%s_to_m%d", "BWL"[sz], src.name,
                              dst_mode);
                compare_one(
                    label,
                    [&](TestSetup& s) {
                        uint16_t opc = (uint16_t)((sz_bits << 12) | (dst_reg << 9) |
                                                  (dst_mode << 6) | (src.mode << 3) | src.reg);
                        s.w16(kDefaultPC, opc);
                        uint32_t ext = kDefaultPC + 2;
                        setup_ea(s, src.mode, src.reg, 0x11223344u, sbytes, ext, 0x2200);
                        uint32_t dst_ext = ext;
                        setup_ea(s, dst_mode, dst_reg, 0xAABBCCDDu, sbytes, dst_ext, 0x2400);
                    },
                    stats);
            }
        }
    }

    /* 12. MOVEC, MOVES, RTD, BKPT, MOVE SR/CCR/USP. */
    for (uint16_t creg : {uint16_t(0x000), uint16_t(0x001), uint16_t(0x800), uint16_t(0x801),
                          uint16_t(0x002)}) {
        for (int to_ctrl = 0; to_ctrl < 2; to_ctrl++) {
            char label[48];
            std::snprintf(label, sizeof(label), "MOVEC_%s_0x%03X", to_ctrl ? "to" : "from", creg);
            compare_one(
                label,
                [&](TestSetup& s) {
                    s.d[0] = 0x12345678u;
                    s.vbr = 0x00001000u;
                    s.sfc = 3;
                    s.dfc = 5;
                    s.w16(kDefaultPC, (uint16_t)(0x4E7A | to_ctrl));
                    s.w16(kDefaultPC + 2, creg);
                },
                stats);
        }
    }

    for (int sz = 0; sz < 3; sz++) {
        int sbytes = (sz == 0) ? 1 : (sz == 1 ? 2 : 4);
        for (int to_ea = 0; to_ea < 2; to_ea++) {
            for (const auto& ea : kAllEas) {
                if (!is_mem_alterable(ea.mode, ea.reg)) continue;
                char label[48];
                std::snprintf(label, sizeof(label), "MOVES.%c_%s_%s", "BWL"[sz],
                              to_ea ? "to" : "from", ea.name);
                compare_one(
                    label,
                    [&](TestSetup& s) {
                        s.sfc = 1;
                        s.dfc = 2;
                        s.d[0] = 0x11223344u;
                        s.w16(kDefaultPC,
                              (uint16_t)(0x0E00 | (sz << 6) | (ea.mode << 3) | ea.reg));
                        s.w16(kDefaultPC + 2, (uint16_t)(to_ea ? 0x0800 : 0x0000));
                        uint32_t ext = kDefaultPC + 4;
                        setup_ea(s, ea.mode, ea.reg, 0xAABBCCDDu, sbytes, ext);
                    },
                    stats);
            }
        }
    }

    compare_one(
        "RTD",
        [&](TestSetup& s) {
            s.w32(kDefaultSSP, 0x1800);
            s.w16(0x1800, 0x4E71);
            s.w16(kDefaultPC, 0x4E74);
            s.w16(kDefaultPC + 2, 8);
        },
        stats);

    compare_one(
        "BKPT",
        [&](TestSetup& s) { s.w16(kDefaultPC, 0x4848); },
        stats);

    compare_one(
        "MOVE_SR_to_D0",
        [&](TestSetup& s) { s.w16(kDefaultPC, 0x40C0); },
        stats);
    compare_one(
        "MOVE_SR_to_mem",
        [&](TestSetup& s) {
            s.a[0] = 0x2200;
            s.w16(kDefaultPC, 0x40D0);
        },
        stats);
    compare_one(
        "MOVE_SR_priv_trap",
        [&](TestSetup& s) {
            s.sr = 0x0000;
            s.w16(kDefaultPC, 0x40C0);
        },
        stats);
    compare_one(
        "MOVE_CCR_to_D0",
        [&](TestSetup& s) {
            s.sr = 0x0015;
            s.w16(kDefaultPC, 0x42C0);
        },
        stats);
    compare_one(
        "MOVE_CCR_to_mem",
        [&](TestSetup& s) {
            s.sr = 0x0015;
            s.a[0] = 0x2200;
            s.w16(kDefaultPC, 0x42D0);
        },
        stats);
    compare_one(
        "MOVE_USP_to_A0",
        [&](TestSetup& s) { s.w16(kDefaultPC, 0x4E68); },
        stats);
    compare_one(
        "MOVE_A0_to_USP",
        [&](TestSetup& s) {
            s.a[0] = 0x6000;
            s.w16(kDefaultPC, 0x4E60);
        },
        stats);

    /* 13. Control, CHK, exceptions, and interrupts. */
    compare_one(
        "Bcc_B_not_taken",
        [&](TestSetup& s) {
            s.sr = 0x2700; /* Z=0 */
            s.w16(kDefaultPC, 0x6704); /* BEQ.S +4 */
        },
        stats);
    compare_one(
        "Bcc_W_not_taken",
        [&](TestSetup& s) {
            s.sr = 0x2700;
            s.w16(kDefaultPC, 0x6700);
            s.w16(kDefaultPC + 2, 0x0010);
        },
        stats);
    compare_one(
        "Bcc_W_taken",
        [&](TestSetup& s) {
            s.sr = 0x2704; /* Z=1 */
            s.w16(kDefaultPC, 0x6700);
            s.w16(kDefaultPC + 2, 0x0010);
            s.w16(kDefaultPC + 2 + 0x10, 0x4E71);
        },
        stats);
    compare_one(
        "CHK_pass",
        [&](TestSetup& s) {
            s.d[0] = 5;
            s.d[1] = 10;
            s.w16(kDefaultPC, 0x4181);
        },
        stats);
    compare_one(
        "CHK_gt_bound",
        [&](TestSetup& s) {
            s.d[0] = 20;
            s.d[1] = 10;
            s.w16(kDefaultPC, 0x4181);
        },
        stats);
    compare_one(
        "CHK_lt_zero",
        [&](TestSetup& s) {
            s.d[0] = 0xFFFFFFFFu;
            s.d[1] = 10;
            s.w16(kDefaultPC, 0x4181);
        },
        stats);
    compare_one(
        "TRAP_0",
        [&](TestSetup& s) { s.w16(kDefaultPC, 0x4E40); },
        stats);
    compare_one(
        "TRAPV_trap",
        [&](TestSetup& s) {
            s.sr = 0x2702; /* V=1 */
            s.w16(kDefaultPC, 0x4E76);
        },
        stats);
    compare_one(
        "TRAPV_notrap",
        [&](TestSetup& s) {
            s.sr = 0x2700;
            s.w16(kDefaultPC, 0x4E76);
        },
        stats);
    compare_one(
        "RTE_fmt0",
        [&](TestSetup& s) {
            s.w16(kDefaultSSP, 0x2000);
            s.w32(kDefaultSSP + 2, 0x1800);
            s.w16(kDefaultSSP + 6, 0x0080);
            s.w16(0x1800, 0x4E71);
            s.w16(kDefaultPC, 0x4E73);
        },
        stats);
    compare_one(
        "RTE_fmt_error",
        [&](TestSetup& s) {
            s.w16(kDefaultSSP, 0x2000);
            s.w32(kDefaultSSP + 2, 0x1800);
            s.w16(kDefaultSSP + 6, 0x3080); /* unsupported format 3 */
            s.w16(kDefaultPC, 0x4E73);
        },
        stats);
    compare_one(
        "RESET",
        [&](TestSetup& s) { s.w16(kDefaultPC, 0x4E70); },
        stats);
    compare_one(
        "ILLEGAL",
        [&](TestSetup& s) { s.w16(kDefaultPC, 0x4AFC); },
        stats);
    compare_one(
        "LINE_A",
        [&](TestSetup& s) { s.w16(kDefaultPC, 0xA000); },
        stats);
    compare_one(
        "LINE_F",
        [&](TestSetup& s) { s.w16(kDefaultPC, 0xF000); },
        stats);
    {
        stats.total++;
        TestSetup s;
        s.sr = 0xA700;
        s.w16(kDefaultPC, 0x4E71);
        CpuPair p(s);
        m68k_step(&p.r68);
        p.moira.execute();
        p.moira.execute();
        compare_state("TRACE_NOP", p, -p.r68.cycles_remaining, (int)p.moira.getClock(), stats);
    }
    {
        stats.total++;
        TestSetup s;
        s.sr = 0x2000;
        s.w16(kDefaultPC, 0x4E71);
        s.w16(kDefaultPC + 2, 0x4E71);
        CpuPair p(s);
        p.moira.setIPL(3);
        m68k_step(&p.r68);
        p.moira.execute();
        m68k_set_irq(&p.r68, 3);
        m68k_step(&p.r68);
        p.moira.execute();
        compare_state("IRQ_LEVEL_3", p, -p.r68.cycles_remaining, (int)p.moira.getClock(), stats);
    }
}

/* Suite C: DBcc loop-mode differential sweep across loopable instruction families. */
static void run_loop_case(const std::string& name, uint16_t body_op, uint16_t dbcc_op,
                          uint16_t init_d0, uint16_t init_sr, DiffStats& stats) {
    stats.total++;
    TestSetup s;
    s.sr = init_sr;
    s.d[0] = init_d0;
    s.d[1] = 0x12345678u;
    s.d[2] = 0x00000011u;
    s.a[0] = 0x2200;
    s.a[1] = 0x2300;
    s.a[2] = 0x2400;
    s.w32(0x2200, 0x11223344u);
    s.w32(0x2204, 0x55667788u);
    s.w32(0x2208, 0x99AABBCCu);
    s.w32(0x220C, 0xDDEEFF00u);
    s.w32(0x2300, 0x00000001u);
    s.w32(0x2304, 0x00000002u);
    s.w32(0x2308, 0x00000003u);
    s.w32(0x230C, 0x00000004u);
    s.w16(kDefaultPC, body_op);
    s.w16(kDefaultPC + 2, dbcc_op);
    s.w16(kDefaultPC + 4, 0xFFFC); /* -4 */
    s.w16(kDefaultPC + 6, 0x4E71); /* NOP after loop */

    CpuPair p(s);
    int r68_total = 0;
    int moira_total = 0;

    for (int step = 0; step < 16; step++) {
        int r68_before = -p.r68.cycles_remaining;
        int moira_before = (int)p.moira.getClock();

        m68k_step(&p.r68);
        p.moira.execute();

        int r68_step = (-p.r68.cycles_remaining) - r68_before;
        int moira_step = (int)p.moira.getClock() - moira_before;
        r68_total += r68_step;
        moira_total += moira_step;

        char sname[80];
        std::snprintf(sname, sizeof(sname), "%s_step%d", name.c_str(), step);
        if (!compare_state(sname, p, r68_step, moira_step, stats)) {
            return;
        }
        if (p.r68.pc == kDefaultPC + 6) break;
    }

    if (r68_total != moira_total) {
        char msg[64];
        std::snprintf(msg, sizeof(msg), "total cycles r68=%d moira=%d", r68_total, moira_total);
        stats.fail(name, msg);
    }
}

static void run_suite_c(DiffStats& stats) {
    struct LoopCase {
        const char* name;
        uint16_t body;
    };
    const LoopCase cases[] = {
        {"MOVE.B_D1_(A0)+", 0x10C1},
        {"MOVE.W_D1_(A0)+", 0x30C1},
        {"MOVE.L_D1_(A0)+", 0x20C1},
        {"MOVE.W_D1_-(A0)", 0x3101},
        {"MOVE.L_D1_-(A0)", 0x2101},
        {"MOVE.B_(A0)+_(A1)+", 0x12D8},
        {"MOVE.W_(A0)+_(A1)+", 0x32D8},
        {"MOVE.L_(A0)+_(A1)+", 0x22D8},
        {"MOVE.L_-(A0)_-(A1)", 0x2320},
        {"MOVE.W_(A0)_(A1)", 0x3290},
        {"CLR.B_(A0)+", 0x4218},
        {"CLR.W_(A0)+", 0x4258},
        {"CLR.L_(A0)+", 0x4298},
        {"TST.B_(A0)+", 0x4A18},
        {"TST.W_(A0)+", 0x4A58},
        {"TST.L_(A0)+", 0x4A98},
        {"NEG.W_(A0)+", 0x4458},
        {"NEGX.L_(A0)+", 0x4098},
        {"NOT.W_(A0)+", 0x4658},
        {"NBCD_(A0)+", 0x4818},
        {"ADD.W_(A0)+_D1", 0xD258},
        {"ADD.L_(A0)+_D1", 0xD298},
        {"ADD.W_D1_(A0)+", 0xD358},
        {"ADDA.W_(A0)+_A2", 0xD4D8},
        {"ADDA.L_(A0)+_A2", 0xD5D8},
        {"CMP.W_(A0)+_D1", 0xB258},
        {"CMP.L_(A0)+_D1", 0xB298},
        {"CMPA.W_(A0)+_A2", 0xB4D8},
        {"CMPM.W_(A0)+_(A1)+", 0xB348},
        {"CMPM.L_(A0)+_(A1)+", 0xB388},
        {"ADDX.W_-(A0)_-(A1)", 0xD348},
        {"ABCD_-(A0)_-(A1)", 0xC308},
        {"LSL.W_(A0)+", 0xE3D8},
    };
    for (const auto& c : cases) {
        run_loop_case(std::string("LOOP_") + c.name, c.body, 0x51C8 /* DBRA D0 */, 2, 0x2700,
                      stats);
    }
    /* Condition-termination loop: DBEQ D0 with TST.B (A0)+ where 2nd byte is 0x00. */
    run_loop_case("LOOP_COND_DBEQ_TSTB", 0x4A18, 0x57C8 /* DBEQ D0 */, 5, 0x2700, stats);
}

} // namespace

int main() {
    DiffStats a, b, c;

    run_suite_a(a);
    std::printf("Suite A (65536 opcodes loop eligibility): %d checked, %d mismatches\n", a.total,
                a.mismatches);

    run_suite_b(b);
    std::printf("Suite B (single-instruction parity):      %d checked, %d mismatches\n", b.total,
                b.mismatches);

    run_suite_c(c);
    std::printf("Suite C (DBcc loop-mode parity):          %d checked, %d mismatches\n", c.total,
                c.mismatches);

    int total_mismatches = a.mismatches + b.mismatches + c.mismatches;
    return total_mismatches == 0 ? 0 : 1;
}
