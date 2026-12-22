/*
 * pcc_shim.cpp - mvmechips_pcc.h over the verilated PCC core.
 *
 * Plumbing only; the chip is rtl/pcc/mvme147_pcc.sv.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "mvmechips_pcc.h"
#include "Vmvme147_pcc.h"
#include "verilated.h"

#include <cstring>

static const uint64_t TICK_NS = 6250;
static const uint64_t US_NS = 1000;
static const int LPT_WINDOW_US = 20;

struct MvmechipsPcc {
    Vmvme147_pcc *m;
    MvmechipsPccDmaOps ops;
    MvmechipsPccInputs in;
    uint64_t now, t_next, u_next;   // ns
    int lpt_us;                     // microsecond enables still to issue
    uint64_t ticks;
};

static void apply(MvmechipsPcc *p) {
    Vmvme147_pcc *m = p->m;
    m->vme_lirq = p->in.vme_lirq & 0x7f;
    m->abort_sw = p->in.abort_sw; m->reset_sw = p->in.reset_sw; m->acfail = p->in.acfail;
    m->scc_int = p->in.scc_int; m->lan_int = p->in.lan_int; m->sbic_int = p->in.sbic_int;
    m->scsi_rst_in = p->in.scsi_rst;
    m->lpt_ack_n = p->in.lpt_ack_n; m->lpt_fault_n = p->in.lpt_fault_n;
    m->lpt_select = p->in.lpt_select; m->lpt_pe = p->in.lpt_pe; m->lpt_busy = p->in.lpt_busy;
    m->stat12 = p->in.stat12; m->brev = p->in.brev & 3;
}

/* one core clock; answers the DMA's memory and SCSI handshakes on it.
 * Returns whether the DMA did anything. */
static bool step(MvmechipsPcc *p, bool tick, bool us) {
    Vmvme147_pcc *m = p->m;
    bool busy = false;
    apply(p);
    m->tick_en = tick; m->us_en = us;
    m->mack = 0; m->merr = 0; m->mport = 0;
    m->sc_drq = p->ops.scsi_drq ? p->ops.scsi_drq(p->ops.opaque) : 0;
    m->eval();
    if (m->mreq) {
        uint32_t a = m->maddr;
        int size = m->msize, fc = m->mfc, port = 0, r;
        unsigned sh = (4 - (a & 3) - size) * 8;
        uint32_t mask = size == 4 ? 0xffffffffu : ((1u << (size * 8)) - 1);
        if (m->mwrite) {
            uint32_t v = (m->mwdata >> sh) & mask;
            r = p->ops.mem_write ? p->ops.mem_write(p->ops.opaque, a, size, fc, v, &port) : -1;
        } else {
            uint32_t v = 0;
            r = p->ops.mem_read ? p->ops.mem_read(p->ops.opaque, a, size, fc, &v, &port) : -1;
            m->mrdata = (v & mask) << sh;
        }
        if (r) m->merr = 1;
        else { m->mack = 1; m->mport = port & 3; }
        busy = true;
        m->eval();
    }
    if (m->sc_dack) {
        if (m->sc_dir) {
            if (p->ops.scsi_write) p->ops.scsi_write(p->ops.opaque, m->sc_wdata);
        } else {
            m->sc_rdata = p->ops.scsi_read ? p->ops.scsi_read(p->ops.opaque) : 0;
            m->eval();
        }
        busy = true;
    }
    m->clk = 0; m->eval();
    m->clk = 1; m->eval();
    m->tick_en = 0; m->us_en = 0;
    m->cs = 0; m->cs_lpt = 0; m->cs_scsi = 0; m->we = 0;
    m->cpu_berr = 0; m->par_err = 0;
    m->eval();
    if (tick) p->ticks++;
    return busy;
}

/* two clocks without an enable: the input synchronisers take a change */
static void settle(MvmechipsPcc *p) { step(p, false, false); step(p, false, false); }

static void access(MvmechipsPcc *p, uint32_t off, int size, bool w, uint32_t v) {
    Vmvme147_pcc *m = p->m;
    off &= 0x3f;
    unsigned o = off & 3;
    if (size > 4 - (int)o) size = 4 - o;
    unsigned be = 0;
    for (int i = 0; i < size; i++) be |= 8u >> (o + i);
    m->cs = 1; m->we = w; m->addr = off >> 2; m->be = be;
    m->din = (uint32_t)((uint64_t)v << ((4 - o - size) * 8));
}

extern "C" {

MvmechipsPcc *mvmechips_pcc_new(const MvmechipsPccDmaOps *ops) {
    MvmechipsPcc *p = new MvmechipsPcc();
    p->m = new Vmvme147_pcc;
    if (ops) p->ops = *ops;
    /* no printer: ACK* reads asserted (what 147-Diag's PCC test needs,
     * doc/pcc.md), FAULT* not; the +12 V fuse good */
    p->in.lpt_ack_n = 0; p->in.lpt_fault_n = 1; p->in.stat12 = 1;
    p->t_next = TICK_NS; p->u_next = US_NS;
    mvmechips_pcc_reset(p, 1);
    return p;
}
void mvmechips_pcc_free(MvmechipsPcc *p) { delete p->m; delete p; }

void mvmechips_pcc_reset(MvmechipsPcc *p, int power_up) {
    p->m->rst = 1; p->m->por = power_up ? 1 : 0;
    for (int i = 0; i < 4; i++) step(p, false, false);
    p->m->rst = 0; p->m->por = 0;
    step(p, false, false);
}

void mvmechips_pcc_advance(MvmechipsPcc *p, uint64_t ns) {
    uint64_t end = p->now + ns;
    for (;;) {
        uint64_t t = p->t_next;
        bool us_due = p->lpt_us > 0 && p->u_next <= t;
        if (us_due) t = p->u_next;
        if (t > end) break;
        bool tick = t == p->t_next;
        step(p, tick, us_due);
        if (tick) p->t_next += TICK_NS;
        if (us_due) { p->u_next += US_NS; p->lpt_us--; }
    }
    p->now = end;
    if (p->lpt_us == 0) p->u_next = p->now + US_NS;
}
uint64_t mvmechips_pcc_ticks(const MvmechipsPcc *p) { return p->ticks; }

uint64_t mvmechips_pcc_ns_to_event(MvmechipsPcc *p, uint64_t cap) {
    uint64_t best = cap;
    for (int i = 0; i < 2; i++) {
        uint32_t ctl = mvmechips_pcc_read(p, 0x19 + 2 * i, 1);
        if ((ctl & 3) != 3) continue;
        uint32_t cnt = mvmechips_pcc_read(p, 0x12 + 4 * i, 2);
        uint64_t ticks = 0x10000 - cnt;          /* the carry is on this tick */
        uint64_t ns = (p->t_next - p->now) + (ticks - 1) * TICK_NS;
        if (ns < best) best = ns;
    }
    if (p->lpt_us > 0 && p->u_next - p->now < best) best = p->u_next - p->now;
    return best ? best : 1;
}

uint32_t mvmechips_pcc_read(MvmechipsPcc *p, uint32_t off, int size) {
    access(p, off, size, false, 0);
    apply(p);
    p->m->eval();
    unsigned o = off & 3;
    if (size > 4 - (int)o) size = 4 - o;
    uint32_t v = (uint32_t)(p->m->dout >> ((4 - o - size) * 8));
    if (size < 4) v &= (1u << (size * 8)) - 1;
    if (!(off < 0x30)) v = 0;
    step(p, false, false);              /* an access is one core clock */
    return v;
}
void mvmechips_pcc_write(MvmechipsPcc *p, uint32_t off, int size, uint32_t val) {
    access(p, off, size, true, val);
    step(p, false, false);
    if (mvmechips_pcc_dma_active(p)) mvmechips_pcc_dma_run(p, 1 << 20);
}
uint8_t mvmechips_pcc_lpt_read(MvmechipsPcc *p) {
    p->m->cs_lpt = 1; p->m->we = 0; p->m->be = 8;
    apply(p); p->m->eval();
    uint8_t v = p->m->dout >> 24;
    p->m->cs_lpt = 0; p->m->eval();
    return v;
}
void mvmechips_pcc_lpt_write(MvmechipsPcc *p, uint8_t val) {
    p->m->cs_lpt = 1; p->m->we = 1; p->m->be = 8; p->m->din = (uint32_t)val << 24;
    step(p, false, false);
    p->lpt_us = LPT_WINDOW_US;
    p->u_next = p->now + US_NS;
}

int mvmechips_pcc_ipl(MvmechipsPcc *p) { apply(p); p->m->eval(); return p->m->ipl; }
int mvmechips_pcc_iack(MvmechipsPcc *p, int level, uint8_t *vector) {
    Vmvme147_pcc *m = p->m;
    apply(p);
    m->iack = 1; m->iack_lvl = level & 7; m->eval();
    int r = MVMECHIPS_PCC_IACK_PASS;
    if (m->iack_vec_oe) { r = MVMECHIPS_PCC_IACK_VECTOR; if (vector) *vector = m->iack_vec; }
    else if (m->iack_scc) r = MVMECHIPS_PCC_IACK_SCC;
    m->iack = 0; m->eval();
    return r;
}
void mvmechips_pcc_cpu_berr(MvmechipsPcc *p) { p->m->cpu_berr = 1; step(p, false, false); }
void mvmechips_pcc_par_err(MvmechipsPcc *p) { p->m->par_err = 1; step(p, false, false); }

void mvmechips_pcc_set_inputs(MvmechipsPcc *p, const MvmechipsPccInputs *in) {
    bool changed = memcmp(&p->in, in, sizeof *in) != 0;
    bool only_lirq = changed;
    if (changed) {
        MvmechipsPccInputs a = p->in, b = *in;
        a.vme_lirq = b.vme_lirq = 0;
        only_lirq = memcmp(&a, &b, sizeof a) == 0;
    }
    p->in = *in;
    /* the VMEchip's requests are combinational in the PCC; the rest go
     * through its synchronisers */
    if (changed && !only_lirq) settle(p);
}
void mvmechips_pcc_get_outputs(MvmechipsPcc *p, MvmechipsPccOutputs *o) {
    Vmvme147_pcc *m = p->m;
    apply(p); m->eval();
    o->reset_out = m->reset_out; o->wd_fail = m->wd_fail; o->scsi_rst_out = m->scsi_rst_out;
    o->par_en = m->par_en; o->wwpar = m->wwpar; o->lbto_en = m->lbto_en;
    o->rba = m->rba; o->waitrmc = m->waitrmc; o->lana = m->lana;
    o->lpt_data = m->lpt_data; o->lpt_strobe = m->lpt_strobe; o->lpt_prime = m->lpt_prime;
}

int mvmechips_pcc_dma_active(MvmechipsPcc *p) {
    uint32_t c = mvmechips_pcc_read(p, 0x21, 1);
    return (c & 0x01) && !(c & 0x80);
}
int mvmechips_pcc_dma_run(MvmechipsPcc *p, int max_clocks) {
    int n = 0, idle = 0;
    while (n < max_clocks && idle < 3) {
        bool busy = step(p, false, false);
        n++;
        idle = busy ? 0 : idle + 1;
        if (!busy && !mvmechips_pcc_dma_active(p)) break;
    }
    return n;
}

}  /* extern "C" */
