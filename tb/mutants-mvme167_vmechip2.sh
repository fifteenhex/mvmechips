#!/usr/bin/env bash
# mutants-mvme167_vmechip2.sh - put VMEchip2 defects back; tb_mvme167_vmechip2
# must fail on each.
#
# The defects a model of this chip is likely to grow, each a one-line edit:
# byte writes to the LCSR taken, the prescaler or the microsecond wrong,
# the enable clearing an edge flip-flop, the status not gated by the
# enable, MIEN not gating, a vector base or the priority wrong, a timer's
# period, the watchdog's, a time-out, the map decoders' AMs or translation,
# D16 sizing, the interrupter not releasing on acknowledge, the GCSR in the
# wrong place or answering the wrong AM, the location monitors, SIG, the
# board control bits' reset classes, ROM0.
#
# SPDX-License-Identifier: GPL-2.0-or-later
set -uo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
. tb/mutlib.sh

MUT_TOP=mvme167_vmechip2
MUT_TB=tb/tb_mvme167_vmechip2.cpp
MUT_SRC="mvme167/mvme167_tick.sv mvme167/mvme167_vmechip2.sv"
MUT_INC="mvme167"
F=mvme167/mvme167_vmechip2.sv
mut_init

# ---- the CPU port ----
mutate "byte writes to the LCSR taken" $F '
s = s.replace("assign werr = cs && we && !is_gcsr && be != 4\x27hf;", "assign werr = 1\x27b0;")
s = s.replace("wire  lwr   = cs && we && !is_gcsr && be == 4\x27hf && lw_ok;", "wire  lwr   = cs && we && !is_gcsr && lw_ok;")'
mutate "GCSR revision and ID swapped" $F '
s = s.replace("g_rd[0] = {REV, 8\x27h10};", "g_rd[0] = {8\x27h10, REV};")'
mutate "GCSR in the high half" $F '
s = s.replace("dout = is_gcsr ? (addr[7:5] == 3\x27d0 ? {16\x27d0, g_rd[gw]} : 32\x27d0) : lr;", "dout = is_gcsr ? (addr[7:5] == 3\x27d0 ? {g_rd[gw], 16\x27d0} : 32\x27d0) : lr;")'
mutate "ROM0 reset to 0" $F '
s = s.replace("waitrmw <= 1\x27b0; r_rom0 <= 1\x27b1; dwb <= 1\x27b0;", "waitrmw <= 1\x27b0; r_rom0 <= 1\x27b0; dwb <= 1\x27b0;")'
mutate "ROM0 survives a local reset (PS, not PSL)" $F '
s = s.replace("waitrmw <= 1\x27b0; r_rom0 <= 1\x27b1; dwb <= 1\x27b0;", "waitrmw <= 1\x27b0; dwb <= 1\x27b0;")'

# ---- the prescaler ----
mutate "the prescaler takes \$FF" $F '
s = s.replace("if (L(8\x27h4c) && din[7:0] != 8\x27hff) presc_adj <= din[7:0];", "if (L(8\x27h4c)) presc_adj <= din[7:0];")'
mutate "the microsecond one BCLK early" $F '
s = s.replace("wire us = bclk && presc[7:0] == 8\x27hff;", "wire us = bclk && presc[7:0] == 8\x27hfe;")
s = s.replace("presc <= (presc[7:0] == 8\x27hff) ? {presc[31:8] + 24\x27d1, presc_adj} : presc + 32\x27d1;", "presc <= (presc[7:0] == 8\x27hfe) ? {presc[31:8] + 24\x27d1, presc_adj} : presc + 32\x27d1;")'
mutate "the upper 24 bits do not count" $F '
s = s.replace("{presc[31:8] + 24\x27d1, presc_adj}", "{presc[31:8], presc_adj}")'

# ---- the interrupter ----
mutate "the enable clears an edge flip-flop" $F '
s = s.replace("            nf = ff | edge_ev;", "            nf = (ff | edge_ev) & ien;")'
mutate "status not gated by the enable" $F '
s = s.replace("        status = ff & ien;", "        status = ff;")'
mutate "MIEN does not gate" $F '
s = s.replace("        if (mien)\n            for (int i = 0; i < 32; i++)\n                if (status[i] && lvl_of(i) > req_lvl)", "        if (1\x27b1)\n            for (int i = 0; i < 32; i++)\n                if (status[i] && lvl_of(i) > req_lvl)")'
mutate "VBR0 and VBR1 swapped" $F '
s = s.replace("iack_vec    = (i >= 16) ? {vbr0, 4\x27(i - 16)} : {vbr1, 4\x27(i)};", "iack_vec    = (i >= 16) ? {vbr1, 4\x27(i - 16)} : {vbr0, 4\x27(i)};")'
mutate "VMEbus IRQs answered locally" $F '
s = s.replace("iack_vec_oe = (i >= 7);", "iack_vec_oe = 1\x27b1;")'
mutate "level fields in the wrong nibble" $F '
s = s.replace("lvl_of = 3\x27(ilev[r] >> (b * 4));", "lvl_of = 3\x27(ilev[r] >> ((b ^ 1) * 4));")'
mutate "VMEbus IRQs ungated by EIRQ" $F '
s = s.replace("status[6:0] = irq_in & ien[6:0];", "status[6:0] = irq_in;")'
mutate "software set ignored" $F '
s = s.replace("            if (L(8\x27h70)) nf[15:8] = nf[15:8] | din[15:8];", "")'
mutate "clear register ignored" $F '
s = s.replace("            if (L(8\x27h74)) nf = nf & ~din;", "")'
mutate "ABORT edge on release, not press" $F '
s = s.replace("edge_ev[30] = ab_lv && !ab_q;", "edge_ev[30] = !ab_lv && ab_q;")'
mutate "the tick timer interrupt lands on TIC2" $F '
s = s.replace("        edge_ev[24] = tt_match[0];", "        edge_ev[24] = tt_match[1];")'

# ---- the watchdog and the timers ----
mutate "watchdog period doubled" $F '
s = s.replace("default: wd_per = 27\x27(1) << (9 + wdto_sel);", "default: wd_per = 27\x27(1) << (10 + wdto_sel);")'
mutate "WDCC does not restart the watchdog" $F '
s = s.replace("if (!wden || (L(8\x27h60) && din[21])) wd_cnt <= \x270;", "if (!wden) wd_cnt <= \x270;")'
mutate "WDBFE does not drive BRDFAIL" $F '
s = s.replace("assign brdfail      = bdflo || (wdto && wdbfe) || brdfail_in;", "assign brdfail      = bdflo || brdfail_in;")'
mutate "the watchdog resets with WDS/L the wrong way" $F '
s = s.replace("assign lreset_out   = g_rst || (wd_fire && wdrse && !wdsl) || (reset_sw && rswe);", "assign lreset_out   = g_rst || (wd_fire && wdrse && wdsl) || (reset_sw && rswe);")'
mutate "LBTO 8 us taken as 16" $F '
s = s.replace("lbto_us = (s == 2\x27d0) ? 27\x27d8 :", "lbto_us = (s == 2\x27d0) ? 27\x27d16 :")'
mutate "VATO 64 us taken as 1 ms" $F '
s = s.replace("vato_us = (s == 2\x27d0) ? 27\x27d64 :", "vato_us = (s == 2\x27d0) ? 27\x27d1000 :")'
mutate "the global time-out also without SCON" $F '
s = s.replace("if (rst_ps || !ds_active || !scon || vgto == 2\x27d3) gt_us <= \x270;", "if (rst_ps || !ds_active || vgto == 2\x27d3) gt_us <= \x270;")'
mutate "MLTO not set by the local bus timer" $F '
s = s.replace("else if (ev_mlto || ev_lbto) begin mlto <= 1\x27b1;", "else if (ev_mlto) begin mlto <= 1\x27b1;")'

# ---- the map decoders and the master ----
mutate "decoder 4 translation select inverted" $F '
s = s.replace("d_va[31:16] = (ms_tr4[31:16] & ms_tr4[15:0]) | (lm_addr[31:16] & ~ms_tr4[15:0]);", "d_va[31:16] = (ms_tr4[31:16] & ~ms_tr4[15:0]) | (lm_addr[31:16] & ms_tr4[15:0]);")'
mutate "short I/O supervisor and user swapped" $F '
s = s.replace("d_am  = ioctl[0] ? 6\x27h2d : 6\x27h29;", "d_am  = ioctl[0] ? 6\x27h29 : 6\x27h2d;")'
mutate "F0 page program/data swapped" $F '
s = s.replace("d_am = ioctl[5] ? (ioctl[4] ? 6\x27h3e : 6\x27h3d)", "d_am = ioctl[5] ? (ioctl[4] ? 6\x27h3d : 6\x27h3e)")'
mutate "D16 not sized" $F '
s = s.replace("        if (m_d16 || m_iack) begin", "        if (m_iack) begin")'

# ---- the VMEbus slave ----
mutate "the interrupter not released on acknowledge" $F '
s = s.replace("        else if (v_myack) irql <= 3\x27d0;", "")'
mutate "the acknowledge returns no status/ID" $F '
s = s.replace("vs_dtack <= 1\x27b1; vs_rdata <= {24\x27d0, ivec};", "vs_dtack <= 1\x27b1; vs_rdata <= 32\x27d0;")'
mutate "the GCSR answers A24 AMs" $F '
s = s.replace("wire v_a16   = vs_am == 6\x27h29 || vs_am == 6\x27h2d;", "wire v_a16   = 1\x27b1;")'
mutate "location monitor cycles do not clear" $F '
s = s.replace("            lm <= lm & ~lm_hit;\n", "")'
mutate "CLM0 does not set LM0" $F '
s = s.replace("                if (din[16]) lm[0] <= 1\x27b1;", "")'
mutate "a local 1 to SIG does not clear it" $F '
s = s.replace("if (g_we[1][1]) sig <= (sig | sig_set_ev) & ~din[11:8];", "")'
mutate "ISF does not stop SYSFAIL" $F '
s = s.replace("assign sysfail_out  = brdfail && !g_isf;", "assign sysfail_out  = brdfail;")'

# ---- board control ----
mutate "CPURS does not clear PURS" $F '
s = s.replace("if (L(8\x27h60)) begin rswe <= din[24]; if (din[26]) purs <= 1\x27b0; end", "if (L(8\x27h60)) begin rswe <= din[24]; end")'
mutate "BDFLO resets to 0" $F '
s = s.replace("bdflo <= 1\x27b1; wdbfe <= 1\x27b0;", "bdflo <= 1\x27b0; wdbfe <= 1\x27b0;")'
mutate "the requester asks at LVREQL from the start" $F '
s = s.replace("        if (rst_ps) rq_lvl <= 2\x27d3;", "        if (rst_ps) rq_lvl <= 2\x27d0;")'

# ---- 167-Diag's walking bit ----
mutate "DMAC control 2 keeps only its documented half" $F '
s = s.replace("dmac2 <= {din[31:13], 1\x27b0, din[11:0]};", "dmac2 <= {16\x27d0, din[15:13], 1\x27b0, din[11:0]};")'
mutate "DMAC control 2 bit 12 stored" $F '
s = s.replace("dmac2 <= {din[31:13], 1\x27b0, din[11:0]};", "dmac2 <= din;")'

mut_done
