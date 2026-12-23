// tb_mvme167_vmechip2.cpp - the VMEchip2 core, checked against the
// MVME187PG/D3 Programmer's Reference Guide (May 1994), chapter 2 and
// Tables 1-4 and 1-5.
//
//     make check-mvme167_vmechip2
//
// Every expectation is from the manual and written out where it is used,
// with the page. None was obtained by running the core and copying what it
// did. "(unverified)" marks a choice the manual leaves open; doc/vmechip2.md
// lists them.
//
// The testbench is the board around the chip: BCLK every clock with the
// prescaler at $E7 (25 MHz, p. 2-56), so 25 clocks are a microsecond, and
// a VMEbus with nobody else on it whose grant, busy and IRQ lines are the
// chip's own a clock later.
//
// SPDX-License-Identifier: GPL-2.0-or-later
#include "Vmvme167_vmechip2.h"
#include "verilated.h"
#include <cstdint>
#include <cstdio>

static Vmvme167_vmechip2 *top;
static int fails, checks;

static void ckv(const char *w, unsigned got, unsigned want) {
    checks++;
    if (got == want) printf("  ok   %s\n", w);
    else { printf("  FAIL %s: got %x want %x\n", w, got, want); fails++; }
}

// the backplane: our own BR/BBSY/IRQ/SYSFAIL come back a clock later; a
// VMEbus slave the testbench plays (vme_dtack_at etc.)
static unsigned bp_br, bp_bbsy, bp_irq, bp_sysf, bp_bg;
static bool vme_answer = false;     // a VMEbus slave answers the master
static uint32_t vme_data = 0;
static bool vme_berr_now = false;
static bool ds_extra = false;
static unsigned ext_irq = 0;        // VMEbus IRQ lines another board drives

static void board() {
    top->br_in = bp_br; top->bbsy_in = bp_bbsy; top->bg_in = bp_bg;
    top->irq_in = bp_irq; top->sysfail_in = bp_sysf;
    top->vm_dtack = 0; top->vm_berr = 0;
    if (top->vm_req && !top->vm_iack) {
        if (vme_answer) { top->vm_dtack = 1; top->vm_rdata = vme_data; }
        if (vme_berr_now) top->vm_berr = 1;
    }
    top->ds_active = top->vm_req || ds_extra;
    top->eval();
}
static void clk() {
    board();
    unsigned br = top->br_out, bb = top->bbsy_out, irq = top->irq_out, sf = top->sysfail_out;
    unsigned bg = top->arb_bg;
    top->clk = 0; top->eval();
    top->clk = 1; top->eval();
    bp_br = br; bp_bbsy = bb; bp_irq = irq | ext_irq; bp_sysf = sf; bp_bg = bg;
    top->cs = 0; top->we = 0; top->por = 0; top->sysrst = 0; top->lrst = 0;
    top->iack = 0; top->vs_req = 0; top->mpu_pe = 0;
    board();
}
static void clks(int n) { for (int i = 0; i < n; i++) clk(); }
static void usec(int n) { clks(25 * n); }

static void acc(unsigned a, int size, bool w, uint32_t v) {
    top->cs = 1; top->we = w; top->addr = (a >> 2) & 0x7f;
    unsigned off = a & 3, be = 0;
    for (int i = 0; i < size; i++) be |= 8u >> (off + i);
    top->be = be;
    top->din = v << ((4 - off - size) * 8);
    board();
}
static void wr32(unsigned a, uint32_t v) { acc(a, 4, true, v); clk(); }
static void wr8(unsigned a, uint8_t v) { acc(a, 1, true, v); clk(); }
static uint32_t rdn(unsigned a, int size) {
    acc(a, size, false, 0);
    uint32_t v = top->dout >> ((4 - (a & 3) - size) * 8);
    if (size < 4) v &= (1u << (size * 8)) - 1;
    clk();
    return v;
}
static uint32_t rd32(unsigned a) { return rdn(a, 4); }
static uint8_t rd8(unsigned a) { return rdn(a, 1); }

// a local bus master cycle bound for the VMEbus (or nowhere)
struct Lm { int ack, berr, n; uint32_t rdata; uint32_t vaddr; unsigned am, size, write; int clocks; };
static Lm lm(uint32_t a, int size, bool w, uint32_t data, bool iack = false, int limit = 20000) {
    Lm r{};
    top->lm_req = 1; top->lm_iack = iack; top->lm_addr = a; top->lm_size = size;
    top->lm_write = w; top->lm_wdata = data; top->lm_super = 1; top->lm_prog = 0;
    for (int i = 0; i < limit; i++) {
        board();
        if (top->vm_req) { r.vaddr = top->vm_addr; r.am = top->vm_am; r.size = top->vm_size; r.write = top->vm_write; }
        clk();
        if (top->lm_ack || top->lm_berr) {
            r.ack = top->lm_ack; r.berr = top->lm_berr; r.n = top->lm_n; r.rdata = top->lm_rdata;
            r.clocks = i;
            break;
        }
    }
    top->lm_req = 0; clk(); clk();
    return r;
}
// a VMEbus slave cycle the testbench drives at the chip
struct Vs { int dtack, berr; uint32_t rdata; int iackout; };
static Vs vs(uint32_t a, unsigned am, int size, bool w, uint32_t data, bool iack = false, bool iackin = false) {
    Vs r{};
    top->vs_req = 1; top->vs_iack = iack; top->vs_iackin = iackin; top->vs_addr = a;
    top->vs_am = am; top->vs_size = size; top->vs_write = w; top->vs_wdata = data;
    clk();
    for (int i = 0; i < 4; i++) {
        if (top->vs_dtack || top->vs_berr || top->vs_iackout) {
            r.dtack = top->vs_dtack; r.berr = top->vs_berr; r.rdata = top->vs_rdata; r.iackout = top->vs_iackout;
            break;
        }
        clk();
    }
    return r;
}
struct Ia { unsigned vec_oe, vme, vec, vlvl; };
static Ia iack(int lvl) {
    top->iack = 1; top->iack_lvl = lvl; board();
    Ia r{top->iack_vec_oe, top->iack_vme, top->iack_vec, top->iack_vme_lvl};
    clk();
    return r;
}

static void power_up() {
    top->por = 1; top->sysrst = 1; top->lrst = 1; clk();
    wr32(0x4c, 0x000000e7);                  // the prescaler for 25 MHz
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    top = new Vmvme167_vmechip2;
    top->bclk = 1; top->scon = 1; top->acfail_in = 0;
    top->abort_sw = 0; top->reset_sw = 0; top->ext_irq = 0; top->brdfail_in = 0;
    top->gpio_in = 0xe; top->gpi = 0x5a; top->lb_cycle = 0;
    top->por = 1; top->sysrst = 1; top->lrst = 1; clk();

    printf("reset values (line 5 of each register, pp. 2-24..2-91)\n");
    ckv("$2C: GCSR group $00, board $F, decoders off (p. 2-38)", rd32(0x2c), 0x00f00000);
    ckv("$30: ROM0 set (p. 2-44: 'ROM0 is set to 1 by power-up reset')", rd32(0x30), 0x00100000);
    ckv("$48: interrupter vector $0F (p. 2-51)", rd32(0x48), 0x000f0000);
    ckv("$4C: prescaler adjust $DF (p. 2-56)", rd32(0x4c), 0x000000df);
    ckv("rom0 out", top->rom0, 1);
    // SCON (30) the jumper; SFFL (29) SYSFAIL asserted because BRDFAIL is
    // (BDFLO 1 PSL), BRFLI (28) 1, PURS (27) 1 P, BDFLO (25) 1, RSWE (24) 1
    ckv("$60: board control $7B, nothing else (p. 2-58)", rd32(0x60), 0x7b000000);
    ckv("$68 status 0", rd32(0x68), 0);
    ckv("$6C enables 0", rd32(0x6c), 0);
    ckv("$88: MIEN clear, GPI pins and GPIO in", rd32(0x88) & 0xff800fff, 0x00000e5a);
    // GCSR, in the low half of each longword (167Bug reads $FFF40102/3)
    ckv("GCSR $100: revision $01 and ID $10 (p. 2-87)", rd32(0x100), 0x0110);
    ckv("GCSR $102 byte: revision", rd8(0x102), 0x01);
    ckv("GCSR $103 byte: ID $10", rd8(0x103), 0x10);
    // LM3-0 1 PS; SIG 0; RST 0, ISF 0, BF 1, SCON, SYSFL 1 (p. 2-88..2-89)
    ckv("GCSR $104: LM $F, BF SCON SYSFL ($F038)", rd32(0x104), 0xf038);
    ckv("GCSR high halves read 0 (unverified)", rd32(0x100) >> 16, 0);
    ckv("GPR0 0", rd32(0x108), 0);

    wr32(0x4c, 0x000000e7);

    printf("LCSR writes must be 32 bits (p. 2-17, Table 1-4 note 4)\n");
    acc(0x14, 1, true, 0x12); board();
    ckv("a byte write to the LCSR is refused (werr)", top->werr, 1);
    clk();
    ckv("... and changes nothing", rd32(0x14), 0);
    acc(0x16, 2, true, 0x1234); board();
    ckv("a two-byte write too", top->werr, 1);
    clk();
    acc(0x14, 4, true, 0x12345678); board();
    ckv("a four-byte write is taken", top->werr, 0);
    clk();
    ckv("master address 1 read/write", rd32(0x14), 0x12345678);
    ckv("byte reads are permitted (p. 2-17)", rd8(0x15), 0x34);
    acc(0x10b, 1, true, 0x55); board();
    ckv("GCSR writes may be 8 bits (Table 1-4 note 4)", top->werr, 0);
    clk();
    ckv("GPR0 low byte", rd32(0x108), 0x0055);
    wr32(0x108, 0xffffabcd);
    ckv("GPR0 is 16 bits", rd32(0x108), 0xabcd);
    for (int i = 0; i < 6; i++) wr32(0x108 + 4 * i, 0x1111 * (i + 1));
    ckv("GPR5", rd32(0x11c), 0x6666);

    printf("the decoder registers store (pp. 2-24..2-41)\n");
    wr32(0x00, 0xdeadbeef); wr32(0x0c, 0x01020304); wr32(0x24, 0xa5a55a5a); wr32(0x28, 0x80706050);
    ckv("$00", rd32(0x00), 0xdeadbeef);
    ckv("$0C", rd32(0x0c), 0x01020304);
    ckv("$24", rd32(0x24), 0xa5a55a5a);
    ckv("$28", rd32(0x28), 0x80706050);
    wr32(0x10, 0xffffffff);
    ckv("$10: four bits a decoder plus the AM select byte", rd32(0x10), 0x0fff0fff);
    wr32(0x10, 0); wr32(0x00, 0); wr32(0x0c, 0); wr32(0x24, 0); wr32(0x28, 0); wr32(0x14, 0);

    printf("ROM0 (p. 2-44)\n");
    wr32(0x30, 0x00000000);
    ckv("ROM0 cleared", top->rom0, 0);
    wr32(0x30, 0x00100000);
    ckv("ROM0 set", top->rom0, 1);
    wr32(0x30, 0x00000000);
    top->lrst = 1; clk();
    ckv("ROM0 set again by a local reset (1 PSL)", top->rom0, 1);
    wr32(0x30, 0x00000000);
    wr32(0x2c, 0x000000c0);
    ckv("ROM SIZE exported", top->rom_size, 3);
    wr32(0x2c, 0x00f00000);

    printf("the prescaler (pp. 2-56, 2-61)\n");
    wr32(0x64, 0x000123e7);
    clk();
    {
        uint32_t v = rd32(0x64);
        ckv("the low byte counts at BCLK (one clock after the write)", v & 0xff, 0xe8);
        ckv("... the upper 24 bits hold", v >> 8, 0x123);
    }
    clks(30);
    ckv("the upper 24 bits count microseconds (reload from the adjust)", rd32(0x64) >> 8, 0x124);
    wr32(0x4c, 0x000000ff);
    ckv("'does not allow the value 255'", rd32(0x4c) & 0xff, 0xe7);

    printf("tick timer 1 (pp. 2-12, 2-57..2-61)\n");
    wr32(0x50, 10);
    ckv("compare 1", rd32(0x50), 10);
    wr32(0x54, 0);
    wr32(0x60, 0x7b000001);                   // EN, free-run (keep BDFLO RSWE)
    usec(5);
    {
        uint32_t c = rd32(0x54);
        ckv("counts microseconds (4..6 after 5)", c >= 4 && c <= 6, 1);
    }
    usec(8);
    ckv("free-run: past the compare value", rd32(0x54) > 10, 1);
    ckv("overflow counter 1 (bits 7..4)", (rd32(0x60) >> 4) & 0xf, 1);
    wr32(0x60, 0x7b000005);                   // COVF
    ckv("COVF clears it", (rd32(0x60) >> 4) & 0xf, 0);
    wr32(0x54, 0);
    wr32(0x60, 0x7b000003);                   // EN COC
    usec(25);
    ckv("clear on compare keeps the counter below 10", rd32(0x54) < 10, 1);
    printf("the tick timer interrupt (pp. 2-62..2-77)\n");
    ckv("the edge flip-flop is set but the status is 0 with ETIC1 clear (p. 2-62)", (rd32(0x68) >> 24) & 1, 0);
    wr32(0x6c, 1u << 24);
    ckv("ETIC1 set: status shows the earlier edge ('does not ... prevent the flip flop')", (rd32(0x68) >> 24) & 1, 1);
    ckv("no level, no request", top->ipl, 0);
    wr32(0x78, 0x00000005);                   // TICK1 level 5
    ckv("MIEN clear: no request (p. 2-78)", top->ipl, 0);
    wr32(0x88, 0x60800000 | 0x0000);          // VBR0 6 VBR1 0, MIEN
    ckv("MIEN set: level 5", top->ipl, 5);
    {
        Ia r = iack(5);
        ckv("acknowledged locally", r.vec_oe, 1);
        ckv("vector VBR0 | $8 = $68 (Table 2-3)", r.vec, 0x68);
    }
    ckv("an acknowledge does not clear an edge source (p. 2-16)", top->ipl, 5);
    wr32(0x74, 1u << 24);
    ckv("CTIC1 clears it", (rd32(0x68) >> 24) & 1, 0);
    ckv("no request", top->ipl, 0);
    ckv("$74 reads 0", rd32(0x74), 0);
    wr32(0x60, 0x7b000000);
    wr32(0x6c, 0); wr32(0x74, 0xffffffff);

    printf("tick timer 2 (p. 2-60)\n");
    wr32(0x58, 4); wr32(0x5c, 0);
    wr32(0x60, 0x7b000300);
    wr32(0x6c, 1u << 25); wr32(0x78, 0x00000030);
    usec(5);
    ckv("timer 2 status", (rd32(0x68) >> 25) & 1, 1);
    ckv("timer 2 level 3", top->ipl, 3);
    ckv("vector VBR0 | $9", iack(3).vec, 0x69);
    wr32(0x60, 0x7b000000); wr32(0x74, 1u << 25); wr32(0x6c, 0); wr32(0x78, 0);

    printf("software interrupts (pp. 2-69..2-75)\n");
    wr32(0x88, 0x67800000);
    wr32(0x6c, 0x0000ff00);
    wr32(0x80, 0x00000004);                   // SW0 level 4
    wr32(0x70, 0x00000100);                   // SSW0
    ckv("SSW0 sets SW0", (rd32(0x68) >> 8) & 1, 1);
    ckv("SW0 at level 4", top->ipl, 4);
    ckv("vector VBR1 | $8 = $78 (Table 2-3)", iack(4).vec, 0x78);
    wr32(0x80, 0x40000004);                   // and SW7 level 4
    wr32(0x70, 0x00008000);
    ckv("SW7 over SW0 at one level (Table 2-3 order)", iack(4).vec, 0x7f);
    wr32(0x74, 0x00008100);
    ckv("CSW0 CSW7 clear both", (rd32(0x68) >> 8) & 0xff, 0);
    ckv("$70 reads 0", rd32(0x70), 0);
    wr32(0x80, 0); wr32(0x6c, 0);

    printf("level registers (pp. 2-71..2-77)\n");
    wr32(0x78, 0xffffffff);
    ckv("$78: six bits a byte", rd32(0x78), 0x77777777);
    wr32(0x84, 0x12345670);
    ckv("$84", rd32(0x84), 0x12345670);
    wr32(0x78, 0); wr32(0x84, 0);

    printf("VMEbus IRQ1-7 to the local bus (pp. 2-15..2-16)\n");
    ext_irq = 1u << 4;                         // VMEbus IRQ5 (bit 4 of irq_in[7:1])
    clk(); clk();
    ckv("not enabled: status 0", rd32(0x68) & 0x7f, 0);
    wr32(0x6c, 1u << 4); wr32(0x84, 0x00030000);   // EIRQ5, VIRQ5 level 3
    ckv("VME5 status (level-sensitive)", (rd32(0x68) >> 4) & 1, 1);
    ckv("level 3", top->ipl, 3);
    {
        Ia r = iack(3);
        ckv("a VMEbus level: the handler runs a VMEbus IACK", r.vme, 1);
        ckv("... not a local vector", r.vec_oe, 0);
        ckv("... at the source's VMEbus level, 5, not the local 3 (p. 2-62)", r.vlvl, 5);
    }
    ext_irq = 0; clk(); clk();
    ckv("gone with the line", top->ipl, 0);
    wr32(0x6c, 0); wr32(0x84, 0);

    printf("the local bus timer (p. 2-55)\n");
    top->lb_cycle = 1;
    {
        int n = 0;
        while (!top->lb_berr && n < 5000) { clk(); n++; }
        ckv("LBTO 0: a TEA at 8 us (7..9 us)", n >= 25 * 7 && n <= 25 * 9, 1);
    }
    top->lb_cycle = 0; clk();
    ckv("MLTO set (p. 2-53)", (rd32(0x48) >> 7) & 1, 1);
    wr32(0x48, 0x00000800);                   // MCLR
    ckv("MCLR clears it", (rd32(0x48) >> 7) & 1, 0);
    wr32(0x48, 0x000f0000);
    wr32(0x4c, 0x000010e7);                   // LBTO 1: 64 us
    top->lb_cycle = 1;
    {
        int n = 0;
        while (!top->lb_berr && n < 5000) { clk(); n++; }
        ckv("LBTO 1: 64 us", n >= 25 * 63 && n <= 25 * 65, 1);
    }
    top->lb_cycle = 0; clk();
    wr32(0x4c, 0x000030e7);                   // LBTO 3: disabled
    top->lb_cycle = 1;
    {
        int n = 0;
        while (!top->lb_berr && n < 10000) { clk(); n++; }
        ckv("LBTO 3: no time-out", top->lb_berr, 0);
    }
    top->lb_cycle = 0; clk();
    wr32(0x4c, 0x000000e7);

    printf("a local master cycle no decoder claims (p. 1-60)\n");
    {
        Lm r = lm(0x20000000, 4, false, 0);
        ckv("ends in a TEA", r.berr, 1);
        ckv("after the local bus time-out (8 us)", r.clocks >= 25 * 7 && r.clocks <= 25 * 9, 1);
    }
    ckv("MLTO", (rd32(0x48) >> 7) & 1, 1);
    wr32(0x48, 0x000f0800);

    printf("the programmable map decoders (pp. 2-31..2-38)\n");
    wr32(0x14, 0x2fff2000);                   // decoder 1: $2000xxxx-$2FFFxxxx
    wr32(0x28, 0x0000000d);                   // AM $0D, D32
    wr32(0x2c, 0x00f10000);                   // EN1
    vme_answer = true; vme_data = 0xcafef00d;
    {
        Lm r = lm(0x20001234, 4, false, 0);
        ckv("decoder 1 runs a VMEbus cycle", r.ack, 1);
        ckv("... at the local address", r.vaddr, 0x20001234);
        ckv("... with AM $0D", r.am, 0x0d);
        ckv("... D32: four bytes", r.n, 4);
        ckv("... the data", r.rdata, 0xcafef00d);
    }
    wr32(0x28, 0x00000080 | 0x09);            // D16, AM $09
    {
        Lm r = lm(0x20001234, 4, false, 0);
        ckv("D16: two bytes per cycle (p. 2-6)", r.n, 2);
        ckv("... AM $09", r.am, 0x09);
    }
    {
        Lm r = lm(0x20001235, 1, true, 0x00aa0000);
        ckv("a byte write", r.write, 1);
        ckv("... one byte", r.n, 1);
    }
    wr32(0x20, 0x5fff5000);                   // decoder 4 with translation
    wr32(0x24, 0x9000f000);                   // address $9000, select $F000
    wr32(0x28, 0x0d000000);
    wr32(0x2c, 0x00f80000);                   // EN4 only
    {
        Lm r = lm(0x50345678, 4, false, 0);
        ckv("decoder 4: A31-28 from the translation address (p. 2-31)", r.vaddr, 0x90345678);
    }
    wr32(0x2c, 0x00f00000);
    {
        Lm r = lm(0x20001234, 4, false, 0);
        ckv("decoders disabled: a local time-out", r.berr, 1);
    }

    printf("the I/O map decoders (pp. 2-39..2-40)\n");
    wr32(0x2c, 0x00f00900);                   // I1EN, I1SU
    {
        Lm r = lm(0xffff1234, 2, false, 0);
        ckv("short I/O: A16", r.vaddr, 0x1234);
        ckv("... supervisor AM $2D", r.am, 0x2d);
    }
    wr32(0x2c, 0x00f00800);
    ckv("... user AM $29", lm(0xffff1234, 2, false, 0).am, 0x29);
    wr32(0x2c, 0x00f0b000);                   // I2EN, I2SU, I2PD
    {
        Lm r = lm(0xf0123456, 4, false, 0);
        ckv("F0 page: A24", r.vaddr, 0x00123456);
        ckv("... supervisor program $3E", r.am, 0x3e);
        ckv("... D16", r.n, 2);
    }
    wr32(0x2c, 0x00f08000);                   // I2EN, user data
    {
        Lm r = lm(0xf8123456, 4, false, 0);
        ckv("F1-FE pages: A32", r.vaddr, 0xf8123456);
        ckv("... user data $09", r.am, 0x09);
    }
    wr32(0x2c, 0x00f00000);

    printf("a VMEbus bus error (p. 1-61)\n");
    wr32(0x14, 0x2fff2000); wr32(0x28, 0x0d); wr32(0x2c, 0x00f10000);
    vme_answer = false; vme_berr_now = true;
    {
        Lm r = lm(0x20000000, 4, false, 0);
        ckv("BERR* ends the cycle in a TEA", r.berr, 1);
    }
    ckv("MLOB (p. 2-52)", (rd32(0x48) >> 8) & 1, 1);
    wr32(0x48, 0x000f0800);
    vme_berr_now = false;

    printf("the global time-out (system controller, p. 2-54)\n");
    ds_extra = true;
    {
        int n = 0;
        while (!top->gto_berr && n < 5000) { clk(); n++; }
        ckv("VGTO 0: BERR* after 8 us of DS*", n >= 25 * 7 && n <= 25 * 9, 1);
    }
    ds_extra = false; clk();
    top->scon = 0;
    ds_extra = true;
    {
        int n = 0;
        while (!top->gto_berr && n < 1000) { clk(); n++; }
        ckv("not system controller: no global time-out", top->gto_berr, 0);
    }
    ds_extra = false; clk();

    printf("the access time-out without a grant (p. 2-56)\n");
    {
        Lm r = lm(0x20000000, 4, false, 0, false, 5000);
        ckv("no arbiter, no grant: a TEA", r.berr, 1);
        ckv("after VATO 0, 64 us", r.clocks >= 25 * 63 && r.clocks <= 25 * 66, 1);
    }
    top->scon = 1;
    wr32(0x48, 0x000f0800);
    wr32(0x2c, 0x00f00000);

    printf("DWB/DHB (p. 2-45)\n");
    wr32(0x30, 0x00002000);
    clks(6);
    ckv("DWB: the bus is acquired, DHB", (rd32(0x30) >> 14) & 1, 1);
    ckv("... BBSY* driven", top->bbsy_out, 1);
    wr32(0x30, 0x00000000);
    clks(3);
    ckv("DWB clear: DHB clear", (rd32(0x30) >> 14) & 1, 0);

    printf("the VMEbus interrupter (pp. 2-50..2-51)\n");
    wr32(0x48, 0x00a50000 | 0x03000000);      // vector $A5, IRQL 3
    ckv("IRQ3 driven", top->irq_out, 1u << 2);
    ckv("IRQS: not acknowledged", (rd32(0x48) >> 27) & 1, 1);
    ckv("IRQL reads 0", (rd32(0x48) >> 24) & 7, 0);
    {
        Vs r = vs(0x00000007, 0x00, 1, false, 0, true, true);   // IACK at level 3
        ckv("our IACK cycle: DTACK", r.dtack, 1);
        ckv("... the status/ID", r.rdata & 0xff, 0xa5);
    }
    ckv("released on acknowledge (ROAK)", top->irq_out, 0);
    ckv("IRQS clear", (rd32(0x48) >> 27) & 1, 0);
    wr32(0x6c, 1u << 23);
    ckv("VIA status", (rd32(0x68) >> 23) & 1, 1);
    wr32(0x74, 1u << 23); wr32(0x6c, 0);
    {
        Vs r = vs(0x00000005, 0x00, 1, false, 0, true, true);   // level 2: not ours
        ckv("another level: IACKOUT*", r.iackout, 1);
    }
    wr32(0x48, 0x01000000 | 0x000f0000);      // IRQL 1
    wr32(0x48, 0x10000000 | 0x000f0000);      // IRQC
    ckv("IRQC removes it (p. 2-51)", top->irq_out, 0);

    printf("the GCSR from the VMEbus (pp. 2-37..2-38, 2-84..2-91)\n");
    wr32(0x2c, 0xcc200000);                   // group $CC, board 2
    {
        Vs r = vs(0xcc20, 0x29, 2, false, 0);
        ckv("A16 $CC20 AM $29: DTACK", r.dtack, 1);
        ckv("... revision and ID", r.rdata & 0xffff, 0x0110);
    }
    ckv("AM $2D too", vs(0xcc20, 0x2d, 2, false, 0).dtack, 1);
    ckv("AM $39 (A24) is not the GCSR", vs(0xcc20, 0x39, 2, false, 0).dtack, 0);
    ckv("another board's address: nothing", vs(0xcc30, 0x2d, 2, false, 0).dtack, 0);
    vs(0xcc24, 0x2d, 2, true, 0xbeef);        // GPR0 at VMEbus $XXY4
    ckv("GPR0 written from the VMEbus, read locally", rd32(0x108), 0xbeef);
    wr32(0x10c, 0x1234);
    ckv("GPR1 written locally, read from the VMEbus", vs(0xcc26, 0x2d, 2, false, 0).rdata & 0xffff, 0x1234);
    printf("SIG0-3 (p. 2-87)\n");
    wr32(0x6c, 1u << 18); wr32(0x7c, 0x00000200);   // ESIG0, SIG0 level 2
    vs(0xcc22, 0x2d, 1, true, 0x01);          // byte at even $XXY2 = bits 15..8: SIG0
    ckv("a VMEbus master writing 1 sets SIG0", (rd32(0x104) >> 8) & 1, 1);
    ckv("... and interrupts (edge)", (rd32(0x68) >> 18) & 1, 1);
    ckv("... level 2", top->ipl, 2);
    ckv("... vector VBR0 | $2", iack(2).vec, 0x62);
    wr8(0x106, 0x01);                          // local: write 1 to SIG0
    ckv("the local processor writing 1 clears SIG0", (rd32(0x104) >> 8) & 1, 0);
    ckv("the interrupt stays until CSIG0", (rd32(0x68) >> 18) & 1, 1);
    wr32(0x74, 1u << 18);
    ckv("CSIG0 clears it", (rd32(0x68) >> 18) & 1, 0);
    wr32(0x6c, 0); wr32(0x7c, 0);
    printf("location monitors (pp. 2-84, 2-88)\n");
    wr32(0x6c, 1u << 16); wr32(0x7c, 0x00000001);
    ckv("LM cycle $CCF1: DTACK", vs(0xccf1, 0x2d, 1, false, 0).dtack, 1);
    ckv("LM0 cleared", (rd32(0x104) >> 12) & 1, 0);
    ckv("LM1..3 still set", (rd32(0x104) >> 13) & 7, 7);
    ckv("LM0 interrupt", (rd32(0x68) >> 16) & 1, 1);
    ckv("vector VBR0 | $0", iack(1).vec, 0x60);
    wr32(0x74, 1u << 16);
    ckv("CLM0 clears the interrupt and sets LM0 (p. 2-85)", (rd32(0x104) >> 12) & 1, 1);
    vs(0xccf7, 0x2d, 1, false, 0);
    ckv("$CCF7: LM3", (rd32(0x104) >> 15) & 1, 0);
    wr8(0x106, 0x80);
    ckv("a 1 written sets LM3 again", (rd32(0x104) >> 15) & 1, 1);
    wr32(0x6c, 0); wr32(0x7c, 0);
    printf("board status/control (p. 2-89)\n");
    wr8(0x107, 0x40);
    ckv("ISF: SYSFAIL not driven", top->sysfail_out, 0);
    ckv("... SYSFL reads 0", (rd32(0x104) >> 3) & 1, 0);
    wr8(0x107, 0x00);
    ckv("ISF clear: SYSFAIL driven (BRDFAIL set)", top->sysfail_out, 1);
    vs(0xcc23, 0x2d, 1, true, 0x80);          // RST from the VMEbus
    ckv("RST from the VMEbus: local reset", top->lreset_out, 1);
    top->lrst = 1; clk();
    ckv("'This bit is cleared by the local bus reset'", top->lreset_out, 0);
    wr32(0x2c, 0x00f00000);

    printf("board control (pp. 2-58..2-59)\n");
    wr32(0x4c, 0x000000e7);
    wr32(0x60, 0x05000000);                   // CPURS, BDFLO 0, RSWE 1
    ckv("CPURS clears PURS, BDFLO clear: BRDFAIL off", rd32(0x60) >> 24, 0x41 | (top->sysfail_in ? 0x20 : 0));
    ckv("BRDFAIL out low", top->brdfail, 0);
    clk(); clk();
    ckv("SYSFAIL released", top->sysfail_out, 0);
    top->brdfail_in = 1; board();
    ckv("another BRDFAIL driver shows in BRFLI", (rd32(0x60) >> 28) & 1, 1);
    top->brdfail_in = 0; board();

    printf("the watchdog (pp. 2-55, 2-59..2-60)\n");
    wr32(0x60, 0x01000000 | 0x00010000 | 0x00080000);   // RSWE, WDEN, WDBFE; WDTO sel 0 = 512 us
    usec(400);
    ckv("no time-out at 400 us", (rd32(0x60) >> 20) & 1, 0);
    wr32(0x60, 0x01000000 | 0x00010000 | 0x00080000 | 0x00200000);  // WDCC
    usec(400);
    ckv("WDCC restarted it: none at 400 us after", (rd32(0x60) >> 20) & 1, 0);
    usec(200);
    ckv("WDTO after 512 us (unverified: 2^9)", (rd32(0x60) >> 20) & 1, 1);
    ckv("WDBFE: BRDFAIL", top->brdfail, 1);
    wr32(0x60, 0x01000000 | 0x00400000);      // WDCS, WDEN off
    ckv("WDCS clears WDTO", (rd32(0x60) >> 20) & 1, 0);
    wr32(0x60, 0x01000000 | 0x00010000 | 0x00020000);   // WDEN WDRSE, local
    {
        int n = 0, seen = 0;
        while (n < 25 * 600) { clk(); n++; if (top->lreset_out) seen = 1; }
        ckv("WDRSE with WDS/L 0: a local reset", seen, 1);
    }
    wr32(0x60, 0x01000000 | 0x00400000);

    printf("SRST (p. 2-60)\n");
    wr32(0x60, 0x01800000);
    clk();
    ckv("SRST: SYSRESET* driven", top->sysreset_out, 1);
    usec(1000);
    ckv("... still after 1 ms (at least 200 ms, p. 2-14)", top->sysreset_out, 1);

    printf("the requester's level (p. 2-45)\n");
    power_up();
    wr32(0x30, 0x00000100 | 0x00002000);      // LVREQL 1, DWB
    ckv("'always requests the VMEbus at level 3 the first time following a SYSRESET'", top->br_out, 8);
    clks(6);
    wr32(0x30, 0x00000100);
    clks(3);
    wr32(0x30, 0x00000100 | 0x00002000);
    ckv("after that at LVREQL (1)", top->br_out, 2);
    clks(6);
    wr32(0x30, 0x00000000);
    clks(3);

    printf("the ABORT switch (pp. 2-15, 2-78)\n");
    power_up();
    wr32(0x6c, 1u << 30); wr32(0x78, 0x07000000); wr32(0x88, 0x60800000);
    top->abort_sw = 1;
    // the prescaler counts up from 0 to $FF before its first microsecond
    // after a power-up (its reset value, p. 2-61), then the switch filter
    usec(20);
    ckv("ABRTL shows the switch", (rd32(0x88) >> 20) & 1, 1);
    ckv("AB interrupt (edge) at level 7", top->ipl, 7);
    ckv("vector VBR0 | $E", iack(7).vec, 0x6e);
    top->abort_sw = 0;
    usec(10);
    ckv("released: the edge interrupt stays", top->ipl, 7);
    wr32(0x74, 1u << 30);
    ckv("CAB clears it", top->ipl, 0);

    printf("ACFAIL and SYSFAIL (pp. 2-15, 2-63)\n");
    wr32(0x74, 0xffffffff);                   // the edges since reset
    wr32(0x6c, 1u << 31); wr32(0x78, 0x10000000);
    top->acfail_in = 1; clk(); clk();
    ckv("ACFAIL edge, level 1", top->ipl, 1);
    ckv("ACFAIL vector VBR0 | $F", iack(1).vec, 0x6f);
    ckv("ACFL shows the line", (rd32(0x88) >> 21) & 1, 1);
    top->acfail_in = 0; clk();
    wr32(0x74, 1u << 31);
    // our own SYSFAIL* falls and rises with BDFLO
    wr32(0x60, 0x01000000); clks(3);
    wr32(0x74, 1u << 29);
    wr32(0x6c, 1u << 29); wr32(0x78, 0x00200000);
    ckv("SYSFAIL negated: no SYSF interrupt", (rd32(0x68) >> 29) & 1, 0);
    wr32(0x60, 0x03000000); clks(3);
    ckv("SYSFAIL asserted: the SYSF edge", (rd32(0x68) >> 29) & 1, 1);
    ckv("SYSFL shows the line", (rd32(0x88) >> 22) & 1, 1);
    ckv("SYSFAIL vector VBR0 | $D at level 2", iack(2).vec, 0x6d);
    wr32(0x74, 0xffffffff);

    printf("GPIO (pp. 2-78..2-80)\n");
    wr32(0x88, 0x0003a000);                   // GPOEN1..0, GPIOO3 GPIOO1
    ckv("GPIO outputs", top->gpio_out, 0xa);
    ckv("GPIO directions", top->gpio_oe, 0x3);
    ckv("GPIOI: driven pins read their output, the others the pin", (rd32(0x88) >> 8) & 0xf, (0xe & 0xc) | (0xa & 0x3));
    ckv("GPI pins", rd32(0x88) & 0xff, 0x5a);

    printf("local reset spares the P and PS registers (line 5)\n");
    wr32(0x50, 0x1234); wr32(0x14, 0x56785678); wr32(0x6c, 0xff);
    top->lrst = 1; clk();
    ckv("tick compare (OP) kept", rd32(0x50), 0x1234);
    ckv("master address 1 (OPS) kept", rd32(0x14), 0x56785678);
    ckv("enables (OPSL) cleared", rd32(0x6c), 0);
    top->sysrst = 1; clk();
    ckv("SYSRESET clears master address 1", rd32(0x14), 0);
    ckv("... not the tick compare (OP)", rd32(0x50), 0x1234);

    // 167Bug 2.3's own register test, 167-Diag VME2 REGB: one bit at a time
    // into every LCSR longword, read back with the bits its table at
    // $FF866AFC exempts. The firmware was written against the chip, so
    // this is the chip's behaviour as its maker's diagnostics expect it.
    printf("167-Diag VME2 REGB: walking bit (167Bug's exempt table)\n");
    {
        top->por = 1; top->sysrst = 1; top->lrst = 1; clk();
        struct { unsigned off; uint32_t ex; } exl[] = {
            {0x10, 0xf800f800}, {0x2c, 0x000f00ff}, {0x30, 0xfff370c0}, {0x34, 0x00001000},
            {0x48, 0xff00ffff}, {0x4c, 0xfe0030ff}, {0x60, 0xfdf2fdfd}, {0x64, 0xffffffff},
            {0x68, 0xffffffff}, {0x6c, 0x00000080}, {0x70, 0xffffffff}, {0x74, 0xffffffff},
            {0x78, 0x88888888}, {0x7c, 0x88888888}, {0x80, 0x88888888}, {0x84, 0x88888888},
            {0x88, 0x00f10fff}};
        for (unsigned off = 0; off <= 0x88; off += 4) {
            uint32_t ex = 0;
            for (auto &e : exl) if (e.off == off) ex = e.ex;
            if (ex == 0xffffffff || (off >= 0x50 && off <= 0x5c)) continue;   // counters run
            uint32_t save = rd32(off), bad = 0;
            for (int b = 0; b < 32; b++) {
                if (ex & (1u << b)) continue;
                wr32(off, 1u << b);
                if ((rd32(off) & ~ex) != (1u << b)) bad |= 1u << b;
            }
            wr32(off, save);
            char w[64]; snprintf(w, sizeof w, "LCSR $%02X: every bit it tests reads back", off);
            ckv(w, bad, 0);
        }
        wr32(0x34, 0xffffffff);
        ckv("$34: all ones read back but bit 12 (PG 2-47: unused)", rd32(0x34), 0xffffefff);
        wr32(0x34, 0);
    }

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    delete top;
    return fails ? 1 : 0;
}
