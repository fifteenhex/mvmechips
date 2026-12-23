// mvme167_vmechip2.sv - the VMEchip2 of the MVME166/167/187: the local
// bus to VMEbus interface and the board's "VMEboard functions".
//
// Every register and bit is from the MVME166/MVME167/MVME187 Single Board
// Computers Programmer's Reference Guide (MVME187PG/D3, May 1994),
// chapter 2 (LCSR pp. 2-17..2-83, GCSR pp. 2-84..2-91) and the board's
// memory maps in chapter 1 (Tables 1-3, 1-4 and 1-5). doc/vmechip2.md
// lists, register by register, which page settled it.
//
// What is here:
//
//   * the LCSR ($FFF40000-$FFF4008F): every register, with its reset class
//     (power-up P, SYSRESET S, local reset L, per the manual's line 5);
//     byte and two-byte WRITES to the LCSR are refused ("return a TEA
//     signal to the local bus", p. 2-17): `werr` says so on the access;
//   * the GCSR ($FFF40100-$FFF4011F locally, VMEbus short I/O $XXY0 at the
//     group and board addresses the LCSR sets): chip ID $10, revision,
//     location monitors, SIG0-3, board status/control, six general
//     purpose registers. Each 16-bit GCSR register sits in the LOW half of
//     its local longword (167Bug reads the revision at $FFF40102 and the
//     ID at $FFF40103, and writes RST at $FFF40107); the high half reads
//     zero (UNVERIFIED);
//   * the PRESCALER ($64, adjust in $4C) and from it a microsecond, the two
//     TICK TIMERS, the WATCHDOG, the LOCAL BUS TIMER (LBTO), the VMEbus
//     access timer (VATO) and global timer (VGTO, system controller only);
//   * the LOCAL BUS INTERRUPTER AND HANDLER: 31 sources (Table 2-3), each
//     with a level, an enable and a vector; edge-sensitive sources latch a
//     flip-flop that the enable does not clear ("The enable bit does not
//     clear edge-sensitive interrupts or prevent the flip flop from being
//     set", p. 2-66) and the status bit is the flip-flop AND the enable
//     ("If the enable bit is low, the status bit is also low", p. 2-62);
//     MIEN gates everything;
//   * the six LOCAL BUS TO VMEbus MAP DECODERS (four programmable, the
//     short I/O page and the F page), the requester, the arbiter when the
//     board is system controller, the VMEbus master (dynamic sizing to D16),
//     its IACK cycle for VMEbus IRQ1-7, the VMEbus INTERRUPTER (status/ID,
//     release on acknowledge, the VIA interrupt);
//   * the VMEbus SLAVE for its own GCSR and LOCATION MONITORS and for the
//     interrupter's acknowledge (IACKIN/IACKOUT);
//   * the EPROM and SRAM decoders' controls (ROM0, sizes, speeds,
//     DISSRAM/REVEROM), exported for the board;
//   * the board control bits: SCON, SYSFAIL, BRDFAIL, power-up status,
//     the RESET switch enable, SYSRESET and the local reset.
//
// What is NOT here (gaps, doc/vmechip2.md): the DMA controller's engine
// (its registers store, DEN does nothing), write posting (every posted
// cycle runs as a plain one), the VMEbus to local bus map decoders' data
// path (they decode nothing; only the GCSR and the location monitors
// answer as a slave), BLT/D64, the IRQ1 broadcast from a tick timer.
//
// THE VMEbus is transactions plus levels, as in mvme147_vmechip: a master
// request with address, AM, size and data, answered by DTACK or BERR; a
// slave request answered the same way; BR/BG/BBSY/IRQ/SYSFAIL as levels.
// No document on the VM gives the bus's timing (the VMEbus specification
// is not here).
//
// THE CPU PORT is synchronous and byte-laned like the 68040's: `addr[8:2]`
// picks a longword ($00-$8C LCSR, $100-$11C GCSR), `be[3]` is the byte at
// offset 0 (D31-24). A write takes effect on the clock `cs && we` is high;
// reads have no side effects, so `dout` is a function of the address.
//
// SPDX-License-Identifier: GPL-2.0-or-later

`default_nettype none

module mvme167_vmechip2 #(
    parameter logic [7:0] REV       = 8'h01,   // "01 PS" (p. 2-87)
    parameter int         SRESET_US = 200000,  // SYSRESET "at least 200 msec" (p. 2-14)
    parameter int         DEBOUNCE  = 4        // microseconds the ABORT switch must hold (unverified)
) (
    input  var logic        clk,
    input  var logic        por,        // power-up reset
    input  var logic        sysrst,     // VMEbus SYSRESET*
    input  var logic        lrst,       // local bus reset (LRESET*)
    input  var logic        bclk,       // one clock per local bus clock (BCLK)
    input  var logic        scon,       // the system controller jumper

    // ---- CPU port: LCSR and GCSR ---------------------------------------
    input  var logic        cs,
    input  var logic        we,
    input  var logic [8:2]  addr,
    input  var logic [3:0]  be,
    input  var logic [31:0] din,
    output var logic [31:0] dout,
    output var logic        dout_oe,
    output var logic        werr,       // this LCSR write is not 32 bits: TEA
    input  var logic        mpu_pe,     // the MPU took a TEA for a DRAM parity error

    // ---- the local bus interrupt handler --------------------------------
    output var logic [2:0]  ipl,        // the highest level this chip requests
    input  var logic        iack,       // an acknowledge the PCCchip2 passed on
    input  var logic [2:0]  iack_lvl,
    output var logic        iack_vec_oe,// a local source answers: iack_vec
    output var logic [7:0]  iack_vec,
    output var logic        iack_vme,   // the source is a VMEbus IRQ: run lm_iack
    output var logic [2:0]  iack_vme_lvl, // ... at this VMEbus level (IRQn*)

    // ---- local bus slave: cycles bound for the VMEbus ------------------
    // The board presents every local access no onboard device claims; the
    // chip decodes it against its six map decoders. A hit runs VMEbus
    // cycles (one lm_ack per cycle, lm_n bytes each); a miss is a local
    // bus time-out after LBTO (lm_berr, and MLTO).
    input  var logic        lm_req,     // held until lm_ack or lm_berr
    input  var logic        lm_iack,    // a VMEbus IACK at level lm_addr[3:1]
    input  var logic [31:0] lm_addr,
    input  var logic [2:0]  lm_size,    // 1, 2 or 4 bytes inside one longword
    input  var logic        lm_write,
    input  var logic [31:0] lm_wdata,   // lanes as the 68040's
    input  var logic        lm_super,   // supervisor (TM2)
    input  var logic        lm_prog,    // program space (TM)
    output var logic        lm_ack,
    output var logic        lm_berr,
    output var logic [31:0] lm_rdata,
    output var logic [2:0]  lm_n,

    // ---- the local bus timer for onboard cycles nobody answers ---------
    input  var logic        lb_cycle,
    output var logic        lb_berr,

    // ---- VMEbus master --------------------------------------------------
    output var logic        vm_req,
    output var logic        vm_iack,
    output var logic [31:0] vm_addr,
    output var logic [5:0]  vm_am,
    output var logic [2:0]  vm_size,    // 1, 2 or 4
    output var logic        vm_write,
    output var logic [31:0] vm_wdata,   // lanes as the local bus's
    input  var logic        vm_dtack,
    input  var logic        vm_berr,
    input  var logic [31:0] vm_rdata,

    // ---- VMEbus slave (one-clock request) --------------------------------
    input  var logic        vs_req,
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

    // ---- arbitration (1 = asserted) ---------------------------------------
    output var logic [3:0]  br_out,
    input  var logic [3:0]  br_in,
    input  var logic [3:0]  bg_in,      // BGnIN (from the arbiter, ours or not)
    input  var logic        bbsy_in,
    output var logic        bbsy_out,
    output var logic [3:0]  arb_bg,     // system controller: the grant

    // ---- other VMEbus lines ------------------------------------------------
    output var logic [7:1]  irq_out,
    input  var logic [7:1]  irq_in,
    input  var logic        acfail_in,
    input  var logic        sysfail_in, // the SYSFAIL* line, ours included
    output var logic        sysfail_out,
    output var logic        sysreset_out,
    input  var logic        ds_active,  // a VMEbus data strobe is asserted
    output var logic        gto_berr,   // the global time-out drives BERR*

    // ---- the board ---------------------------------------------------------
    input  var logic        abort_sw,   // 1 = pressed
    input  var logic        reset_sw,   // 1 = pressed
    input  var logic        ext_irq,    // the external (parity error) input
    input  var logic        brdfail_in, // another driver of BRDFAIL
    output var logic        brdfail,    // the FAIL LED
    output var logic        lreset_out, // reset the local bus
    input  var logic [3:0]  gpio_in,
    output var logic [3:0]  gpio_out,
    output var logic [3:0]  gpio_oe,
    input  var logic [7:0]  gpi,
    output var logic        rom0,       // the EPROM also at $00000000-$003FFFFF
    output var logic [1:0]  rom_size,
    output var logic [2:0]  rom_aspd,
    output var logic [2:0]  rom_bspd,
    output var logic [1:0]  srams,
    output var logic        dissram,
    output var logic        reverom
);
    wire rst_p   = por;
    wire rst_ps  = por || sysrst;
    wire rst_psl = por || sysrst || lrst;

    // =====================================================================
    // CPU access decode
    // =====================================================================
    wire        is_gcsr = addr[8];
    wire [5:0]  lw      = addr[7:2];            // LCSR longword index
    wire [2:0]  gw      = addr[4:2];            // GCSR register index
    wire        lw_ok   = !is_gcsr && lw <= 6'h23;
    assign werr = cs && we && !is_gcsr && be != 4'hf;
    wire  lwr   = cs && we && !is_gcsr && be == 4'hf && lw_ok;
    /* verilator lint_off UNUSEDSIGNAL */
    function automatic logic L(input logic [7:0] off);  // an LCSR longword written
        L = lwr && lw == off[7:2];
    endfunction
    /* verilator lint_on UNUSEDSIGNAL */
    wire  gwr   = cs && we && is_gcsr && addr[7:5] == 3'd0;
    // a GCSR byte written from the local bus: g_we[reg][1] = bits 15..8
    logic [1:0] g_we [8];
    always_comb
        for (int r = 0; r < 8; r++) begin
            g_we[r][1] = gwr && gw == 3'(r) && be[1];
            g_we[r][0] = gwr && gw == 3'(r) && be[0];
        end

    // =====================================================================
    // LCSR storage
    // =====================================================================
    logic [31:0] sl_ad [2];        // $00, $04: slave ending:starting
    logic [31:0] sl_tr [2];        // $08, $0C: translation address:select
    logic [3:0]  sl_ctl [2];       // $10: ADDER SNP(2) WP
    logic [7:0]  sl_am  [2];       // $10: SUP USR A32 A24 D64 BLK PGM DAT
    logic [31:0] ms_ad [4];        // $14-$20: master ending:starting
    logic [31:0] ms_tr4;           // $24: master translation address:select 4
    logic [7:0]  ms_attr [4];      // $28: D16 WP AM(6), decoder n in byte n
    logic [7:0]  gcsr_grp;         // $2C 31..24
    logic [3:0]  gcsr_brd;         // $2C 23..20
    logic [3:0]  ms_en;            // $2C 19..16
    logic [7:0]  ioctl;            // $2C 15..8: I2EN I2WP I2SU I2PD I1EN I1D16 I1WP I1SU
    logic [7:0]  romctl;           // $2C 7..0: SIZE(2) BSPD(3) ASPD(3)
    logic        waitrmw, r_rom0;  // $30 21, 20
    logic [1:0]  tblsc, r_srams;   // $30 19..18, 17..16
    logic        robn, dwb, lvfair, lvrwd; // $30 15, 13, 11, 10
    logic [1:0]  lvreql;           // $30 9..8
    logic [7:0]  dmac1;            // $30 7..0 (DEN reads 0)
    // $34: DMAC control 2 in 15..0 (12 unused); 31..16 are stored with no
    // function -- the PG gives the register as 16 bits of 32, and 167Bug
    // 2.3's own walking-bit test (167-Diag VME2 REGB) exempts only bit 12
    // of this longword, so on the chip it was written against the upper
    // half reads back what was written (UNVERIFIED: doc/vmechip2.md)
    logic [31:0] dmac2;
    logic [31:0] dma_cnt [4];      // $38-$44
    logic [1:0]  irq1s;            // $48 30..29
    logic [7:0]  ivec;             // $48 23..16
    logic        mlbe, mlpe, mlob, mlto;
    logic        arbto;            // $4C 24
    logic [2:0]  toff, ton;        // $4C 23..21, 20..18
    logic [1:0]  vgto, vato, lbto; // $4C 17..16, 15..14, 13..12
    logic [3:0]  wdto_sel;         // $4C 11..8
    logic [7:0]  presc_adj;        // $4C 7..0
    logic [31:0] tt_cmp [2];       // $50, $58
    logic        purs, bdflo, rswe; // $60 27, 25, 24
    logic        wdbfe, wdsl, wdrse, wden, wdto; // $60 19..16, 20
    logic [1:0]  tt_coc, tt_en;    // $60 9/8, 1/0
    logic [31:0] presc;            // $64
    logic [31:0] ien;              // $6C
    logic [31:0] ilev [4];         // $78-$84, the raw longwords (2 x 3 bits a byte)
    logic [3:0]  vbr0, vbr1;       // $88 31..28, 27..24
    logic        mien;             // $88 23
    logic [3:0]  gpoen, gpioo;     // $88 19..16, 15..12
    logic [7:0]  misc;             // $8C 7..0

    // GCSR
    logic [3:0]  lm;               // LM3..0, 1 = armed
    logic [3:0]  sig;
    logic        g_rst, g_isf;
    logic [15:0] gpr [6];

    // VMEbus slave GCSR writes (decoded further down)
    logic        v_gwr;
    logic [2:0]  v_greg;
    logic [1:0]  v_gbe;            // [1] = bits 15..8
    logic [15:0] v_gd;
    logic [3:0]  lm_hit;           // a location monitor cycle this clock

    // ---- the prescaler and the microsecond -----------------------------
    // "The lower 8 bits of the prescaler counter increment to $FF at the
    // local bus clock rate and then they are loaded from the prescaler
    // adjust register. When the load occurs, the upper 24 bits are
    // incremented" (p. 2-61).
    wire us = bclk && presc[7:0] == 8'hff;

    // ---- the tick timers --------------------------------------------------
    logic [31:0] tt_cnt [2];
    logic [3:0]  tt_ovf [2];
    logic [1:0]  tt_match;
    for (genvar t = 0; t < 2; t++) begin : g_tt
        mvme167_tick u_tick (
            .clk, .rst(rst_p), .ctl_rst(rst_ps), .us,
            .compare(tt_cmp[t]), .en(tt_en[t]), .coc(tt_coc[t]),
            .clr_ovf(L(8'h60) && din[t * 8 + 2]),
            .cnt_we(L(8'(8'h54 + 8 * t))), .cnt_be(4'hf), .cnt_din(din),
            .count(tt_cnt[t]), .ovf(tt_ovf[t]), .match(tt_match[t])
        );
    end

    // ---- the watchdog ------------------------------------------------------
    // WDTO selects the period (p. 2-55). The counter is a microsecond count
    // compared with the period; the chip's own 4-bit counter and its clock
    // are not described, so the periods are taken as the powers of two
    // nearest the table's figures (512 us = 2^9, ... 1 s = 2^20, 4 s =
    // 2^22, 16 s = 2^24, 32 s = 2^25, 64 s = 2^26): UNVERIFIED.
    logic [26:0] wd_cnt;
    logic [26:0] wd_per;
    always_comb
        unique case (wdto_sel)
            4'd12:   wd_per = 27'(1) << 22;
            4'd13:   wd_per = 27'(1) << 24;
            4'd14:   wd_per = 27'(1) << 25;
            4'd15:   wd_per = 27'(1) << 26;
            default: wd_per = 27'(1) << (9 + wdto_sel);
        endcase
    wire wd_fire = wden && us && !wdto && (wd_cnt + 27'd1 >= wd_per);

    // ---- the ABORT switch, "filtered to remove switch bounce" -------------
    logic ab_m1, ab_m2, ab_lv;
    logic [7:0] ab_cnt;
    always_ff @(posedge clk) begin
        ab_m1 <= abort_sw; ab_m2 <= ab_m1;
        if (rst_p) begin ab_lv <= 1'b0; ab_cnt <= 8'd0; end
        else if (us) begin
            if (ab_m2 == ab_lv) ab_cnt <= 8'd0;
            else if (ab_cnt == 8'(DEBOUNCE - 1)) begin ab_lv <= ab_m2; ab_cnt <= 8'd0; end
            else ab_cnt <= ab_cnt + 8'd1;
        end
    end

    // ---- interrupt sources (Table 2-3; bit n of $68/$6C/$74) -------------
    //   31 ACF  30 AB  29 SYSF  28 MWP  27 PE  26 IRQ1E  25 TIC2  24 TIC1
    //   23 VIA  22 DMA 21 SIG3  20 SIG2 19 SIG1 18 SIG0  17 LM1   16 LM0
    //   15..8 SW7..SW0  7 SPARE  6..0 VMEbus IRQ7..IRQ1
    // The bit number is also the priority (ACFAIL highest, IRQ1 lowest).
    logic [31:0] ff;               // the edge-sensitive flip-flops
    logic [31:0] edge_ev;          // this clock's edges
    logic        acf_q, sysf_q, irq1_q, ext_q, ab_q;
    logic        via_ev;           // our VMEbus interrupt was acknowledged
    logic [3:0]  sig_set_ev;       // a SIG bit goes from 0 to 1 this clock
    always_comb begin
        edge_ev = 32'd0;
        edge_ev[31] = acfail_in && !acf_q;
        edge_ev[30] = ab_lv && !ab_q;
        edge_ev[29] = sysfail_in && !sysf_q;
        edge_ev[27] = ext_irq && !ext_q;
        edge_ev[26] = irq_in[1] && !irq1_q;
        edge_ev[25] = tt_match[1];
        edge_ev[24] = tt_match[0];
        edge_ev[23] = via_ev;
        // SIG0-3: "When the SIGn bit is set, an interrupt is sent to the
        // local bus interrupter" -- the edge is the SIG bit's rise
        edge_ev[21:18] = sig_set_ev;
        // LM0/LM1: "When the LMn bit is cleared, an interrupt is sent"
        edge_ev[17] = lm_hit[1] && lm[1];
        edge_ev[16] = lm_hit[0] && lm[0];
    end
    // ---- status and the requests -------------------------------------------
    // Levels: two 3-bit fields a byte, the high one in bits 6..4.
    function automatic logic [2:0] lvl_of(input int i);
        logic [1:0] r;
        int b;
        r = 2'(3 - i / 8);         // bit i: $78 holds 31..24, ... $84 holds 7..0
        b = i % 8;
        lvl_of = 3'(ilev[r] >> (b * 4));
    endfunction
    logic [31:0] status;
    always_comb begin
        status = ff & ien;
        status[7]   = 1'b0;                         // SPARE: no source
        status[6:0] = irq_in & ien[6:0];            // level-sensitive
    end
    logic [2:0] req_lvl;
    always_comb begin
        req_lvl = 3'd0;
        if (mien)
            for (int i = 0; i < 32; i++)
                if (status[i] && lvl_of(i) > req_lvl) req_lvl = lvl_of(i);
    end
    assign ipl = req_lvl;

    // the acknowledge: the highest-priority source at that level
    always_comb begin
        iack_vec_oe = 1'b0; iack_vme = 1'b0; iack_vec = 8'h0f; iack_vme_lvl = 3'd0;
        if (iack && mien)
            for (int i = 0; i < 32; i++)
                if (status[i] && lvl_of(i) == iack_lvl && iack_lvl != 3'd0) begin
                    iack_vec_oe = (i >= 7);
                    iack_vme    = (i < 7);
                    iack_vme_lvl = (i < 7) ? 3'(i + 1) : 3'd0;
                    iack_vec    = (i >= 16) ? {vbr0, 4'(i - 16)} : {vbr1, 4'(i)};
                end
    end

    // =====================================================================
    // The VMEbus interrupter, requester, arbiter and master
    // =====================================================================
    logic [2:0] irql;              // the level our interrupter requests, 0 = none
    assign irq_out = (irql == 3'd0) ? 7'd0 : 7'(1 << (irql - 3'd1));

    // ---- the arbiter (system controller only): priority or round robin,
    // one grant at a time, released when BBSY* is seen ----
    logic        g_out;
    logic [1:0]  g_lvl, last_lvl;
    logic [8:0]  arb_us;
    always_ff @(posedge clk) begin
        if (rst_ps || !scon) begin
            g_out <= 1'b0; g_lvl <= 2'd3; last_lvl <= 2'd3; arb_us <= '0;
        end else if (!g_out) begin
            arb_us <= '0;
            if (!bbsy_in && |br_in) begin
                g_out <= 1'b1;
                // PRI: the highest level asking; RRS: the next one down
                g_lvl <= br_in[3] ? 2'd3 : br_in[2] ? 2'd2 : br_in[1] ? 2'd1 : 2'd0;
                if (robn)
                    for (int k = 4; k >= 1; k--)
                        if (br_in[2'(last_lvl - 2'(k))]) g_lvl <= 2'(last_lvl - 2'(k));
            end
        end else if (bbsy_in) begin
            g_out <= 1'b0; last_lvl <= g_lvl;
        end else if (us) begin
            // ARBTO: "does not receive a BBSY signal within 256 us after a
            // grant is issued ... removes the grant" (p. 2-54)
            if (arbto && arb_us == 9'd255) g_out <= 1'b0;
            else arb_us <= arb_us + 9'd1;
        end
    end
    assign arb_bg = g_out ? 4'(1 << g_lvl) : 4'd0;

    // ---- the map decoders ---------------------------------------------------
    // Four programmable (A31..16 against start/end, "inclusive" of both),
    // the short I/O page $FFFF0000 and the F page $F0000000-$FF7FFFFF.
    logic        d_hit, d_d16;
    logic [5:0]  d_am;
    logic [31:0] d_va;
    always_comb begin
        d_hit = 1'b0; d_d16 = 1'b0; d_am = 6'h0d; d_va = lm_addr;
        for (int n = 3; n >= 0; n--)
            if (ms_en[n] && lm_addr[31:16] >= ms_ad[n][15:0] && lm_addr[31:16] <= ms_ad[n][31:16]) begin
                d_hit = 1'b1; d_d16 = ms_attr[n][7]; d_am = ms_attr[n][5:0];
                d_va  = lm_addr;
                if (n == 3)
                    d_va[31:16] = (ms_tr4[31:16] & ms_tr4[15:0]) | (lm_addr[31:16] & ~ms_tr4[15:0]);
            end
        if (!d_hit && ioctl[3] && lm_addr[31:16] == 16'hffff) begin
            d_hit = 1'b1; d_d16 = ioctl[2];
            d_am  = ioctl[0] ? 6'h2d : 6'h29;
            d_va  = {16'd0, lm_addr[15:0]};
        end
        if (!d_hit && ioctl[7] && lm_addr[31:28] == 4'hf && lm_addr[31:23] != 9'h1ff) begin
            d_hit = 1'b1; d_d16 = 1'b1;
            if (lm_addr[27:24] == 4'h0) begin
                d_am = ioctl[5] ? (ioctl[4] ? 6'h3e : 6'h3d) : (ioctl[4] ? 6'h3a : 6'h39);
                d_va = {8'd0, lm_addr[23:0]};
            end else begin
                d_am = ioctl[5] ? (ioctl[4] ? 6'h0e : 6'h0d) : (ioctl[4] ? 6'h0a : 6'h09);
                d_va = lm_addr;
            end
        end
    end

    // ---- the master ---------------------------------------------------------
    typedef enum logic [2:0] { M_IDLE, M_TO, M_REQ, M_CYC, M_DONE } mst_t;
    mst_t        ms;
    logic        dhb;              // we hold the bus
    logic [26:0] t_us;             // the time-out in hand, microseconds
    logic        m_iack;
    logic [2:0]  m_n;
    logic [31:0] m_rdata;
    logic [31:0] m_va;
    logic [5:0]  m_am;
    logic        m_d16;

    function automatic logic [26:0] lbto_us(input logic [1:0] s);
        lbto_us = (s == 2'd0) ? 27'd8 : (s == 2'd1) ? 27'd64 : 27'd256;
    endfunction
    function automatic logic [26:0] vato_us(input logic [1:0] s);
        vato_us = (s == 2'd0) ? 27'd64 : (s == 2'd1) ? 27'd1000 : 27'd32000;
    endfunction

    // the bytes of this VMEbus cycle: D32 takes what lies in the longword,
    // D16 what lies in the two-byte
    logic [2:0] cyc_n;
    always_comb begin
        cyc_n = lm_size;
        if (m_d16 || m_iack) begin
            if (lm_addr[0])        cyc_n = 3'd1;
            else if (lm_size >= 3'd2) cyc_n = 3'd2;
            else cyc_n = 3'd1;
        end
    end

    logic want_bus;
    // "The requester always requests the VMEbus at level 3 the first time
    // following a SYSRESET" (p. 2-45), whatever LVREQL says; and "The
    // request is only changed when the VMEchip2 is bus master"
    logic [1:0] rq_lvl;
    always_ff @(posedge clk)
        if (rst_ps) rq_lvl <= 2'd3;
        else if (dhb) rq_lvl <= lvreql;
    always_ff @(posedge clk) begin
        lm_ack <= 1'b0; lm_berr <= 1'b0;
        if (rst_psl) begin
            ms <= M_IDLE; dhb <= 1'b0; t_us <= '0;
        end else begin
            unique case (ms)
                M_IDLE: if (lm_req && !lm_ack && !lm_berr) begin
                    t_us <= '0; m_iack <= lm_iack;
                    if (lm_iack) begin
                        m_va <= {28'h0, lm_addr[3:1], 1'b1}; m_am <= 6'h2d; m_d16 <= 1'b1;
                        ms <= M_REQ;
                    end else if (d_hit) begin
                        m_va <= d_va; m_am <= d_am; m_d16 <= d_d16;
                        ms <= M_REQ;
                    end else
                        ms <= M_TO;            // nobody: the local bus timer
                end
                M_TO: if (us) begin
                    if (lbto != 2'd3 && t_us + 27'd1 >= lbto_us(lbto)) begin
                        lm_berr <= 1'b1; ms <= M_DONE;
                    end else t_us <= t_us + 27'd1;
                end
                // the requester: wait for the bus (VATO)
                M_REQ: if (dhb) begin
                    t_us <= '0; ms <= M_CYC;
                end else if (us) begin
                    if (vato != 2'd3 && t_us + 27'd1 >= vato_us(vato)) begin
                        lm_berr <= 1'b1; ms <= M_DONE;
                    end else t_us <= t_us + 27'd1;
                end
                M_CYC: if (vm_dtack) begin
                    lm_ack <= 1'b1; m_rdata <= vm_rdata; m_n <= cyc_n; ms <= M_DONE;
                end else if (vm_berr) begin
                    lm_berr <= 1'b1; ms <= M_DONE;
                end
                // the local master drops its request between cycles
                M_DONE: if (!lm_req) ms <= M_IDLE;
                default: ms <= M_IDLE;
            endcase

            // DHB: the bus is ours once our grant comes and BBSY* is free
            if (!dhb && want_bus && (bg_in[rq_lvl] || (scon && arb_bg[rq_lvl])) && !bbsy_in)
                dhb <= 1'b1;
            else if (dhb && !want_bus)
                dhb <= 1'b0;
        end
    end
    // the requester asks while a cycle wants the bus or DWB holds it; RWD
    // releases when done, ROR when someone else asks (nobody else here
    // can, so both release when done)
    assign want_bus = (ms == M_REQ) || (ms == M_CYC) || dwb;
    assign br_out   = (want_bus && !dhb) ? 4'(1 << rq_lvl) : 4'd0;
    assign bbsy_out = dhb;
    assign vm_req   = (ms == M_CYC);
    assign vm_iack  = m_iack;
    assign vm_addr  = m_iack ? m_va : {m_va[31:2], lm_addr[1:0]};
    assign vm_am    = m_am;
    assign vm_size  = cyc_n;
    assign vm_write = lm_write && !m_iack;
    assign vm_wdata = lm_wdata;
    assign lm_rdata = m_rdata;
    assign lm_n     = m_n;

    // MPU status (p. 2-52): the latest TEA's cause
    wire ev_mlto = (ms == M_TO) && us && lbto != 2'd3 && t_us + 27'd1 >= lbto_us(lbto);
    wire ev_mlob = ((ms == M_REQ) && !dhb && us && vato != 2'd3 && t_us + 27'd1 >= vato_us(vato))
                || ((ms == M_CYC) && vm_berr);

    // ---- the local bus timer for onboard cycles ------------------------------
    logic [8:0] lb_us;
    logic       lb_fired;
    always_ff @(posedge clk) begin
        lb_berr <= 1'b0;
        if (rst_psl || !lb_cycle) begin lb_us <= '0; lb_fired <= 1'b0; end
        else if (us && !lb_fired) begin
            if (lbto != 2'd3 && 27'(lb_us) + 27'd1 >= lbto_us(lbto)) begin
                lb_berr <= 1'b1; lb_fired <= 1'b1;
            end else lb_us <= lb_us + 9'd1;
        end
    end
    wire ev_lbto = lb_cycle && !lb_fired && us && lbto != 2'd3 && 27'(lb_us) + 27'd1 >= lbto_us(lbto);

    // ---- the VMEbus global time-out (system controller only, p. 2-54) ---
    logic [8:0] gt_us;
    always_ff @(posedge clk) begin
        gto_berr <= 1'b0;
        if (rst_ps || !ds_active || !scon || vgto == 2'd3) gt_us <= '0;
        else if (us) begin
            if (27'(gt_us) + 27'd1 >= ((vgto == 2'd0) ? 27'd8 : (vgto == 2'd1) ? 27'd64 : 27'd256))
                gto_berr <= 1'b1;
            else gt_us <= gt_us + 9'd1;
        end
    end

    // =====================================================================
    // The VMEbus slave: the interrupter's acknowledge, the GCSR, the LMs
    // =====================================================================
    // "The GCSR is located in the 16-bit VMEbus short I/O space and it
    // responds to address modifier codes $29 or $2D" (p. 2-84); the board
    // address $F disables it, "$XXFY ... reserved for the location
    // monitors LM0 through LM3 ... (1,LM0; 3,LM1; 5,LM2; 7,LM3)" (p. 2-38).
    wire v_a16   = vs_am == 6'h29 || vs_am == 6'h2d;
    wire v_grp   = vs_addr[15:8] == gcsr_grp;
    wire v_gcsr  = vs_req && !vs_iack && v_a16 && v_grp && gcsr_brd != 4'hf &&
                   vs_addr[7:4] == gcsr_brd;
    wire v_lm    = vs_req && !vs_iack && v_a16 && v_grp && vs_addr[7:4] == 4'hf &&
                   vs_addr[0] && !vs_addr[3];
    wire v_myack = vs_req && vs_iack && vs_iackin && irql != 3'd0 && vs_addr[3:1] == irql;
    always_comb begin
        lm_hit = 4'd0;
        if (v_lm) lm_hit[vs_addr[2:1]] = 1'b1;
        v_gwr  = v_gcsr && vs_write;
        v_greg = vs_addr[3:1];
        v_gd   = vs_wdata[15:0];
        // a byte cycle on the even address is bits 15..8, on the odd 7..0
        v_gbe  = (vs_size >= 3'd2) ? 2'b11 : (vs_addr[0] ? 2'b01 : 2'b10);
        if (vs_size == 3'd1 && !vs_addr[0]) v_gd = {vs_wdata[7:0], 8'd0};
    end
    assign via_ev = v_myack;
    logic [15:0] g_rd [8];
    always_ff @(posedge clk) begin
        vs_dtack <= 1'b0; vs_berr <= 1'b0; vs_iackout <= 1'b0;
        if (v_myack) begin
            vs_dtack <= 1'b1; vs_rdata <= {24'd0, ivec};
        end else if (vs_req && vs_iack) begin
            vs_iackout <= vs_iackin;
        end else if (v_gcsr || v_lm) begin
            vs_dtack <= 1'b1;
            vs_rdata <= v_lm ? 32'd0 : {16'd0, g_rd[vs_addr[3:1]]};
        end
    end

    // =====================================================================
    // Register writes and status
    // =====================================================================
    logic sig_any_set;
    always_comb begin
        sig_set_ev = 4'd0;
        if (v_gwr && v_greg == 3'd1 && v_gbe[1])
            sig_set_ev = v_gd[11:8] & ~sig;
    end
    assign sig_any_set = |sig_set_ev;

    logic [$clog2(SRESET_US + 1) - 1:0] sr_cnt;
    logic sr_run;

    always_ff @(posedge clk) begin
        // ---- edge histories ----
        acf_q <= acfail_in; sysf_q <= sysfail_in; irq1_q <= irq_in[1];
        ext_q <= ext_irq;   ab_q <= ab_lv;

        // ---- P S: the decoders, DMAC, counters ----
        if (rst_ps) begin
            for (int i = 0; i < 2; i++) begin sl_ad[i] <= '0; sl_tr[i] <= '0; sl_ctl[i] <= '0; end
            for (int i = 0; i < 4; i++) begin ms_ad[i] <= '0; ms_attr[i] <= '0; dma_cnt[i] <= '0; end
            ms_tr4 <= '0; gcsr_grp <= 8'h00; gcsr_brd <= 4'hf;
            ioctl[6:4] <= 3'd0; ioctl[2:0] <= 3'd0; romctl <= 8'd0;
            tblsc <= 2'd0; r_srams <= 2'd0; robn <= 1'b0; lvfair <= 1'b0; lvrwd <= 1'b0;
            lvreql <= 2'd0;
            dmac1 <= 8'd0; dmac2 <= 32'd0;
            irq1s <= 2'd0; ivec <= 8'h0f;
            arbto <= 1'b0; toff <= 3'd0; ton <= 3'd0; vgto <= 2'd0; vato <= 2'd0;
            lbto <= 2'd0; wdto_sel <= 4'd0;
            tt_coc <= 2'd0; tt_en <= 2'd0;
            gpoen <= 4'd0; gpioo[2:0] <= 3'd0; misc[4:0] <= 5'd0;
            sig <= 4'd0; for (int i = 0; i < 6; i++) gpr[i] <= 16'd0;
        end else begin
            if (L(8'h00)) sl_ad[0] <= din;
            if (L(8'h04)) sl_ad[1] <= din;
            if (L(8'h08)) sl_tr[0] <= din;
            if (L(8'h0c)) sl_tr[1] <= din;
            if (L(8'h10)) begin sl_ctl[1] <= din[27:24]; sl_ctl[0] <= din[11:8]; end
            for (int i = 0; i < 4; i++) if (L(8'(8'h14 + 4 * i))) ms_ad[i] <= din;
            if (L(8'h24)) ms_tr4 <= din;
            if (L(8'h28)) for (int i = 0; i < 4; i++) ms_attr[i] <= din[i * 8 +: 8];
            if (L(8'h2c)) begin
                gcsr_grp <= din[31:24]; gcsr_brd <= din[23:20];
                ioctl[6:4] <= din[14:12]; ioctl[2:0] <= din[10:8]; romctl <= din[7:0];
            end
            if (L(8'h30)) begin
                tblsc <= din[19:18]; r_srams <= din[17:16];
                robn <= din[15]; lvfair <= din[11]; lvrwd <= din[10]; lvreql <= din[9:8];
                dmac1 <= {din[7], 1'b0, din[5:0]};
            end
            if (L(8'h34)) dmac2 <= {din[31:13], 1'b0, din[11:0]};
            for (int i = 0; i < 4; i++) if (L(8'(8'h38 + 4 * i))) dma_cnt[i] <= din;
            if (L(8'h48)) begin irq1s <= din[30:29]; ivec <= din[23:16]; end
            if (L(8'h4c)) begin
                arbto <= din[24]; toff <= din[23:21]; ton <= din[20:18]; vgto <= din[17:16];
                vato <= din[15:14]; lbto <= din[13:12]; wdto_sel <= din[11:8];
            end
            if (L(8'h60)) begin tt_coc <= {din[9], din[1]}; tt_en <= {din[8], din[0]}; end
            if (L(8'h88)) begin gpoen <= din[19:16]; gpioo[2:0] <= din[14:12]; end
            if (L(8'h8c)) misc[4:0] <= din[4:0];
            // GCSR general purpose registers, from either side
            for (int i = 0; i < 6; i++) begin
                if (g_we[i + 2][1]) gpr[i][15:8] <= din[15:8];
                if (g_we[i + 2][0]) gpr[i][7:0]  <= din[7:0];
                if (v_gwr && v_greg == 3'(i + 2)) begin
                    if (v_gbe[1]) gpr[i][15:8] <= v_gd[15:8];
                    if (v_gbe[0]) gpr[i][7:0]  <= v_gd[7:0];
                end
            end
            // SIG0-3: set by a VMEbus master writing 1, cleared by the local
            // processor writing 1 (here or CSIGn in $74)
            sig <= sig | sig_set_ev;
            if (g_we[1][1]) sig <= (sig | sig_set_ev) & ~din[11:8];
            if (L(8'h74))   sig <= (sig | sig_set_ev) & ~din[21:18];
        end

        // ---- P S L ----
        if (rst_psl) begin
            for (int i = 0; i < 2; i++) sl_am[i] <= '0;
            ms_en <= 4'd0; ioctl[7] <= 1'b0; ioctl[3] <= 1'b0;
            waitrmw <= 1'b0; r_rom0 <= 1'b1; dwb <= 1'b0;
            bdflo <= 1'b1; wdbfe <= 1'b0; wdsl <= 1'b0; wdrse <= 1'b0; wden <= 1'b0;
            ien <= 32'd0; for (int i = 0; i < 4; i++) ilev[i] <= 32'd0;
            vbr0 <= 4'd0; vbr1 <= 4'd0; mien <= 1'b0; gpioo[3] <= 1'b0;
            misc[7:5] <= 3'd0;
            g_rst <= 1'b0; g_isf <= 1'b0;
        end else begin
            if (L(8'h10)) begin sl_am[1] <= din[23:16]; sl_am[0] <= din[7:0]; end
            if (L(8'h2c)) begin ms_en <= din[19:16]; ioctl[7] <= din[15]; ioctl[3] <= din[11]; end
            if (L(8'h30)) begin waitrmw <= din[21]; r_rom0 <= din[20]; dwb <= din[13]; end
            if (L(8'h60)) begin
                bdflo <= din[25];
                wdbfe <= din[19]; wdsl <= din[18]; wdrse <= din[17]; wden <= din[16];
            end
            if (L(8'h6c)) ien <= din;
            for (int i = 0; i < 4; i++) if (L(8'(8'h78 + 4 * i))) ilev[i] <= din & 32'h7777_7777;
            if (L(8'h88)) begin vbr0 <= din[31:28]; vbr1 <= din[27:24]; mien <= din[23]; gpioo[3] <= din[15]; end
            if (L(8'h8c)) misc[7:5] <= din[7:5];
            if (g_we[1][0]) begin g_rst <= g_rst | din[7]; g_isf <= din[6]; end
            if (v_gwr && v_greg == 3'd1 && v_gbe[0]) begin g_rst <= g_rst | v_gd[7]; g_isf <= v_gd[6]; end
        end

        // ---- P only ----
        if (rst_p) begin
            presc_adj <= 8'hdf; presc <= 32'd0; rswe <= 1'b1; purs <= 1'b1;
            tt_cmp[0] <= 32'd0; tt_cmp[1] <= 32'd0;
        end else begin
            if (L(8'h4c) && din[7:0] != 8'hff) presc_adj <= din[7:0];
            if (L(8'h50)) tt_cmp[0] <= din;
            if (L(8'h58)) tt_cmp[1] <= din;
            if (L(8'h60)) begin rswe <= din[24]; if (din[26]) purs <= 1'b0; end
            if (L(8'h64)) presc <= din;
            else if (bclk)
                presc <= (presc[7:0] == 8'hff) ? {presc[31:8] + 24'd1, presc_adj} : presc + 32'd1;
        end

        // ---- the watchdog ----
        if (rst_p) begin wdto <= 1'b0; wd_cnt <= '0; end
        else begin
            if (!wden || (L(8'h60) && din[21])) wd_cnt <= '0;
            else if (us && !wdto) wd_cnt <= wd_cnt + 27'd1;
            if (wd_fire) wdto <= 1'b1;
            else if (L(8'h60) && din[22]) wdto <= 1'b0;
        end

        // ---- location monitors: cleared by a cycle, set by a 1 (p. 2-88)
        if (rst_ps) lm <= 4'hf;
        else begin
            lm <= lm & ~lm_hit;
            if (g_we[1][1]) lm <= (lm & ~lm_hit) | din[15:12];
            if (v_gwr && v_greg == 3'd1 && v_gbe[1]) lm <= (lm & ~lm_hit) | v_gd[15:12];
            // "LM0 and LM1 can also be set by writing a one to the
            // corresponding clear bits in the local interrupt clear register"
            if (L(8'h74)) begin
                if (din[16]) lm[0] <= 1'b1;
                if (din[17]) lm[1] <= 1'b1;
            end
        end

        // ---- the edge flip-flops: set by the edge, cleared by $74 (C),
        // whatever the enables; software interrupts set by $70 ----
        if (rst_psl) ff <= 32'd0;
        else begin
            logic [31:0] nf;
            nf = ff | edge_ev;
            if (L(8'h70)) nf[15:8] = nf[15:8] | din[15:8];
            if (L(8'h74)) nf = nf & ~din;
            nf[7:0] = 8'd0;
            ff <= nf;
        end

        // ---- the interrupter (p. 2-50): "release-on-acknowledge" ----
        if (rst_ps) irql <= 3'd0;
        else if (v_myack) irql <= 3'd0;
        else if (L(8'h48)) begin
            if (din[28]) irql <= 3'd0;                  // IRQC
            else if (din[26:24] != 3'd0) irql <= din[26:24];
        end

        // ---- MPU status: the latest TEA's cause ----
        if (rst_ps) begin mlbe <= 1'b0; mlpe <= 1'b0; mlob <= 1'b0; mlto <= 1'b0; end
        else if (ev_mlto || ev_lbto) begin mlto <= 1'b1; mlob <= 1'b0; mlpe <= 1'b0; mlbe <= 1'b0; end
        else if (ev_mlob)            begin mlob <= 1'b1; mlto <= 1'b0; mlpe <= 1'b0; mlbe <= 1'b0; end
        else if (mpu_pe)             begin mlpe <= 1'b1; mlto <= 1'b0; mlob <= 1'b0; mlbe <= 1'b0; end
        else if (werr)               begin mlbe <= 1'b1; mlto <= 1'b0; mlob <= 1'b0; mlpe <= 1'b0; end
        else if (L(8'h48) && din[11]) begin mlbe <= 1'b0; mlpe <= 1'b0; mlob <= 1'b0; mlto <= 1'b0; end

        // ---- SRST: a SYSRESET* pulse of SRESET_US ----
        if (por) begin sr_run <= 1'b0; sr_cnt <= '0; end
        else if (!sr_run && ((L(8'h60) && din[23]) || (wd_fire && wdrse && wdsl) ||
                             (reset_sw && rswe && scon))) begin
            sr_run <= 1'b1; sr_cnt <= '0;
        end else if (sr_run && us) begin
            if (sr_cnt == $bits(sr_cnt)'(SRESET_US - 1)) sr_run <= 1'b0;
            else sr_cnt <= sr_cnt + 1'b1;
        end
    end

    assign sysreset_out = sr_run && scon;
    assign lreset_out   = g_rst || (wd_fire && wdrse && !wdsl) || (reset_sw && rswe);
    assign brdfail      = bdflo || (wdto && wdbfe) || brdfail_in;
    assign sysfail_out  = brdfail && !g_isf;
    assign gpio_out     = gpioo;
    assign gpio_oe      = gpoen;
    assign rom0         = r_rom0;
    assign rom_size     = romctl[7:6];
    assign rom_bspd     = romctl[5:3];
    assign rom_aspd     = romctl[2:0];
    assign srams        = r_srams;
    assign dissram      = misc[5];
    assign reverom      = misc[6];

    // =====================================================================
    // Reads
    // =====================================================================
    always_comb begin
        g_rd[0] = {REV, 8'h10};
        g_rd[1] = {lm, sig, g_rst, g_isf, brdfail, scon, sysfail_out, 3'd0};
        for (int i = 0; i < 6; i++) g_rd[i + 2] = gpr[i];
    end
    logic [31:0] lr;
    always_comb begin
        lr = 32'd0;
        unique case (lw)
            6'h00, 6'h01: lr = sl_ad[lw[0]];
            6'h02, 6'h03: lr = sl_tr[lw[0]];
            6'h04: lr = {4'd0, sl_ctl[1], sl_am[1], 4'd0, sl_ctl[0], sl_am[0]};
            6'h05, 6'h06, 6'h07, 6'h08: lr = ms_ad[2'(lw - 6'h05)];
            6'h09: lr = ms_tr4;
            6'h0a: lr = {ms_attr[3], ms_attr[2], ms_attr[1], ms_attr[0]};
            6'h0b: lr = {gcsr_grp, gcsr_brd, ms_en, ioctl, romctl};
            6'h0c: lr = {10'd0, waitrmw, r_rom0, tblsc, r_srams,
                         robn, dhb, dwb, 1'b0, lvfair, lvrwd, lvreql, dmac1};
            6'h0d: lr = dmac2;
            6'h0e, 6'h0f, 6'h10, 6'h11: lr = dma_cnt[2'(lw - 6'h0e)];
            6'h12: lr = {1'b0, irq1s, 1'b0, (irql != 3'd0), 3'd0, ivec,
                         4'd0, 1'b0, mlbe, mlpe, mlob,
                         mlto, 7'd0};           // DMAC status: DONE etc. never set (gap)
            6'h13: lr = {7'd0, arbto, toff, ton, vgto, vato, lbto, wdto_sel, presc_adj};
            6'h14: lr = tt_cmp[0];
            6'h15: lr = tt_cnt[0];
            6'h16: lr = tt_cmp[1];
            6'h17: lr = tt_cnt[1];
            6'h18: lr = {1'b0, scon, sysfail_in, brdfail, purs, 1'b0, bdflo, rswe,
                         1'b0, 2'd0, wdto, wdbfe, wdsl, wdrse, wden,
                         tt_ovf[1], 1'b0, 1'b0, tt_coc[1], tt_en[1],
                         tt_ovf[0], 1'b0, 1'b0, tt_coc[0], tt_en[0]};
            6'h19: lr = presc;
            6'h1a: lr = status;
            6'h1b: lr = ien;
            6'h1c: lr = 32'd0;          // software interrupt set: write only
            6'h1d: lr = 32'd0;          // interrupt clear: write only
            6'h1e, 6'h1f, 6'h20, 6'h21: lr = ilev[2'(lw - 6'h1e)];
            6'h22: lr = {vbr0, vbr1, mien, sysfail_in, acfail_in, ab_lv, gpoen,
                         gpioo, (gpio_oe & gpio_out) | (~gpio_oe & gpio_in), gpi};
            6'h23: lr = {24'd0, misc};
            default: lr = 32'd0;
        endcase
        dout = is_gcsr ? (addr[7:5] == 3'd0 ? {16'd0, g_rd[gw]} : 32'd0) : lr;
    end
    assign dout_oe = cs && !we;

    wire _unused = &{1'b0, waitrmw, tblsc, toff, ton, lvfair, lvrwd, dmac1, dmac2,
                     sl_ad[0], sl_tr[0], sl_ctl[0], sl_am[0], irq1s, sig_any_set,
                     lm_super, lm_prog, ff[7:0],
                     vs_addr[31:16], vs_wdata[31:16], 1'b0};
endmodule

`default_nettype wire
