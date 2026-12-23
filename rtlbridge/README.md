# rtlbridge

The mvmechips chips, verilated, as one static library with a C header
per chip, so an emulator can call them in place of its own models.

```
make            build/libmvmechips.a and build/libmvmechips_models.a
make check      the library's own smoke tests (test_*.c)
```

| Header                 | Model              | Notes                                                                                                                 |
| ---------------------- | ------------------ | --------------------------------------------------------------------------------------------------------------------- |
| `mvmechips_pcc.h`      | `mvme147_pcc`      | time in ns (timer ticks of 6.25 us); DMA through memory and WD33C93 callbacks                                         |
| `mvmechips_vmechip.h`  | `mvme147_vmechip`  | the VMEbus as callbacks; the shim is the backplane (arbiter, IACK daisy chain)                                        |
| `mvmechips_vmechip2.h` | `mvme167_vmechip2` | MVME166/167/187; clocked per BCLK; the VMEbus as callbacks, its own GCSR, LMs and interrupter routed back by the shim |
| `mvmechips_pccchip2.h` | `mvme167_pccchip2` | MVME166/167/187; clocked per BCLK; the CD2401's acknowledge (PIACK) as a callback                                     |
| `mvmechips_memc040.h`  | `mvme167_memc040`  | the straps as a call; RAMEN, base and size for the board's decode                                                     |

`libmvmechips_models.a` is the same without the Verilator runtime, for
an emulator that already links one (qemu-amiga links libamigachips.a).
Each chip is a fragment `<chip>.mk` (see the Makefile's header), as in
retrochips, whose Makefile this is.

The tests check the LIBRARY -- that a call reaches the model as the
header says -- not the chip, which is `tb/`'s business.

## Conventions

* Every function is `mvmechips_<chip>_*`, the object type
  `Mvmechips<Chip>`, so a host can hold any number.
* **Time is the host's.** The PCC takes nanoseconds and makes its own
  timer ticks; the VMEchip runs every local cycle to completion inside
  the call, so its time-outs never see a wait in an emulator.
* A register access is one core clock and is not board time.
* An emulator often has to give its CPU the interrupt vector before the
  CPU acknowledges (QEMU's m68k does): `mvmechips_pcc_iack()` and
  `mvmechips_vmechip_iack_peek()` answer without side effects, and
  `mvmechips_vmechip_iack()` is the acknowledge itself.

## Cost

Measured on this VM by the tests (which print it), with the machine at a
load average of about 40 on 12 cores, so these are upper figures:

| Chip     | Cost                                                                            | At the chip's own rate                                                                             |
| -------- | ------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------- |
| PCC      | 374-433 ns per 6.25 us tick                                                     | 60-69 ms per second of board time: 6-7% of a core                                                  |
| VMEchip  | about 2.5 us per master cycle (4 clocks)                                        | only on VMEbus accesses; nothing while the bus is idle                                             |
| VMEchip2 | 9.5 us per microsecond of board time (25 BCLK clocks), on epyc at a load of ~12 | 950% of a core: far too slow to clock all the time; a host has to wake it for the next timer event |
| PCCchip2 | 8.8 us per microsecond of board time (25 BCLK clocks), the same                 | 880% of a core: the same                                                                           |

QEMU wakes the PCC model only at the next tick-timer roll-over
(`mvmechips_pcc_ns_to_event`) and brings it up to date on every access,
so a guest that waits for its 100 Hz clock costs one wake-up per tick of
that clock, not per 6.25 us.

<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
