# Roadmap

The MVME147's chips and the MVME166/167/187's, how far each has got, and
what is next.

## The MVME166/167/187 (`rtl/mvme167/`)

| Chip     | Registers                    | Testbench  | Mutants  | Where it runs                                 |
| -------- | ---------------------------- | ---------- | -------- | --------------------------------------------- |
| VMEchip2 | LCSR $00-$8C, GCSR $100-$11C | 209 checks | 43 of 43 | smol68k's MVME167 (167Bug 2.3), the rtlbridge |
| PCCchip2 | $00-$3F                      | 156 checks | 32 of 32 | smol68k's MVME167, the rtlbridge              |
| MEMC040  | $00-$1C, parity decision     | 83 checks  | 26 of 26 | smol68k's MVME167, the rtlbridge (registers)  |
| parmem   | wrong-parity bytes (WWP)     | 76 checks  | 25 of 25 | smol68k's MVME167                             |

Next for them: the VMEchip2's DMA controller and its VMEbus-to-local
slave decoders (both registers only today); the PCCchip2's CD2401 DMA
path; the MCECC (PG chapter 5) for an ECC mezzanine; the MVME162's MCchip
(MVME162LXPG, on the VM) for the MVME162. Blocked on documents: any
schematic (the pin tables), the VMEbus specification.

## The board's parts

From the MVME147S User's Manual (D3, chapter 5) and the Linux drivers.
"Here" means this repository; the catalogue parts are retrochips'.

| Part         | What                                       | Where      | State                                                                           |
| ------------ | ------------------------------------------ | ---------- | ------------------------------------------------------------------------------- |
| PCC          | interrupts, timers, SCSI DMA, printer, ... | here       | core, testbench, mutants, bridge, in QEMU                                       |
| VMEchip      | the VMEbus interface                       | here       | core, testbench, mutants, bridge, in QEMU                                       |
| Z8530 (x2)   | four serial ports                          | retrochips | Z85C30 core there (async); not yet instantiated here                            |
| Am7990 LANCE | Ethernet                                   | retrochips | in progress there                                                               |
| WD33C93      | SCSI                                       | retrochips | a candidate there                                                               |
| MK48T02      | clock and 2 KB battery RAM                 | retrochips | a candidate there (M48T08 family)                                               |
| GCC          | "General Control Chip", later MVME147 only | here?      | named once (IH1 4-3: the printer status lives there); no register map on the VM |

## Where each chip stands

| Chip    | Registers settled | Testbench  | Mutants  | Pads | Pinout | QEMU                                 |
| ------- | ----------------- | ---------- | -------- | ---- | ------ | ------------------------------------ |
| PCC     | 48 of 48, + $2800 | 199 checks | 64 of 64 | no   | no     | 147-Diag `PCC` passes; Linux boots   |
| VMEchip | 14 LCSR + 8 GCSR  | 230 checks | 76 of 76 | no   | no     | 147-Diag `VMEGA` passes; Linux boots |

## What is next, in order

1. **The 68030 bus layer** (`_bus.sv`): AS*/DS*/DSACK*, the PCC's D32
   and D16 register ports and the VMEchip's D16 one, RMC. The MC68030
   User's Manual is on the VM. No document missing.
2. **A board top level** that instantiates both chips with retrochips'
   Z85C30 (and the LANCE and a WD33C93 when retrochips has them), as a
   submodule: the PCC's serial interrupt needs the Z8530's vector, which
   QEMU's escc cannot give (the Linux console in QEMU is silent for that
   reason).
3. **QEMU's WD33C93 with a disk**: with a target on the bus the INQUIRY's
   data phase never raises DRQ, so the RTL channel waits (the empty-bus
   scan completes). The WD33C93 is a C model; retrochips' will replace it.
4. **The rack board as an oracle, read-only**: the PCC's revision level
   ($FFFE102F) and the even and unused addresses of both chips, from
   147-Bug's `md`. Nothing that resets it, and never the E17.

## Blocked on documents not on the VM

* **SIMVME147** (the MVME147's support information, schematics and parts
  list): the pin tables and pad types of both chips. Not on bitsavers.
* **The VMEbus specification** (ANSI/VITA 1-1994 or IEEE 1014-1987):
  arbitration and IACK daisy-chain timing, BBSY*/BCLR*, the data transfer
  bus, for a pin-level VMEbus side.
* **Any Motorola specification of the PCC or the VMEchip themselves**
  (the manuals describe the registers, not the chips): the PCC's own
  local bus timer period, the switch debounce time, DMA to a 16-bit port,
  the order among PCC sources sharing a level, what DDTACK/020/CFILL do.
* **The GCC's register map** (the later MVME147's "General Control
  Chip").

<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
