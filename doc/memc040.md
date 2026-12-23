# MEMC040 (MVME166/167/187)

The parity DRAM controller on the MVME166/167/187's memory mezzanine, as
its eight registers see it: the chip ID with its software reset, the
revision, the memory configuration from its strap pins, the alternate
status and control registers, the base address, the RAM control (RAMEN,
parity, write wrong parity, snoop wait, DMCTL) and the bus clock. The
RTL calls it `mvme167_memc040`.

`rtl/mvme167/mvme167_memc040.sv`, testbench `tb/tb_mvme167_memc040.cpp`
(43 checks), mutation suite `tb/mutants-mvme167_memc040.sh` (12 of 12), C
model `rtlbridge/mvmechips_memc040.h`.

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

## Gaps

* **The DRAM itself, its refresh and its parity**: the memory is the
  board's (host memory, in smol68k's MVME167), so PAREN, PARINT and WWP
  store and are exported and nothing checks or corrupts parity; no TEA
  and no parity interrupt are ever raised.
* The FASTREAD timing difference and SWAIT's wait for MI* are timing,
  which the board's memory does not model.

## Unverified

* The three lanes other than D31-24 read $00 (the chip does not drive
  them; what the board's bus then reads is not said).
* Register 4 reads $00 when WPB* reads 0 (it is "only defined" otherwise).
* The revision is 0 (the manual's reset column; a real board's part may
  report another level).
