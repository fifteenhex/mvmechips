/*
 * vmechip2_shim.cpp - mvmechips_vmechip2.h over the verilated VMEchip2.
 *
 * Plumbing only; the chip is rtl/mvme167/mvme167_vmechip2.sv.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "mvmechips_vmechip2.h"
#include "Vmvme167_vmechip2.h"
#include "verilated.h"

static const int CYCLE_LIMIT = 1 << 22;      // clocks: a time-out of 32 ms is 800000

struct MvmechipsVmechip2 {
    Vmvme167_vmechip2 *m;
    MvmechipsVmechip2Ops ops;
    MvmechipsVmechip2Inputs in;
    uint64_t now, clocks, bclks;
    double bclk_ns;
    // the backplane's registered lines
    unsigned bp_br, bp_bg, bp_bbsy, bp_irq, bp_sysf;
    int vs_state;                // 0 idle, 1 our slave asked, 2 answered
    uint32_t vs_data;
    int vs_ok, ext_r;
};

static void bus(MvmechipsVmechip2 *v) {
    Vmvme167_vmechip2 *m = v->m;
    m->br_in = v->bp_br; m->bg_in = v->bp_bg; m->bbsy_in = v->bp_bbsy;
    m->irq_in = (v->bp_irq | v->in.irq_in) & 0x7f;
    m->sysfail_in = v->bp_sysf | v->in.sysfail_in;
    m->acfail_in = v->in.acfail_in; m->abort_sw = v->in.abort_sw; m->reset_sw = v->in.reset_sw;
    m->ext_irq = v->in.ext_irq; m->brdfail_in = v->in.brdfail_in;
    m->gpio_in = v->in.gpio_in & 15; m->gpi = v->in.gpi;
    m->ds_active = m->vm_req;
    m->eval();
}

// one BCLK: the chip's master cycle against our own slave or the host
static void step(MvmechipsVmechip2 *v) {
    Vmvme167_vmechip2 *m = v->m;
    m->vm_dtack = 0; m->vm_berr = 0;
    bus(v);
    if (m->vm_req) {
        if (v->vs_state == 2) {
            if (v->vs_ok) { m->vm_dtack = 1; m->vm_rdata = v->vs_data; }
            else if (v->ext_r < 0) m->vm_berr = 1;
        } else if (v->vs_state == 0) {
            // our own slave first: GCSR, location monitors, our interrupter
            unsigned sh = m->vm_iack ? 0 : (4 - (m->vm_addr & 3) - m->vm_size) * 8;
            m->vs_req = 1; m->vs_iack = m->vm_iack; m->vs_iackin = m->vm_iack;
            m->vs_addr = m->vm_addr; m->vs_am = m->vm_am; m->vs_size = m->vm_size;
            m->vs_write = m->vm_write; m->vs_wdata = m->vm_wdata >> sh;
            v->vs_state = 1;
        }
        m->eval();
    }
    m->clk = 0; m->eval();
    m->clk = 1; m->eval();
    v->clocks++;
    v->bp_br = m->br_out; v->bp_bbsy = m->bbsy_out; v->bp_bg = m->arb_bg;
    v->bp_irq = m->irq_out; v->bp_sysf = m->sysfail_out;
    if (v->vs_state == 1 && !m->vs_req) {
        // (the request was this clock's; the answer is registered)
    }
    m->vs_req = 0;
    m->cs = 0; m->we = 0; m->por = 0; m->sysrst = 0; m->lrst = 0; m->iack = 0; m->mpu_pe = 0;
    m->eval();
    if (v->vs_state == 1) {
        // the slave's registered answer is visible now (or never)
        bool any = false;
        for (int i = 0; i < 2 && !any; i++) {
            if (m->vs_dtack || m->vs_berr) any = true;
            else if (i == 0) { m->clk = 0; m->eval(); m->clk = 1; m->eval(); v->clocks++; m->eval(); }
        }
        if (m->vs_dtack) {
            v->vs_ok = 1;
            unsigned sh = m->vm_iack ? 0 : (4 - (m->vm_addr & 3) - m->vm_size) * 8;
            v->vs_data = m->vm_iack ? (m->vs_rdata & 0xff) : (m->vs_rdata << sh);
        } else {
            // nobody on this board: the host's backplane
            uint32_t a = m->vm_addr, val = 0;
            int size = m->vm_size;
            unsigned o = a & 3, sh = (4 - o - size) * 8;
            uint32_t mask = size == 4 ? 0xffffffffu : ((1u << (size * 8)) - 1);
            if (m->vm_iack) { sh = 0; mask = 0xff; }
            if (m->vm_write) val = (m->vm_wdata >> sh) & mask;
            v->ext_r = v->ops.vme_cycle ? v->ops.vme_cycle(v->ops.opaque, a, m->vm_am, size,
                                                           m->vm_write, m->vm_iack, &val) : 1;
            v->vs_ok = v->ext_r == 0;
            v->vs_data = (val & mask) << sh;
        }
        v->vs_state = 2;
    }
    if (!m->vm_req) v->vs_state = 0;
}

static void access(MvmechipsVmechip2 *v, uint32_t off, int size, bool w, uint32_t val) {
    Vmvme167_vmechip2 *m = v->m;
    unsigned o = off & 3;
    if (size > 4 - (int)o) size = 4 - (int)o;
    unsigned be = 0;
    for (int i = 0; i < size; i++) be |= 8u >> (o + i);
    m->cs = 1; m->we = w; m->addr = (off >> 2) & 0x7f; m->be = be;
    m->din = (uint32_t)((uint64_t)val << ((4 - o - size) * 8));
}

extern "C" {

MvmechipsVmechip2 *mvmechips_vmechip2_new(const MvmechipsVmechip2Ops *ops, int scon, uint32_t bclk_hz) {
    MvmechipsVmechip2 *v = new MvmechipsVmechip2();
    v->m = new Vmvme167_vmechip2;
    if (ops) v->ops = *ops;
    v->m->scon = scon ? 1 : 0;
    v->m->bclk = 1;             // every clock of the model is a BCLK
    v->bclk_ns = 1e9 / (bclk_hz ? bclk_hz : 25000000u);
    v->in.gpio_in = 0xe; v->in.gpi = 0xff;
    mvmechips_vmechip2_reset(v, 1, 1);
    return v;
}
void mvmechips_vmechip2_free(MvmechipsVmechip2 *v) { delete v->m; delete v; }

void mvmechips_vmechip2_reset(MvmechipsVmechip2 *v, int power_up, int sysreset) {
    Vmvme167_vmechip2 *m = v->m;
    m->por = power_up ? 1 : 0;
    m->sysrst = (power_up || sysreset) ? 1 : 0;
    m->lrst = 1;
    step(v);
}

void mvmechips_vmechip2_advance(MvmechipsVmechip2 *v, uint64_t ns) {
    Vmvme167_vmechip2 *m = v->m;
    uint64_t end = v->now + ns;
    bus(v);
    while ((double)(v->bclks + 1) * v->bclk_ns <= (double)end) {
        v->bclks++;
        // no cycle in flight: only the clock, and the backplane's lines
        // when they move
        if (m->vm_req || v->vs_state) { step(v); continue; }
        m->clk = 0; m->eval();
        m->clk = 1; m->eval();
        v->clocks++;
        if (m->br_out != v->bp_br || m->bbsy_out != v->bp_bbsy || m->arb_bg != v->bp_bg ||
            m->irq_out != v->bp_irq || m->sysfail_out != v->bp_sysf) {
            v->bp_br = m->br_out; v->bp_bbsy = m->bbsy_out; v->bp_bg = m->arb_bg;
            v->bp_irq = m->irq_out; v->bp_sysf = m->sysfail_out;
            bus(v);
        }
    }
    v->now = end;
}

uint32_t mvmechips_vmechip2_read(MvmechipsVmechip2 *v, uint32_t off, int size) {
    access(v, off, size, false, 0);
    bus(v);
    unsigned o = off & 3;
    if (size > 4 - (int)o) size = 4 - (int)o;
    uint32_t r = (uint32_t)(v->m->dout >> ((4 - o - size) * 8));
    if (size < 4) r &= (1u << (size * 8)) - 1;
    step(v);
    return r;
}
int mvmechips_vmechip2_write(MvmechipsVmechip2 *v, uint32_t off, int size, uint32_t val) {
    access(v, off, size, true, val);
    bus(v);
    int r = v->m->werr ? -1 : 0;
    step(v);
    return r;
}

int mvmechips_vmechip2_ipl(MvmechipsVmechip2 *v) { bus(v); return v->m->ipl; }

static int local(MvmechipsVmechip2 *v, uint32_t addr, int size, int write, uint32_t wv,
                 bool iack, uint32_t *rv, int *n) {
    Vmvme167_vmechip2 *m = v->m;
    unsigned o = addr & 3;
    if (!iack && size > 4 - (int)o) size = 4 - (int)o;
    m->lm_req = 1; m->lm_iack = iack; m->lm_addr = addr; m->lm_size = size;
    m->lm_write = write; m->lm_super = 1; m->lm_prog = 0;
    m->lm_wdata = iack ? 0 : (uint32_t)((uint64_t)wv << ((4 - o - size) * 8));
    int r = -1;
    for (int i = 0; i < CYCLE_LIMIT; i++) {
        step(v);
        if (m->lm_ack || m->lm_berr) {
            r = m->lm_ack ? 0 : -1;
            *n = m->lm_n;
            if (iack) *rv = m->lm_rdata & 0xff;
            else {
                int k = *n;
                uint32_t mask = k == 4 ? 0xffffffffu : ((1u << (k * 8)) - 1);
                *rv = (m->lm_rdata >> ((4 - o - k) * 8)) & mask;
            }
            break;
        }
    }
    m->lm_req = 0;
    step(v);
    return r;
}

int mvmechips_vmechip2_iack(MvmechipsVmechip2 *v, int level, uint8_t *vector) {
    Vmvme167_vmechip2 *m = v->m;
    bus(v);
    m->iack = 1; m->iack_lvl = level & 7; m->eval();
    if (m->iack_vec_oe) {
        if (vector) *vector = m->iack_vec;
        m->iack = 0; m->eval();
        return 0;
    }
    bool vme = m->iack_vme;
    int vlvl = m->iack_vme_lvl;
    m->iack = 0; m->eval();
    if (!vme) return -1;
    uint32_t rv = 0; int n = 0;
    int r = local(v, (uint32_t)vlvl << 1, 1, 0, 0, true, &rv, &n);
    if (r == 0 && vector) *vector = (uint8_t)rv;
    return r;
}

int mvmechips_vmechip2_master(MvmechipsVmechip2 *v, uint32_t addr, int size, int write, uint32_t *val) {
    uint32_t rv = 0; int n = 0;
    uint32_t wv = val ? *val : 0;
    int r = local(v, addr, size, write, wv, false, &rv, &n);
    if (r < 0) return -1;
    if (!write && val) *val = rv;
    return n;
}

int mvmechips_vmechip2_slave(MvmechipsVmechip2 *v, uint32_t addr, int am, int size, int write, uint32_t *val) {
    Vmvme167_vmechip2 *m = v->m;
    m->vs_req = 1; m->vs_iack = 0; m->vs_iackin = 0; m->vs_addr = addr; m->vs_am = am & 0x3f;
    m->vs_size = size; m->vs_write = write; m->vs_wdata = val ? *val : 0;
    step(v);
    for (int i = 0; i < 3; i++) {
        if (m->vs_dtack) { if (!write && val) *val = m->vs_rdata; return 0; }
        if (m->vs_berr) return -1;
        step(v);
    }
    return 1;
}

uint32_t mvmechips_vmechip2_lbto_ns(MvmechipsVmechip2 *v) {
    uint32_t r = mvmechips_vmechip2_read(v, 0x4c, 4);
    switch ((r >> 12) & 3) {
    case 0: return 8000;
    case 1: return 64000;
    case 2: return 256000;
    default: return 0;
    }
}

void mvmechips_vmechip2_set_inputs(MvmechipsVmechip2 *v, const MvmechipsVmechip2Inputs *in) {
    v->in = *in;
    if (in->mpu_pe) { v->m->mpu_pe = 1; }
    step(v);
    v->in.mpu_pe = 0;
}
void mvmechips_vmechip2_get_outputs(MvmechipsVmechip2 *v, MvmechipsVmechip2Outputs *o) {
    Vmvme167_vmechip2 *m = v->m;
    bus(v);
    o->ipl = m->ipl; o->irq_out = m->irq_out; o->sysfail_out = m->sysfail_out;
    o->sysreset_out = m->sysreset_out; o->lreset_out = m->lreset_out; o->brdfail = m->brdfail;
    o->rom0 = m->rom0; o->rom_size = m->rom_size; o->srams = m->srams;
    o->dissram = m->dissram; o->reverom = m->reverom;
    o->gpio_out = m->gpio_out; o->gpio_oe = m->gpio_oe;
}
uint64_t mvmechips_vmechip2_clocks(const MvmechipsVmechip2 *v) { return v->clocks; }

}  /* extern "C" */
