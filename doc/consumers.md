# Who uses mvmechips, and how

## QEMU (the qemu-amiga fork)

Branch `intern-mvmechips-20261222` of `/workspace/git/qemu.git` (based on
`intern-amigachips-20261119`). The `mvme147` machine's PCC and VMEchip
devices use `rtlbridge/build/libmvmechips_models.a` when
`MVME147_PCC_RTL` / `MVME147_VMECHIP_RTL` are set; the build finds it
through the `mvmechips_dir` meson option (default
`/workspace/src/mvmechips`). Its `MVME147-RTL-NOTES.md` has the recipes
and the results.

The archive without the Verilator runtime is the one QEMU links, because
libamigachips.a in the same binary carries a runtime. An emulator that
links no other verilated library links `libmvmechips.a` instead.

## Taking retrochips parts

The board's catalogue chips (Z8530, Am7990, WD33C93, MK48T02) are
retrochips', and a board top level here will take them as a submodule,
as macchips does (`/workspace/src/retrochips/doc/consumers.md`):

```
git submodule add /workspace/git/retrochips.git retrochips
make -s -C retrochips srclist B=z85c30
```

The licences fit: both repositories are GPL-2.0-or-later. Module names
cannot collide: everything here is `mvme147_*` or `mvc_*`, everything
there `rc_*` or a part number.

## File lists

Each chip's `rtl/<chip>/block.mk` is the authoritative list of its
sources, in compile order (`make -s srclist B=mvme147_pcc`).

<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
