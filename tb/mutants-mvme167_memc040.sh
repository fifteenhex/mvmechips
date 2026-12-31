#!/usr/bin/env bash
# mutants-mvme167_memc040.sh - put MEMC040 defects back; tb_mvme167_memc040
# must fail on each.
#
# The defects a model of this chip is likely to grow: the ID or a strap bit
# in the wrong place, WPB* not inverted, the software reset missed or
# resetting the bus clock too, RAMEN or the base address bits misplaced,
# EXTPEN not gating parity, a register not cleared by RESET*.
#
# SPDX-License-Identifier: GPL-2.0-or-later
set -uo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
. tb/mutlib.sh

MUT_TOP=mvme167_memc040
MUT_TB=tb/tb_mvme167_memc040.cpp
MUT_SRC="mvme167/mvme167_memc040.sv"
MUT_INC="mvme167"
F=mvme167/mvme167_memc040.sv
mut_init

mutate "chip ID \$81" $F '
s = s.replace("3\x27d0: rb = 8\x27h80;", "3\x27d0: rb = 8\x27h81;")'
mutate "WPB* reads the pin, not its complement" $F '
s = s.replace("{2\x27b00, fstrd_in, extpen_in, !wpb_in, msiz_in}", "{2\x27b00, fstrd_in, extpen_in, wpb_in, msiz_in}")'
mutate "FSTRD and EXTPEN swapped" $F '
s = s.replace("{2\x27b00, fstrd_in, extpen_in, !wpb_in, msiz_in}", "{2\x27b00, extpen_in, fstrd_in, !wpb_in, msiz_in}")'
mutate "software reset ignored" $F '
s = s.replace("wire       srst = wr && addr == 3\x27d0 && wb == 8\x27h0f;", "wire       srst = 1\x27b0;")'
mutate "software reset also resets the bus clock" $F '
s = s.replace("if (por) bck <= 8\x27h10;", "if (por || srst) bck <= 8\x27h10;")'
mutate "RESET* resets the bus clock" $F '
s = s.replace("if (por) bck <= 8\x27h10;", "if (por || rst) bck <= 8\x27h10;")'
mutate "RAMEN in bit 1" $F '
s = s.replace("assign ram_en  = r_ram[0];", "assign ram_en  = r_ram[1];")'
mutate "BAD23-22 dropped" $F '
s = s.replace("assign base    = {r_bad, r_ram[7:6]};", "assign base    = {r_bad, 2\x27b00};")'
mutate "EXTPEN does not gate PARINT" $F '
s = s.replace("assign par_int = extpen_in && r_ram[2];", "assign par_int = r_ram[2];")'
mutate "Register 4 defined whatever WPB" $F '
s = s.replace("3\x27d3: rb = !wpb_in ? sts_in : 8\x27h00;", "3\x27d3: rb = sts_in;")'
mutate "bus clock resets to \$19" $F '
s = s.replace("if (por) bck <= 8\x27h10;", "if (por) bck <= 8\x27h19;")'
mutate "a write on another lane lands" $F '
s = s.replace("wire       wr   = cs && we && be[3];", "wire       wr   = cs && we;")'

# ---- the parity decision (p. 4-9) ----
mutate "parity: a read that is not a read cycle counts" $F '
s = s.replace("wire pe_hit = chk_rd && chk_bad;", "wire pe_hit = chk_bad;")'
mutate "parity: a good byte counts" $F '
s = s.replace("wire pe_hit = chk_rd && chk_bad;", "wire pe_hit = chk_rd;")'
mutate "parity: the MPU gets TEA with PARINT set" $F '
s = s.replace("(chk_alt ? par_en : (par_en && !par_int))", "(chk_alt ? par_en : par_en)")'
mutate "parity: the MPU gets no TEA with PAREN alone" $F '
s = s.replace("(chk_alt ? par_en : (par_en && !par_int))", "(chk_alt ? par_en : 1\x27b0)")'
mutate "parity: an alternate master gets TEA with PARINT alone" $F '
s = s.replace("(chk_alt ? par_en : (par_en && !par_int))", "(chk_alt ? (par_en || par_int) : (par_en && !par_int))")'
mutate "parity: an alternate master gets no TEA with PARINT set" $F '
s = s.replace("(chk_alt ? par_en : (par_en && !par_int))", "(chk_alt ? (par_en && !par_int) : (par_en && !par_int))")'
mutate "parity: TEA ignores EXTPEN" $F '
s = s.replace("assign par_tea = pe_hit && (chk_alt ? par_en : (par_en && !par_int));", "assign par_tea = pe_hit && (chk_alt ? r_ram[1] : (r_ram[1] && !r_ram[2]));")'
mutate "parity: an alternate master raises PE*" $F '
s = s.replace("else if (pe_hit && !chk_alt && par_int)", "else if (pe_hit && par_int)")'
mutate "parity: PE* needs PAREN too" $F '
s = s.replace("else if (pe_hit && !chk_alt && par_int)", "else if (pe_hit && !chk_alt && par_int && par_en)")'
mutate "parity: PE* without PARINT" $F '
s = s.replace("else if (pe_hit && !chk_alt && par_int)", "else if (pe_hit && !chk_alt)")'
mutate "parity: PE* lasts one clock short" $F '
s = s.replace("pe_cnt <= ($bits(pe_cnt))\x27(PE_HOLD);", "pe_cnt <= ($bits(pe_cnt))\x27(PE_HOLD - 1);")'
mutate "parity: PE* never ends" $F '
s = s.replace("else if (pe_cnt != \x270) pe_cnt <= pe_cnt - 1\x27b1;", "")'
mutate "parity: the software reset leaves PE* up" $F '
s = s.replace("if (por || rst || srst) pe_cnt <= \x270;", "if (por || rst) pe_cnt <= \x270;")'
mutate "parity: RESET* leaves PE* up" $F '
s = s.replace("if (por || rst || srst) pe_cnt <= \x270;", "if (por || srst) pe_cnt <= \x270;")'

mut_done
