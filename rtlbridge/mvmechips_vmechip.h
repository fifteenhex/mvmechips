/*
 * mvmechips_vmechip.h - the MVME147's VMEchip (rtl/vmechip/mvme147_vmechip.sv),
 * verilated, as a C object an emulator can drive.
 *
 * THE VMEbus IS THE HOST'S, as transactions. The chip's master cycles reach
 * the host through vme_cycle() with the VMEbus address, the address
 * modifier and the size the chip chose (Table 4-5 and the D16/D32 rules
 * are the chip's); an IACK cycle is the same call with iack set and the
 * level in address bits 3..1, answered with the vector. The shim is the
 * rest of the backplane: it plays the arbiter unless the chip is system
 * controller (then the chip's own arbiter grants it), and it routes an IACK
 * cycle at a level the chip's own interrupter is driving back to the chip,
 * as the daisy chain would on a board in slot 1. Other masters' cycles to
 * this board (its DRAM, its GCSR, the location monitors) come in through
 * mvmechips_vmechip_slave(); the DRAM behind them through the ops.
 *
 * mvmechips_vmechip_master() runs one local cycle and returns how many
 * bytes it moved: a longword to a D16 space, or an unaligned one without
 * MASUAT, takes several calls, as the 68030's dynamic bus sizing would.
 *
 * TIME. Every local cycle is run to completion inside the call, so the
 * time-outs that measure a wait for the bus (ACTO) or a local cycle
 * (LBTO) never see one in an emulator; mvmechips_vmechip_advance() only
 * clocks microseconds while SRESET's SYSRESET* pulse runs.
 *
 * Register offsets are the byte offsets of the $FFFE2000 page (LCSR on
 * odd addresses $01..$1B, GCSR $21..$2F); a read of an address the chip
 * does not drive returns -1.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef MVMECHIPS_VMECHIP_H
#define MVMECHIPS_VMECHIP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MvmechipsVmechip MvmechipsVmechip;

typedef struct {
    void *opaque;
    /* 0 = DTACK*, -1 = BERR*; *val right-aligned, `size` bytes */
    int (*vme_cycle)(void *opaque, uint32_t addr, int am, int size,
                     int write, int iack, uint32_t *val);
    /* the onboard DRAM at `off` for a VMEbus master; -1 = parity error */
    int (*dram_read)(void *opaque, uint32_t off, int size, uint32_t *val);
    int (*dram_write)(void *opaque, uint32_t off, int size, uint32_t val);
} MvmechipsVmechipOps;

typedef struct {
    uint8_t irq_in;             /* VMEbus IRQn*, bit n-1 = level n */
    uint8_t sysfail_in;
    uint8_t wd_fail;            /* the PCC's watchdog on BRDFAIL* */
    uint8_t board_reset;        /* the PCC's reset out */
    uint8_t rba;                /* the PCC's slave base bits */
} MvmechipsVmechipInputs;

typedef struct {
    uint8_t irq_out;            /* the interrupter's IRQn*, bit n-1 = level n */
    uint8_t sysfail_out, sysreset_out, fail_led, rh_reset;
} MvmechipsVmechipOutputs;

/* dram_log2: 22 (4 MB) .. 25 (32 MB); scon: J3 fitted (system controller) */
MvmechipsVmechip *mvmechips_vmechip_new(const MvmechipsVmechipOps *ops,
                                        int dram_log2, int scon);
void mvmechips_vmechip_free(MvmechipsVmechip *v);
/* power_up implies both; sysreset: VMEbus SYSRESET* (else a local reset) */
void mvmechips_vmechip_reset(MvmechipsVmechip *v, int power_up, int sysreset);
void mvmechips_vmechip_set_scon(MvmechipsVmechip *v, int scon);

int mvmechips_vmechip_read(MvmechipsVmechip *v, uint32_t off);
void mvmechips_vmechip_write(MvmechipsVmechip *v, uint32_t off, uint8_t val);

/* the levels the chip requests of the 68030 (through the PCC), bit n-1 */
int mvmechips_vmechip_lirq(MvmechipsVmechip *v);
/* without acknowledging: 1 and the vector if a utility interrupt answers
 * at `level`, 0 if the acknowledge would go to the VMEbus. For a host that
 * must give its CPU the vector before running the acknowledge. */
int mvmechips_vmechip_iack_peek(MvmechipsVmechip *v, int level, uint8_t *vector);
/* the 68030 acknowledges `level` and the PCC passed it on: 0 and the
 * vector, or -1 (bus error: nobody answered) */
int mvmechips_vmechip_iack(MvmechipsVmechip *v, int level, uint8_t *vector);
/* a VMEbus-bound local cycle; *val right-aligned. Returns the bytes moved
 * (1..size) or -1 for a bus error */
int mvmechips_vmechip_master(MvmechipsVmechip *v, uint32_t addr, int fc, int size,
                             int write, uint32_t *val);
/* another master's cycle to this board: 0 DTACK*, -1 BERR*, 1 no answer */
int mvmechips_vmechip_slave(MvmechipsVmechip *v, uint32_t addr, int am, int size,
                            int write, uint32_t *val);

void mvmechips_vmechip_set_inputs(MvmechipsVmechip *v, const MvmechipsVmechipInputs *in);
void mvmechips_vmechip_get_outputs(MvmechipsVmechip *v, MvmechipsVmechipOutputs *out);

void mvmechips_vmechip_advance(MvmechipsVmechip *v, uint64_t ns);
uint64_t mvmechips_vmechip_clocks(const MvmechipsVmechip *v);

#ifdef __cplusplus
}
#endif
#endif
