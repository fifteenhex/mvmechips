// mvme147_vmechip.sv - the MVME147's VMEchip: the board's VMEbus interface.
//
// What the chip does, per the MVME147S User's Manual (MVME147S/D3, April
// 2000) chapter 5 (pp. 5-2..5-6) and the register descriptions of chapter
// 4 (pp. 4-22..4-42), cross-checked against the Installation and Use
// manual (VME147A/IH1, May 1996) pp. 4-36..4-66:
//
//   * the LOCAL control and status registers (LCSR), fourteen bytes on
//     odd addresses $FFFE2001..$FFFE201B;
//   * the GLOBAL registers (GCSR), eight bytes on odd addresses, at
//     $FFFE2021..$FFFE202F locally and in the VMEbus supervisor short I/O
//     space at a base the LCSR selects ($F = not mapped);
//   * the VMEbus MASTER: the 68030's VMEbus-bound cycles, with the address
//     modifier made from the function code and the address (Table 4-5),
//     D16 or D32, optional write posting, and the requester that obtains
//     the bus (DWB, RNEVER, RWD, RONR, the lagging request level);
//   * the VMEbus SLAVE for the onboard DRAM (base from the PCC's RBA bits,
//     the slave AM register's three groups) and for the GCSR, with the
//     four location monitors;
//   * the INTERRUPT HANDLER: VMEbus IRQ1..7 under the handler mask, the
//     seven utility interrupts (Table 4-6), their vectors, and the VMEbus
//     IACK cycle when the 68030 acknowledges a VMEbus level;
//   * the INTERRUPTER: one request, release on acknowledge, status/ID;
//   * SYSTEM CONTROLLER functions when J3 says so (SCON): the arbiter
//     (priority or round robin, BCLR*, the arbitration timer), the global
//     time-out, SYSRESET* on an onboard reset;
//   * the local bus time-out and the VMEbus access time-out, and the bus
//     error status register that says which one fired.
//
// The registers' unused bits read 1: the MVME147 in the rack read the
// LCSR as f0 47 00 de c8 f3 40 ff 01 61 f8 0f f0 ff ($01..$1B) under
// Linux after 147-Bug (avme352-handoff, 2026-11-23), which is what this
// core returns for the same register contents. doc/vmechip.md has the
// decoding.
//
// THE VMEbus is not modelled as wires and timing: the chip talks to it
// through transaction ports (a master request with address, AM, size and
// data answered by DTACK or BERR; a slave request answered the same way)
// plus the arbitration and interrupt lines as levels. That is enough for
// every register-visible behaviour; the bus timing is a gap.
//
// SPDX-License-Identifier: GPL-2.0-or-later

`default_nettype none

module mvme147_vmechip #(
    parameter int SRESET_US = 200000    // SYSRESET* from SRESET (unverified)
) (
    input  var logic        clk,
    input  var logic        por,        // power-up
    input  var logic        lrst,       // any local reset of the board
    input  var logic        sysrst,     // VMEbus SYSRESET*
    input  var logic        us_en,      // one clock per microsecond
    input  var logic        scon,       // J3 pins 1-2: system controller

    // CPU access to the LCSR and the GCSR ($FFFE2000-$FFFE203F)
    input  var logic        cs,
    input  var logic        we,
    input  var logic [5:0]  addr,
    input  var logic [7:0]  din,
    output var logic [7:0]  dout,
    output var logic        dout_oe,

    // interrupts towards the PCC
    output var logic [7:1]  lirq,
    output var logic [7:1]  ui_req,     // which of them are utility interrupts

    // VMEbus-bound local cycles and acknowledges the PCC passed on
    input  var logic        lm_req,     // held until ack or berr
    input  var logic        lm_iack,    // an interrupt acknowledge at lm_addr[3:1]
    input  var logic [31:0] lm_addr,
    input  var logic [2:0]  lm_fc,
    input  var logic [2:0]  lm_size,    // 1, 2 or 4 bytes
    input  var logic        lm_write,
    input  var logic [31:0] lm_wdata,   // lanes as the 68030's: offset 0 on 31..24
    output var logic        lm_ack,
    output var logic        lm_berr,
    output var logic [31:0] lm_rdata,
    output var logic [2:0]  lm_n,       // bytes this acknowledge covered

    // local bus time-out
    input  var logic        lb_cycle,   // a local (not VMEbus) cycle is pending
    output var logic        lb_berr,

    // VMEbus master transactions
    output var logic        vm_req,
    output var logic        vm_iack,
    output var logic [31:0] vm_addr,
    output var logic [5:0]  vm_am,
    output var logic [2:0]  vm_size,
    output var logic        vm_write,
    output var logic [31:0] vm_wdata,
    input  var logic        vm_dtack,
    input  var logic        vm_berr,
    input  var logic [31:0] vm_rdata,

    // arbitration (1 = line asserted)
    output var logic [3:0]  br_out,
    input  var logic [3:0]  br_in,      // the BR*n lines, including ours
    input  var logic [3:0]  bg_in,      // BGnIN
    output var logic [3:0]  bg_out,     // BGnOUT
    input  var logic        bbsy_in,    // BBSY*, including ours
    output var logic        bbsy_out,
    input  var logic        bclr_in,
    output var logic [3:0]  arb_bg,     // system controller: grants into slot 1
    output var logic        arb_bclr,
    output var logic        arb_bbsy,   // the arbitration time-out's BBSY*

    // VMEbus slave transactions
    input  var logic        vs_req,     // one clock: a cycle addressed to the bus
    input  var logic        vs_iack,
    input  var logic        vs_iackin,
    input  var logic [31:0] vs_addr,
    input  var logic [5:0]  vs_am,
    input  var logic [2:0]  vs_size,
    input  var logic        vs_write,
    input  var logic [31:0] vs_wdata,
    output var logic        vs_dtack,
    output var logic        vs_berr,
    output var logic [31:0] vs_rdata,
    output var logic        vs_iackout,

    // the onboard DRAM as a VMEbus slave sees it
    output var logic        ls_req,
    output var logic [31:0] ls_addr,
    output var logic [2:0]  ls_size,
    output var logic        ls_write,
    output var logic [31:0] ls_wdata,
    input  var logic        ls_ack,
    input  var logic        ls_berr,
    input  var logic [31:0] ls_rdata,
    input  var logic [4:0]  rba,        // from the PCC
    input  var logic [4:0]  dram_log2,  // DRAM size, 22 (4 MB) .. 25 (32 MB)

    // other VMEbus lines and the board
    output var logic [7:1]  irq_out,
    input  var logic [7:1]  irq_in,
    input  var logic        sysfail_in,
    output var logic        sysfail_out,
    output var logic        sysreset_out,
    input  var logic        board_reset,// the PCC's reset out
    input  var logic        ds_active,  // a VMEbus data strobe is asserted
    output var logic        gto_berr,   // the global time-out drives BERR*
    input  var logic        wd_fail,    // the PCC's watchdog on BRDFAIL*
    output var logic        fail_led,
    output var logic        rh_reset    // R&H: hold the board in reset
);
    wire anyrst = lrst || sysrst;

    // ======================================================================
    // registers
    // ======================================================================
    logic        robin, brdfail;
    logic        dwb, ronr, rwd, rnever;
    logic [1:0]  rq_pend, rq_act;
    logic [7:0]  mcfg;              // DDTACK 020 MASWP CFILL MASUAT MASA16 MASA24 MASD16
    logic        slven, slvwp, slvd16;
    logic        arbto;
    logic [1:0]  vbto, acto, lbto;
    logic [7:0]  sam;               // SUPER USER EXTED STND SHORT BLOCK PRGRM DATA
    logic        amsel;
    logic [5:0]  mam;
    logic [7:1]  ien;
    logic [7:1]  umask;             // bit n enables the utility interrupt at level n
    logic [7:3]  uvb;
    logic [2:0]  il;
    logic [7:0]  statid;
    logic [2:0]  bes;               // VBERR ACTO LBTO
    logic [3:0]  gcsra;
    logic [3:0]  lm;                // location monitors, 0 = access seen
    logic        rh, isf, sighp, siglp;
    logic [7:0]  brdid;
    logic [7:0]  gp [5];
    logic        iack_flag, wpberr;

    wire maswp  = mcfg[5];
    wire masuat = mcfg[3];
    wire masa16 = mcfg[2];
    wire masa24 = mcfg[1];
    wire masd16 = mcfg[0];
    wire gcsr_on = gcsra != 4'hf;

    // ---- the CPU's register access ---------------------------------------
    wire rd_cyc = cs && !we;
    wire wr_cyc = cs && we;
    function automatic logic w(input logic [5:0] a);
        w = wr_cyc && addr == a;
    endfunction

    // ---- SRESET's SYSRESET* pulse (p. 4-23): runs through the reset it
    // causes, so only power-up stops it ------------------------------------
    logic [$clog2(SRESET_US + 1) - 1:0] sr_cnt;
    logic sr_run;
    always_ff @(posedge clk) begin
        if (por) begin
            sr_run <= 1'b0; sr_cnt <= '0;
        end else if (!sr_run && w(6'h01) && din[1]) begin
            sr_run <= 1'b1; sr_cnt <= '0;
        end else if (sr_run && us_en) begin
            if (sr_cnt == $bits(sr_cnt)'(SRESET_US - 1)) sr_run <= 1'b0;
            else sr_cnt <= sr_cnt + 1'b1;
        end
    end
    assign sysreset_out = sr_run || (scon && board_reset);

    // ---- the slave side's GCSR writes, decoded below ----------------------
    logic       vg_wr;               // a VMEbus write to the GCSR this clock
    logic [2:0] vg_reg;              // which of the eight
    logic [7:0] vg_d;
    logic [3:0] lm_hit;              // location monitor accesses this clock

    // ---- utility interrupt side effects of a local acknowledge -------------
    logic       ui_ack;              // the 68030 acknowledged a utility interrupt
    logic [2:0] ui_lvl;

    // master side events
    logic ev_vberr, ev_acto, ev_lbto, ev_wpberr, ev_iacked;

    always_ff @(posedge clk) begin
        // ---- "cleared by any reset" -----------------------------------
        if (anyrst) begin
            dwb <= 1'b0; ronr <= 1'b0; rwd <= 1'b0; rnever <= 1'b0;
            rq_pend <= 2'b11;
            lbto <= 2'b11; acto <= 2'b11;
            ien <= '0; umask <= '0; uvb <= '0;
            brdfail <= 1'b1;            // "set by any reset" (p. 4-24)
        end else begin
            if (w(6'h01)) brdfail <= din[2];
            if (w(6'h03)) begin
                dwb <= din[7]; ronr <= din[5]; rwd <= din[4]; rnever <= din[3];
                rq_pend <= din[1:0];
            end
            if (w(6'h09)) begin acto <= din[3:2]; lbto <= din[1:0]; end
            if (w(6'h0f)) ien <= din[7:1];
            if (w(6'h11)) umask <= din[7:1];
            if (w(6'h13)) uvb <= din[7:3];
        end
        // ---- "cleared by SYSRESET" --------------------------------------
        if (sysrst) begin
            robin <= 1'b0; mcfg <= 8'd0;
            slven <= 1'b0; slvwp <= 1'b0; slvd16 <= 1'b0;
            vbto <= 2'b10; arbto <= 1'b1;
            sam <= 8'd0; amsel <= 1'b0; mam <= 6'd0;
            statid <= 8'h0f;            // "D00-D03 are set, D04-D07 cleared"
            gcsra <= 4'hf;
            rh <= 1'b0; isf <= 1'b0; brdid <= 8'd0;
            gp[0] <= 8'hff; gp[1] <= 8'h00; gp[2] <= 8'h00; gp[3] <= 8'h00; gp[4] <= 8'h00;
        end else begin
            if (w(6'h01)) robin <= din[3];
            if (w(6'h05)) mcfg <= din;
            if (w(6'h07)) begin slven <= din[7]; slvwp <= din[5]; slvd16 <= din[0]; end
            if (w(6'h09)) begin arbto <= din[6]; vbto <= din[5:4]; end
            if (w(6'h0b)) sam <= din;
            if (w(6'h0d)) begin amsel <= din[7]; mam <= din[5:0]; end
            if (w(6'h17)) statid <= din;
            if (w(6'h1b)) gcsra <= din[3:0];
            // GCSR from the 68030
            if (w(6'h23)) begin rh <= din[7]; isf <= din[5]; end
            if (w(6'h25)) brdid <= din;
            for (int i = 0; i < 5; i++)
                if (w(6'(6'h27 + 2 * i))) gp[i] <= din;
            // GCSR from the VMEbus: R&H, ISF and the GP registers; BRDID
            // and global register 0 are read-only there (IH1 pp. 4-60..4-66)
            if (vg_wr) begin
                case (vg_reg)
                    3'd1: begin rh <= vg_d[7]; isf <= vg_d[5]; end
                    3'd3: gp[0] <= vg_d;
                    3'd4: gp[1] <= vg_d;
                    3'd5: gp[2] <= vg_d;
                    3'd6: gp[3] <= vg_d;
                    3'd7: gp[4] <= vg_d;
                    default: ;
                endcase
            end
        end

        // ---- SIGHP/SIGLP: set from the VMEbus, cleared by the 68030 ----
        if (sysrst) begin
            sighp <= 1'b0; siglp <= 1'b0;
        end else begin
            if (vg_wr && vg_reg == 3'd1) begin
                if (vg_d[1]) sighp <= 1'b1;
                if (vg_d[0]) siglp <= 1'b1;
            end
            if (w(6'h23) && din[1]) sighp <= 1'b0;
            if (w(6'h23) && din[0]) siglp <= 1'b0;
        end

        // ---- location monitors: cleared by an access, set by the
        // acknowledge (LM0, LM1) or a 1 from the 68030 -------------------
        if (sysrst) lm <= 4'hf;
        else begin
            lm <= lm & ~lm_hit;
            if (w(6'h21)) lm <= (lm & ~lm_hit) | din[7:4];
            if (ui_ack && ui_lvl == 3'd2) lm[0] <= 1'b1;
            if (ui_ack && ui_lvl == 3'd4) lm[1] <= 1'b1;
        end

        // ---- the interrupter (p. 4-36): release on acknowledge ----------
        if (sysrst) il <= 3'd0;
        else if (ev_iacked) il <= 3'd0;
        else if (w(6'h15)) il <= din[2:0];

        // ---- utility flags of our own ------------------------------------
        if (anyrst) begin
            iack_flag <= 1'b0; wpberr <= 1'b0;
        end else begin
            if (ev_iacked) iack_flag <= 1'b1;
            if (ev_wpberr) wpberr <= 1'b1;
            if (ui_ack && ui_lvl == 3'd3) iack_flag <= 1'b0;
            if (ui_ack && ui_lvl == 3'd7) wpberr <= 1'b0;
        end

        // ---- bus error status (p. 4-37): the latest cause only, read clears
        if (anyrst) bes <= 3'd0;
        else if (ev_vberr) bes <= 3'b100;
        else if (ev_acto) bes <= 3'b010;
        else if (ev_lbto) bes <= 3'b001;
        else if (rd_cyc && addr == 6'h19) bes <= 3'd0;
    end

    // ======================================================================
    // interrupt handler
    // ======================================================================
    logic [7:1] uireq;
    always_comb begin
        uireq[1] = siglp;
        uireq[2] = !lm[0];
        uireq[3] = iack_flag;
        uireq[4] = !lm[1];
        uireq[5] = sighp;
        uireq[6] = sysfail_in;
        uireq[7] = wpberr;
        uireq = uireq & umask;
    end
    assign lirq = uireq | (ien & irq_in);
    // for a host that has to know the vector before the acknowledge: at a
    // level where a utility interrupt is pending the chip answers itself
    // (UVB | level), otherwise the acknowledge goes to the VMEbus
    assign ui_req = uireq;
    assign irq_out = (il == 3'd0) ? 7'd0 : 7'(1 << (il - 3'd1));

    // ======================================================================
    // system controller: arbiter
    // ======================================================================
    logic        g_out;             // a grant is outstanding
    logic [1:0]  g_lvl, last_lvl;
    logic [8:0]  arb_us;
    logic        arb_to;
    logic [1:0]  pick;
    logic        any_br;
    always_comb begin
        any_br = |br_in;
        pick = last_lvl;
        if (robin) begin
            // round robin: the next level below the last granted, wrapping
            for (int k = 4; k >= 1; k--)
                if (br_in[2'(last_lvl - 2'(k))]) pick = 2'(last_lvl - 2'(k));
        end else begin
            for (int l = 0; l < 4; l++)
                if (br_in[l]) pick = 2'(l);
        end
    end
    always_ff @(posedge clk) begin
        if (sysrst || !scon) begin
            g_out <= 1'b0; g_lvl <= 2'd0; last_lvl <= 2'd0; arb_us <= '0; arb_to <= 1'b0;
        end else begin
            arb_to <= 1'b0;
            if (!g_out) begin
                arb_us <= '0;
                if (!bbsy_in && any_br) begin
                    g_out <= 1'b1; g_lvl <= pick; last_lvl <= pick;
                end
            end else if (bbsy_in) begin
                g_out <= 1'b0;          // the requester took the bus
            end else if (us_en) begin
                // ARBTO: BBSY* not seen within 410 us of the grant
                if (arbto && arb_us == 9'd409) begin
                    g_out <= 1'b0; arb_to <= 1'b1;
                end else
                    arb_us <= arb_us + 9'd1;
            end
        end
    end
    assign arb_bg   = g_out ? 4'(1 << g_lvl) : 4'd0;
    assign arb_bbsy = arb_to;
    // BCLR* in priority mode: a request above the current owner's level
    always_comb begin
        arb_bclr = 1'b0;
        if (scon && !robin && bbsy_in && !g_out)
            for (int l = 0; l < 4; l++)
                if (br_in[l] && 2'(l) > last_lvl) arb_bclr = 1'b1;
    end

    // ======================================================================
    // requester and master
    // ======================================================================
    typedef enum logic [2:0] { M_IDLE, M_UTIL, M_WAIT, M_CYC, M_POST, M_DONE } mst_t;
    mst_t ms;
    logic        dhb;               // we hold the bus
    logic        want;              // the master wants the bus
    logic        ronr_blk;          // RONR: wait for BR* on our level to go
    logic [15:0] acto_us;
    logic        posted;            // a posted write is pending
    logic [31:0] p_addr, p_wdata;
    logic [5:0]  p_am;
    logic [2:0]  p_size;

    // the address modifier for the current request (Table 4-5, p. 4-26)
    wire adr16 = lm_addr >= 32'hffff0000;
    wire adr24 = lm_addr < 32'h01000000 || lm_addr[31:24] == 8'hf0;
    logic [5:0] am_now;
    always_comb begin
        if (amsel) am_now = mam;
        else if (masa16 || adr16) am_now = {3'b101, lm_fc};
        else if (masa24 || adr24) am_now = {3'b111, lm_fc};
        else am_now = {3'b001, lm_fc};
    end
    wire [31:0] va_now = (am_now[5:3] == 3'b101) ? {16'd0, lm_addr[15:0]} :
                         (am_now[5:3] == 3'b111) ? {8'd0, lm_addr[23:0]} : lm_addr;

    // bytes the cycle can move: D16 above $F0000000 or with MASD16; UAT
    // with MASUAT on D32 (pp. 4-25, 4-26)
    wire d16 = masd16 || lm_addr >= 32'hf0000000;
    logic [2:0] nb;
    always_comb begin
        logic [1:0] o;
        o = lm_addr[1:0];
        if (lm_iack) nb = 3'd1;
        else if (d16) nb = (o[0] || lm_size == 3'd1) ? 3'd1 : 3'd2;
        else if (masuat) nb = (lm_size < 3'd4 - {1'b0, o}) ? lm_size : 3'd4 - {1'b0, o};
        else if (o[0] || lm_size == 3'd1) nb = 3'd1;
        else if (o == 2'd2 || lm_size < 3'd4) nb = 3'd2;
        else nb = 3'd4;
    end

    // a request that needs the bus: not a utility interrupt answered locally
    wire util_hit = lm_iack && uireq[lm_addr[3:1]];
    wire post_ok  = maswp && lm_write && !lm_iack && (!slven || dhb);

    // the ACTO period (p. 4-30)
    logic [15:0] acto_lim;
    always_comb
        case (acto)
            2'd0: acto_lim = 16'd102;
            2'd1: acto_lim = 16'd1600;
            2'd2: acto_lim = 16'd51000;
            default: acto_lim = 16'hffff;
        endcase

    // release: hold the bus while a cycle runs, a posted write waits, DWB
    // or RNEVER, or in release-on-request mode until someone else asks
    // (p. 5-6)
    wire cyc_busy = (ms == M_WAIT && lm_req) || ms == M_CYC || ms == M_POST || posted;
    wire br_other = |(br_in & ~br_out) || bclr_in;
    wire keep     = cyc_busy || dwb || rnever || (!rwd && !br_other);
    assign want = dwb || posted || ((ms == M_WAIT || ms == M_IDLE) && lm_req && !util_hit);

    always_ff @(posedge clk) begin
        if (anyrst) begin
            dhb <= 1'b0; ronr_blk <= 1'b0; rq_act <= 2'b11;
        end else begin
            if (!dhb) begin
                if (want && !ronr_blk && bg_in[rq_act]) dhb <= 1'b1;
                if (ronr_blk && !br_in[rq_act]) ronr_blk <= 1'b0;
            end else if (!keep) begin
                dhb <= 1'b0;
                rq_act <= rq_pend;      // the level lags until a release
                ronr_blk <= ronr;
            end
        end
    end
    assign br_out   = (want && !dhb && !ronr_blk) ? 4'(1 << rq_act) : 4'd0;
    assign bbsy_out = dhb;
    assign bg_out   = bg_in & ~((want && !dhb && !ronr_blk) ? 4'(1 << rq_act) : 4'd0);

    // the master's own cycles
    always_comb begin
        vm_req = 1'b0; vm_iack = 1'b0; vm_write = 1'b0;
        vm_addr = va_now; vm_am = am_now; vm_size = nb; vm_wdata = lm_wdata;
        if (ms == M_POST) begin
            vm_req = 1'b1; vm_write = 1'b1;
            vm_addr = p_addr; vm_am = p_am; vm_size = p_size; vm_wdata = p_wdata;
        end else if (ms == M_CYC) begin
            vm_req = 1'b1; vm_iack = lm_iack; vm_write = lm_write && !lm_iack;
            if (lm_iack) vm_addr = {28'd0, lm_addr[3:1], 1'b1};
        end
    end

    always_ff @(posedge clk) begin
        lm_ack <= 1'b0; lm_berr <= 1'b0;
        ev_vberr <= 1'b0; ev_acto <= 1'b0; ev_wpberr <= 1'b0;
        ui_ack <= 1'b0;
        if (anyrst) begin
            ms <= M_IDLE; posted <= 1'b0; acto_us <= '0;
        end else begin
            case (ms)
                // a posted write is finished before anything else starts
                M_IDLE: if (posted) begin
                    if (dhb) ms <= M_POST;
                end else if (lm_req) begin
                    acto_us <= '0;
                    if (util_hit) begin
                        lm_rdata <= {24'd0, uvb, lm_addr[3:1]};
                        ui_ack <= 1'b1; ui_lvl <= lm_addr[3:1];
                        lm_n <= 3'd1;
                        ms <= M_UTIL;
                    end else
                        ms <= M_WAIT;
                end
                M_UTIL: begin lm_ack <= 1'b1; ms <= M_DONE; end
                M_WAIT: if (!lm_req) ms <= M_IDLE;
                    else if (post_ok) begin
                        // acknowledged now, finished on the bus later
                        posted <= 1'b1;
                        p_addr <= va_now; p_am <= am_now; p_size <= nb; p_wdata <= lm_wdata;
                        lm_n <= nb; lm_ack <= 1'b1;
                        ms <= M_DONE;
                    end else if (dhb) ms <= M_CYC;
                    else if (!dhb && us_en) begin
                        if (acto_us == acto_lim - 16'd1) begin
                            ev_acto <= 1'b1; lm_berr <= 1'b1; ms <= M_DONE;
                        end else
                            acto_us <= acto_us + 16'd1;
                    end
                M_CYC: if (vm_berr) begin
                    ev_vberr <= 1'b1; lm_berr <= 1'b1; ms <= M_DONE;
                end else if (vm_dtack) begin
                    lm_rdata <= vm_rdata; lm_n <= nb; lm_ack <= 1'b1;
                    ms <= M_DONE;
                end
                M_POST: if (vm_berr) begin
                    ev_wpberr <= 1'b1; posted <= 1'b0; ms <= M_IDLE;
                end else if (vm_dtack) begin
                    posted <= 1'b0; ms <= M_IDLE;
                end
                M_DONE: if (!lm_req) ms <= M_IDLE;
                default: ms <= M_IDLE;
            endcase
        end
    end

    // ======================================================================
    // local bus time-out (p. 4-29) and the global time-out (p. 4-30)
    // ======================================================================
    logic [8:0] lb_us, gt_us;
    logic [8:0] lbto_lim, vbto_lim;
    always_comb begin
        case (lbto)
            2'd0: lbto_lim = 9'd102;
            2'd1: lbto_lim = 9'd205;
            default: lbto_lim = 9'd410;
        endcase
        case (vbto)
            2'd0: vbto_lim = 9'd102;
            2'd1: vbto_lim = 9'd205;
            default: vbto_lim = 9'd410;
        endcase
    end
    always_ff @(posedge clk) begin
        lb_berr <= 1'b0; ev_lbto <= 1'b0;
        if (anyrst || !lb_cycle) lb_us <= '0;
        else if (us_en && lbto != 2'b11) begin
            if (lb_us == lbto_lim - 9'd1) begin
                lb_berr <= 1'b1; ev_lbto <= 1'b1; lb_us <= '0;
            end else
                lb_us <= lb_us + 9'd1;
        end
        if (sysrst || !scon || !ds_active) begin
            gt_us <= '0; gto_berr <= 1'b0;
        end else if (us_en && vbto != 2'b11 && !gto_berr) begin
            if (gt_us == vbto_lim - 9'd1) gto_berr <= 1'b1;
            else gt_us <= gt_us + 9'd1;
        end
    end

    // ======================================================================
    // VMEbus slave: interrupter, GCSR, location monitors, DRAM
    // ======================================================================
    wire [15:1] a16 = vs_addr[15:1];

    // the GCSR: supervisor short I/O, odd addresses, base GCSRA7..4
    wire gcsr_sel = !vs_iack && gcsr_on && vs_am == 6'h2d && a16[15:8] == 8'd0 &&
                    a16[7:4] == gcsra;
    // the byte of the access that is on an odd address
    wire [1:0] odd_lane = vs_size == 3'd1 ? ~vs_addr[1:0] : (vs_addr[1] ? 2'd0 : 2'd2);
    wire       has_odd  = vs_addr[0] || vs_size != 3'd1;
    wire [2:0] g_reg    = a16[3:1];

    // location monitors: $00F0..$00F7 in supervisor short I/O (p. 4-39)
    always_comb begin
        lm_hit = 4'd0;
        if (vs_req && !vs_iack && gcsr_on && vs_am == 6'h2d && a16[15:3] == 13'h1e)
            lm_hit[a16[2:1]] = 1'b1;
    end

    // DRAM: the slave AM register's three groups (p. 4-31), the base from
    // RBA (Table 4-2), SLVEN
    logic am_ok, a32_hit, a24_hit;
    logic [31:0] dsz, base, off;
    always_comb begin
        logic g1, g2, g3;
        g1 = (vs_am[1:0] == 2'b01 && sam[0]) || (vs_am[1:0] == 2'b10 && sam[1]) ||
             (vs_am[1:0] == 2'b11 && sam[2]);
        g2 = (vs_am[5:3] == 3'b001 && sam[5]) || (vs_am[5:3] == 3'b111 && sam[4]) ||
             (vs_am[5:3] == 3'b101 && sam[3]);
        g3 = (vs_am[2] && sam[7]) || (!vs_am[2] && sam[6]);
        am_ok = g1 && g2 && g3;
        dsz  = 32'd1 << dram_log2;
        if (rba >= 5'd28) base = {27'd0, rba - 5'd28} << dram_log2;
        else base = {27'd0, rba} << dram_log2;
        off = vs_addr - base;
        // A32: the window; rows 28 and 29 exist only for 16 and 32 MB
        a32_hit = vs_am[5:3] == 3'b001 && vs_addr >= base && off < dsz &&
                  (rba < 5'd28 || (rba <= 5'd29 && dram_log2 >= 5'd24));
        // A24: below 16 MB only; for rows 28 and 29, $000000..$7FFFFF
        if (rba >= 5'd28)
            a24_hit = rba <= 5'd29 && dram_log2 >= 5'd24 && vs_addr[23] == 1'b0;
        else
            a24_hit = base < 32'h01000000 && {8'd0, vs_addr[23:0]} >= base &&
                      {8'd0, vs_addr[23:0]} - base < dsz;
        a24_hit = a24_hit && vs_am[5:3] == 3'b111;
    end
    wire [31:0] a24_off = {8'd0, vs_addr[23:0]} - ((rba >= 5'd28) ? 32'd0 : base);
    wire dram_sel = !vs_iack && slven && am_ok && (a32_hit || a24_hit) &&
                    !(slvd16 && vs_size == 3'd4);

    // the slave's own small machine: DRAM accesses (posted or not)
    typedef enum logic [1:0] { V_IDLE, V_DRAM, V_POST } sst_t;
    sst_t vsst;
    logic [31:0] v_addr, v_wdata;
    logic [2:0]  v_size;
    logic        v_write;

    // GCSR read value, both sides
    logic [7:0] gcsr_val [8];
    always_comb begin
        gcsr_val[0] = {lm, 4'b0001};
        gcsr_val[1] = {rh, scon, isf, brdfail || wd_fail, 2'b11, sighp, siglp};
        gcsr_val[2] = brdid;
        for (int i = 0; i < 5; i++) gcsr_val[3 + i] = gp[i];
    end

    always_comb begin
        vs_iackout = vs_iack && vs_iackin && !(il != 3'd0 && vs_addr[3:1] == il);
        ev_iacked  = vs_req && vs_iack && vs_iackin && il != 3'd0 && vs_addr[3:1] == il;
        vg_wr  = vs_req && gcsr_sel && vs_write && has_odd;
        vg_reg = g_reg;
        vg_d   = vs_wdata[{odd_lane, 3'b000} +: 8];
    end

    always_ff @(posedge clk) begin
        vs_dtack <= 1'b0; vs_berr <= 1'b0;
        ls_req <= ls_req && !ls_ack && !ls_berr;
        if (anyrst) begin
            vsst <= V_IDLE; ls_req <= 1'b0;
        end else begin
            case (vsst)
                V_IDLE: if (vs_req) begin
                    if (ev_iacked) begin
                        vs_dtack <= 1'b1;
                        vs_rdata <= {24'd0, statid};
                    end else if (gcsr_sel) begin
                        vs_dtack <= 1'b1;
                        vs_rdata <= {4{gcsr_val[g_reg]}};
                    end else if (dram_sel) begin
                        v_addr  <= a32_hit ? off : a24_off;
                        v_size  <= vs_size; v_write <= vs_write; v_wdata <= vs_wdata;
                        ls_req  <= 1'b1;
                        if (vs_write && slvwp) begin
                            vs_dtack <= 1'b1;   // SLVWP: acknowledged before the write
                            vsst <= V_POST;
                        end else
                            vsst <= V_DRAM;
                    end
                end
                V_DRAM: if (ls_ack || ls_berr) begin
                    vs_dtack <= ls_ack && !ls_berr;
                    vs_berr  <= ls_berr;
                    vs_rdata <= ls_rdata;
                    vsst <= V_IDLE;
                end
                V_POST: if (ls_ack || ls_berr) vsst <= V_IDLE;
                default: vsst <= V_IDLE;
            endcase
        end
    end
    assign ls_addr  = v_addr;
    assign ls_size  = v_size;
    assign ls_write = v_write;
    assign ls_wdata = v_wdata;

    // ======================================================================
    // board lines
    // ======================================================================
    wire brdfail_line = brdfail || wd_fail;
    assign fail_led    = brdfail_line;
    assign sysfail_out = brdfail_line && !isf;
    assign rh_reset    = rh;

    // ======================================================================
    // the CPU's reads
    // ======================================================================
    always_comb begin
        dout = 8'hff;
        dout_oe = cs && addr[0] && (addr <= 6'h1b || (addr >= 6'h21 && addr <= 6'h2f));
        case (addr)
            6'h01: dout = {4'hf, robin, brdfail, sr_run, scon};
            6'h03: dout = {dwb, dhb, ronr, rwd, rnever, 1'b1, rq_act};
            6'h05: dout = mcfg;
            6'h07: dout = {slven, 1'b1, slvwp, 4'hf, slvd16};
            6'h09: dout = {1'b1, arbto, vbto, acto, lbto};
            6'h0b: dout = sam;
            6'h0d: dout = {amsel, 1'b1, mam};
            6'h0f: dout = {ien, 1'b1};
            6'h11: dout = {umask, 1'b1};
            // UID2..0 reflect A3..A1 of the cycle: on a plain read of this
            // register that is %001 (IH1 p. 4-52)
            6'h13: dout = {uvb, addr[3:1]};
            6'h15: dout = {5'h1f, il};
            6'h17: dout = statid;
            6'h19: dout = {4'hf, 1'b0, bes};
            6'h1b: dout = {4'hf, gcsra};
            6'h21, 6'h23, 6'h25, 6'h27, 6'h29, 6'h2b, 6'h2d, 6'h2f:
                dout = gcsr_val[addr[3:1]];
            default: dout = 8'hff;
        endcase
    end
endmodule

`default_nettype wire
