/*
 * memc040_shim.cpp - mvmechips_memc040.h over the verilated MEMC040.
 *
 * Plumbing only; the chip is rtl/mvme167/mvme167_memc040.sv.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "mvmechips_memc040.h"
#include "Vmvme167_memc040.h"
#include "verilated.h"

struct MvmechipsMemc040 {
    Vmvme167_memc040 *m;
};

static void step(MvmechipsMemc040 *p) {
    Vmvme167_memc040 *m = p->m;
    m->clk = 0; m->eval();
    m->clk = 1; m->eval();
    m->cs = 0; m->we = 0; m->por = 0; m->rst = 0;
    m->eval();
}
static void access(MvmechipsMemc040 *p, uint32_t off, int size, bool w, uint32_t v) {
    Vmvme167_memc040 *m = p->m;
    unsigned o = off & 3;
    if (size > 4 - (int)o) size = 4 - (int)o;
    unsigned be = 0;
    for (int i = 0; i < size; i++) be |= 8u >> (o + i);
    m->cs = 1; m->we = w; m->addr = (off >> 2) & 7; m->be = be;
    m->din = (uint32_t)((uint64_t)v << ((4 - o - size) * 8));
}

extern "C" {

MvmechipsMemc040 *mvmechips_memc040_new(int msiz) {
    MvmechipsMemc040 *p = new MvmechipsMemc040();
    p->m = new Vmvme167_memc040;
    p->m->sts_in = 0xff;
    mvmechips_memc040_straps(p, msiz, 1, 1, 1);
    mvmechips_memc040_reset(p, 1);
    return p;
}
void mvmechips_memc040_free(MvmechipsMemc040 *p) { delete p->m; delete p; }
void mvmechips_memc040_straps(MvmechipsMemc040 *p, int msiz, int fstrd, int extpen, int wpb) {
    p->m->msiz_in = msiz & 7; p->m->fstrd_in = fstrd & 1;
    p->m->extpen_in = extpen & 1; p->m->wpb_in = wpb & 1;
    p->m->eval();
}
void mvmechips_memc040_reset(MvmechipsMemc040 *p, int power_up) {
    p->m->rst = 1; p->m->por = power_up ? 1 : 0;
    step(p);
}
uint32_t mvmechips_memc040_read(MvmechipsMemc040 *p, uint32_t off, int size) {
    access(p, off, size, false, 0);
    p->m->eval();
    unsigned o = off & 3;
    if (size > 4 - (int)o) size = 4 - (int)o;
    uint32_t v = (uint32_t)(p->m->dout >> ((4 - o - size) * 8));
    if (size < 4) v &= (1u << (size * 8)) - 1;
    step(p);
    return v;
}
void mvmechips_memc040_write(MvmechipsMemc040 *p, uint32_t off, int size, uint32_t val) {
    access(p, off, size, true, val);
    step(p);
}
void mvmechips_memc040_state(MvmechipsMemc040 *p, MvmechipsMemc040State *s) {
    Vmvme167_memc040 *m = p->m;
    m->eval();
    s->ram_en = m->ram_en;
    s->size = (4u << m->msiz) << 20;
    s->base = ((uint32_t)m->base << 22) & ~(s->size - 1);
    s->par_en = m->par_en; s->par_int = m->par_int; s->wwp = m->wwp;
    s->swait = m->swait; s->dmctl = m->dmctl; s->bck = m->bck;
}

}  /* extern "C" */
