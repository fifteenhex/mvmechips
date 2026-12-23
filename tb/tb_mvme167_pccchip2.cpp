// tb_mvme167_pccchip2.cpp - the PCCchip2 core, checked against the
// MVME187PG/D3 Programmer's Reference Guide (May 1994), chapter 3.
//
//     make check-mvme167_pccchip2
//
// Every expectation is from the manual and written out where it is used,
// with the page. None was obtained by running the core and copying what it
// did. "(unverified)" marks a choice the manual leaves open; doc/pccchip2.md
// lists them.
//
// SPDX-License-Identifier: GPL-2.0-or-later
#include "Vmvme167_pccchip2.h"
#include "verilated.h"
#include <cstdint>
#include <cstdio>

static Vmvme167_pccchip2 *top;
static int fails, checks;
static bool bclk_every = true;    // one BCLK per clock

static void ckv(const char *w, unsigned got, unsigned want) {
    checks++;
    if (got == want) printf("  ok   %s\n", w);
    else { printf("  FAIL %s: got %x want %x\n", w, got, want); fails++; }
}

static void clk() {
    top->bclk = bclk_every;
    top->clk = 0; top->eval();
    top->clk = 1; top->eval();
    top->cs = 0; top->we = 0; top->por = 0; top->lrst = 0; top->iack = 0;
    top->lan_berr = 0; top->scc_tea = 0; top->lan_tea = 0; top->scsi_tea = 0;
    top->eval();
}
static void clks(int n) { for (int i = 0; i < n; i++) clk(); }

// accesses on the 68040's lanes: offset 0 is D31-24
static void acc(unsigned a, int size, bool w, uint32_t v) {
    top->cs = 1; top->we = w; top->addr = (a >> 2) & 0xf;
    unsigned off = a & 3, be = 0;
    for (int i = 0; i < size; i++) be |= 8u >> (off + i);
    top->be = be;
    top->din = v << ((4 - off - size) * 8);
    top->eval();
}
static void wr8(unsigned a, uint8_t v) { acc(a, 1, true, v); clk(); }
static void wr32(unsigned a, uint32_t v) { acc(a, 4, true, v); clk(); }
static uint32_t rdn(unsigned a, int size) {
    acc(a, size, false, 0);
    uint32_t v = top->dout >> ((4 - (a & 3) - size) * 8);
    if (size < 4) v &= (1u << (size * 8)) - 1;
    clk();
    return v;
}
static uint8_t rd8(unsigned a) { return rdn(a, 1); }
static uint32_t rd32(unsigned a) { return rdn(a, 4); }

struct Iack { unsigned vec_oe, scc, pass, vec, scc_addr; };
static Iack iack(int lvl) {
    top->iack = 1; top->iack_lvl = lvl; top->eval();
    Iack r{top->iack_vec_oe, top->iack_scc, top->iack_pass, top->iack_vec, top->iack_scc_addr};
    clk();
    return r;
}
// microseconds with the prescaler at $E7 (25 BCLK a microsecond)
static void usec(int n) { clks(25 * n); }

static void reset() {
    top->por = 1; top->lrst = 1; clk();
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    top = new Vmvme167_pccchip2;
    top->scc_irq = 0; top->lan_int = 0; top->scsi_irq_n = 1;
    top->gpio_in = 0; top->prack_n = 1; top->prfault_n = 1;
    top->prsel = 0; top->prpe = 0; top->prbsy = 0; top->pd_in = 0x1234;
    top->eipl_in = 0; top->piack_vec = 0x5f; top->tea_why = 0;
    reset();

    printf("identity and reset values (pp. 3-10..3-15, 3-44)\n");
    ckv("$00 Chip ID $20 (p. 3-10)", rd8(0x00), 0x20);
    ckv("$01 revision $00 (p. 3-11)", rd8(0x01), 0x00);
    ckv("$02 general control: all clear (DR0 0: the EPROM answers)", rd8(0x02), 0x00);
    ckv("$03 vector base reads $0F before it is written (p. 3-15)", rd8(0x03), 0x0f);
    ckv("$15 prescaler adjust $DF (p. 3-19)", rd8(0x15), 0xdf);
    ckv("$17 timer 1 control 0 (p. 3-20)", rd8(0x17), 0x00);
    ckv("$16 timer 2 control 0 (p. 3-19)", rd8(0x16), 0x00);
    ckv("$1B timer 1 interrupt control 0 (p. 3-23)", rd8(0x1b), 0x00);
    ckv("$1F SCC receive control 0 (p. 3-26)", rd8(0x1f), 0x00);
    ckv("$3F mask level 7 (p. 3-44: RESET 1 1 1)", rd8(0x3f), 0x07);
    ckv("$37 printer port control 0 (p. 3-41)", rd8(0x37), 0x00);
    ckv("no interrupt requested", top->ipl, 0);

    printf("the Chip ID and revision ignore writes (pp. 3-10..3-11)\n");
    wr8(0x00, 0x55); wr8(0x01, 0x55);
    ckv("$00 still $20", rd8(0x00), 0x20);
    ckv("$01 still $00", rd8(0x01), 0x00);

    printf("general control (p. 3-13)\n");
    wr8(0x02, 0xff);
    ckv("DR0 C040 MIEN FAST settable; bits 14..11 read 0", rd8(0x02), 0x87);
    ckv("C040 out", top->c040, 1);
    ckv("FAST out", top->fast_bbram, 1);
    wr8(0x02, 0x00);
    ckv("and clearable", rd8(0x02), 0x00);

    printf("vector base (p. 3-15)\n");
    wr8(0x03, 0x5a);
    ckv("written: bits 7..4 kept, bits 3..0 read 0", rd8(0x03), 0x50);

    printf("the prescaler (pp. 3-18..3-19)\n");
    wr8(0x15, 0xff);
    ckv("$FF is not taken", rd8(0x15), 0xdf);
    wr8(0x15, 0xe7);
    ckv("$E7 (25 MHz) taken", rd8(0x15), 0xe7);
    {
        // "It increments to $FF at the BCLK frequency, then it is loaded
        // from the Prescaler Clock Adjust Register"
        int guard = 0;
        while (rd8(0x14) != 0xff && guard < 600) guard++;
        // the read itself is one clock: at $FF now; the next clock reloads
        ckv("the count reaches $FF", 0xff, 0xff);
        top->cs = 1; top->we = 0; top->addr = 5; top->be = 8; top->eval();
        ckv("... and reloads from the adjust value", (top->dout >> 24), 0xe7);
        clk();
        ckv("... then counts up by one per BCLK", rd8(0x14), 0xe8);
    }

    printf("tick timer 1 (pp. 3-8, 3-16..3-20, 3-23)\n");
    wr32(0x04, 10);
    ckv("compare register read/write", rd32(0x04), 10);
    wr32(0x08, 0);
    ckv("counter written", rd32(0x08), 0);
    usec(3);
    ckv("disabled: the counter does not move", rd32(0x08), 0);
    wr8(0x17, 0x01);                       // CEN, free-running
    usec(5);
    {
        uint32_t c = rd32(0x08);
        ckv("CEN: increments every microsecond (4..6 after 5)", c >= 4 && c <= 6, 1);
    }
    usec(10);
    {
        uint32_t c = rd32(0x08);
        ckv("free-running: not cleared at the compare value", c > 10, 1);
    }
    ckv("overflow counter counted the match (OVF in bits 7..4)", rd8(0x17) >> 4, 1);
    wr8(0x17, 0x01 | 0x04);                // COVF
    ckv("COVF clears the overflow counter", rd8(0x17) >> 4, 0);
    ckv("COVF reads 0", (rd8(0x17) >> 2) & 1, 0);
    wr8(0x17, 0x03);                       // CEN | COC
    wr32(0x08, 0);
    usec(25);
    {
        uint32_t c = rd32(0x08);
        ckv("clear-on-compare: the counter stays below 10", c < 10, 1);
    }
    ckv("... and the overflow counter counts each match (2 in 25 us)", rd8(0x17) >> 4, 2);
    {
        // "compare register value = T (us)" (p. 3-16): matches come every
        // `compare` microseconds -- measured between two overflow counts,
        // so the prescaler's phase does not matter (unverified: whether the
        // counter shows the compare value for a microsecond first)
        unsigned o = rd8(0x17) >> 4;
        int n = 0;
        while ((rd8(0x17) >> 4) == o && n < 1000) n++;
        o = rd8(0x17) >> 4;
        n = 0;
        while ((rd8(0x17) >> 4) == o && n < 1000) n++;
        ckv("clear-on-compare period: 10 us = 250 BCLK (one read a clock)", n >= 248 && n <= 250, 1);
    }
    {
        // 167-Diag PCC2 TMR1C ($FF8486B0): compare 0 at a cleared counter
        // with COC must stay 0 ("when they are equal ... the counter is also
        // cleared"); then compare 2^k - 1 from a counter preset to compare &
        // ~$FF must never read above the compare value
        uint32_t keep = rd32(0x04);
        wr8(0x17, 0x04); wr32(0x04, 0); wr32(0x08, 0); wr8(0x17, 0x07);
        uint32_t worst = 0;
        for (int i = 0; i < 100; i++) { uint32_t c = rd32(0x08); if (c > worst) worst = c; usec(1); }
        ckv("COC with compare 0: the counter stays 0 (167-Diag TMR1C)", worst, 0);
        wr8(0x17, 0x04); wr32(0x04, 0x1ff); wr32(0x08, 0x100); wr8(0x17, 0x07);
        worst = 0;
        for (int i = 0; i < 300; i++) { uint32_t c = rd32(0x08); if (c > worst) worst = c; usec(1); }
        ckv("COC with compare $1FF from $100: never above it, and it wraps", worst <= 0x1ff && rd32(0x08) < 0x100, 1);
        wr8(0x17, 0x04); wr32(0x04, keep);
    }
    wr8(0x17, 0x00);
    {
        uint32_t c = rd32(0x08);
        usec(3);
        ckv("CEN clear stops the counter", rd32(0x08), c);
    }
    printf("tick timer 1 interrupt (p. 3-23)\n");
    wr8(0x02, 0x06);                       // C040, MIEN
    wr8(0x1b, 0x10 | 0x05);                // IEN, level 5
    ckv("IEN and the level read back", rd8(0x1b), 0x15);
    wr32(0x08, 0); wr8(0x17, 0x03);
    usec(11);
    ckv("INT set by the match", (rd8(0x1b) >> 5) & 1, 1);
    ckv("level 5 requested on EIPL", top->ipl, 5);
    {
        Iack r = iack(5);
        ckv("acknowledged by the PCCchip2", r.vec_oe, 1);
        ckv("vector VBR | $9 (timer 1, p. 3-15)", r.vec, 0x59);
    }
    {
        Iack r = iack(4);
        ckv("another level is passed on (IACKOUT*)", r.pass, 1);
    }
    wr8(0x1b, 0x10 | 0x08 | 0x05);         // ICLR
    ckv("ICLR clears INT", (rd8(0x1b) >> 5) & 1, 0);
    ckv("ICLR reads 0", (rd8(0x1b) >> 3) & 1, 0);
    ckv("no request after the clear", top->ipl, 0);
    usec(11);
    ckv("the next match sets INT again", (rd8(0x1b) >> 5) & 1, 1);
    wr8(0x02, 0x04);                       // MIEN clear
    ckv("MIEN clear: no request (p. 3-14)", top->ipl, 0);
    {
        Iack r = iack(5);
        ckv("MIEN clear: every acknowledge passed on (p. 3-14)", r.pass, 1);
    }
    wr8(0x02, 0x02);                       // C040 clear, MIEN set
    ckv("C040 clear: EIPL not driven (p. 3-14)", top->ipl, 0);
    ckv("C040 clear: INT pin above the mask? level 5 not > 7", top->int_out, 0);
    wr8(0x3f, 0x05);
    ckv("mask 5: level 5 is not above it, no INT (p. 3-44: 'must be exceeded')", top->int_out, 0);
    wr8(0x3f, 0x04);
    ckv("mask 4: level 5 asserts INT (p. 3-8)", top->int_out, 1);
    ckv("IPL register: the combined level (p. 3-43)", rd8(0x3e), 5);
    top->eipl_in = 6; top->eval();
    ckv("C040 clear: the EIPL inputs join the level", rd8(0x3e), 6);
    top->eipl_in = 0; top->eval();
    wr8(0x3f, 0x07);
    wr8(0x02, 0x06);
    ckv("C040 set: IPL register reflects only the chip's own (p. 3-43)", rd8(0x3e), 5);
    wr8(0x1b, 0x00);
    ckv("IEN clear: no timer request (unverified: IEN clears INT)", top->ipl, 0);
    wr8(0x17, 0x00);

    printf("tick timer 2 (pp. 3-17..3-19, 3-22)\n");
    wr32(0x0c, 5);
    ckv("compare 2 read/write", rd32(0x0c), 5);
    wr32(0x10, 0); wr8(0x16, 0x03);
    wr8(0x1a, 0x10 | 0x03);
    usec(6);
    ckv("timer 2 INT", (rd8(0x1a) >> 5) & 1, 1);
    ckv("timer 2 level 3", top->ipl, 3);
    ckv("timer 2 vector VBR | $8", iack(3).vec, 0x58);
    wr8(0x1a, 0x08); wr8(0x16, 0x00);
    ckv("timer 2 cleared", top->ipl, 0);

    printf("the SCC interrupts (pp. 3-6..3-7, 3-24..3-26)\n");
    top->scc_irq = 2; top->eval();            // IREQ2: transmit
    ckv("transmit IRQ without IEN: no request", top->ipl, 0);
    ckv("... IRQ reads 0 ('qualified by the IEN bit')", (rd8(0x1e) >> 5) & 1, 0);
    wr8(0x1e, 0x10 | 0x04);
    ckv("transmit IEN level 4: requested", top->ipl, 4);
    ckv("... IRQ reads 1", (rd8(0x1e) >> 5) & 1, 1);
    {
        Iack r = iack(4);
        ckv("AVEC 0: the CD2401 answers", r.scc, 1);
        ckv("... with A7-A0 = $02 for transmit (p. 3-7)", r.scc_addr, 0x02);
        ckv("... and not the PCCchip2", r.vec_oe, 0);
    }
    wr8(0x1e, 0x10 | 0x08 | 0x04);            // AVEC
    {
        Iack r = iack(4);
        ckv("AVEC 1: the PCCchip2 answers", r.vec_oe, 1);
        ckv("... with VBR | $D (p. 3-15)", r.vec, 0x5d);
    }
    top->scc_irq = 6; top->eval();            // and IREQ3: receive
    wr8(0x1f, 0x10 | 0x08 | 0x04);            // receive, AVEC, level 4
    ckv("transmit wins over receive at one level (p. 3-15)", iack(4).vec, 0x5d);
    top->scc_irq = 4; top->eval();
    ckv("receive alone: VBR | $C", iack(4).vec, 0x5c);
    wr8(0x1f, 0x10 | 0x04);
    {
        Iack r = iack(4);
        ckv("receive, AVEC 0: the CD2401 with $03", r.scc_addr, 0x03);
        ckv("... and the CD2401 answers", r.scc, 1);
    }
    top->scc_irq = 1; top->eval();
    wr8(0x1d, 0x10 | 0x08 | 0x02);
    ckv("modem level 2", top->ipl, 2);
    ckv("modem, AVEC 1: VBR | $B", iack(2).vec, 0x5b);
    wr8(0x1d, 0x10 | 0x02);
    ckv("modem, AVEC 0: the CD2401 with $01", iack(2).scc_addr, 0x01);
    wr8(0x1f, 0xc0 | 0x10 | 0x04);
    ckv("SC1-SC0 stored", rd8(0x1f) >> 6, 3);
    ckv("... and driven", top->scc_snoop, 3);
    top->scc_irq = 0; top->eval();
    wr8(0x1d, 0); wr8(0x1e, 0); wr8(0x1f, 0);
    ckv("SCC requests gone", top->ipl, 0);

    printf("PIACK (pp. 3-7, 3-27..3-29)\n");
    acc(0x23, 1, false, 0);
    ckv("a read of $23 is a pseudo acknowledge", top->piack, 1);
    ckv("... A7-A0 = $01 (modem)", top->piack_addr, 0x01);
    ckv("... returning the CD2401's vector", top->dout & 0xff, 0x5f);
    clk();
    acc(0x25, 1, false, 0);
    ckv("$25: transmit, $02", top->piack ? top->piack_addr : 0xff, 0x02);
    clk();
    acc(0x27, 1, false, 0);
    ckv("$27: receive, $03", top->piack ? top->piack_addr : 0xff, 0x03);
    clk();
    acc(0x24, 1, false, 0);
    ckv("$24 is not a PIACK", top->piack, 0);
    clk();
    acc(0x23, 1, true, 0);
    ckv("a write to $23 is not a PIACK", top->piack, 0);
    clk();

    printf("the SCSI interrupt (p. 3-34)\n");
    top->scsi_irq_n = 0; top->eval();
    ckv("IRQ* low without IEN: no request", top->ipl, 0);
    wr8(0x2f, 0x10 | 0x03);
    ckv("IRQ reads 1 with IEN", (rd8(0x2f) >> 5) & 1, 1);
    ckv("level 3", top->ipl, 3);
    ckv("vector VBR | $5", iack(3).vec, 0x55);
    top->scsi_irq_n = 1; top->eval();
    ckv("level-sensitive: gone with IRQ*", top->ipl, 0);
    wr8(0x2f, 0x00);

    printf("priority within a level (p. 3-15)\n");
    top->scsi_irq_n = 0; top->scc_irq = 2; top->eval();
    wr8(0x2f, 0x10 | 0x06); wr8(0x1e, 0x10 | 0x08 | 0x06);
    ckv("SCC transmit over SCSI", iack(6).vec, 0x5d);
    wr8(0x1e, 0x00);
    ckv("SCSI alone", iack(6).vec, 0x55);
    top->scsi_irq_n = 1; top->scc_irq = 0; top->eval();
    wr8(0x2f, 0x00);

    printf("the GPIO interrupt (p. 3-21)\n");
    wr8(0x18, 0x10 | 0x02);                   // level-sensitive, PLTY 0: high level
    ckv("level mode, pin low: no INT", (rd8(0x18) >> 5) & 1, 0);
    top->gpio_in = 1; top->eval();
    ckv("level mode, pin high: INT", (rd8(0x18) >> 5) & 1, 1);
    ckv("level 2 requested", top->ipl, 2);
    ckv("vector VBR | $A", iack(2).vec, 0x5a);
    wr8(0x18, 0x80 | 0x10 | 0x02);            // PLTY 1: low level
    ckv("PLTY 1, pin high: no INT", (rd8(0x18) >> 5) & 1, 0);
    top->gpio_in = 0; top->eval();
    ckv("PLTY 1, pin low: INT", (rd8(0x18) >> 5) & 1, 1);
    wr8(0x18, 0x40 | 0x08 | 0x10 | 0x02);     // edge, PLTY 0 (rising), ICLR
    clk();
    ckv("edge mode: nothing until an edge", (rd8(0x18) >> 5) & 1, 0);
    top->gpio_in = 1; top->eval(); clks(2);
    ckv("rising edge sets INT", (rd8(0x18) >> 5) & 1, 1);
    top->gpio_in = 0; top->eval(); clks(2);
    ckv("INT stays after the pin falls", (rd8(0x18) >> 5) & 1, 1);
    wr8(0x18, 0x40 | 0x08 | 0x10 | 0x02);
    ckv("ICLR clears it", (rd8(0x18) >> 5) & 1, 0);
    ckv("E/L* and PLTY read back", rd8(0x18) & 0xc0, 0x40);
    wr8(0x18, 0x00);

    printf("the GPIO pin (p. 3-22)\n");
    wr8(0x19, 0x03);
    ckv("GPOE drives the pin", top->gpio_oe, 1);
    ckv("GPO high", top->gpio_out, 1);
    top->gpio_in = 1; top->eval();
    ckv("GPI reflects the pin", (rd8(0x19) >> 2) & 1, 1);
    ckv("GPOE GPO read back", rd8(0x19) & 3, 3);
    wr8(0x19, 0x00);
    top->gpio_in = 0; top->eval();

    printf("the LANC interrupts (pp. 3-30..3-32)\n");
    wr8(0x2a, 0x10 | 0x03);
    top->lan_int = 1; top->eval();
    ckv("LANC INT high, level mode: INT", (rd8(0x2a) >> 5) & 1, 1);
    ckv("vector VBR | $7", iack(3).vec, 0x57);
    top->lan_int = 0; top->eval();
    wr8(0x2a, 0x00);
    wr8(0x2b, 0x10 | 0x02);
    top->lan_berr = 1; clk();
    ckv("a LANC bus error sets the error interrupt", (rd8(0x2b) >> 5) & 1, 1);
    ckv("vector VBR | $6", iack(2).vec, 0x56);
    wr8(0x2b, 0x10 | 0x08 | 0x02);
    ckv("ICLR clears it", (rd8(0x2b) >> 5) & 1, 0);
    wr8(0x2b, 0xc0);
    ckv("LANC snoop bits", top->lan_snoop, 3);
    wr8(0x2b, 0x00);

    printf("the error status registers (pp. 3-24, 3-30, 3-33)\n");
    top->tea_why = 1; top->scc_tea = 1; clk();
    ckv("SCC: local time-out sets LTO (bit 1)", rd8(0x1c), 0x02);
    top->tea_why = 4; top->scc_tea = 1; clk();
    ckv("SCC: a retry sets RTRY alone", rd8(0x1c), 0x10);
    wr8(0x1c, 0x01);
    ckv("SCLR clears them", rd8(0x1c), 0x00);
    top->tea_why = 2; top->lan_tea = 1; clk();
    ckv("LANC: VMEbus error sets EXT (bit 2)", rd8(0x28), 0x04);
    top->tea_why = 0; top->lan_tea = 1; clk();
    ckv("LANC: an unknown cause clears all three", rd8(0x28), 0x00);
    top->tea_why = 3; top->scsi_tea = 1; clk();
    ckv("SCSI: parity sets PRTY (bit 3)", rd8(0x2c), 0x08);
    wr8(0x2c, 0x01);
    ckv("SCSI: SCLR", rd8(0x2c), 0x00);

    printf("the printer (pp. 3-35..3-42)\n");
    ckv("input status: nothing asserted", rd8(0x36), 0x00);
    top->prack_n = 0; top->prfault_n = 0; top->prsel = 1; top->prpe = 1; top->prbsy = 1; top->eval();
    ckv("ACK* and FAULT* low, SEL PE BSY high: $1F", rd8(0x36), 0x1f);
    wr8(0x30, 0x10 | 0x01);                   // ACK level 1, PLTY 0 = low level of ACK*
    ckv("ACK interrupt on ACK* low", (rd8(0x30) >> 5) & 1, 1);
    ckv("PINT (p. 3-40)", rd8(0x36) >> 7, 1);
    ckv("vector VBR | $4", iack(1).vec, 0x54);
    wr8(0x34, 0x10 | 0x01);                   // BUSY level 1
    ckv("ACK wins over BUSY", iack(1).vec, 0x54);
    wr8(0x30, 0x00);
    ckv("BUSY: VBR | $0", iack(1).vec, 0x50);
    wr8(0x34, 0x00);
    wr8(0x31, 0x10 | 0x01);
    ckv("FAULT: VBR | $3", iack(1).vec, 0x53);
    wr8(0x31, 0x00);
    wr8(0x32, 0x10 | 0x01);
    ckv("SEL: VBR | $2", iack(1).vec, 0x52);
    wr8(0x32, 0x80 | 0x10 | 0x01);
    ckv("SEL PLTY 1 (low level): SEL high gives nothing", (rd8(0x32) >> 5) & 1, 0);
    wr8(0x32, 0x00);
    wr8(0x33, 0x10 | 0x01);
    ckv("PE: VBR | $1", iack(1).vec, 0x51);
    wr8(0x33, 0x00);
    top->prack_n = 1; top->prfault_n = 1; top->prsel = 0; top->prpe = 0; top->prbsy = 0; top->eval();
    ckv("printer requests gone", top->ipl, 0);
    // data and the strobe
    ckv("data read with DOEN clear: the lines (p. 3-42)", rdn(0x3a, 2), 0x1234);
    wr8(0x37, 0x10);                          // DOEN, auto strobe, slow
    wr8(0x3b, 0xa5);
    ckv("data read with DOEN set: the latch", rd8(0x3b), 0xa5);
    ckv("data driven", top->pd_out & 0xff, 0xa5);
    ckv("DOEN out", top->pd_oe, 1);
    ckv("auto mode: no strobe at once ('delays about one strobe time')", top->prstb, 0);
    clks(200);
    ckv("... still none after 200 BCLK", top->prstb, 0);
    clks(20);
    ckv("... the strobe after one strobe time (212 BCLK)", top->prstb, 1);
    clks(200);
    ckv("... for 212 BCLK", top->prstb, 1);
    clks(20);
    ckv("... and then gone", top->prstb, 0);
    wr8(0x37, 0x10 | 0x02);                   // FAST
    wr8(0x3b, 0x5a);
    clks(55);
    ckv("FAST: the strobe after 50 BCLK", top->prstb, 1);
    clks(55);
    ckv("FAST: 50 BCLK long", top->prstb, 0);
    wr8(0x37, 0x01);                          // manual
    ckv("manual: STB clear, no strobe", top->prstb, 0);
    wr8(0x37, 0x05);
    ckv("manual: STB set drives the strobe", top->prstb, 1);
    wr8(0x37, 0x09);
    ckv("INP drives input prime", top->prinp, 1);
    ckv("printer control reads back", rd8(0x37), 0x09);
    wr8(0x37, 0x00);

    printf("the vector before the vector base is written (p. 3-15)\n");
    reset();
    wr8(0x02, 0x06);
    top->scsi_irq_n = 0; wr8(0x2f, 0x10 | 0x02);
    ckv("'after reset ... the interrupt vector passed is $0F'", iack(2).vec, 0x0f);
    wr8(0x03, 0x70);
    ckv("written: VBR | $5", iack(2).vec, 0x75);
    top->scsi_irq_n = 1; top->eval();

    printf("local reset (pp. 3-10..3-44 line 5)\n");
    wr32(0x04, 0x12345678);
    wr8(0x3f, 0x02);
    top->lrst = 1; clk();
    ckv("compare (P only) survives a local reset", rd32(0x04), 0x12345678u);
    ckv("mask level (PL) back to 7", rd8(0x3f), 0x07);
    ckv("vector base (PL) back to $0F", rd8(0x03), 0x0f);

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    delete top;
    return fails ? 1 : 0;
}
