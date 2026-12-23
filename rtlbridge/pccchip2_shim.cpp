/*
 * pccchip2_shim.cpp - mvmechips_pccchip2.h over the verilated PCCchip2.
 *
 * Plumbing only; the chip is rtl/mvme167/mvme167_pccchip2.sv.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "mvmechips_pccchip2.h"
#include "Vmvme167_pccchip2.h"
#include "verilated.h"

struct MvmechipsPccchip2 {
    Vmvme167_pccchip2 *m;
    MvmechipsPccchip2Ops ops;
    MvmechipsPccchip2Inputs in;
    uint64_t now, next;         /* ns: board time, and the next BCLK */
    double bclk_ns;
    uint64_t bclks;
};

static void apply(MvmechipsPccchip2 *p) {
    Vmvme167_pccchip2 *m = p->m;
    m->scc_irq = p->in.scc_irq & 7; m->lan_int = p->in.lan_int & 1;
    m->scsi_irq_n = !p->in.scsi_irq; m->gpio_in = p->in.gpio_in & 1;
    m->prack_n = p->in.prack_n & 1; m->prfault_n = p->in.prfault_n & 1;
    m->prsel = p->in.prsel & 1; m->prpe = p->in.prpe & 1; m->prbsy = p->in.prbsy & 1;
    m->pd_in = p->in.pd_in; m->eipl_in = p->in.eipl_in & 7;
}
static void step(MvmechipsPccchip2 *p, bool bclk) {
    Vmvme167_pccchip2 *m = p->m;
    apply(p);
    m->bclk = bclk;
    m->clk = 0; m->eval();
    m->clk = 1; m->eval();
    m->bclk = 0;
    m->cs = 0; m->we = 0; m->por = 0; m->lrst = 0; m->iack = 0;
    m->lan_berr = 0; m->scc_tea = 0; m->lan_tea = 0; m->scsi_tea = 0;
    m->eval();
    if (bclk) p->bclks++;
}
static void access(MvmechipsPccchip2 *p, uint32_t off, int size, bool w, uint32_t v) {
    Vmvme167_pccchip2 *m = p->m;
    off &= 0x3f;
    unsigned o = off & 3;
    if (size > 4 - (int)o) size = 4 - (int)o;
    unsigned be = 0;
    for (int i = 0; i < size; i++) be |= 8u >> (o + i);
    m->cs = 1; m->we = w; m->addr = off >> 2; m->be = be;
    m->din = (uint32_t)((uint64_t)v << ((4 - o - size) * 8));
}

extern "C" {

MvmechipsPccchip2 *mvmechips_pccchip2_new(const MvmechipsPccchip2Ops *ops, uint32_t bclk_hz) {
    MvmechipsPccchip2 *p = new MvmechipsPccchip2();
    p->m = new Vmvme167_pccchip2;
    if (ops) p->ops = *ops;
    p->bclk_ns = 1e9 / (bclk_hz ? bclk_hz : 25000000u);
    /* no printer: ACK* and FAULT* high */
    p->in.prack_n = 1; p->in.prfault_n = 1; p->in.pd_in = 0xffff;
    mvmechips_pccchip2_reset(p, 1);
    p->next = (uint64_t)p->bclk_ns;
    return p;
}
void mvmechips_pccchip2_free(MvmechipsPccchip2 *p) { delete p->m; delete p; }

void mvmechips_pccchip2_reset(MvmechipsPccchip2 *p, int power_up) {
    p->m->lrst = 1; p->m->por = power_up ? 1 : 0;
    step(p, false);
}

void mvmechips_pccchip2_advance(MvmechipsPccchip2 *p, uint64_t ns) {
    Vmvme167_pccchip2 *m = p->m;
    uint64_t end = p->now + ns;
    apply(p);
    m->bclk = 1;
    while (p->next <= end) {
        m->clk = 0; m->eval();
        m->clk = 1; m->eval();
        p->bclks++;
        p->next = (uint64_t)((double)(p->bclks + 1) * p->bclk_ns);
    }
    m->bclk = 0; m->eval();
    p->now = end;
}

uint32_t mvmechips_pccchip2_read(MvmechipsPccchip2 *p, uint32_t off, int size) {
    access(p, off, size, false, 0);
    apply(p);
    p->m->eval();
    unsigned o = off & 3;
    if (size > 4 - (int)o) size = 4 - (int)o;
    uint32_t v = (uint32_t)(p->m->dout >> ((4 - o - size) * 8));
    if (size < 4) v &= (1u << (size * 8)) - 1;
    step(p, false);
    return v;
}
int mvmechips_pccchip2_read_piack(MvmechipsPccchip2 *p, uint32_t off) {
    access(p, off, 1, false, 0);
    apply(p);
    p->m->eval();
    int r = -1;
    if (p->m->piack) {
        uint8_t v = 0;
        if (p->ops.scc_iack && p->ops.scc_iack(p->ops.opaque, p->m->piack_addr, &v) == 0) {
            p->m->piack_vec = v; p->m->eval();
            r = (p->m->dout >> ((3 - (off & 3)) * 8)) & 0xff;
        }
    }
    step(p, false);
    return r;
}
void mvmechips_pccchip2_write(MvmechipsPccchip2 *p, uint32_t off, int size, uint32_t val) {
    access(p, off, size, true, val);
    step(p, false);
}

int mvmechips_pccchip2_ipl(MvmechipsPccchip2 *p) { apply(p); p->m->eval(); return p->m->ipl; }
int mvmechips_pccchip2_iack(MvmechipsPccchip2 *p, int level, uint8_t *vector) {
    Vmvme167_pccchip2 *m = p->m;
    apply(p);
    m->iack = 1; m->iack_lvl = level & 7; m->eval();
    int r = MVMECHIPS_PCCCHIP2_IACK_PASS;
    if (m->iack_vec_oe) { r = MVMECHIPS_PCCCHIP2_IACK_VECTOR; if (vector) *vector = m->iack_vec; }
    else if (m->iack_scc) { r = MVMECHIPS_PCCCHIP2_IACK_SCC; if (vector) *vector = m->iack_scc_addr; }
    m->iack = 0; m->eval();
    return r;
}
void mvmechips_pccchip2_tea(MvmechipsPccchip2 *p, int who, int why) {
    p->m->tea_why = why & 7;
    if (who == 0) p->m->scc_tea = 1;
    else if (who == 1) p->m->lan_tea = 1;
    else p->m->scsi_tea = 1;
    step(p, false);
}
void mvmechips_pccchip2_lan_berr(MvmechipsPccchip2 *p) { p->m->lan_berr = 1; step(p, false); }

void mvmechips_pccchip2_set_inputs(MvmechipsPccchip2 *p, const MvmechipsPccchip2Inputs *in) {
    p->in = *in;
    step(p, false);            /* the edge sources compare with the last clock */
}
void mvmechips_pccchip2_get_outputs(MvmechipsPccchip2 *p, MvmechipsPccchip2Outputs *o) {
    Vmvme167_pccchip2 *m = p->m;
    apply(p); m->eval();
    o->c040 = m->c040; o->fast_bbram = m->fast_bbram; o->int_out = m->int_out;
    o->gpio_out = m->gpio_out; o->gpio_oe = m->gpio_oe;
    o->pd_out = m->pd_out; o->pd_oe = m->pd_oe; o->prstb = m->prstb; o->prinp = m->prinp;
    o->scc_snoop = m->scc_snoop; o->lan_snoop = m->lan_snoop;
}

}  /* extern "C" */
