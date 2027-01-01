// tb_mvme167_parmem.cpp - the parity bits of the MVME166/167/187 DRAM, as
// MVME187PG/D3 chapter 4 (the MEMC040's WWP bit, p. 4-9) leaves them.
//
//     make check-mvme167_parmem
//
// The manual says one thing about them: while WWP is set the MEMMUX
// "should present wrong parity to the DRAM, to test the parity
// generation/checking circuits". So the model is: a byte written with WWP
// holds wrong parity until a write without it. The slot count is this
// model's own limit (a gap, reported by `lost`).
//
// SPDX-License-Identifier: GPL-2.0-or-later
#include "Vmvme167_parmem.h"
#include "verilated.h"
#include <cstdint>
#include <cstdio>

static Vmvme167_parmem *top;
static int fails, checks;

static void ckv(const char *w, unsigned got, unsigned want) {
    checks++;
    if (got == want) printf("  ok   %s\n", w);
    else { printf("  FAIL %s: got %x want %x\n", w, got, want); fails++; }
}
static void clk() {
    top->clk = 0; top->eval();
    top->clk = 1; top->eval();
    top->wr = 0; top->rst = 0;
    top->eval();
}
// An access of n bytes at addr is one access per longword it touches, as
// the machine makes it (mv167_machine.sv B_PAR): lw, and the lanes be.
// a write, with WWP as given
static void wr(uint32_t addr, unsigned n, int wwp) {
    unsigned done = 0;
    while (done < n) {
        uint32_t a = addr + done;
        unsigned be = 0, c = 0;
        for (unsigned j = a & 3; j < 4 && done + c < n; j++, c++) be |= 1u << j;
        top->lw = a >> 2; top->be = be; top->wwp = wwp; top->wr = 1; top->eval(); clk();
        done += c;
    }
}
// the parity of n bytes at addr, as a read sees it: bit k is byte addr+k
static unsigned rd(uint32_t addr, unsigned n) {
    unsigned done = 0, r = 0;
    while (done < n) {
        uint32_t a = addr + done;
        unsigned be = 0, c = 0;
        for (unsigned j = a & 3; j < 4 && done + c < n; j++, c++) be |= 1u << j;
        top->lw = a >> 2; top->be = be; top->wr = 0; top->eval();
        r |= (unsigned)(top->bad >> (a & 3)) << done;
        done += c;
    }
    return r & ((1u << n) - 1);
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    top = new Vmvme167_parmem;
    top->rst = 1; clk();

    printf("good parity everywhere after reset\n");
    ckv("a byte", rd(0x1000, 1), 0);
    ckv("a longword", rd(0x1000, 4), 0);
    ckv("any", top->any, 0);

    printf("a byte written with WWP\n");
    wr(0x1001, 1, 1);
    ckv("that byte is bad", rd(0x1001, 1), 1);
    ckv("any", top->any, 1);
    ckv("the byte before is good", rd(0x1000, 1), 0);
    ckv("the byte after is good", rd(0x1002, 1), 0);
    ckv("a longword read at $1000 sees byte 1: bit 1", rd(0x1000, 4), 2);
    ckv("a word read at $1000: bit 1", rd(0x1000, 2), 2);
    ckv("a word read at $1002: none", rd(0x1002, 2), 0);
    ckv("a read at $1001 of 2 bytes: bit 0", rd(0x1001, 2), 1);
    ckv("a read at $0FFF of 3 bytes crossing a longword: bit 2", rd(0x0fff, 3), 4);
    ckv("a read at $0FFF of 2 bytes: none (the lanes limit it)", rd(0x0fff, 2), 0);
    ckv("a longword read at $0FFE spanning two: bits 3", rd(0x0ffe, 4), 8);

    printf("a write without WWP stores good parity\n");
    wr(0x1001, 1, 0);
    ckv("the byte is good again", rd(0x1001, 1), 0);
    ckv("any", top->any, 0);

    printf("a longword written with WWP\n");
    wr(0x2000, 4, 1);
    ckv("all four bytes are bad", rd(0x2000, 4), 0xf);
    wr(0x2002, 1, 0);
    ckv("a byte write without WWP clears its byte only", rd(0x2000, 4), 0xb);
    wr(0x2000, 2, 0);
    ckv("a word write clears two", rd(0x2000, 4), 0x8);
    ckv("any while one remains", top->any, 1);
    wr(0x2003, 1, 0);
    ckv("the last one", rd(0x2000, 4), 0);
    ckv("any", top->any, 0);

    printf("poisoning the same bytes again after a clear\n");
    wr(0x1001, 1, 1);
    ckv("bad again", rd(0x1001, 1), 1);
    wr(0x1001, 1, 0);
    ckv("good again", rd(0x1001, 1), 0);

    printf("a write that crosses a longword\n");
    wr(0x7ffe, 4, 1);
    ckv("all four bytes bad, in two longwords", rd(0x7ffe, 4), 0xf);
    ckv("the byte before is good", rd(0x7ffd, 1), 0);
    ckv("the byte after is good", rd(0x8002, 1), 0);
    wr(0x7fff, 2, 0);
    ckv("a word write across the boundary clears its two", rd(0x7ffe, 4), 0x9);
    wr(0x7ffe, 4, 0);
    ckv("clear", rd(0x7ffe, 4), 0);
    ckv("any", top->any, 0);

    printf("a write with no byte enabled marks nothing\n");
    top->lw = 0x9000 >> 2; top->be = 0; top->wwp = 1; top->wr = 1; top->eval(); clk();
    ckv("any", top->any, 0);
    ckv("no slot lost", top->lost, 0);

    printf("the port itself: bad only where the lanes are enabled\n");
    wr(0x1001, 1, 1);
    top->lw = 0x1000 >> 2; top->wr = 0;
    top->be = 0xd; top->eval();
    ckv("lanes 0, 2, 3 of a longword whose byte 1 is bad", top->bad, 0);
    top->be = 0x2; top->eval();
    ckv("lane 1", top->bad, 2);
    top->be = 0xf; top->eval();
    ckv("all lanes", top->bad, 2);
    wr(0x1001, 1, 0);

    printf("a bad byte in the second slot only\n");
    wr(0xa000, 1, 1); wr(0xa010, 1, 1);
    wr(0xa000, 1, 0);
    ckv("any", top->any, 1);
    ckv("the second slot's byte is still bad", rd(0xa010, 1), 1);
    wr(0xa010, 1, 0);
    ckv("any", top->any, 0);

    printf("a read does not change anything\n");
    wr(0x3000, 1, 1);
    rd(0x3000, 1); clk(); clk();
    ckv("still bad", rd(0x3000, 1), 1);

    printf("a read of good bytes while WWP is high marks nothing\n");
    top->wwp = 1;
    rd(0x6000, 4); clk(); clk();
    ckv("still good", rd(0x6000, 4), 0);
    top->wwp = 0;

    printf("a write with WWP over a bad byte keeps it bad, in one slot\n");
    wr(0x3000, 1, 1); wr(0x3000, 1, 1);
    wr(0x3000, 1, 0);
    ckv("one write without WWP clears it", rd(0x3000, 1), 0);
    ckv("any", top->any, 0);

    printf("high addresses (a 64 MB mezzanine: A25)\n");
    wr(0x3ffffff, 1, 1);
    ckv("$3FFFFFF bad", rd(0x3ffffff, 1), 1);
    ckv("$1FFFFFF is not its alias", rd(0x1ffffff, 1), 0);
    wr(0x3ffffff, 1, 0);
    wr(0x8000010, 1, 1);
    ckv("$8000010 bad (the top address bit counts)", rd(0x8000010, 1), 1);
    ckv("$0000010 is not its alias", rd(0x0000010, 1), 0);
    wr(0x8000010, 1, 0);

    printf("bytes of one longword share a slot; four slots; the fifth longword takes the oldest one's\n");
    wr(0x4000, 1, 1); wr(0x4001, 1, 1); wr(0x4003, 1, 1);
    wr(0x4010, 4, 1);
    wr(0x4020, 2, 1);
    wr(0x4030, 1, 1);
    ckv("three bytes of one longword, one slot", rd(0x4000, 4), 0xb);
    ckv("a whole longword", rd(0x4010, 4), 0xf);
    ckv("a word", rd(0x4020, 4), 0x3);
    ckv("a byte", rd(0x4030, 4), 0x1);
    ckv("lost still clear: four longwords fit", top->lost, 0);
    wr(0x4002, 1, 1);
    ckv("the fourth byte of the first longword needs no new slot", rd(0x4000, 4), 0xf);
    ckv("lost still clear", top->lost, 0);
    wr(0x5000, 1, 1);
    ckv("a fifth longword: a byte forgotten", top->lost, 1);
    ckv("the fifth is kept", rd(0x5000, 1), 1);
    ckv("the oldest (the first longword) is the one forgotten", rd(0x4000, 4), 0);
    ckv("the second is kept", rd(0x4010, 4), 0xf);
    ckv("the third is kept", rd(0x4020, 4), 0x3);
    ckv("the fourth is kept", rd(0x4030, 4), 0x1);
    wr(0x5010, 1, 1);
    ckv("a sixth takes the next oldest's place: the second is forgotten", rd(0x4010, 4), 0);
    ckv("...and the sixth is kept", rd(0x5010, 1), 1);
    ckv("the third is still kept", rd(0x4020, 4), 0x3);
    wr(0x5000, 1, 0);
    ckv("clearing a longword frees its slot", rd(0x5000, 4), 0);
    wr(0x5020, 1, 1);
    ckv("a free slot is taken before anyone is forgotten: the seventh is kept", rd(0x5020, 1), 1);
    ckv("...and the third is still kept", rd(0x4020, 4), 0x3);
    ckv("...and the fourth", rd(0x4030, 4), 0x1);
    ckv("lost stays set through writes that forget nothing", top->lost, 1);
    wr(0x5030, 1, 1);
    ckv("an eighth finds none free: the third goes (after the second)", rd(0x4020, 4), 0);
    ckv("...the eighth is kept", rd(0x5030, 1), 1);
    ckv("...and the fourth is still kept", rd(0x4030, 4), 0x1);
    wr(0x4030, 1, 0); wr(0x5010, 1, 0); wr(0x5020, 1, 0); wr(0x5030, 1, 0);
    ckv("all cleared", top->any, 0);

    wr(0x4010, 1, 1); wr(0x5000, 1, 1);
    printf("reset\n");
    top->rst = 1; clk();
    ckv("every byte good", rd(0x4010, 4) | rd(0x5000, 1) | rd(0x4020, 4) | rd(0x4030, 1), 0);
    ckv("any", top->any, 0);
    ckv("lost clear", top->lost, 0);

    printf("reset puts the eviction order back at the first slot\n");
    wr(0x6000, 1, 1); wr(0x6010, 1, 1); wr(0x6020, 1, 1); wr(0x6030, 1, 1);
    wr(0x6040, 1, 1);
    ckv("the first is forgotten by the fifth", rd(0x6000, 1), 0);
    ckv("the second is kept", rd(0x6010, 1), 1);

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    delete top;
    return fails ? 1 : 0;
}
