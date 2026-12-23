/*
 * test_memc040.c - checks the LIBRARY: that mvmechips_memc040.h's calls
 * reach the verilated MEMC040 as the header says. The chip's behaviour is
 * tb/tb_mvme167_memc040's business.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "mvmechips_memc040.h"
#include <stdio.h>

static int fails, checks;
static void ck(const char *w, unsigned got, unsigned want) {
    checks++;
    if (got == want) printf("  ok   %s\n", w);
    else { printf("  FAIL %s: got %x want %x\n", w, got, want); fails++; }
}

int main(void) {
    MvmechipsMemc040 *p = mvmechips_memc040_new(2);
    MvmechipsMemc040State s;
    ck("chip ID as a byte", mvmechips_memc040_read(p, 0x00, 1), 0x80);
    ck("chip ID as a longword: D31-24", mvmechips_memc040_read(p, 0x00, 4), 0x80000000u);
    ck("16MB, FASTREAD, EXTPEN, WPB* 0", mvmechips_memc040_read(p, 0x08, 1), 0x32);
    mvmechips_memc040_write(p, 0x14, 1, 0x01);
    mvmechips_memc040_write(p, 0x18, 1, 0x01);
    mvmechips_memc040_state(p, &s);
    ck("state: RAMEN", s.ram_en, 1);
    ck("state: base $01000000", s.base, 0x01000000u);
    ck("state: 16MB", s.size, 16u << 20);
    mvmechips_memc040_straps(p, 3, 1, 1, 1);
    mvmechips_memc040_state(p, &s);
    ck("straps: 32MB", s.size, 32u << 20);
    mvmechips_memc040_reset(p, 0);
    mvmechips_memc040_state(p, &s);
    ck("RESET*: RAMEN clear", s.ram_en, 0);
    ck("bus clock $10", s.bck, 0x10);
    printf("test_memc040: %d checks, %d failed\n", checks, fails);
    mvmechips_memc040_free(p);
    return fails ? 1 : 0;
}
