/*
 * mvmechips_memc040.h - the MVME166/167/187's MEMC040
 * (rtl/mvme167/mvme167_memc040.sv), verilated, as a C object.
 *
 * ACCESSES are offsets 0..0x1f of one MEMC040's page; the registers are
 * the first byte of each longword (D31-24), so a byte access at 4n is
 * register n. The board's straps (memory size, FASTREAD, EXTPEN, WPB) are
 * set with mvmechips_memc040_straps(); the decode the board needs (RAMEN,
 * the base, the size) comes from mvmechips_memc040_state().
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef MVMECHIPS_MEMC040_H
#define MVMECHIPS_MEMC040_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MvmechipsMemc040 MvmechipsMemc040;

typedef struct {
    uint8_t ram_en;         /* RAMEN */
    uint32_t base;          /* BAD31-22 as an address, low bits as the size ignores them */
    uint32_t size;          /* bytes, from MSIZ */
    uint8_t par_en, par_int, wwp, swait, dmctl;
    uint8_t bck;            /* the Bus Clock Register */
} MvmechipsMemc040State;

/* msiz: 0 4MB .. 5 128MB; wpb: the pin's level (1 on the MVME166/167/187) */
MvmechipsMemc040 *mvmechips_memc040_new(int msiz);
void mvmechips_memc040_free(MvmechipsMemc040 *p);
void mvmechips_memc040_straps(MvmechipsMemc040 *p, int msiz, int fstrd, int extpen, int wpb);
/* power_up: POR* as well as RESET* (only POR* sets the bus clock to $10) */
void mvmechips_memc040_reset(MvmechipsMemc040 *p, int power_up);
uint32_t mvmechips_memc040_read(MvmechipsMemc040 *p, uint32_t off, int size);
void mvmechips_memc040_write(MvmechipsMemc040 *p, uint32_t off, int size, uint32_t val);
void mvmechips_memc040_state(MvmechipsMemc040 *p, MvmechipsMemc040State *s);

#ifdef __cplusplus
}
#endif
#endif
