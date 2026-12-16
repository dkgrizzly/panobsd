// SPDX-License-Identifier: GPL-3.0-or-later
// PanoVNC G2 Dynamic Pixel Clock Generator (DCM_CLKGEN + BUFGMUX)
// Synthesizes 25 MHz .. 148.5 MHz from clk_50 via UG382 PROGEN/PROGDATA/PROGCLK serial M/D interface,
// glitchlessly muxing base clk_25/clk_25_90 (sel_dyn=0) or dynamic CLKFX (sel_dyn=1).

`timescale 1ns / 1ps

module g2_video_clkgen (
    input  wire       clk_50,
    input  wire       rst_n,
    input  wire       clk_25,
    input  wire       clk_25_90,

    input  wire       sel_dyn,     // 0 = fixed 25 MHz 0/90 deg, 1 = dynamic DCM_CLKGEN CLKFX
    input  wire       prog_req,    // 1-cycle pulse in clk_50 domain
    input  wire [7:0] prog_m,      // Multiplier M (>= 2)
    input  wire [7:0] prog_d,      // Divider D (>= 1)
    output reg        prog_busy,
    output wire       locked,

    output wire       pix_clk,
    output wire       pix_clk_90
);

`ifdef SIMULATION
    reg [3:0] sim_wait = 4'd0;
    always @(posedge clk_50 or negedge rst_n) begin
        if (!rst_n) begin
            prog_busy <= 1'b0;
            sim_wait  <= 4'd0;
        end else if (prog_req && !prog_busy) begin
            prog_busy <= 1'b1;
            sim_wait  <= 4'd4;
        end else if (prog_busy) begin
            if (sim_wait == 4'd0)
                prog_busy <= 1'b0;
            else
                sim_wait <= sim_wait - 4'd1;
        end
    end

    assign locked     = rst_n;
    assign pix_clk    = clk_25;
    assign pix_clk_90 = sel_dyn ? clk_25 : clk_25_90;
`else
    reg        progen     = 1'b0;
    reg        progdata   = 1'b0;
    reg        progd_seen = 1'b0;
    reg [15:0] wait_tmo   = 16'd0;
    reg [3:0]  st         = 4'd0;
    reg [3:0]  bit_cnt    = 4'd0;
    reg [9:0]  shreg      = 10'd0;
    reg [7:0]  m_lat      = 8'd2;
    reg [7:0]  d_lat      = 8'd2;
    wire       progd_raw;
    wire       dcm_locked;

    localparam [3:0]
        ST_IDLE    = 4'd0,
        ST_SHIFT_D = 4'd1,
        ST_GAP1    = 4'd2,
        ST_SHIFT_M = 4'd3,
        ST_GAP2    = 4'd4,
        ST_GO      = 4'd5,
        ST_WAIT    = 4'd6;

    wire [7:0] d_enc = (d_lat > 8'd0) ? (d_lat - 8'd1) : 8'd0;
    wire [7:0] m_enc = (m_lat > 8'd1) ? (m_lat - 8'd1) : 8'd1;

    always @(posedge clk_50 or negedge rst_n) begin
        if (!rst_n) begin
            progen     <= 1'b0;
            progdata   <= 1'b0;
            progd_seen <= 1'b0;
            wait_tmo   <= 16'd0;
            prog_busy  <= 1'b0;
            st         <= ST_IDLE;
            bit_cnt    <= 4'd0;
            shreg      <= 10'd0;
            m_lat      <= 8'd2;
            d_lat      <= 8'd2;
        end else begin
            case (st)
                ST_IDLE: begin
                    progen     <= 1'b0;
                    progdata   <= 1'b0;
                    progd_seen <= 1'b0;
                    if (prog_req) begin
                        m_lat     <= prog_m;
                        d_lat     <= prog_d;
                        prog_busy <= 1'b1;
                        // UG382: Load D = {d_enc[7:0], 2'b01} sent LSB first
                        shreg     <= {((prog_d > 8'd0) ? (prog_d - 8'd1) : 8'd0), 2'b01};
                        bit_cnt   <= 4'd9;
                        st        <= ST_SHIFT_D;
                    end
                end

                ST_SHIFT_D: begin
                    progen   <= 1'b1;
                    progdata <= shreg[0];
                    shreg    <= {1'b0, shreg[9:1]};
                    if (bit_cnt == 4'd0)
                        st <= ST_GAP1;
                    else
                        bit_cnt <= bit_cnt - 4'd1;
                end

                ST_GAP1: begin
                    progen   <= 1'b0;
                    progdata <= 1'b0;
                    shreg    <= {m_enc, 2'b11}; // Load M = {m_enc[7:0], 2'b11} LSB first
                    bit_cnt  <= 4'd9;
                    st       <= ST_SHIFT_M;
                end

                ST_SHIFT_M: begin
                    progen   <= 1'b1;
                    progdata <= shreg[0];
                    shreg    <= {1'b0, shreg[9:1]};
                    if (bit_cnt == 4'd0)
                        st <= ST_GAP2;
                    else
                        bit_cnt <= bit_cnt - 4'd1;
                end

                ST_GAP2: begin
                    progen   <= 1'b0;
                    progdata <= 1'b0;
                    st       <= ST_GO;
                end

                ST_GO: begin
                    progen     <= 1'b1;
                    progdata   <= 1'b0;
                    progd_seen <= 1'b0;
                    wait_tmo   <= 16'hFFFF;
                    st         <= ST_WAIT;
                end

                ST_WAIT: begin
                    progen   <= 1'b0;
                    progdata <= 1'b0;
                    if (progd_raw)
                        progd_seen <= 1'b1;
                    if (((progd_seen || progd_raw) && dcm_locked) || (wait_tmo == 16'd0)) begin
                        prog_busy <= 1'b0;
                        st        <= ST_IDLE;
                    end else begin
                        wait_tmo <= wait_tmo - 16'd1;
                    end
                end

                default: st <= ST_IDLE;
            endcase
        end
    end

    wire clkfx_raw;
    DCM_CLKGEN #(
        .CLKFXDV_DIVIDE (2),
        .CLKFX_DIVIDE   (4),
        .CLKFX_MD_MAX   (3.0),
        .CLKFX_MULTIPLY (2),
        .CLKIN_PERIOD   (20.000),
        .SPREAD_SPECTRUM("NONE"),
        .STARTUP_WAIT   ("FALSE")
    ) u_dcm_pix (
        .CLKIN     (clk_50),
        .FREEZEDCM (1'b0),
        .PROGCLK   (clk_50),
        .PROGDATA  (progdata),
        .PROGEN    (progen),
        .RST       (!rst_n),
        .CLKFX     (clkfx_raw),
        .CLKFX180  (),
        .CLKFXDV   (),
        .LOCKED    (dcm_locked),
        .PROGDONE  (progd_raw),
        .STATUS    ()
    );

    wire pix_clk_fx;
    BUFG u_bufg_fx (.I(clkfx_raw), .O(pix_clk_fx));

    reg [4:0] phase_rst_cnt = 5'd31;
    always @(posedge clk_50 or negedge rst_n) begin
        if (!rst_n) begin
            phase_rst_cnt <= 5'd31;
        end else if (prog_req || prog_busy || !dcm_locked) begin
            phase_rst_cnt <= 5'd31;
        end else if (phase_rst_cnt != 5'd0) begin
            phase_rst_cnt <= phase_rst_cnt - 5'd1;
        end
    end
    wire phase_rst = !rst_n || (phase_rst_cnt != 5'd0);
    wire phase_clk0_raw, phase_clk90_raw, phase_locked;

    DCM_SP #(
        .CLKIN_DIVIDE_BY_2     ("FALSE"),
        .CLKIN_PERIOD          (20.0),
        .CLK_FEEDBACK          ("1X"),
        .CLKOUT_PHASE_SHIFT    ("NONE"),
        .DESKEW_ADJUST         ("SYSTEM_SYNCHRONOUS"),
        .DLL_FREQUENCY_MODE    ("LOW"),
        .DUTY_CYCLE_CORRECTION ("TRUE"),
        .PHASE_SHIFT           (0),
        .STARTUP_WAIT          ("FALSE")
    ) u_dcm_phase (
        .CLKIN    (pix_clk_fx),
        .CLKFB    (pix_clk),
        .RST      (phase_rst),
        .PSCLK    (1'b0),
        .PSEN     (1'b0),
        .PSINCDEC (1'b0),
        .DSSEN    (1'b0),
        .CLK0     (phase_clk0_raw),
        .CLK90    (phase_clk90_raw),
        .CLK180   (),
        .CLK270   (),
        .CLK2X    (),
        .CLK2X180 (),
        .CLKDV    (),
        .CLKFX    (),
        .CLKFX180 (),
        .LOCKED   (phase_locked),
        .STATUS   (),
        .PSDONE   ()
    );

    BUFG u_bufg_pix0  (.I(phase_clk0_raw),  .O(pix_clk));
    BUFG u_bufg_pix90 (.I(phase_clk90_raw), .O(pix_clk_90));

    assign locked = dcm_locked && !phase_rst && phase_locked;
`endif

endmodule
