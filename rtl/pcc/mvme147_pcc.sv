// mvme147_pcc.sv - the MVME147's Peripheral Channel Controller (PCC).
//
// The PCC is the board's local interrupter/handler and the home of its
// odds and ends: the SCSI DMA channel and the WD33C93's bus, two tick
// timers, the watchdog, the printer port, the RESET and ABORT switches,
// AC fail, and control bits for DRAM parity, the VMEbus slave base and
// the LANCE's DRAM window.
//
// Every register and bit below is from the MVME147S MPU VMEmodule User's
// Manual (MVME147S/D3, April 2000), chapter 4, cross-checked against the
// MVME147 Installation and Use manual (VME147A/IH1, May 1996), chapter 4.
// doc/pcc.md lists, register by register, which page settled it and
// where the two manuals disagree.
//
// THE CPU PORT is synchronous and byte-laned: `addr[5:2]` picks a
// longword of the 48-byte register file, `be[3]` is the byte at offset 0
// (D31-24, the 68030's lane for it) down to `be[0]` at offset 3. A write
// takes effect on the clock `cs && we` is high; reads have no side
// effects, so `dout` is a function of the address alone. `cs_lpt` is the
// printer data/status byte ($FFFE2800) and `cs_scsi` the WD33C93
// ($FFFE4000, A0 = address/data); both are 8-bit ports, so a read
// returns the byte on every lane.
//
// INTERRUPTS. Each source's status bit is described per register in the
// manual; the board's interrupt request is the highest level among the
// PCC's own sources and the VMEchip's requests (`vme_lirq`), all gated by
// the master enable MIntEn ($FFFE1027 bit 4: "When this bit is low, all
// interrupts on the MVME147 are disabled", IH1 p. 4-23; and "the master
// interrupt enable bit in the PCC must also be set for VMEbus IRQs to get
// through", D3 p. 4-32). On an acknowledge at level L the PCC answers if
// one of its sources requests at L (vector = IVB7..4 : source id, D3
// p. 4-20) or hands the cycle to the Z8530 for a serial interrupt whose
// Int/Ext* bit is 0, and otherwise passes the acknowledge on to the
// VMEchip ("Within a level, the interrupts from the PCC have the highest
// priority followed by the VMEchip", D3 p. 5-17).
//
// SPDX-License-Identifier: GPL-2.0-or-later

`default_nettype none

module mvme147_pcc #(
    parameter logic [7:0] REV = 8'h00,  // $FFFE102F; "initial parts ... level 0"
    parameter int DEBOUNCE = 4          // tick periods a switch must hold (unverified)
) (
    input  var logic        clk,
    input  var logic        rst,        // any board reset
    input  var logic        por,        // power-up reset (with rst)
    input  var logic        tick_en,    // one clock every 6.25 us
    input  var logic        us_en,      // one clock every microsecond

    // CPU port
    input  var logic        cs,
    input  var logic        cs_lpt,
    input  var logic        cs_scsi,
    input  var logic        we,
    input  var logic [5:2]  addr,
    input  var logic [3:0]  be,
    input  var logic [31:0] din,
    output var logic [31:0] dout,
    output var logic        dout_oe,
    input  var logic        cpu_berr,   // the 68030 took a bus error (one clock)
    input  var logic        par_err,    // a parity error on a CPU DRAM access (one clock)

    // interrupts
    input  var logic [7:1]  vme_lirq,   // the VMEchip's requests, by level
    output var logic [2:0]  ipl,        // level requested of the 68030, 0 = none
    input  var logic        iack,       // an interrupt acknowledge cycle
    input  var logic [2:0]  iack_lvl,   // its level (A3..A1)
    output var logic [7:0]  iack_vec,
    output var logic        iack_vec_oe,// the PCC supplies the vector
    output var logic        iack_scc,   // the Z8530 supplies it
    output var logic        iack_pass,  // IACKOUT to the VMEchip

    // board inputs, as levels (1 = active)
    input  var logic        abort_sw,
    input  var logic        reset_sw,
    input  var logic        acfail,
    input  var logic        scc_int,
    input  var logic        lan_int,
    input  var logic        sbic_int,
    input  var logic        scsi_rst_in,

    // board outputs
    output var logic        reset_out,  // reset the board
    output var logic        wd_fail,    // watchdog time-out: FAIL LED, BRDFAIL*
    output var logic        scsi_rst_out,
    output var logic [1:0]  par_en,
    output var logic        wwpar,
    output var logic        lbto_en,
    output var logic [4:0]  rba,
    output var logic        waitrmc,
    output var logic [1:0]  lana,

    // printer
    output var logic [7:0]  lpt_data,
    output var logic        lpt_strobe, // 1 = STB* asserted
    output var logic        lpt_prime,  // 1 = INPUT PRIME asserted
    input  var logic        lpt_ack_n,
    input  var logic        lpt_fault_n,
    input  var logic        lpt_select,
    input  var logic        lpt_pe,
    input  var logic        lpt_busy,
    input  var logic        stat12,     // fused +12 V good
    input  var logic [1:0]  brev,       // status bits 2..1 (doc/pcc.md)

    // WD33C93: CPU side
    output var logic        sbic_cs,
    output var logic        sbic_a0,
    output var logic        sbic_we,
    output var logic [7:0]  sbic_wdata,
    input  var logic [7:0]  sbic_rdata,

    // DMA: memory
    output var logic        mreq,
    output var logic [31:0] maddr,
    output var logic [2:0]  msize,
    output var logic        mwrite,
    output var logic [2:0]  mfc,
    output var logic [31:0] mwdata,
    input  var logic        mack,
    input  var logic        merr,
    input  var logic [1:0]  mport,
    input  var logic [31:0] mrdata,

    // DMA: WD33C93 data
    input  var logic        sc_drq,
    output var logic        sc_dack,
    output var logic        sc_dir,
    output var logic [7:0]  sc_wdata,
    input  var logic [7:0]  sc_rdata
);
    // ---- source ids (the low nibble of the vector, D3 p. 4-20) ---------
    localparam int ID_ACFAIL = 0, ID_BERR = 1, ID_ABORT = 2, ID_SERIAL = 3,
                   ID_LAN = 4, ID_SCSI = 5, ID_DMA = 6, ID_LPT = 7,
                   ID_T1 = 8, ID_T2 = 9, ID_SW1 = 10, ID_SW2 = 11;

    // ---- the byte being written, and its address -----------------------
    // we_b[a]: byte register a is written on this clock; wd[a]: its data
    wire       wr = cs && we;
    wire [3:0] lw = addr[5:2];
    logic       we_b [48];
    logic [7:0] wd   [48];
    always_comb
        for (int a = 0; a < 48; a++) begin
            we_b[a] = wr && lw == 4'(a / 4) && be[3 - (a % 4)];
            wd[a]   = din[(3 - (a % 4)) * 8 +: 8];
        end

    // the byte offset of a single-byte access (8-bit ports)
    logic [1:0] boff;
    always_comb begin
        boff = 2'd3;
        if (be[3]) boff = 2'd0;
        else if (be[2]) boff = 2'd1;
        else if (be[1]) boff = 2'd2;
    end
    wire [1:0] blane = ~boff;
    wire [7:0] bdin = din[{blane, 3'b000} +: 8];

    // ---- board inputs ----------------------------------------------------
    logic abort_lv, reset_lv, acf_lv, acf_now, scc_now, lan_now, sbic_now;
    logic srst_now, srst_lv;
    logic ack_now, flt_now, sel_now, pe_now, bsy_now;
    logic abort_raw, reset_raw;

    mvc_sync u_abort (.clk, .rst, .tick(tick_en), .pin(abort_sw), .level(), .now(abort_raw), .rise(), .fall());
    mvc_sync u_reset (.clk, .rst, .tick(tick_en), .pin(reset_sw), .level(), .now(reset_raw), .rise(), .fall());
    mvc_sync u_acf   (.clk, .rst, .tick(tick_en), .pin(acfail),   .level(acf_lv), .now(acf_now), .rise(), .fall());
    mvc_sync u_scc   (.clk, .rst, .tick(tick_en), .pin(scc_int),  .level(), .now(scc_now), .rise(), .fall());
    mvc_sync u_lan   (.clk, .rst, .tick(tick_en), .pin(lan_int),  .level(), .now(lan_now), .rise(), .fall());
    mvc_sync u_sbic  (.clk, .rst, .tick(tick_en), .pin(sbic_int), .level(), .now(sbic_now), .rise(), .fall());
    mvc_sync u_srst  (.clk, .rst, .tick(tick_en), .pin(scsi_rst_in), .level(srst_lv), .now(srst_now), .rise(), .fall());
    mvc_sync u_ack   (.clk, .rst, .tick(tick_en), .pin(lpt_ack_n), .level(ack_lv), .now(ack_now), .rise(), .fall());
    mvc_sync u_flt   (.clk, .rst, .tick(tick_en), .pin(lpt_fault_n), .level(flt_lv), .now(flt_now), .rise(), .fall());
    mvc_sync u_sel   (.clk, .rst, .tick(tick_en), .pin(lpt_select), .level(), .now(sel_now), .rise(), .fall());
    mvc_sync u_pe    (.clk, .rst, .tick(tick_en), .pin(lpt_pe), .level(), .now(pe_now), .rise(), .fall());
    mvc_sync u_bsy   (.clk, .rst, .tick(tick_en), .pin(lpt_busy), .level(), .now(bsy_now), .rise(), .fall());

    // The switches "are debounced" (D3 p. 5-11); the time is not given.
    logic [7:0] ab_cnt, rs_cnt;
    always_ff @(posedge clk) begin
        if (rst) begin
            abort_lv <= abort_raw; ab_cnt <= 8'd0;
        end else if (tick_en) begin
            if (abort_raw == abort_lv) ab_cnt <= 8'd0;
            else if (ab_cnt == 8'(DEBOUNCE - 1)) begin abort_lv <= abort_raw; ab_cnt <= 8'd0; end
            else ab_cnt <= ab_cnt + 8'd1;
        end
        // the RESET switch is debounced through reset: it must be able
        // to hold the board in reset for as long as it is pressed
        if (por) begin
            reset_lv <= 1'b0; rs_cnt <= 8'd0;
        end else if (tick_en) begin
            if (reset_raw == reset_lv) rs_cnt <= 8'd0;
            else if (rs_cnt == 8'(DEBOUNCE - 1)) begin reset_lv <= reset_raw; rs_cnt <= 8'd0; end
            else rs_cnt <= rs_cnt + 8'd1;
        end
    end

    // ---- registers -------------------------------------------------------
    logic [15:0] t_pre [2];
    logic [3:0]  t_ic  [2];         // IEn, IL2..0
    logic        t_ist [2];
    logic [1:0]  t_ctl [2];         // EnaCnt, Enable
    logic [15:0] t_cnt [2];
    logic [3:0]  t_ovf [2];
    logic        t_carry [2];

    logic        acf_ien, acf_ist, acf_prev;
    logic [3:0]  wd_lim;
    logic        wd_to, wd_rst, wd_en;
    logic [3:0]  wd_cnt;
    logic [3:0]  lpt_ic;            // IEn, IL
    logic        lpt_pol, lpt_fi, lpt_ai;
    logic [3:0]  lpt_ctl;           // InPrim, Strobe, StbTim, Mode
    logic [3:0]  dma_ic;
    logic        dma_ist, dma_prev;
    logic        berr_ien, berr_ist;
    logic        abt_ien, abt_ist, abt_prev;
    logic [2:0]  tblfc;
    logic [4:0]  ser_ic;            // Int/Ext*, IEn, IL
    logic [7:0]  gpc;
    logic [3:0]  lan_ic;
    logic        pureset, parerr;
    logic [4:0]  scsi_ic;           // RstSCSI, IEn, IL
    logic        scsi_rsti, scsi_prev;
    logic [7:0]  slave;
    logic [3:0]  sw1_ic, sw2_ic;
    logic [3:0]  ivb;

    // timers
    for (genvar i = 0; i < 2; i++) begin : g_t
        localparam logic [5:0] PRE = 6'h10 + 6'(i * 4), IC = 6'h18 + 6'(i * 2), CT = 6'h19 + 6'(i * 2);
        mvme147_pcc_timer u_t (
            .clk, .rst, .tick(tick_en), .preload(t_pre[i]),
            .enable(t_ctl[i][0]), .cnt_en(t_ctl[i][1]),
            .clr_ovf(we_b[CT] && wd[CT][2]),
            .count(t_cnt[i]), .ovf(t_ovf[i]), .carry(t_carry[i]));

        always_ff @(posedge clk) begin
            // preload: "not affected by reset"
            if (we_b[PRE])     t_pre[i][15:8] <= wd[PRE];
            if (we_b[PRE + 1]) t_pre[i][7:0]  <= wd[PRE + 1];
            if (rst) begin
                t_ic[i] <= 4'd0; t_ist[i] <= 1'b0; t_ctl[i] <= 2'd0;
            end else begin
                if (we_b[IC]) t_ic[i] <= wd[IC][3:0];
                if (we_b[CT]) t_ctl[i] <= wd[CT][1:0];
                // set by a carry while enabled; cleared by a 1 or by
                // disabling (D3 p. 4-5)
                if (t_carry[i] && t_ic[i][3]) t_ist[i] <= 1'b1;
                if ((we_b[IC] && (wd[IC][7] || !wd[IC][3])) || !t_ic[i][3]) t_ist[i] <= 1'b0;
            end
        end
    end

    // ---- watchdog (D3 p. 4-8) ------------------------------------------
    always_ff @(posedge clk) begin
        if (rst) begin
            wd_lim <= 4'd0; wd_rst <= 1'b0; wd_en <= 1'b0; wd_cnt <= 4'd0;
        end else begin
            if (we_b[6'h1d]) begin
                wd_lim <= wd[6'h1d][7:4]; wd_rst <= wd[6'h1d][2]; wd_en <= wd[6'h1d][0];
            end
            if (we_b[6'h1d] && wd[6'h1d][1]) wd_cnt <= 4'd0;
            else if (wd_en && t_carry[0]) wd_cnt <= wd_cnt + 4'd1;
        end
        // WdTO: "cleared by power up reset" (D3); IH1 says "by reset",
        // which would erase the evidence of the reset it causes
        if (por) wd_to <= 1'b0;
        else begin
            if (we_b[6'h1d] && wd[6'h1d][3]) wd_to <= 1'b0;
            // not on the clock that clears the count: the comparison is
            // against the cleared count (unverified)
            if (!rst && wd_en && wd_cnt == wd_lim && !(we_b[6'h1d] && wd[6'h1d][1]))
                wd_to <= 1'b1;
        end
    end
    assign wd_fail = wd_to;

    // ---- the other control and interrupt registers ----------------------
    logic dma_done;
    wire acf_act  = acf_ien && acf_lv;
    wire abt_act  = abt_ien && abort_lv;
    wire dma_act  = dma_ic[3] && dma_done;
    wire srst_act = scsi_ic[3] && srst_lv;
    logic ack_lv, flt_lv, ack_prev, flt_prev;
    wire ack_act  = lpt_ic[3] && (lpt_pol ? !ack_lv : ack_lv);
    wire flt_act  = lpt_ic[3] && !flt_lv;

    always_ff @(posedge clk) begin
        if (rst) begin
            acf_ien <= 1'b0; acf_ist <= 1'b0; acf_prev <= 1'b0;
            lpt_ic <= 4'd0; lpt_pol <= 1'b0; lpt_fi <= 1'b0; lpt_ai <= 1'b0;
            ack_prev <= 1'b0; flt_prev <= 1'b0;
            lpt_ctl <= 4'd0;
            dma_ic <= 4'd0; dma_ist <= 1'b0; dma_prev <= 1'b0;
            berr_ien <= 1'b0; berr_ist <= 1'b0;
            abt_ien <= 1'b0; abt_ist <= 1'b0; abt_prev <= 1'b0;
            tblfc <= 3'd0; ser_ic <= 5'd0; gpc <= 8'd0; lan_ic <= 4'd0;
            parerr <= 1'b0;
            scsi_ic <= 5'd0; scsi_rsti <= 1'b0; scsi_prev <= 1'b0;
            slave <= 8'd0; sw1_ic <= 4'd0; sw2_ic <= 4'd0; ivb <= 4'd0;
        end else begin
            // AC fail, level 7: "set on the leading edge of interrupt
            // enable and AC Fail" (D3 p. 4-7)
            if (we_b[6'h1c]) acf_ien <= wd[6'h1c][3];
            acf_prev <= acf_act;
            if (acf_act && !acf_prev) acf_ist <= 1'b1;
            if ((we_b[6'h1c] && (wd[6'h1c][7] || !wd[6'h1c][3])) || !acf_ien) acf_ist <= 1'b0;

            // printer (D3 pp. 4-8, 4-9): ACKInt on the leading edge of
            // enable AND the selected level of ACK* (high for ACKPol 0, so
            // its rising edge; low for ACKPol 1, its falling edge), as AC
            // fail and abort are described. Selecting the polarity of a
            // level ACK* already has is an edge too: 147-Diag's PCC test
            // writes ACKPol|IEn with no printer attached and expects
            // ACKInt ($B8, 147Bug 2.5 at $FF801A18).
            if (we_b[6'h1e]) begin lpt_ic <= wd[6'h1e][3:0]; lpt_pol <= wd[6'h1e][4]; end
            ack_prev <= ack_act;
            flt_prev <= flt_act;
            if (ack_act && !ack_prev) lpt_ai <= 1'b1;
            if (flt_act && !flt_prev) lpt_fi <= 1'b1;
            if ((we_b[6'h1e] && (wd[6'h1e][5] || !wd[6'h1e][3])) || !lpt_ic[3]) lpt_ai <= 1'b0;
            if ((we_b[6'h1e] && (wd[6'h1e][6] || !wd[6'h1e][3])) || !lpt_ic[3]) lpt_fi <= 1'b0;
            if (we_b[6'h1f]) lpt_ctl <= wd[6'h1f][3:0];

            // DMA, "leading edge of interrupt enable and DMA DONE" (p. 4-10)
            if (we_b[6'h20]) dma_ic <= wd[6'h20][3:0];
            dma_prev <= dma_act;
            if (dma_act && !dma_prev) dma_ist <= 1'b1;
            if ((we_b[6'h20] && (wd[6'h20][7] || !wd[6'h20][3])) || !dma_ic[3]) dma_ist <= 1'b0;

            // bus error, level 7 (p. 4-11)
            if (we_b[6'h22]) berr_ien <= wd[6'h22][3];
            if (cpu_berr && berr_ien) berr_ist <= 1'b1;
            if ((we_b[6'h22] && (wd[6'h22][7] || !wd[6'h22][3])) || !berr_ien) berr_ist <= 1'b0;

            // abort, level 7 (p. 4-13)
            if (we_b[6'h24]) abt_ien <= wd[6'h24][3];
            abt_prev <= abt_act;
            if (abt_act && !abt_prev) abt_ist <= 1'b1;
            if ((we_b[6'h24] && (wd[6'h24][7] || !wd[6'h24][3])) || !abt_ien) abt_ist <= 1'b0;

            if (we_b[6'h25]) tblfc <= wd[6'h25][2:0];
            if (we_b[6'h26]) ser_ic <= wd[6'h26][4:0];
            if (we_b[6'h27]) gpc <= wd[6'h27];
            if (we_b[6'h28]) lan_ic <= wd[6'h28][3:0];

            // general purpose status (p. 4-16)
            if (par_err) parerr <= 1'b1;
            if (we_b[6'h29] && wd[6'h29][0]) parerr <= 1'b0;

            // SCSI port (pp. 4-16, 4-17)
            if (we_b[6'h2a]) scsi_ic <= wd[6'h2a][4:0];
            scsi_prev <= srst_act;
            if (srst_act && !scsi_prev) scsi_rsti <= 1'b1;
            if ((we_b[6'h2a] && (wd[6'h2a][6] || !wd[6'h2a][3])) || !scsi_ic[3]) scsi_rsti <= 1'b0;

            if (we_b[6'h2b]) slave <= wd[6'h2b];
            if (we_b[6'h2c]) sw1_ic <= wd[6'h2c][3:0];
            if (we_b[6'h2d]) ivb <= wd[6'h2d][7:4];
            if (we_b[6'h2e]) sw2_ic <= wd[6'h2e][3:0];
        end

        // PuReset "is set when a power up reset occurs. It is cleared by
        // writing a one to it" (p. 4-16)
        if (por) pureset <= 1'b1;
        else if (we_b[6'h29] && wd[6'h29][1]) pureset <= 1'b0;
    end

    // ---- DMA -------------------------------------------------------------
    logic [31:0] dma_ta, dma_da, dma_bc, dma_dh;
    logic [7:0]  dma_ctl, dma_stat;

    mvme147_pcc_dma u_dma (
        .clk, .rst,
        .reg_we(wr && lw <= 4'd2), .reg_lw(lw[1:0]), .reg_be(be), .reg_din(din),
        .ctl_we(we_b[6'h21]), .ctl_din(wd[6'h21][2:0]), .tbl_fc(tblfc),
        .ta(dma_ta), .da(dma_da), .bc(dma_bc), .dh(dma_dh),
        .ctl(dma_ctl), .stat(dma_stat), .done(dma_done),
        .mreq, .maddr, .msize, .mwrite, .mfc, .mwdata, .mack, .merr, .mport, .mrdata,
        .sc_drq, .sc_cs(cs_scsi), .sc_dack, .sc_dir, .sc_wdata, .sc_rdata);

    // ---- printer strobe (D3 p. 4-9): in auto mode a data write is
    // followed after 2 (8) us by a strobe of 2 (8) us; manual mode is
    // bit 2 ------------------------------------------------------------
    logic [7:0] lpt_d;
    logic [1:0] stb_ph;             // 0 idle, 1 delay, 2 strobe
    logic [3:0] stb_us;
    wire  [3:0] stb_len = lpt_ctl[1] ? 4'd8 : 4'd2;
    always_ff @(posedge clk) begin
        if (cs_lpt && we) lpt_d <= bdin;          // "not affected by reset"
        if (rst) begin
            stb_ph <= 2'd0; stb_us <= 4'd0;
        end else if (cs_lpt && we && !lpt_ctl[0]) begin
            stb_ph <= 2'd1; stb_us <= 4'd0;
        end else if (stb_ph != 2'd0 && us_en) begin
            if (stb_us == stb_len - 4'd1) begin
                stb_us <= 4'd0;
                stb_ph <= (stb_ph == 2'd1) ? 2'd2 : 2'd0;
            end else
                stb_us <= stb_us + 4'd1;
        end
    end
    assign lpt_data   = lpt_d;
    assign lpt_strobe = lpt_ctl[0] ? lpt_ctl[2] : stb_ph == 2'd2;
    assign lpt_prime  = lpt_ctl[3];

    // ---- interrupt status bits and requests ---------------------------
    wire ser_ist  = ser_ic[3] && scc_now;          // level sensitive
    wire lan_ist  = lan_ic[3] && lan_now;
    wire scsi_ist = scsi_rsti || (scsi_ic[3] && sbic_now);
    wire lpt_ist  = lpt_fi || lpt_ai;

    logic [11:0] src_act;
    logic [2:0]  src_lvl [12];
    always_comb begin
        src_act = '0;
        src_act[ID_ACFAIL] = acf_ist;   src_lvl[ID_ACFAIL] = 3'd7;
        src_act[ID_BERR]   = berr_ist;  src_lvl[ID_BERR]   = 3'd7;
        src_act[ID_ABORT]  = abt_ist;   src_lvl[ID_ABORT]  = 3'd7;
        src_act[ID_SERIAL] = ser_ist;   src_lvl[ID_SERIAL] = ser_ic[2:0];
        src_act[ID_LAN]    = lan_ist;   src_lvl[ID_LAN]    = lan_ic[2:0];
        src_act[ID_SCSI]   = scsi_ist;  src_lvl[ID_SCSI]   = scsi_ic[2:0];
        src_act[ID_DMA]    = dma_ist;   src_lvl[ID_DMA]    = dma_ic[2:0];
        src_act[ID_LPT]    = lpt_ist;   src_lvl[ID_LPT]    = lpt_ic[2:0];
        src_act[ID_T1]     = t_ist[0];  src_lvl[ID_T1]     = t_ic[0][2:0];
        src_act[ID_T2]     = t_ist[1];  src_lvl[ID_T2]     = t_ic[1][2:0];
        src_act[ID_SW1]    = sw1_ic[3]; src_lvl[ID_SW1]    = sw1_ic[2:0];
        src_act[ID_SW2]    = sw2_ic[3]; src_lvl[ID_SW2]    = sw2_ic[2:0];
    end

    wire minten = gpc[4];
    logic [7:1] lvl_req;
    always_comb begin
        lvl_req = vme_lirq;
        for (int i = 0; i < 12; i++)
            if (src_act[i] && src_lvl[i] != 3'd0) lvl_req[src_lvl[i]] = 1'b1;
        if (!minten) lvl_req = '0;
        ipl = 3'd0;
        for (int l = 1; l <= 7; l++)
            if (lvl_req[l]) ipl = 3'(l);
    end

    // acknowledge: the lowest source id at the acknowledged level wins
    // (the order among PCC sources sharing a level is unverified)
    logic       hit;
    logic [3:0] hit_id;
    always_comb begin
        hit = 1'b0; hit_id = 4'd0;
        for (int i = 11; i >= 0; i--)
            if (src_act[i] && src_lvl[i] == iack_lvl && iack_lvl != 3'd0) begin
                hit = 1'b1; hit_id = 4'(i);
            end
    end
    wire to_scc = hit && hit_id == 4'(ID_SERIAL) && !ser_ic[4];
    assign iack_vec    = {ivb, hit_id};
    assign iack_vec_oe = iack && minten && hit && !to_scc;
    assign iack_scc    = iack && minten && to_scc;
    assign iack_pass   = iack && !(minten && hit);

    // ---- board outputs ---------------------------------------------------
    // RESET switch: enabled unless RsDis is %101 (p. 4-15); power-up;
    // the watchdog when WdRst is set (p. 4-8)
    assign reset_out    = por || (reset_lv && gpc[7:5] != 3'b101) || (wd_to && wd_rst);
    assign scsi_rst_out = scsi_ic[4];
    assign par_en       = gpc[1:0];
    assign wwpar        = gpc[2];
    assign lbto_en      = gpc[3];
    assign rba          = slave[4:0];
    assign waitrmc      = slave[5];
    assign lana         = slave[7:6];

    // ---- WD33C93 passthrough --------------------------------------------
    assign sbic_cs    = cs_scsi;
    assign sbic_a0    = boff[0];
    assign sbic_we    = cs_scsi && we;
    assign sbic_wdata = bdin;

    // ---- reads ------------------------------------------------------------
    wire [7:0] r18 = {t_ist[0], 3'b000, t_ic[0]};
    wire [7:0] r19 = {t_ovf[0], 2'b00, t_ctl[0]};
    wire [7:0] r1a = {t_ist[1], 3'b000, t_ic[1]};
    wire [7:0] r1b = {t_ovf[1], 2'b00, t_ctl[1]};
    wire [7:0] r1c = {acf_ist, acf_now, 2'b00, acf_ien, 3'b000};
    wire [7:0] r1d = {wd_lim, wd_to, wd_rst, 1'b0, wd_en};
    wire [7:0] r1e = {lpt_ist, lpt_fi, lpt_ai, lpt_pol, lpt_ic};
    wire [7:0] r1f = {4'b0000, lpt_ctl};
    wire [7:0] r20 = {dma_ist, 3'b000, dma_ic};
    wire [7:0] r22 = {berr_ist, 3'b000, berr_ien, 3'b000};
    wire [7:0] r24 = {abt_ist, abort_lv, 2'b00, abt_ien, 3'b000};
    wire [7:0] r25 = {5'b00000, tblfc};
    wire [7:0] r26 = {ser_ist, 2'b00, ser_ic};
    wire [7:0] r28 = {lan_ist, 3'b000, lan_ic};
    wire [7:0] r29 = {6'b000000, pureset, parerr};
    wire [7:0] r2a = {scsi_ist, scsi_rsti, srst_now, scsi_ic};
    wire [7:0] r2c = {sw1_ic[3], 3'b000, sw1_ic};
    wire [7:0] r2e = {sw2_ic[3], 3'b000, sw2_ic};
    wire [7:0] lpt_status = {!ack_now, !flt_now, sel_now, pe_now, bsy_now, brev, stat12};

    always_comb begin
        dout = 32'd0;
        dout_oe = 1'b0;
        if (cs) begin
            dout_oe = lw <= 4'd11;
            case (lw)
                4'd0:  dout = dma_ta;
                4'd1:  dout = dma_da;
                4'd2:  dout = dma_bc;
                4'd3:  dout = dma_dh;
                4'd4:  dout = {t_pre[0], t_cnt[0]};
                4'd5:  dout = {t_pre[1], t_cnt[1]};
                4'd6:  dout = {r18, r19, r1a, r1b};
                4'd7:  dout = {r1c, r1d, r1e, r1f};
                4'd8:  dout = {r20, dma_ctl, r22, dma_stat};
                4'd9:  dout = {r24, r25, r26, gpc};
                4'd10: dout = {r28, r29, r2a, slave};
                4'd11: dout = {r2c, ivb, 4'b0000, r2e, REV};
                default: dout = 32'd0;
            endcase
        end else if (cs_lpt) begin
            dout = {4{lpt_status}};
            dout_oe = 1'b1;
        end else if (cs_scsi) begin
            dout = {4{sbic_rdata}};
            dout_oe = 1'b1;
        end
    end
endmodule

`default_nettype wire
