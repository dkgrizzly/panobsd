// SPDX-License-Identifier: GPL-3.0-or-later
// PanoVNC G2 Single-Pipe Chrontel CH7301C 12-bit DDR DVI / Micro-HDMI Transmitter
// IDF=0: Rising clock (D0) carries {G[3:0], B[7:0]}; Falling clock (D1) carries {R[7:0], G[7:4]}.

`timescale 1ns / 1ps

module dvi_ch7301_tx #(
    parameter integer HAS_CLK_N = 1
) (
    input  wire        pix_clk,
    input  wire        pix_clk_90,
    input  wire        rst_n,

    input  wire        hsync_in,
    input  wire        vsync_in,
    input  wire        de_in,
    input  wire [7:0]  r_in,
    input  wire [7:0]  g_in,
    input  wire [7:0]  b_in,

    output wire        dvi_hsync,
    output wire        dvi_vsync,
    output wire        dvi_de,
    output wire        dvi_clk_p,
    output wire        dvi_clk_n,
    output wire [11:0] dvi_data,
    output wire        dvi_reset_n
);

    wire [11:0] ddr_d0 = de_in ? {g_in[3:0], b_in[7:0]} : 12'd0;
    wire [11:0] ddr_d1 = de_in ? {r_in[7:0], g_in[7:4]} : 12'd0;

    assign dvi_reset_n = rst_n;

`ifdef SIMULATION
    reg        hs_q = 1'b0, vs_q = 1'b0, de_q = 1'b0;
    reg [11:0] d0_q = 12'd0, d1_q = 12'd0;

    always @(posedge pix_clk) begin
        hs_q <= hsync_in;
        vs_q <= vsync_in;
        de_q <= de_in;
        d0_q <= ddr_d0;
        d1_q <= ddr_d1;
    end

    assign dvi_hsync = hs_q;
    assign dvi_vsync = vs_q;
    assign dvi_de    = de_q;
    assign dvi_clk_p = pix_clk_90;
    assign dvi_clk_n = HAS_CLK_N ? ~pix_clk_90 : 1'b0;
    assign dvi_data  = pix_clk ? d0_q : d1_q;
`else
    wire        hs_p0, vs_p0, de_p0;
    wire        hs_p, vs_p, de_p;
    wire        hs_p2, vs_p2, de_p2;
    wire [11:0] d0_p0, d1_p0, d0_p, d1_p, d0_q, d1_q;

    (* keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_hs_p0 (.C(pix_clk), .CE(1'b1), .D(hsync_in), .Q(hs_p0), .R(1'b0));
    (* keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_vs_p0 (.C(pix_clk), .CE(1'b1), .D(vsync_in), .Q(vs_p0), .R(1'b0));
    (* keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_de_p0 (.C(pix_clk), .CE(1'b1), .D(de_in),    .Q(de_p0), .R(1'b0));
    (* keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_hs_p  (.C(pix_clk), .CE(1'b1), .D(hs_p0),    .Q(hs_p),  .R(1'b0));
    (* keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_vs_p  (.C(pix_clk), .CE(1'b1), .D(vs_p0),    .Q(vs_p),  .R(1'b0));
    (* keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_de_p  (.C(pix_clk), .CE(1'b1), .D(de_p0),    .Q(de_p),  .R(1'b0));
    (* keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_hs_p2 (.C(pix_clk), .CE(1'b1), .D(hs_p),     .Q(hs_p2), .R(1'b0));
    (* keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_vs_p2 (.C(pix_clk), .CE(1'b1), .D(vs_p),     .Q(vs_p2), .R(1'b0));
    (* keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_de_p2 (.C(pix_clk), .CE(1'b1), .D(de_p),     .Q(de_p2), .R(1'b0));

    (* IOB = "TRUE", keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_hs_fd (
        .C(pix_clk), .CE(1'b1), .D(hs_p2), .Q(dvi_hsync), .R(1'b0)
    );
    (* IOB = "TRUE", keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_vs_fd (
        .C(pix_clk), .CE(1'b1), .D(vs_p2), .Q(dvi_vsync), .R(1'b0)
    );
    (* IOB = "TRUE", keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_de_fd (
        .C(pix_clk), .CE(1'b1), .D(de_p2), .Q(dvi_de), .R(1'b0)
    );

    ODDR2 #(.DDR_ALIGNMENT("C0"), .INIT(1'b0), .SRTYPE("ASYNC")) u_dvi_clkp (
        .Q(dvi_clk_p), .C0(pix_clk_90), .C1(~pix_clk_90), .CE(1'b1), .D0(1'b1), .D1(1'b0), .R(1'b0), .S(1'b0)
    );

    generate
        if (HAS_CLK_N != 0) begin : gen_clkn
            ODDR2 #(.DDR_ALIGNMENT("C0"), .INIT(1'b1), .SRTYPE("ASYNC")) u_dvi_clkn (
                .Q(dvi_clk_n), .C0(pix_clk_90), .C1(~pix_clk_90), .CE(1'b1), .D0(1'b0), .D1(1'b1), .R(1'b0), .S(1'b0)
            );
        end else begin : gen_no_clkn
            assign dvi_clk_n = 1'b0;
        end
    endgenerate

    genvar i;
    generate
        for (i = 0; i < 12; i = i + 1) begin : gen_dvi_ddr
            (* keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_d0_p0 (
                .C(pix_clk), .CE(1'b1), .D(ddr_d0[i]), .Q(d0_p0[i]), .R(1'b0)
            );
            (* keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_d1_p0 (
                .C(pix_clk), .CE(1'b1), .D(ddr_d1[i]), .Q(d1_p0[i]), .R(1'b0)
            );
            (* keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_d0_p (
                .C(pix_clk), .CE(1'b1), .D(d0_p0[i]), .Q(d0_p[i]), .R(1'b0)
            );
            (* keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_d1_p (
                .C(pix_clk), .CE(1'b1), .D(d1_p0[i]), .Q(d1_p[i]), .R(1'b0)
            );
            (* keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_d0_fd (
                .C(pix_clk), .CE(1'b1), .D(d0_p[i]), .Q(d0_q[i]), .R(1'b0)
            );
            (* keep = "true", S = "TRUE" *) FDRE #(.INIT(1'b0)) u_d1_fd (
                .C(pix_clk), .CE(1'b1), .D(d1_p[i]), .Q(d1_q[i]), .R(1'b0)
            );
            ODDR2 #(.DDR_ALIGNMENT("C0"), .INIT(1'b0), .SRTYPE("ASYNC")) u_dvi_d (
                .Q(dvi_data[i]), .C0(pix_clk), .C1(~pix_clk), .CE(1'b1),
                .D0(d0_q[i]), .D1(d1_q[i]), .R(1'b0), .S(1'b0)
            );
        end
    endgenerate
`endif

endmodule
