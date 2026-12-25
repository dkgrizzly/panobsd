// SPDX-License-Identifier: GPL-3.0-or-later
// Clean-Room Spartan-6 Dual-Bank Lockstep DDR2 PHY (2 x MT47H32M16, 32-bit @ 100 MHz DDR / 200 MT/s)
// Drives Bank 3 (DDR2A: DQ[15:0]) and Bank 1 (DDR2B: DQ[31:16]) using ODDR2/IDDR2/IODELAY2 IOB
// primitives. All DQ IOBs share clk_100 (C0/C1) to satisfy Spartan-6 IOI clocking rules; CK and
// write DQS use clk_100_90 (+2.5 ns) via a negedge clk_100 pre-stage (7.5 ns setup margin).

`timescale 1ns / 1ps

module ddr2_phy_s6 (
    input  wire        clk_100,
    input  wire        clk_100_90,
    input  wire        rst_100_n,

    // Controller Interface (clk_100 domain)
    input  wire        cmd_cke,
    input  wire        cmd_odt,
    input  wire        cmd_ras_n,
    input  wire        cmd_cas_n,
    input  wire        cmd_we_n,
    input  wire [2:0]  cmd_ba,
    input  wire [12:0] cmd_a,

    input  wire        wr_dq_oe,
    input  wire [31:0] wr_dq0,
    input  wire [31:0] wr_dq1,
    input  wire [3:0]  wr_dm0,
    input  wire [3:0]  wr_dm1,

    input  wire        wr_dqs_oe,
    input  wire        wr_dqs_hi,
    input  wire [2:0]  rd_tap,

    output wire [31:0] rd_dq0,
    output wire [31:0] rd_dq1,

    // DDR2A Pads (Bank 3, Lower 16-bit Lane DQ[15:0])
    output wire        ddr2a_ck_p,
    output wire        ddr2a_ck_n,
    output wire        ddr2a_cke,
    output wire        ddr2a_odt,
    output wire        ddr2a_ras_n,
    output wire        ddr2a_cas_n,
    output wire        ddr2a_we_n,
    output wire [2:0]  ddr2a_ba,
    output wire [12:0] ddr2a_a,
    output wire [1:0]  ddr2a_dm,
    inout  wire [15:0] ddr2a_dq,
    inout  wire [1:0]  ddr2a_dqs_p,
    inout  wire [1:0]  ddr2a_dqs_n,

    // DDR2B Pads (Bank 1, Upper 16-bit Lane DQ[31:16])
    output wire        ddr2b_ck_p,
    output wire        ddr2b_ck_n,
    output wire        ddr2b_cke,
    output wire        ddr2b_odt,
    output wire        ddr2b_ras_n,
    output wire        ddr2b_cas_n,
    output wire        ddr2b_we_n,
    output wire [2:0]  ddr2b_ba,
    output wire [12:0] ddr2b_a,
    output wire [1:0]  ddr2b_dm,
    inout  wire [15:0] ddr2b_dq,
    inout  wire [1:0]  ddr2b_dqs_p,
    inout  wire [1:0]  ddr2b_dqs_n
);

    // -------------------------------------------------------------------------
    // Replicated Command / Address Registers (IOB FFs on posedge clk_100)
    // Launched at 0.0 ns -> 2.5 ns setup & 7.5 ns hold around CK rising at 2.5 ns
    // -------------------------------------------------------------------------
    (* IOB = "TRUE", keep = "true" *) reg        a_cke_r   = 1'b0;
    (* IOB = "TRUE", keep = "true" *) reg        a_odt_r   = 1'b0;
    (* IOB = "TRUE", keep = "true" *) reg        a_ras_n_r = 1'b1;
    (* IOB = "TRUE", keep = "true" *) reg        a_cas_n_r = 1'b1;
    (* IOB = "TRUE", keep = "true" *) reg        a_we_n_r  = 1'b1;
    (* IOB = "TRUE", keep = "true" *) reg [2:0]  a_ba_r    = 3'b000;
    (* IOB = "TRUE", keep = "true" *) reg [12:0] a_a_r     = 13'd0;

    (* IOB = "TRUE", keep = "true" *) reg        b_cke_r   = 1'b0;
    (* IOB = "TRUE", keep = "true" *) reg        b_odt_r   = 1'b0;
    (* IOB = "TRUE", keep = "true" *) reg        b_ras_n_r = 1'b1;
    (* IOB = "TRUE", keep = "true" *) reg        b_cas_n_r = 1'b1;
    (* IOB = "TRUE", keep = "true" *) reg        b_we_n_r  = 1'b1;
    (* IOB = "TRUE", keep = "true" *) reg [2:0]  b_ba_r    = 3'b000;
    (* IOB = "TRUE", keep = "true" *) reg [12:0] b_a_r     = 13'd0;

    always @(posedge clk_100) begin
        if (!rst_100_n) begin
            a_cke_r   <= 1'b0; a_odt_r <= 1'b0; a_ras_n_r <= 1'b1;
            a_cas_n_r <= 1'b1; a_we_n_r <= 1'b1; a_ba_r <= 3'b000; a_a_r <= 13'd0;
            b_cke_r   <= 1'b0; b_odt_r <= 1'b0; b_ras_n_r <= 1'b1;
            b_cas_n_r <= 1'b1; b_we_n_r <= 1'b1; b_ba_r <= 3'b000; b_a_r <= 13'd0;
        end else begin
            a_cke_r   <= cmd_cke;   a_odt_r   <= cmd_odt;
            a_ras_n_r <= cmd_ras_n; a_cas_n_r <= cmd_cas_n; a_we_n_r <= cmd_we_n;
            a_ba_r    <= cmd_ba;    a_a_r     <= cmd_a;
            b_cke_r   <= cmd_cke;   b_odt_r   <= cmd_odt;
            b_ras_n_r <= cmd_ras_n; b_cas_n_r <= cmd_cas_n; b_we_n_r <= cmd_we_n;
            b_ba_r    <= cmd_ba;    b_a_r     <= cmd_a;
        end
    end

    assign ddr2a_cke   = a_cke_r;   assign ddr2a_odt   = a_odt_r;
    assign ddr2a_ras_n = a_ras_n_r; assign ddr2a_cas_n = a_cas_n_r;
    assign ddr2a_we_n  = a_we_n_r;  assign ddr2a_ba    = a_ba_r;
    assign ddr2a_a     = a_a_r;

    assign ddr2b_cke   = b_cke_r;   assign ddr2b_odt   = b_odt_r;
    assign ddr2b_ras_n = b_ras_n_r; assign ddr2b_cas_n = b_cas_n_r;
    assign ddr2b_we_n  = b_we_n_r;  assign ddr2b_ba    = b_ba_r;
    assign ddr2b_a     = b_a_r;

    // -------------------------------------------------------------------------
    // Write DQS Pre-Stage (negedge clk_100 -> clk_100_90 ODDR2, 7.5 ns setup)
    // -------------------------------------------------------------------------
    (* keep = "true" *) reg [3:0] dqs_o_n100 = 4'b0000;
    (* keep = "true" *) reg [3:0] dqs_t_n100 = 4'b1111;

    always @(negedge clk_100) begin
        if (!rst_100_n) begin
            dqs_o_n100 <= 4'b0000;
            dqs_t_n100 <= 4'b1111;
        end else begin
            dqs_o_n100 <= {4{wr_dqs_hi}};
            dqs_t_n100 <= {4{~wr_dqs_oe}};
        end
    end

    // -------------------------------------------------------------------------
    // Differential CK, DQS, DM, and Bidirectional DQ Pads
    // -------------------------------------------------------------------------
    wire [31:0] dq_i;
    wire [31:0] dq_q0;
    wire [31:0] dq_q1;

`ifdef SIMULATION
    /* verilator lint_off MULTIDRIVEN */
    reg [31:0] dq_o_sim    = 32'd0;
    reg [3:0]  dm_o_sim    = 4'b1111;
    /* verilator lint_on MULTIDRIVEN */
    reg        dq_t_sim    = 1'b1;
    reg [31:0] wr_dq1_hold = 32'd0;
    reg [3:0]  wr_dm1_hold = 4'b1111;

    always @(posedge clk_100) begin
        if (!rst_100_n) begin
            dq_o_sim    <= 32'd0;
            dm_o_sim    <= 4'b1111;
            dq_t_sim    <= 1'b1;
            wr_dq1_hold <= 32'd0;
            wr_dm1_hold <= 4'b1111;
        end else begin
            dq_o_sim    <= wr_dq0;
            dm_o_sim    <= wr_dm0;
            dq_t_sim    <= ~wr_dq_oe;
            wr_dq1_hold <= wr_dq1;
            wr_dm1_hold <= wr_dm1;
        end
    end

    always @(negedge clk_100) begin
        if (!rst_100_n) begin
            dq_o_sim <= 32'd0;
            dm_o_sim <= 4'b1111;
        end else begin
            dq_o_sim <= wr_dq1_hold;
            dm_o_sim <= wr_dm1_hold;
        end
    end

`ifdef VERILATOR
    // Simulation harnesses drive clk_100/clk_50 only (no clk_100_90 phase clock).
    // Model CK inverted from clk_100 so posedge ck_p aligns to negedge clk_100,
    // matching Icarus cycle-for-cycle with rd_tap=4.
    assign ddr2a_ck_p = ~clk_100;
    assign ddr2a_ck_n =  clk_100;
    assign ddr2b_ck_p = ~clk_100;
    assign ddr2b_ck_n =  clk_100;

    genvar gd;
    generate
        for (gd = 0; gd < 2; gd = gd + 1) begin : gen_sim_dqs
            assign ddr2a_dqs_p[gd] = dqs_t_n100[gd]     ? 1'bz :  (dqs_o_n100[gd]     & ~clk_100);
            assign ddr2a_dqs_n[gd] = dqs_t_n100[gd]     ? 1'bz : ~(dqs_o_n100[gd]     & ~clk_100);
            assign ddr2b_dqs_p[gd] = dqs_t_n100[gd + 2] ? 1'bz :  (dqs_o_n100[gd + 2] & ~clk_100);
            assign ddr2b_dqs_n[gd] = dqs_t_n100[gd + 2] ? 1'bz : ~(dqs_o_n100[gd + 2] & ~clk_100);
        end
    endgenerate
`else
    // Icarus models real +90 deg clk_100_90 CK & DQS ODDR2 (DDR_ALIGNMENT="C0")
    assign ddr2a_ck_p =  clk_100_90;
    assign ddr2a_ck_n = ~clk_100_90;
    assign ddr2b_ck_p =  clk_100_90;
    assign ddr2b_ck_n = ~clk_100_90;

    reg [3:0] dqs_o_sim = 4'b0000;
    reg [3:0] dqs_t_sim = 4'b1111;

    always @(posedge clk_100_90) begin
        if (!rst_100_n) begin
            dqs_o_sim <= 4'b0000;
            dqs_t_sim <= 4'b1111;
        end else begin
            dqs_o_sim <= dqs_o_n100;
            dqs_t_sim <= dqs_t_n100;
        end
    end

    always @(negedge clk_100_90) begin
        dqs_o_sim <= 4'b0000;
    end

    genvar gd;
    generate
        for (gd = 0; gd < 2; gd = gd + 1) begin : gen_sim_dqs
            assign ddr2a_dqs_p[gd] = dqs_t_sim[gd]     ? 1'bz :  dqs_o_sim[gd];
            assign ddr2a_dqs_n[gd] = dqs_t_sim[gd]     ? 1'bz : ~dqs_o_sim[gd];
            assign ddr2b_dqs_p[gd] = dqs_t_sim[gd + 2] ? 1'bz :  dqs_o_sim[gd + 2];
            assign ddr2b_dqs_n[gd] = dqs_t_sim[gd + 2] ? 1'bz : ~dqs_o_sim[gd + 2];
        end
    endgenerate
`endif

    assign ddr2a_dm = dm_o_sim[1:0];
    assign ddr2b_dm = dm_o_sim[3:2];

    genvar gq;
    generate
        for (gq = 0; gq < 16; gq = gq + 1) begin : gen_sim_dq
            assign ddr2a_dq[gq] = dq_t_sim ? 1'bz : dq_o_sim[gq];
            assign ddr2b_dq[gq] = dq_t_sim ? 1'bz : dq_o_sim[gq + 16];
        end
    endgenerate

    assign dq_i = {ddr2b_dq, ddr2a_dq};

    // IDDR2 (DDR_ALIGNMENT="C0") behavioral model: at posedge C0,
    // Q0 = sample from posedge C0 (later), Q1 = sample from preceding negedge C0 (earlier)
    reg [31:0] dq_q0_sim     = 32'd0;
    reg [31:0] dq_q1_int_sim = 32'd0;
    reg [31:0] dq_q1_sim     = 32'd0;

    always @(posedge clk_100) begin
        dq_q0_sim <= dq_i;
        dq_q1_sim <= dq_q1_int_sim;
    end

    always @(negedge clk_100) begin
        dq_q1_int_sim <= dq_i;
    end

    assign dq_q0 = dq_q0_sim;
    assign dq_q1 = dq_q1_sim;
`else
    // Differential 100 MHz DDR2 CK on both Bank 3 and Bank 1 (+90 deg phase)
    wire ck_a_q, ck_b_q;
    ODDR2 #(.DDR_ALIGNMENT("C0"), .INIT(1'b0), .SRTYPE("ASYNC")) u_oddr_cka (
        .Q(ck_a_q), .C0(clk_100_90), .C1(~clk_100_90), .CE(1'b1),
        .D0(1'b1), .D1(1'b0), .R(1'b0), .S(1'b0)
    );
    ODDR2 #(.DDR_ALIGNMENT("C0"), .INIT(1'b0), .SRTYPE("ASYNC")) u_oddr_ckb (
        .Q(ck_b_q), .C0(clk_100_90), .C1(~clk_100_90), .CE(1'b1),
        .D0(1'b1), .D1(1'b0), .R(1'b0), .S(1'b0)
    );
    OBUFDS #(.IOSTANDARD("DIFF_SSTL18_II")) u_obufds_cka (
        .I(ck_a_q), .O(ddr2a_ck_p), .OB(ddr2a_ck_n)
    );
    OBUFDS #(.IOSTANDARD("DIFF_SSTL18_II")) u_obufds_ckb (
        .I(ck_b_q), .O(ddr2b_ck_p), .OB(ddr2b_ck_n)
    );

    wire [3:0] dm_pad;
    assign ddr2a_dm = dm_pad[1:0];
    assign ddr2b_dm = dm_pad[3:2];

    genvar b;
    generate
        for (b = 0; b < 4; b = b + 1) begin : gen_byte_pads
            wire dqs_o_q, dqs_t_q, dqs_i_unused;
            ODDR2 #(.DDR_ALIGNMENT("C0"), .INIT(1'b0), .SRTYPE("ASYNC")) u_dqs_o_oddr (
                .Q(dqs_o_q), .C0(clk_100_90), .C1(~clk_100_90), .CE(1'b1),
                .D0(dqs_o_n100[b]), .D1(1'b0), .R(1'b0), .S(1'b0)
            );
            ODDR2 #(.DDR_ALIGNMENT("C0"), .INIT(1'b1), .SRTYPE("ASYNC")) u_dqs_t_oddr (
                .Q(dqs_t_q), .C0(clk_100_90), .C1(~clk_100_90), .CE(1'b1),
                .D0(dqs_t_n100[b]), .D1(dqs_t_n100[b]), .R(1'b0), .S(1'b0)
            );
            if (b < 2) begin : gen_dqs_a
                IOBUFDS #(.IOSTANDARD("DIFF_SSTL18_II")) u_dqs_a (
                    .I(dqs_o_q), .O(dqs_i_unused), .T(dqs_t_q),
                    .IO(ddr2a_dqs_p[b]), .IOB(ddr2a_dqs_n[b])
                );
            end else begin : gen_dqs_b
                IOBUFDS #(.IOSTANDARD("DIFF_SSTL18_II")) u_dqs_b (
                    .I(dqs_o_q), .O(dqs_i_unused), .T(dqs_t_q),
                    .IO(ddr2b_dqs_p[b - 2]), .IOB(ddr2b_dqs_n[b - 2])
                );
            end

            ODDR2 #(.DDR_ALIGNMENT("C0"), .INIT(1'b1), .SRTYPE("ASYNC")) u_dm_oddr (
                .Q(dm_pad[b]), .C0(clk_100), .C1(~clk_100), .CE(1'b1),
                .D0(wr_dm0[b]), .D1(wr_dm1[b]), .R(1'b0), .S(1'b0)
            );
        end
    endgenerate

    wire [31:0] dq_i_dly;
    genvar i;
    generate
        for (i = 0; i < 32; i = i + 1) begin : gen_dq_pads
            wire dq_o_q, dq_t_q;
            ODDR2 #(.DDR_ALIGNMENT("C0"), .INIT(1'b0), .SRTYPE("ASYNC")) u_dq_o_oddr (
                .Q(dq_o_q), .C0(clk_100), .C1(~clk_100), .CE(1'b1),
                .D0(wr_dq0[i]), .D1(wr_dq1[i]), .R(1'b0), .S(1'b0)
            );
            ODDR2 #(.DDR_ALIGNMENT("C0"), .INIT(1'b1), .SRTYPE("ASYNC")) u_dq_t_oddr (
                .Q(dq_t_q), .C0(clk_100), .C1(~clk_100), .CE(1'b1),
                .D0(~wr_dq_oe), .D1(~wr_dq_oe), .R(1'b0), .S(1'b0)
            );
            if (i < 16) begin : gen_dq_a
                IOBUF #(.IOSTANDARD("SSTL18_II")) u_dq_a (
                    .I(dq_o_q), .O(dq_i[i]), .T(dq_t_q), .IO(ddr2a_dq[i])
                );
            end else begin : gen_dq_b
                IOBUF #(.IOSTANDARD("SSTL18_II")) u_dq_b (
                    .I(dq_o_q), .O(dq_i[i]), .T(dq_t_q), .IO(ddr2b_dq[i - 16])
                );
            end
            IODELAY2 #(
                .COUNTER_WRAPAROUND ("STAY_AT_LIMIT"),
                .DATA_RATE          ("DDR"),
                .DELAY_SRC          ("IDATAIN"),
                .IDELAY2_VALUE      (0),
                .IDELAY_MODE        ("NORMAL"),
                .IDELAY_TYPE        ("FIXED"),
                .IDELAY_VALUE       (36),
                .ODELAY_VALUE       (0),
                .SERDES_MODE        ("NONE"),
                .SIM_TAPDELAY_VALUE (55)
            ) u_dq_idelay (
                .BUSY     (),
                .DATAOUT  (dq_i_dly[i]),
                .DATAOUT2 (),
                .DOUT     (),
                .TOUT     (),
                .CAL      (1'b0),
                .CE       (1'b0),
                .CLK      (1'b0),
                .IDATAIN  (dq_i[i]),
                .INC      (1'b0),
                .IOCLK0   (1'b0),
                .IOCLK1   (1'b0),
                .ODATAIN  (1'b0),
                .RST      (1'b0),
                .T        (1'b0)
            );
            IDDR2 #(
                .DDR_ALIGNMENT ("C0"),
                .INIT_Q0       (1'b0),
                .INIT_Q1       (1'b0),
                .SRTYPE        ("ASYNC")
            ) u_dq_iddr (
                .Q0 (dq_q0[i]),
                .Q1 (dq_q1[i]),
                .C0 (clk_100),
                .C1 (~clk_100),
                .CE (1'b1),
                .D  (dq_i_dly[i]),
                .R  (1'b0),
                .S  (1'b0)
            );
        end
    endgenerate
`endif

    // -------------------------------------------------------------------------
    // Read DQ[31:0] 4-Stage Pipeline & Registered 8-Tap Alignment Mux
    // IDDR2 DDR_ALIGNMENT="C0": Q1 is earlier half-cycle, Q0 is later half-cycle.
    // Taps step in 5 ns increments (-10 ns at tap 6 .. +20 ns at tap 0).
    // Nominal rd_tap=4 ({p2_l, p1_e}) aligns cleanly to Icarus #4.5 & Verilator.
    // -------------------------------------------------------------------------
    reg [31:0] p0_e = 32'd0, p0_l = 32'd0;
    reg [31:0] p1_e = 32'd0, p1_l = 32'd0;
    reg [31:0] p2_e = 32'd0, p2_l = 32'd0;
    reg [31:0] p3_e = 32'd0, p3_l = 32'd0;
    reg [31:0] rd_q0_r = 32'd0;
    reg [31:0] rd_q1_r = 32'd0;

    always @(posedge clk_100) begin
        p0_e <= dq_q1; p0_l <= dq_q0;
        p1_e <= p0_e;  p1_l <= p0_l;
        p2_e <= p1_e;  p2_l <= p1_l;
        p3_e <= p2_e;  p3_l <= p2_l;
        case (rd_tap)
            3'd6:    begin rd_q0_r <= p3_l; rd_q1_r <= p2_e; end
            3'd5:    begin rd_q0_r <= p2_e; rd_q1_r <= p2_l; end
            3'd4:    begin rd_q0_r <= p2_l; rd_q1_r <= p1_e; end
            3'd3:    begin rd_q0_r <= p1_e; rd_q1_r <= p1_l; end
            3'd2:    begin rd_q0_r <= p1_l; rd_q1_r <= p0_e; end
            3'd1:    begin rd_q0_r <= p0_e; rd_q1_r <= p0_l; end
            3'd0:    begin rd_q0_r <= p0_l; rd_q1_r <= dq_q1; end
            default: begin rd_q0_r <= p0_l; rd_q1_r <= dq_q1; end
        endcase
    end

    assign rd_dq0 = rd_q0_r;
    assign rd_dq1 = rd_q1_r;

endmodule
