// SPDX-License-Identifier: GPL-3.0-or-later
// PanoVNC Unified Display, 2D Blitter & Hardware Cursor Controller (0x1000_6000 - 0x1000_7FFF)
// Supports Head 0 + optional G2 Dual-Head (Head 1), RGB565/XRGB8888, programmable CRTC,
// FillRect/CopyRect 2D Blitter, 64x64 8bpp->ARGB8888 hardware cursor, and DDC/CH7301C I2C.

`timescale 1ns / 1ps

module video_ctrl #(
    parameter integer MEM_ADDR_W       = 25,
    parameter integer DUAL_HEAD        = 0,
    parameter integer WIDE_DMA         = 0,
    parameter integer VID_FIFO_ADDR_W  = 10,
    parameter integer PALETTE_USE_BRAM = 1
) (
    input  wire                  clk,
    input  wire                  rst_n,
    input  wire                  pix0_clk,
    input  wire                  pix1_clk,

    // AHB-Lite Slave (8 KB @ 0x1000_6000 - 0x1000_7FFF)
    input  wire                  hsel,
    input  wire [1:0]            htrans,
    input  wire                  hwrite,
    input  wire [31:0]           haddr,
    input  wire [31:0]           hwdata,
    input  wire                  hready_in,
    output reg  [31:0]           hrdata,
    output wire                  hreadyout,
    output wire                  hresp,

    // Master DMA Interfaces -> ahb_interconnect (VID0 > VID1 > BLIT > DC > IC)
    output wire                  vid0_mem_req,
    output wire                  vid0_mem_we,
    output wire                  vid0_mem_burst,
    output wire [1:0]            vid0_mem_stream,
    output wire [MEM_ADDR_W-1:2] vid0_mem_addr,
    output wire [31:0]           vid0_mem_wdata,
    output wire [3:0]            vid0_mem_wstrb,
    input  wire [31:0]           vid0_mem_rdata,
    input  wire [31:0]           vid0_mem_rdata_hi,
    input  wire                  vid0_mem_rvalid,
    input  wire                  vid0_mem_rvalid_wide,
    input  wire                  vid0_mem_ready,

    output wire                  vid1_mem_req,
    output wire                  vid1_mem_we,
    output wire                  vid1_mem_burst,
    output wire [1:0]            vid1_mem_stream,
    output wire [MEM_ADDR_W-1:2] vid1_mem_addr,
    output wire [31:0]           vid1_mem_wdata,
    output wire [3:0]            vid1_mem_wstrb,
    input  wire [31:0]           vid1_mem_rdata,
    input  wire [31:0]           vid1_mem_rdata_hi,
    input  wire                  vid1_mem_rvalid,
    input  wire                  vid1_mem_rvalid_wide,
    input  wire                  vid1_mem_ready,

    output wire                  blit_mem_req,
    output wire                  blit_mem_we,
    output wire                  blit_mem_burst,
    output wire [1:0]            blit_mem_stream,
    output wire [MEM_ADDR_W-1:2] blit_mem_addr,
    output wire [31:0]           blit_mem_wdata,
    output wire [3:0]            blit_mem_wstrb,
    input  wire [31:0]           blit_mem_rdata,
    input  wire                  blit_mem_rvalid,
    input  wire                  blit_mem_ready,

    output wire                  vga_irq,

    // Pixel Clock Dynamic Control (G1 BUFGMUX select / G2 DCM_CLKGEN PROG)
    output wire                  vid0_clk_sel_ext,
    output reg                   vid0_clk_prog_req,
    output reg  [7:0]            vid0_clk_prog_m,
    output reg  [7:0]            vid0_clk_prog_d,
    input  wire                  vid0_clk_prog_busy,
    input  wire                  vid0_clk_locked,

    output wire                  vid1_clk_sel_ext,
    output reg                   vid1_clk_prog_req,
    output reg  [7:0]            vid1_clk_prog_m,
    output reg  [7:0]            vid1_clk_prog_d,
    input  wire                  vid1_clk_prog_busy,
    input  wire                  vid1_clk_locked,

    // Head 0 Video Output Stream (pix0_clk domain)
    output wire                  vid0_hsync,
    output wire                  vid0_vsync,
    output wire                  vid0_de,
    output wire [7:0]            vid0_r,
    output wire [7:0]            vid0_g,
    output wire [7:0]            vid0_b,

    // Head 1 Video Output Stream (pix1_clk domain, unused when DUAL_HEAD=0)
    output wire                  vid1_hsync,
    output wire                  vid1_vsync,
    output wire                  vid1_de,
    output wire [7:0]            vid1_r,
    output wire [7:0]            vid1_g,
    output wire [7:0]            vid1_b,

    // Display DDC (I2C EDID 0x50) & CH7301C Encoder I2C (0x75 / 0x76)
    inout  wire                  vga_scl,
    inout  wire                  vga_sda,
    inout  wire                  enc_scl,
    inout  wire                  enc_sda
`ifdef VERILATOR
    ,
    input  wire                  sim_vga_scl_i,
    output wire                  sim_vga_scl_oe_n,
    input  wire                  sim_vga_sda_i,
    output wire                  sim_vga_sda_oe_n,
    input  wire                  sim_enc_scl_i,
    output wire                  sim_enc_scl_oe_n,
    input  wire                  sim_enc_sda_i,
    output wire                  sim_enc_sda_oe_n
`endif
);

    assign hreadyout = 1'b1;
    assign hresp     = 1'b0;

    // =========================================================================
    // Open-Drain I2C Pads & 2-FF Synchronizers (DDC + Encoder)
    // =========================================================================
    reg ddc_scl_oe_n = 1'b1;
    reg ddc_sda_oe_n = 1'b1;
    reg enc_scl_oe_n = 1'b1;
    reg enc_sda_oe_n = 1'b1;

    wire ddc_scl_i, ddc_sda_i, enc_scl_i, enc_sda_i;

`ifdef SIMULATION
`ifdef VERILATOR
    assign vga_scl          = 1'b0;
    assign vga_sda          = 1'b0;
    assign enc_scl          = 1'b0;
    assign enc_sda          = 1'b0;
    assign ddc_scl_i        = sim_vga_scl_i;
    assign sim_vga_scl_oe_n = ddc_scl_oe_n;
    assign ddc_sda_i        = sim_vga_sda_i;
    assign sim_vga_sda_oe_n = ddc_sda_oe_n;
    assign enc_scl_i        = sim_enc_scl_i;
    assign sim_enc_scl_oe_n = enc_scl_oe_n;
    assign enc_sda_i        = sim_enc_sda_i;
    assign sim_enc_sda_oe_n = enc_sda_oe_n;
`else
    assign vga_scl   = ddc_scl_oe_n ? 1'bz : 1'b0;
    assign ddc_scl_i = vga_scl;
    assign vga_sda   = ddc_sda_oe_n ? 1'bz : 1'b0;
    assign ddc_sda_i = vga_sda;
    assign enc_scl   = enc_scl_oe_n ? 1'bz : 1'b0;
    assign enc_scl_i = enc_scl;
    assign enc_sda   = enc_sda_oe_n ? 1'bz : 1'b0;
    assign enc_sda_i = enc_sda;
`endif
`else
    IOBUF u_iobuf_vga_scl (.I(1'b0), .O(ddc_scl_i), .T(ddc_scl_oe_n), .IO(vga_scl));
    IOBUF u_iobuf_vga_sda (.I(1'b0), .O(ddc_sda_i), .T(ddc_sda_oe_n), .IO(vga_sda));
    generate
        if (DUAL_HEAD != 0) begin : gen_enc_iobuf
            IOBUF u_iobuf_enc_scl (.I(1'b0), .O(enc_scl_i), .T(enc_scl_oe_n), .IO(enc_scl));
            IOBUF u_iobuf_enc_sda (.I(1'b0), .O(enc_sda_i), .T(enc_sda_oe_n), .IO(enc_sda));
        end else begin : gen_no_enc_iobuf
            assign enc_scl_i = 1'b1;
            assign enc_sda_i = 1'b1;
        end
    endgenerate
`endif

    (* ASYNC_REG = "TRUE" *) reg [1:0] ddc_scl_sync = 2'b11;
    (* ASYNC_REG = "TRUE" *) reg [1:0] ddc_sda_sync = 2'b11;
    (* ASYNC_REG = "TRUE" *) reg [1:0] enc_scl_sync = 2'b11;
    (* ASYNC_REG = "TRUE" *) reg [1:0] enc_sda_sync = 2'b11;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            ddc_scl_sync <= 2'b11; ddc_sda_sync <= 2'b11;
            enc_scl_sync <= 2'b11; enc_sda_sync <= 2'b11;
        end else begin
            ddc_scl_sync <= {ddc_scl_sync[0], ddc_scl_i};
            ddc_sda_sync <= {ddc_sda_sync[0], ddc_sda_i};
            enc_scl_sync <= {enc_scl_sync[0], enc_scl_i};
            enc_sda_sync <= {enc_sda_sync[0], enc_sda_i};
        end
    end

    // =========================================================================
    // Registers: Head 0, Head 1, Blitter, Cursor & Distributed 256x32 Palette
    // =========================================================================
    // Head 0 Config (defaults: 640x480@60)
    reg [9:0]            h0_ctrl      = 10'd0;
    reg [MEM_ADDR_W-1:0] h0_fb_base   = {MEM_ADDR_W{1'b0}};
    reg [15:0]           h0_fb_pitch  = 16'd1280;
    reg [11:0]           h0_h_act     = 12'd640, h0_h_ss = 12'd656, h0_h_se = 12'd752, h0_h_tot = 12'd800;
    reg [11:0]           h0_v_act     = 12'd480, h0_v_ss = 12'd490, h0_v_se = 12'd492, h0_v_tot = 12'd525;
    reg [11:0]           h0_org_x     = 12'd0,   h0_org_y = 12'd0;
    reg                  h0_irq_vbl   = 1'b0,    h0_overrun = 1'b0;
    reg                  irq_blit     = 1'b0;

    // Head 1 Config (used when DUAL_HEAD != 0; bit 8 = MIRROR_H0 suppresses Head 1 DMA)
    reg [9:0]            h1_ctrl      = 10'd0;
    reg [MEM_ADDR_W-1:0] h1_fb_base   = {MEM_ADDR_W{1'b0}};
    reg [15:0]           h1_fb_pitch  = 16'd1280;
    reg [11:0]           h1_h_act     = 12'd640, h1_h_ss = 12'd656, h1_h_se = 12'd752, h1_h_tot = 12'd800;
    reg [11:0]           h1_v_act     = 12'd480, h1_v_ss = 12'd490, h1_v_se = 12'd492, h1_v_tot = 12'd525;
    reg [11:0]           h1_org_x     = 12'd0,   h1_org_y = 12'd0;
    reg                  h1_irq_vbl   = 1'b0,    h1_overrun = 1'b0;

    // Blitter Registers
    reg                  blit_go_pulse = 1'b0;
    reg [1:0]            blit_op       = 2'd0;
    reg                  blit_fmt      = 1'b0;
    reg                  blit_fmt8     = 1'b0;
    reg [MEM_ADDR_W-1:0] blit_dst_base = {MEM_ADDR_W{1'b0}};
    reg [MEM_ADDR_W-1:0] blit_src_base = {MEM_ADDR_W{1'b0}};
    reg [15:0]           blit_pitch    = 16'd1280;
    reg [11:0]           blit_src_x    = 12'd0, blit_src_y = 12'd0;
    reg [11:0]           blit_dst_x    = 12'd0, blit_dst_y = 12'd0;
    reg [11:0]           blit_w        = 12'd0, blit_h     = 12'd0;
    reg [31:0]           blit_color    = 32'd0;

    // Cursor Registers
    reg                  cur_en        = 1'b0;
    reg [15:0]           cur_x         = 16'd0;
    reg [15:0]           cur_y         = 16'd0;
    reg [5:0]            cur_hot_x     = 6'd0;
    reg [5:0]            cur_hot_y     = 6'd0;

    assign vid0_clk_sel_ext = h0_ctrl[4];
    assign vid1_clk_sel_ext = h1_ctrl[4];

    // =========================================================================
    // Submodules: Head 0 Scanout, Optional Head 1 Scanout, 2D Blitter
    // =========================================================================
    // Synchronous 1-cycle Cursor Palette (BRAM when DUAL_HEAD or PALETTE_USE_BRAM != 0;
    // distributed LUT-RAM fallback only when PALETTE_USE_BRAM == 0).
    wire [7:0]  h0_pal_idx_pix, h1_pal_idx_pix;
    wire [31:0] h0_pal_data_pix;
    wire [31:0] h1_pal_data_pix;
    wire [7:0]  h0_fb_pal_idx_pix, h1_fb_pal_idx_pix;
    wire [23:0] h0_fb_pal_data_pix;
    wire [23:0] h1_fb_pal_data_pix;

    generate
        if (DUAL_HEAD != 0 || PALETTE_USE_BRAM != 0) begin : gen_pal0_blk
            (* ram_style = "block" *) reg [31:0] cur_pal0 [0:255];
`ifdef SIMULATION
            integer p_idx;
            initial begin
                for (p_idx = 0; p_idx < 256; p_idx = p_idx + 1)
                    cur_pal0[p_idx] = 32'h0000_0000;
                cur_pal0[1] = 32'hFFFF_FFFF;
                cur_pal0[2] = 32'hFF00_0000;
            end
`endif
            reg [31:0] h0_pal_data_q = 32'd0;
            always @(posedge clk) begin
                if (dph_act && dph_wr && !dph_addr[12] && (dph_addr[11:10] == 2'b01))
                    cur_pal0[dph_addr[9:2]] <= hwdata;
            end
            always @(posedge pix0_clk) begin
                h0_pal_data_q <= cur_pal0[h0_pal_idx_pix];
            end
            assign h0_pal_data_pix = h0_pal_data_q;
        end else begin : gen_pal0_dist
            (* ram_style = "distributed" *) reg [31:0] cur_pal0 [0:255];
`ifdef SIMULATION
            integer p_idx;
            initial begin
                for (p_idx = 0; p_idx < 256; p_idx = p_idx + 1)
                    cur_pal0[p_idx] = 32'h0000_0000;
                cur_pal0[1] = 32'hFFFF_FFFF;
                cur_pal0[2] = 32'hFF00_0000;
            end
`endif
            reg [31:0] h0_pal_data_q = 32'd0;
            always @(posedge clk) begin
                if (dph_act && dph_wr && !dph_addr[12] && (dph_addr[11:10] == 2'b01))
                    cur_pal0[dph_addr[9:2]] <= hwdata;
            end
            always @(posedge pix0_clk) begin
                h0_pal_data_q <= cur_pal0[h0_pal_idx_pix];
            end
            assign h0_pal_data_pix = h0_pal_data_q;
        end
    endgenerate

    // Synchronous 256x24 Framebuffer Palette CLUT (0x800..0xBFF -> 0x00RRGGBB)
    generate
        if (DUAL_HEAD != 0 || PALETTE_USE_BRAM != 0) begin : gen_fbpal0_blk
            (* ram_style = "block" *) reg [23:0] fb_pal0 [0:255];
`ifdef SIMULATION
            integer fp0_idx;
            initial begin
                for (fp0_idx = 0; fp0_idx < 256; fp0_idx = fp0_idx + 1)
                    fb_pal0[fp0_idx] = {3{fp0_idx[7:0]}};
            end
`endif
            reg [23:0] h0_fb_pal_data_q = 24'd0;
            always @(posedge clk) begin
                if (dph_act && dph_wr && !dph_addr[12] && (dph_addr[11:10] == 2'b10))
                    fb_pal0[dph_addr[9:2]] <= hwdata[23:0];
            end
            always @(posedge pix0_clk) begin
                h0_fb_pal_data_q <= fb_pal0[h0_fb_pal_idx_pix];
            end
            assign h0_fb_pal_data_pix = h0_fb_pal_data_q;
        end else begin : gen_fbpal0_dist
            (* ram_style = "distributed" *) reg [23:0] fb_pal0 [0:255];
`ifdef SIMULATION
            integer fp0_idx;
            initial begin
                for (fp0_idx = 0; fp0_idx < 256; fp0_idx = fp0_idx + 1)
                    fb_pal0[fp0_idx] = {3{fp0_idx[7:0]}};
            end
`endif
            reg [23:0] h0_fb_pal_data_q = 24'd0;
            always @(posedge clk) begin
                if (dph_act && dph_wr && !dph_addr[12] && (dph_addr[11:10] == 2'b10))
                    fb_pal0[dph_addr[9:2]] <= hwdata[23:0];
            end
            always @(posedge pix0_clk) begin
                h0_fb_pal_data_q <= fb_pal0[h0_fb_pal_idx_pix];
            end
            assign h0_fb_pal_data_pix = h0_fb_pal_data_q;
        end
    endgenerate

    wire        h0_in_vbl, h0_vbl_pulse, h0_ov_pulse, h0_dma_urgent;
    wire [7:0]  h0_frame_cnt;
    wire        h1_in_vbl, h1_vbl_pulse, h1_ov_pulse, h1_dma_urgent;
    wire [7:0]  h1_frame_cnt;

    wire        blit_busy, blit_done;

    reg         cur_wr_en_q   = 1'b0;
    reg  [9:0]  cur_wr_addr_q = 10'd0;
    reg  [31:0] cur_wr_data_q = 32'd0;

    video_scanout #(
        .MEM_ADDR_W  (MEM_ADDR_W),
        .WIDE_DMA    (WIDE_DMA),
        .FIFO_ADDR_W (VID_FIFO_ADDR_W)
    ) u_scanout0 (
        .clk              (clk),
        .rst_n            (rst_n),
        .pix_clk          (pix0_clk),
        .cfg_en           (h0_ctrl[0]),
        .cfg_blank        (h0_ctrl[1]),
        .cfg_test_pat     (h0_ctrl[2]),
        .cfg_fmt_rgb888   (h0_ctrl[5]),
        .cfg_fmt_pal8     (h0_ctrl[9]),
        .cfg_fb_base      (h0_fb_base),
        .cfg_fb_pitch     (h0_fb_pitch),
        .cfg_origin_x     (h0_org_x),
        .cfg_origin_y     (h0_org_y),
        .h_active         (h0_h_act),
        .h_sync_start     (h0_h_ss),
        .h_sync_end       (h0_h_se),
        .h_total          (h0_h_tot),
        .v_active         (h0_v_act),
        .v_sync_start     (h0_v_ss),
        .v_sync_end       (h0_v_se),
        .v_total          (h0_v_tot),
        .hsync_pol        (h0_ctrl[6]),
        .vsync_pol        (h0_ctrl[7]),
        .cur_en           (cur_en),
        .cur_x            (cur_x),
        .cur_y            (cur_y),
        .cur_hot_x        (cur_hot_x),
        .cur_hot_y        (cur_hot_y),
        .cur_wr_en        (cur_wr_en_q),
        .cur_wr_addr      (cur_wr_addr_q),
        .cur_wr_data      (cur_wr_data_q),
        .cur_pal_idx_pix  (h0_pal_idx_pix),
        .cur_pal_data_pix (h0_pal_data_pix),
        .fb_pal_idx_pix   (h0_fb_pal_idx_pix),
        .fb_pal_data_pix  (h0_fb_pal_data_pix),
        .in_vblank        (h0_in_vbl),
        .vblank_pulse     (h0_vbl_pulse),
        .overrun_pulse    (h0_ov_pulse),
        .frame_cnt        (h0_frame_cnt),
        .dma_urgent       (h0_dma_urgent),
        .vid_mem_req      (vid0_mem_req),
        .vid_mem_we       (vid0_mem_we),
        .vid_mem_burst    (vid0_mem_burst),
        .vid_mem_stream   (vid0_mem_stream),
        .vid_mem_addr     (vid0_mem_addr),
        .vid_mem_wdata    (vid0_mem_wdata),
        .vid_mem_wstrb    (vid0_mem_wstrb),
        .vid_mem_rdata    (vid0_mem_rdata),
        .vid_mem_rdata_hi (vid0_mem_rdata_hi),
        .vid_mem_rvalid   (vid0_mem_rvalid),
        .vid_mem_rvalid_wide (vid0_mem_rvalid_wide),
        .vid_mem_ready    (vid0_mem_ready),
        .vid_hsync        (vid0_hsync),
        .vid_vsync        (vid0_vsync),
        .vid_de           (vid0_de),
        .vid_r            (vid0_r),
        .vid_g            (vid0_g),
        .vid_b            (vid0_b)
    );

    generate
        if (DUAL_HEAD != 0) begin : gen_head1
            (* ram_style = "block" *) reg [31:0] cur_pal1 [0:255];
`ifdef SIMULATION
            integer p1_idx;
            initial begin
                for (p1_idx = 0; p1_idx < 256; p1_idx = p1_idx + 1)
                    cur_pal1[p1_idx] = 32'h0000_0000;
                cur_pal1[1] = 32'hFFFF_FFFF;
                cur_pal1[2] = 32'hFF00_0000;
            end
`endif
            reg [31:0] h1_pal_data_q = 32'd0;
            always @(posedge clk) begin
                if (dph_act && dph_wr && !dph_addr[12] && (dph_addr[11:10] == 2'b01))
                    cur_pal1[dph_addr[9:2]] <= hwdata;
            end
            always @(posedge pix1_clk) begin
                h1_pal_data_q <= cur_pal1[h1_pal_idx_pix];
            end
            assign h1_pal_data_pix = h1_pal_data_q;

            (* ram_style = "block" *) reg [23:0] fb_pal1 [0:255];
`ifdef SIMULATION
            integer fp1_idx;
            initial begin
                for (fp1_idx = 0; fp1_idx < 256; fp1_idx = fp1_idx + 1)
                    fb_pal1[fp1_idx] = {3{fp1_idx[7:0]}};
            end
`endif
            reg [23:0] h1_fb_pal_data_q = 24'd0;
            always @(posedge clk) begin
                if (dph_act && dph_wr && !dph_addr[12] && (dph_addr[11:10] == 2'b10))
                    fb_pal1[dph_addr[9:2]] <= hwdata[23:0];
            end
            always @(posedge pix1_clk) begin
                h1_fb_pal_data_q <= fb_pal1[h1_fb_pal_idx_pix];
            end
            assign h1_fb_pal_data_pix = h1_fb_pal_data_q;

            video_scanout #(
                .MEM_ADDR_W  (MEM_ADDR_W),
                .WIDE_DMA    (WIDE_DMA),
                .FIFO_ADDR_W (VID_FIFO_ADDR_W)
            ) u_scanout1 (
                .clk              (clk),
                .rst_n            (rst_n),
                .pix_clk          (pix1_clk),
                .cfg_en           (h1_ctrl[0] && !h1_ctrl[8]),
                .cfg_blank        (h1_ctrl[1]),
                .cfg_test_pat     (h1_ctrl[2]),
                .cfg_fmt_rgb888   (h1_ctrl[5]),
                .cfg_fmt_pal8     (h1_ctrl[9]),
                .cfg_fb_base      (h1_fb_base),
                .cfg_fb_pitch     (h1_fb_pitch),
                .cfg_origin_x     (h1_org_x),
                .cfg_origin_y     (h1_org_y),
                .h_active         (h1_h_act),
                .h_sync_start     (h1_h_ss),
                .h_sync_end       (h1_h_se),
                .h_total          (h1_h_tot),
                .v_active         (h1_v_act),
                .v_sync_start     (h1_v_ss),
                .v_sync_end       (h1_v_se),
                .v_total          (h1_v_tot),
                .hsync_pol        (h1_ctrl[6]),
                .vsync_pol        (h1_ctrl[7]),
                .cur_en           (cur_en),
                .cur_x            (cur_x),
                .cur_y            (cur_y),
                .cur_hot_x        (cur_hot_x),
                .cur_hot_y        (cur_hot_y),
                .cur_wr_en        (cur_wr_en_q),
                .cur_wr_addr      (cur_wr_addr_q),
                .cur_wr_data      (cur_wr_data_q),
                .cur_pal_idx_pix  (h1_pal_idx_pix),
                .cur_pal_data_pix (h1_pal_data_pix),
                .fb_pal_idx_pix   (h1_fb_pal_idx_pix),
                .fb_pal_data_pix  (h1_fb_pal_data_pix),
                .in_vblank        (h1_in_vbl),
                .vblank_pulse     (h1_vbl_pulse),
                .overrun_pulse    (h1_ov_pulse),
                .frame_cnt        (h1_frame_cnt),
                .dma_urgent       (h1_dma_urgent),
                .vid_mem_req      (vid1_mem_req),
                .vid_mem_we       (vid1_mem_we),
                .vid_mem_burst    (vid1_mem_burst),
                .vid_mem_stream   (vid1_mem_stream),
                .vid_mem_addr     (vid1_mem_addr),
                .vid_mem_wdata    (vid1_mem_wdata),
                .vid_mem_wstrb    (vid1_mem_wstrb),
                .vid_mem_rdata    (vid1_mem_rdata),
                .vid_mem_rdata_hi (vid1_mem_rdata_hi),
                .vid_mem_rvalid   (vid1_mem_rvalid),
                .vid_mem_rvalid_wide (vid1_mem_rvalid_wide),
                .vid_mem_ready    (vid1_mem_ready),
                .vid_hsync        (vid1_hsync),
                .vid_vsync        (vid1_vsync),
                .vid_de           (vid1_de),
                .vid_r            (vid1_r),
                .vid_g            (vid1_g),
                .vid_b            (vid1_b)
            );
        end else begin : gen_no_head1
            assign h1_pal_idx_pix     = 8'd0;
            assign h1_pal_data_pix    = 32'd0;
            assign h1_fb_pal_idx_pix  = 8'd0;
            assign h1_fb_pal_data_pix = 24'd0;
            assign h1_in_vbl       = 1'b1;
            assign h1_vbl_pulse   = 1'b0;
            assign h1_ov_pulse    = 1'b0;
            assign h1_frame_cnt   = 8'd0;
            assign h1_dma_urgent  = 1'b0;
            assign vid1_mem_req    = 1'b0;
            assign vid1_mem_we     = 1'b0;
            assign vid1_mem_burst  = 1'b0;
            assign vid1_mem_stream = 2'd0;
            assign vid1_mem_addr  = {(MEM_ADDR_W-2){1'b0}};
            assign vid1_mem_wdata = 32'd0;
            assign vid1_mem_wstrb = 4'b0000;
            assign vid1_hsync     = 1'b0;
            assign vid1_vsync     = 1'b0;
            assign vid1_de        = 1'b0;
            assign vid1_r         = 8'd0;
            assign vid1_g         = 8'd0;
            assign vid1_b         = 8'd0;
        end
    endgenerate

    blitter_2d #(
        .MEM_ADDR_W (MEM_ADDR_W),
        .WIDE_FILL  (WIDE_DMA)
    ) u_blitter (
        .clk             (clk),
        .rst_n           (rst_n),
        .cmd_go          (blit_go_pulse),
        .cmd_op          (blit_op),
        .fmt_rgb888      (blit_fmt),
        .fmt_pal8        (blit_fmt8),
        .dst_base        (blit_dst_base),
        .src_base        (blit_src_base),
        .pitch           (blit_pitch),
        .src_x           (blit_src_x),
        .src_y           (blit_src_y),
        .dst_x           (blit_dst_x),
        .dst_y           (blit_dst_y),
        .width           (blit_w),
        .height          (blit_h),
        .fill_color      (blit_color),
        .pause_req       (h0_dma_urgent || h1_dma_urgent),
        .busy            (blit_busy),
        .done_pulse      (blit_done),
        .blit_mem_req    (blit_mem_req),
        .blit_mem_we     (blit_mem_we),
        .blit_mem_burst  (blit_mem_burst),
        .blit_mem_stream (blit_mem_stream),
        .blit_mem_addr   (blit_mem_addr),
        .blit_mem_wdata  (blit_mem_wdata),
        .blit_mem_wstrb  (blit_mem_wstrb),
        .blit_mem_rdata  (blit_mem_rdata),
        .blit_mem_rvalid (blit_mem_rvalid),
        .blit_mem_ready  (blit_mem_ready)
    );

    assign vga_irq = (h0_ctrl[3] && h0_irq_vbl) ||
                     (h0_ctrl[8] && irq_blit)   ||
                     ((DUAL_HEAD != 0) && h1_ctrl[3] && h1_irq_vbl);

    // =========================================================================
    // AHB-Lite Interface
    // =========================================================================
    reg        dph_act  = 1'b0;
    reg        dph_wr   = 1'b0;
    reg [12:2] dph_addr = 11'd0;

    wire [31:0] zero_hi_pad = 32'd0;
    wire [31:0] h0_base_ext = {{(32-MEM_ADDR_W){1'b0}}, h0_fb_base};
    wire [31:0] h1_base_ext = {{(32-MEM_ADDR_W){1'b0}}, h1_fb_base};
    wire [31:0] bl_dst_ext  = {{(32-MEM_ADDR_W){1'b0}}, blit_dst_base};
    wire [31:0] bl_src_ext  = {{(32-MEM_ADDR_W){1'b0}}, blit_src_base};
    wire        dual_cap_bit = (DUAL_HEAD != 0) ? 1'b1 : 1'b0;

    (* ASYNC_REG = "TRUE" *) reg [1:0] v0_lock_s = 2'b00, v1_lock_s = 2'b00;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            v0_lock_s <= 2'b00;
            v1_lock_s <= 2'b00;
        end else begin
            v0_lock_s <= {v0_lock_s[0], vid0_clk_locked};
            v1_lock_s <= {v1_lock_s[0], vid1_clk_locked};
        end
    end

    always @(*) begin
        hrdata = zero_hi_pad;
        if (!dph_addr[12] && (dph_addr[11:10] == 2'b00)) begin
                case (dph_addr[9:2])
                    // Head 0: 0x000..0x028
                    8'h00: hrdata = {22'd0, h0_ctrl};
                    8'h01: hrdata = {15'd0, dual_cap_bit, h0_frame_cnt, 1'b0,
                                     vid0_clk_prog_busy, v0_lock_s[1],
                                     irq_blit, (blit_busy || blit_go_pulse), h0_in_vbl, h0_overrun, h0_irq_vbl};
                    8'h02: hrdata = h0_base_ext;
                    8'h03: hrdata = {16'd0, h0_fb_pitch};
                    8'h04: hrdata = {20'd0, enc_sda_sync[1], enc_scl_sync[1], ddc_sda_sync[1], ddc_scl_sync[1],
                                     4'd0, enc_sda_oe_n, enc_scl_oe_n, ddc_sda_oe_n, ddc_scl_oe_n};
                    8'h05: hrdata = {4'd0, h0_h_tot, 4'd0, h0_h_act};
                    8'h06: hrdata = {4'd0, h0_h_se,  4'd0, h0_h_ss};
                    8'h07: hrdata = {4'd0, h0_v_tot, 4'd0, h0_v_act};
                    8'h08: hrdata = {4'd0, h0_v_se,  4'd0, h0_v_ss};
                    8'h09: hrdata = {4'd0, h0_org_y, 4'd0, h0_org_x};
                    8'h0A: hrdata = {16'd0, vid0_clk_prog_m, vid0_clk_prog_d};

                    // Head 1: 0x100..0x128
                    8'h40: hrdata = (DUAL_HEAD != 0) ? {22'd0, h1_ctrl} : 32'd0;
                    8'h41: hrdata = (DUAL_HEAD != 0) ? {15'd0, 1'b1, h1_frame_cnt, 1'b0,
                                     vid1_clk_prog_busy, v1_lock_s[1],
                                     1'b0, 1'b0, h1_in_vbl, h1_overrun, h1_irq_vbl} : 32'd0;
                    8'h42: hrdata = (DUAL_HEAD != 0) ? h1_base_ext : 32'd0;
                    8'h43: hrdata = (DUAL_HEAD != 0) ? {16'd0, h1_fb_pitch} : 32'd0;
                    8'h45: hrdata = (DUAL_HEAD != 0) ? {4'd0, h1_h_tot, 4'd0, h1_h_act} : 32'd0;
                    8'h46: hrdata = (DUAL_HEAD != 0) ? {4'd0, h1_h_se,  4'd0, h1_h_ss}  : 32'd0;
                    8'h47: hrdata = (DUAL_HEAD != 0) ? {4'd0, h1_v_tot, 4'd0, h1_v_act} : 32'd0;
                    8'h48: hrdata = (DUAL_HEAD != 0) ? {4'd0, h1_v_se,  4'd0, h1_v_ss}  : 32'd0;
                    8'h49: hrdata = (DUAL_HEAD != 0) ? {4'd0, h1_org_y, 4'd0, h1_org_x} : 32'd0;
                    8'h4A: hrdata = (DUAL_HEAD != 0) ? {16'd0, vid1_clk_prog_m, vid1_clk_prog_d} : 32'd0;

                    // 2D Blitter: 0x200..0x21C
                    8'h80: hrdata = {28'd0, blit_fmt8, blit_fmt, blit_op} | {31'd0, (blit_busy || blit_go_pulse)};
                    8'h81: hrdata = bl_dst_ext;
                    8'h82: hrdata = bl_src_ext;
                    8'h83: hrdata = {16'd0, blit_pitch};
                    8'h84: hrdata = {4'd0, blit_src_y, 4'd0, blit_src_x};
                    8'h85: hrdata = {4'd0, blit_dst_y, 4'd0, blit_dst_x};
                    8'h86: hrdata = {4'd0, blit_h,     4'd0, blit_w};
                    8'h87: hrdata = blit_color;

                    // Hardware Cursor: 0x280..0x288
                    8'hA0: hrdata = {31'd0, cur_en};
                    8'hA1: hrdata = {cur_y, cur_x};
                    8'hA2: hrdata = {10'd0, cur_hot_y, 10'd0, cur_hot_x};
                    default: hrdata = 32'd0;
                endcase
        end
    end

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            dph_act           <= 1'b0;
            dph_wr            <= 1'b0;
            dph_addr          <= 11'd0;
            ddc_scl_oe_n      <= 1'b1;
            ddc_sda_oe_n      <= 1'b1;
            enc_scl_oe_n      <= 1'b1;
            enc_sda_oe_n      <= 1'b1;

            h0_ctrl           <= 10'd0;
            h0_fb_base        <= {MEM_ADDR_W{1'b0}};
            h0_fb_pitch       <= 16'd1280;
            h0_h_act          <= 12'd640; h0_h_ss <= 12'd656; h0_h_se <= 12'd752; h0_h_tot <= 12'd800;
            h0_v_act          <= 12'd480; h0_v_ss <= 12'd490; h0_v_se <= 12'd492; h0_v_tot <= 12'd525;
            h0_org_x          <= 12'd0;   h0_org_y <= 12'd0;
            h0_irq_vbl        <= 1'b0;    h0_overrun <= 1'b0;
            irq_blit          <= 1'b0;

            h1_ctrl           <= 10'd0;
            h1_fb_base        <= {MEM_ADDR_W{1'b0}};
            h1_fb_pitch       <= 16'd1280;
            h1_h_act          <= 12'd640; h1_h_ss <= 12'd656; h1_h_se <= 12'd752; h1_h_tot <= 12'd800;
            h1_v_act          <= 12'd480; h1_v_ss <= 12'd490; h1_v_se <= 12'd492; h1_v_tot <= 12'd525;
            h1_org_x          <= 12'd0;   h1_org_y <= 12'd0;
            h1_irq_vbl        <= 1'b0;    h1_overrun <= 1'b0;

            vid0_clk_prog_req <= 1'b0;
            vid0_clk_prog_m   <= 8'd2;
            vid0_clk_prog_d   <= 8'd2;
            vid1_clk_prog_req <= 1'b0;
            vid1_clk_prog_m   <= 8'd2;
            vid1_clk_prog_d   <= 8'd2;

            blit_go_pulse     <= 1'b0;
            blit_op           <= 2'd0;
            blit_fmt          <= 1'b0;
            blit_fmt8         <= 1'b0;
            blit_dst_base     <= {MEM_ADDR_W{1'b0}};
            blit_src_base     <= {MEM_ADDR_W{1'b0}};
            blit_pitch        <= 16'd1280;
            blit_src_x        <= 12'd0; blit_src_y <= 12'd0;
            blit_dst_x        <= 12'd0; blit_dst_y <= 12'd0;
            blit_w            <= 12'd0; blit_h     <= 12'd0;
            blit_color        <= 32'd0;

            cur_en            <= 1'b0;
            cur_x             <= 16'd0;
            cur_y             <= 16'd0;
            cur_hot_x         <= 6'd0;
            cur_hot_y         <= 6'd0;
            cur_wr_en_q       <= 1'b0;
            cur_wr_addr_q     <= 10'd0;
            cur_wr_data_q     <= 32'd0;
        end else begin
            vid0_clk_prog_req <= 1'b0;
            vid1_clk_prog_req <= 1'b0;
            blit_go_pulse     <= 1'b0;
            cur_wr_en_q       <= 1'b0;

            if (h0_vbl_pulse) h0_irq_vbl <= 1'b1;
            if (h0_ov_pulse)  h0_overrun <= 1'b1;
            if (blit_done)    irq_blit   <= 1'b1;
            if (DUAL_HEAD != 0) begin
                if (h1_vbl_pulse) h1_irq_vbl <= 1'b1;
                if (h1_ov_pulse)  h1_overrun <= 1'b1;
            end

            if (hready_in) begin
                dph_act  <= hsel && htrans[1];
                dph_wr   <= hwrite;
                dph_addr <= haddr[12:2];
            end

            if (dph_act && dph_wr) begin
                if (dph_addr[12]) begin
                    // 0x1000_7000..0x1000_7FFF: Cursor 64x64 8bpp bitmap
                    cur_wr_en_q   <= 1'b1;
                    cur_wr_addr_q <= dph_addr[11:2];
                    cur_wr_data_q <= hwdata;
                end else if (dph_addr[11:10] == 2'b00) begin
                    case (dph_addr[9:2])
                        // Head 0 Registers
                        8'h00: h0_ctrl     <= hwdata[9:0];
                        8'h01: begin
                            if (hwdata[0]) h0_irq_vbl <= 1'b0;
                            if (hwdata[1]) h0_overrun <= 1'b0;
                            if (hwdata[4]) irq_blit   <= 1'b0;
                        end
                        8'h02: h0_fb_base  <= hwdata[MEM_ADDR_W-1:0];
                        8'h03: h0_fb_pitch <= hwdata[15:0];
                        8'h04: begin
                            ddc_scl_oe_n <= hwdata[0];
                            ddc_sda_oe_n <= hwdata[1];
                            enc_scl_oe_n <= hwdata[2];
                            enc_sda_oe_n <= hwdata[3];
                        end
                        8'h05: begin h0_h_act <= hwdata[11:0]; h0_h_tot <= hwdata[27:16]; end
                        8'h06: begin h0_h_ss  <= hwdata[11:0]; h0_h_se  <= hwdata[27:16]; end
                        8'h07: begin h0_v_act <= hwdata[11:0]; h0_v_tot <= hwdata[27:16]; end
                        8'h08: begin h0_v_ss  <= hwdata[11:0]; h0_v_se  <= hwdata[27:16]; end
                        8'h09: begin h0_org_x <= hwdata[11:0]; h0_org_y <= hwdata[27:16]; end
                        8'h0A: begin
                            vid0_clk_prog_d   <= hwdata[7:0];
                            vid0_clk_prog_m   <= hwdata[15:8];
                            vid0_clk_prog_req <= 1'b1;
                        end

                        // Head 1 Registers
                        8'h40: if (DUAL_HEAD != 0) h1_ctrl <= hwdata[9:0];
                        8'h41: if (DUAL_HEAD != 0) begin
                            if (hwdata[0]) h1_irq_vbl <= 1'b0;
                            if (hwdata[1]) h1_overrun <= 1'b0;
                        end
                        8'h42: if (DUAL_HEAD != 0) h1_fb_base  <= hwdata[MEM_ADDR_W-1:0];
                        8'h43: if (DUAL_HEAD != 0) h1_fb_pitch <= hwdata[15:0];
                        8'h45: if (DUAL_HEAD != 0) begin h1_h_act <= hwdata[11:0]; h1_h_tot <= hwdata[27:16]; end
                        8'h46: if (DUAL_HEAD != 0) begin h1_h_ss  <= hwdata[11:0]; h1_h_se  <= hwdata[27:16]; end
                        8'h47: if (DUAL_HEAD != 0) begin h1_v_act <= hwdata[11:0]; h1_v_tot <= hwdata[27:16]; end
                        8'h48: if (DUAL_HEAD != 0) begin h1_v_ss  <= hwdata[11:0]; h1_v_se  <= hwdata[27:16]; end
                        8'h49: if (DUAL_HEAD != 0) begin h1_org_x <= hwdata[11:0]; h1_org_y <= hwdata[27:16]; end
                        8'h4A: if (DUAL_HEAD != 0) begin
                            vid1_clk_prog_d   <= hwdata[7:0];
                            vid1_clk_prog_m   <= hwdata[15:8];
                            vid1_clk_prog_req <= 1'b1;
                        end

                        // Blitter Registers
                        8'h80: begin
                            if (!blit_busy && hwdata[1:0] != 2'd0) begin
                                blit_op       <= hwdata[1:0];
                                blit_fmt      <= hwdata[2];
                                blit_fmt8     <= hwdata[3];
                                blit_go_pulse <= 1'b1;
                            end
                        end
                        8'h81: blit_dst_base <= hwdata[MEM_ADDR_W-1:0];
                        8'h82: blit_src_base <= hwdata[MEM_ADDR_W-1:0];
                        8'h83: blit_pitch    <= hwdata[15:0];
                        8'h84: begin blit_src_x <= hwdata[11:0]; blit_src_y <= hwdata[27:16]; end
                        8'h85: begin blit_dst_x <= hwdata[11:0]; blit_dst_y <= hwdata[27:16]; end
                        8'h86: begin blit_w     <= hwdata[11:0]; blit_h     <= hwdata[27:16]; end
                        8'h87: blit_color    <= hwdata;

                        // Cursor Registers
                        8'hA0: cur_en <= hwdata[0];
                        8'hA1: begin cur_x <= hwdata[15:0]; cur_y <= hwdata[31:16]; end
                        8'hA2: begin cur_hot_x <= hwdata[5:0]; cur_hot_y <= hwdata[21:16]; end
                        default: ;
                    endcase
                end
            end
        end
    end

endmodule
