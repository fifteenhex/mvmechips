# MVME166/167/187 chips: VMEchip2, PCCchip2, MEMC040. SPDX-License-Identifier: GPL-2.0-or-later
BLOCKS += mvme167_vmechip2 mvme167_pccchip2 mvme167_memc040 mvme167_parmem
SRC_mvme167_vmechip2 := rtl/mvme167/mvme167_tick.sv rtl/mvme167/mvme167_vmechip2.sv
SRC_mvme167_pccchip2 := rtl/mvme167/mvme167_tick.sv rtl/mvme167/mvme167_pccchip2.sv
SRC_mvme167_memc040  := rtl/mvme167/mvme167_memc040.sv
SRC_mvme167_parmem  := rtl/mvme167/mvme167_parmem.sv
