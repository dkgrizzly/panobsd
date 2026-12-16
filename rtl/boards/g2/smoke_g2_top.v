// SPDX-License-Identifier: GPL-3.0-or-later
// PanoVNC Milestone 0 Panologic G2 Smoke Test Top-Level (XC6SLX150 / XC6SLX100)
// Verifies 125 MHz -> 50 MHz PLL_BASE, inferred RAMB16BWER, inferred DSP48A1,
// continuous eth_rst_n=1 for Y13 CLK125, active-low button, and active-high RGB LEDs.

`timescale 1ns / 1ps

module smoke_g2_top #(
    parameter integer BLINK_BIT = 24
) (
    input  wire osc_clk,
    input  wire button,
    output wire eth_rst_n,
    output wire led_green,
    output wire led_blue,
    output wire led_red
);

    // Keep Marvell 88E1119R out of reset so Y13 remains clocked at 125 MHz
    assign eth_rst_n = 1'b1;

    wire clk_50;
    wire pll_locked;

`ifdef SIMULATION
    reg [1:0] sim_cnt = 2'd0;
    reg       sim_clk_50 = 1'b0;
    reg [3:0] sim_lock_cnt = 4'd0;
    always @(posedge osc_clk) begin
        sim_cnt <= sim_cnt + 2'd1;
        if (sim_cnt == 2'd0)
            sim_clk_50 <= ~sim_clk_50;
        if (sim_lock_cnt != 4'hF)
            sim_lock_cnt <= sim_lock_cnt + 4'd1;
    end
    assign clk_50 = sim_clk_50;
    assign pll_locked = (sim_lock_cnt == 4'hF);
`else
    wire osc_ibuf;
    wire pll_fb;
    wire c50_raw;

    IBUFG u_ibufg_osc (.I(osc_clk), .O(osc_ibuf));

    // VCO = 125 MHz * 8 = 1000 MHz -> /20 = 50 MHz
    PLL_BASE #(
        .BANDWIDTH       ("OPTIMIZED"),
        .CLK_FEEDBACK    ("CLKFBOUT"),
        .COMPENSATION    ("INTERNAL"),
        .DIVCLK_DIVIDE   (1),
        .CLKFBOUT_MULT   (8),
        .CLKIN_PERIOD    (8.000),
        .CLKOUT0_DIVIDE  (20),
        .CLKOUT0_PHASE   (0.000),
        .REF_JITTER      (0.010)
    ) u_pll_smoke (
        .CLKFBOUT (pll_fb),
        .CLKOUT0  (c50_raw),
        .CLKOUT1  (),
        .CLKOUT2  (),
        .CLKOUT3  (),
        .CLKOUT4  (),
        .CLKOUT5  (),
        .LOCKED   (pll_locked),
        .RST      (1'b0),
        .CLKFBIN  (pll_fb),
        .CLKIN    (osc_ibuf)
    );

    BUFG u_bufg_clk50 (.I(c50_raw), .O(clk_50));
`endif

    reg [5:0] por_cnt = 6'd0;
    reg       rst_n = 1'b0;
    always @(posedge clk_50) begin
        if (!pll_locked) begin
            por_cnt <= 6'd0;
            rst_n   <= 1'b0;
        end else if (por_cnt != 6'h3F) begin
            por_cnt <= por_cnt + 6'd1;
            rst_n   <= 1'b0;
        end else begin
            rst_n   <= 1'b1;
        end
    end

    (* ram_style = "block" *) reg [17:0] bram [0:1023];
    reg  [9:0]  bram_addr  = 10'd0;
    reg         bram_we    = 1'b0;
    reg  [17:0] bram_wdata = 18'd0;
    reg  [17:0] bram_rdata = 18'd0;

    (* mult_style = "block" *)
    reg signed [17:0] mult_a = 18'sd0;
    reg signed [17:0] mult_b = 18'sd0;
    reg signed [35:0] mult_p = 36'sd0;

    localparam [2:0]
        ST_WRITE     = 3'd0,
        ST_READ_REQ  = 3'd1,
        ST_READ_WAIT = 3'd2,
        ST_MULT_WAIT = 3'd3,
        ST_CHECK     = 3'd4,
        ST_PASS      = 3'd5,
        ST_FAIL      = 3'd6;

    reg [2:0] state = ST_WRITE;
    reg [3:0] idx = 4'd0;
    reg       self_test_pass = 1'b0;
    reg       self_test_fail = 1'b0;

    wire [17:0] pattern_val = {8'h5A, 6'd0, idx} ^ 18'h2468A;
    wire signed [17:0] expected_a = $signed({14'd0, idx}) + 18'sd123;
    wire signed [17:0] expected_b = -18'sd45 + $signed({14'd0, idx});
    wire signed [35:0] expected_p = expected_a * expected_b;

    always @(posedge clk_50) begin
        if (bram_we)
            bram[bram_addr] <= bram_wdata;
        bram_rdata <= bram[bram_addr];
    end

    always @(posedge clk_50) begin
        mult_p <= mult_a * mult_b;
    end

    always @(posedge clk_50) begin
        if (!rst_n) begin
            state          <= ST_WRITE;
            idx            <= 4'd0;
            bram_we        <= 1'b0;
            bram_addr      <= 10'd0;
            bram_wdata     <= 18'd0;
            mult_a         <= 18'sd0;
            mult_b         <= 18'sd0;
            self_test_pass <= 1'b0;
            self_test_fail <= 1'b0;
        end else begin
            bram_we <= 1'b0;
            case (state)
                ST_WRITE: begin
                    bram_addr  <= {6'd0, idx};
                    bram_wdata <= pattern_val;
                    bram_we    <= 1'b1;
                    if (idx == 4'd15) begin
                        idx   <= 4'd0;
                        state <= ST_READ_REQ;
                    end else begin
                        idx <= idx + 4'd1;
                    end
                end
                ST_READ_REQ: begin
                    bram_addr <= {6'd0, idx};
                    mult_a    <= expected_a;
                    mult_b    <= expected_b;
                    state     <= ST_READ_WAIT;
                end
                ST_READ_WAIT: state <= ST_MULT_WAIT;
                ST_MULT_WAIT: state <= ST_CHECK;
                ST_CHECK: begin
                    if ((bram_rdata !== pattern_val) || (mult_p !== expected_p)) begin
                        state          <= ST_FAIL;
                        self_test_fail <= 1'b1;
                    end else if (idx == 4'd15) begin
                        state          <= ST_PASS;
                        self_test_pass <= 1'b1;
                    end else begin
                        idx   <= idx + 4'd1;
                        state <= ST_READ_REQ;
                    end
                end
                ST_PASS: self_test_pass <= 1'b1;
                ST_FAIL: self_test_fail <= 1'b1;
                default: state <= ST_FAIL;
            endcase
        end
    end

    reg [1:0] btn_sync = 2'b11;
    reg [BLINK_BIT:0] heartbeat = {(BLINK_BIT + 1){1'b0}};
    always @(posedge clk_50) begin
        btn_sync <= {btn_sync[0], button};
        if (!rst_n)
            heartbeat <= {(BLINK_BIT + 1){1'b0}};
        else
            heartbeat <= heartbeat + {{BLINK_BIT{1'b0}}, 1'b1};
    end

    // Panologic G2 button is active-LOW and RGB LEDs are active-HIGH
    assign led_green = self_test_pass && heartbeat[BLINK_BIT];
    assign led_blue  = ~btn_sync[1];
    assign led_red   = self_test_fail;

endmodule
