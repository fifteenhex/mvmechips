// mvme167_tick.sv - one 32-bit tick timer of the MVME166/167/187's
// VMEchip2 or PCCchip2 (the two chips' timers are described in the same
// words).
//
// MVME187PG/D3 (May 1994): VMEchip2 pp. 2-12 and 2-57..2-61, PCCchip2
// pp. 3-8..3-9 and 3-16..3-20:
//
//   * "a 32-bit counter, a 32-bit compare register, a 4-bit overflow
//     register, an enable bit, an overflow clear bit, and a
//     clear-on-compare enable bit";
//   * "The counter is readable and writable at any time and when enabled
//     in the free run mode, it increments every 1 us";
//   * clear-on-compare: "it increments every 1 us until the counter value
//     matches the value in the compare register. When a match occurs, the
//     counter is cleared";
//   * "When a match occurs, in either mode, an interrupt is sent to the
//     local bus interrupter and the overflow counter is incremented";
//   * "The overflow counter can be cleared by writing a one to the
//     overflow clear bit".
//
// THE MATCH is taken on the microsecond on which the counter would
// become equal to the compare register, and with COC the counter goes to
// zero on that same microsecond: so with COC the period is exactly
// `compare` microseconds, which is the manual's own formula ("compare
// register value = T (us)"). Whether the hardware shows the compare value
// for one microsecond first (a period of compare + 1) is not said:
// UNVERIFIED (doc/mvme167.md).
//
// A COUNTER THAT ALREADY EQUALS THE COMPARE REGISTER with COC set matches
// too, and is cleared: "the counter is compared to this register. When they
// are equal ... If the clear-on-compare mode is enabled, the counter is also
// cleared" (p. 2-57). Software can put it there -- a compare of 0 at a
// cleared counter -- and 167Bug 2.3's own test (167-Diag PCC2 TMR1C/TMR2C,
// `$FF8486B0`) requires such a counter to read 0 for 32768 reads. Without
// COC the counter passes on, as it would after any match.
//
// `match` is combinational, true on the clock of the microsecond tick on
// which the match happens, so the owner's interrupt flag sees it then.
//
// SPDX-License-Identifier: GPL-2.0-or-later

`default_nettype none

module mvme167_tick (
    input  var logic        clk,
    input  var logic        rst,        // the counter's own reset (P: power-up)
    input  var logic        ctl_rst,    // the control bits' reset
    input  var logic        us,         // one clock per microsecond
    input  var logic [31:0] compare,
    input  var logic        en,
    input  var logic        coc,
    input  var logic        clr_ovf,
    input  var logic        cnt_we,     // the CPU writes the counter
    input  var logic [3:0]  cnt_be,     // which bytes (3 = bits 31..24)
    input  var logic [31:0] cnt_din,
    output var logic [31:0] count,
    output var logic [3:0]  ovf,
    output var logic        match
);
    wire [31:0] nxt = count + 32'd1;
    assign match = en && us && (nxt == compare || (coc && count == compare));

    always_ff @(posedge clk) begin
        if (rst)
            count <= 32'd0;
        else if (cnt_we) begin
            // a CPU write wins over the increment on the same clock
            for (int b = 0; b < 4; b++)
                if (cnt_be[b]) count[b * 8 +: 8] <= cnt_din[b * 8 +: 8];
        end else if (en && us)
            count <= (match && coc) ? 32'd0 : nxt;

        if (ctl_rst || clr_ovf)
            ovf <= 4'd0;
        else if (match)
            ovf <= ovf + 4'd1;
    end
endmodule

`default_nettype wire
