/*
 * test_vmechip2.c - checks the LIBRARY: that mvmechips_vmechip2.h's calls
 * reach the verilated VMEchip2 as the header says (time, accesses, the
 * VMEbus as callbacks, the backplane's self-routing). The chip's behaviour
 * is tb/tb_mvme167_vmechip2's business. Prints the cost of a microsecond
 * of board time, measured.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "mvmechips_vmechip2.h"
#include <stdio.h>
#include <time.h>

static int fails, checks;
static void ck(const char *w, unsigned got, unsigned want) {
    checks++;
    if (got == want) printf("  ok   %s\n", w);
    else { printf("  FAIL %s: got %x want %x\n", w, got, want); fails++; }
}
static uint32_t last_addr; static int last_am, cycles;
static int vme(void *o, uint32_t a, int am, int size, int write, int iack, uint32_t *v) {
    (void)o; (void)size; (void)write; (void)iack;
    last_addr = a; last_am = am; cycles++;
    if (a >= 0x30000000u && a < 0x30010000u) { if (!write) *v = 0x11223344u >> ((4 - size) * 8); return 0; }
    return 1;                   /* nobody */
}
static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

int main(void) {
    MvmechipsVmechip2Ops ops = { 0, vme };
    MvmechipsVmechip2 *v = mvmechips_vmechip2_new(&ops, 1, 25000000);
    ck("GCSR revision/ID", mvmechips_vmechip2_read(v, 0x100, 4), 0x0110);
    ck("ROM0 after power-up", mvmechips_vmechip2_read(v, 0x30, 4), 0x00100000);
    ck("an LCSR byte write is refused", (unsigned)mvmechips_vmechip2_write(v, 0x30, 1, 0), 0xffffffffu);
    ck("a longword write is taken", (unsigned)mvmechips_vmechip2_write(v, 0x30, 4, 0), 0);
    mvmechips_vmechip2_write(v, 0x4c, 4, 0xe7);
    /* decoder 1: $3000xxxx, A32 $0D */
    mvmechips_vmechip2_write(v, 0x14, 4, 0x30003000);
    mvmechips_vmechip2_write(v, 0x28, 4, 0x0000000d);
    mvmechips_vmechip2_write(v, 0x2c, 4, 0xcc010000);
    {
        uint32_t val = 0;
        int n = mvmechips_vmechip2_master(v, 0x30000010, 4, 0, &val);
        ck("a master read: four bytes", (unsigned)n, 4);
        ck("... the data", val, 0x11223344);
        ck("... at the VMEbus address", last_addr, 0x30000010);
        ck("... AM $0D", (unsigned)last_am, 0x0d);
    }
    {
        uint32_t val = 0;
        double t0 = now();
        int n = mvmechips_vmechip2_master(v, 0x40000000, 4, 0, &val);
        ck("nothing decodes it: a TEA (the local bus time-out)", (unsigned)n, 0xffffffffu);
        printf("  (%.1f us of host time for the 8 us time-out)\n", (now() - t0) * 1e6);
    }
    /* the GCSR through our own short I/O decoder: board 0 group $CC */
    mvmechips_vmechip2_write(v, 0x2c, 4, 0xcc000900);
    {
        uint32_t val = 0; int c0 = cycles;
        int n = mvmechips_vmechip2_master(v, 0xffffcc00, 2, 0, &val);
        ck("our own GCSR over the VMEbus: two bytes", (unsigned)n, 2);
        ck("... revision and ID", val, 0x0110);
        ck("... the host's backplane not asked", (unsigned)(cycles - c0), 0);
    }
    /* our interrupter, acknowledged through the VMEbus */
    mvmechips_vmechip2_write(v, 0x48, 4, 0x04a70000);    /* IRQ4, vector $A7 */
    mvmechips_vmechip2_write(v, 0x6c, 4, 1u << 3);        /* EIRQ4 */
    mvmechips_vmechip2_write(v, 0x84, 4, 0x00005000);     /* VIRQ4 level 5 */
    mvmechips_vmechip2_write(v, 0x88, 4, 0x00800000);     /* MIEN */
    mvmechips_vmechip2_advance(v, 1000);
    ck("our own IRQ4 back as a local level 5", (unsigned)mvmechips_vmechip2_ipl(v), 5);
    {
        uint8_t vec = 0;
        ck("the acknowledge runs a VMEbus IACK", (unsigned)mvmechips_vmechip2_iack(v, 5, &vec), 0);
        ck("... answered by our own interrupter", vec, 0xa7);
    }
    mvmechips_vmechip2_advance(v, 1000);
    ck("released on acknowledge", (unsigned)mvmechips_vmechip2_ipl(v), 0);
    /* time */
    mvmechips_vmechip2_write(v, 0x50, 4, 100);
    mvmechips_vmechip2_write(v, 0x54, 4, 0);
    mvmechips_vmechip2_write(v, 0x60, 4, 0x7b000003);
    mvmechips_vmechip2_advance(v, 1050000);
    ck("1.05 ms: ten overflows of a 100 us timer", (mvmechips_vmechip2_read(v, 0x60, 4) >> 4) & 15, 10);
    {
        double t0 = now();
        mvmechips_vmechip2_advance(v, 10000000);
        double dt = now() - t0;
        printf("  cost: %.0f ns of host time per microsecond of board time (%.1f%% of a core)\n",
               dt * 1e9 / 10000, dt * 1e9 / 10000 / 10);
    }
    printf("test_vmechip2: %d checks, %d failed\n", checks, fails);
    mvmechips_vmechip2_free(v);
    return fails ? 1 : 0;
}
