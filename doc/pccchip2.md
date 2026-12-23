# PCCchip2 (MVME166/167/187)

The peripheral channel controller of the MVME166, MVME167 and MVME187:
the board's interrupt handler for its tick timers and every peripheral
(the CD2401's three interrupts, the 82596CA's and its bus error, the
53C710's, the printer's five status lines, the GPIO pin), the CD2401's
interrupt acknowledge (direct, and the pseudo acknowledge PIACK), two
32-bit tick timers, the printer port and the general purpose pin, the
error status of the three local bus masters it supports, and the map
decoder for its own page, the MEMC040, the CD2401, the 82596CA, the
53C710 and the BBRAM. Not the MVME147's PCC ([pcc.md](pcc.md)). The RTL
calls it `mvme167_pccchip2`.

`rtl/mvme167/mvme167_pccchip2.sv` (with `mvme167_tick.sv`), testbench
`tb/tb_mvme167_pccchip2.cpp` (156 checks), mutation suite
`tb/mutants-mvme167_pccchip2.sh` (32 of 32), C model
`rtlbridge/mvmechips_pccchip2.h`.

Source: the MVME187PG/D3 Programmer's Reference Guide (May 1994),
chapter 3 and Table 1-7 ("PG"), as for [vmechip2.md](vmechip2.md).

## The CPU port

64 bytes at `$FFF42000`, repeated through `$FFF42FFF` (Table 3-1);
"accessed as bytes (8 bits), two-bytes (16 bits), or four-bytes (32
bits)" (PG 3-10). The core is byte-laned as the 68040; reads have no side
effects in the chip, except that **a byte read of `$23`, `$25` or `$27`
is a pseudo interrupt acknowledge of the CD2401** with A7-A0 = $01
(modem), $02 (transmit) or $03 (receive) (PG 3-7, 3-27..3-29): the core
says so on `piack`/`piack_addr` and the board returns the CD2401's vector
through `piack_vec`. With nothing posted "the interrupt acknowledge cycle
times out with a TEA if the local bus timer is enabled" -- the VMEchip2's
timer, the board's business.

The map decoder for the other devices on its page (the BBRAM's dynamic
sizing, the CD2401's 8/16-bit port, the 82596CA's PORT and CA, the
53C710, the MEMC040) is the board's (`rtl/mvme167/mv167_machine.sv` in
smol68k).

## Registers and the page that settled each

Reset classes: P power-up, L local reset (PG 3-10).

| Off | Register                                            | Reset          | PG page    |
| --- | --------------------------------------------------- | -------------- | ---------- |
| $00 | chip ID $20 (writes ignored)                        | -              | 3-10       |
| $01 | chip revision $00                                   | -              | 3-11       |
| $02 | general control: DR0 C040 MIEN FAST                 | DR0 V, MIEN PL | 3-11, 3-14 |
| $03 | vector base: IV7-4; reads $0F until written         | $0F PL         | 3-15       |
| $04 | tick timer 1 compare, counter ($08)                 | compare P      | 3-16, 3-17 |
| $0C | tick timer 2 compare, counter ($10)                 | compare P      | 3-17, 3-18 |
| $14 | prescaler count (R), adjust ($15, $FF refused)      | adjust $DF P   | 3-18, 3-19 |
| $16 | tick timer 2 control: OVF COVF COC CEN; $17 timer 1 | PL             | 3-19, 3-20 |
| $18 | GPIO interrupt control: PLTY E/L INT IEN ICLR IL    | PL             | 3-21       |
| $19 | GPIO pin: GPI GPOE GPO                              | PL             | 3-22       |
| $1A | tick timer 2 interrupt control; $1B timer 1         | PL             | 3-22, 3-23 |
| $1C | SCC error status: RTRY PRTY EXT LTO SCLR            | PL             | 3-24       |
| $1D | SCC modem interrupt control: IRQ IEN AVEC IL        | PL             | 3-24, 3-25 |
| $1E | SCC transmit interrupt control                      | PL             | 3-25, 3-26 |
| $1F | SCC receive interrupt control, SC1-0                | PL             | 3-26       |
| $23 | modem PIACK; $25 transmit; $27 receive              | -              | 3-27..3-29 |
| $28 | LANC error status: PRTY EXT LTO SCLR                | PL             | 3-30       |
| $2A | LANC interrupt control: PLTY E/L INT IEN ICLR IL    | PL             | 3-31       |
| $2B | LANC bus error interrupt control, SC1-0             | PL             | 3-32       |
| $2C | SCSI error status                                   | PL             | 3-33       |
| $2F | SCSI interrupt control: IRQ IEN IL                  | PL             | 3-34       |
| $30 | printer ACK interrupt control                       | PL             | 3-35       |
| $31 | printer FAULT interrupt control                     | PL             | 3-36       |
| $32 | printer SEL interrupt control                       | PL             | 3-37       |
| $33 | printer PE interrupt control                        | PL             | 3-38       |
| $34 | printer BUSY interrupt control                      | PL             | 3-39       |
| $36 | printer input status: PINT ACK FLT SEL PE BSY       | -              | 3-40       |
| $37 | printer port control: DOEN INP STB FAST MAN         | PL             | 3-41       |
| $38 | chip speed (factory test; reads 0)                  | -              | 3-42       |
| $3A | printer data, 16 bits                               | x              | 3-42       |
| $3E | interrupt priority level (R)                        | -              | 3-43       |
| $3F | interrupt mask level                                | 7 PL           | 3-44       |

## Interrupts

Fourteen sources, each with its level; the vector is VBR | IV3-0 with
this order, also the priority within a level (PG 3-15): printer BUSY $0
(lowest), PE $1, SELECT $2, FAULT $3, ACK $4, SCSI $5, LANC error $6,
LANC $7, tick timer 2 $8, tick timer 1 $9, GPIO $A, serial modem $B,
receive $C, transmit $D (highest).

* **C040** (PG 3-8, 3-14): set, the chip drives its highest request on
  EIPL; clear, it drives nothing and compares the EIPL inputs, combined
  with its own level, against the mask register for its INT pin ("must be
  exceeded", PG 3-44).
* **MIEN** gates every request, and with MIEN low "all interrupt
  acknowledge cycles to the PCCchip2 are passed on, via the IACKOUT* pin"
  (PG 3-14).
* **The serial sources** reflect the CD2401's IREQ pins qualified by IEN
  (level-sensitive). With AVEC 0 an acknowledge goes to the CD2401 with
  A7-A0 = $01/$02/$03 ("The use of the auto vector mode is not
  recommended", PG 3-7); with AVEC 1 the PCCchip2 answers.
* **The vector before the base is written** is $0F, for every source
  (PG 3-15).
* **Edge and level**: the GPIO, LANC and printer sources follow E/L* and
  PLTY (rising/high, or falling/low; for the printer's ACK* and FAULT*
  pins PLTY low is falling/low of the pin, PG 3-35, 3-36); the tick
  timers and the LANC bus error are edge-sensitive; SCSI and the serial
  sources level-sensitive.

## Gaps (behaviour the chip has and the core does not)

* **The CD2401's DMA interface** (the PCCchip2's local master for the
  CD2401, the SCC retry and error paths): the error status register is
  there, fed by `scc_tea`, but nothing in the core moves data.
* **The 82596CA's bus master support** (the BOFF* handling with GPIO2,
  the conversion of i486 cycles) is the board's; the core has the error
  status and the bus error interrupt.
* **The MC88100 interface beyond INT**: the IACK level registers
  ($FFFE0007..) are the MVME187's and are not decoded.
* **The download ROM** (MVME166): DR0 stores.
* The chip speed register reads 0.

## 167Bug's own diagnostics

In smol68k's MVME167, 167Bug 2.3's `167-Diag> PCC2` passes all 24 of its
tests (registers, both tick timers, the prescaler, GPIO, LANC and printer
interrupts, MIEN, FAST, VBR). Two of them found faults, fixed: TMR1C/TMR2C
(a compare of 0 with COC must hold the counter at 0, `mvme167_tick.sv`)
and FAST (the board, not this chip, had not made a BBRAM cycle 5 or 9
clocks).

## Unverified (modelled, with no document saying it is right)

* Clearing IEN clears an edge-sensitive INT, as ICLR does (the method's
  convention; the manual says only that ICLR clears it).
* An edge is taken only while IEN is set.
* The tick timer's period with COC is `compare` microseconds (as the
  VMEchip2's, `mvme167_tick.sv`). A counter that already equals the
  compare value with COC set is cleared on the next microsecond -- that
  much is settled by 167Bug's own test (167-Diag PCC2 TMR1C/TMR2C: a
  compare of 0 must hold the counter at 0), the timing of it is not.
* The tick timers' counters are cleared by a power-up reset ("x" in the
  manual: not affected by reset).
* A PIACK is a single-byte read of exactly `$23`, `$25` or `$27`; wider
  reads covering them return 0 there.
* The undefined bytes ($20-$22, $24, $26, $29, $2D, $2E, $35, $3C, $3D)
  read 0.
* DR0 resets to 0 on an MVME167 (no download ROM, and the EPROM answers
  the first access, PG 3-11 note).
* The printer strobe's delay and width are 212 or 50 BCLK each (the
  manual: "about one strobe time" before the pulse).
