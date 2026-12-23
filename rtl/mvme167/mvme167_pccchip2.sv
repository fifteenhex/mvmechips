// mvme167_pccchip2.sv - the PCCchip2 of the MVME166/167/187: the board's
// peripheral channel controller -- the interrupt handler for the serial,
// LAN, SCSI, printer and timer interrupts, two tick timers, the printer
// port, the general purpose I/O pin, the CD2401's interrupt acknowledge
// (direct and pseudo), and the support registers of the 82596CA and the
// 53C710.
//
// Every register and bit is from the MVME166/MVME167/MVME187 Single Board
// Computers Programmer's Reference Guide (MVME187PG/D3, May 1994),
// chapter 3 (pp. 3-1..3-44) and Table 1-7. doc/pccchip2.md lists,
// register by register, which page settled it.
//
// THE CPU PORT is synchronous and byte-laned like the 68040's: `addr[5:2]`
// picks a longword of the 64-byte register file (repeated through
// $FFF42FFF, Table 3-1), `be[3]` is the byte at offset 0 (D31-24). A write
// takes effect on the clock `cs && we` is high. Reads have no side effects
// in the chip, so `dout` is a function of the address -- with one
// exception the board handles: a byte read of a PIACK register ($23 modem,
// $25 transmit, $27 receive) is an interrupt acknowledge cycle on the
// CD2401 with A7-A0 = $01, $02, $03 (pp. 3-7, 3-27..3-29). `piack` says
// such a read is on the port and `piack_addr` what the CD2401 is given;
// the board runs the CD2401's acknowledge and puts the vector it got on
// `piack_vec`, which is what the read returns. "If this register is read
// when an interrupt is not present, the interrupt acknowledge cycle times
// out with a TEA if the local bus timer is enabled" -- the VMEchip2's
// timer, the board's business.
//
// INTERRUPTS (pp. 3-7..3-8, 3-14..3-15): with C040 set the chip drives its
// highest request level on EIPL (`ipl`); with C040 clear it drives none
// and instead compares the level on its EIPL inputs, combined with its
// own, against the Interrupt Mask Level Register for its INT pin (the
// MC88100's). MIEN gates every request, and with MIEN low "all interrupt
// acknowledge cycles to the PCCchip2 are passed on, via the IACKOUT*
// pin" (`iack_pass`, to the VMEchip2). Fourteen sources, each with its
// own level; within a level the order is the vector table's (p. 3-15),
// serial transmit highest, printer BUSY lowest. A serial source whose
// AVEC bit is 0 hands the acknowledge to the CD2401 (`iack_scc`, with the
// A7-A0 value), as the PIACK reads do.
//
// EDGE-SENSITIVE STATUS BITS are set on the leading edge of the
// condition while the interrupt is enabled, and cleared by ICLR or by
// clearing IEN (the method's convention, AGENTS.md; the manual says only
// "edge-sensitive and can be cleared by writing a logic 1 into the ICLR
// control bit": UNVERIFIED for IEN). Level-sensitive ones reflect the
// condition "qualified by the IEN bit".
//
// SPDX-License-Identifier: GPL-2.0-or-later

`default_nettype none

module mvme167_pccchip2 #(
    parameter logic [7:0] REV = 8'h00   // "The current value of this register is $00" (p. 3-11)
) (
    input  var logic        clk,
    input  var logic        por,        // power-up reset (P)
    input  var logic        lrst,       // local reset (L)
    input  var logic        bclk,       // one clock per BCLK

    // ---- CPU port -------------------------------------------------------
    input  var logic        cs,
    input  var logic        we,
    input  var logic [5:2]  addr,
    input  var logic [3:0]  be,
    input  var logic [31:0] din,
    output var logic [31:0] dout,
    output var logic        dout_oe,
    output var logic        piack,      // a PIACK read is on the port
    output var logic [7:0]  piack_addr,
    input  var logic [7:0]  piack_vec,

    // ---- interrupts -------------------------------------------------------
    output var logic [2:0]  ipl,        // EIPL as driven (C040 set), 0 = none
    input  var logic [2:0]  eipl_in,    // EIPL from outside (C040 clear)
    output var logic        int_out,    // the INT pin (MC88100)
    input  var logic        iack,
    input  var logic [2:0]  iack_lvl,
    output var logic        iack_vec_oe,// the PCCchip2 supplies the vector
    output var logic [7:0]  iack_vec,
    output var logic        iack_scc,   // the CD2401 supplies it
    output var logic [7:0]  iack_scc_addr,
    output var logic        iack_pass,  // IACKOUT*: on to the VMEchip2

    // ---- interrupt and status sources (pins as levels) ------------------
    input  var logic [2:0]  scc_irq,    // CD2401 IREQ: [0] modem, [1] transmit, [2] receive
    input  var logic        lan_int,    // the 82596CA's INT pin
    input  var logic        lan_berr,   // the 82596CA took a TEA (one clock)
    input  var logic        scsi_irq_n, // the 53C710's IRQ*
    // a local bus error while the CD2401, the 82596CA or the 53C710 was
    // master (one clock), with its cause: 1 time-out, 2 VMEbus, 3 parity,
    // 4 retry (CD2401 only), 0 anything else
    input  var logic        scc_tea,
    input  var logic        lan_tea,
    input  var logic        scsi_tea,
    input  var logic [2:0]  tea_why,

    // ---- the general purpose I/O pin --------------------------------------
    input  var logic        gpio_in,
    output var logic        gpio_out,
    output var logic        gpio_oe,

    // ---- the printer port ----------------------------------------------------
    input  var logic        prack_n,    // PRACKI*
    input  var logic        prfault_n,  // PRFAULTI*
    input  var logic        prsel,
    input  var logic        prpe,
    input  var logic        prbsy,
    input  var logic [15:0] pd_in,      // the printer data lines when not driven
    output var logic [15:0] pd_out,
    output var logic        pd_oe,      // DOEN: the external data buffer
    output var logic        prstb,      // 1 = STROBE* asserted
    output var logic        prinp,      // 1 = INP* asserted

    // ---- other outputs --------------------------------------------------------
    output var logic        c040,
    output var logic        fast_bbram,
    output var logic [1:0]  scc_snoop,
    output var logic [1:0]  lan_snoop
);
    wire rst_p  = por;
    wire rst_pl = por || lrst;

    // ---- the byte being written --------------------------------------------
    wire       wr = cs && we;
    logic       we_b [64];
    logic [7:0] wd   [64];
    always_comb
        for (int a = 0; a < 64; a++) begin
            we_b[a] = wr && addr == 4'(a / 4) && be[3 - (a % 4)];
            wd[a]   = din[(3 - (a % 4)) * 8 +: 8];
        end

    // ---- the prescaler (pp. 3-18..3-19) --------------------------------------
    // "It increments to $FF at the BCLK frequency, then it is loaded from
    // the Prescaler Clock Adjust Register"; the load is the microsecond.
    logic [7:0] pre_cnt, pre_adj;
    wire us = bclk && pre_cnt == 8'hff;
    always_ff @(posedge clk) begin
        if (rst_p) begin pre_cnt <= 8'd0; pre_adj <= 8'hdf; end
        else begin
            // "If a write with the value of $FF occurs to this register,
            // the PCCchip2 terminates the cycle properly with TA*, but the
            // register remains unchanged"
            if (we_b[6'h15] && wd[6'h15] != 8'hff) pre_adj <= wd[6'h15];
            if (bclk) pre_cnt <= (pre_cnt == 8'hff) ? pre_adj : pre_cnt + 8'd1;
        end
    end

    // ---- registers ----------------------------------------------------------
    logic        dr0, c040_r, mien, fast;
    logic [3:0]  vbr;
    logic        vbr_init;         // written since reset
    logic [31:0] tt_cmp [2];       // [0] = tick timer 1
    logic [1:0]  tt_coc, tt_cen;
    logic [5:0]  tt_ic [2];        // INT(R) IEN IL(3), ICLR is a strobe: {IEN, IL}
    logic [1:0]  tt_int;
    logic [3:0]  scc_err;          // RTRY PRTY EXT LTO
    logic [4:0]  scc_ic [3];       // IEN AVEC IL(3); [0] modem [1] tx [2] rx
    logic [1:0]  scc_sc;
    logic [2:0]  lan_err, scsi_err;
    logic [1:0]  lan_sc;
    logic [3:0]  lbe_ic;           // IEN IL
    logic        lbe_int;
    logic [7:0]  scsi_ic;          // bits 7,6,3 stored; IEN IL
    logic        gpoe, gpo;
    logic [4:0]  prctl;            // DOEN INP STB FAST MAN
    logic [15:0] prdata;
    logic [2:0]  mask;

    // ---- the PLTY/E-L sources: GPIO, LANC, printer ACK FAULT SEL PE BUSY --
    // index 0 GPIO, 1 LANC, 2 ACK, 3 FAULT, 4 SEL, 5 PE, 6 BUSY
    localparam int NG = 7;
    function automatic logic [5:0] GADR(input int i);
        unique case (i)
            0: GADR = 6'h18;  1: GADR = 6'h2a;  2: GADR = 6'h30;  3: GADR = 6'h31;
            4: GADR = 6'h32;  5: GADR = 6'h33;  default: GADR = 6'h34;
        endcase
    endfunction
    logic [5:0]  g_ctl [NG];       // {PLTY, E/L*, IEN, IL[2:0]}
    logic [NG-1:0] g_int;          // edge flip-flops
    logic [NG-1:0] g_cond, g_prev;
    always_comb begin
        // "When this bit [PLTY] is low, interrupt is activated by ... a
        // rising edge/high level" for GPIO, LANC, SEL, PE, BUSY; for ACK and
        // FAULT PLTY low is "a falling edge/low level" of the * pin
        g_cond[0] = g_ctl[0][5] ? !gpio_in    :  gpio_in;
        g_cond[1] = g_ctl[1][5] ? !lan_int    :  lan_int;
        g_cond[2] = g_ctl[2][5] ?  prack_n    : !prack_n;
        g_cond[3] = g_ctl[3][5] ?  prfault_n  : !prfault_n;
        g_cond[4] = g_ctl[4][5] ? !prsel      :  prsel;
        g_cond[5] = g_ctl[5][5] ? !prpe       :  prpe;
        g_cond[6] = g_ctl[6][5] ? !prbsy      :  prbsy;
    end
    logic [NG-1:0] g_stat;         // the INT status bits
    always_comb
        for (int i = 0; i < NG; i++)
            g_stat[i] = g_ctl[i][4] ? g_int[i] : (g_cond[i] && g_ctl[i][3]);

    // ---- the tick timers ----------------------------------------------------------
    logic [31:0] tt_cnt [2];
    logic [3:0]  tt_ovf [2];
    logic [1:0]  tt_match;
    for (genvar t = 0; t < 2; t++) begin : g_tt
        // timer 1's control byte is $17, timer 2's $16; its counter $08/$10
        localparam int CTL = (t == 0) ? 'h17 : 'h16;
        localparam int CNT = (t == 0) ? 'h08 : 'h10;
        mvme167_tick u_tick (
            .clk, .rst(rst_p), .ctl_rst(rst_pl), .us,
            .compare(tt_cmp[t]), .en(tt_cen[t]), .coc(tt_coc[t]),
            .clr_ovf(we_b[CTL] && wd[CTL][2]),
            .cnt_we(we_b[CNT] || we_b[CNT + 1] || we_b[CNT + 2] || we_b[CNT + 3]),
            .cnt_be({we_b[CNT], we_b[CNT + 1], we_b[CNT + 2], we_b[CNT + 3]}),
            .cnt_din(din),
            .count(tt_cnt[t]), .ovf(tt_ovf[t]), .match(tt_match[t])
        );
    end

    // ---- the printer strobe (p. 3-41): in auto mode a write to the data
    // register is followed, "about one strobe time" later, by a STB* pulse
    // of one strobe time: 212 BCLK periods, or 50 with FAST ----
    logic [8:0] stb_cnt;
    logic [1:0] stb_ph;            // 0 idle, 1 the delay, 2 the pulse
    wire [8:0] stb_len = prctl[1] ? 9'd50 : 9'd212;
    wire pd_wr = we_b[6'h3a] || we_b[6'h3b];
    always_ff @(posedge clk) begin
        if (rst_pl) begin stb_cnt <= '0; stb_ph <= 2'd0; end
        else if (pd_wr && !prctl[0]) begin stb_cnt <= '0; stb_ph <= 2'd1; end
        else if (stb_ph != 2'd0 && bclk) begin
            if (stb_cnt == stb_len - 9'd1) begin
                stb_cnt <= '0;
                stb_ph  <= (stb_ph == 2'd1) ? 2'd2 : 2'd0;
            end else stb_cnt <= stb_cnt + 9'd1;
        end
    end

    // ---- register writes --------------------------------------------------------
    always_ff @(posedge clk) begin
        g_prev <= g_cond;

        // the parts the manual marks P only
        if (rst_p) begin
            c040_r <= 1'b0; fast <= 1'b0;
            tt_cmp[0] <= 32'd0; tt_cmp[1] <= 32'd0;
        end else begin
            if (we_b[6'h02]) begin c040_r <= wd[6'h02][2]; fast <= wd[6'h02][0]; end
            // compare 1 at $04, compare 2 at $0C
            for (int t = 0; t < 2; t++)
                for (int b = 0; b < 4; b++)
                    if (we_b[4 + 8 * t + b]) tt_cmp[t][(3 - b) * 8 +: 8] <= wd[4 + 8 * t + b];
        end

        if (rst_pl) begin
            dr0 <= 1'b0; mien <= 1'b0;
            vbr <= 4'd0; vbr_init <= 1'b0;
            tt_coc <= 2'd0; tt_cen <= 2'd0;
            tt_ic[0] <= '0; tt_ic[1] <= '0; tt_int <= 2'd0;
            scc_err <= 4'd0;
            for (int i = 0; i < 3; i++) scc_ic[i] <= '0;
            scc_sc <= 2'd0; lan_sc <= 2'd0;
            lan_err <= 3'd0; scsi_err <= 3'd0;
            lbe_ic <= 4'd0; lbe_int <= 1'b0;
            scsi_ic <= 8'd0;
            gpoe <= 1'b0; gpo <= 1'b0;
            for (int i = 0; i < NG; i++) g_ctl[i] <= '0;
            g_int <= '0;
            prctl <= 5'd0;
            mask <= 3'd7;
        end else begin
            // general control: DR0 (15), C040 (10), MIEN (9), FAST (8)
            if (we_b[6'h02]) begin dr0 <= wd[6'h02][7]; mien <= wd[6'h02][1]; end
            if (we_b[6'h03]) begin vbr <= wd[6'h03][7:4]; vbr_init <= 1'b1; end
            // timer controls
            if (we_b[6'h17]) begin tt_coc[0] <= wd[6'h17][1]; tt_cen[0] <= wd[6'h17][0]; end
            if (we_b[6'h16]) begin tt_coc[1] <= wd[6'h16][1]; tt_cen[1] <= wd[6'h16][0]; end
            // timer interrupt controls: $1B timer 1, $1A timer 2 (27 - t)
            for (int t = 0; t < 2; t++) begin
                if (we_b[27 - t]) tt_ic[t] <= {2'b00, wd[27 - t][4], wd[27 - t][2:0]};
                if (tt_match[t] && tt_ic[t][3]) tt_int[t] <= 1'b1;
                if ((we_b[27 - t] && (wd[27 - t][3] || !wd[27 - t][4])) || !tt_ic[t][3]) tt_int[t] <= 1'b0;
            end
            // SCC error status: the latest cause; SCLR clears
            if (scc_tea)
                scc_err <= (tea_why == 3'd1) ? 4'b0001 : (tea_why == 3'd2) ? 4'b0010 :
                           (tea_why == 3'd3) ? 4'b0100 : (tea_why == 3'd4) ? 4'b1000 : 4'b0000;
            else if (we_b[6'h1c] && wd[6'h1c][0]) scc_err <= 4'd0;
            if (we_b[6'h1d]) scc_ic[0] <= wd[6'h1d][4:0];
            if (we_b[6'h1e]) scc_ic[1] <= wd[6'h1e][4:0];
            if (we_b[6'h1f]) begin scc_ic[2] <= wd[6'h1f][4:0]; scc_sc <= wd[6'h1f][7:6]; end
            // LANC and SCSI error status
            if (lan_tea)
                lan_err <= (tea_why == 3'd1) ? 3'b001 : (tea_why == 3'd2) ? 3'b010 :
                           (tea_why == 3'd3) ? 3'b100 : 3'b000;
            else if (we_b[6'h28] && wd[6'h28][0]) lan_err <= 3'd0;
            if (scsi_tea)
                scsi_err <= (tea_why == 3'd1) ? 3'b001 : (tea_why == 3'd2) ? 3'b010 :
                            (tea_why == 3'd3) ? 3'b100 : 3'b000;
            else if (we_b[6'h2c] && wd[6'h2c][0]) scsi_err <= 3'd0;
            // LANC bus error interrupt: edge, ICLR
            if (we_b[6'h2b]) begin lbe_ic <= {wd[6'h2b][4], wd[6'h2b][2:0]}; lan_sc <= wd[6'h2b][7:6]; end
            if (lan_berr && lbe_ic[3]) lbe_int <= 1'b1;
            if ((we_b[6'h2b] && (wd[6'h2b][3] || !wd[6'h2b][4])) || !lbe_ic[3]) lbe_int <= 1'b0;
            if (we_b[6'h2f]) scsi_ic <= {wd[6'h2f][7:6], 1'b0, wd[6'h2f][4:0]};
            // GPIO pin control
            if (we_b[6'h19]) begin gpoe <= wd[6'h19][1]; gpo <= wd[6'h19][0]; end
            // the PLTY/E-L sources
            for (int i = 0; i < NG; i++) begin
                if (we_b[GADR(i)])
                    g_ctl[i] <= {wd[GADR(i)][7:6], wd[GADR(i)][4], wd[GADR(i)][2:0]};
                if (g_ctl[i][4] && g_ctl[i][3] && g_cond[i] && !g_prev[i]) g_int[i] <= 1'b1;
                if ((we_b[GADR(i)] && (wd[GADR(i)][3] || !wd[GADR(i)][4])) || !g_ctl[i][3] || !g_ctl[i][4])
                    g_int[i] <= 1'b0;
            end
            if (we_b[6'h37]) prctl <= wd[6'h37][4:0];
            if (we_b[6'h3f]) mask <= wd[6'h3f][2:0];
        end
        // the printer data latch is not reset (p. 3-42: RESET x)
        if (we_b[6'h3a]) prdata[15:8] <= wd[6'h3a];
        if (we_b[6'h3b]) prdata[7:0]  <= wd[6'h3b];
    end

    // ---- the fourteen sources ----------------------------------------------------
    //   id  source      level from    status
    //   0   BUSY        $34           g_stat[6]
    //   1   PE          $33           g_stat[5]
    //   2   SELECT      $32           g_stat[4]
    //   3   FAULT       $31           g_stat[3]
    //   4   ACK         $30           g_stat[2]
    //   5   SCSI        $2F           !IRQ* & IEN
    //   6   LANC error  $2B           lbe_int
    //   7   LANC        $2A           g_stat[1]
    //   8   timer 2     $1A           tt_int[1]
    //   9   timer 1     $1B           tt_int[0]
    //   A   GPIO        $18           g_stat[0]
    //   B   modem       $1D           IREQ1 & IEN
    //   C   receive     $1F           IREQ3 & IEN
    //   D   transmit    $1E           IREQ2 & IEN
    logic [13:0] src;
    logic [2:0]  slv [14];
    always_comb begin
        src[0] = g_stat[6]; slv[0] = g_ctl[6][2:0];
        src[1] = g_stat[5]; slv[1] = g_ctl[5][2:0];
        src[2] = g_stat[4]; slv[2] = g_ctl[4][2:0];
        src[3] = g_stat[3]; slv[3] = g_ctl[3][2:0];
        src[4] = g_stat[2]; slv[4] = g_ctl[2][2:0];
        src[5] = !scsi_irq_n && scsi_ic[4]; slv[5] = scsi_ic[2:0];
        src[6] = lbe_int;   slv[6] = lbe_ic[2:0];
        src[7] = g_stat[1]; slv[7] = g_ctl[1][2:0];
        src[8] = tt_int[1]; slv[8] = tt_ic[1][2:0];
        src[9] = tt_int[0]; slv[9] = tt_ic[0][2:0];
        src[10] = g_stat[0]; slv[10] = g_ctl[0][2:0];
        src[11] = scc_irq[0] && scc_ic[0][4]; slv[11] = scc_ic[0][2:0];
        src[12] = scc_irq[2] && scc_ic[2][4]; slv[12] = scc_ic[2][2:0];
        src[13] = scc_irq[1] && scc_ic[1][4]; slv[13] = scc_ic[1][2:0];
    end
    logic [2:0] own_lvl;
    always_comb begin
        own_lvl = 3'd0;
        if (mien)
            for (int i = 0; i < 14; i++)
                if (src[i] && slv[i] > own_lvl) own_lvl = slv[i];
    end
    assign ipl = c040_r ? own_lvl : 3'd0;
    // IPL register: "a combination of the PCCchip2 interrupt requests and
    // the interrupt requests driven onto the EIPL2-EIPLO pins"; with C040
    // set it reflects only the chip's own
    wire [2:0] comb_lvl = c040_r ? own_lvl : ((eipl_in > own_lvl) ? eipl_in : own_lvl);
    assign int_out = !c040_r && mien && (comb_lvl > mask);

    // ---- the acknowledge ----------------------------------------------------------
    int hit;
    always_comb begin
        hit = -1;
        iack_vec_oe = 1'b0; iack_scc = 1'b0; iack_pass = 1'b0;
        iack_vec = 8'h0f; iack_scc_addr = 8'h00;
        if (iack) begin
            if (mien && c040_r && iack_lvl != 3'd0)
                for (int i = 0; i < 14; i++)
                    if (src[i] && slv[i] == iack_lvl) hit = i;
            if (hit < 0) iack_pass = 1'b1;
            else if (hit >= 11 && !scc_ic[(hit == 11) ? 0 : (hit == 12) ? 2 : 1][3]) begin
                iack_scc = 1'b1;
                iack_scc_addr = (hit == 11) ? 8'h01 : (hit == 12) ? 'h03 : 'h02;
            end else begin
                iack_vec_oe = 1'b1;
                // "after reset occurs, the interrupt vector passed is $0F,
                // which remains in effect until a write is generated to the
                // Vector Base Register" (p. 3-15)
                iack_vec = vbr_init ? {vbr, 4'(hit)} : 8'h0f;
            end
        end
    end

    // ---- PIACK --------------------------------------------------------------------
    wire rd = cs && !we;
    always_comb begin
        piack = 1'b0; piack_addr = 8'h00;
        if (rd && addr == 4'h8 && be == 4'b1000) begin piack = 1'b0; end   // $20: nothing
        if (rd && addr == 4'h8 && be == 4'b0001) begin piack = 1'b1; piack_addr = 8'h01; end // $23
        if (rd && addr == 4'h9 && be == 4'b0100) begin piack = 1'b1; piack_addr = 8'h02; end // $25
        if (rd && addr == 4'h9 && be == 4'b0001) begin piack = 1'b1; piack_addr = 8'h03; end // $27
    end

    // ---- reads ---------------------------------------------------------------------
    logic [7:0] rb [64];
    always_comb begin
        for (int a = 0; a < 64; a++) rb[a] = 8'h00;
        rb[6'h00] = 8'h20;                                   // chip ID
        rb[6'h01] = REV;
        rb[6'h02] = {dr0, 4'd0, c040_r, mien, fast};
        rb[6'h03] = vbr_init ? {vbr, 4'd0} : 8'h0f;
        for (int b = 0; b < 4; b++) begin
            rb[6'(4 + b)] = tt_cmp[0][(3 - b) * 8 +: 8];
            rb[6'(8 + b)] = tt_cnt[0][(3 - b) * 8 +: 8];
            rb[6'(12 + b)] = tt_cmp[1][(3 - b) * 8 +: 8];
            rb[6'(16 + b)] = tt_cnt[1][(3 - b) * 8 +: 8];
        end
        rb[6'h14] = pre_cnt;
        rb[6'h15] = pre_adj;
        rb[6'h16] = {tt_ovf[1], 2'b00, tt_coc[1], tt_cen[1]};
        rb[6'h17] = {tt_ovf[0], 2'b00, tt_coc[0], tt_cen[0]};
        rb[6'h18] = {g_ctl[0][5:4], g_stat[0], g_ctl[0][3], 1'b0, g_ctl[0][2:0]};
        rb[6'h19] = {5'd0, gpio_in, gpoe, gpo};
        rb[6'h1a] = {2'b00, tt_int[1], tt_ic[1][3], 1'b0, tt_ic[1][2:0]};
        rb[6'h1b] = {2'b00, tt_int[0], tt_ic[0][3], 1'b0, tt_ic[0][2:0]};
        rb[6'h1c] = {3'd0, scc_err, 1'b0};
        rb[6'h1d] = {2'b00, src[11], scc_ic[0]};
        rb[6'h1e] = {2'b00, src[13], scc_ic[1]};
        rb[6'h1f] = {scc_sc, src[12], scc_ic[2]};
        rb[6'h23] = piack_vec;
        rb[6'h25] = piack_vec;
        rb[6'h27] = piack_vec;
        rb[6'h28] = {4'd0, lan_err, 1'b0};
        rb[6'h2a] = {g_ctl[1][5:4], g_stat[1], g_ctl[1][3], 1'b0, g_ctl[1][2:0]};
        rb[6'h2b] = {lan_sc, lbe_int, lbe_ic[3], 1'b0, lbe_ic[2:0]};
        rb[6'h2c] = {4'd0, scsi_err, 1'b0};
        rb[6'h2f] = {scsi_ic[7:6], src[5], scsi_ic[4], scsi_ic[3], scsi_ic[2:0]};
        for (int i = 2; i < NG; i++)
            rb[GADR(i)] = {g_ctl[i][5:4], g_stat[i], g_ctl[i][3], 1'b0, g_ctl[i][2:0]};
        rb[6'h36] = {|g_stat[6:2], 2'b00, !prack_n, !prfault_n, prsel, prpe, prbsy};
        rb[6'h37] = {3'd0, prctl};
        rb[6'h3a] = prctl[4] ? prdata[15:8] : pd_in[15:8];
        rb[6'h3b] = prctl[4] ? prdata[7:0]  : pd_in[7:0];
        rb[6'h3e] = {5'd0, comb_lvl};
        rb[6'h3f] = {5'd0, mask};
        dout = {rb[{addr, 2'd0}], rb[{addr, 2'd1}], rb[{addr, 2'd2}], rb[{addr, 2'd3}]};
    end
    assign dout_oe = rd;

    assign gpio_out   = gpo;
    assign gpio_oe    = gpoe;
    assign pd_out     = prdata;
    assign pd_oe      = prctl[4];
    assign prstb      = prctl[0] ? prctl[2] : (stb_ph == 2'd2);
    assign prinp      = prctl[3];
    assign c040       = c040_r;
    assign fast_bbram = fast;
    assign scc_snoop  = scc_sc;
    assign lan_snoop  = lan_sc;

    wire _unused = &{1'b0, scsi_ic[5], 1'b0};
endmodule

`default_nettype wire
