// mvme147_pcc_timer.sv - one of the PCC's two 16-bit tick timers.
//
// MVME147S User's Manual (MVME147S/D3, Apr 2000) pp. 4-4..4-7, and the
// same text in the Installation and Use manual (VME147A/IH1) pp. 4-6..4-10:
//
//   * the counter counts UP once every 6.25 us (`tick`, 160 kHz);
//   * "When the counter reaches $FFFF, it is loaded with this value
//     [the preload] and if interrupts are enabled, an interrupt is
//     generated", so the period is 65536 - preload ticks, which is the
//     manual's own formula n = 65536 - t / 6.25 us;
//   * control bit 0 (Enable) low: "the timer is disabled and the counter
//     is loaded with the preload value";
//   * control bit 1 (EnaCnt) low: "the counter is stopped. The counter
//     value is not changed when the counter is stopped and started";
//   * bits 7..4 are an overflow counter "incremented each time the tick
//     timer rolls over", cleared by writing 1 to bit 2.
//
// `carry` is the roll-over: combinational, true on the tick on which the
// counter goes from $FFFF to the preload, so the interrupt flag and the
// watchdog (which counts timer 1's roll-overs) see it on that clock.
//
// SPDX-License-Identifier: GPL-2.0-or-later

`default_nettype none

module mvme147_pcc_timer (
    input  var logic        clk,
    input  var logic        rst,
    input  var logic        tick,
    input  var logic [15:0] preload,
    input  var logic        enable,
    input  var logic        cnt_en,
    input  var logic        clr_ovf,
    output var logic [15:0] count,
    output var logic [3:0]  ovf,
    output var logic        carry
);
    assign carry = enable && cnt_en && tick && (count == 16'hffff);

    always_ff @(posedge clk) begin
        if (!enable)
            count <= preload;
        else if (cnt_en && tick)
            count <= (count == 16'hffff) ? preload : count + 16'd1;

        // A clear written on the clock of a roll-over wins; the manual
        // does not say which does (doc/pcc.md, unverified).
        if (rst || clr_ovf)
            ovf <= 4'd0;
        else if (carry)
            ovf <= ovf + 4'd1;
    end
endmodule

`default_nettype wire
