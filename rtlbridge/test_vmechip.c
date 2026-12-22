/*
 * test_vmechip.c - checks the LIBRARY: that mvmechips_vmechip.h's calls
 * reach the verilated VMEchip the way the header says (registers, master
 * cycles through the callback with the chip's AM and size, the arbiter in
 * the shim, IACK routing, slave cycles). The chip's behaviour is
 * tb/tb_mvme147_vmechip's business. Prints the cost of a master cycle.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "mvmechips_vmechip.h"
#include <stdio.h>
#include <time.h>

static int fails, checks;
static void ck(const char *w, unsigned got, unsigned want) {
    checks++;
    if (got == want) printf("  ok   %s\n", w);
    else { printf("  FAIL %s: got %x want %x\n", w, got, want); fails++; }
}

static unsigned last_addr, last_am, last_size, last_iack, last_write, last_val;
static int berr;
static int cycle(void *o, uint32_t a, int am, int size, int write, int iack, uint32_t *val) {
    (void)o;
    last_addr = a; last_am = am; last_size = size; last_iack = iack; last_write = write;
    if (berr) return -1;
    if (write) last_val = *val;
    else *val = iack ? 0xc4 : 0xa1b2c3d4u >> (8 * (4 - size));
    return 0;
}
static unsigned char dram[0x100];
static int dread(void *o, uint32_t off, int size, uint32_t *v) {
    (void)o; uint32_t x = 0;
    for (int i = 0; i < size; i++) x = x << 8 | dram[(off + i) & 0xff];
    *v = x; return 0;
}
static int dwrite(void *o, uint32_t off, int size, uint32_t v) {
    (void)o;
    for (int i = 0; i < size; i++) dram[(off + i) & 0xff] = v >> (8 * (size - 1 - i));
    return 0;
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

int main(void) {
    MvmechipsVmechipOps ops = { 0, cycle, dread, dwrite };
    for (int scon = 0; scon < 2; scon++) {
        printf("scon %d\n", scon);
        MvmechipsVmechip *v = mvmechips_vmechip_new(&ops, 24, scon);
        ck("$01 after reset", mvmechips_vmechip_read(v, 0x01), 0xf4 | scon);
        ck("an even address is not answered", (unsigned)mvmechips_vmechip_read(v, 0x00), 0xffffffffu);
        mvmechips_vmechip_write(v, 0x01, 0x00);
        uint32_t val = 0;
        int n = mvmechips_vmechip_master(v, 0x10000000, 5, 4, 0, &val);
        ck("a longword read: four bytes", n, 4);
        ck("the slave's data", val, 0xa1b2c3d4);
        ck("A32 supervisor data", last_am, 0x0d);
        ck("the bus was obtained (DHB)", mvmechips_vmechip_read(v, 0x03) & 0x40, 0x40);
        val = 0x5566;
        n = mvmechips_vmechip_master(v, 0xf0c00002, 1, 2, 1, &val);
        ck("A24 window: a word written", n, 2);
        ck("  as A24 user data", last_am, 0x39);
        ck("  at $C00002", last_addr, 0xc00002);
        ck("  with the data", last_val, 0x5566);
        val = 0;
        n = mvmechips_vmechip_master(v, 0xf1000000, 5, 4, 0, &val);
        ck("above $F0000000: D16, two bytes first", n, 2);
        ck("  the high half", val, 0xa1b2);
        berr = 1;
        ck("BERR*: -1", (unsigned)mvmechips_vmechip_master(v, 0x10000000, 5, 4, 0, &val), 0xffffffffu);
        ck("  VBERR in the status", mvmechips_vmechip_read(v, 0x19), 0xf4);
        berr = 0;
        /* the handler: IRQ5 from the bus */
        MvmechipsVmechipInputs in = { 1 << 4, 0, 0, 0, 0x1d };
        mvmechips_vmechip_set_inputs(v, &in);
        ck("masked", mvmechips_vmechip_lirq(v), 0);
        mvmechips_vmechip_write(v, 0x0f, 0x20);
        ck("IEN5: level 5", mvmechips_vmechip_lirq(v), 0x10);
        uint8_t vec = 0;
        ck("the IACK runs on the bus", mvmechips_vmechip_iack(v, 5, &vec), 0);
        ck("  an IACK cycle", last_iack, 1);
        ck("  the slave's vector", vec, 0xc4);
        in.irq_in = 0;
        mvmechips_vmechip_set_inputs(v, &in);
        /* our own interrupter, acknowledged by ourselves */
        mvmechips_vmechip_write(v, 0x17, 0xb4);
        mvmechips_vmechip_write(v, 0x15, 4);
        MvmechipsVmechipOutputs o;
        mvmechips_vmechip_get_outputs(v, &o);
        ck("IRQ4* out", o.irq_out, 0x08);
        last_iack = 0;
        ck("peek at 4: not a utility interrupt", mvmechips_vmechip_iack_peek(v, 4, &vec), 0);
        mvmechips_vmechip_write(v, 0x11, 0x08); mvmechips_vmechip_write(v, 0x13, 0x60);
        ck("IACK 4 is routed to the chip's own interrupter", mvmechips_vmechip_iack(v, 4, &vec), 0);
        ck("  not to the host", last_iack, 0);
        ck("  the status/ID", vec, 0xb4);
        ck("  released", mvmechips_vmechip_read(v, 0x15), 0xf8);
        ck("IACKEN: peek at 3 says the chip answers", mvmechips_vmechip_iack_peek(v, 3, &vec), 1);
        ck("  with UVB | 3", vec, 0x63);
        ck("  and the peek changed nothing", mvmechips_vmechip_lirq(v), 0x04);
        ck("the acknowledge itself", (mvmechips_vmechip_iack(v, 3, &vec), vec), 0x63);
        ck("  clears it", mvmechips_vmechip_lirq(v), 0);
        mvmechips_vmechip_write(v, 0x11, 0x00);
        /* the slave: DRAM at $01000000 (RBA $1D, 16 MB) */
        mvmechips_vmechip_write(v, 0x07, 0x80);
        mvmechips_vmechip_write(v, 0x0b, 0xfb);
        val = 0x12345678;
        ck("a VMEbus write to our DRAM", mvmechips_vmechip_slave(v, 0x01000010, 0x0d, 4, 1, &val), 0);
        ck("  landed at offset $10", dram[0x10] << 24 | dram[0x11] << 16 | dram[0x12] << 8 | dram[0x13], 0x12345678);
        val = 0;
        ck("and read back", (mvmechips_vmechip_slave(v, 0x01000010, 0x0d, 4, 0, &val), val), 0x12345678);
        ck("outside: no answer", mvmechips_vmechip_slave(v, 0x03000000, 0x0d, 4, 0, &val), 1);
        mvmechips_vmechip_free(v);
    }

    /* cost of a master cycle */
    MvmechipsVmechip *v = mvmechips_vmechip_new(&ops, 24, 1);
    uint32_t val;
    uint64_t c0 = mvmechips_vmechip_clocks(v);
    double t0 = now();
    for (int i = 0; i < 100000; i++) mvmechips_vmechip_master(v, 0x10000000, 5, 4, 0, &val);
    double dt = now() - t0;
    printf("  cost: %.0f ns per master cycle (%.1f clocks), %.0f ns per clock\n",
           dt * 1e9 / 100000, (double)(mvmechips_vmechip_clocks(v) - c0) / 100000,
           dt * 1e9 / (mvmechips_vmechip_clocks(v) - c0));
    mvmechips_vmechip_free(v);
    printf("test_vmechip: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
