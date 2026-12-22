# vmechip.mk - the MVME147 VMEchip (rtl/vmechip/mvme147_vmechip.sv) as
# mvmechips_vmechip.h. SPDX-License-Identifier: GPL-2.0-or-later
MODELS += mvme147_vmechip
SHIMS  += vmechip
TESTS  += test_vmechip
SRC_mvme147_vmechip := $(RTL)/vmechip/mvme147_vmechip.sv
TOP_mvme147_vmechip := mvme147_vmechip
PAR_mvme147_vmechip :=
