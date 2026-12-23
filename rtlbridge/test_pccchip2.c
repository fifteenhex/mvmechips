/*
 * test_pccchip2.c - checks the LIBRARY: that mvmechips_pccchip2.h's calls
 * reach the verilated PCCchip2 as the header says (time, accesses, PIACK,
 * interrupts). The chip's behaviour is tb/tb_mvme167_pccchip2's business.
 * Prints the cost of a microsecond of board time, measured.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "mvmechips_pccchip2.h"
#include <stdio.h>
#include <time.h>

static int fails, checks;
static void ck(const char *w, unsigned got, unsigned want) {
    checks++;
    if (got == want) printf("  ok   %s\n", w);
    else { printf("  FAIL %s: got %x want %x\n", w, got, want); fails++; }
}
static int scc_posted = 0;
static uint8_t last_addr;
static int scc_iack(void *o, uint8_t addr, uint8_t *vec) {
    (void)o; last_addr = addr;
    if (!scc_posted) return -1;
    *vec = 0x5e;
    return 0;
}
static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

int main(void) {
    MvmechipsPccchip2Ops ops = { 0, scc_iack };
    MvmechipsPccchip2 *p = mvmechips_pccchip2_new(&ops, 25000000);
    ck("chip ID", mvmechips_pccchip2_read(p, 0x00, 1), 0x20);
    ck("ID and revision as a word", mvmechips_pccchip2_read(p, 0x00, 2), 0x2000);
    ck("the page repeats every 64 bytes", mvmechips_pccchip2_read(p, 0x40, 1), 0x20);
    mvmechips_pccchip2_write(p, 0x15, 1, 0xe7);
    mvmechips_pccchip2_write(p, 0x03, 1, 0x50);
    mvmechips_pccchip2_write(p, 0x02, 1, 0x06);
    /* a 100 us tick */
    mvmechips_pccchip2_write(p, 0x04, 4, 100);
    mvmechips_pccchip2_write(p, 0x08, 4, 0);
    mvmechips_pccchip2_write(p, 0x1b, 1, 0x16);
    mvmechips_pccchip2_write(p, 0x17, 1, 0x03);
    mvmechips_pccchip2_advance(p, 50000);
    ck("50 us: no interrupt yet", mvmechips_pccchip2_ipl(p), 0);
    mvmechips_pccchip2_advance(p, 70000);
    ck("120 us: timer 1 at level 6", mvmechips_pccchip2_ipl(p), 6);
    {
        uint8_t v = 0;
        ck("acknowledged by the PCCchip2", mvmechips_pccchip2_iack(p, 6, &v), MVMECHIPS_PCCCHIP2_IACK_VECTOR);
        ck("... vector $59", v, 0x59);
    }
    mvmechips_pccchip2_write(p, 0x1b, 1, 0x1e);
    ck("cleared", mvmechips_pccchip2_ipl(p), 0);
    ck("PIACK with nothing posted: a time-out", (unsigned)mvmechips_pccchip2_read_piack(p, 0x25), 0xffffffffu);
    ck("... A7-A0 $02", last_addr, 0x02);
    scc_posted = 1;
    ck("PIACK: the CD2401's vector", (unsigned)mvmechips_pccchip2_read_piack(p, 0x27), 0x5e);
    ck("... A7-A0 $03", last_addr, 0x03);
    {
        MvmechipsPccchip2Inputs in = { 0 };
        in.prack_n = 1; in.prfault_n = 1; in.scc_irq = 2;
        mvmechips_pccchip2_set_inputs(p, &in);
        mvmechips_pccchip2_write(p, 0x1e, 1, 0x15);
        uint8_t v = 0;
        ck("SCC transmit, AVEC 0: the CD2401's", mvmechips_pccchip2_iack(p, 5, &v), MVMECHIPS_PCCCHIP2_IACK_SCC);
        ck("... with A7-A0 $02", v, 0x02);
        ck("another level: passed", mvmechips_pccchip2_iack(p, 4, &v), MVMECHIPS_PCCCHIP2_IACK_PASS);
    }
    {
        double t0 = now();
        mvmechips_pccchip2_advance(p, 10000000);    /* 10 ms of board time */
        double dt = now() - t0;
        printf("  cost: %.0f ns of host time per microsecond of board time (%.1f%% of a core)\n",
               dt * 1e9 / 10000, dt * 1e9 / 10000 / 10);
    }
    printf("test_pccchip2: %d checks, %d failed\n", checks, fails);
    mvmechips_pccchip2_free(p);
    return fails ? 1 : 0;
}
