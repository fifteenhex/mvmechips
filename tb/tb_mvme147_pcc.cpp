// tb_mvme147_pcc.cpp - the PCC core, checked against the MVME147 manuals.
//
//     make check-mvme147_pcc
//
// Every expectation is derived from the MVME147S MPU VMEmodule User's
// Manual (MVME147S/D3, April 2000), chapters 4 and 5, and written out
// where it is used, with the page. None was obtained by running the core
// and copying what it did. Where the manual is silent and the core had to
// choose, the check says "(unverified)" and doc/pcc.md lists the choice.
//
// SPDX-License-Identifier: GPL-2.0-or-later
#include "Vmvme147_pcc.h"
#include "verilated.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <vector>

static Vmvme147_pcc *top;
static int fails, checks;

static void ck(const char *w, bool ok) {
    checks++;
    if (ok) printf("  ok   %s\n", w);
    else { printf("  FAIL %s\n", w); fails++; }
}
static void ckv(const char *w, unsigned got, unsigned want) {
    checks++;
    if (got == want) printf("  ok   %s\n", w);
    else { printf("  FAIL %s: got %x want %x\n", w, got, want); fails++; }
}

// ---- the board around the chip --------------------------------------
static uint8_t mem[0x10000];
static int mem_lat = 1;           // clocks from request to acknowledge
static int mem_wait;
static bool mem_hold;             // never acknowledge (to look inside)
static unsigned last_fc;
static std::deque<uint8_t> scsi_in;   // bytes the WD33C93 has for memory
static std::vector<uint8_t> scsi_out; // bytes memory gave the WD33C93
static bool scsi_take = false;    // WD33C93 wants bytes (to SCSI)

static int port_of(uint32_t a) {  // 0 = 32-bit, 1 = 8-bit, 2 = 16-bit
    if (a >= 0x8000 && a < 0x9000) return 1;
    if (a >= 0x9000 && a < 0xa000) return 2;
    return 0;
}
static bool berr_at(uint32_t a) { return a >= 0xf000; }

// drive the inputs that depend on the chip's outputs, then evaluate
static void board() {
    top->mack = 0; top->merr = 0; top->mport = 0;
    top->sc_drq = top->sc_dir ? scsi_take : !scsi_in.empty();
    top->sc_rdata = scsi_in.empty() ? 0 : scsi_in.front();
    top->eval();
}

static void clk(bool tick = false, bool us = false) {
    top->tick_en = tick;
    top->us_en = us;
    // memory: answer a request after mem_lat clocks
    bool ack = false;
    if (top->mreq && !mem_hold) {
        if (mem_wait < mem_lat) mem_wait++;
        else ack = true;
    } else mem_wait = 0;
    board();
    if (ack) {
        uint32_t a = top->maddr & 0xffff;
        last_fc = top->mfc;
        if (berr_at(a)) top->merr = 1;
        else {
            top->mack = 1;
            top->mport = port_of(a);
            if (top->mwrite) {
                for (unsigned i = 0; i < top->msize; i++) {
                    unsigned off = ((a & 3) + i);
                    mem[(a & ~3u) + off] = (top->mwdata >> ((3 - off) * 8)) & 0xff;
                }
            } else {
                uint32_t v = 0;
                for (unsigned off = 0; off < 4; off++)
                    v |= (uint32_t)mem[(a & ~3u) + off] << ((3 - off) * 8);
                top->mrdata = v;
            }
        }
        top->eval();
        mem_wait = 0;
    }
    bool dack = top->sc_dack;
    bool dir = top->sc_dir;
    uint8_t wbyte = top->sc_wdata;
    top->clk = 0; top->eval();
    top->clk = 1; top->eval();
    if (dack) {
        if (dir) scsi_out.push_back(wbyte);
        else if (!scsi_in.empty()) scsi_in.pop_front();
    }
    top->tick_en = 0; top->us_en = 0;
    top->cs = 0; top->cs_lpt = 0; top->cs_scsi = 0; top->we = 0;
    top->cpu_berr = 0; top->par_err = 0; top->iack = 0;
    board();
}
static void clks(int n) { for (int i = 0; i < n; i++) clk(); }
// one 6.25 us timer tick: a clock with tick_en, then three without
static void tick(int n = 1) {
    for (int i = 0; i < n; i++) { clk(true); clk(); clk(); clk(); }
}
static void usec(int n) { for (int i = 0; i < n; i++) { clk(false, true); clk(); } }

// ---- CPU accesses (byte lanes: offset 0 is D31-24) --------------------
static void acc(uint32_t a, int size, bool w, uint32_t v) {
    top->cs = 1; top->we = w;
    top->addr = (a >> 2) & 0xf;
    unsigned off = a & 3;
    unsigned be = 0;
    for (int i = 0; i < size; i++) be |= 8u >> (off + i);
    top->be = be;
    top->din = v << ((4 - off - size) * 8);
    board();
}
static void wr8(uint32_t a, uint8_t v) { acc(a, 1, true, v); clk(); }
static void wr16(uint32_t a, uint16_t v) { acc(a, 2, true, v); clk(); }
static void wr32(uint32_t a, uint32_t v) { acc(a, 4, true, v); clk(); }
static uint32_t rdn(uint32_t a, int size) {
    acc(a, size, false, 0);
    uint32_t v = top->dout >> ((4 - (a & 3) - size) * 8);
    if (size < 4) v &= (1u << (size * 8)) - 1;
    clk();
    return v;
}
static uint8_t rd8(uint32_t a) { return rdn(a, 1); }
static uint16_t rd16(uint32_t a) { return rdn(a, 2); }
static uint32_t rd32(uint32_t a) { return rdn(a, 4); }

// an interrupt acknowledge at `lvl`, looked at combinationally
struct Iack { bool vec_oe, scc, pass; unsigned vec; };
static Iack iack(int lvl) {
    top->iack = 1; top->iack_lvl = lvl; board();
    Iack r{(bool)top->iack_vec_oe, (bool)top->iack_scc, (bool)top->iack_pass, top->iack_vec};
    top->iack = 0; board();
    return r;
}

static void reset(bool por) {
    top->rst = 1; top->por = por;
    clks(4);
    top->rst = 0; top->por = 0;
    clk();
}

enum {
    TADR = 0x00, DADR = 0x04, BCNT = 0x08, DHLD = 0x0c,
    T1PRE = 0x10, T1CNT = 0x12, T2PRE = 0x14, T2CNT = 0x16,
    T1IC = 0x18, T1C = 0x19, T2IC = 0x1a, T2C = 0x1b, ACF = 0x1c, WDOG = 0x1d,
    LPTIC = 0x1e, LPTC = 0x1f, DMAIC = 0x20, DMACS = 0x21, BERRIC = 0x22,
    DMAST = 0x23, ABTIC = 0x24, TBLFC = 0x25, SERIC = 0x26, GPC = 0x27,
    LANIC = 0x28, GPS = 0x29, SCSIIC = 0x2a, SLAVE = 0x2b, SW1 = 0x2c,
    IVB = 0x2d, SW2 = 0x2e, REVL = 0x2f
};
static const uint8_t MINTEN = 0x10;

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    top = new Vmvme147_pcc;
    top->lpt_ack_n = 1; top->lpt_fault_n = 1; top->stat12 = 1;
    board();
    reset(true);

    printf("reset values (D3 pp. 4-5..4-21: 'cleared by reset')\n");
    {
        bool allz = true;
        for (unsigned a = 0x18; a <= 0x2e; a++) {
            if (a == GPS) continue;
            uint8_t v = rd8(a);
            if (a == DMAST || a == DMACS) { if (v) allz = false; continue; }
            if (v) { allz = false; printf("    %02x = %02x\n", a, v); }
        }
        ck("every control register reads 0 after reset", allz);
        ckv("PuReset set by power-up reset, ParErr clear (p. 4-16)", rd8(GPS), 0x02);
        ckv("revision level 0 for initial parts (p. 4-21)", rd8(REVL), 0x00);
        ckv("no interrupt requested", top->ipl, 0);
        wr8(GPS, 0x02);
        ckv("PuReset cleared by writing 1", rd8(GPS), 0x00);
        reset(false);
        ckv("PuReset not set by a reset that is not power-up", rd8(GPS), 0x00);
    }

    printf("register read-back\n");
    {
        wr8(T1IC, 0xff);
        ckv("timer 1 int control: IntStat not writable, bits 6..4 read 0", rd8(T1IC), 0x0f);
        wr8(T1IC, 0x00);
        wr8(TBLFC, 0xff);
        ckv("table FC: three bits (p. 4-13)", rd8(TBLFC), 0x07);
        wr8(SERIC, 0x1f);
        ckv("serial: Int/Ext*, enable, level (p. 4-13)", rd8(SERIC) & 0x1f, 0x1f);
        wr8(SERIC, 0);
        wr8(IVB, 0xff);
        ckv("vector base: bits 7..4 (p. 4-20)", rd8(IVB), 0xf0);
        wr8(SLAVE, 0xa5);
        ckv("slave base: all eight bits (p. 4-17)", rd8(SLAVE), 0xa5);
        ckv("RBA4..0 to the board", top->rba, 0x05);
        ckv("WAITRMC to the board", top->waitrmc, 1);
        ckv("LANA25..24 to the board", top->lana, 2);
        wr8(GPC, 0x0f);
        ckv("ParEn1..0 to the board", top->par_en, 3);
        ckv("WWPar to the board", top->wwpar, 1);
        ckv("LbToEn to the board", top->lbto_en, 1);
        wr8(GPC, 0);
        wr8(SW1, 0x0b);
        ckv("software int 1: bit 7 follows enable (p. 4-20)", rd8(SW1), 0x8b);
        wr8(SW1, 0x03);
        ckv("software int 1 disabled: bit 7 low", rd8(SW1), 0x03);
        wr8(SW1, 0);
        wr32(TADR, 0x12345677);
        ckv("table address bits 1..0 read zero (p. 4-1)", rd32(TADR), 0x12345674);
        wr32(DADR, 0x89abcdef);
        ckv("data address: 32 bits", rd32(DADR), 0x89abcdef);
        wr32(BCNT, 0xffffffff);
        ckv("byte count: L, 0000, DFC, 24-bit count (p. 4-3)", rd32(BCNT), 0x87ffffff);
        wr8(DADR + 2, 0x55);
        ckv("a byte write to a 32-bit register touches one lane", rd32(DADR), 0x89ab55ef);
        wr16(T1PRE, 0xbeef);
        wr16(T2PRE, 0x1234);
        reset(false);
        ckv("timer 1 preload 'not affected by reset' (p. 4-4)", rd16(T1PRE), 0xbeef);
        ckv("timer 2 preload 'not affected by reset'", rd16(T2PRE), 0x1234);
        ckv("data address 'not affected by reset'", rd32(DADR), 0x89ab55ef);
    }

    printf("tick timers (pp. 4-4..4-7)\n");
    {
        wr16(T1PRE, 0xfff0);
        tick(3);
        ckv("disabled: the counter holds the preload", rd16(T1CNT), 0xfff0);
        wr8(T1C, 0x01);
        tick(3);
        ckv("Enable without EnaCnt: stopped", rd16(T1CNT), 0xfff0);
        wr8(T1C, 0x03);
        tick(5);
        ckv("counts up once per tick", rd16(T1CNT), 0xfff5);
        wr8(T1C, 0x01);
        tick(4);
        ckv("EnaCnt cleared: value kept", rd16(T1CNT), 0xfff5);
        wr8(T1C, 0x03);
        tick(10);
        ckv("reaches $FFFF", rd16(T1CNT), 0xffff);
        ckv("no roll-over yet", rd8(T1C) >> 4, 0);
        tick(1);
        ckv("from $FFFF the next tick loads the preload", rd16(T1CNT), 0xfff0);
        ckv("the overflow counter counted the roll-over", rd8(T1C) >> 4, 1);
        // period: 65536 - preload = 16 ticks per roll-over
        tick(16 * 3);
        ckv("period 65536 - preload: three more roll-overs in 48 ticks", rd8(T1C) >> 4, 4);
        ckv("and the count is back at the preload", rd16(T1CNT), 0xfff0);
        tick(16 * 12);
        ckv("the overflow counter wraps at 16", rd8(T1C) >> 4, 0);
        tick(16 * 3);
        wr8(T1C, 0x07);
        ckv("ClrOvf clears the overflow counter, reads 0", rd8(T1C), 0x03);
        wr8(T1C, 0x00);
        ckv("Enable cleared: counter reloaded", rd16(T1CNT), 0xfff0);
        // timer 2 runs on its own
        wr16(T2PRE, 0xfffe);
        wr8(T2C, 0x03);
        tick(2);
        ckv("timer 2: period 2 rolls over after 2 ticks", rd8(T2C) >> 4, 1);
        wr8(T2C, 0x00);
    }

    printf("timer interrupts (p. 4-5)\n");
    {
        wr8(IVB, 0x40);
        wr8(GPC, MINTEN);
        wr16(T1PRE, 0xfffc);
        wr8(T1C, 0x03);
        tick(4);
        ckv("a carry with the interrupt disabled sets nothing", rd8(T1IC), 0x00);
        wr8(T1IC, 0x04);               // level 4, still disabled
        tick(3); clk(true);
        ckv("not even for a clock at the carry", top->ipl, 0);
        clks(3);
        wr8(T1IC, 0x0c);
        ckv("enabling after the carry sets nothing (edge)", rd8(T1IC), 0x0c);
        ckv("and requests nothing", top->ipl, 0);
        tick(4);
        ckv("a carry while enabled sets IntStat", rd8(T1IC), 0x8c);
        ckv("level 4 requested", top->ipl, 4);
        Iack r = iack(4);
        ck("acknowledged by the PCC at level 4", r.vec_oe && !r.pass && !r.scc);
        ckv("vector = IVB | 8 (tick timer 1, p. 4-20)", r.vec, 0x48);
        r = iack(3);
        ck("an acknowledge at another level is passed on", !r.vec_oe && r.pass);
        wr8(GPC, 0);
        ckv("MIntEn low: nothing requested (p. 4-15)", top->ipl, 0);
        ckv("but IntStat stays", rd8(T1IC), 0x8c);
        wr8(GPC, MINTEN);
        wr8(T1IC, 0x8c);
        ckv("writing 1 to IntStat clears it", rd8(T1IC), 0x0c);
        ckv("and the request", top->ipl, 0);
        tick(1);
        ckv("a tick that is not a carry does not set it", rd8(T1IC), 0x0c);
        tick(3);
        ckv("set again by the next carry", rd8(T1IC), 0x8c);
        wr8(T1IC, 0x04);
        ckv("disabling clears IntStat", rd8(T1IC), 0x04);
        wr8(T1IC, 0x00);
        tick(4);
        wr8(T1IC, 0x08);
        tick(4);
        ckv("level 0 with enable: IntStat set", rd8(T1IC), 0x88);
        ckv("level 0 requests nothing (p. 4-5)", top->ipl, 0);
        wr8(T1IC, 0x80);
        wr8(T1C, 0);
        wr16(T2PRE, 0xffff);
        wr8(T2IC, 0x0e);
        wr8(T2C, 0x03);
        tick(1);
        ckv("timer 2 at level 6", top->ipl, 6);
        r = iack(6);
        ckv("vector = IVB | 9 (tick timer 2)", r.vec, 0x49);
        wr8(T2C, 0); wr8(T2IC, 0x80);
        ckv("cleared", top->ipl, 0);
    }

    printf("interrupt priority and the VMEchip (pp. 4-15, 5-17)\n");
    {
        top->vme_lirq = 1 << (5 - 1);
        board();
        ckv("a VMEchip request at level 5 reaches the IPL", top->ipl, 5);
        Iack r = iack(5);
        ck("nothing of the PCC's at 5: passed to the VMEchip", r.pass && !r.vec_oe);
        wr8(SW1, 0x0d);
        r = iack(5);
        ck("software int 1 at 5: the PCC answers first", r.vec_oe && !r.pass);
        ckv("vector IVB | $A (software interrupt 1)", r.vec, 0x4a);
        wr8(SW2, 0x0f);
        ckv("software int 2 at 7 is the highest level", top->ipl, 7);
        r = iack(7);
        ckv("vector IVB | $B (software interrupt 2)", r.vec, 0x4b);
        wr8(GPC, 0);
        ckv("MIntEn low gates the VMEchip's requests too (p. 4-32)", top->ipl, 0);
        r = iack(5);
        ck("and the PCC does not answer an acknowledge", !r.vec_oe && r.pass);
        wr8(GPC, MINTEN);
        wr8(SW1, 0); wr8(SW2, 0);
        top->vme_lirq = 0; board();
        ckv("idle", top->ipl, 0);
        // two PCC sources on one level: the lower id is chosen (unverified)
        wr8(SW1, 0x0b); wr8(SW2, 0x0b);
        r = iack(3);
        ckv("two at level 3: the lower source id answers (unverified)", r.vec, 0x4a);
        wr8(SW1, 0); wr8(SW2, 0);
    }

    printf("watchdog (p. 4-8)\n");
    {
        wr16(T1PRE, 0xfffe);           // a timer 1 roll-over every 2 ticks
        wr8(T1C, 0x03);
        wr8(WDOG, 0x30);               // limit 3, disabled
        tick(10);
        ckv("disabled: no time-out", rd8(WDOG) & 0x08, 0);
        wr8(WDOG, 0x31);
        tick(2 * 2);
        ckv("two roll-overs: no time-out yet", rd8(WDOG) & 0x08, 0);
        tick(2);
        ckv("count reaches the limit: WdTO", rd8(WDOG) & 0x08, 0x08);
        ckv("the FAIL LED / BRDFAIL* (p. 5-10)", top->wd_fail, 1);
        ckv("WdRst clear: no reset", top->reset_out, 0);
        wr8(WDOG, 0x3b);               // clear WdTO and the count, stay enabled
        ckv("WdTO cleared by writing 1, WdClr reads 0", rd8(WDOG), 0x31);
        tick(2 * 2);
        wr8(WDOG, 0x33);               // WdClr before the third roll-over
        tick(2 * 2);
        ckv("WdClr restarted the count", rd8(WDOG) & 0x08, 0);
        tick(2);
        ckv("and the limit is counted from there", rd8(WDOG) & 0x08, 0x08);
        wr8(WDOG, 0x3f);               // WdRst, clear, enable
        tick(2 * 3);
        ckv("WdRst: the time-out resets the board", top->reset_out, 1);
        reset(false);
        ckv("the reset clears WdRst, so reset_out falls", top->reset_out, 0);
        ckv("WdTO survives a reset that is not power-up (D3 p. 4-8)", rd8(WDOG), 0x08);
        reset(true);
        ckv("power-up reset clears WdTO", rd8(WDOG), 0x00);
        wr8(GPS, 0x02);
    }

    printf("AC fail, bus error, abort: level 7 (pp. 4-7, 4-11, 4-13)\n");
    {
        wr8(IVB, 0x40);
        wr8(GPC, MINTEN);
        wr8(ACF, 0x08);
        top->acfail = 1; board();
        clks(6);
        ckv("sampled on the 6.25 us tick: nothing before one (unverified)", rd8(ACF), 0x48);
        wr8(ACF, 0x00);
        tick(2);
        ckv("ACFAIL state in bit 6", rd8(ACF), 0x40);
        ckv("not enabled: no interrupt", top->ipl, 0);
        wr8(ACF, 0x08);
        clk();
        ckv("enabling with ACFAIL active is a leading edge", rd8(ACF), 0xc8);
        ckv("level 7", top->ipl, 7);
        ckv("vector IVB | 0", iack(7).vec, 0x40);
        wr8(ACF, 0x88);
        clks(3);
        ckv("cleared by 1 and stays cleared while ACFAIL is held (edge)", rd8(ACF), 0x48);
        top->acfail = 0; board(); tick(2);
        top->acfail = 1; board(); tick(2);
        ckv("a new edge sets it again", rd8(ACF) & 0x80, 0x80);
        wr8(ACF, 0x00);
        ckv("disabling clears it", rd8(ACF), 0x40);
        top->acfail = 0; board(); tick(2);

        top->cpu_berr = 1; clk();
        ckv("bus error not enabled: nothing", rd8(BERRIC), 0x00);
        wr8(BERRIC, 0x08);
        top->cpu_berr = 1; clk();
        ckv("bus error while enabled sets IntStat", rd8(BERRIC), 0x88);
        ckv("vector IVB | 1", iack(7).vec, 0x41);
        wr8(BERRIC, 0x88);
        ckv("cleared by 1", rd8(BERRIC), 0x08);
        wr8(BERRIC, 0);

        wr8(ABTIC, 0x08);
        top->abort_sw = 1; board();
        tick(2);
        top->abort_sw = 0; board();
        tick(8);
        ckv("a press shorter than the debounce is not seen (unverified length)", rd8(ABTIC), 0x08);
        top->abort_sw = 1; board();
        tick(8);
        ckv("a held press: Abort state and IntStat", rd8(ABTIC), 0xc8);
        ckv("vector IVB | 2", iack(7).vec, 0x42);
        top->abort_sw = 0; board();
        tick(8);
        ckv("released: state low, IntStat held", rd8(ABTIC), 0x88);
        wr8(ABTIC, 0x88);
        ckv("cleared by 1", rd8(ABTIC), 0x08);
        wr8(ABTIC, 0);
        // all three at once: AC fail (id 0) answers first (unverified)
        wr8(BERRIC, 0x08); top->cpu_berr = 1; clk();
        wr8(ACF, 0x08); top->acfail = 1; board(); tick(2);
        ckv("ACFAIL and BERR both at 7: id 0 first (unverified)", iack(7).vec, 0x40);
        wr8(ACF, 0); wr8(BERRIC, 0); top->acfail = 0; board(); tick(2);
    }

    printf("serial and LAN: level sensitive (pp. 4-13, 4-15)\n");
    {
        wr8(SERIC, 0x0d);              // vector from the Z8530
        top->scc_int = 1; board(); clks(3);
        ckv("serial IntStat follows the SCC", rd8(SERIC), 0x8d);
        ckv("level 5", top->ipl, 5);
        Iack r = iack(5);
        ck("Int/Ext* low: the Z8530 supplies the vector", r.scc && !r.vec_oe && !r.pass);
        wr8(SERIC, 0x1d);
        r = iack(5);
        ck("Int/Ext* high: the PCC supplies it", r.vec_oe && !r.scc);
        ckv("vector IVB | 3", r.vec, 0x43);
        top->scc_int = 0; board(); clks(3);
        ckv("SCC idle: IntStat low", rd8(SERIC), 0x1d);
        top->scc_int = 1; board(); clks(3);
        wr8(SERIC, 0x15);
        ckv("disabled: IntStat low", rd8(SERIC), 0x15);
        top->scc_int = 0; board(); wr8(SERIC, 0);

        wr8(LANIC, 0x0a);
        top->lan_int = 1; board(); clks(3);
        ckv("LAN IntStat follows the LANCE", rd8(LANIC), 0x8a);
        ckv("vector IVB | 4", iack(2).vec, 0x44);
        top->lan_int = 0; board(); clks(3);
        ckv("LANCE idle: low", rd8(LANIC), 0x0a);
        wr8(LANIC, 0);
    }

    printf("SCSI port (pp. 4-16, 4-17)\n");
    {
        wr8(SCSIIC, 0x0c);
        top->sbic_int = 1; board(); clks(3);
        ckv("the WD33C93's interrupt shows in bit 7", rd8(SCSIIC), 0x8c);
        ckv("vector IVB | 5", iack(4).vec, 0x45);
        top->sbic_int = 0; board(); clks(3);
        ckv("and goes with it", rd8(SCSIIC), 0x0c);
        top->scsi_rst_in = 1; board(); tick(2);
        ckv("SCSI RST: state bit 5, RstInt bit 6, bit 7 = OR", rd8(SCSIIC), 0xec);
        wr8(SCSIIC, 0x4c);
        clks(3);
        ckv("RstInt cleared by 1, stays while RST is held (edge)", rd8(SCSIIC), 0x2c);
        top->scsi_rst_in = 0; board(); tick(2);
        wr8(SCSIIC, 0x1c);
        ckv("RstSCSI drives SCSI RST (bit 4)", top->scsi_rst_out, 1);
        wr8(SCSIIC, 0);
        ckv("released", top->scsi_rst_out, 0);
        top->sbic_int = 1; board(); clks(3);
        ckv("chip interrupt with the port disabled: bit 7 low (unverified)", rd8(SCSIIC), 0x00);
        top->sbic_int = 0; board();
    }

    printf("printer (pp. 4-8, 4-9, 4-21, 4-22; 147-Diag's PCC test)\n");
    {
        top->lpt_ack_n = 0; board(); tick(2);      // no printer: ACK* low (below)
        wr8(LPTIC, 0x0b);              // enable, level 3, ACKPol 0
        tick(2);
        ckv("ACKPol 0, ACK* low: nothing", rd8(LPTIC), 0x0b);
        top->lpt_ack_n = 1; board(); tick(2);
        ckv("the rising edge of ACK* sets ACKInt and IntStat", rd8(LPTIC), 0xab);
        ckv("vector IVB | 7", iack(3).vec, 0x47);
        wr8(LPTIC, 0x2b);
        tick(2);
        ckv("ACKInt cleared by 1, and not set again while ACK* stays high", rd8(LPTIC), 0x0b);
        top->lpt_ack_n = 0; board(); tick(2);
        ckv("ACKPol 0: the falling edge sets nothing", rd8(LPTIC), 0x0b);
        // 147Bug 2.5's PCC test ($FF801A18): with no printer it writes
        // ACKPol|IEn ($18) and expects $B8 -- ACKInt set by selecting the
        // polarity ACK* already has. That needs ACK* low without a printer.
        wr8(LPTIC, 0x18);
        tick(2);
        ckv("ACKPol 1 selected with ACK* low: ACKInt ($18 reads $B8)", rd8(LPTIC), 0xb8);
        wr8(LPTIC, 0x68);
        tick(2);
        ckv("both cleared and ACKPol 0 ($68 reads $08)", rd8(LPTIC), 0x08);
        wr8(LPTIC, 0x3b);
        tick(2);
        ckv("ACKPol 1 again: set again", rd8(LPTIC), 0xbb);
        wr8(LPTIC, 0x3b);
        tick(2);
        ckv("cleared, stays clear while ACK* is low", rd8(LPTIC), 0x1b);
        top->lpt_ack_n = 1; board(); tick(2);
        ckv("ACKPol 1: the rising edge sets nothing", rd8(LPTIC), 0x1b);
        top->lpt_ack_n = 0; board(); tick(2);
        ckv("ACKPol 1: the falling edge sets ACKInt", rd8(LPTIC), 0xbb);
        wr8(LPTIC, 0x3b);
        top->lpt_fault_n = 0; board(); tick(2);
        ckv("the falling edge of FAULT* sets FaltInt", rd8(LPTIC), 0xdb);
        wr8(LPTIC, 0x13);
        ckv("disabling clears both", rd8(LPTIC), 0x13);
        top->lpt_fault_n = 1; board(); tick(2);
        wr8(LPTIC, 0);
        // status: ACK FAULT SELECT PE BSY - - STAT12
        top->lpt_ack_n = 0; top->lpt_fault_n = 1; top->lpt_select = 1;
        top->lpt_pe = 0; top->lpt_busy = 1; top->stat12 = 1; top->brev = 0;
        board(); clks(3);
        top->cs_lpt = 1; top->we = 0; top->be = 8; board();
        ckv("status: ACK true, SELECT, BSY, STAT12", top->dout >> 24, 0xa9);
        clk();
        top->lpt_ack_n = 1; top->lpt_fault_n = 0; top->lpt_select = 0;
        top->lpt_pe = 1; top->lpt_busy = 0; top->stat12 = 0; board(); clks(3);
        top->cs_lpt = 1; top->we = 0; top->be = 4; board();
        ckv("status on any lane: FAULT, PE", (top->dout >> 16) & 0xff, 0x50);
        clk();
        top->lpt_fault_n = 1; top->stat12 = 1; board();
        // auto strobe: 2 us delay, 2 us strobe
        top->cs_lpt = 1; top->we = 1; top->be = 8; top->din = 0x5a000000; board(); clk();
        ckv("data latched", top->lpt_data, 0x5a);
        usec(1);
        ckv("auto mode: no strobe during the 2 us delay", top->lpt_strobe, 0);
        usec(1);
        ckv("strobe after 2 us", top->lpt_strobe, 1);
        usec(1);
        ckv("strobe held", top->lpt_strobe, 1);
        usec(1);
        ckv("strobe of 2 us", top->lpt_strobe, 0);
        wr8(LPTC, 0x02);               // 8 us
        top->cs_lpt = 1; top->we = 1; top->be = 8; top->din = 0xa5000000; board(); clk();
        usec(7);
        ckv("StbTim: no strobe for 8 us", top->lpt_strobe, 0);
        usec(1);
        ckv("then the strobe", top->lpt_strobe, 1);
        usec(7);
        ckv("held", top->lpt_strobe, 1);
        usec(1);
        ckv("for 8 us", top->lpt_strobe, 0);
        wr8(LPTC, 0x01);               // manual mode
        top->cs_lpt = 1; top->we = 1; top->be = 8; top->din = 0x11000000; board(); clk();
        usec(3);
        ckv("manual mode: a write makes no strobe", top->lpt_strobe, 0);
        wr8(LPTC, 0x05);
        ckv("manual mode: bit 2 is the strobe", top->lpt_strobe, 1);
        wr8(LPTC, 0x08);
        ckv("bit 3 is INPUT PRIME", top->lpt_prime, 1);
        ckv("and auto mode's strobe is idle", top->lpt_strobe, 0);
        wr8(LPTC, 0);
    }

    printf("general purpose control and status (pp. 4-14..4-16)\n");
    {
        top->par_err = 1; clk();
        ckv("a parity error sets ParErr", rd8(GPS) & 1, 1);
        wr8(GPS, 0x01);
        ckv("cleared by 1", rd8(GPS) & 1, 0);
        top->reset_sw = 1; board(); tick(8);
        ckv("RESET switch: reset out", top->reset_out, 1);
        top->rst = 1; clks(2); top->rst = 0; clk();
        ckv("held through the reset it causes while pressed", top->reset_out, 1);
        top->reset_sw = 0; board(); tick(8);
        ckv("released", top->reset_out, 0);
        wr8(GPC, 0xa0);                // %101: disabled
        top->reset_sw = 1; board(); tick(8);
        ckv("RsDis %101: the switch is disabled", top->reset_out, 0);
        wr8(GPC, 0x80);
        ckv("any other pattern enables it", top->reset_out, 1);
        top->reset_sw = 0; board(); tick(8);
        wr8(GPC, 0);
    }

    printf("WD33C93 access through the PCC (pp. 3-7, 5-10)\n");
    {
        top->cs_scsi = 1; top->we = 1; top->be = 8; top->din = 0x17000000; board();
        ck("offset 0: address register (A0 = 0), written", top->sbic_cs && !top->sbic_a0 && top->sbic_we);
        ckv("with the byte", top->sbic_wdata, 0x17);
        clk();
        top->cs_scsi = 1; top->we = 0; top->be = 4; top->sbic_rdata = 0x3c; board();
        ck("offset 1: data register (A0 = 1), read", top->sbic_cs && top->sbic_a0 && !top->sbic_we);
        ckv("the WD33C93's byte on the bus", (top->dout >> 16) & 0xff, 0x3c);
        clk();
    }

    printf("DMA, from SCSI, direct mode (pp. 4-10..4-12, 5-8)\n");
    {
        wr8(IVB, 0x40); wr8(GPC, MINTEN);
        wr8(DMAIC, 0x0b);
        for (int i = 0; i < 10; i++) scsi_in.push_back(0x10 + i);
        memset(mem, 0xee, sizeof mem);
        wr32(DADR, 0x1001);
        wr32(BCNT, 0x0500000a);        // FC 5, 10 bytes
        mem_hold = true;
        wr8(DMACS, 0x01);
        clks(20);
        ckv("held at the first flush: offsets 1..3 full (UM LM LL)", rd8(DMAST), 0x07);
        ckv("holding register has them", rd32(DHLD) & 0x00ffffff, 0x101112);
        ckv("three bytes taken from the WD33C93", (unsigned)scsi_in.size(), 7);
        mem_hold = false;
        clks(60);
        ckv("DONE, enabled, nothing else", rd8(DMACS), 0x81);
        ckv("count reaches 0", rd32(BCNT) & 0xffffff, 0);
        ckv("data address advanced by 10", rd32(DADR), 0x100b);
        ckv("last increment 3 (Inc3), holding empty", rd8(DMAST), 0x40);
        bool ok = true;
        for (int i = 0; i < 10; i++) ok &= mem[0x1001 + i] == 0x10 + i;
        ck("the ten bytes are in memory in order", ok);
        ck("and nothing around them", mem[0x1000] == 0xee && mem[0x100b] == 0xee);
        ckv("data cycles carry DFC 5", last_fc, 5);
        ckv("DMA interrupt on the leading edge of enable and DONE", rd8(DMAIC), 0x8b);
        ckv("vector IVB | 6", iack(3).vec, 0x46);
        wr8(DMAIC, 0x8b);
        clks(3);
        ckv("cleared, and DONE held does not set it again (edge)", rd8(DMAIC), 0x0b);
        // DMAEN written 1 again while done: stays idle (p. 5-8)
        scsi_in.push_back(0x99);
        wr32(BCNT, 1);
        wr8(DMACS, 0x01);
        clks(20);
        ckv("writing 1 while enabled does not restart", (unsigned)scsi_in.size(), 1);
        wr8(DMACS, 0x00);
        ckv("disabling clears DONE and the status", rd8(DMACS), 0x00);
        ckv("and the increment", rd8(DMAST), 0x00);
        scsi_in.clear();
    }

    printf("DMA, from SCSI, with the CPU at the WD33C93 (147-Bug polls it)\n");
    {
        wr8(DMACS, 0x00);
        for (int i = 0; i < 12; i++) scsi_in.push_back(0x40 + i);
        memset(mem, 0xee, sizeof mem);
        wr32(DADR, 0x1000);
        wr32(BCNT, 0x0500000c);
        wr8(DMACS, 0x01);
        int clash = 0;
        for (int i = 0; i < 300; i++) {
            if (i % 3 != 2) {                   // the CPU reads the chip
                top->cs_scsi = 1; top->we = 0; top->be = 4;
                board();
                clash += top->sc_dack;
            }
            clk();
        }
        ckv("no /DACK in a clock the CPU is at the chip", clash, 0);
        ckv("every byte was taken once", (unsigned)scsi_in.size(), 0);
        ckv("DONE, enabled", rd8(DMACS), 0x81);
        ckv("count reaches 0", rd32(BCNT) & 0xffffff, 0);
        bool ok = true;
        for (int i = 0; i < 12; i++) ok &= mem[0x1000 + i] == 0x40 + i;
        ck("the twelve bytes are in memory in order", ok);
        wr8(DMACS, 0x00);
        scsi_in.clear();
    }

    printf("DMA, to SCSI (MS/SM* = 1)\n");
    {
        for (int i = 0; i < 16; i++) mem[0x2000 + i] = 0xa0 + i;
        scsi_out.clear();
        scsi_take = true;
        wr32(DADR, 0x2002);
        wr32(BCNT, 0x01000007);
        wr8(DMACS, 0x05);
        clks(80);
        ckv("DONE", rd8(DMACS), 0x85);
        ckv("seven bytes to the WD33C93", (unsigned)scsi_out.size(), 7);
        bool ok = scsi_out.size() == 7;
        for (unsigned i = 0; ok && i < 7; i++) ok &= scsi_out[i] == 0xa2 + i;
        ck("from $2002 on, in order", ok);
        ckv("last read was one byte (Inc1)", rd8(DMAST), 0x10);
        ckv("address advanced by 7", rd32(DADR), 0x2009);
        wr8(DMACS, 0);
        // stall the WD33C93: the holding register shows what is waiting
        scsi_take = false;
        wr32(DADR, 0x2000);
        wr32(BCNT, 0x01000004);
        wr8(DMACS, 0x05);
        clks(20);
        ckv("one longword read, all four bytes full", rd8(DMAST), 0x8f);
        ckv("holding register", rd32(DHLD), 0xa0a1a2a3);
        scsi_take = true;
        clk();
        clk();
        ckv("first byte sent: UU empties first", rd8(DMAST) & 0x0f, 0x03);
        clks(20);
        wr8(DMACS, 0);
        scsi_take = false;
    }

    printf("DMA, table walk (pp. 5-8, 5-9, Table 5-1)\n");
    {
        // two entries: $4000 x 5 bytes (L, FC 5), $4103 x 4 bytes (FC 1)
        auto put = [](uint32_t a, uint32_t v) {
            for (int i = 0; i < 4; i++) mem[a + i] = v >> (24 - 8 * i);
        };
        put(0x3000, 0x4000); put(0x3004, 0x85000005);
        put(0x3008, 0x4103); put(0x300c, 0x01000004);
        memset(mem + 0x4000, 0, 0x200);
        for (int i = 0; i < 9; i++) scsi_in.push_back(0x30 + i);
        wr32(TADR, 0x3000);
        wr8(TBLFC, 0x05);
        mem_hold = true;
        wr8(DMACS, 0x03);
        clks(4);
        ckv("the table is read with the table function code", top->mfc, 5);
        ckv("from the table address", top->maddr, 0x3000);
        mem_hold = false;
        clks(150);
        ckv("DONE after the last entry", rd8(DMACS), 0x83);
        bool ok = true;
        for (int i = 0; i < 5; i++) ok &= mem[0x4000 + i] == 0x30 + i;
        for (int i = 0; i < 4; i++) ok &= mem[0x4103 + i] == 0x35 + i;
        ck("block 1 at $4000, block 2 at $4103", ok);
        ckv("the table address stepped past both entries", rd32(TADR), 0x3010);
        ckv("the data address is the second block's end", rd32(DADR), 0x4107);
        ckv("the count register holds the last entry (no L)", rd32(BCNT), 0x01000000);
        ckv("the last data cycle used the entry's FC 1", last_fc, 1);
        wr8(DMACS, 0);
        scsi_in.clear();
    }

    printf("DMA errors (pp. 4-11, 5-9)\n");
    {
        scsi_in.assign(8, 0x55);
        wr32(DADR, 0xf000);
        wr32(BCNT, 0x01000004);
        wr8(DMACS, 0x01);
        clks(30);
        ckv("bus error on data: DMABEr and DONE", rd8(DMACS), 0x91);
        wr8(DMACS, 0);
        ckv("cleared by disabling", rd8(DMACS), 0x00);
        scsi_in.assign(8, 0x55);
        wr32(DADR, 0x8000);
        wr8(DMACS, 0x01);
        wr32(BCNT, 0x01000004);
        clks(30);
        ckv("an 8-bit port: 8BitEr and DONE", rd8(DMACS) & 0xc0, 0xc0);
        wr8(DMACS, 0);
        wr32(TADR, 0xf000);
        wr8(DMACS, 0x03);
        clks(20);
        ckv("bus error on the table: TWBEr and DONE", rd8(DMACS), 0x8b);
        wr8(DMACS, 0);
        wr32(TADR, 0x9000);
        wr8(DMACS, 0x03);
        clks(20);
        ckv("table entry in 16-bit memory: TblSizEr and DONE", rd8(DMACS), 0xa3);
        wr8(DMACS, 0);
        wr32(TADR, 0x9ffc);            // address in 16-bit memory, count in 32-bit
        wr8(DMACS, 0x03);
        clks(20);
        ckv("first longword of the entry in 16-bit memory: TblSizEr", rd8(DMACS), 0xa3);
        wr8(DMACS, 0);
        scsi_in.clear();
        wr32(BCNT, 0);
        wr8(DMACS, 0x01);
        clks(5);
        ckv("a zero count is done at once", rd8(DMACS), 0x81);
        wr8(DMACS, 0);
    }

    printf("registers past $102F\n");
    {
        acc(0x30, 1, false, 0);
        ckv("$FFFE1030..3F: not answered (unverified mirror)", top->dout_oe, 0);
        clk();
    }

    printf("tb_mvme147_pcc: %d checks, %d failed\n", checks, fails);
    delete top;
    return fails ? 1 : 0;
}
