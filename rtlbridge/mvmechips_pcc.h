/*
 * mvmechips_pcc.h - the MVME147's PCC (rtl/pcc/mvme147_pcc.sv), verilated,
 * as a C object an emulator can drive.
 *
 * TIME IS THE HOST'S. mvmechips_pcc_advance() says how many nanoseconds
 * of board time have passed; the shim turns them into the PCC's two
 * enables: a timer tick every 6250 ns (the tick timers, the watchdog,
 * input sampling and switch debounce) and a microsecond enable, which only
 * the printer's strobe timing uses -- so the shim issues it only for the
 * 20 us after a printer data write and otherwise just keeps count. A
 * register access is one core clock and is not board time.
 *
 * ACCESSES are big-endian and sized like the 68030's: offset 0..0x2f of
 * the PCC page, size 1, 2 or 4, the value right-aligned. The PCC has no
 * read side effects, so a read is also a peek. The printer data/status
 * byte ($FFFE2800) has its own pair.
 *
 * INTERRUPTS. mvmechips_pcc_ipl() is the level the board's 68030 sees:
 * the PCC's own sources and the VMEchip's (mvmechips_pcc_set_vme_lirq())
 * under the master enable. mvmechips_pcc_iack() says who answers an
 * acknowledge at a level -- the PCC with a vector, the Z8530, or the
 * VMEchip -- and changes nothing (the PCC's sources are all cleared by
 * software, not by the acknowledge).
 *
 * BOARD INPUTS are levels and go through the chip's synchronisers, so a
 * change is seen after the next tick (the shim settles the two
 * metastability flops at once; edge-sensitive status bits need a tick).
 *
 * DMA. The SCSI channel moves data through the host's callbacks: memory
 * by address, size 1..4 and function code, and the WD33C93's DRQ, a byte
 * read and a byte write. mvmechips_pcc_dma_run() clocks the core while the
 * channel has work and stops when it is idle or starved; the host calls
 * it when DRQ rises and after register writes (the shim does the latter).
 *
 * COST: measured by test_pcc.c, printed when it runs; see README.md.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef MVMECHIPS_PCC_H
#define MVMECHIPS_PCC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MvmechipsPcc MvmechipsPcc;

typedef struct {
    void *opaque;
    /* memory: return 0, or -1 for a bus error; *port 0 = 32-bit,
     * 1 = 8-bit, 2 = 16-bit (the acknowledging port's width) */
    int (*mem_read)(void *opaque, uint32_t addr, int size, int fc,
                    uint32_t *val, int *port);
    int (*mem_write)(void *opaque, uint32_t addr, int size, int fc,
                     uint32_t val, int *port);
    /* the WD33C93's DMA side */
    int (*scsi_drq)(void *opaque);
    uint8_t (*scsi_read)(void *opaque);     /* a byte from the WD33C93 */
    void (*scsi_write)(void *opaque, uint8_t b);
} MvmechipsPccDmaOps;

typedef struct {
    uint8_t vme_lirq;           /* VMEchip requests, bit n-1 = level n */
    uint8_t abort_sw, reset_sw, acfail;
    uint8_t scc_int, lan_int, sbic_int, scsi_rst;
    uint8_t lpt_ack_n, lpt_fault_n, lpt_select, lpt_pe, lpt_busy;
    uint8_t stat12, brev;
} MvmechipsPccInputs;

typedef struct {
    uint8_t reset_out, wd_fail, scsi_rst_out;
    uint8_t par_en, wwpar, lbto_en, rba, waitrmc, lana;
    uint8_t lpt_data, lpt_strobe, lpt_prime;
} MvmechipsPccOutputs;

enum {
    MVMECHIPS_PCC_IACK_PASS = 0,    /* not the PCC's: the VMEchip's turn */
    MVMECHIPS_PCC_IACK_VECTOR = 1,  /* the PCC answers with *vector */
    MVMECHIPS_PCC_IACK_SCC = 2,     /* the Z8530 supplies the vector */
};

MvmechipsPcc *mvmechips_pcc_new(const MvmechipsPccDmaOps *ops);
void mvmechips_pcc_free(MvmechipsPcc *p);
/* power_up: also sets PuReset and clears WdTO */
void mvmechips_pcc_reset(MvmechipsPcc *p, int power_up);

void mvmechips_pcc_advance(MvmechipsPcc *p, uint64_t ns);
uint64_t mvmechips_pcc_ticks(const MvmechipsPcc *p);
/* ns until the next tick-timer roll-over could change an interrupt or the
 * watchdog (never more than cap_ns) */
uint64_t mvmechips_pcc_ns_to_event(MvmechipsPcc *p, uint64_t cap_ns);

uint32_t mvmechips_pcc_read(MvmechipsPcc *p, uint32_t off, int size);
void mvmechips_pcc_write(MvmechipsPcc *p, uint32_t off, int size, uint32_t val);
uint8_t mvmechips_pcc_lpt_read(MvmechipsPcc *p);
void mvmechips_pcc_lpt_write(MvmechipsPcc *p, uint8_t val);

int mvmechips_pcc_ipl(MvmechipsPcc *p);
int mvmechips_pcc_iack(MvmechipsPcc *p, int level, uint8_t *vector);
/* the 68030 took a bus error / a parity error on a CPU DRAM access */
void mvmechips_pcc_cpu_berr(MvmechipsPcc *p);
void mvmechips_pcc_par_err(MvmechipsPcc *p);

void mvmechips_pcc_set_inputs(MvmechipsPcc *p, const MvmechipsPccInputs *in);
void mvmechips_pcc_get_outputs(MvmechipsPcc *p, MvmechipsPccOutputs *out);

/* run the DMA channel until idle or starved, at most max_clocks;
 * returns the clocks used */
int mvmechips_pcc_dma_run(MvmechipsPcc *p, int max_clocks);
int mvmechips_pcc_dma_active(MvmechipsPcc *p);

#ifdef __cplusplus
}
#endif
#endif
