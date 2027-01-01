# MEMC040 (MVME166/167/187)

The parity DRAM controller on the MVME166/167/187's memory mezzanine, as
its eight registers see it: the chip ID with its software reset, the
revision, the memory configuration from its strap pins, the alternate
status and control registers, the base address, the RAM control (RAMEN,
parity, write wrong parity, snoop wait, DMCTL) and the bus clock. The
RTL calls it `mvme167_memc040`.

`rtl/mvme167/mvme167_memc040.sv`, testbench `tb/tb_mvme167_memc040.cpp`
(83 checks), mutation suite `tb/mutants-mvme167_memc040.sh` (26 of 26), C
model `rtlbridge/mvmechips_memc040.h` (the registers; the parity decision is
RTL only). Its parity storage, `rtl/mvme167/mvme167_parmem.sv`
(`tb/tb_mvme167_parmem.cpp`, 76 checks, `tb/mutants-mvme167_parmem.sh`, 25
of 25), is below.

Source: the MVME187PG/D3 Programmer's Reference Guide (May 1994),
chapter 4 and Table 1-9 ("PG"). The ECC mezzanine's MCECC (chapter 5) is
a different chip and is not here.

## Registers

"eight 8-bit registers that appear only at D31-D24 ... byte, two-byte, or
four-byte accesses may be used interchangeably" (PG 4-4): register n is
the first byte of longword n. The first MEMC040 is at `$FFF43000`, a
second at `$FFF43100`.

| Off | Register             | Bits                                        | Reset            | PG page   |
| --- | -------------------- | ------------------------------------------- | ---------------- | --------- |
| $00 | chip ID              | $80; a write of $0F is a software reset     | -                | 4-5       |
| $04 | revision             | REV7-0                                      | 0                | 4-6       |
| $08 | memory configuration | FSTRD EXTPEN WPB* MSIZ2-0, from strap pins  | -                | 4-6, 4-7  |
| $0C | alternate status     | APD3-0 BPD3-0 (only when WPB* reads 1)      | -                | 4-7       |
| $10 | alternate control    | CPD3-0 DPD3-0                               | 0                | 4-8       |
| $14 | base address         | BAD31-24                                    | 0                | 4-8       |
| $18 | RAM control          | BAD23-22 DMCTL SWAIT WWP PARINT PAREN RAMEN | 0                | 4-8..4-10 |
| $1C | bus clock            | BCK7-0                                      | $10 at POR* only | 4-10      |

The strap pins are inputs (`msiz_in`, `fstrd_in`, `extpen_in`,
`wpb_in`): "These bits reflect the actual states of the Memory Size input
strap pins" (PG 4-6). On the MVME166/167/187 the WPB pin is pulled up for
the write-per-bit DRAMs, so WPB* reads 0. EXTPEN low disables "all parity
checking and parity interrupts". The software reset leaves the bus clock
("configured only at the rising edge of the POR* pin ... unchanged by the
software reset from the Chip ID Register or the RESET* pin", PG 4-10).

The board takes RAMEN, BAD31-22 ("For larger memory sizes, the lower
significant bits are ignored", PG 4-8) and the size, and decides where the
DRAM answers.

## Parity

The chip has no error registers: a parity error is reported by TEA* on
the bus cycle (the VMEchip2 logs it in its MPU status, bit MLPE, "status
lines %10", PG 1-61) or by the PE* interrupt to the VMEchip2 (its external
interrupt, source 27, PG 2-66). PAREN and PARINT choose, EXTPEN enables
(PG 4-9):

| PAREN | PARINT | the MPU            | an alternate master |
| ----- | ------ | ------------------ | ------------------- |
| 0     | 0      | none               | none                |
| 0     | 1      | interrupt (PE*)    | none                |
| 1     | 0      | checked (TEA*)     | checked (TEA*)      |
| 1     | 1      | interrupt (PE*)    | checked (TEA*)      |

The core takes the board's report of a read (`chk_rd`: a read of this
controller's DRAM; `chk_alt`: by an alternate master; `chk_bad`: a byte it
reads holds wrong parity) and says `par_tea` (end the cycle with TEA*,
combinational) or `par_irq` (PE*, a pulse of `PE_HOLD` clocks, 4: no
document gives the width, and the VMEchip2's input is edge sensitive).

WWP "should present wrong parity to the DRAM, to test the parity
generation/checking circuits" (p. 4-9). **`mvme167_parmem`** is the
mezzanine's parity bits as the board needs them: not a bit per byte (the
DRAM is host memory) but the exceptions. Four longwords that hold a byte of
wrong parity are kept, each as its address and a mask of the bytes; a
write clears the bytes it covers and, with WWP, marks them; a read looks at
the bytes it reads. A fifth longword takes the place of the OLDEST one
(`lost` says a bad byte was forgotten: a gap). That is what 167-Diag's RAM PED
needs: it poisons a longword (an unaligned one, so two slots), rewrites ONE
byte of it and goes on to an address 4097 bytes further, leaving up to three
bytes bad behind it as the real DRAM would and never reading them again;
the first version dropped the NEW longword when the table was full, and PED
stopped detecting errors at its fourth address. MEMC1 RAMCNTRL poisons one
byte. The port is one longword at a time, as the memory is, so an access
across a longword is two. 248 LUTs and 127 flops by `synth_xilinx`. The board makes
all the DRAM a hole while WWP is set or a byte is bad, so it sees every
access (smol68k `docs/mvme167.md`, "Parity").

## Gaps

* **The DRAM itself and its refresh**: the memory is the board's (host
  memory, in smol68k's MVME167). Its parity is `mvme167_parmem`'s, above,
  and covers what 167-Diag does; bad bytes older than the last four
  longwords are forgotten, and an alternate master's (DMA) reads and writes
  do not go through it at all in smol68k's board.
* A checked cycle takes one more clock than an unchecked one (p. 4-9): not
  modelled.
* The FASTREAD timing difference and SWAIT's wait for MI* are timing,
  which the board's memory does not model.

## Unverified

* The three lanes other than D31-24 read $00 (the chip does not drive
  them; what the board's bus then reads is not said).
* Register 4 reads $00 when WPB* reads 0 (it is "only defined" otherwise).
* The revision is 0 (the manual's reset column; a real board's part may
  report another level).
* Which bytes of a longword a checked read looks at: the ones the cycle
  reads here (a byte read of a good byte beside a bad one is clean). The
  manual does not say whether the real chip checks the lanes the SIZ lines
  select or all four.
* The width of the PE* pulse (above).
