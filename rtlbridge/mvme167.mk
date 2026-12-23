# mvme167.mk - the MVME166/167/187 chips (rtl/mvme167/) as
# mvmechips_vmechip2.h, mvmechips_pccchip2.h and mvmechips_memc040.h.
# SPDX-License-Identifier: GPL-2.0-or-later
MODELS += mvme167_vmechip2 mvme167_pccchip2 mvme167_memc040
SHIMS  += vmechip2 pccchip2 memc040
TESTS  += test_vmechip2 test_pccchip2 test_memc040
SRC_mvme167_vmechip2 := $(RTL)/mvme167/mvme167_tick.sv $(RTL)/mvme167/mvme167_vmechip2.sv
TOP_mvme167_vmechip2 := mvme167_vmechip2
PAR_mvme167_vmechip2 :=
SRC_mvme167_pccchip2 := $(RTL)/mvme167/mvme167_tick.sv $(RTL)/mvme167/mvme167_pccchip2.sv
TOP_mvme167_pccchip2 := mvme167_pccchip2
PAR_mvme167_pccchip2 :=
SRC_mvme167_memc040  := $(RTL)/mvme167/mvme167_memc040.sv
TOP_mvme167_memc040  := mvme167_memc040
PAR_mvme167_memc040  :=
