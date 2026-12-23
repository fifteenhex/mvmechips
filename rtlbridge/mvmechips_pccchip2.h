/*
 * mvmechips_pccchip2.h - the MVME166/167/187's PCCchip2
 * (rtl/mvme167/mvme167_pccchip2.sv), verilated, as a C object an emulator
 * can drive.
 *
 * TIME IS THE HOST'S. mvmechips_pccchip2_advance() says how many
 * nanoseconds of board time have passed; the shim clocks the core once per
 * BCLK (bclk_hz, 25 MHz on an MVME167), because the chip's prescaler
 * counts BCLK and everything else -- the tick timers, the printer strobe --
 * runs from it. A register access is one clock more and is not board time.
 *
 * ACCESSES are big-endian and sized like the 68040's: offset 0..0x3f of
 * the PCCchip2 page (the page repeats every 64 bytes), size 1, 2 or 4, the
 * value right-aligned. A byte read of a PIACK register ($23 modem, $25
 * transmit, $27 receive) is a pseudo interrupt acknowledge of the CD2401
 * with A7-A0 = $01/$02/$03 (MVME187PG pp. 3-27..3-29): the shim calls
 * ops.scc_iack(), and a read with no CD2401 answer returns -1 from
 * mvmechips_pccchip2_read_piack() (on the board it times out with a TEA).
 *
 * INTERRUPTS. mvmechips_pccchip2_ipl() is the level the chip drives on
 * EIPL (C040 set). mvmechips_pccchip2_iack() says who answers an
 * acknowledge at a level -- the PCCchip2 with a vector, the CD2401 (with
 * the A7-A0 value it is to be given), or nobody (IACKOUT*: the VMEchip2's
 * turn) -- and changes nothing.
 *
 * BOARD INPUTS are levels; the edge-sensitive sources see a change at the
 * next clock.
 *
 * COST: measured by test_pccchip2.c, printed when it runs; see README.md.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef MVMECHIPS_PCCCHIP2_H
#define MVMECHIPS_PCCCHIP2_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MvmechipsPccchip2 MvmechipsPccchip2;

typedef struct {
    void *opaque;
    /* the CD2401's interrupt acknowledge with A7-A0 = addr ($01, $02,
     * $03): 0 and *vec, or -1 when no interrupt of that kind is posted */
    int (*scc_iack)(void *opaque, uint8_t addr, uint8_t *vec);
} MvmechipsPccchip2Ops;

typedef struct {
    uint8_t scc_irq;        /* CD2401 IREQ: bit 0 modem, 1 transmit, 2 receive */
    uint8_t lan_int;        /* the 82596CA's INT pin */
    uint8_t scsi_irq;       /* the 53C710's IRQ* asserted */
    uint8_t gpio_in;
    uint8_t prack_n, prfault_n, prsel, prpe, prbsy;
    uint16_t pd_in;
    uint8_t eipl_in;
} MvmechipsPccchip2Inputs;

typedef struct {
    uint8_t c040, fast_bbram, int_out;
    uint8_t gpio_out, gpio_oe;
    uint16_t pd_out;
    uint8_t pd_oe, prstb, prinp;
    uint8_t scc_snoop, lan_snoop;
} MvmechipsPccchip2Outputs;

enum {
    MVMECHIPS_PCCCHIP2_IACK_PASS = 0,   /* IACKOUT*: the VMEchip2's turn */
    MVMECHIPS_PCCCHIP2_IACK_VECTOR = 1, /* the PCCchip2 answers with *vector */
    MVMECHIPS_PCCCHIP2_IACK_SCC = 2,    /* the CD2401, given A7-A0 = *vector */
};

MvmechipsPccchip2 *mvmechips_pccchip2_new(const MvmechipsPccchip2Ops *ops, uint32_t bclk_hz);
void mvmechips_pccchip2_free(MvmechipsPccchip2 *p);
/* power_up: power-up reset (P); otherwise a local reset (L) */
void mvmechips_pccchip2_reset(MvmechipsPccchip2 *p, int power_up);

void mvmechips_pccchip2_advance(MvmechipsPccchip2 *p, uint64_t ns);

uint32_t mvmechips_pccchip2_read(MvmechipsPccchip2 *p, uint32_t off, int size);
/* a PIACK byte read ($23, $25, $27): the vector, or -1 (a time-out) */
int mvmechips_pccchip2_read_piack(MvmechipsPccchip2 *p, uint32_t off);
void mvmechips_pccchip2_write(MvmechipsPccchip2 *p, uint32_t off, int size, uint32_t val);

int mvmechips_pccchip2_ipl(MvmechipsPccchip2 *p);
int mvmechips_pccchip2_iack(MvmechipsPccchip2 *p, int level, uint8_t *vector);

/* a local bus error while a master was the CD2401 (who 0), the 82596CA (1)
 * or the 53C710 (2); why: 1 time-out, 2 VMEbus, 3 parity, 4 retry, 0 other */
void mvmechips_pccchip2_tea(MvmechipsPccchip2 *p, int who, int why);
/* the 82596CA took a TEA: the LANC bus error interrupt */
void mvmechips_pccchip2_lan_berr(MvmechipsPccchip2 *p);

void mvmechips_pccchip2_set_inputs(MvmechipsPccchip2 *p, const MvmechipsPccchip2Inputs *in);
void mvmechips_pccchip2_get_outputs(MvmechipsPccchip2 *p, MvmechipsPccchip2Outputs *out);

#ifdef __cplusplus
}
#endif
#endif
