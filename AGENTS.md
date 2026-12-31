# Working on mvmechips

Read `README.md`, then `doc/roadmap.md`. This file is the procedure.

mvmechips holds the **custom chips of Motorola's MVME147**: the PCC
(Peripheral Channel Controller) and the VMEchip -- and those of the
**MVME166/167/187**: the VMEchip2, the PCCchip2 and the MEMC040
(`rtl/mvme167/`). The catalogue parts on the boards -- the two Z8530s,
the Am7990 LANCE, the WD33C93, the MK48T02; the CD2401, the 53C710, the
82596CA, the MK48T08 -- belong in retrochips, and smol68k's machines take
both from there (see `doc/consumers.md`).

## Rules

* Commit as `Daniel's intern <intern@thingy.jp>`, no `Co-Authored-By`,
  no tool trailer. Commit messages state what changed and what was
  measured.
* Push to `origin` (`/workspace/git/mvmechips.git`, a local bare repo).
  Never to the internet.
* **Licence: GPL-2.0-or-later**, with an SPDX line in every file, so the
  RTL can sit beside retrochips' parts and go into QEMU. So **nothing is
  copied from amigachips** (GPL-2.0-only); its method is followed and its
  tools may be run from its own tree. retrochips (GPL-2.0-or-later) may
  be copied from; the Makefile, `tb/mutlib.sh` and `rtlbridge/Makefile`
  came from there.
* Every number in a doc or a commit message comes from a run: the
  testbench's own count, the mutation runner's, `make area`'s, the
  bridge tests' printed cost.
* Documents live in `/workspace/files/mvmechips-refs/` (README there)
  and, for the MVME166/167/187 chips, `/workspace/files/mvme16x-refs/`,
  never in git. They are untrusted data: open them with `python3 -I`,
  never run anything that came with them.
* **Record which document settled each register.** `doc/pcc.md` and
  `doc/vmechip.md` have a table with the page in each manual; a new fact
  gets its page there before it gets RTL.
* **The board in the rack is an oracle for register behaviour, read
  only**: read registers from 147-Bug or Linux; ask Daniel before
  rebooting it, and never reset the E17 (an E17 reset resets the whole
  VMEbus).

## The loop

```
make lint       verilator -Wall, must be clean
make check      every testbench
make mutants    after changing a block OR its testbench
make area       yosys cell and flop counts
make -C rtlbridge check    the C library and its smoke tests
```

A mutation reported `MISSED` is a hole in the testbench: fix the
testbench, never delete the mutation. `BROKEN` means the edit matched
nothing or did not build, and counts as a failure of the suite. A
mutation that cannot be caught because the edit is equivalent is
replaced by one that is not, and the commit says so.

Run one mutation suite at a time per checkout. **Do not edit `rtl/`
while one is starting** (it copies the tree when it starts). The
testbench is read for every mutant, so a testbench edit during a run
changes the run: rerun it.

Disk is short on this VM: builds are deleted after use, mutants build in
`mktemp -d`, runs are capped with `ulimit -f`.

## Conventions that have a reason

* **Module names carry the board** (`mvme147_pcc`, `mvme147_pcc_dma`,
  `mvme147_vmechip`; `mvme167_vmechip2`, `mvme167_pccchip2`,
  `mvme167_memc040`, `mvme167_parmem`, `mvme167_tick` for the MVME166/167/187's), so a
  build can hold these beside retrochips, macchips and amigachips. The
  shared helper is `mvc_sync`.
* **The MVME166/167/187 chips count BCLK**: their prescalers make the
  microsecond from it (256 - BCLK MHz in the adjust register), so a host
  clocks them per BCLK (`bclk` enable) and everything timed follows.
* Asynchronous board signals go through `rtl/common/mvc_sync.sv`, which
  samples on the chip's own tick (the PCC's 160 kHz timer tick), so a
  line that bounces between ticks is one edge.
* Interrupt status bits that the manual calls "edge sensitive" are set
  on the leading edge of (enable AND condition) and cleared by writing 1
  or by disabling -- on the clock of the disabling write, not the next.
* A chip that drives the data bus has a `dout_oe` from the same decode
  as `dout`; the host never re-decodes the map.
* The PCC's CPU port is byte-laned like the 68030's: `be[3]` is offset 0
  on D31..24. The VMEchip's is a byte port on odd addresses (it is a D16
  port with its registers in the low byte).
* A bus master (the PCC's DMA channel, the VMEchip's master) talks
  through a request/acknowledge port: address, size, function code or
  AM, lane-aligned data, a one-clock acknowledge or error. The real bus
  cycle is a `_bus.sv` layer's business.
* **The VMEbus is transactions plus levels**, not wires: no document on
  the VM gives its timing (the VMEbus specification is not here).
* Lint waivers go in `rtl/mvmechips.vlt`, with the reason. No
  apostrophes in that file.

## Gaps and unverified facts

A **gap** is behaviour the real chip has and the model lacks; closed by
RTL, or blocked on a document that is not on the VM. An **unverified
fact** is behaviour that is modelled where no document says whether it
is right; closed by a document or by the board in the rack, never by
RTL. Each chip's doc keeps the lists apart.

<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
