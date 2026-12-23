# VMEchip2 (MVME166/167/187)

The VMEbus interface ASIC of the MVME162, MVME166, MVME167 and MVME187:
its local control and status registers (LCSR), the global ones (GCSR),
the tick timers and the watchdog, the local bus interrupter and interrupt
handler, the local bus to VMEbus map decoders, requester, master and
interrupter, the VMEbus slave for its GCSR and location monitors, the
system controller's arbiter and time-outs, and the board's EPROM and SRAM
decoder controls. Not the MVME147's VMEchip ([vmechip.md](vmechip.md)),
which is a different chip. The RTL calls it `mvme167_vmechip2`.

`rtl/mvme167/mvme167_vmechip2.sv` (with `mvme167_tick.sv`, the 32-bit tick
timer it shares with the PCCchip2), testbench `tb/tb_mvme167_vmechip2.cpp`
(209 checks), mutation suite `tb/mutants-mvme167_vmechip2.sh` (43 of 43),
C model `rtlbridge/mvmechips_vmechip2.h`.

**The source is the MVME166/MVME167/MVME187 Single Board Computers
Programmer's Reference Guide (MVME187PG/D3, May 1994)**, chapter 2 and
Tables 1-4 and 1-5, in `/workspace/files/mvme16x-refs/` (fetched with
Daniel's permission, 22 Dec 2026). "PG" below. 167Bug 2.3's accesses
(disassembled on epyc, never committed) settled one layout question.

## The CPU port

The LCSR is 36 longwords at `$FFF40000-$FFF4008F`: "Byte, two-byte and
four-byte read operations are permitted: however, byte and two-byte write
operations are not permitted. Byte and two-byte write operations return a
TEA signal" (PG 2-17). The core refuses such a write and says so on
`werr`; the board ends the cycle with a bus error, and the MPU status
records MLBE (PG 1-60: "An 8- or 16-bit write to the LCSR in the VMEchip2
causes a local BERR*").

The GCSR is eight 16-bit registers at `$FFF40100 + 4n` locally and `$XXY0
+ 2n` on the VMEbus (PG Table 2-4). Each sits in the **low half** of its
local longword: 167Bug reads the revision at `$FFF40102` and the ID at
`$FFF40103`, and sets RST at `$FFF40107`. The high half reads zero
(UNVERIFIED).

## Registers and the page that settled each

Reset classes from line 5 of each register's table: P power-up, S
SYSRESET, L local reset. The core takes the three as `por`, `sysrst` and
`lrst` and resets each field by its own class.

| Off  | Register(s)                                                        | Reset                                   | PG page    |
| ---- | ------------------------------------------------------------------ | --------------------------------------- | ---------- |
| $00  | slave ending/starting address 1                                    | PS                                      | 2-24       |
| $04  | slave ending/starting address 2                                    | PS                                      | 2-24       |
| $08  | slave address translation address/select 1                         | PS                                      | 2-25       |
| $0C  | slave address translation address/select 2                         | PS                                      | 2-26       |
| $10  | ADDER SNP WP (two), slave AM select (two)                          | PS; AM select PSL                       | 2-27..2-30 |
| $14  | master ending/starting address 1 ... $20 4                         | PS                                      | 2-32..2-34 |
| $24  | master address translation address/select 4                        | PS                                      | 2-34, 2-35 |
| $28  | master attributes D16 WP AM, decoders 4..1 in bytes 3..0           | PS                                      | 2-35..2-37 |
| $2C  | GCSR group, board ($F off), EN4-1, I/O control, ROM control        | group/board PS, EN PSL, I1EN I2EN PSL   | 2-37..2-41 |
| $30  | WAITRMW ROM0 TBLSC SRAMS; ROBN DHB DWB LVFAIR LVRWD LVREQL; DMAC 1 | ROM0 1 PSL, DWB PSL, rest PS            | 2-43..2-47 |
| $34  | DMAC control 2                                                     | PS                                      | 2-47..2-49 |
| $38  | DMAC local, VMEbus, byte, table counters ($38-$44)                 | PS                                      | 2-49, 2-50 |
| $48  | IRQ1S IRQC IRQS IRQL; interrupter vector; MPU status; DMAC status  | vector $0F PS, rest PS                  | 2-50..2-53 |
| $4C  | ARBTO; TIMEOFF TIMEON VGTO; VATO LBTO WDTO; prescaler adjust       | adjust $DF P, rest PS                   | 2-54..2-57 |
| $50  | tick timer 1 compare, counter ($54); timer 2 ($58, $5C)            | P                                       | 2-57, 2-58 |
| $60  | board control; watchdog control; tick timer 2 and 1 control        | PURS 1 P, BDFLO 1 PSL, RSWE 1 P, WD PSL | 2-58..2-61 |
| $64  | prescaler counter                                                  | P                                       | 2-61       |
| $68  | local bus interrupter status (R)                                   | PSL                                     | 2-64..2-66 |
| $6C  | local bus interrupter enable                                       | PSL                                     | 2-66..2-69 |
| $70  | software interrupt set (S, bits 15..8)                             | -                                       | 2-69       |
| $74  | interrupt clear (C)                                                | -                                       | 2-70, 2-71 |
| $78  | interrupt levels 1-4 ($78-$84), two 3-bit fields a byte            | PSL                                     | 2-71..2-77 |
| $88  | VBR0 VBR1; MIEN SYSFL ACFL ABRTL GPOEN; GPIOO GPIOI; GPI           | VBR, MIEN PSL                           | 2-77..2-81 |
| $8C  | miscellaneous control                                              | MPIRQEN REVEROM DISSRAM PSL, rest PS    | 2-82, 2-83 |
| $100 | GCSR: revision $01, ID $10                                         | -                                       | 2-87       |
| $104 | GCSR: LM3-0 (1 PS) SIG3-0; RST ISF BF SCON SYSFL                   | LM 1 PS, SIG PS, RST ISF PSL            | 2-87..2-89 |
| $108 | GCSR general purpose registers 0..5 ($108-$11C)                    | PS                                      | 2-89..2-91 |

## What the core does with them

* **The prescaler** (PG 2-61): the low 8 bits of `$64` count BCLK up to
  $FF, are reloaded from the adjust register and the upper 24 bits count
  -- one microsecond when the adjust is 256 - BCLK MHz ($E7 at 25 MHz).
  $FF is refused (PG 2-57). Everything timed below runs from that
  microsecond.
* **The tick timers** (PG 2-12, 2-57..2-61): `mvme167_tick.sv`. A match
  raises an edge interrupt and counts the overflow counter; COC clears the
  counter on the match. A counter that already equals the compare value
  with COC set matches too and is cleared ("when they are equal ... the
  counter is also cleared", PG 2-57): 167Bug's own test (167-Diag PCC2
  TMR1C) holds a compare of 0 at a cleared counter and wants 0 back for
  32768 reads.
* **The watchdog** (PG 2-12, 2-55, 2-59): WDEN, WDCC restarts it, WDTO on
  expiry, WDCS clears that; WDRSE resets the board (WDS/L: SYSRESET or the
  local reset), WDBFE drives BRDFAIL.
* **The local bus timer** (LBTO, PG 2-55): 8, 64 or 256 us, or off. It
  ends a local cycle nobody answers with a TEA and sets MLTO. Two ports
  use it: `lm_*` (a cycle no map decoder claims) and `lb_cycle`/`lb_berr`
  (an onboard device that does not answer: the board's absent MEMC040, a
  32-bit CD2401 access, a PIACK with no interrupt).
* **The interrupter and handler** (PG 2-15, 2-62..2-78): 31 sources in
  Table 2-3's order, which is also their priority (the bit number in
  `$68`). Edge sources set a flip-flop the enable does not clear; the
  status is the flip-flop AND the enable (PG 2-62, 2-66); VMEbus IRQ1-7 are
  level-sensitive. MIEN gates every request. An acknowledge at a level
  answers the highest-priority source there: a local one with its vector
  (VBR0 for LM0..ACFAIL, VBR1 for the software interrupts and the spare),
  a VMEbus one by a VMEbus IACK cycle at **that source's VMEbus level**
  (`iack_vme_lvl`), not the local level it was mapped to.
* **The map decoders and the master** (PG 2-31..2-41): four programmable
  (A31-16 against start and end, AM, D16, WP; the fourth translates A31-16)
  and the two I/O decoders: short I/O at `$FFFF0000` (A16, AM $29/$2D from
  I1SU, D16 or D32 from I1D16) and the F page (`$F0` A24, `$F1-$FE` A32,
  D16, AM from I2SU and I2PD). D16 cycles carry at most two bytes, so a
  longword is two acknowledges (`lm_n`). The requester asks at level 3 the
  first time after SYSRESET (PG 2-45), then at LVREQL; DWB holds the bus,
  DHB says so. VATO times the wait for a grant; the system controller's
  arbiter (PRI or round robin, ARBTO) grants it.
* **The VMEbus interrupter** (PG 2-50, 2-51): IRQL raises IRQn with the
  status/ID of `$48`; the acknowledge releases it (ROAK), clears IRQS and
  raises VIA; IRQC removes it.
* **The VMEbus slave**: an IACK with IACKIN at our level gets our
  status/ID; an A16 cycle (AM $29/$2D) at the group and board address
  reaches the GCSR (board $F disables it, PG 2-38); `$XXF1/3/5/7` are the
  location monitors, which a cycle clears (LM0/LM1 then interrupt) and a 1
  written sets. SIG0-3 are set by a VMEbus master writing 1 and cleared by
  the local processor writing 1 (or CSIGn).
* **The board**: SYSRESET* for at least 200 ms from SRST, the watchdog or
  the RESET switch (system controller only); the local reset from the
  GCSR's RST, the watchdog or the switch (RSWE); BRDFAIL from BDFLO, the
  watchdog or another driver, and SYSFAIL* from BRDFAIL unless ISF; ROM0,
  the ROM size and speeds, SRAMS, DISSRAM and REVEROM exported.

## Gaps (behaviour the chip has and the core does not)

* **The DMA controller's engine.** Its registers store and read back; DEN
  does nothing and no DMAC status bit is ever set.
* **Write posting**, both directions: a posted write runs as a plain one,
  so MWP (the write post error interrupt) never fires.
* **The VMEbus to local bus map decoders' data path**: the registers store,
  but no VMEbus cycle reaches the local bus through them (the slave answers
  only its GCSR, the location monitors and its interrupter's IACK).
* **BLT and D64**, and the IRQ1 broadcast from a tick timer (IRQ1S).
* **ACFAIL's and the ABORT switch's filters** are a plain synchroniser
  and a debounce of DEBOUNCE microseconds (parameter, 4).
* The GPIO pins are levels; nothing models what drives them.
* Fairness (LVFAIR, DFAIR) and release-on-request: with no other master
  they cannot be told from release-when-done.

## 167Bug's own diagnostics

In smol68k's MVME167, `167-Diag> VME2`: REGA passes; REGB, the walking
bit, found the `$34` fault above and is reproduced in the testbench with
167Bug's own exempt table (the in-machine run of it takes over ten seconds
of machine time and was stopped); TMRA and TMRB pass. TMRC to TMRI time out
waiting for a tick timer compare, and that is the board, not this chip:
each counts its wait in poll-loop iterations run uncached from the EPROM,
whose 11-clock cycles (ASPD 0) the MVME167 build does not model -- its
loop measured 1.04 us an iteration where TMRC's count needs 1.11 us and
TMRD's 2.2 us. smol68k `docs/mvme167.md` has the measurement.

## Unverified (modelled, with no document saying it is right)

* **Bits 31..16 of `$34` store and read back** with no function. The PG
  gives DMAC control 2 as bits 15..0 of the longword and says nothing of
  the rest; 167Bug 2.3's walking-bit test (167-Diag VME2 REGB, its exempt
  table at `$FF866AFC`) exempts only bit 12 of `$34`, so on the chip it was
  written against they hold what was written. The testbench walks every
  LCSR longword with that table (the check "LCSR $34").

* The GCSR's high half of each longword reads 0.
* Unused LCSR bits read 0.
* The tick timer's period with COC is `compare` microseconds (the match
  is taken on the microsecond the counter would reach the compare value
  and the counter goes to 0 on it).
* The watchdog's periods are powers of two (512 us = 2^9 .. 64 s = 2^26;
  the table's "1 s" is 2^20 us).
* The prescaler counts up from 0 after a power-up before its first reload
  (its counter's reset value is 0, PG 2-61).
* The edge of an edge-sensitive source is taken on the clock its input
  rises, before any filter the chip has.
* The arbiter's grant and BBSY* take one clock each.
* A VMEbus byte cycle at an even GCSR address is bits 15..8, at the odd
  one 7..0.
