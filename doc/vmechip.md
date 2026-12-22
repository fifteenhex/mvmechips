# VMEchip (MVME147)

The MVME147's VMEbus interface ASIC: local and global control and status
registers, the VMEbus master (address modifiers, D16/D32, write posting,
the requester), the slave for the onboard DRAM and the GCSR with its
location monitors, the interrupt handler and the utility interrupts, the
interrupter, and the system controller functions. Not the VMEchip2 of the
MVME162/166/167, which is a different chip. The RTL calls it
`mvme147_vmechip`.

`rtl/vmechip/mvme147_vmechip.sv`, testbench `tb/tb_mvme147_vmechip.cpp`,
mutation suite `tb/mutants-mvme147_vmechip.sh`, C model
`rtlbridge/mvmechips_vmechip.h`. Sources as in [pcc.md](pcc.md) (D3, IH1,
RACK).

## Local registers (LCSR) and the document that settled each

At `$FFFE2000 + offset`, odd addresses, a D16 port (D3 Table 3-4). "Any"
= cleared by any reset; "SYS" = by SYSRESET* only.

| Off | Register                 | Bits                                               | Reset                                     | D3 page    | IH1 page   |
| --- | ------------------------ | -------------------------------------------------- | ----------------------------------------- | ---------- | ---------- |
| $01 | System controller config | - - - - ROBIN BRDFAIL SRESET(W) SCON(R)            | BRDFAIL 1 any; ROBIN 0 SYS                | 4-23, 4-24 | 4-37       |
| $03 | VMEbus requester config  | DWB DHB(R) RONR RWD RNEVER - RQLEV1..0             | any: 0, RQLEV 11                          | 4-24, 4-25 | 4-38, 4-39 |
| $05 | Master configuration     | DDTACK 020 MASWP CFILL MASUAT MASA16 MASA24 MASD16 | SYS 0                                     | 4-25..4-28 | 4-40..4-42 |
| $07 | Slave configuration      | SLVEN - SLVWP - - - - SLVD16                       | SYS 0                                     | 4-28, 4-29 | 4-43       |
| $09 | Timer configuration      | - ARBTO VBTO1..0 ACTO1..0 LBTO1..0                 | any: LBTO, ACTO 11; SYS: VBTO 10, ARBTO 1 | 4-29, 4-30 | 4-44, 4-45 |
| $0B | Slave address modifier   | SUPER USER EXTED STND SHORT BLOCK PRGRM DATA       | SYS 0                                     | 4-30, 4-31 | 4-46, 4-47 |
| $0D | Master address modifier  | AMSEL - AM5..0                                     | SYS 0                                     | 4-32       | 4-48       |
| $0F | Interrupt handler mask   | IEN7..1 -                                          | any 0                                     | 4-32       | 4-49       |
| $11 | Utility interrupt mask   | WPERREN SFIEN SIGHEN LM1EN IACKEN LM0EN SIGLEN -   | any 0                                     | 4-33, 4-34 | 4-50, 4-51 |
| $13 | Utility interrupt vector | UVB7..3 UID2..0(R)                                 | any 0                                     | 4-34, 4-35 | 4-52, 4-53 |
| $15 | Interrupt request        | - - - - - IL2..0                                   | SYS 0                                     | 4-35, 4-36 | 4-54, 4-55 |
| $17 | VMEbus status/ID         | D07..D00                                           | SYS $0F                                   | 4-37       | 4-56       |
| $19 | Bus error status (R)     | - - - - RMCERR VBERR ACTO LBTO; a read clears      | -                                         | 4-37       | 4-57       |
| $1B | GCSR base configuration  | - - - - GCSRA7..4                                  | SYS $F                                    | 4-37, 4-38 | 4-58       |

## Global registers (GCSR)

Locally at `$FFFE2021..$FFFE202F`; from the VMEbus at supervisor short
I/O `$00X1..$00XF` where X is GCSRA7..4 ($F: not mapped). D3 4-39..4-42,
IH1 4-59..4-66; IH1 adds the access columns quoted here.

| Off | Register    | Bits                                 | 68030                   | VMEbus                  | Reset     |
| --- | ----------- | ------------------------------------ | ----------------------- | ----------------------- | --------- |
| $21 | Global 0    | LM3..0, CHIPID3..0 = %0001           | R (LM: write 1 sets)    | R                       | LM: SYS 1 |
| $23 | Global 1    | R&H SCON ISF BRDFAIL - - SIGHP SIGLP | R/W R R/W R - - R/C R/C | R/W R R/W R - - R/S R/S | SYS 0     |
| $25 | Board ID    | BRDID7..0                            | R/W                     | R                       | SYS 0     |
| $27 | GP CSR 0    | 8 bits                               | R/W                     | R/W                     | SYS $FF   |
| $29 | GP CSR 1..4 | 8 bits each, at $29 $2B $2D $2F      | R/W                     | R/W                     | SYS 0     |

## The rack board's LCSR

Read on the MVME147 in the rack under Linux after 147-Bug
(`avme352-handoff.md`, 2026-11-23): `$01..$1B = f0 47 00 de c8 f3 40 ff
01 61 f8 0f f0 ff`. Decoded against the tables above:

| Off | Read | Decoding                                                             |
| --- | ---- | -------------------------------------------------------------------- |
| $01 | f0   | bits 7..4 read 1; not system controller; BRDFAIL cleared by 147-Bug  |
| $03 | 47   | DHB (it held the bus, release on request); bit 2 reads 1; level 3    |
| $05 | 00   | master configuration clear                                           |
| $07 | de   | SLVEN; bits 6 and 4..1 read 1                                        |
| $09 | c8   | bit 7 reads 1; ARBTO; VBTO 00; ACTO 10; LBTO 00 (147-Bug writes $48) |
| $0B | f3   | SUPER USER EXTED STND, PRGRM DATA                                    |
| $0D | 40   | bit 6 reads 1                                                        |
| $0F | ff   | every level handled; bit 0 reads 1                                   |
| $11 | 01   | no utility interrupts; bit 0 reads 1                                 |
| $13 | 61   | UVB $60; UID = A3..A1 of $13 = %001, as IH1 4-52 says                |
| $15 | f8   | no request; bits 7..3 read 1                                         |
| $17 | 0f   | the SYSRESET value                                                   |
| $19 | f0   | bits 7..4 read 1                                                     |
| $1B | ff   | GCSR not mapped; bits 7..4 read 1                                    |

**The same dump from 147-Bug under QEMU with this core** (as not system
controller, `MVME147_SCON=0`, `md fffe2000:20;b` after 147-Bug 2.5's
initialisation): `F4 47 00 DE C8 F3 40 FF 01 61 F8 0F F0 FF` -- the
rack's bytes in thirteen places of fourteen, and in the fourteenth all
but BRDFAIL (below).

So **the unused bits read 1**, which the core reproduces; the testbench
sets the same contents and compares all fourteen bytes. 147-Bug 2.5
agrees: where it saves these registers ($FF810462) it masks exactly
those bits off -- `andib #$FE` after reading $0F and $11, `#$F8` after
$13 (the UID bits), `#$0F` after $1B. Also measured
there (`vme-irq-handoff.md`): writing 0 to $15 withdraws a pending
request; $15 reads `f8 | level` while pending and `f8` once acknowledged
(release on acknowledge); the vector written to $17 is the one an IACK
returns; every level of the handler works.

## Where the documents disagree, and what the core does

| Question                     | What the documents say                                                                                                                                               | Core                                                                                                         |
| ---------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------ |
| $01 and reset                | IH1 4-37: "These bits are not affected by reset"; the same page's bits: BRDFAIL "set by any reset", SRESET "cleared by any reset", ROBIN "cleared by SYSRESET"       | the per-bit text                                                                                             |
| LM3..0 writable by the 68030 | IH1 4-60 table: R from both sides; D3 4-39 and IH1 text: "set ... when software writes a 1 to it"                                                                    | the text                                                                                                     |
| ACTO periods                 | D3 4-30, IH1 4-44: 102 us, 1.6 ms, 51 ms; D3 5-4: "102 us, 1.6 us, 51 us"                                                                                            | the register description                                                                                     |
| Arbitration time-out         | D3 4-30: 410 us; D3 5-3: "410 s"                                                                                                                                     | 410 us                                                                                                       |
| The register page            | D3 Table 3-4: "$FFFE2020-$FFFE27FF VMEchip registers (repeated)"; Table 4-10 puts the GCSR at $2021..$202F                                                           | the core decodes $00..$2F; the bridge mirrors every 64                                                       |
| A24 window at $F0000000      | D3 Table 3-3: $F0000000-$F0FFFFFF is VMEbus A24 D16; Table 4-5 makes a standard AM only below $01000000                                                              | $F0xxxxxx is A24 too, VMEbus address = the low 24 bits (the rack's 147-Bug reaches A24 $C00000 at $F0C00000) |
| Location monitor DTACK*      | D3 4-40: "The MVME147S module that executes the location monitor cycle generates the DTACK"; IH1 4-61: "The VMEbus master that executes ... must generate the DTACK" | the monitoring chip does not answer                                                                          |

## Gaps (behaviour the real chip has and this core does not)

* **The VMEbus as signals.** Master and slave are transaction ports
  (address, AM, size, data; DTACK or BERR), arbitration and interrupt
  lines are levels. AS*/DS0*/DS1*/LWORD*, the data transfer bus timing,
  BBSY*/BCLR* timing and the 150 ns / 200 ns RONR timings are not
  modelled: they need the VMEbus specification (ANSI/VITA 1, IEEE 1014),
  which is not on the VM. Blocked on a document.
* **The 68030 bus cycle** (AS*, DS*, DSACK*, RMC*, the cache inhibit),
  as for the PCC. Work not done.
* **Read-modify-write cycles** (RMC, multiple-address RMC with the PCC's
  WAITRMC, RMCERR "should be ignored"). Work not done.
* **SLVWP write posting's error path** (a parity error on a posted DRAM
  write has nowhere to go) and **MASWP posting depth** (one deep here).
  Not documented. Blocked on a document.
* **SYSCLK** (16 MHz driver) is a clock, not modelled.
* **DDTACK, 020, CFILL** are stored and read back; the manuals say only
  how they must be set. Blocked on a document.
* **Pads and pinout**: no pin table on the VM (SIMVME147 is not on
  bitsavers). Blocked on a document.

## Unverified facts (modelled; no document says whether it is right)

* GR1 bits 3..2 read 1, like the LCSR's unused bits (measured only for
  the LCSR).
* Even addresses and $1D/$1F are not driven; the QEMU bridge returns $FF.
* The utility interrupt flags of the chip's own (IACK, WPBERR) are
  latched whatever the mask, and cleared by the 68030's acknowledge of
  their level. SIGLP and SIGHP are not cleared by the acknowledge (D3
  4-40 says "remains until the MC68030 writes a 1").
* The handler runs a VMEbus IACK cycle for any level that is not a
  utility interrupt, whatever IEN says.
* The arbiter: round robin rotates downwards from the last grant; BCLR*
  goes up for any request above the owner's level; a grant stays out
  until BBSY*; ARBTO drops the grant and pulses BBSY* for one clock.
* SRESET's SYSRESET* pulse is `SRESET_US` (default 200 ms, the VMEbus
  minimum, which the manual does not give) and is driven whether or not
  the board is system controller.
* SYSFAIL* follows the BRDFAIL* line (BRDFAIL bit or the PCC's
  watchdog), under ISF.
* The DRAM decoder (Table 4-2 with the PCC's RBA bits) is in this chip;
  the manual names a "VMEbus map decoder" without saying where it is.
  RBA rows 30 and 31, and rows 28/29 with less than 16 MB, respond to
  nothing. The short (A16) AM codes never reach the DRAM.
* Posted writes are acknowledged at once with SLVEN clear and wait for
  DHB with it set (D3 4-27 says so); a posted write that never gets the
  bus waits forever (no ACTO).
* Time-out counts start the clock after the request is seen.
* Under QEMU, 147-Bug 2.5 leaves BRDFAIL set (`md fffe2001` reads F5 with
  SCON); the rack board read it clear after its own boot chain (147-Bug,
  then the boot loader and Linux). Which of them clears it is not
  established, so whether the chip or the firmware path differs is open.

<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
