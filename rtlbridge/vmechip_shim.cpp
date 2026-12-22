/*
 * vmechip_shim.cpp - mvmechips_vmechip.h over the verilated VMEchip core.
 *
 * Plumbing only; the chip is rtl/vmechip/mvme147_vmechip.sv. The shim is
 * also the VMEbus backplane: arbiter when the chip is not, and the IACK
 * daisy chain back to the chip's own interrupter.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "mvmechips_vmechip.h"
#include "Vmvme147_vmechip.h"
#include "verilated.h"

static const int CYCLE_LIMIT = 4096;   // clocks before a stuck cycle errors

struct MvmechipsVmechip {
    Vmvme147_vmechip *m;
    MvmechipsVmechipOps ops;
    MvmechipsVmechipInputs in;
    uint64_t now, u_next, clocks;
    int self_iack;                      // 2: answer the master from the slave next clock
    uint32_t self_vec;
};

static void bus(MvmechipsVmechip *v) {
    Vmvme147_vmechip *m = v->m;
    m->irq_in = v->in.irq_in & 0x7f;
    m->sysfail_in = v->in.sysfail_in;
    m->wd_fail = v->in.wd_fail;
    m->board_reset = v->in.board_reset;
    m->rba = v->in.rba & 0x1f;
    for (int i = 0; i < 2; i++) {
        m->eval();
        m->br_in = m->br_out;
        m->bbsy_in = m->bbsy_out;
        m->bclr_in = 0;
        if (m->scon) m->bg_in = m->arb_bg;
        else m->bg_in = (!m->bbsy_in && m->br_out) ? m->br_out : 0;
    }
    m->eval();
}

/* one core clock; answers the chip's master cycles and its DRAM requests */
static void step(MvmechipsVmechip *v, bool us) {
    Vmvme147_vmechip *m = v->m;
    m->us_en = us;
    m->vm_dtack = 0; m->vm_berr = 0; m->ls_ack = 0; m->ls_berr = 0;
    bus(v);
    if (m->vm_req) {
        if (v->self_iack == 2) {
            m->vm_dtack = 1; m->vm_rdata = v->self_vec; v->self_iack = 0;
        } else if (m->vm_iack && ((m->vm_addr >> 1) & 7) &&
                   ((m->irq_out >> (((m->vm_addr >> 1) & 7) - 1)) & 1)) {
            // the chip's own interrupter is on this level: IACKIN* reaches it
            m->vs_req = 1; m->vs_iack = 1; m->vs_iackin = 1;
            m->vs_addr = m->vm_addr; m->vs_size = 1; m->vs_write = 0;
            v->self_iack = 1;
        } else if (!v->self_iack) {
            uint32_t a = m->vm_addr, val = 0;
            int size = m->vm_size, r;
            unsigned o = a & 3;
            unsigned sh = (4 - o - size) * 8;
            uint32_t mask = size == 4 ? 0xffffffffu : ((1u << (size * 8)) - 1);
            if (m->vm_iack) { o = 3; sh = 0; mask = 0xff; }
            if (m->vm_write) val = (m->vm_wdata >> sh) & mask;
            r = v->ops.vme_cycle ? v->ops.vme_cycle(v->ops.opaque, a, m->vm_am, size,
                                                    m->vm_write, m->vm_iack, &val) : -1;
            if (r) m->vm_berr = 1;
            else { m->vm_dtack = 1; m->vm_rdata = (val & mask) << sh; }
        }
        m->eval();
    }
    if (m->ls_req) {
        uint32_t a = m->ls_addr, val = 0;
        int size = m->ls_size, r;
        unsigned sh = (4 - (a & 3) - size) * 8;
        uint32_t mask = size == 4 ? 0xffffffffu : ((1u << (size * 8)) - 1);
        if (m->ls_write) {
            val = (m->ls_wdata >> sh) & mask;
            r = v->ops.dram_write ? v->ops.dram_write(v->ops.opaque, a, size, val) : -1;
        } else {
            r = v->ops.dram_read ? v->ops.dram_read(v->ops.opaque, a, size, &val) : -1;
            m->ls_rdata = (val & mask) << sh;
        }
        if (r) m->ls_berr = 1; else m->ls_ack = 1;
        m->eval();
    }
    m->clk = 0; m->eval();
    m->clk = 1; m->eval();
    v->clocks++;
    if (v->self_iack == 1) {
        v->self_vec = m->vs_rdata;
        v->self_iack = m->vs_dtack ? 2 : 0;
        m->vs_req = 0; m->vs_iack = 0; m->vs_iackin = 0;
    }
    m->us_en = 0;
    m->cs = 0; m->we = 0; m->vs_req = 0;
    bus(v);
}

extern "C" {

MvmechipsVmechip *mvmechips_vmechip_new(const MvmechipsVmechipOps *ops, int dram_log2, int scon) {
    MvmechipsVmechip *v = new MvmechipsVmechip();
    v->m = new Vmvme147_vmechip;
    if (ops) v->ops = *ops;
    v->m->dram_log2 = dram_log2;
    v->m->scon = scon ? 1 : 0;
    v->u_next = 1000;
    mvmechips_vmechip_reset(v, 1, 1);
    return v;
}
void mvmechips_vmechip_free(MvmechipsVmechip *v) { delete v->m; delete v; }

void mvmechips_vmechip_reset(MvmechipsVmechip *v, int power_up, int sysreset) {
    Vmvme147_vmechip *m = v->m;
    m->por = power_up ? 1 : 0;
    m->lrst = 1;
    m->sysrst = (power_up || sysreset) ? 1 : 0;
    for (int i = 0; i < 3; i++) step(v, false);
    m->por = 0; m->lrst = 0; m->sysrst = 0;
    step(v, false);
}
void mvmechips_vmechip_set_scon(MvmechipsVmechip *v, int scon) { v->m->scon = scon ? 1 : 0; bus(v); }

int mvmechips_vmechip_read(MvmechipsVmechip *v, uint32_t off) {
    Vmvme147_vmechip *m = v->m;
    m->cs = 1; m->we = 0; m->addr = off & 0x3f;
    bus(v);
    int r = m->dout_oe ? m->dout : -1;
    step(v, false);                     // the bus error status clears on a read
    return r;
}
void mvmechips_vmechip_write(MvmechipsVmechip *v, uint32_t off, uint8_t val) {
    Vmvme147_vmechip *m = v->m;
    m->cs = 1; m->we = 1; m->addr = off & 0x3f; m->din = val;
    step(v, false);
    step(v, false);                     // let the requester see DWB
}

int mvmechips_vmechip_lirq(MvmechipsVmechip *v) { bus(v); return v->m->lirq; }

static int local(MvmechipsVmechip *v, uint32_t addr, int fc, int size, int write,
                 uint32_t wv, bool iack, uint32_t *rv, int *n) {
    Vmvme147_vmechip *m = v->m;
    unsigned o = addr & 3;
    if (!iack && size > 4 - (int)o) size = 4 - o;
    m->lm_req = 1; m->lm_iack = iack; m->lm_addr = addr; m->lm_fc = fc & 7;
    m->lm_size = size; m->lm_write = write;
    m->lm_wdata = iack ? 0 : (uint32_t)((uint64_t)wv << ((4 - o - size) * 8));
    int r = -1;
    for (int i = 0; i < CYCLE_LIMIT; i++) {
        step(v, false);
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
    step(v, false);
    return r;
}

int mvmechips_vmechip_iack_peek(MvmechipsVmechip *v, int level, uint8_t *vector) {
    Vmvme147_vmechip *m = v->m;
    bus(v);
    level &= 7;
    if (!level || !((m->ui_req >> (level - 1)) & 1)) return 0;
    m->cs = 1; m->we = 0; m->addr = 0x13; m->eval();
    if (vector) *vector = (m->dout & 0xf8) | level;
    m->cs = 0; m->eval();
    return 1;
}
int mvmechips_vmechip_iack(MvmechipsVmechip *v, int level, uint8_t *vector) {
    uint32_t rv = 0; int n = 0;
    int r = local(v, ((level & 7) << 1) | 1, 7, 1, 0, 0, true, &rv, &n);
    if (!r && vector) *vector = rv;
    return r;
}
int mvmechips_vmechip_master(MvmechipsVmechip *v, uint32_t addr, int fc, int size,
                             int write, uint32_t *val) {
    uint32_t rv = 0; int n = 0;
    int r = local(v, addr, fc, size, write, write && val ? *val : 0, false, &rv, &n);
    if (r) return -1;
    if (!write && val) *val = rv;
    return n;
}

int mvmechips_vmechip_slave(MvmechipsVmechip *v, uint32_t addr, int am, int size,
                            int write, uint32_t *val) {
    Vmvme147_vmechip *m = v->m;
    unsigned o = addr & 3;
    if (size > 4 - (int)o) size = 4 - o;
    m->vs_req = 1; m->vs_iack = 0; m->vs_iackin = 0;
    m->vs_addr = addr; m->vs_am = am & 0x3f; m->vs_size = size; m->vs_write = write;
    m->vs_wdata = write && val ? (uint32_t)((uint64_t)*val << ((4 - o - size) * 8)) : 0;
    for (int i = 0; i < 64; i++) {
        step(v, false);
        if (m->vs_dtack || m->vs_berr) {
            if (m->vs_berr) return -1;
            if (!write && val) {
                uint32_t mask = size == 4 ? 0xffffffffu : ((1u << (size * 8)) - 1);
                *val = (m->vs_rdata >> ((4 - o - size) * 8)) & mask;
            }
            return 0;
        }
    }
    return 1;
}

void mvmechips_vmechip_set_inputs(MvmechipsVmechip *v, const MvmechipsVmechipInputs *in) {
    v->in = *in;
    bus(v);
}
void mvmechips_vmechip_get_outputs(MvmechipsVmechip *v, MvmechipsVmechipOutputs *o) {
    Vmvme147_vmechip *m = v->m;
    bus(v);
    o->irq_out = m->irq_out; o->sysfail_out = m->sysfail_out;
    o->sysreset_out = m->sysreset_out; o->fail_led = m->fail_led; o->rh_reset = m->rh_reset;
}

void mvmechips_vmechip_advance(MvmechipsVmechip *v, uint64_t ns) {
    uint64_t end = v->now + ns;
    // only SRESET's pulse needs microseconds in an emulator
    while (v->u_next <= end) {
        bool sr = (v->m->sysreset_out && !v->in.board_reset);
        if (!sr) break;
        step(v, true);
        v->u_next += 1000;
    }
    v->now = end;
    if (v->u_next < end) v->u_next = end + 1000 - (end % 1000);
}
uint64_t mvmechips_vmechip_clocks(const MvmechipsVmechip *v) { return v->clocks; }

}  /* extern "C" */
