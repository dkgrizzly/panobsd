// SPDX-License-Identifier: GPL-3.0-or-later
// Self-checking testbench for PanoVNC Milestone 0 Panologic G2 smoke_g2_top.

`timescale 1ns / 1ps

module tb_smoke_g2;

    reg  osc_clk = 1'b0;
    reg  button  = 1'b1; // Active-LOW on G2
    wire eth_rst_n;
    wire led_green;
    wire led_blue;
    wire led_red;

    // 125 MHz oscillator (8 ns period)
    always #4 osc_clk = ~osc_clk;

    smoke_g2_top #(
        .BLINK_BIT(5)
    ) dut (
        .osc_clk   (osc_clk),
        .button    (button),
        .eth_rst_n (eth_rst_n),
        .led_green (led_green),
        .led_blue  (led_blue),
        .led_red   (led_red)
    );

    integer i;
    integer saw_green_on  = 0;
    integer saw_green_off = 0;

    initial begin
        if (eth_rst_n !== 1'b1) begin
            $display("FAIL: eth_rst_n must remain HIGH to keep 125 MHz clock active");
            $fatal(1);
        end

        for (i = 0; i < 2400; i = i + 1) begin
            @(posedge osc_clk);
            if (eth_rst_n !== 1'b1) begin
                $display("FAIL: eth_rst_n dropped at cycle %0d", i);
                $fatal(1);
            end
            if (i > 1200) begin
                if (led_red !== 1'b0) begin
                    $display("FAIL: led_red asserted active (1) at cycle %0d", i);
                    $fatal(1);
                end
                if (led_green === 1'b1) saw_green_on  = saw_green_on + 1;
                if (led_green === 1'b0) saw_green_off = saw_green_off + 1;
            end
        end

        if (saw_green_on == 0 || saw_green_off == 0) begin
            $display("FAIL: led_green did not blink (on=%0d off=%0d)", saw_green_on, saw_green_off);
            $fatal(1);
        end

        if (led_blue !== 1'b0) begin
            $display("FAIL: led_blue should be off (0) when active-low button=1");
            $fatal(1);
        end

        button = 1'b0;
        repeat (20) @(posedge osc_clk);
        if (led_blue !== 1'b1) begin
            $display("FAIL: led_blue should turn on (1) when active-low button=0");
            $fatal(1);
        end

        button = 1'b1;
        repeat (20) @(posedge osc_clk);
        if (led_blue !== 1'b0) begin
            $display("FAIL: led_blue should turn off (0) when active-low button=1");
            $fatal(1);
        end

        $display("PASS: tb_smoke_g2 verified PLL/BRAM/DSP self-test, eth_rst_n=1, green blink, and active-low button->blue LED.");
        $finish;
    end

endmodule
