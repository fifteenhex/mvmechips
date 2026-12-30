// mvme147_pcc_dma.sv - the PCC's DMA channel controller: SCSI data between
// the WD33C93's 8-bit bus and 32-bit memory, through a 32-bit holding
// register, optionally walking a table of (address, count) pairs.
//
// Sources, MVME147S User's Manual (MVME147S/D3) unless stated:
//
//   * registers, pp. 4-1..4-3, 4-10..4-13: Table Address (bits 1..0 read
//     zero), Data Address, Byte Count (L in bit 31, bits 30..27 zero, DFC
//     in 26..24, a 24-bit count), Data Holding (read only), control and
//     status at $FFFE1021, status at $FFFE1023, table FC at $FFFE1025;
//   * control bit 0 low "disabled and status bits 3-7 are reset"; bit 1 TW
//     selects the table; bit 2 MS/SM* low = from SCSI, high = to SCSI;
//     bit 3 table-walk bus error, 4 data bus error, 5 table entry not in
//     32-bit memory, 6 an 8-bit port, 7 DONE "stopped because all the data
//     has been transferred or an error has occurred";
//   * status bits 3..0 UU UM LM LL: holding register byte full, "byte
//     position in longword: UU = upper upper" (VME147A/IH1 p. 4-18);
//     bits 7..4 the last increment of the address and count, one of
//     1, 2, 3 or 4;
//   * chapter 5, "DMAC Operation States" (pp. 5-8, 5-9): idle, table walk,
//     data transfer; "It does not leave the idle state again until all
//     error status bits are cleared and DMAEN is again set to 1"; a table
//     entry is the data address then the byte count, L set while more
//     entries follow (Table 5-1); "If any error is encountered during the
//     table walk or the data transfer state, the DMAC goes immediately to
//     the idle state. In addition, it sets the done bit and the
//     appropriate error bit."
//
// The text on p. 5-8 says the walk "copies the first longword from the
// table into the table address register". Table 5-1 on the next page
// says the first longword is the data block's address, and loading the
// table pointer with it would lose the table, so this core loads the
// data address and steps the table address by eight. doc/pcc.md lists
// it.
//
// THE MEMORY PORT is a request/acknowledge port of the board's (address,
// size 1..4, function code, lane-aligned data, a one-clock ack or error,
// and the acknowledging port's width). A transfer never crosses a
// longword boundary, which is why the increment is 1, 2, 3 or 4.
//
// THE SCSI PORT: `sc_drq` from the WD33C93, `sc_dack` one clock per byte
// moved (data in `sc_rdata` on that clock, or out on `sc_wdata`).
//
// SPDX-License-Identifier: GPL-2.0-or-later

`default_nettype none

module mvme147_pcc_dma (
    input  var logic        clk,
    input  var logic        rst,

    // CPU side: longword 0 = table address, 1 = data address, 2 = count
    input  var logic        reg_we,
    input  var logic [1:0]  reg_lw,
    input  var logic [3:0]  reg_be,
    input  var logic [31:0] reg_din,
    input  var logic        ctl_we,     // write to $FFFE1021
    input  var logic [2:0]  ctl_din,
    input  var logic [2:0]  tbl_fc,
    output var logic [31:0] ta,
    output var logic [31:0] da,
    output var logic [31:0] bc,
    output var logic [31:0] dh,
    output var logic [7:0]  ctl,        // $FFFE1021 as read
    output var logic [7:0]  stat,       // $FFFE1023 as read
    output var logic        done,

    // memory
    output var logic        mreq,
    output var logic [31:0] maddr,
    output var logic [2:0]  msize,
    output var logic        mwrite,
    output var logic [2:0]  mfc,
    output var logic [31:0] mwdata,
    input  var logic        mack,
    input  var logic        merr,
    input  var logic [1:0]  mport,      // 0 = 32-bit, 1 = 8-bit, 2 = 16-bit
    input  var logic [31:0] mrdata,

    // WD33C93
    input  var logic        sc_drq,
    input  var logic        sc_cs,      // the CPU is at the WD33C93 this clock
    output var logic        sc_dack,
    output var logic        sc_dir,     // 1 = to SCSI
    output var logic [7:0]  sc_wdata,
    input  var logic [7:0]  sc_rdata
);
    typedef enum logic [2:0] { S_IDLE, S_TW0, S_TW1, S_XFER, S_MEM } st_t;
    st_t st;

    logic [29:0] ta_q;
    logic [31:0] da_q;
    logic        bc_l;
    logic [2:0]  bc_fc;
    logic [23:0] cnt;
    logic [31:0] hold;
    logic [3:0]  hv;            // lane-indexed: hv[3] = byte 0 = UU
    logic [2:0]  nh;            // bytes in the holding register
    logic [1:0]  rp;            // next byte offset to send (to SCSI)
    logic [3:0]  inc;
    logic        en, tw, dir;
    logic        e_tw, e_dma, e_sz, e_8;

    assign ta   = {ta_q, 2'b00};
    assign da   = da_q;
    assign bc   = {bc_l, 4'b0000, bc_fc, cnt};
    assign dh   = hold;
    assign ctl  = {done, e_8, e_sz, e_dma, e_tw, dir, tw, en};
    assign stat = {inc, hv};
    assign sc_dir = dir;

    // ---- the data transfer state, one decision per clock --------------
    wire [2:0] off_end = {1'b0, da_q[1:0]} + nh;        // offset after held bytes
    wire       last    = cnt == {21'd0, nh};
    wire       flush   = nh != 3'd0 && (off_end == 3'd4 || last);
    // bytes to read to the next longword boundary, or what is left
    wire [2:0] to_lw   = 3'd4 - {1'b0, da_q[1:0]};
    wire [2:0] rsz     = (cnt < {21'd0, to_lw}) ? cnt[2:0] : to_lw;
    wire       xfer    = st == S_XFER;
    wire       end_dat = nh == 3'd0 && cnt == 24'd0;

    // to SCSI: a byte while the holding register has one; from SCSI: a
    // byte while the count wants more and no flush is due
    // The CPU and the DMA share the chip's bus, so a CPU access (the WD33C93's
    // /CS) holds the DMA off: a /DACK in the same clock is ignored by the
    // chip, which keeps DRQ, and would be counted here and again in the next
    // clock -- a byte too many in the holding register and the transfer over
    // one byte early (147-Bug's IOT;T polls the chip's status through its
    // transfers).
    assign sc_dack = xfer && sc_drq && !sc_cs &&
                     (dir ? nh != 3'd0 : cnt != 24'd0 && !flush);
    wire [1:0] rp_lane = ~rp;
    wire [1:0] in_lane = ~off_end[1:0];
    assign sc_wdata = hold[{rp_lane, 3'b000} +: 8];

    // ---- memory requests ------------------------------------------------
    always_comb begin
        mreq = 1'b0; maddr = da_q; msize = 3'd4; mwrite = 1'b0; mfc = bc_fc;
        mwdata = hold;
        case (st)
            S_TW0: begin mreq = 1'b1; maddr = {ta_q, 2'b00}; mfc = tbl_fc; end
            S_TW1: begin mreq = 1'b1; maddr = {ta_q + 30'd1, 2'b00}; mfc = tbl_fc; end
            S_MEM: begin
                mreq = 1'b1;
                mwrite = !dir;
                msize = dir ? rsz : nh;
            end
            default: ;
        endcase
    end

    function automatic logic [3:0] onehot(input logic [2:0] n);
        onehot = 4'b0001 << (n - 3'd1);
    endfunction

    always_ff @(posedge clk) begin
        if (rst) begin
            st <= S_IDLE;
            en <= 1'b0; tw <= 1'b0; dir <= 1'b0;
            done <= 1'b0; e_tw <= 1'b0; e_dma <= 1'b0; e_sz <= 1'b0; e_8 <= 1'b0;
            hv <= 4'b0; nh <= 3'd0; inc <= 4'b0; rp <= 2'd0;
        end else begin
            case (st)
                S_TW0: if (merr) begin
                    e_tw <= 1'b1; done <= 1'b1; st <= S_IDLE;
                end else if (mack) begin
                    if (mport != 2'd0) begin
                        e_sz <= 1'b1; done <= 1'b1; st <= S_IDLE;
                    end else begin
                        da_q <= mrdata;
                        st <= S_TW1;
                    end
                end
                S_TW1: if (merr) begin
                    e_tw <= 1'b1; done <= 1'b1; st <= S_IDLE;
                end else if (mack) begin
                    if (mport != 2'd0) begin
                        e_sz <= 1'b1; done <= 1'b1; st <= S_IDLE;
                    end else begin
                        bc_l <= mrdata[31]; bc_fc <= mrdata[26:24]; cnt <= mrdata[23:0];
                        ta_q <= ta_q + 30'd2;
                        st <= S_XFER;
                    end
                end
                S_XFER: begin
                    if (end_dat) begin
                        if (tw && bc_l) st <= S_TW0;
                        else begin done <= 1'b1; st <= S_IDLE; end
                    end else if (dir) begin
                        if (nh == 3'd0) st <= S_MEM;
                        else if (sc_dack) begin
                            hv[rp_lane] <= 1'b0;
                            rp <= rp + 2'd1;
                            nh <= nh - 3'd1;
                        end
                    end else begin
                        if (flush) st <= S_MEM;
                        else if (sc_dack) begin
                            hold[{in_lane, 3'b000} +: 8] <= sc_rdata;
                            hv[in_lane] <= 1'b1;
                            nh <= nh + 3'd1;
                        end
                    end
                end
                S_MEM: if (merr) begin
                    e_dma <= 1'b1; done <= 1'b1; st <= S_IDLE;
                end else if (mack) begin
                    if (mport == 2'd1) begin
                        e_8 <= 1'b1; done <= 1'b1; st <= S_IDLE;
                    end else if (dir) begin
                        for (int k = 0; k < 4; k++)
                            if (k >= da_q[1:0] && k < {30'd0, da_q[1:0]} + {29'd0, rsz}) begin
                                hold[(3 - k) * 8 +: 8] <= mrdata[(3 - k) * 8 +: 8];
                                hv[3 - k] <= 1'b1;
                            end
                        rp <= da_q[1:0];
                        nh <= rsz;
                        da_q <= da_q + {29'd0, rsz};
                        cnt <= cnt - {21'd0, rsz};
                        inc <= onehot(rsz);
                        st <= S_XFER;
                    end else begin
                        da_q <= da_q + {29'd0, nh};
                        cnt <= cnt - {21'd0, nh};
                        inc <= onehot(nh);
                        hv <= 4'b0; nh <= 3'd0;
                        st <= S_XFER;
                    end
                end
                default: ;
            endcase

            // the CPU's control write: disabling clears status bits 3..7,
            // the increment and the holding register's flags; enabling
            // from disabled starts the channel.
            if (ctl_we) begin
                tw  <= ctl_din[1];
                dir <= ctl_din[2];
                en  <= ctl_din[0];
                if (!ctl_din[0] || !en) begin
                    done <= 1'b0; e_tw <= 1'b0; e_dma <= 1'b0; e_sz <= 1'b0; e_8 <= 1'b0;
                    hv <= 4'b0; nh <= 3'd0; inc <= 4'b0; rp <= 2'd0;
                end
                if (!ctl_din[0])
                    st <= S_IDLE;
                else if (!en)
                    st <= ctl_din[1] ? S_TW0 : S_XFER;
            end
        end

        // CPU writes to the address and count registers (not reset)
        if (reg_we) begin
            for (int b = 0; b < 4; b++)
                if (reg_be[b]) begin
                    case (reg_lw)
                        2'd0: if (b == 0) ta_q[5:0] <= reg_din[7:2];
                              else ta_q[b * 8 - 2 +: 8] <= reg_din[b * 8 +: 8];
                        2'd1: da_q[b * 8 +: 8] <= reg_din[b * 8 +: 8];
                        2'd2: case (b)
                                  3: begin bc_l <= reg_din[31]; bc_fc <= reg_din[26:24]; end
                                  default: cnt[b * 8 +: 8] <= reg_din[b * 8 +: 8];
                              endcase
                        default: ;
                    endcase
                end
        end
    end
endmodule

`default_nettype wire
