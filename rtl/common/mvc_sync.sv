// mvc_sync.sv - bring an asynchronous board signal into the core clock
// domain and sample it at the chip's own rate.
//
// Two free-running flops resolve metastability (`now`). A third flop
// follows them only on `tick`, so `rise` and `fall` compare two samples
// one tick apart: a line that bounces between ticks is at most one edge
// per tick, however fast the core clock runs.
//
// While `rst` is high the tick flop follows the line rather than being
// forced to a constant, so releasing reset cannot fabricate an edge on
// a line that idles at the opposite level.
//
// `rise`/`fall` are combinational and true only during a `tick` cycle,
// so a flag register that updates on `tick` sees them on that clock.
//
// SPDX-License-Identifier: GPL-2.0-or-later

`default_nettype none

module mvc_sync (
    input  var logic clk,
    input  var logic rst,
    input  var logic tick,
    input  var logic pin,
    output var logic level,
    output var logic now,
    output var logic rise,
    output var logic fall
);
    logic m1, m2, held;

    always_ff @(posedge clk) begin
        m1 <= pin;
        m2 <= m1;
        if (rst || tick)
            held <= m2;
    end

    assign level = held;
    assign now   = m2;
    assign rise  = !rst && tick && !held &&  m2;
    assign fall  = !rst && tick &&  held && !m2;
endmodule

`default_nettype wire
