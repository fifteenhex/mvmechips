#!/usr/bin/env bash
# mutants-mvme147_pcc.sh - put PCC defects back; tb_mvme147_pcc must fail on each.
#
# The defects a model of this chip is likely to grow, each a one-line
# edit that would boot a machine and break one driver or one firmware
# test: a timer period one tick out, the overflow counter counting the
# wrong thing, an edge-sensitive status bit made level-sensitive, a
# status bit that survives disabling, MIntEn not gating the VMEchip, the
# wrong vector nibble, the serial vector source inverted, the watchdog
# off by one, a DMA increment that crosses a longword, the table walk
# loading the table pointer as the manual's text (not its table) says.
#
# SPDX-License-Identifier: GPL-2.0-or-later
set -uo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
. tb/mutlib.sh

MUT_TOP=mvme147_pcc
MUT_TB=tb/tb_mvme147_pcc.cpp
MUT_SRC="common/mvc_sync.sv pcc/mvme147_pcc_timer.sv pcc/mvme147_pcc_dma.sv pcc/mvme147_pcc.sv"
MUT_INC="common pcc"
F=pcc/mvme147_pcc.sv
T=pcc/mvme147_pcc_timer.sv
D=pcc/mvme147_pcc_dma.sv
mut_init

# ---- tick timers ----
mutate "roll-over at \$FFFE (period one tick short)" $T '
s = s.replace("(count == 16\x27hffff);", "(count == 16\x27hfffe);")
s = s.replace("count <= (count == 16\x27hffff) ? preload", "count <= (count == 16\x27hfffe) ? preload")'
mutate "roll-over loads zero, not the preload" $T '
s = s.replace("count <= (count == 16\x27hffff) ? preload : count + 16\x27d1;", "count <= (count == 16\x27hffff) ? 16\x27d0 : count + 16\x27d1;")'
mutate "disabled timer keeps its count" $T '
s = s.replace("if (!enable)\n            count <= preload;", "if (!enable)\n            count <= count;")'
mutate "EnaCnt ignored" $T '
s = s.replace("else if (cnt_en && tick)", "else if (tick)")
s = s.replace("assign carry = enable && cnt_en && tick", "assign carry = enable && tick")'
mutate "overflow counter not cleared by ClrOvf" $T '
s = s.replace("if (rst || clr_ovf)", "if (rst)")'
mutate "overflow counter saturates at 15" $T '
s = s.replace("ovf <= ovf + 4\x27d1;", "ovf <= (ovf == 4\x27hf) ? ovf : ovf + 4\x27d1;")'
mutate "preload cleared by reset" $F '
s = s.replace("                t_ic[i] <= 4\x27d0; t_ist[i] <= 1\x27b0; t_ctl[i] <= 2\x27d0;", "                t_ic[i] <= 4\x27d0; t_ist[i] <= 1\x27b0; t_ctl[i] <= 2\x27d0; t_pre[i] <= 16\x27d0;")'
mutate "preload bytes swapped" $F '
s = s.replace("if (we_b[PRE])     t_pre[i][15:8]", "if (we_b[PRE])     t_pre[i][7:0]")
s = s.replace("if (we_b[PRE + 1]) t_pre[i][7:0] ", "if (we_b[PRE + 1]) t_pre[i][15:8]")'

# ---- timer interrupts ----
mutate "timer IntStat set by every tick, not the carry" $F '
s = s.replace("if (t_carry[i] && t_ic[i][3]) t_ist[i] <= 1\x27b1;", "if (tick_en && t_ctl[i][0] && t_ic[i][3]) t_ist[i] <= 1\x27b1;")'
mutate "timer IntStat not cleared by writing 1" $F '
s = s.replace("if ((we_b[IC] && (wd[IC][7] || !wd[IC][3])) || !t_ic[i][3]) t_ist[i] <= 1\x27b0;", "if ((we_b[IC] && !wd[IC][3]) || !t_ic[i][3]) t_ist[i] <= 1\x27b0;")'
mutate "timer IntStat survives disabling" $F '
s = s.replace("if ((we_b[IC] && (wd[IC][7] || !wd[IC][3])) || !t_ic[i][3]) t_ist[i] <= 1\x27b0;", "if (we_b[IC] && wd[IC][7]) t_ist[i] <= 1\x27b0;")'

# ---- interrupt control ----
mutate "MIntEn does not gate the VMEchip requests" $F '
s = s.replace("lvl_req = vme_lirq;", "lvl_req = 7\x27d0;")
s = s.replace("if (!minten) lvl_req = \x270;", "if (!minten) lvl_req = \x270;\n        lvl_req = lvl_req | vme_lirq;")'
mutate "level 0 requests an interrupt" $F '
s = s.replace("if (src_act[i] && src_lvl[i] != 3\x27d0) lvl_req[src_lvl[i]] = 1\x27b1;", "if (src_act[i]) lvl_req[(src_lvl[i] == 3\x27d0) ? 3\x27d1 : src_lvl[i]] = 1\x27b1;")'
mutate "IPL is the lowest requested level" $F '
s = s.replace("for (int l = 1; l <= 7; l++)\n            if (lvl_req[l]) ipl = 3\x27(l);", "for (int l = 7; l >= 1; l--)\n            if (lvl_req[l]) ipl = 3\x27(l);")'
mutate "vector base nibble in the low half" $F '
s = s.replace("assign iack_vec    = {ivb, hit_id};", "assign iack_vec    = {hit_id, ivb};")'
mutate "PCC answers an acknowledge at any level" $F '
s = s.replace("if (src_act[i] && src_lvl[i] == iack_lvl && iack_lvl != 3\x27d0) begin", "if (src_act[i] && iack_lvl != 3\x27d0) begin")'
mutate "acknowledge never passed to the VMEchip" $F '
s = s.replace("assign iack_pass   = iack && !(minten && hit);", "assign iack_pass   = 1\x27b0;")'
mutate "serial Int/Ext* inverted" $F '
s = s.replace("hit_id == 4\x27(ID_SERIAL) && !ser_ic[4];", "hit_id == 4\x27(ID_SERIAL) && ser_ic[4];")'
mutate "timer 1 and 2 vectors swapped" $F '
s = s.replace("ID_T1 = 8, ID_T2 = 9,", "ID_T1 = 9, ID_T2 = 8,")'
mutate "DMA and SCSI port vectors swapped" $F '
s = s.replace("ID_SCSI = 5, ID_DMA = 6,", "ID_SCSI = 6, ID_DMA = 5,")'
mutate "software interrupt bit 7 reads 0" $F '
s = s.replace("wire [7:0] r2c = {sw1_ic[3], 3\x27b000, sw1_ic};", "wire [7:0] r2c = {1\x27b0, 3\x27b000, sw1_ic};")'

# ---- level-7 sources ----
mutate "AC fail level sensitive (re-sets after a clear)" $F '
s = s.replace("if (acf_act && !acf_prev) acf_ist <= 1\x27b1;", "if (acf_act) acf_ist <= 1\x27b1;")'
mutate "AC fail status bit 6 always 0" $F '
s = s.replace("wire [7:0] r1c = {acf_ist, acf_now,", "wire [7:0] r1c = {acf_ist, 1\x27b0,")'
mutate "bus error status survives disabling" $F '
s = s.replace("if ((we_b[6\x27h22] && (wd[6\x27h22][7] || !wd[6\x27h22][3])) || !berr_ien) berr_ist", "if (we_b[6\x27h22] && wd[6\x27h22][7]) berr_ist")'
mutate "abort switch not debounced" $F '
s = s.replace("else if (ab_cnt == 8\x27(DEBOUNCE - 1)) begin abort_lv", "else if (1\x27b1) begin abort_lv")'
mutate "abort status not cleared by writing 1" $F '
s = s.replace("if ((we_b[6\x27h24] && (wd[6\x27h24][7] || !wd[6\x27h24][3])) || !abt_ien)", "if ((we_b[6\x27h24] && !wd[6\x27h24][3]) || !abt_ien)")'

# ---- watchdog ----
mutate "watchdog counts every tick, not timer 1 roll-overs" $F '
s = s.replace("else if (wd_en && t_carry[0]) wd_cnt <= wd_cnt + 4\x27d1;", "else if (wd_en && tick_en) wd_cnt <= wd_cnt + 4\x27d1;")'
mutate "watchdog times out one past the limit" $F '
s = s.replace("wd_cnt == wd_lim && !(we_b", "wd_cnt == wd_lim + 4\x27d1 && !(we_b")'
mutate "WdTO cleared by any reset" $F '
s = s.replace("if (por) wd_to <= 1\x27b0;", "if (rst) wd_to <= 1\x27b0;")'
mutate "watchdog resets the board without WdRst" $F '
s = s.replace("|| (wd_to && wd_rst);", "|| wd_to;")'
mutate "WdClr does not clear the count" $F '
s = s.replace("if (we_b[6\x27h1d] && wd[6\x27h1d][1]) wd_cnt <= 4\x27d0;\n            else if", "if (1\x27b0) wd_cnt <= 4\x27d0;\n            else if")'

# ---- printer ----
mutate "ACK polarity ignored" $F '
s = s.replace("(lpt_pol ? !ack_lv : ack_lv)", "ack_lv")'
mutate "ACK edges taken from the pin only (a polarity change is no edge)" $F '
s = s.replace("            ack_prev <= ack_act;", "            ack_prev <= ack_lv;")
s = s.replace("if (ack_act && !ack_prev) lpt_ai <= 1\x27b1;", "if (lpt_ic[3] && (lpt_pol ? (ack_prev && !ack_lv) : (!ack_prev && ack_lv))) lpt_ai <= 1\x27b1;")'
mutate "FAULT* on the rising edge" $F '
s = s.replace("wire flt_act  = lpt_ic[3] && !flt_lv;", "wire flt_act  = lpt_ic[3] && flt_lv;")'
mutate "printer ACK level sensitive" $F '
s = s.replace("if (ack_act && !ack_prev) lpt_ai <= 1\x27b1;", "if (ack_act) lpt_ai <= 1\x27b1;")'
mutate "printer status ACK not inverted" $F '
s = s.replace("lpt_status = {!ack_now,", "lpt_status = {ack_now,")'
mutate "auto strobe without the delay" $F '
s = s.replace("stb_ph <= 2\x27d1; stb_us <= 4\x27d0;", "stb_ph <= 2\x27d2; stb_us <= 4\x27d0;")'
mutate "StbTim ignored" $F '
s = s.replace("wire  [3:0] stb_len = lpt_ctl[1] ? 4\x27d8 : 4\x27d2;", "wire  [3:0] stb_len = 4\x27d2;")'
mutate "manual mode still strobes on a data write" $F '
s = s.replace("end else if (cs_lpt && we && !lpt_ctl[0]) begin", "end else if (cs_lpt && we) begin")
s = s.replace("assign lpt_strobe = lpt_ctl[0] ? lpt_ctl[2] : stb_ph == 2\x27d2;", "assign lpt_strobe = (lpt_ctl[0] && lpt_ctl[2]) || stb_ph == 2\x27d2;")'

# ---- control, status, SCSI ----
mutate "RESET switch disabled by any non-zero RsDis" $F '
s = s.replace("gpc[7:5] != 3\x27b101", "gpc[7:5] == 3\x27b000")'
mutate "PuReset set by every reset" $F '
s = s.replace("if (por) pureset <= 1\x27b1;", "if (rst) pureset <= 1\x27b1;")'
mutate "ParErr not cleared by writing 1" $F '
s = s.replace("if (we_b[6\x27h29] && wd[6\x27h29][0]) parerr <= 1\x27b0;", "")'
mutate "SCSI reset interrupt level sensitive" $F '
s = s.replace("if (srst_act && !scsi_prev) scsi_rsti <= 1\x27b1;", "if (srst_act) scsi_rsti <= 1\x27b1;")'
mutate "SCSI chip interrupt not in bit 7" $F '
s = s.replace("wire scsi_ist = scsi_rsti || (scsi_ic[3] && sbic_now);", "wire scsi_ist = scsi_rsti;")'
mutate "WD33C93 A0 from the wrong lane order" $F '
s = s.replace("if (be[3]) boff = 2\x27d0;\n        else if (be[2]) boff = 2\x27d1;", "if (be[3]) boff = 2\x27d1;\n        else if (be[2]) boff = 2\x27d0;")'
mutate "registers past \$102F answer" $F '
s = s.replace("dout_oe = lw <= 4\x27d11;", "dout_oe = 1\x27b1;")'

# ---- DMA ----
mutate "table address low byte not shifted past bits 1..0" $D '
s = s.replace("ta_q[5:0] <= reg_din[7:2];", "ta_q[5:0] <= reg_din[5:0];")'
mutate "byte count bits 30..27 not zero" $D '
s = s.replace("2\x27d2: case (b)\n                                  3: begin bc_l <= reg_din[31]; bc_fc <= reg_din[26:24]; end\n                                  default:", "2\x27d2: case (b)\n                                  default:")'
mutate "a transfer crosses a longword (flush only on the count)" $D '
s = s.replace("wire       flush   = nh != 3\x27d0 && (off_end == 3\x27d4 || last);", "wire       flush   = nh != 3\x27d0 && (nh == 3\x27d4 || last);")'
mutate "read size ignores the address offset" $D '
s = s.replace("wire [2:0] to_lw   = 3\x27d4 - {1\x27b0, da_q[1:0]};", "wire [2:0] to_lw   = 3\x27d4;")'
mutate "increment saved as a count, not one-hot" $D '
s = s.replace("onehot = 4\x27b0001 << (n - 3\x27d1);", "onehot = {1\x27b0, n};")'
mutate "table walk loads the table address (as p. 5-8 says)" $D '
s = s.replace("                        da_q <= mrdata;\n                        st <= S_TW1;", "                        ta_q <= mrdata[31:2];\n                        st <= S_TW1;")'
mutate "table walk ignores the link bit" $D '
s = s.replace("if (tw && bc_l) st <= S_TW0;", "if (1\x27b0) st <= S_TW0;")'
mutate "table read with the data function code" $D '
s = s.replace("S_TW0: begin mreq = 1\x27b1; maddr = {ta_q, 2\x27b00}; mfc = tbl_fc; end", "S_TW0: begin mreq = 1\x27b1; maddr = {ta_q, 2\x27b00}; end")'
mutate "table size error not detected" $D '
s = s.replace("                    if (mport != 2\x27d0) begin\n                        e_sz <= 1\x27b1; done <= 1\x27b1; st <= S_IDLE;\n                    end else begin\n                        da_q", "                    if (1\x27b0) begin\n                        e_sz <= 1\x27b1; done <= 1\x27b1; st <= S_IDLE;\n                    end else begin\n                        da_q")'
mutate "8-bit port not an error" $D '
s = s.replace("if (mport == 2\x27d1) begin\n                        e_8", "if (1\x27b0) begin\n                        e_8")'
mutate "data bus error sets the table error bit" $D '
s = s.replace("e_dma <= 1\x27b1; done <= 1\x27b1; st <= S_IDLE;", "e_tw <= 1\x27b1; done <= 1\x27b1; st <= S_IDLE;")'
mutate "DMAEN written 1 again restarts a finished channel" $D '
s = s.replace("if (!ctl_din[0] || !en) begin", "if (1\x27b1) begin")
s = s.replace("else if (!en)\n                    st <= ctl_din[1]", "else\n                    st <= ctl_din[1]")'
mutate "disabling keeps DONE" $D '
s = s.replace("                    done <= 1\x27b0; e_tw <= 1\x27b0; e_dma <= 1\x27b0; e_sz <= 1\x27b0; e_8 <= 1\x27b0;\n                    hv <= 4\x27b0; nh <= 3\x27d0; inc <= 4\x27b0; rp <= 2\x27d0;\n                end", "                    e_tw <= 1\x27b0; e_dma <= 1\x27b0; e_sz <= 1\x27b0; e_8 <= 1\x27b0;\n                    hv <= 4\x27b0; nh <= 3\x27d0; inc <= 4\x27b0; rp <= 2\x27d0;\n                end")'
mutate "to-SCSI bytes sent from the wrong end" $D '
s = s.replace("wire [1:0] rp_lane = ~rp;", "wire [1:0] rp_lane = rp;")'
mutate "holding flags in the wrong order (UU = LL)" $D '
s = s.replace("assign stat = {inc, hv};", "assign stat = {inc, hv[0], hv[1], hv[2], hv[3]};")'
mutate "DMA direction bit inverted" $D '
s = s.replace("mwrite = !dir;", "mwrite = dir;")'
mutate "DMA interrupt level sensitive" $F '
s = s.replace("if (dma_act && !dma_prev) dma_ist <= 1\x27b1;", "if (dma_act) dma_ist <= 1\x27b1;")'

mutate "DMA /DACK in the clock the CPU is at the WD33C93 (counted twice)" $D '
s = s.replace("assign sc_dack = xfer && sc_drq && !sc_cs &&\n", "assign sc_dack = xfer && sc_drq &&\n")'

# ---- synchroniser ----
mutate "sync samples every clock, not on the tick" common/mvc_sync.sv '
s = s.replace("if (rst || tick)\n            held <= m2;", "held <= m2;")'

mut_done
