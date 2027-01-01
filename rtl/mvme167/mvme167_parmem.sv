// mvme167_parmem.sv - the parity bits of the MVME166/167/187's DRAM, kept
// as the EXCEPTIONS to "every byte holds good parity".
//
// The mezzanine stores four parity bits with every longword, one per byte
// (MVME187PG/D3 p. 4-1, and the write-per-bit DRAMs of p. 4-6). Software
// never sees them except by one route: with the MEMC040's WWP bit set
// (RAM Control Register, p. 4-9) "external logic (i.e., the MEMMUX) should
// present wrong parity to the DRAM, to test the parity generation/checking
// circuits", so every byte written meanwhile is stored with wrong parity,
// and a later checked read of it is a parity error. A write with WWP clear
// stores good parity again.
//
// Nothing needs a bit per byte for that: the only bytes that are ever wrong
// are the ones written while WWP was set, which 167-Diag's RAM PED and
// MEMC1 RAMCNTRL do a longword or a byte at a time. NSLOT longwords with a
// bad byte are kept, each as its address and a four-bit mask of the bytes
// that are wrong; a write clears the bytes it covers (the slot is free when
// its mask is empty) and, with WWP, marks them. A longword that finds no
// free slot takes the OLDEST one's (slots are taken in order, so the next to
// go is the one after the last that went): the bytes that had been bad there
// are forgotten (a gap: `lost` says it happened, and stays set until reset).
// 167-Diag's RAM PED rewrites one byte of each longword it poisoned and
// goes on to the next address (an odd step, so the next poisoned long
// crosses a longword), leaving up to three bytes bad behind it for ever, as
// the real DRAM would; it never looks at them again, and what it needs is
// that the longwords of the CURRENT address are kept.
//
// THE PORT IS ONE LONGWORD AT A TIME, as the memory is: `be[j]` selects the
// byte at offset j of longword `lw`. An access that crosses a longword is
// two accesses to this module.
//
// The board's use: the memory is host memory behind the L2 and never shows
// the machine a cached access, so while `any` is set, or WWP is, the
// machine makes all the DRAM a hole (smol68k_config.svh, the parity
// window) and every access comes here first.
//
// SPDX-License-Identifier: GPL-2.0-or-later

`default_nettype none

module mvme167_parmem #(
    parameter int NSLOT = 4,          // longwords holding a byte of wrong parity
    parameter int AW    = 28          // DRAM-relative byte address (256 MB)
) (
    input  var logic          clk,
    input  var logic          rst,

    // the access: the bytes `be` of longword `lw`. `bad` follows it at once.
    input  var logic [AW-1:2] lw,
    input  var logic [3:0]    be,        // bit j: the byte at offset j
    output var logic [3:0]    bad,       // bit j: that byte holds wrong parity (only where be is set)

    // a write, for one clock: the bytes lose their wrong parity, and with
    // `wwp` take it
    input  var logic          wr,
    input  var logic          wwp,

    output var logic          any,       // some byte holds wrong parity
    output var logic          lost       // a bad byte was forgotten for want of a slot
);
    logic [NSLOT-1:0] v;
    logic [AW-1:2]    la [NSLOT];
    logic [3:0]       mk [NSLOT];       // bit j: the byte at offset j is wrong

    logic [NSLOT-1:0] hit;
    always_comb
        for (int e = 0; e < NSLOT; e++) hit[e] = v[e] && la[e] == lw;

    // ---- the read side ------------------------------------------------------
    always_comb begin
        bad = '0;
        for (int e = 0; e < NSLOT; e++)
            if (hit[e]) bad = bad | (mk[e] & be);
    end
    assign any = |v;

    // ---- the write side -------------------------------------------------------
    // the first free slot, for a longword that has none yet
    logic [NSLOT-1:0] pick;
    logic             have_free;
    always_comb begin
        pick = '0;
        have_free = 1'b0;
        for (int e = 0; e < NSLOT; e++)
            if (!v[e] && !have_free) begin pick[e] = 1'b1; have_free = 1'b1; end
    end
    wire put = wwp && (be != 4'd0) && !(|hit);       // a longword to be kept
    // none free: the oldest one's place
    logic [$clog2(NSLOT)-1:0] vp;
    wire  [NSLOT-1:0] dest = have_free ? pick : (NSLOT'(1) << vp);

    always_ff @(posedge clk) begin
        if (rst) begin
            v <= '0;
            lost <= 1'b0;
            vp <= '0;
        end else if (wr) begin
            for (int e = 0; e < NSLOT; e++) begin
                if (hit[e]) begin
                    mk[e] <= (mk[e] & ~be) | (wwp ? be : 4'd0);
                    if (((mk[e] & ~be) | (wwp ? be : 4'd0)) == 4'd0) v[e] <= 1'b0;
                end else if (put && dest[e]) begin
                    v[e] <= 1'b1; la[e] <= lw; mk[e] <= be;
                end
            end
            if (put && !have_free) begin lost <= 1'b1; vp <= vp + 1'b1; end
        end
    end
endmodule

`default_nettype wire
