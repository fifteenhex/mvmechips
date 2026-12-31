// tb_mvme167_memc040.cpp - the MEMC040 core, checked against the MVME187PG/D3
// Programmer's Reference Guide (May 1994), chapter 4 and Table 1-9.
//
//     make check-mvme167_memc040
//
// Every expectation is from the manual and written out where it is used,
// with the page. None was obtained by running the core and copying what it
// did. "(unverified)" marks a choice the manual leaves open.
//
// SPDX-License-Identifier: GPL-2.0-or-later
#include "Vmvme167_memc040.h"
#include "verilated.h"
#include <cstdint>
#include <cstdio>

static Vmvme167_memc040 *top;
static int fails, checks;

static void ckv(const char *w, unsigned got, unsigned want) {
    checks++;
    if (got == want) printf("  ok   %s\n", w);
    else { printf("  FAIL %s: got %x want %x\n", w, got, want); fails++; }
}

static void clk() {
    top->clk = 0; top->eval();
    top->clk = 1; top->eval();
    top->cs = 0; top->we = 0; top->por = 0; top->rst = 0;
    top->eval();
}
// a byte access on D31-24 at register offset off ($00..$1C)
static void wr(unsigned off, uint8_t v) {
    top->cs = 1; top->we = 1; top->addr = off >> 2; top->be = 8;
    top->din = (uint32_t)v << 24; top->eval(); clk();
}
static uint8_t rd(unsigned off) {
    top->cs = 1; top->we = 0; top->addr = off >> 2; top->be = 8; top->eval();
    uint8_t v = top->dout >> 24;
    clk();
    return v;
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    top = new Vmvme167_memc040;
    // the board's straps: 16 MB, FASTREAD and EXTPEN pulled up, WPB pulled
    // up (write-per-bit DRAMs, as on the MVME166/167/187: p. 4-6)
    top->msiz_in = 2; top->fstrd_in = 1; top->extpen_in = 1; top->wpb_in = 1;
    top->sts_in = 0xa5;
    top->por = 1; top->rst = 1; clk();

    printf("registers after power-up (Table 4-1, pp. 4-5..4-10)\n");
    ckv("$00 Chip ID reads $80 (p. 4-5)", rd(0x00), 0x80);
    ckv("$04 revision reads 0 (p. 4-6, RESET 0)", rd(0x04), 0x00);
    // MSIZ2-0 = 010 16MB; WPB* "is then read as a logic 0"; EXTPEN, FSTRD 1
    ckv("$08 = FSTRD EXTPEN WPB*=0 MSIZ=2: $32 (pp. 4-6..4-7)", rd(0x08), 0x32);
    ckv("$0C undefined with WPB* 0 (reads 0, unverified)", rd(0x0c), 0x00);
    ckv("$10 alternate control cleared by reset (p. 4-8)", rd(0x10), 0x00);
    ckv("$14 base address cleared by reset (p. 4-8)", rd(0x14), 0x00);
    ckv("$18 RAM control cleared by reset (p. 4-8)", rd(0x18), 0x00);
    ckv("$1C bus clock $10 at power-up (p. 4-10)", rd(0x1c), 0x10);
    ckv("ram_en low after reset (p. 1-14 'disabled by a local bus reset')", top->ram_en, 0);

    printf("the strap pins (p. 4-6)\n");
    top->msiz_in = 3; top->eval();
    ckv("MSIZ follows the pins: 32MB", rd(0x08) & 7, 3);
    top->msiz_in = 2; top->eval();
    top->wpb_in = 0; top->eval();
    ckv("WPB pin low: WPB* reads 1", (rd(0x08) >> 3) & 1, 1);
    ckv("... and Register 4 is the APD/BPD pins (p. 4-7)", rd(0x0c), 0xa5);
    wr(0x10, 0x3c);
    ckv("... and Register 5 drives CPD/DPD (p. 4-8)", top->ctl_out, 0x3c);
    top->wpb_in = 1; top->eval();
    ckv("WPB pin high: Register 5 not driven out (p. 4-7)", top->ctl_out, 0x00);
    top->fstrd_in = 0; top->eval();
    ckv("FSTRD follows the pin", (rd(0x08) >> 5) & 1, 0);
    top->fstrd_in = 1; top->eval();

    printf("writes (pp. 4-5..4-10)\n");
    wr(0x00, 0x55);
    ckv("Chip ID ignores writes other than $0F", rd(0x00), 0x80);
    wr(0x04, 0x55);
    ckv("revision ignores writes", rd(0x04), 0x00);
    wr(0x08, 0x00);
    ckv("memory configuration ignores writes", rd(0x08), 0x32);
    wr(0x10, 0x5a);
    ckv("$10 is read/write", rd(0x10), 0x5a);
    wr(0x14, 0x12);
    ckv("$14 BAD31-24 read/write", rd(0x14), 0x12);
    wr(0x18, 0xc0 | 0x01);
    ckv("$18 BAD23-22 and RAMEN read/write", rd(0x18), 0xc1);
    ckv("base = BAD31-22", top->base, (0x12u << 2) | 3);
    ckv("RAMEN enables the memory (p. 4-9)", top->ram_en, 1);
    wr(0x1c, 0x19);
    ckv("$1C BCK read/write ($19 for 25 MHz, p. 4-10)", rd(0x1c), 0x19);
    ckv("bck exported", top->bck, 0x19);

    printf("the RAM control bits (pp. 4-9..4-10)\n");
    wr(0x18, 0x02);
    ckv("PAREN with EXTPEN high", top->par_en, 1);
    ckv("... RAMEN clear", top->ram_en, 0);
    wr(0x18, 0x04);
    ckv("PARINT with EXTPEN high", top->par_int, 1);
    top->extpen_in = 0; top->eval();
    ckv("EXTPEN low: 'all parity checking and parity interrupts are disabled'", top->par_int, 0);
    wr(0x18, 0x02);
    ckv("... PAREN too", top->par_en, 0);
    top->extpen_in = 1; top->eval();
    wr(0x18, 0x08);
    ckv("WWP drives the pin", top->wwp, 1);
    wr(0x18, 0x10);
    ckv("SWAIT", top->swait, 1);
    wr(0x18, 0x20);
    ckv("DMCTL", top->dmctl, 1);

    printf("other lanes (p. 4-4: 'appear only at D31-D24')\n");
    top->cs = 1; top->we = 0; top->addr = 0; top->be = 0xf; top->eval();
    ckv("a longword read has the register in D31-24 only (others 0, unverified)", top->dout, 0x80000000u);
    clk();
    top->cs = 1; top->we = 1; top->addr = 5; top->be = 0x7; top->din = 0x00ffffff; top->eval(); clk();
    ckv("a write without D31-24 changes nothing", rd(0x14), 0x12);
    printf("repetition: addr[4:2] only\n");
    top->cs = 1; top->we = 0; top->addr = 0; top->be = 8; top->eval();
    ckv("the port sees eight registers", top->dout >> 24, 0x80);
    clk();

    printf("software reset: $0F to the Chip ID (p. 4-5)\n");
    wr(0x14, 0x40); wr(0x18, 0x41); wr(0x10, 0x77); wr(0x1c, 0x21);
    wr(0x00, 0x0f);
    ckv("base address back to 0", rd(0x14), 0x00);
    ckv("RAM control back to 0", rd(0x18), 0x00);
    ckv("alternate control back to 0", rd(0x10), 0x00);
    ckv("the Bus Clock Register is unchanged by the software reset (p. 4-10)", rd(0x1c), 0x21);

    printf("RESET* and POR* (p. 4-10)\n");
    wr(0x18, 0x41);
    top->rst = 1; clk();
    ckv("RESET* clears RAM control", rd(0x18), 0x00);
    ckv("RESET* leaves BCK", rd(0x1c), 0x21);
    top->por = 1; clk();
    ckv("POR* sets BCK to $10", rd(0x1c), 0x10);

    printf("parity checking: PAREN and PARINT (p. 4-9, the table)\n");
    // PAREN PARINT   MPU           alternate
    //   0     0      none          none
    //   0     1      interrupt     none
    //   1     0      checked TEA   checked TEA
    //   1     1      interrupt     checked TEA
    struct Row { unsigned ctl; int mpu_tea, mpu_irq, alt_tea; const char *w; };
    static const Row rows[] = {
        {0x00, 0, 0, 0, "PAREN 0 PARINT 0: none"},
        {0x04, 0, 1, 0, "PAREN 0 PARINT 1: the MPU is interrupted, an alternate master is not checked"},
        {0x02, 1, 0, 1, "PAREN 1 PARINT 0: both end in TEA"},
        {0x06, 0, 1, 1, "PAREN 1 PARINT 1: the MPU is interrupted, an alternate master gets TEA"},
    };
    for (const Row &r : rows) {
        wr(0x00, 0x0f);                       // software reset: modes off, pulse cleared
        wr(0x18, r.ctl);
        top->chk_rd = 1; top->chk_bad = 1; top->chk_alt = 0; top->eval();
        printf("  %s\n", r.w);
        ckv("    MPU read of a bad byte: TEA", top->par_tea, r.mpu_tea);
        top->chk_alt = 1; top->eval();
        ckv("    alternate master reads a bad byte: TEA", top->par_tea, r.alt_tea);
        top->chk_alt = 0; top->eval();
        clk();
        top->chk_rd = 0; top->chk_bad = 0; top->eval();
        ckv("    PE* raised by the MPU read", top->par_irq, r.mpu_irq);
        for (int i = 0; i < 8; i++) clk();
        ckv("    PE* is a pulse", top->par_irq, 0);
        // nothing for a good byte, or for no read at all
        top->chk_rd = 1; top->chk_bad = 0; top->eval();
        ckv("    a good byte: no TEA", top->par_tea, 0);
        clk(); clk();
        ckv("    a good byte: no PE*", top->par_irq, 0);
        top->chk_rd = 0; top->chk_bad = 1; top->eval();
        ckv("    a bad byte with no read cycle: no TEA", top->par_tea, 0);
        clk(); clk();
        ckv("    ... no PE*", top->par_irq, 0);
        top->chk_bad = 0; top->eval();
    }
    printf("an alternate master never raises PE*\n");
    wr(0x00, 0x0f); wr(0x18, 0x06);
    top->chk_rd = 1; top->chk_bad = 1; top->chk_alt = 1; top->eval(); clk();
    top->chk_rd = 0; top->chk_bad = 0; top->chk_alt = 0; top->eval();
    ckv("PAREN 1 PARINT 1, alternate read: no PE*", top->par_irq, 0);

    printf("PE* lasts PE_HOLD (4) clocks\n");
    wr(0x00, 0x0f); wr(0x18, 0x04);
    top->chk_rd = 1; top->chk_bad = 1; top->eval(); clk();
    top->chk_rd = 0; top->chk_bad = 0; top->eval();
    int hi = 0;
    while (top->par_irq && hi < 20) { hi++; clk(); }
    ckv("... clocks after the one that raised it", hi, 4);

    printf("EXTPEN low disables all of it (p. 4-7)\n");
    top->extpen_in = 0; top->eval();
    wr(0x00, 0x0f); wr(0x18, 0x06);
    top->chk_rd = 1; top->chk_bad = 1; top->chk_alt = 0; top->eval();
    ckv("MPU: no TEA", top->par_tea, 0);
    top->chk_alt = 1; top->eval();
    ckv("alternate: no TEA", top->par_tea, 0);
    clk();
    top->chk_rd = 0; top->chk_bad = 0; top->chk_alt = 0; top->eval();
    ckv("no PE*", top->par_irq, 0);
    top->extpen_in = 1; top->eval();

    printf("the software reset and RESET* end a PE* pulse\n");
    wr(0x00, 0x0f); wr(0x18, 0x04);
    top->chk_rd = 1; top->chk_bad = 1; top->eval(); clk();
    top->chk_rd = 0; top->chk_bad = 0; top->eval();
    ckv("PE* up", top->par_irq, 1);
    wr(0x00, 0x0f);
    ckv("software reset: PE* down", top->par_irq, 0);
    wr(0x18, 0x04);
    top->chk_rd = 1; top->chk_bad = 1; top->eval(); clk();
    top->chk_rd = 0; top->chk_bad = 0; top->eval();
    top->rst = 1; clk();
    ckv("RESET*: PE* down", top->par_irq, 0);

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    delete top;
    return fails ? 1 : 0;
}
