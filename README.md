# mvmechips

SystemVerilog recreations of the **custom chips of Motorola's MVME147**
VME CPU board: the **PCC** (Peripheral Channel Controller) and the
**VMEchip**. The board's catalogue parts (Z8530, Am7990, WD33C93,
MK48T02) are retrochips' business; this repository will take them from
there when it builds the whole board.

It follows the method of amigachips, macchips and retrochips: for every
chip a tested synchronous core, a testbench whose every expectation
comes from a document (or, here, from the board in the rack), a
mutation suite that proves the testbench can fail, a C model an emulator
can link (`rtlbridge/`), and a doc that keeps gaps (missing behaviour)
apart from unverified facts (modelled behaviour nothing confirms) and
says which document settled each register.

## State

| Chip    | Function                                                                | Core | Testbench  | Mutants  | Area (yosys)          | Pads | Pinout           | Bridge | Doc                              |
| ------- | ----------------------------------------------------------------------- | ---- | ---------- | -------- | --------------------- | ---- | ---------------- | ------ | -------------------------------- |
| PCC     | interrupts, tick timers, watchdog, SCSI DMA, printer, switches, control | yes  | 199 checks | 64 of 64 | 3718 cells, 380 flops | no   | gap: no document | yes    | [doc/pcc.md](doc/pcc.md)         |
| VMEchip | LCSR/GCSR, master, slave, handler, interrupter, system controller       | yes  | 230 checks | 76 of 76 | 2723 cells, 426 flops | no   | gap: no document | yes    | [doc/vmechip.md](doc/vmechip.md) |

The figures are the last runs' (`make check`, `make mutants`, `make
area`); `doc/roadmap.md` says what is next.

**Both run inside QEMU**: the `mvme147` machine of the qemu-amiga fork
(branch `intern-mvmechips-20261222` of `/workspace/git/qemu.git`) uses
them in place of its C models when `MVME147_PCC_RTL` and
`MVME147_VMECHIP_RTL` are set (`MVME147-RTL-NOTES.md` there). With them:

* **147-Bug 2.5's own diagnostics pass**: 147-Diag's `PCC` functionality
  test (registers, both tick timers at levels 1-7, the watchdog, the
  software interrupts) and its `VMEGA` test. With the C models both fail.
* **147-Bug reads the rack board's LCSR**: as not system controller,
  `md fffe2000` after 147-Bug's set-up reads the bytes the rack MVME147
  read under Linux in thirteen places of fourteen (the fourteenth differs
  in BRDFAIL only).
* **Linux (the VME track's vmlinux-vc1) boots to /init**, through the SCSI
  scan the C models never finish, because the RTL PCC routes the WD33C93's
  interrupt.

## Sources

The MVME147S User's Manual (MVME147S/D3, 2000), the MVME147
Installation and Use manual (VME147A/IH1, 1996) and the 147Bug manuals,
in `/workspace/files/mvmechips-refs/`, fetched from bitsavers with
Daniel's permission. The schematics (SIMVME147) are not there, so there
is no pin table. Linux's MVME147 code (the VME track,
`intern-vme-current-20261126`) says what software writes, and the rack
MVME147's register dumps are the one measurement.

## Building and testing

Needs `verilator` (5.x) and `yosys`.

```
make check      lint, then every testbench
make mutants    put known defects back; every one must fail its testbench
make area       yosys cell and flop counts
make pins       the pin-table extractions (there are none: no document)
make -C rtlbridge check    the C library and its smoke tests
```

## Licence

**GNU General Public License version 2 or later** (GPL-2.0-or-later); see
`LICENSE` and the SPDX line in every file. "Or later" so that the chips
can be built together with retrochips' parts and into QEMU. Nothing is
copied from amigachips (GPL-2.0-only); the build and mutation machinery
came from retrochips.

<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
