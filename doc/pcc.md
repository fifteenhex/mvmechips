# PCC: Peripheral Channel Controller (MVME147)

The MVME147's local ASIC: the board's interrupter and interrupt handler,
the SCSI DMA channel and the WD33C93's bus, two tick timers, the
watchdog, the printer port, the RESET and ABORT switches, AC fail, and
control bits for DRAM parity, the VMEbus slave base and the LANCE's DRAM
window. Motorola gave it no part number in either manual; the RTL calls
it `mvme147_pcc`.

`rtl/pcc/mvme147_pcc.sv` (top), `mvme147_pcc_timer.sv` (one tick timer),
`mvme147_pcc_dma.sv` (the DMA channel). Testbench `tb/tb_mvme147_pcc.cpp`,
mutation suite `tb/mutants-mvme147_pcc.sh`, C model
`rtlbridge/mvmechips_pcc.h`.

## Sources

Both are in `/workspace/files/mvmechips-refs/` (see its README):

| Key  | Document                                                                                          |
| ---- | ------------------------------------------------------------------------------------------------- |
| D3   | MVME147S MPU VMEmodule User's Manual, MVME147S/D3, April 2000 (115 pp.)                           |
| IH1  | MVME147 MPU VMEmodule Installation and Use, VME147A/IH1, May 1996 (226 pp.)                       |
| BUG  | MVME147BUG 147Bug Debugging Package User's Manual (and the 1997 parts 1 and 2)                    |
| RACK | the MVME147 in the rack, read from Linux and 147-Bug (`avme352-handoff.md`, `vme-irq-handoff.md`) |

The D3 supplement (MVME147S/D3A1) replaces only page 1-1 (the model
table); the IH1 supplement (VME147A/IH1A1) changes nothing in the PCC.
Page numbers are the manuals' own (chapter-page), not PDF pages.

## Register map and the document that settled each register

Every register is at `$FFFE1000 + offset`. "Reset" is any board reset
unless it says power-up.

| Off   | Register                    | Bits as modelled                                   | Reset          | D3 page    | IH1 page   |
| ----- | --------------------------- | -------------------------------------------------- | -------------- | ---------- | ---------- |
| $00   | Table address (32)          | 31..2; 1..0 read 0                                 | not affected   | 4-1        | 4-4        |
| $04   | Data address (32)           | 31..0                                              | not affected   | 4-1        | 4-4        |
| $08   | Byte count (32)             | L, 0000, DFC2..0, count 23..0                      | not affected   | 4-3        | 4-5        |
| $0C   | Data holding (32, R)        | the DMA holding register                           | not affected   | 4-3        | 4-5        |
| $10   | Timer 1 preload (16)        | 15..0                                              | not affected   | 4-4        | 4-6        |
| $12   | Timer 1 count (16, R)       | 15..0                                              | (= preload)    | 4-4        | 4-6        |
| $14   | Timer 2 preload (16)        | 15..0                                              | not affected   | 4-4        | 4-6        |
| $16   | Timer 2 count (16, R)       | 15..0                                              | (= preload)    | 4-4        | 4-6        |
| $18   | Timer 1 interrupt control   | IntStat(R/C) - - - IEn IL2..0                      | 0              | 4-5        | 4-7        |
| $19   | Timer 1 control             | Ovf3..0(R) - ClrOvf(W) EnaCnt Enable               | 0              | 4-5, 4-6   | 4-8        |
| $1A   | Timer 2 interrupt control   | as $18                                             | 0              | 4-6        | 4-9        |
| $1B   | Timer 2 control             | as $19                                             | 0              | 4-7        | 4-10       |
| $1C   | AC fail interrupt control   | IntStat(R/C) ACFail(R) - - IEn - - -               | 0              | 4-7        | 4-11       |
| $1D   | Watchdog control            | WdL3..0 WdTO(R/C) WdRst WdClr(W) Enable            | 0; WdTO: below | 4-8        | 4-12       |
| $1E   | Printer interrupt control   | IntStat(R) FaltInt(R/C) ACKInt(R/C) ACKPol IEn IL  | 0              | 4-8, 4-9   | 4-13       |
| $1F   | Printer control             | - - - - InPrim Strobe StbTim Mode                  | 0              | 4-9, 4-10  | 4-14       |
| $20   | DMA interrupt control       | IntStat(R/C) - - - IEn IL                          | 0              | 4-10       | 4-15       |
| $21   | DMA control and status      | DONE 8BitEr TblSizEr DMABEr TWBEr MS/SM* TW Enable | 0              | 4-11       | 4-16       |
| $22   | Bus error interrupt control | IntStat(R/C) - - - IEn - - -                       | 0              | 4-11, 4-12 | 4-17       |
| $23   | DMA status (R)              | Inc4..1 UU UM LM LL                                | 0              | 4-12       | 4-18       |
| $24   | Abort interrupt control     | IntStat(R/C) Abort(R) - - IEn - - -                | 0              | 4-12, 4-13 | 4-19       |
| $25   | Table address FC            | - - - - - TblFC2..0                                | 0              | 4-13       | 4-20       |
| $26   | Serial interrupt control    | IntStat(R) - - Int/Ext* IEn IL                     | 0              | 4-13, 4-14 | 4-21       |
| $27   | General purpose control     | RsDis2..0 MIntEn LbToEn WWPar ParEn1..0            | 0              | 4-14, 4-15 | 4-22, 4-23 |
| $28   | LAN interrupt control       | IntStat(R) - - - IEn IL                            | 0              | 4-15       | 4-24       |
| $29   | General purpose status      | - - - - - - PuReset(R/C) ParErr(R/C)               | power-up: $02  | 4-16       | 4-25       |
| $2A   | SCSI port interrupt control | IntStat(R) RstInt(R/C) SCSIRst(R) RstSCSI IEn IL   | 0              | 4-16, 4-17 | 4-26       |
| $2B   | Slave base address          | LANA25 LANA24 WAITRMC RBA4..0                      | 0              | 4-17..4-19 | 4-27..4-29 |
| $2C   | Software interrupt 1        | IntStat(R, = IEn) - - - IEn IL                     | 0              | 4-19, 4-20 | 4-30       |
| $2D   | Interrupt vector base       | IVB7..4 - - - -                                    | 0              | 4-20       | 4-31       |
| $2E   | Software interrupt 2        | as $2C                                             | 0              | 4-21       | 4-32       |
| $2F   | Revision level (R)          | parameter `REV`, 0                                 | -              | 4-21       | 4-33       |
| $1800 | Printer data (W, $FFFE2800) | PD7..0                                             | not affected   | 4-21, 4-22 | 4-34       |
| $1800 | Printer status (R)          | ACK FAULT SELECT PE BSY BREV1 BREV0 STAT12         | -              | 4-3, 4-22  | 4-35       |

Behaviour beyond the bit tables, with where it is stated:

* **Tick timers** (D3 4-4..4-7): count up every 6.25 us; from $FFFF the
  next tick loads the preload, which is the carry; period
  65536 - preload; Enable low holds the counter at the preload; EnaCnt
  low stops it without changing it; the overflow counter counts every
  roll-over and wraps at 16.
* **Interrupt status bits**: "edge sensitive" for the timers, AC fail,
  abort, DMA and the SCSI reset (set on the leading edge of enable AND
  the condition, cleared by writing 1 or by disabling); "level
  sensitive" for serial and LAN (enable AND the chip's request);
  printer IntStat is the OR of FaltInt and ACKInt; SCSI IntStat is the OR
  of RstInt and the WD33C93's request.
* **Vectors** (D3 4-20, Table 5-2 on 5-17/5-18): IVB7..4 : source id, ids
  0 AC fail, 1 BERR, 2 abort, 3 serial (when Int/Ext* = 1), 4 LANCE,
  5 SCSI port, 6 SCSI DMA, 7 printer, 8 tick 1, 9 tick 2, 10 soft 1,
  11 soft 2. AC fail, BERR and abort are level 7.
* **Interrupt handler** (D3 5-17): "When the PCC detects an interrupt
  acknowledge cycle at the level it is interrupting on, it passes a
  status/id vector. Otherwise, it generates an interrupt acknowledge out
  signal to the VMEchip"; "Within a level, the interrupts from the PCC
  have the highest priority followed by the VMEchip".
* **MIntEn gates everything**: "all interrupts on the MVME147 are
  disabled" (IH1 4-23) and "the master interrupt enable bit in the PCC
  must also be set for VMEbus IRQs to get through" (D3 4-32, 4-33).
* **Watchdog** (D3 4-8, IH1 4-12): counts tick timer 1's roll-overs while
  enabled; WdTO when the count equals the limit; WdRst makes the
  time-out reset the board; a time-out lights FAIL (D3 5-10). IH1 adds
  the recommended sequence: write the control bits with Enable low, then
  again with Enable high.
* **Printer** (D3 4-9): auto mode, a data write is followed after 2 (8) us
  by a 2 (8) us strobe; manual mode, bit 2 is the strobe. ACKInt is the
  leading edge of enable AND the ACK* level ACKPol selects (high for 0,
  low for 1), like AC fail and abort, so selecting the polarity of a
  level ACK* already has is an edge: 147Bug 2.5's PCC test writes $18
  (ACKPol, IEn) with no printer attached and requires $B8 (code at
  $FF801A18). FaltInt is the leading edge of enable AND FAULT* low; the
  same test tolerates it either way.
* **147-Diag's `PCC` test** (BUG part 2, 2-102) is a second witness: it
  writes and reads every register, runs both tick timers at levels 1..7
  (a preload of 0, so 0.41 s a roll-over), the overflow counters, the
  watchdog (limit 14 against tick timer 1 at $FFE0: WdTO within 14 timer
  interrupts) and both software interrupts at levels 1..7. It passes on
  this core in QEMU (`MVME147-RTL-NOTES.md` in the qemu fork).
* **RESET switch**: disabled by RsDis = %101 only (D3 4-15).
* **DMA** (D3 4-10..4-12, 5-7..5-9): see `rtl/pcc/mvme147_pcc_dma.sv`'s
  header. Increments of 1..4 mean a transfer never crosses a longword.
  The CPU and the DMA share the WD33C93's bus, so a CPU access to it
  (`cs_scsi`) holds /DACK off for that clock (`sc_cs`): the chip ignores
  a /DACK that coincides with its /CS and keeps DRQ, and the DMA counted
  that byte again in the next clock -- one byte too many in the holding
  register and the transfer over one byte early. 147-Bug's IOT;T reads
  the chip's status while a transfer runs (unverified that a board does
  not do the same; the manual does not say).
* **Linux** (`arch/m68k/mvme147/`, `drivers/scsi/mvme147.c`, VME track
  `intern-vme-current-20261126`) writes exactly the sequences these
  bits describe: the clock reloads with ClrOvf|EnaCnt|Enable and acks
  with IEn|IntStat|level 4; SCSI DMA is BCNT = count | FC 1, DADR,
  DMACS = Enable | (MS/SM* for writes); the reset path is WDOG $0A then
  $A5 (limit 10, WdRst, Enable).

## Where the documents disagree, and what the core does

| Question                    | What the documents say                                                                                              | Core                                                        |
| --------------------------- | ------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------- |
| What resets WdTO            | D3 4-8: "cleared by power up reset"; IH1 4-12: "cleared by reset"                                                   | D3: power-up only, so the reset it causes does not erase it |
| Table walk, first longword  | D3 5-8: "copies the first longword ... into the table address register"; D3 Table 5-1: it is the data block address | the data address; the table address steps by 8              |
| Printer status bits 2..1    | D3 4-3 summary: BREV1 BREV0; D3 4-22 and IH1 4-35: bit 1 "LOW is always 0", bit 2 not described                     | inputs `brev[1:0]` (the bridge drives 0)                    |
| Printer status itself       | IH1 4-3: "duplicated in the General Control Chip (GCC) and serve their real function there. PCC is only an image"   | modelled in the PCC (the MVME147S manual has no GCC)        |
| Slave base, RBA rows 16..29 | D3 Table 4-2 (4-17/4-18) repeats rows 16..20 and stops; D3 Table 3-6 (3-9/3-10) and IH1 Table 4-2 have all 30 rows  | the complete table (in the VMEchip, which decodes it)       |
| The register page mirror    | D3 Table 3-4: "$FFFE1030-$FFFE17FF PCC registers (repeated)", period not given                                      | the core decodes $00..$2F; the QEMU bridge mirrors every 64 |
| Revision level              | D3 4-21: "Initial parts are released as level 0"                                                                    | parameter `REV` = 0; the rack board's value was not read    |

## Gaps (behaviour the real chip has and this core does not)

* **The 68030 bus cycle.** The core's CPU port is synchronous and
  byte-laned; AS*/DS*/DSACK*, the D16 port of the 16-bit registers and
  dynamic bus sizing belong to a `_bus.sv` layer that does not exist yet.
  The MC68030 User's Manual is on the VM (`m68k-docs/nxp-20261202/`), so
  this is work not done, no document missing.
* **DMA to a 16-bit port.** Only an 8-bit acknowledge is an error (D3
  4-11); what the channel does with a 16-bit one (split the longword as
  the 68030 would?) is not said. The core treats it as 32-bit. Blocked on
  a document.
* **The WD33C93's bus shared between the CPU and the DMA.** The core
  passes CPU accesses through and DACKs DMA bytes independently; the
  arbitration between the two is not modelled. Work not done.
* **The PCC's own local bus timer** (LbToEn, D3 4-15): the bit is
  modelled and exported, the timer is not -- its period is in no
  document on the VM ("this bit should be cleared"). Blocked on a
  document.
* **The DRAM refresh timer** (D3 5-11: "at least once every 15.6 us"):
  not modelled; there is no DRAM in a core. Work not done.
* **Parity**: ParEn, WWPar are exported, ParErr is an input; the checker
  itself is board logic the manuals describe only by its modes.
* **Pads and pinout**: no pin table exists on the VM. The MVME147
  schematics (SIMVME147, support information) are not on bitsavers.
  Blocked on a document.

## Unverified facts (modelled; no document says whether it is right)

* Which PCC source answers when two request at the same level: the lowest
  source id (the vector table's order).
* The switch debounce time: `DEBOUNCE` = 4 timer ticks (25 us).
* Bit 7 of the SCSI port register with the port disabled: shows RstInt
  only, not the WD33C93's request.
* A ClrOvf written on the clock of a roll-over wins; the watchdog compare
  uses the cleared count on the clock WdClr is written; the watchdog
  keeps counting after WdTO; a limit of 0 times out at once.
* Unused bits read 0; $FFFE1030..$103F read 0 in the bridge.
* With no printer attached ACK* reads asserted (status bit 7 = 1): what
  147-Diag's PCC test needs, inferred from it, not from a schematic. The
  bridge drives the inputs that way.
* The power-up reset's own reset-out length (the board stretches it).
* A write to DMACS with Enable = 1 while already enabled changes MS/SM*
  and TW but does not restart (D3 5-8 only says how a stopped channel
  restarts).

<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
