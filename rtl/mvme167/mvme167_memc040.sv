// mvme167_memc040.sv - the MEMC040 of the MVME166/167/187: the parity
// DRAM controller on the memory mezzanine, as its registers see it.
//
// MVME187PG/D3 (May 1994) chapter 4 (pp. 4-1..4-11) and Table 1-9:
//
//   * "eight 8-bit registers that appear only at D31-D24"; "byte,
//     two-byte, or four-byte accesses may be used interchangeably" -- so
//     register n is the first byte of longword n, and the other three
//     lanes are not driven (they read $00 here: UNVERIFIED);
//   * $00 Chip ID, "hard-wired to read a hexadecimal value of $80. The
//     MEMC040 can be given a software reset by writing a value of $0F to
//     this register ... sets most internal registers to their default
//     (power-up) state" -- all but the Bus Clock Register, which "is
//     configured only at the rising edge of the POR* (Power-Up Reset) pin
//     ... and is unchanged by the software reset from the Chip ID
//     Register or the RESET* pin";
//   * $04 revision (a parameter); $08 Memory Configuration: FSTRD,
//     EXTPEN, WPB*, MSIZ2-0 from strap pins (inputs); $0C Alternate
//     Status (the APD/BPD pins, defined only when WPB* reads 1); $10
//     Alternate Control (cleared by reset); $14 BAD31-24; $18 BAD23-22,
//     DMCTL, SWAIT, WWP, PARINT, PAREN, RAMEN; $1C Bus Clock (BCK, $10 at
//     power-up).
//
// What the board takes from it: RAMEN and the base address (BAD31-22,
// "For larger memory sizes, the lower significant bits are ignored") and
// the size, which decide where the DRAM answers; the parity controls. The
// DRAM itself, its refresh and its parity bits are not here: the memory
// is the board's host memory, so parity checking is a GAP (EXTPEN, PAREN,
// PARINT and WWP store and are exported, and nothing checks them).
//
// SPDX-License-Identifier: GPL-2.0-or-later

`default_nettype none

module mvme167_memc040 #(
    parameter logic [7:0] REV    = 8'h00   // "RESET 0" (p. 4-6); the real part's level is unverified
) (
    input  var logic        clk,
    input  var logic        por,
    input  var logic        rst,        // the RESET* pin (local reset)

    input  var logic        cs,
    input  var logic        we,
    input  var logic [4:2]  addr,
    input  var logic [3:0]  be,         // be[3] = D31-24, the only lane
    input  var logic [31:0] din,
    output var logic [31:0] dout,
    output var logic        dout_oe,

    // the strap pins (p. 4-6): the mezzanine's size, FASTREAD and EXTPEN
    // (both pulled up inside), WPB* (write-per-bit DRAMs: the pin is
    // pulled up or open and the bit reads 0, as on the MVME166/167/187)
    input  var logic [2:0]  msiz_in,
    input  var logic        fstrd_in,
    input  var logic        extpen_in,
    input  var logic        wpb_in,     // the WPB pin's level; the bit reads its complement
    input  var logic [7:0]  sts_in,     // APD3-0, BPD3-0 (Register 4)
    output var logic [7:0]  ctl_out,    // CPD3-0, DPD3-0 (Register 5)
    output var logic        ram_en,
    output var logic [31:22] base,
    output var logic [2:0]  msiz,
    output var logic        par_en,
    output var logic        par_int,
    output var logic        wwp,
    output var logic        swait,
    output var logic        dmctl,
    output var logic [7:0]  bck
);
    wire       wr   = cs && we && be[3];
    wire [7:0] wb   = din[31:24];
    wire       srst = wr && addr == 3'd0 && wb == 8'h0f;

    logic [7:0] r_ctl, r_bad, r_ram;
    always_ff @(posedge clk) begin
        if (por || rst || srst) begin
            r_ctl <= 8'd0; r_bad <= 8'd0; r_ram <= 8'd0;
        end else if (wr) begin
            unique case (addr)
                3'd4: r_ctl <= wb;
                3'd5: r_bad <= wb;
                3'd6: r_ram <= wb;
                default: ;
            endcase
        end
        if (por) bck <= 8'h10;
        else if (wr && addr == 3'd7) bck <= wb;
    end

    logic [7:0] rb;
    always_comb
        unique case (addr)
            3'd0: rb = 8'h80;
            3'd1: rb = REV;
            3'd2: rb = {2'b00, fstrd_in, extpen_in, !wpb_in, msiz_in};
            3'd3: rb = !wpb_in ? sts_in : 8'h00;  // undefined unless WPB* is 1
            3'd4: rb = r_ctl;
            3'd5: rb = r_bad;
            3'd6: rb = r_ram;
            default: rb = bck;
        endcase
    assign dout    = {rb, 24'd0};
    assign dout_oe = cs && !we;

    assign ctl_out = !wpb_in ? r_ctl : 8'h00;
    assign ram_en  = r_ram[0];
    assign base    = {r_bad, r_ram[7:6]};
    assign msiz    = msiz_in;
    assign par_en  = extpen_in && r_ram[1];
    assign par_int = extpen_in && r_ram[2];
    assign wwp     = r_ram[3];
    assign swait   = r_ram[4];
    assign dmctl   = r_ram[5];

    wire _unused = &{1'b0, din[23:0], be[2:0], 1'b0};
endmodule

`default_nettype wire
