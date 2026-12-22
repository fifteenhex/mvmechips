# pcc.mk - the MVME147 PCC (rtl/pcc/mvme147_pcc.sv) as mvmechips_pcc.h.
# SPDX-License-Identifier: GPL-2.0-or-later
MODELS += mvme147_pcc
SHIMS  += pcc
TESTS  += test_pcc
SRC_mvme147_pcc := $(RTL)/common/mvc_sync.sv $(RTL)/pcc/mvme147_pcc_timer.sv \
                   $(RTL)/pcc/mvme147_pcc_dma.sv $(RTL)/pcc/mvme147_pcc.sv
TOP_mvme147_pcc := mvme147_pcc
PAR_mvme147_pcc :=
