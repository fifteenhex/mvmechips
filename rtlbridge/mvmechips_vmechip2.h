/*
 * mvmechips_vmechip2.h - the MVME166/167/187's VMEchip2
 * (rtl/mvme167/mvme167_vmechip2.sv), verilated, as a C object an emulator
 * can drive.
 *
 * TIME IS THE HOST'S. mvmechips_vmechip2_advance() says how many
 * nanoseconds of board time have passed; the shim clocks the core once per
 * BCLK (bclk_hz, 25 MHz on an MVME167), because the prescaler counts BCLK
 * and the tick timers, the watchdog and every time-out run from it.
 *
 * ACCESSES to the LCSR ($00-$8C) and the GCSR ($100-$11C, each 16-bit
 * register in the low half of its longword) are big-endian, size 1, 2 or
 * 4, the value right-aligned. An LCSR write of 1 or 2 bytes is refused:
 * mvmechips_vmechip2_write() returns -1 (a TEA on the board) and changes
 * nothing.
 *
 * THE VMEbus IS THE HOST'S, as transactions: the chip's master cycles reach
 * vme_cycle() with the VMEbus address, AM and size its map decoders chose;
 * an IACK cycle is the same call with iack set and the level in address
 * bits 3..1, answered with the status/ID. The shim is the rest of the
 * backplane: the chip's own arbiter grants it when it is system
 * controller, and an A16 cycle to its own GCSR or location monitors, or an
 * IACK at a level its own interrupter drives, goes back into its own slave
 * port, as on a backplane with this board in slot 1. Other masters' cycles
 * come in through mvmechips_vmechip2_slave().
 *
 * mvmechips_vmechip2_master() runs one local cycle to the chip (anything
 * the board's own decode did not claim) and returns how many bytes it
 * moved: a longword to a D16 space takes two calls. A cycle no decoder
 * claims ends, as on the board, in the local bus time-out: the call runs
 * the chip until LBTO fires and returns -1.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef MVMECHIPS_VMECHIP2_H
#define MVMECHIPS_VMECHIP2_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MvmechipsVmechip2 MvmechipsVmechip2;

typedef struct {
    void *opaque;
    /* 0 = DTACK*, -1 = BERR*, 1 = nobody (the global time-out decides);
     * *val right-aligned, `size` bytes */
    int (*vme_cycle)(void *opaque, uint32_t addr, int am, int size,
                     int write, int iack, uint32_t *val);
} MvmechipsVmechip2Ops;

typedef struct {
    uint8_t irq_in;             /* other boards' VMEbus IRQn*, bit n-1 = level n */
    uint8_t sysfail_in, acfail_in;
    uint8_t abort_sw, reset_sw, ext_irq, brdfail_in;
    uint8_t gpio_in, gpi;
    uint8_t mpu_pe;             /* one call: the MPU took a TEA for a parity error */
} MvmechipsVmechip2Inputs;

typedef struct {
    uint8_t ipl;
    uint8_t irq_out;            /* the interrupter's IRQn*, bit n-1 = level n */
    uint8_t sysfail_out, sysreset_out, lreset_out, brdfail;
    uint8_t rom0, rom_size, srams, dissram, reverom;
    uint8_t gpio_out, gpio_oe;
} MvmechipsVmechip2Outputs;

MvmechipsVmechip2 *mvmechips_vmechip2_new(const MvmechipsVmechip2Ops *ops, int scon, uint32_t bclk_hz);
void mvmechips_vmechip2_free(MvmechipsVmechip2 *v);
/* power_up implies sysreset; sysreset implies a local reset */
void mvmechips_vmechip2_reset(MvmechipsVmechip2 *v, int power_up, int sysreset);

void mvmechips_vmechip2_advance(MvmechipsVmechip2 *v, uint64_t ns);

uint32_t mvmechips_vmechip2_read(MvmechipsVmechip2 *v, uint32_t off, int size);
int mvmechips_vmechip2_write(MvmechipsVmechip2 *v, uint32_t off, int size, uint32_t val);

/* the level the chip requests of the 68040 */
int mvmechips_vmechip2_ipl(MvmechipsVmechip2 *v);
/* the acknowledge at `level` the PCCchip2 passed on: 0 and the vector
 * (a local source, or a VMEbus IACK cycle run through vme_cycle), or -1
 * (nobody answered: on the board the local bus timer ends it) */
int mvmechips_vmechip2_iack(MvmechipsVmechip2 *v, int level, uint8_t *vector);
/* a local cycle the board's decode left to the chip; *val right-aligned.
 * Returns the bytes moved (1..size) or -1 for a TEA */
int mvmechips_vmechip2_master(MvmechipsVmechip2 *v, uint32_t addr, int size,
                              int write, uint32_t *val);
/* another master's VMEbus cycle to this board: 0 DTACK*, -1 BERR*, 1 none */
int mvmechips_vmechip2_slave(MvmechipsVmechip2 *v, uint32_t addr, int am, int size,
                             int write, uint32_t *val);
/* the local bus time-out in ns (LBTO), 0 when disabled: what an onboard
 * cycle nobody answers costs before its TEA */
uint32_t mvmechips_vmechip2_lbto_ns(MvmechipsVmechip2 *v);

void mvmechips_vmechip2_set_inputs(MvmechipsVmechip2 *v, const MvmechipsVmechip2Inputs *in);
void mvmechips_vmechip2_get_outputs(MvmechipsVmechip2 *v, MvmechipsVmechip2Outputs *out);
uint64_t mvmechips_vmechip2_clocks(const MvmechipsVmechip2 *v);

#ifdef __cplusplus
}
#endif
#endif
