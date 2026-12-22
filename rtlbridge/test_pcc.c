/*
 * test_pcc.c - checks the LIBRARY: that mvmechips_pcc.h's calls reach the
 * verilated PCC the way the header says (time, accesses, interrupts, the
 * DMA callbacks). The chip's behaviour is tb/tb_mvme147_pcc's business.
 * Prints the cost of a tick, measured.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "mvmechips_pcc.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static int fails, checks;
static void ck(const char *w, unsigned got, unsigned want) {
    checks++;
    if (got == want) printf("  ok   %s\n", w);
    else { printf("  FAIL %s: got %x want %x\n", w, got, want); fails++; }
}

static unsigned char mem[0x1000];
static unsigned char sbic[64];
static int sbic_n, sbic_pos;
static int mem_read(void *o, uint32_t a, int size, int fc, uint32_t *v, int *port) {
    (void)o; (void)fc;
    uint32_t x = 0;
    for (int i = 0; i < size; i++) x = x << 8 | mem[(a + i) & 0xfff];
    *v = x; *port = 0;
    return 0;
}
static int mem_write(void *o, uint32_t a, int size, int fc, uint32_t v, int *port) {
    (void)o; (void)fc;
    for (int i = 0; i < size; i++) mem[(a + i) & 0xfff] = v >> (8 * (size - 1 - i));
    *port = 0;
    return 0;
}
static int drq(void *o) { (void)o; return sbic_pos < sbic_n; }
static uint8_t sread(void *o) { (void)o; return sbic[sbic_pos++]; }

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

int main(void) {
    MvmechipsPccDmaOps ops = { 0, mem_read, mem_write, drq, sread, 0 };
    MvmechipsPcc *p = mvmechips_pcc_new(&ops);

    ck("a 16-bit write and read", (mvmechips_pcc_write(p, 0x10, 2, 0xfff0),
                                   mvmechips_pcc_read(p, 0x10, 2)), 0xfff0);
    ck("a 32-bit read of the timer longword", mvmechips_pcc_read(p, 0x10, 4), 0xfff0fff0);
    ck("PuReset after the power-up reset", mvmechips_pcc_read(p, 0x29, 1), 0x02);

    /* time: 16 ticks of 6.25 us = 100 us to a roll-over */
    mvmechips_pcc_write(p, 0x2d, 1, 0x40);
    mvmechips_pcc_write(p, 0x27, 1, 0x10);
    mvmechips_pcc_write(p, 0x18, 1, 0x0c);
    mvmechips_pcc_write(p, 0x19, 1, 0x03);
    ck("ns_to_event: 16 ticks", (unsigned)mvmechips_pcc_ns_to_event(p, 1000000), 16 * 6250);
    mvmechips_pcc_advance(p, 15 * 6250);
    ck("15 ticks: no interrupt", mvmechips_pcc_ipl(p), 0);
    mvmechips_pcc_advance(p, 6250);
    ck("the 16th: level 4", mvmechips_pcc_ipl(p), 4);
    uint8_t vec = 0;
    ck("acknowledged by the PCC", mvmechips_pcc_iack(p, 4, &vec), MVMECHIPS_PCC_IACK_VECTOR);
    ck("vector $48", vec, 0x48);
    ck("partial ticks accumulate", (mvmechips_pcc_advance(p, 3000), mvmechips_pcc_advance(p, 3250),
                                    mvmechips_pcc_read(p, 0x12, 2)), 0xfff1);
    mvmechips_pcc_write(p, 0x18, 1, 0x80);

    /* a VMEchip request passes through */
    MvmechipsPccInputs in;
    memset(&in, 0, sizeof in);
    in.lpt_ack_n = 0; in.lpt_fault_n = 1; in.stat12 = 1;
    in.vme_lirq = 1 << 2;
    mvmechips_pcc_set_inputs(p, &in);
    ck("VMEchip level 3 reaches the IPL", mvmechips_pcc_ipl(p), 3);
    ck("and its acknowledge is passed on", mvmechips_pcc_iack(p, 3, &vec), MVMECHIPS_PCC_IACK_PASS);
    in.vme_lirq = 0;
    in.scc_int = 1;
    mvmechips_pcc_set_inputs(p, &in);
    mvmechips_pcc_write(p, 0x26, 1, 0x0d);
    ck("a serial interrupt is seen after set_inputs", mvmechips_pcc_read(p, 0x26, 1), 0x8d);
    ck("and the Z8530 answers", mvmechips_pcc_iack(p, 5, &vec), MVMECHIPS_PCC_IACK_SCC);
    in.scc_int = 0;
    mvmechips_pcc_set_inputs(p, &in);
    mvmechips_pcc_write(p, 0x26, 1, 0x00);

    /* DMA from the WD33C93 through the callbacks */
    for (int i = 0; i < 9; i++) sbic[i] = 0x60 + i;
    sbic_n = 9; sbic_pos = 0;
    mvmechips_pcc_write(p, 0x04, 4, 0x103);
    mvmechips_pcc_write(p, 0x08, 4, 0x01000009);
    mvmechips_pcc_write(p, 0x21, 1, 0x01);
    ck("DMA done inside the enabling write", mvmechips_pcc_read(p, 0x21, 1), 0x81);
    int ok = 1;
    for (int i = 0; i < 9; i++) ok &= mem[0x103 + i] == 0x60 + i;
    ck("the bytes in memory", ok, 1);
    mvmechips_pcc_write(p, 0x21, 1, 0x00);
    /* starved: the channel waits for DRQ */
    sbic_n = 0; sbic_pos = 0;
    mvmechips_pcc_write(p, 0x04, 4, 0x200);
    mvmechips_pcc_write(p, 0x08, 4, 0x01000004);
    mvmechips_pcc_write(p, 0x21, 1, 0x01);
    ck("no DRQ: still running", mvmechips_pcc_dma_active(p), 1);
    sbic[0] = 1; sbic[1] = 2; sbic[2] = 3; sbic[3] = 4; sbic_n = 4;
    mvmechips_pcc_dma_run(p, 1000);
    ck("DRQ, then dma_run: done", mvmechips_pcc_dma_active(p), 0);
    ck("the longword", mem[0x200] << 24 | mem[0x201] << 16 | mem[0x202] << 8 | mem[0x203], 0x01020304);
    mvmechips_pcc_write(p, 0x21, 1, 0x00);

    /* printer strobe in time */
    mvmechips_pcc_lpt_write(p, 0x41);
    MvmechipsPccOutputs out;
    mvmechips_pcc_advance(p, 2500);
    mvmechips_pcc_get_outputs(p, &out);
    ck("printer data", out.lpt_data, 0x41);
    ck("strobe after 2 us", out.lpt_strobe, 1);
    mvmechips_pcc_advance(p, 2000);
    mvmechips_pcc_get_outputs(p, &out);
    ck("strobe over after 4 us", out.lpt_strobe, 0);

    /* cost: a second of board time with a timer running */
    mvmechips_pcc_write(p, 0x19, 1, 0x00);
    mvmechips_pcc_write(p, 0x10, 2, 0x10000 - 1600);
    mvmechips_pcc_write(p, 0x19, 1, 0x03);
    double t0 = now();
    uint64_t k0 = mvmechips_pcc_ticks(p);
    mvmechips_pcc_advance(p, 1000000000ull);
    double dt = now() - t0;
    uint64_t k = mvmechips_pcc_ticks(p) - k0;
    ck("a second is 160000 ticks", (unsigned)k, 160000);
    printf("  cost: %.0f ns per tick, %.1f ms per second of board time (%.1f%% of a core)\n",
           dt * 1e9 / k, dt * 1e3, dt * 100);

    mvmechips_pcc_free(p);
    printf("test_pcc: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
