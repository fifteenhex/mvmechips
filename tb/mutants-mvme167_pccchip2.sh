#!/usr/bin/env bash
# mutants-mvme167_pccchip2.sh - put PCCchip2 defects back; tb_mvme167_pccchip2
# must fail on each.
#
# The defects a model of this chip is likely to grow, each a one-line edit
# that would boot a machine and break one driver or one firmware test: the
# timer one microsecond out or not clearing, the overflow counter wrong, the
# prescaler taking $FF, MIEN or C040 not gating, the vector before
# initialisation, the priority order, AVEC inverted, the CD2401's A7-A0
# codes swapped, PIACK on the wrong byte, an edge source made level, the
# polarity of the printer's * pins, the strobe timing, the mask level.
#
# SPDX-License-Identifier: GPL-2.0-or-later
set -uo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
. tb/mutlib.sh

MUT_TOP=mvme167_pccchip2
MUT_TB=tb/tb_mvme167_pccchip2.cpp
MUT_SRC="mvme167/mvme167_tick.sv mvme167/mvme167_pccchip2.sv"
MUT_INC="mvme167"
F=mvme167/mvme167_pccchip2.sv
T=mvme167/mvme167_tick.sv
mut_init

# ---- the tick timers (shared with the VMEchip2) ----
mutate "match a microsecond late (period compare + 1)" $T '
s = s.replace("assign match = en && us && (nxt == compare || (coc && count == compare));", "assign match = en && us && (count == compare);")'
mutate "a counter already at the compare value passes it (167-Diag TMR1C)" $T '
s = s.replace("(nxt == compare || (coc && count == compare))", "(nxt == compare)")'
mutate "a counter at the compare value matches without COC" $T '
s = s.replace("(nxt == compare || (coc && count == compare))", "(nxt == compare || count == compare)")'
mutate "clear-on-compare ignored" $T '
s = s.replace("count <= (match && coc) ? 32\x27d0 : nxt;", "count <= nxt;")'
mutate "overflow counter not cleared by COVF" $T '
s = s.replace("if (ctl_rst || clr_ovf)", "if (ctl_rst)")'
mutate "overflow counter counts every microsecond" $T '
s = s.replace("        else if (match)\n            ovf <= ovf + 4\x27d1;", "        else if (us && en)\n            ovf <= ovf + 4\x27d1;")'

# ---- the prescaler ----
mutate "the prescaler takes \$FF" $F '
s = s.replace("if (we_b[6\x27h15] && wd[6\x27h15] != 8\x27hff) pre_adj", "if (we_b[6\x27h15]) pre_adj")'
mutate "the prescaler reloads with zero" $F '
s = s.replace("pre_cnt <= (pre_cnt == 8\x27hff) ? pre_adj : pre_cnt + 8\x27d1;", "pre_cnt <= (pre_cnt == 8\x27hff) ? 8\x27d0 : pre_cnt + 8\x27d1;")'

# ---- interrupt control ----
mutate "MIEN does not gate the requests" $F '
s = s.replace("        if (mien)\n            for (int i = 0; i < 14; i++)", "        if (1\x27b1)\n            for (int i = 0; i < 14; i++)")'
mutate "C040 clear still drives EIPL" $F '
s = s.replace("assign ipl = c040_r ? own_lvl : 3\x27d0;", "assign ipl = own_lvl;")'
mutate "INT pin at the mask level, not above it" $F '
s = s.replace("assign int_out = !c040_r && mien && (comb_lvl > mask);", "assign int_out = !c040_r && mien && (comb_lvl >= mask);")'
mutate "mask level resets to 0" $F '
s = s.replace("            mask <= 3\x27d7;", "            mask <= 3\x27d0;")'
mutate "the vector before the base is written is the base" $F '
s = s.replace("iack_vec = vbr_init ? {vbr, 4\x27(hit)} : 8\x27h0f;", "iack_vec = {vbr, 4\x27(hit)};")'
mutate "VBR reads \$0F after it is written" $F '
s = s.replace("rb[6\x27h03] = vbr_init ? {vbr, 4\x27d0} : 8\x27h0f;", "rb[6\x27h03] = {vbr, 4\x27hf};")'
mutate "priority: the lowest source wins" $F '
s = s.replace("                    if (src[i] && slv[i] == iack_lvl) hit = i;", "                    if (src[i] && slv[i] == iack_lvl && hit < 0) hit = i;")'
mutate "AVEC inverted" $F '
s = s.replace("else if (hit >= 11 && !scc_ic[(hit == 11) ? 0 : (hit == 12) ? 2 : 1][3]) begin", "else if (hit >= 11 && scc_ic[(hit == 11) ? 0 : (hit == 12) ? 2 : 1][3]) begin")'
mutate "CD2401 transmit and receive codes swapped" $F '
s = s.replace("iack_scc_addr = (hit == 11) ? 8\x27h01 : (hit == 12) ? \x27h03 : \x27h02;", "iack_scc_addr = (hit == 11) ? 8\x27h01 : (hit == 12) ? \x27h02 : \x27h03;")'
mutate "SCC transmit IRQ not qualified by IEN" $F '
s = s.replace("src[13] = scc_irq[1] && scc_ic[1][4];", "src[13] = scc_irq[1];")'
mutate "the SCSI IRQ* taken active high" $F '
s = s.replace("src[5] = !scsi_irq_n && scsi_ic[4];", "src[5] = scsi_irq_n && scsi_ic[4];")'

# ---- PIACK ----
mutate "PIACK transmit on \$24" $F '
s = s.replace("if (rd && addr == 4\x27h9 && be == 4\x27b0100) begin piack = 1\x27b1; piack_addr = 8\x27h02; end", "if (rd && addr == 4\x27h9 && be == 4\x27b1000) begin piack = 1\x27b1; piack_addr = 8\x27h02; end")'
mutate "PIACK on writes too" $F '
s = s.replace("    wire rd = cs && !we;", "    wire rd = cs;")'

# ---- edge-sensitive sources ----
mutate "timer INT level-sensitive (follows the match)" $F '
s = s.replace("                if ((we_b[27 - t] && (wd[27 - t][3] || !wd[27 - t][4])) || !tt_ic[t][3]) tt_int[t] <= 1\x27b0;", "                if ((we_b[27 - t] && (wd[27 - t][3] || !wd[27 - t][4])) || !tt_ic[t][3] || !tt_match[t]) tt_int[t] <= 1\x27b0;")'
mutate "timer ICLR ignored" $F '
s = s.replace("                if ((we_b[27 - t] && (wd[27 - t][3] || !wd[27 - t][4])) || !tt_ic[t][3]) tt_int[t] <= 1\x27b0;", "                if ((we_b[27 - t] && !wd[27 - t][4]) || !tt_ic[t][3]) tt_int[t] <= 1\x27b0;")'
mutate "GPIO edge mode keeps no flip-flop" $F '
s = s.replace("g_stat[i] = g_ctl[i][4] ? g_int[i] : (g_cond[i] && g_ctl[i][3]);", "g_stat[i] = g_cond[i] && g_ctl[i][3];")'
mutate "GPIO polarity ignored" $F '
s = s.replace("g_cond[0] = g_ctl[0][5] ? !gpio_in    :  gpio_in;", "g_cond[0] = gpio_in;")'
mutate "ACK* polarity as the other pins" $F '
s = s.replace("g_cond[2] = g_ctl[2][5] ?  prack_n    : !prack_n;", "g_cond[2] = g_ctl[2][5] ? !prack_n    :  prack_n;")'
mutate "LANC bus error not latched" $F '
s = s.replace("if (lan_berr && lbe_ic[3]) lbe_int <= 1\x27b1;", "if (1\x27b0) lbe_int <= 1\x27b1;")'

# ---- status and the printer ----
mutate "SCC error: LTO and EXT swapped" $F '
s = s.replace("scc_err <= (tea_why == 3\x27d1) ? 4\x27b0001 : (tea_why == 3\x27d2) ? 4\x27b0010 :", "scc_err <= (tea_why == 3\x27d1) ? 4\x27b0010 : (tea_why == 3\x27d2) ? 4\x27b0001 :")'
mutate "printer status: FAULT* not inverted" $F '
s = s.replace("rb[6\x27h36] = {|g_stat[6:2], 2\x27b00, !prack_n, !prfault_n, prsel, prpe, prbsy};", "rb[6\x27h36] = {|g_stat[6:2], 2\x27b00, !prack_n, prfault_n, prsel, prpe, prbsy};")'
mutate "strobe FAST and slow swapped" $F '
s = s.replace("wire [8:0] stb_len = prctl[1] ? 9\x27d50 : 9\x27d212;", "wire [8:0] stb_len = prctl[1] ? 9\x27d212 : 9\x27d50;")'
mutate "strobe without the delay" $F '
s = s.replace("else if (pd_wr && !prctl[0]) begin stb_cnt <= \x270; stb_ph <= 2\x27d1; end", "else if (pd_wr && !prctl[0]) begin stb_cnt <= \x270; stb_ph <= 2\x27d2; end")'
mutate "data read ignores DOEN" $F '
s = s.replace("rb[6\x27h3a] = prctl[4] ? prdata[15:8] : pd_in[15:8];", "rb[6\x27h3a] = prdata[15:8];")'

mut_done
