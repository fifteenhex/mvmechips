#!/usr/bin/env bash
# mutants-mvme147_vmechip.sh - put VMEchip defects back; tb_mvme147_vmechip
# must fail on each.
#
# The defects a VMEchip model is likely to grow: unused bits reading 0
# (the rack board says 1), a register in the wrong reset domain, the
# request level taking effect at once instead of lagging, the requester
# letting go while DWB or RNEVER holds it, the AM code built from the
# wrong row of Table 4-5, D16 not forced above $F0000000, write posting
# that reports a bus error to the CPU, the interrupter not releasing on
# acknowledge, the GCSR answering when mapped off or writable where it is
# read-only, location monitors interrupting at the wrong level, the DRAM
# window or the AM groups decoded wrongly, the arbiter's priority upside
# down.
#
# SPDX-License-Identifier: GPL-2.0-or-later
set -uo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
. tb/mutlib.sh

MUT_TOP=mvme147_vmechip
MUT_TB=tb/tb_mvme147_vmechip.cpp
MUT_SRC="vmechip/mvme147_vmechip.sv"
MUT_INC="vmechip"
MUT_TOP_PARAMS="-GSRESET_US=50"
F=vmechip/mvme147_vmechip.sv
mut_init

# ---- registers and reset domains ----
mutate "unused bits of \$01 read 0" $F '
s = s.replace("6\x27h01: dout = {4\x27hf, robin,", "6\x27h01: dout = {4\x27h0, robin,")'
mutate "unused bit 2 of \$03 reads 0" $F '
s = s.replace("dout = {dwb, dhb, ronr, rwd, rnever, 1\x27b1, rq_act};", "dout = {dwb, dhb, ronr, rwd, rnever, 1\x27b0, rq_act};")'
mutate "unused bits of \$15 read 0" $F '
s = s.replace("6\x27h15: dout = {5\x27h1f, il};", "6\x27h15: dout = {5\x27h00, il};")'
mutate "UID bits read 0 on a plain read" $F '
s = s.replace("6\x27h13: dout = {uvb, addr[3:1]};", "6\x27h13: dout = {uvb, 3\x27b000};")'
mutate "BRDFAIL cleared by reset" $F '
s = s.replace("brdfail <= 1\x27b1;            // \"set", "brdfail <= 1\x27b0;            // \"set")'
mutate "handler mask kept through a local reset" $F '
s = s.replace("ien <= \x270; umask <= \x270; uvb <= \x270;", "umask <= \x270; uvb <= \x270;")'
mutate "master configuration cleared by a local reset" $F '
s = s.replace("        if (sysrst) begin\n            robin <= 1\x27b0; mcfg <= 8\x27d0;", "        if (anyrst) begin\n            robin <= 1\x27b0; mcfg <= 8\x27d0;")'
mutate "status/ID resets to 0" $F '
s = s.replace("statid <= 8\x27h0f;", "statid <= 8\x27h00;")'
mutate "GP CSR 0 resets to 0" $F '
s = s.replace("gp[0] <= 8\x27hff; gp[1]", "gp[0] <= 8\x27h00; gp[1]")'
mutate "LBTO reset to 00, not 11" $F '
s = s.replace("lbto <= 2\x27b11; acto <= 2\x27b11;", "lbto <= 2\x27b00; acto <= 2\x27b11;")'
mutate "VBTO reset to 11" $F '
s = s.replace("vbto <= 2\x27b10; arbto <= 1\x27b1;", "vbto <= 2\x27b11; arbto <= 1\x27b1;")'
mutate "GCSR base resets to 0 (mapped)" $F '
s = s.replace("gcsra <= 4\x27hf;", "gcsra <= 4\x27h0;")'

# ---- requester ----
mutate "the request level does not lag" $F '
s = s.replace("rq_pend <= din[1:0];\n            end", "rq_pend <= din[1:0];\n            end\n            if (w(6\x27h03)) rq_act_w <= 1\x27b1;")
s = s.replace("logic [1:0]  rq_pend, rq_act;", "logic [1:0]  rq_pend, rq_act;\n    logic rq_act_w;")
s = s.replace("            if (!dhb) begin\n                if (want", "            if (rq_act_w) begin rq_act <= rq_pend; rq_act_w <= 1\x27b0; end\n            if (!dhb) begin\n                if (want")'
mutate "DWB does not hold the bus" $F '
s = s.replace("wire keep     = cyc_busy || dwb || rnever", "wire keep     = cyc_busy || rnever")'
mutate "RNEVER does not hold the bus" $F '
s = s.replace("wire keep     = cyc_busy || dwb || rnever", "wire keep     = cyc_busy || dwb")'
mutate "RWD ignored (always release on request)" $F '
s = s.replace("(!rwd && !br_other)", "(!br_other)")'
mutate "RONR ignored" $F '
s = s.replace("ronr_blk <= ronr;", "ronr_blk <= 1\x27b0;")'
mutate "a requested grant is passed on" $F '
s = s.replace("assign bg_out   = bg_in & ~(", "assign bg_out   = bg_in | (")'
mutate "BR on the written level, not the current one" $F '
s = s.replace("? 4\x27(1 << rq_act) : 4\x27d0;\n    assign bbsy_out", "? 4\x27(1 << rq_pend) : 4\x27d0;\n    assign bbsy_out")'

# ---- master ----
mutate "A24 decided from MASA24 only (no address below 16 MB)" $F '
s = s.replace("wire adr24 = lm_addr < 32\x27h01000000 || lm_addr[31:24] == 8\x27hf0;", "wire adr24 = lm_addr[31:24] == 8\x27hf0;")'
mutate "the \$F0 window is A32" $F '
s = s.replace("wire adr24 = lm_addr < 32\x27h01000000 || lm_addr[31:24] == 8\x27hf0;", "wire adr24 = lm_addr < 32\x27h01000000;")'
mutate "MASA24 wins over MASA16" $F '
s = s.replace("else if (masa16 || adr16) am_now = {3\x27b101, lm_fc};\n        else if (masa24 || adr24) am_now = {3\x27b111, lm_fc};", "else if (masa24 || adr24) am_now = {3\x27b111, lm_fc};\n        else if (masa16 || adr16) am_now = {3\x27b101, lm_fc};")'
mutate "AM low bits not tracking FC" $F '
s = s.replace("else am_now = {3\x27b001, lm_fc};", "else am_now = {3\x27b001, lm_fc[2], 2\x27b01};")'
mutate "AMSEL ignored" $F '
s = s.replace("if (amsel) am_now = mam;\n        else if", "if (1\x27b0) am_now = mam;\n        else if")'
mutate "A24 address not truncated" $F '
s = s.replace("(am_now[5:3] == 3\x27b111) ? {8\x27d0, lm_addr[23:0]} : lm_addr;", "lm_addr;")'
mutate "no D16 above \$F0000000" $F '
s = s.replace("wire d16 = masd16 || lm_addr >= 32\x27hf0000000;", "wire d16 = masd16;")'
mutate "UAT used without MASUAT" $F '
s = s.replace("else if (masuat) nb =", "else if (1\x27b1) nb =")'
mutate "VBERR on our cycle not reported to the 68030" $F '
s = s.replace("ev_vberr <= 1\x27b1; lm_berr <= 1\x27b1; ms <= M_DONE;", "ev_vberr <= 1\x27b1; lm_ack <= 1\x27b1; ms <= M_DONE;")'
mutate "ACTO period 102 us read as 205" $F '
s = s.replace("2\x27d0: acto_lim = 16\x27d102;", "2\x27d0: acto_lim = 16\x27d205;")'
mutate "ACTO 11 not disabled" $F '
s = s.replace("default: acto_lim = 16\x27hffff;", "default: acto_lim = 16\x27d102;")'
mutate "a posted write bus error reported as VBERR" $F '
s = s.replace("ev_wpberr <= 1\x27b1; posted <= 1\x27b0; ms <= M_IDLE;", "ev_wpberr <= 1\x27b1; ev_vberr <= 1\x27b1; posted <= 1\x27b0; ms <= M_IDLE;")'
mutate "posting ignores SLVEN" $F '
s = s.replace("(!slven || dhb);", "1\x27b1;")'
mutate "posting without MASWP" $F '
s = s.replace("wire post_ok  = maswp && lm_write", "wire post_ok  = lm_write")'
mutate "bus error status keeps old causes" $F '
s = s.replace("else if (ev_vberr) bes <= 3\x27b100;", "else if (ev_vberr) bes <= bes | 3\x27b100;")'
mutate "bus error status not cleared by a read" $F '
s = s.replace("else if (rd_cyc && addr == 6\x27h19) bes <= 3\x27d0;", "")'

# ---- timers ----
mutate "LBTO 10 is 205 us" $F '
s = s.replace("default: lbto_lim = 9\x27d410;", "default: lbto_lim = 9\x27d205;")'
mutate "global time-out without SCON" $F '
s = s.replace("if (sysrst || !scon || !ds_active) begin\n            gt_us", "if (sysrst || !ds_active) begin\n            gt_us")'

# ---- interrupter and handler ----
mutate "interrupter does not release on acknowledge" $F '
s = s.replace("else if (ev_iacked) il <= 3\x27d0;", "")'
mutate "interrupter answers without IACKIN" $F '
s = s.replace("ev_iacked  = vs_req && vs_iack && vs_iackin && il", "ev_iacked  = vs_req && vs_iack && il")'
mutate "interrupter answers at any level" $F '
s = s.replace("ev_iacked  = vs_req && vs_iack && vs_iackin && il != 3\x27d0 && vs_addr[3:1] == il;", "ev_iacked  = vs_req && vs_iack && vs_iackin && il != 3\x27d0;")'
mutate "IRQ on the level above" $F '
s = s.replace("7\x27(1 << (il - 3\x27d1));", "7\x27(1 << il);")'
mutate "handler mask ignored" $F '
s = s.replace("assign lirq = uireq | (ien & irq_in);", "assign lirq = uireq | irq_in;")'
mutate "utility mask ignored" $F '
s = s.replace("uireq = uireq & umask;", "uireq = uireq;")'
mutate "utility vector without the level" $F '
s = s.replace("lm_rdata <= {24\x27d0, uvb, lm_addr[3:1]};", "lm_rdata <= {24\x27d0, uvb, 3\x27b000};")'
mutate "LM0 and LM1 levels swapped" $F '
s = s.replace("uireq[2] = !lm[0];", "uireq[2] = !lm[1];")
s = s.replace("uireq[4] = !lm[1];", "uireq[4] = !lm[0];")'
mutate "LM0 not set by its acknowledge" $F '
s = s.replace("if (ui_ack && ui_lvl == 3\x27d2) lm[0] <= 1\x27b1;", "")'
mutate "IACK flag not raised by our acknowledge" $F '
s = s.replace("if (ev_iacked) iack_flag <= 1\x27b1;", "")'
mutate "SIGLP cleared by the acknowledge" $F '
s = s.replace("if (w(6\x27h23) && din[0]) siglp <= 1\x27b0;", "if ((w(6\x27h23) && din[0]) || (ui_ack && ui_lvl == 3\x27d1)) siglp <= 1\x27b0;")'
mutate "SIGLP settable by the 68030" $F '
s = s.replace("if (w(6\x27h23) && din[0]) siglp <= 1\x27b0;", "if (w(6\x27h23)) siglp <= din[0];")'
mutate "SIGHP clearable from the VMEbus" $F '
s = s.replace("if (vg_d[1]) sighp <= 1\x27b1;", "sighp <= vg_d[1];")'

# ---- GCSR and location monitors ----
mutate "GCSR answers at base \$F" $F '
s = s.replace("wire gcsr_on = gcsra != 4\x27hf;", "wire gcsr_on = 1\x27b1;")'
mutate "GCSR answers user short I/O" $F '
s = s.replace("wire gcsr_sel = !vs_iack && gcsr_on && vs_am == 6\x27h2d", "wire gcsr_sel = !vs_iack && gcsr_on && vs_am[5:3] == 3\x27b101")'
mutate "board ID writable from the VMEbus" $F '
s = s.replace("3\x27d3: gp[0] <= vg_d;", "3\x27d2: brdid <= vg_d;\n                    3\x27d3: gp[0] <= vg_d;")'
mutate "GCSR word access takes the even byte" $F '
s = s.replace("(vs_addr[1] ? 2\x27d0 : 2\x27d2);", "(vs_addr[1] ? 2\x27d1 : 2\x27d3);")'
mutate "location monitor acknowledges the cycle" $F '
s = s.replace("                    end else if (gcsr_sel) begin\n                        vs_dtack <= 1\x27b1;", "                    end else if (gcsr_sel || lm_hit != 4\x27d0) begin\n                        vs_dtack <= 1\x27b1;")'
mutate "location monitors without the GCSR mapped" $F '
s = s.replace("if (vs_req && !vs_iack && gcsr_on && vs_am == 6\x27h2d && a16[15:3]", "if (vs_req && !vs_iack && vs_am == 6\x27h2d && a16[15:3]")'
mutate "R&H cleared by a local reset" $F '
s = s.replace("        else if (rd_cyc && addr == 6\x27h19) bes <= 3\x27d0;\n    end", "        else if (rd_cyc && addr == 6\x27h19) bes <= 3\x27d0;\n        if (lrst) rh <= 1\x27b0;\n    end")'
mutate "ISF does not inhibit SYSFAIL" $F '
s = s.replace("assign sysfail_out = brdfail_line && !isf;", "assign sysfail_out = brdfail_line;")'
mutate "GR1 BRDFAIL ignores the watchdog" $F '
s = s.replace("gcsr_val[1] = {rh, scon, isf, brdfail || wd_fail,", "gcsr_val[1] = {rh, scon, isf, brdfail,")'

# ---- slave DRAM ----
mutate "DRAM base ignores the DRAM size" $F '
s = s.replace("else base = {27\x27d0, rba} << dram_log2;", "else base = {27\x27d0, rba} << 24;")'
mutate "rows 28/29 standard window not limited to 8 MB" $F '
s = s.replace("a24_hit = rba <= 5\x27d29 && dram_log2 >= 5\x27d24 && vs_addr[23] == 1\x27b0;", "a24_hit = rba <= 5\x27d29 && dram_log2 >= 5\x27d24;")'
mutate "A24 window ignores the DRAM size" $F '
s = s.replace("{8\x27d0, vs_addr[23:0]} - base < dsz;", "1\x27b1;")'
mutate "AM groups: third group not required" $F '
s = s.replace("am_ok = g1 && g2 && g3;", "am_ok = g1 && g2;")'
mutate "AM groups: SUPER and USER swapped" $F '
s = s.replace("g3 = (vs_am[2] && sam[7]) || (!vs_am[2] && sam[6]);", "g3 = (vs_am[2] && sam[6]) || (!vs_am[2] && sam[7]);")'
mutate "AM groups: PRGRM and DATA swapped" $F '
s = s.replace("g1 = (vs_am[1:0] == 2\x27b01 && sam[0]) || (vs_am[1:0] == 2\x27b10 && sam[1])", "g1 = (vs_am[1:0] == 2\x27b01 && sam[1]) || (vs_am[1:0] == 2\x27b10 && sam[0])")'
mutate "SLVEN ignored" $F '
s = s.replace("wire dram_sel = !vs_iack && slven && am_ok", "wire dram_sel = !vs_iack && am_ok")'
mutate "SLVD16 ignored" $F '
s = s.replace("!(slvd16 && vs_size == 3\x27d4);", "1\x27b1;")'
mutate "SLVWP ignored" $F '
s = s.replace("if (vs_write && slvwp) begin", "if (1\x27b0) begin")'
mutate "DRAM parity error not passed to the master" $F '
s = s.replace("vs_berr  <= ls_berr;", "vs_berr  <= 1\x27b0;")'

# ---- system controller ----
mutate "SRESET cut short by the reset it causes" $F '
s = s.replace("        if (por) begin\n            sr_run <= 1\x27b0;", "        if (por || sysrst) begin\n            sr_run <= 1\x27b0;")'
mutate "onboard reset drives SYSRESET* without SCON" $F '
s = s.replace("assign sysreset_out = sr_run || (scon && board_reset);", "assign sysreset_out = sr_run || board_reset;")'
mutate "arbiter grants the lowest level" $F '
s = s.replace("for (int l = 0; l < 4; l++)\n                if (br_in[l]) pick = 2\x27(l);", "for (int l = 3; l >= 0; l--)\n                if (br_in[l]) pick = 2\x27(l);")'
mutate "round robin rotates upwards" $F '
s = s.replace("if (br_in[2\x27(last_lvl - 2\x27(k))]) pick = 2\x27(last_lvl - 2\x27(k));", "if (br_in[2\x27(last_lvl + 2\x27(k))]) pick = 2\x27(last_lvl + 2\x27(k));")'
mutate "BCLR in round-robin mode" $F '
s = s.replace("if (scon && !robin && bbsy_in && !g_out)", "if (scon && bbsy_in && !g_out)")'
mutate "arbitration time-out ignores ARBTO" $F '
s = s.replace("if (arbto && arb_us == 9\x27d409) begin", "if (arb_us == 9\x27d409) begin")'
mutate "arbiter runs without SCON" $F '
s = s.replace("if (sysrst || !scon) begin\n            g_out", "if (sysrst) begin\n            g_out")'

mut_done
