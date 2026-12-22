// tb_mvme147_vmechip.cpp - the VMEchip core, checked against the MVME147
// manuals and against what the board in the rack read.
//
//     make check-mvme147_vmechip
//
// Expectations come from the MVME147S User's Manual (MVME147S/D3, April
// 2000) chapter 4 pp. 4-22..4-42 and chapter 5 pp. 5-2..5-6, and from the
// Installation and Use manual (VME147A/IH1) pp. 4-36..4-66 for the access
// types (R, R/W, R/C, R/S) it adds, each written out where it is used.
// One set of values is a MEASUREMENT: the rack MVME147's LCSR, read under
// Linux after 147-Bug had set it up (avme352-handoff, 2026-11-23). Where
// the manuals are silent and the core chose, the check says
// "(unverified)"; doc/vmechip.md lists those choices.
//
// SPDX-License-Identifier: GPL-2.0-or-later
#include "Vmvme147_vmechip.h"
#include "verilated.h"
#include <cstdint>
#include <cstdio>

static Vmvme147_vmechip *top;
static int fails, checks;
static const int SRESET_US = 50;     // the build's -GSRESET_US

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

// ---- the VMEbus around the chip ---------------------------------------
// One other board is modelled by the testbench: it can assert BR*, take
// BBSY*, and answers the chip's master cycles. When `grant_ext` is set the
// testbench is the arbiter (the chip is not system controller) and grants
// the chip's level as soon as the bus is free.
static bool grant_ext = true;
static unsigned other_br = 0;          // BR* lines the other board drives
static bool other_bbsy = false;
static int slave_mode = 0;             // 0 none, 1 DTACK, 2 BERR
static uint32_t slave_rdata = 0x11223344;
static int slave_lat = 2, slave_wait;
static unsigned last_am, last_addr, last_size; static bool last_iack, last_write;
static int vm_cycles;
static int dram_lat = 2, dram_wait;
static bool dram_berr = false;
static unsigned dram_reqs;

static void bus() {
    top->br_in = top->br_out | other_br;
    top->bbsy_in = top->bbsy_out || other_bbsy;
    if (grant_ext) {
        top->bg_in = (!top->bbsy_in && top->br_out) ? top->br_out : 0;
    }
    top->eval();
    top->br_in = top->br_out | other_br;
    top->bbsy_in = top->bbsy_out || other_bbsy;
    top->eval();
}

static void clk(bool us = false) {
    top->us_en = us;
    bus();
    // master cycles: answer after slave_lat clocks
    top->vm_dtack = 0; top->vm_berr = 0;
    if (top->vm_req && slave_mode) {
        if (slave_wait < slave_lat) slave_wait++;
        else {
            last_am = top->vm_am; last_addr = top->vm_addr; last_size = top->vm_size;
            last_iack = top->vm_iack; last_write = top->vm_write; vm_cycles++;
            if (slave_mode == 1) { top->vm_dtack = 1; top->vm_rdata = slave_rdata; }
            else top->vm_berr = 1;
            slave_wait = 0;
        }
    } else slave_wait = 0;
    // DRAM behind the slave
    top->ls_ack = 0; top->ls_berr = 0;
    if (top->ls_req) {
        if (dram_wait < dram_lat) dram_wait++;
        else {
            if (dram_berr) top->ls_berr = 1;
            else { top->ls_ack = 1; top->ls_rdata = 0xcafe0000 | (top->ls_addr & 0xffff); }
            dram_wait = 0; dram_reqs++;
        }
    } else dram_wait = 0;
    top->eval();
    top->clk = 0; top->eval();
    top->clk = 1; top->eval();
    top->us_en = 0;
    top->cs = 0; top->we = 0;
    top->vs_req = 0;
    bus();
}
static void clks(int n) { for (int i = 0; i < n; i++) clk(); }
static void usec(int n) { for (int i = 0; i < n; i++) { clk(true); clk(); } }

static void wr(unsigned a, uint8_t v) {
    top->cs = 1; top->we = 1; top->addr = a; top->din = v; bus(); clk();
}
static uint8_t rd(unsigned a) {
    top->cs = 1; top->we = 0; top->addr = a; bus();
    uint8_t v = top->dout;
    clk();
    return v;
}
static bool answers(unsigned a) {
    top->cs = 1; top->we = 0; top->addr = a; bus();
    bool r = top->dout_oe;
    top->cs = 0; bus();
    return r;
}

// a VMEbus-bound local cycle: request until ack or berr (or `limit` clocks)
struct Lm { bool ack, berr; uint32_t rdata; unsigned n; int clocks; };
static Lm local(uint32_t a, unsigned fc, unsigned size, bool write, uint32_t wdata = 0,
                bool iack = false, int limit = 400, bool us = false) {
    top->lm_req = 1; top->lm_addr = a; top->lm_fc = fc; top->lm_size = size;
    top->lm_write = write; top->lm_wdata = wdata; top->lm_iack = iack;
    Lm r{false, false, 0, 0, 0};
    for (int i = 0; i < limit; i++) {
        clk(us);
        r.clocks++;
        if (top->lm_ack || top->lm_berr) {
            r.ack = top->lm_ack; r.berr = top->lm_berr; r.rdata = top->lm_rdata; r.n = top->lm_n;
            break;
        }
    }
    top->lm_req = 0;
    clks(2);
    return r;
}

// a VMEbus master (another board) addressing the chip: one clock request,
// then wait for DTACK*/BERR* a few clocks
struct Vs { bool dtack, berr; uint32_t rdata; };
static Vs vme(uint32_t a, unsigned am, unsigned size, bool write, uint32_t wdata = 0, int wait = 12) {
    top->vs_req = 1; top->vs_iack = 0; top->vs_addr = a; top->vs_am = am;
    top->vs_size = size; top->vs_write = write; top->vs_wdata = wdata;
    bus();
    Vs r{false, false, 0};
    for (int i = 0; i < wait; i++) {
        clk();
        if (top->vs_dtack || top->vs_berr) {
            r.dtack = top->vs_dtack; r.berr = top->vs_berr; r.rdata = top->vs_rdata;
            break;
        }
    }
    clks(2);
    return r;
}
// a VMEbus IACK cycle at `lvl` reaching the chip's IACKIN*
struct Vi { bool dtack, out; uint8_t vec; };
static Vi vme_iack(int lvl, bool iackin = true) {
    top->vs_req = 1; top->vs_iack = 1; top->vs_iackin = iackin;
    top->vs_addr = (lvl << 1) | 1; top->vs_size = 1; top->vs_write = 0;
    bus();
    Vi r{false, (bool)top->vs_iackout, 0};
    clk();
    r.dtack = top->vs_dtack; r.vec = top->vs_rdata & 0xff;
    top->vs_iack = 0; top->vs_iackin = 0;
    clks(2);
    return r;
}

static void reset_all() {
    top->por = 1; top->lrst = 1; top->sysrst = 1;
    clks(3);
    top->por = 0; top->lrst = 0; top->sysrst = 0;
    clks(2);
}

enum {
    SYSCON = 0x01, REQ = 0x03, MCFG = 0x05, SCFG = 0x07, TCFG = 0x09, SAM = 0x0b,
    MAM = 0x0d, IMASK = 0x0f, UMASK = 0x11, UVEC = 0x13, IREQ = 0x15, STATID = 0x17,
    BES = 0x19, GBASE = 0x1b, GR0 = 0x21, GR1 = 0x23, BRDID = 0x25, GP0 = 0x27
};

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    top = new Vmvme147_vmechip;
    top->scon = 1;
    top->dram_log2 = 24;
    reset_all();

    printf("reset values (pp. 4-23..4-42; unused bits read 1, as the rack board's)\n");
    {
        ckv("$01: BRDFAIL set by reset, SCON from J3", rd(SYSCON), 0xf5);
        ckv("$03: request level 3 ('set to 1, 1 by any reset')", rd(REQ), 0x07);
        ckv("$05: master configuration cleared", rd(MCFG), 0x00);
        ckv("$07: slave configuration cleared", rd(SCFG), 0x5e);
        ckv("$09: ARBTO 1, VBTO 10, ACTO 11, LBTO 11", rd(TCFG), 0xef);
        ckv("$0B: slave AM cleared", rd(SAM), 0x00);
        ckv("$0D: master AM cleared", rd(MAM), 0x40);
        ckv("$0F: handler mask cleared, bit 0 reads 1", rd(IMASK), 0x01);
        ckv("$11: utility mask cleared", rd(UMASK), 0x01);
        ckv("$13: vector base cleared; UID = A3..A1 of $13 = %001", rd(UVEC), 0x01);
        ckv("$15: no interrupt request", rd(IREQ), 0xf8);
        ckv("$17: status/ID $0F (D00-D03 set)", rd(STATID), 0x0f);
        ckv("$19: no bus error", rd(BES), 0xf0);
        ckv("$1B: GCSR base $F (not mapped)", rd(GBASE), 0xff);
        ckv("GR0: LM3..0 set, chip ID %0001", rd(GR0), 0xf1);
        ckv("GR1: SCON, BRDFAIL (bits 3..2 unverified)", rd(GR1), 0x5c);
        ckv("board ID cleared", rd(BRDID), 0x00);
        ckv("GP CSR 0 all ones", rd(GP0), 0xff);
        ckv("GP CSR 1 cleared", rd(GP0 + 2), 0x00);
        ckv("GP CSR 4 cleared", rd(GP0 + 8), 0x00);
        ckv("the FAIL LED is lit until BRDFAIL is cleared (p. 3-3)", top->fail_led, 1);
        ckv("and SYSFAIL* is driven", top->sysfail_out, 1);
        ck("even addresses are not answered", !answers(0x00) && !answers(0x14));
        ck("$1D and $1F are not answered (unverified)", !answers(0x1d) && !answers(0x1f));
        ck("odd LCSR addresses answer", answers(0x01) && answers(0x1b));
    }

    printf("the rack board's LCSR (measured, 2026-11-23)\n");
    {
        top->scon = 0;
        wr(SYSCON, 0x00);              // 147-Bug clears BRDFAIL
        wr(REQ, 0x80);                 // DWB: take the bus
        clks(4);
        wr(REQ, 0x03);                 // release DWB: ROR keeps it
        wr(SCFG, 0x80);                // SLVEN
        wr(TCFG, 0x48);                // what 147-Bug writes ($FF805502)
        wr(SAM, 0xf3);
        wr(IMASK, 0xfe);
        wr(UVEC, 0x60);
        wr(GBASE, 0x0f);
        const uint8_t want[14] = {0xf0, 0x47, 0x00, 0xde, 0xc8, 0xf3, 0x40,
                                  0xff, 0x01, 0x61, 0xf8, 0x0f, 0xf0, 0xff};
        bool ok = true;
        for (int i = 0; i < 14; i++) {
            uint8_t v = rd(1 + 2 * i);
            if (v != want[i]) { ok = false; printf("    $%02x = %02x, board %02x\n", 1 + 2 * i, v, want[i]); }
        }
        ck("$01..$1B read f0 47 00 de c8 f3 40 ff 01 61 f8 0f f0 ff", ok);
        ckv("BRDFAIL cleared: the FAIL LED goes out", top->fail_led, 0);
        top->scon = 1;
    }

    printf("reset domains: 'any reset' and 'SYSRESET' (pp. 4-23..4-42)\n");
    {
        wr(MCFG, 0x2f); wr(SAM, 0xfb); wr(STATID, 0x5a); wr(GBASE, 0x03);
        wr(BRDID, 0x33); wr(GP0 + 2, 0x44); wr(IMASK, 0xaa); wr(UMASK, 0x54);
        wr(UVEC, 0x88); wr(TCFG, 0x00);
        top->lrst = 1; clks(2); top->lrst = 0; clks(2);
        ckv("a local reset keeps the master configuration", rd(MCFG), 0x2f);
        ckv("and the slave AM", rd(SAM), 0xfb);
        ckv("and the status/ID", rd(STATID), 0x5a);
        ckv("and the GCSR base", rd(GBASE), 0xf3);
        ckv("and the board ID", rd(BRDID), 0x33);
        ckv("and GP CSR 1", rd(GP0 + 2), 0x44);
        ckv("but clears the handler mask ('any reset')", rd(IMASK), 0x01);
        ckv("and the utility mask", rd(UMASK), 0x01);
        ckv("and the utility vector", rd(UVEC), 0x01);
        ckv("and sets LBTO, ACTO to 11 but keeps VBTO, ARBTO", rd(TCFG), 0x8f);
        ckv("and sets BRDFAIL", rd(SYSCON) & 0x04, 0x04);
        top->sysrst = 1; clks(2); top->sysrst = 0; clks(2);
        ckv("SYSRESET clears the master configuration", rd(MCFG), 0x00);
        ckv("and restores the GCSR base to $F", rd(GBASE), 0xff);
        ckv("and the status/ID to $0F", rd(STATID), 0x0f);
        ckv("and ARBTO 1, VBTO 10", rd(TCFG), 0xef);
        wr(SYSCON, 0x00);
    }

    printf("requester (pp. 4-24, 4-25, 5-5, 5-6)\n");
    {
        ckv("idle: no bus request", top->br_out, 0);
        wr(REQ, 0x80 | 3);
        clk();
        ck("DWB: holds the bus", rd(REQ) & 0x40);
        other_br = 1 << 1; bus(); clks(3);
        ck("DWB: kept while another level requests", rd(REQ) & 0x40);
        wr(REQ, 0x03);
        clks(2);
        ck("DWB cleared, release on request: released at once", !(rd(REQ) & 0x40));
        other_br = 0; bus();
        wr(REQ, 0x80 | 3); clks(2);
        wr(REQ, 0x08 | 3);             // RNEVER
        other_br = 1 << 2; bus(); clks(3);
        ck("RNEVER: kept despite another request", rd(REQ) & 0x40);
        wr(REQ, 0x03);
        clks(2);
        ck("RNEVER cleared: released", !(rd(REQ) & 0x40));
        other_br = 0; bus();
        // ROR with nobody else: kept after a cycle
        slave_mode = 1;
        Lm r = local(0x10000000, 5, 4, false);
        ck("a VMEbus read completes", r.ack);
        ck("ROR (RWD 0): the bus is kept after the cycle", rd(REQ) & 0x40);
        wr(REQ, 0x10 | 3);             // RWD: release when done
        clks(2);
        ck("RWD set: released (no cycle running)", !(rd(REQ) & 0x40));
        r = local(0x10000000, 5, 4, false);
        ck("RWD: a cycle completes", r.ack);
        ck("and the bus is released after it", !(rd(REQ) & 0x40));
        // the request level lags until a release (p. 4-24)
        wr(REQ, 0x80 | 3); clks(2);
        wr(REQ, 0x80 | 1);
        clks(3);
        ckv("level written while master: still reads 3", rd(REQ) & 3, 3);
        wr(REQ, 0x01);
        other_br = 1 << 2; bus(); clks(3); other_br = 0; bus();
        ckv("after the release it reads 1", rd(REQ) & 3, 1);
        wr(REQ, 0x80 | 1);
        clk();
        // with the testbench as arbiter the grant comes at once, so look
        // at the request through BGIN: block it for a clock
        ckv("and the next request is on BR1*", rd(REQ) & 0x40, 0x40);
        wr(REQ, 0x01); other_br = 1; bus(); clks(3); other_br = 0; bus();
        // level 2, made current by a release
        wr(REQ, 0x80 | 2); clks(2);
        wr(REQ, 0x02); other_br = 1; bus(); clks(3); other_br = 0; bus();
        ckv("level 2 after the release", rd(REQ) & 3, 2);
        // bus grant daisy chain: not requesting, a grant passes
        grant_ext = false;
        top->bg_in = 0x4; bus();
        ckv("not requesting: BG2IN passes to BG2OUT", top->bg_out, 0x4);
        wr(REQ, 0x80 | 2);
        top->bg_in = 0; bus();
        ckv("DWB: BR2* asserted", top->br_out, 0x4);
        top->bg_in = 0x4; bus();
        ckv("requesting: the grant is taken, not passed", top->bg_out, 0x0);
        clk();
        ck("and the chip holds BBSY*", top->bbsy_out);
        top->bg_in = 0; bus();
        // RONR: after a release, no new request until BR*n is negated
        wr(REQ, 0x20 | 2);             // RONR, release DWB
        // another board asks on our level (and one on 3): released
        other_br = (1 << 3) | (1 << 2); bus(); clks(2);
        ck("released to the other request", !top->bbsy_out);
        wr(REQ, 0x80 | 0x20 | 2);      // DWB again
        clks(2);
        ckv("RONR: no request while BR2* is still asserted", top->br_out, 0);
        other_br = 0; bus(); clks(2);
        ckv("BR2* negated: requests again", top->br_out, 0x4);
        wr(REQ, 0x03);
        grant_ext = true; top->bg_in = 0; bus(); clks(3);
        ck("idle again", !top->bbsy_out && !top->br_out);
    }

    printf("master: address modifiers (Table 4-5, pp. 4-26, 4-27)\n");
    {
        slave_mode = 1;
        struct { uint32_t a; unsigned fc; uint8_t am; uint32_t va; const char *w; } t[] = {
            {0x10000000, 1, 0x09, 0x10000000, "A32 user data $09"},
            {0x10000000, 2, 0x0a, 0x10000000, "A32 user program $0A"},
            {0x10000000, 5, 0x0d, 0x10000000, "A32 supervisor data $0D"},
            {0x10000000, 6, 0x0e, 0x10000000, "A32 supervisor program $0E"},
            {0x00800000, 5, 0x3d, 0x00800000, "below $01000000: A24 $3D"},
            {0x00800000, 2, 0x3a, 0x00800000, "below $01000000, user program: $3A"},
            {0xf0c00000, 5, 0x3d, 0x00c00000, "the $F0 window: A24, address $C00000 (p. 3-5)"},
            {0xffff1234, 5, 0x2d, 0x00001234, "above $FFFF0000: A16 $2D"},
            {0xffff1234, 1, 0x29, 0x00001234, "above $FFFF0000, user: A16 $29"},
        };
        for (auto &e : t) {
            local(e.a, e.fc, 2, false);
            ckv(e.w, last_am, e.am);
            if (e.va != e.a) ckv("  and the VMEbus address", last_addr, e.va);
        }
        wr(MCFG, 0x02);                // MASA24
        local(0x10000000, 5, 4, false);
        ckv("MASA24: standard AM for any address", last_am, 0x3d);
        wr(MCFG, 0x06);                // MASA24 and MASA16
        local(0x10000000, 6, 4, false);
        ckv("MASA16 wins over MASA24: short AM", last_am, 0x2e);
        wr(MCFG, 0x00);
        wr(MAM, 0x80 | 0x0b);          // AMSEL, AM $0B (block, as written)
        local(0x10000000, 5, 4, false);
        ckv("AMSEL: the register's AM, unchecked", last_am, 0x0b);
        wr(MAM, 0x0b);
        local(0x10000000, 5, 4, false);
        ckv("AMSEL clear: dynamic again", last_am, 0x0d);
        wr(MAM, 0);
    }

    printf("master: data width (pp. 4-25, 4-26)\n");
    {
        struct { uint32_t a; unsigned sz; unsigned mcfg; unsigned n; const char *w; } t[] = {
            {0x10000000, 4, 0x00, 4, "D32: an aligned longword in one cycle"},
            {0x10000002, 4, 0x00, 2, "longword at offset 2: a word first"},
            {0x10000001, 4, 0x00, 1, "longword at offset 1: a byte first"},
            {0x10000000, 4, 0x01, 2, "MASD16: D16 only"},
            {0xf1000000, 4, 0x00, 2, "above $F0000000: D16 regardless (p. 4-25)"},
            {0x10000001, 4, 0x08, 3, "MASUAT: three bytes at offset 1 in one cycle"},
            {0x10000001, 2, 0x08, 2, "MASUAT: a word at offset 1"},
            {0x10000001, 2, 0x00, 1, "no MASUAT: a word at offset 1 is a byte first"},
        };
        for (auto &e : t) {
            wr(MCFG, e.mcfg);
            Lm r = local(e.a, 5, e.sz, false);
            ckv(e.w, r.n, e.n);
        }
        wr(MCFG, 0);
        Lm r = local(0x10000000, 5, 4, false);
        ckv("read data from the slave", r.rdata, 0x11223344);
        r = local(0x10000000, 5, 4, true, 0xdeadbeef);
        ck("a write is acknowledged after DTACK*", r.ack && last_write);
    }

    printf("bus errors and time-outs (pp. 4-29, 4-30, 4-37)\n");
    {
        slave_mode = 2;
        Lm r = local(0x10000000, 5, 4, false);
        ck("VMEbus BERR* on our cycle: bus error to the 68030", r.berr && !r.ack);
        ckv("status VBERR", rd(BES), 0xf4);
        ckv("reading clears it", rd(BES), 0xf0);
        slave_mode = 1;
        // ACTO: no grant at all (make the chip let go of the bus first)
        other_br = 1; bus(); clks(3); other_br = 0;
        grant_ext = false; top->bg_in = 0; bus();
        ck("not bus master", !(rd(REQ) & 0x40));
        wr(TCFG, 0x80 | 0x00);         // ACTO 00 = 102 us, LBTO 00
        r = local(0x10000000, 5, 4, false, 0, false, 2000, true);
        ck("no grant within 102 us: bus error", r.berr);
        ckv("102 us after the request was seen (one clock)", r.clocks, 103);
        ckv("status ACTO", rd(BES), 0xf2);
        wr(TCFG, 0x80 | 0x04);         // 1.6 ms
        r = local(0x10000000, 5, 4, false, 0, false, 2000, true);
        ckv("ACTO 01: after 1.6 ms", r.clocks, 1601);
        wr(TCFG, 0x80 | 0x0c);         // disabled
        r = local(0x10000000, 5, 4, false, 0, false, 3000, true);
        ck("ACTO 11: no time-out", !r.berr && !r.ack);
        top->lm_req = 0; grant_ext = true; bus(); clks(30);
        rd(BES);
        // LBTO
        wr(TCFG, 0x80 | 0x0c | 0x00);  // LBTO 00 = 102 us
        top->lb_cycle = 1;
        int n = 0;
        for (; n < 1000 && !top->lb_berr; n++) clk(true);
        ckv("local bus time-out after 102 us", n, 102);
        top->lb_cycle = 0; clk();
        ckv("status LBTO", rd(BES), 0xf1);
        wr(TCFG, 0x80 | 0x0c | 0x02);  // 410 us
        top->lb_cycle = 1;
        for (n = 0; n < 1000 && !top->lb_berr; n++) clk(true);
        ckv("LBTO 10: 410 us", n, 410);
        top->lb_cycle = 0; clk();
        // the latest cause only
        slave_mode = 2;
        local(0x10000000, 5, 4, false);
        ckv("a later VBERR replaces LBTO", rd(BES), 0xf4);
        slave_mode = 1;
        wr(TCFG, 0x80 | 0x0c | 0x03);
        top->lb_cycle = 1;
        for (n = 0; n < 1000 && !top->lb_berr; n++) clk(true);
        ck("LBTO 11: disabled", !top->lb_berr);
        top->lb_cycle = 0; clk();
        // global time-out: system controller only
        wr(TCFG, 0x80 | 0x0f | 0x00);  // VBTO 00 = 102 us
        top->ds_active = 1;
        for (n = 0; n < 1000 && !top->gto_berr; n++) clk(true);
        ckv("global time-out drives BERR* after 102 us", n, 102);
        top->ds_active = 0; clk();
        ck("released with the strobes", !top->gto_berr);
        top->scon = 0;
        top->ds_active = 1;
        for (n = 0; n < 500 && !top->gto_berr; n++) clk(true);
        ck("not system controller: no global time-out", !top->gto_berr);
        top->ds_active = 0; top->scon = 1; clk();
        wr(TCFG, 0x6f);
    }

    printf("write posting (pp. 4-27, 4-34)\n");
    {
        slave_mode = 1;
        grant_ext = false; top->bg_in = 0; bus();
        wr(MCFG, 0x20);                // MASWP, SLVEN clear
        int c0 = vm_cycles;
        Lm r = local(0x10000000, 5, 4, true, 0x01020304);
        ck("MASWP, SLVEN clear: acknowledged before the bus is ours", r.ack);
        ckv("nothing on the bus yet", vm_cycles - c0, 0);
        grant_ext = true; bus(); clks(10);
        ckv("the posted write went out once the bus was granted", vm_cycles - c0, 1);
        ck("as a write", last_write);
        // a bus error on a posted write: WPBERR, level 7, no BERR to the 68030
        wr(UMASK, 0x80); wr(UVEC, 0xa8);
        slave_mode = 2;
        r = local(0x10000000, 5, 4, true, 0);
        ck("posted: acknowledged", r.ack && !r.berr);
        clks(10);
        ckv("BERR* on the posted write: utility interrupt at level 7", top->lirq, 0x40);
        ckv("VBERR is not set for a posted cycle (p. 4-37)", rd(BES), 0xf0);
        slave_mode = 1;
        r = local(0xe, 0, 1, false, 0, true);        // IACK level 7
        ckv("acknowledged by the VMEchip: vector UVB | 7", r.rdata & 0xff, 0xaf);
        ckv("and the request is gone (unverified)", top->lirq, 0);
        // SLVEN set: wait for mastership before acknowledging
        wr(SCFG, 0x80);
        other_br = 1; bus(); clks(3); other_br = 0;
        grant_ext = false; top->bg_in = 0; bus();
        r = local(0x10000000, 5, 4, true, 0, false, 50);
        ck("MASWP with SLVEN: no acknowledge without the bus", !r.ack);
        grant_ext = true; bus(); clks(10);
        r = local(0x10000000, 5, 4, true, 0);
        ck("with the bus: acknowledged", r.ack);
        clks(10);
        wr(SCFG, 0); wr(MCFG, 0); wr(UMASK, 0); wr(UVEC, 0);
    }

    printf("interrupter (pp. 4-35, 4-36; rack-measured release)\n");
    {
        wr(STATID, 0xb4);
        wr(IREQ, 3);
        ckv("IRQ3* asserted", top->irq_out, 1 << 2);
        ckv("reads f8 | level while pending (rack)", rd(IREQ), 0xfb);
        Vi v = vme_iack(2);
        ck("an IACK at another level passes IACKOUT*", v.out && !v.dtack);
        v = vme_iack(3, false);
        ck("no IACKIN*: no answer", !v.dtack);
        v = vme_iack(3);
        ck("IACK at 3 with IACKIN*: answered, not passed", v.dtack && !v.out);
        ckv("with the status/ID", v.vec, 0xb4);
        ckv("release on acknowledge: f8 (rack)", rd(IREQ), 0xf8);
        ckv("IRQ3* released", top->irq_out, 0);
        ckv("IACKEN clear: the acknowledge interrupts nothing", top->lirq, 0);
        wr(UMASK, 0x08); wr(UVEC, 0x70);
        ckv("IACKEN: the acknowledge is a level 3 utility interrupt", top->lirq, 1 << 2);
        Lm r = local(0x6, 0, 1, false, 0, true);   // local IACK at 3
        ckv("vector UVB | 3", r.rdata & 0xff, 0x73);
        ckv("and the flag is cleared by the acknowledge (unverified)", top->lirq, 0);
        wr(IREQ, 6);
        wr(IREQ, 0);
        ckv("writing 0 withdraws a request (rack)", top->irq_out, 0);
        v = vme_iack(6);
        ck("nothing pending: passed", v.out && !v.dtack);
        ckv("and no IACK interrupt", top->lirq, 0);
        wr(UMASK, 0); wr(UVEC, 0);
    }

    printf("interrupt handler (pp. 4-32, 5-17)\n");
    {
        top->irq_in = 1 << 4; bus();   // IRQ5*
        ckv("masked: not passed to the 68030", top->lirq, 0);
        wr(IMASK, 1 << 5);
        ckv("IEN5: IRQ5* is a level 5 request", top->lirq, 1 << 4);
        slave_mode = 1; slave_rdata = 0x000000c5;
        Lm r = local(0xa, 0, 1, false, 0, true);   // local IACK at 5
        ck("the acknowledge runs a VMEbus IACK cycle", last_iack);
        ckv("at level 5 (A3..A1)", (last_addr >> 1) & 7, 5);
        ckv("and returns the interrupter's vector", r.rdata & 0xff, 0xc5);
        slave_mode = 2;
        r = local(0xa, 0, 1, false, 0, true);
        ck("nobody answers the IACK: bus error (spurious)", r.berr);
        slave_mode = 1; slave_rdata = 0x11223344;
        top->irq_in = 0; bus();
        wr(IMASK, 0);
        rd(BES);
    }

    printf("GCSR from the VMEbus (pp. 3-11, 4-37..4-42)\n");
    {
        Vs v = vme(0x0061, 0x2d, 1, false);
        ck("GCSR base $F: not mapped", !v.dtack);
        wr(GBASE, 0x06);               // $0060..$006F
        v = vme(0x0061, 0x2d, 1, false);
        ck("base 6: GR0 at $0061", v.dtack);
        ckv("chip ID %0001, LM3..0 set", v.rdata & 0xff, 0xf1);
        v = vme(0x0061, 0x29, 1, false);
        ck("user short I/O ($29): no answer", !v.dtack);
        wr(BRDID, 0x47);
        v = vme(0x0065, 0x2d, 1, false);
        ckv("board ID readable from the VMEbus", v.rdata & 0xff, 0x47);
        vme(0x0065, 0x2d, 1, true, 0x99);
        ckv("but not writable from it", rd(BRDID), 0x47);
        vme(0x0068, 0x2d, 2, true, 0x00a50000);      // D16 at even: the odd byte
        ckv("GP CSR 1 written from the VMEbus (word at $0068)", rd(GP0 + 2), 0xa5);
        wr(GP0 + 4, 0x3c);
        v = vme(0x006b, 0x2d, 1, false);
        ckv("GP CSR 2 written locally, read from the VMEbus", v.rdata & 0xff, 0x3c);
        // SIGLP and SIGHP
        wr(UMASK, 0x22);               // SIGHEN, SIGLEN
        wr(GR1, 0x03);
        ckv("SIGHP/SIGLP cannot be set by the 68030", rd(GR1) & 3, 0);
        vme(0x0063, 0x2d, 1, true, 0x01);
        ckv("SIGLP set from the VMEbus", rd(GR1) & 3, 1);
        ckv("level 1 utility interrupt", top->lirq, 1);
        vme(0x0063, 0x2d, 1, true, 0x02);
        ckv("SIGHP: level 5 as well", top->lirq, 0x11);
        Lm r = local(0x2, 0, 1, false, 0, true);
        ckv("SIGLP's vector UVB | 1", r.rdata & 0xff, 0x01);
        ckv("SIGLP remains after the acknowledge (p. 4-40)", top->lirq, 0x11);
        wr(GR1, 0x01);
        ckv("cleared by the 68030 writing 1", top->lirq, 0x10);
        vme(0x0063, 0x2d, 1, true, 0x00);
        ckv("a 0 from the VMEbus does not clear it (R/S)", rd(GR1) & 2, 2);
        wr(GR1, 0x02);
        // R&H and ISF
        vme(0x0063, 0x2d, 1, true, 0x80);
        ck("R&H from the VMEbus holds the board in reset", top->rh_reset);
        top->lrst = 1; clks(2); top->lrst = 0; clks(2);
        ck("a local reset does not clear R&H (SYSRESET does)", top->rh_reset);
        vme(0x0063, 0x2d, 1, true, 0x00);
        ck("cleared by another master", !top->rh_reset);
        ckv("the local reset set BRDFAIL", rd(SYSCON) & 4, 4);
        ck("SYSFAIL* driven", top->sysfail_out);
        vme(0x0063, 0x2d, 1, true, 0x20);
        ck("ISF from the VMEbus: SYSFAIL* released", !top->sysfail_out);
        ck("the FAIL LED stays lit", top->fail_led);
        ckv("GR1 BRDFAIL reflects the line, ISF set", rd(GR1) & 0x30, 0x30);
        wr(GR1, 0); wr(SYSCON, 0);
        top->wd_fail = 1; bus();
        ckv("the PCC's watchdog on BRDFAIL*: GR1 bit 4", rd(GR1) & 0x10, 0x10);
        ck("and the FAIL LED", top->fail_led);
        top->wd_fail = 0; bus();
        // location monitors
        wr(UMASK, 0x14);               // LM1EN, LM0EN
        wr(UVEC, 0x50);
        v = vme(0x00f0, 0x2d, 2, false);
        ck("LM0 cycle: not acknowledged by the monitor", !v.dtack);
        ckv("LM0 cleared", rd(GR0) & 0xf0, 0xe0);
        ckv("level 2 utility interrupt", top->lirq, 1 << 1);
        r = local(0x4, 0, 1, false, 0, true);
        ckv("vector UVB | 2", r.rdata & 0xff, 0x52);
        ckv("LM0 set again by the acknowledge", rd(GR0) & 0xf0, 0xf0);
        vme(0x00f3, 0x2d, 1, false);
        ckv("LM1 at $00F3 (single byte)", rd(GR0) & 0xf0, 0xd0);
        ckv("level 4", top->lirq, 1 << 3);
        wr(GR0, 0x20);
        ckv("set by the 68030 writing 1", rd(GR0) & 0xf0, 0xf0);
        vme(0x00f4, 0x2d, 2, false);
        vme(0x00f6, 0x2d, 2, false);
        ckv("LM2 and LM3 cleared", rd(GR0) & 0xf0, 0x30);
        ckv("and interrupt nothing", top->lirq, 0);
        wr(GR0, 0xc0);
        vme(0x00f0, 0x09, 2, false);
        ckv("not supervisor short I/O: not monitored", rd(GR0) & 0xf0, 0xf0);
        wr(GBASE, 0x0f);
        vme(0x00f0, 0x2d, 2, false);
        ckv("GCSR not mapped: monitors off (p. 4-38)", rd(GR0) & 0xf0, 0xf0);
        // SYSFAIL
        wr(UMASK, 0x40);
        top->sysfail_in = 1; bus();
        ckv("SFIEN: SYSFAIL* is a level 6 utility interrupt", top->lirq, 1 << 5);
        top->sysfail_in = 0; bus();
        ckv("level sensitive", top->lirq, 0);
        wr(UMASK, 0); wr(UVEC, 0);
    }

    printf("slave: onboard DRAM (Tables 3-6, 4-2; p. 4-31)\n");
    {
        top->dram_log2 = 24;           // 16 MB
        top->rba = 0x1d;               // the rack board: $01000000 (measured)
        wr(SAM, 0xf3); wr(SCFG, 0x80);
        Vs v = vme(0x01000000, 0x0d, 4, false);
        ck("RBA $1D, 16 MB: A32 $01000000 answers", v.dtack);
        ckv("at DRAM offset 0", v.rdata, 0xcafe0000);
        v = vme(0x01fffffc, 0x0d, 4, false);
        ckv("the last longword of the 16 MB", v.rdata, 0xcafefffc);
        v = vme(0x02000000, 0x0d, 4, false);
        ck("past the end: no answer", !v.dtack);
        v = vme(0x00001234 | 0x00700000, 0x3d, 2, false);
        ck("rows 28/29: standard space $000000..$7FFFFF answers", v.dtack);
        ckv("from DRAM offset 0", v.rdata & 0xffff, 0x1234);
        v = vme(0x00800000, 0x3d, 2, false);
        ck("$800000 does not", !v.dtack);
        top->rba = 0x01; bus();
        v = vme(0x01000010, 0x0d, 4, false);
        ck("RBA 1: $01000000 in A32", v.dtack);
        v = vme(0x00000010, 0x3d, 4, false);
        ck("base 16 MB or more: no standard AM (note 2)", !v.dtack);
        top->dram_log2 = 22; top->rba = 0x02; bus();   // 4 MB at 8 MB
        v = vme(0x00800020, 0x3d, 4, false);
        ck("4 MB at 8 MB: standard AM answers below 16 MB", v.dtack);
        ckv("at offset $20", v.rdata & 0xffff, 0x0020);
        v = vme(0x00800020, 0x0d, 4, false);
        ck("and extended", v.dtack);
        v = vme(0x00000020, 0x3d, 4, false);
        ck("below the base: no", !v.dtack);
        v = vme(0x00c00020, 0x3d, 4, false);
        ck("standard AM past the 4 MB: no", !v.dtack);
        v = vme(0x00c00000, 0x0d, 4, false);
        ck("past 4 MB: no", !v.dtack);
        // the AM groups
        wr(SAM, 0x80 | 0x10 | 0x01);   // SUPER STND DATA: only $3D
        v = vme(0x00800000, 0x3d, 4, false);
        ck("SUPER+STND+DATA: $3D accepted", v.dtack);
        v = vme(0x00800000, 0x39, 4, false);
        ck("$39 (user) refused", !v.dtack);
        v = vme(0x00800000, 0x0d, 4, false);
        ck("$0D (extended) refused", !v.dtack);
        v = vme(0x00800000, 0x3e, 4, false);
        ck("$3E (program) refused", !v.dtack);
        wr(SAM, 0xc0 | 0x20 | 0x03);   // the manual's example: $09 $0A $0D $0E
        bool ok = vme(0x00800000, 0x09, 4, false).dtack && vme(0x00800000, 0x0a, 4, false).dtack &&
                  vme(0x00800000, 0x0d, 4, false).dtack && vme(0x00800000, 0x0e, 4, false).dtack &&
                  !vme(0x00800000, 0x3d, 4, false).dtack;
        ck("SUPER USER EXTED PRGRM DATA: $09 $0A $0D $0E only (p. 4-31)", ok);
        wr(SAM, 0x00 | 0x20 | 0x03);
        ck("no bit of the third group: nothing accepted", !vme(0x00800000, 0x0d, 4, false).dtack);
        wr(SAM, 0xfb);
        wr(SCFG, 0x00);
        ck("SLVEN clear: no answer", !vme(0x00800000, 0x0d, 4, false).dtack);
        wr(SCFG, 0x81);                // SLVD16
        ck("SLVD16: no D32", !vme(0x00800000, 0x0d, 4, false).dtack);
        ck("SLVD16: D16 answered", vme(0x00800000, 0x0d, 2, false).dtack);
        wr(SCFG, 0x80);
        dram_lat = 6;
        top->vs_req = 1; top->vs_iack = 0; top->vs_addr = 0x00800000; top->vs_am = 0x0d;
        top->vs_size = 4; top->vs_write = 1; top->vs_wdata = 0; bus();
        int n = 0; unsigned r0 = dram_reqs;
        for (; n < 20; n++) { clk(); if (top->vs_dtack) break; }
        ck("no SLVWP: DTACK* after the DRAM write", dram_reqs - r0 == 1);
        clks(10);
        wr(SCFG, 0xa0);                // SLVWP
        top->vs_req = 1; top->vs_iack = 0; top->vs_addr = 0x00800000; top->vs_am = 0x0d;
        top->vs_size = 4; top->vs_write = 1; bus();
        r0 = dram_reqs;
        for (n = 0; n < 20; n++) { clk(); if (top->vs_dtack) break; }
        ck("SLVWP: DTACK* before the DRAM write completes", dram_reqs - r0 == 0);
        clks(10);
        ckv("and the write is done afterwards", dram_reqs - r0, 1);
        dram_lat = 2;
        dram_berr = true;
        Vs vb = vme(0x00800000, 0x0d, 4, false);
        ck("a parity error on the DRAM: BERR* to the master", vb.berr && !vb.dtack);
        dram_berr = false;
        wr(SCFG, 0); wr(SAM, 0);
    }

    printf("SRESET and SYSRESET* (pp. 4-23, 5-3)\n");
    {
        top->scon = 0; bus();
        ck("idle: no SYSRESET*", !top->sysreset_out);
        wr(SYSCON, 0x02);
        ck("SRESET drives SYSRESET*", top->sysreset_out);
        ckv("and reads 1 while it runs", rd(SYSCON) & 2, 2);
        top->sysrst = 1; top->lrst = 1; clks(3); top->sysrst = 0; top->lrst = 0;
        usec(SRESET_US - 5);
        ck("the reset it causes does not cut it short", top->sysreset_out);
        usec(10);
        ck("it ends by itself", !top->sysreset_out);
        ckv("and the bit reads 0", rd(SYSCON) & 2, 0);
        top->board_reset = 1; bus();
        ck("not system controller: an onboard reset stays local", !top->sysreset_out);
        top->scon = 1; bus();
        ck("system controller: onboard reset drives SYSRESET* (p. 5-3)", top->sysreset_out);
        top->board_reset = 0; bus();
        wr(SYSCON, 0);
    }

    printf("arbiter, system controller (pp. 4-24, 4-30, 5-3)\n");
    {
        grant_ext = false; top->bg_in = 0;
        other_br = (1 << 1) | (1 << 3); bus(); clk();
        ckv("priority: BR3* granted first", top->arb_bg, 1 << 3);
        other_bbsy = true; other_br = 1 << 1; bus(); clk();
        ckv("BBSY* taken: grant withdrawn", top->arb_bg, 0);
        ckv("no BCLR* for a lower level", top->arb_bclr, 0);
        other_br = (1 << 1) | (1 << 3); bus();
        ckv("BR3* while level 3 owns: no BCLR*", top->arb_bclr, 0);
        other_bbsy = false; other_br = 0; bus(); clk();
        other_br = 1 << 0; bus(); clk();
        ckv("BR0* granted", top->arb_bg, 1);
        other_bbsy = true; other_br = 0; bus(); clk();
        other_br = 1 << 2; bus(); clk();
        ckv("BR2* while level 0 owns: BCLR*", top->arb_bclr, 1);
        other_bbsy = false; other_br = 0; bus(); clk(); clk();
        // round robin
        wr(SYSCON, 0x08);
        other_br = 0xf; bus(); clk();
        unsigned g1 = top->arb_bg;
        other_bbsy = true; bus(); clk(); other_bbsy = false; bus(); clk();
        unsigned g2 = top->arb_bg;
        other_bbsy = true; bus(); clk(); other_bbsy = false; bus(); clk();
        unsigned g3 = top->arb_bg;
        ck("round robin: three different levels in turn", g1 && g2 && g3 && g1 != g2 && g2 != g3 && g1 != g3);
        auto down = [](unsigned g) { return g == 1 ? 8u : g >> 1; };
        ck("rotating downwards from the last grant (unverified)", g2 == down(g1) && g3 == down(g2));
        other_bbsy = true; other_br = 0; bus(); clk();
        other_br = 0xf; bus();
        ckv("round robin: no BCLR*", top->arb_bclr, 0);
        other_bbsy = false; other_br = 0; bus(); clk();
        wr(SYSCON, 0x00);
        // arbitration time-out: a grant nobody takes
        other_br = 1 << 2; bus(); clk();
        other_br = 0; bus();
        int n = 0;
        for (; n < 1000 && !top->arb_bbsy; n++) clk(true);
        ckv("ARBTO: BBSY* by the arbiter 410 us after an unanswered grant", n, 410);
        ckv("and the grant is withdrawn", top->arb_bg, 0);
        wr(TCFG, 0x2f);                // ARBTO off
        other_br = 1 << 2; bus(); clk(); other_br = 0; bus();
        for (n = 0; n < 1000 && !top->arb_bbsy; n++) clk(true);
        ck("ARBTO clear: no time-out", !top->arb_bbsy);
        top->scon = 0; bus(); clk();
        ckv("not system controller: no arbiter", top->arb_bg, 0);
        other_br = 1 << 3; bus(); clk();
        ckv("still none", top->arb_bg, 0);
        other_br = 0; top->scon = 1; bus(); clk();
        grant_ext = true;
    }

    printf("tb_mvme147_vmechip: %d checks, %d failed\n", checks, fails);
    delete top;
    return fails ? 1 : 0;
}
