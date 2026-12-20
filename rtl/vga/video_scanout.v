// SPDX-License-Identifier: GPL-3.0-or-later
// PanoVNC Programmable Display Scanout Engine + 64x64 ARGB Hardware Cursor
// Supports RGB565 (16bpp) and XRGB8888 (32bpp), programmable CRTC timings,
// virtual framebuffer pitch/offset (G2 dual-head ready), and 3-stage pixel pipeline.

`timescale 1ns / 1ps

module video_scanout #(
    parameter integer MEM_ADDR_W  = 25,
    parameter integer WIDE_DMA    = 0,
    parameter integer FIFO_ADDR_W = 10
) (
    input  wire                  clk,         // SoC bus & DRAM DMA clock domain
    input  wire                  rst_n,
    input  wire                  pix_clk,     // Dynamic pixel clock domain

    // Control & Framebuffer Parameters (clk domain)
    input  wire                  cfg_en,
    input  wire                  cfg_blank,
    input  wire                  cfg_test_pat,
    input  wire                  cfg_fmt_rgb888, // 0 = RGB565, 1 = XRGB8888 (overridden by cfg_fmt_pal8)
    input  wire                  cfg_fmt_pal8,   // 1 = 8bpp paletted via CLUT
    input  wire [MEM_ADDR_W-1:0] cfg_fb_base,
    input  wire [15:0]           cfg_fb_pitch,   // Row stride in bytes
    input  wire [11:0]           cfg_origin_x,
    input  wire [11:0]           cfg_origin_y,

    // Programmable CRTC Timings (clk domain, latched cleanly at VBlank)
    input  wire [11:0]           h_active,
    input  wire [11:0]           h_sync_start,
    input  wire [11:0]           h_sync_end,
    input  wire [11:0]           h_total,
    input  wire [11:0]           v_active,
    input  wire [11:0]           v_sync_start,
    input  wire [11:0]           v_sync_end,
    input  wire [11:0]           v_total,
    input  wire                  hsync_pol,      // 0 = active-low, 1 = active-high
    input  wire                  vsync_pol,

    // 64x64 ARGB Cursor Control (clk domain)
    input  wire                  cur_en,
    input  wire [15:0]           cur_x,          // Signed virtual coordinate
    input  wire [15:0]           cur_y,          // Signed virtual coordinate
    input  wire [5:0]            cur_hot_x,
    input  wire [5:0]            cur_hot_y,
    input  wire                  cur_wr_en,      // BRAM bitmap write port (clk)
    input  wire [9:0]            cur_wr_addr,
    input  wire [31:0]           cur_wr_data,
    output wire [7:0]            cur_pal_idx_pix, // Async lookup to shared distributed palette
    input  wire [31:0]           cur_pal_data_pix,
    output wire [7:0]            fb_pal_idx_pix,  // Lookup index to 256x24 framebuffer CLUT
    input  wire [23:0]           fb_pal_data_pix, // 1-cycle synchronous RGB888 from CLUT

    // Status Flags (clk domain)
    output wire                  in_vblank,
    output reg                   vblank_pulse,
    output reg                   overrun_pulse,
    output reg  [7:0]            frame_cnt,
    output reg                   dma_urgent,

    // Master DMA Read Interface (clk domain -> ahb_interconnect)
    output reg                   vid_mem_req,
    output wire                  vid_mem_we,
    output reg                   vid_mem_burst,
    output reg  [1:0]            vid_mem_stream,
    output reg  [MEM_ADDR_W-1:2] vid_mem_addr,
    output wire [31:0]           vid_mem_wdata,
    output wire [3:0]            vid_mem_wstrb,
    input  wire [31:0]           vid_mem_rdata,
    input  wire [31:0]           vid_mem_rdata_hi,
    input  wire                  vid_mem_rvalid,
    input  wire                  vid_mem_rvalid_wide,
    input  wire                  vid_mem_ready,

    // Video Output Stream (pix_clk domain)
    output reg                   vid_hsync,
    output reg                   vid_vsync,
    output reg                   vid_de,
    output reg  [7:0]            vid_r,
    output reg  [7:0]            vid_g,
    output reg  [7:0]            vid_b
);

    localparam integer FIFO_DEPTH = (1 << FIFO_ADDR_W);
    localparam integer PAIR_W     = FIFO_ADDR_W;
    localparam integer LO_W       = 5;
    localparam integer HI_W       = PAIR_W - LO_W;
    localparam [FIFO_ADDR_W:0] FIFO_ZERO_PTR = {(FIFO_ADDR_W+1){1'b0}};
    localparam [FIFO_ADDR_W:0] FIFO_ONE_PTR  = {{FIFO_ADDR_W{1'b0}}, 1'b1};
    localparam [FIFO_ADDR_W:0] FIFO_TWO_PTR  = {{(FIFO_ADDR_W-1){1'b0}}, 2'd2};

    assign vid_mem_we    = 1'b0;
    assign vid_mem_wdata = 32'd0;
    assign vid_mem_wstrb = 4'b0000;

    function [PAIR_W-1:0] gray2bin_pair;
        input [PAIR_W-1:0] g;
        integer idx;
        begin
            gray2bin_pair[PAIR_W-1] = g[PAIR_W-1];
            for (idx = PAIR_W - 2; idx >= 0; idx = idx - 1)
                gray2bin_pair[idx] = gray2bin_pair[idx + 1] ^ g[idx];
        end
    endfunction

    function [HI_W-1:0] gray2bin_hi;
        input [HI_W-1:0] g;
        integer idx;
        begin
            gray2bin_hi[HI_W-1] = g[HI_W-1];
            for (idx = HI_W - 2; idx >= 0; idx = idx - 1)
                gray2bin_hi[idx] = gray2bin_hi[idx + 1] ^ g[idx];
        end
    endfunction

    // =========================================================================
    // Reset & Control Synchronizers into pix_clk
    // =========================================================================
    (* ASYNC_REG = "TRUE" *) reg rst_p_s0 = 1'b0;
    (* ASYNC_REG = "TRUE", max_fanout = "128" *) reg rst_p_s1 = 1'b0;
    (* ASYNC_REG = "TRUE" *) reg en_p_s0  = 1'b0, en_p_s1  = 1'b0;
    (* KEEP = "TRUE" *)      reg en_p_q   = 1'b0;
    always @(posedge pix_clk or negedge rst_n) begin
        if (!rst_n) begin
            rst_p_s0 <= 1'b0; rst_p_s1 <= 1'b0;
            en_p_s0  <= 1'b0; en_p_s1  <= 1'b0;
            en_p_q   <= 1'b0;
        end else begin
            rst_p_s0 <= 1'b1;   rst_p_s1 <= rst_p_s0;
            en_p_s0  <= cfg_en; en_p_s1  <= en_p_s0;
            en_p_q   <= rst_p_s1 ? en_p_s1 : 1'b0;
        end
    end
    wire pix_rst_n = rst_p_s1;

    // Glitch-free cursor + config CDC strobe generated in clk domain
    reg [55:0] cur_snap_clk = 56'd0;
    reg        cur_tog_clk  = 1'b0;
    wire [44:0] cur_cur_pack = {cur_en, cur_hot_y, cur_hot_x, cur_y, cur_x};
    reg [44:0] cur_last_pack = 45'd0;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            cur_snap_clk  <= 56'd0;
            cur_last_pack <= 45'd0;
            cur_tog_clk   <= 1'b0;
        end else if (cur_cur_pack != cur_last_pack) begin
            cur_last_pack <= cur_cur_pack;
            cur_snap_clk  <= {11'd0, cur_cur_pack};
            cur_tog_clk   <= ~cur_tog_clk;
        end
    end

    (* ASYNC_REG = "TRUE" *) reg cur_tog_s0 = 1'b0, cur_tog_s1 = 1'b0, cur_tog_prev = 1'b0;
    reg        pix_cur_en    = 1'b0;
    reg [5:0]  pix_cur_hot_x = 6'd0;
    reg [5:0]  pix_cur_hot_y = 6'd0;
    reg [15:0] pix_cur_x     = 16'd0;
    reg [15:0] pix_cur_y     = 16'd0;

    always @(posedge pix_clk or negedge pix_rst_n) begin
        if (!pix_rst_n) begin
            cur_tog_s0    <= 1'b0; cur_tog_s1 <= 1'b0; cur_tog_prev <= 1'b0;
            pix_cur_en    <= 1'b0;
            pix_cur_hot_x <= 6'd0; pix_cur_hot_y <= 6'd0;
            pix_cur_x     <= 16'd0; pix_cur_y    <= 16'd0;
        end else begin
            cur_tog_s0   <= cur_tog_clk;
            cur_tog_s1   <= cur_tog_s0;
            cur_tog_prev <= cur_tog_s1;
            if (cur_tog_s1 != cur_tog_prev) begin
                pix_cur_x     <= cur_snap_clk[15:0];
                pix_cur_y     <= cur_snap_clk[31:16];
                pix_cur_hot_x <= cur_snap_clk[37:32];
                pix_cur_hot_y <= cur_snap_clk[43:38];
                pix_cur_en    <= cur_snap_clk[44];
            end
        end
    end

    // Active CRTC parameters in pix_clk (latched when !pix_en or at start of VBlank)
    reg [11:0] act_h_active     = 12'd640;
    reg [11:0] act_h_act_m1_q   = 12'd639;
    reg [11:0] act_h_sync_start = 12'd656;
    reg [11:0] act_h_sync_end   = 12'd752;
    reg [11:0] act_h_total      = 12'd800;
    reg [11:0] act_h_m2_q       = 12'd798;
    reg [11:0] act_v_active     = 12'd480;
    reg [11:0] act_v_act_m1_q   = 12'd479;
    reg [11:0] act_v_sync_start = 12'd490;
    reg [11:0] act_v_sync_end   = 12'd492;
    reg [11:0] act_v_total      = 12'd525;
    reg [11:0] act_v_m1_q       = 12'd524;
    reg        act_hsync_pol    = 1'b0;
    reg        act_vsync_pol    = 1'b0;
    reg        act_blank        = 1'b0;
    reg        act_test_pat     = 1'b0;
    reg        act_fmt_rgb888   = 1'b0;
    reg        act_fmt_pal8     = 1'b0;
    reg [11:0] act_origin_x     = 12'd0;
    reg [11:0] act_origin_y     = 12'd0;

    // =========================================================================
    // Dual-Clock BRAM Instances (Scanout FIFO + 64x64 Cursor Sprite)
    // =========================================================================
    reg                  fifo_wr_en      = 1'b0;
    reg                  fifo_wr_wide    = 1'b0;
    reg  [FIFO_ADDR_W-1:0] fifo_wr_addr  = {FIFO_ADDR_W{1'b0}};
    reg  [FIFO_ADDR_W:0]   wr_ptr_q      = FIFO_ZERO_PTR;
    reg  [PAIR_W-1:0]      wr_pair_gray_q = {PAIR_W{1'b0}};
    reg  [31:0]            fifo_wr_data    = 32'd0;
    reg  [31:0]            fifo_wr_data_hi = 32'd0;

    wire                   fifo_rd_en_s0;
    reg                    fifo_rd_en_s0b = 1'b0;
    reg  [FIFO_ADDR_W:0]   rd_ptr_q       = FIFO_ZERO_PTR;
    reg  [PAIR_W-1:0]      rd_pair_gray_q = {PAIR_W{1'b0}};
    wire [31:0]            fifo_rd_data;

    dp_bram_1024x32_cdc #(
        .ADDR_W (FIFO_ADDR_W)
    ) u_scan_fifo (
        .wr_clk     (clk),
        .wr_en      (fifo_wr_en),
        .wr_wide    (fifo_wr_wide),
        .wr_addr    (fifo_wr_addr),
        .wr_data    (fifo_wr_data),
        .wr_data_hi (fifo_wr_data_hi),
        .rd_clk     (pix_clk),
        .rd_en      (fifo_rd_en_s0b),
        .rd_addr    (rd_ptr_q[FIFO_ADDR_W-1:0]),
        .rd_data    (fifo_rd_data)
    );

    wire [11:0] cur_rd_addr_s0;
    reg  [11:0] cur_rd_addr_s0b = 12'd0;
    wire [7:0]  cur_idx_s1;
    reg  [7:0]  cur_idx_s1b = 8'd0;
    assign cur_pal_idx_pix = cur_idx_s1b;

    dp_bram_cursor_64x64 u_cursor_bram (
        .wr_clk  (clk),
        .wr_en   (cur_wr_en),
        .wr_addr (cur_wr_addr),
        .wr_data (cur_wr_data),
        .rd_clk  (pix_clk),
        .rd_en   (1'b1),
        .rd_addr (cur_rd_addr_s0b),
        .rd_data (cur_idx_s1)
    );

    // =========================================================================
    // CDC FIFO Pointers & Frame Sync Flags (pair-wise Gray for 64b wr)
    // =========================================================================
    (* ASYNC_REG = "TRUE" *) reg [PAIR_W-1:0] wr_gray_s0 = {PAIR_W{1'b0}}, wr_gray_s1 = {PAIR_W{1'b0}};
    (* ASYNC_REG = "TRUE" *) reg [PAIR_W-1:0] rd_gray_s0 = {PAIR_W{1'b0}}, rd_gray_s1 = {PAIR_W{1'b0}};

    reg [HI_W-1:0]        wr_bin_hi_q     = {HI_W{1'b0}};
    reg [LO_W-1:0]        wr_gray_lo_q    = {LO_W{1'b0}};
    reg                   wr_lo_top2_q    = 1'b0;
    reg [FIFO_ADDR_W:0]   wr_ptr_sync_q   = FIFO_ZERO_PTR;
    reg                   rd_en_s1        = 1'b0;
    reg                   fifo_empty_s1   = 1'b0;
    reg                   frame_sync_pix  = 1'b1;
    reg                   in_vblank_pix   = 1'b1;
    reg                   overrun_tog_pix = 1'b0;

    always @(posedge pix_clk or negedge pix_rst_n) begin
        if (!pix_rst_n) begin
            wr_gray_s0    <= {PAIR_W{1'b0}};
            wr_gray_s1    <= {PAIR_W{1'b0}};
            wr_bin_hi_q   <= {HI_W{1'b0}};
            wr_gray_lo_q  <= {LO_W{1'b0}};
            wr_lo_top2_q  <= 1'b0;
            wr_ptr_sync_q <= FIFO_ZERO_PTR;
        end else begin
            wr_gray_s0    <= wr_pair_gray_q;
            wr_gray_s1    <= wr_gray_s0;
            wr_bin_hi_q   <= gray2bin_hi(wr_gray_s1[PAIR_W-1:LO_W]);
            wr_gray_lo_q  <= wr_gray_s1[4:0];
            wr_lo_top2_q  <= wr_gray_s1[4] ^ wr_gray_s1[3];
            wr_ptr_sync_q <= {
                wr_bin_hi_q,
                wr_bin_hi_q[0] ^ wr_gray_lo_q[4],
                wr_bin_hi_q[0] ^ wr_lo_top2_q,
                wr_bin_hi_q[0] ^ wr_lo_top2_q ^ wr_gray_lo_q[2],
                wr_bin_hi_q[0] ^ wr_lo_top2_q ^ wr_gray_lo_q[2] ^ wr_gray_lo_q[1],
                wr_bin_hi_q[0] ^ wr_lo_top2_q ^ wr_gray_lo_q[2] ^ wr_gray_lo_q[1] ^ wr_gray_lo_q[0],
                1'b0
            };
        end
    end

    reg [FIFO_ADDR_W:0] rd_ptr_sync_clk_q = FIFO_ZERO_PTR;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            rd_gray_s0        <= {PAIR_W{1'b0}};
            rd_gray_s1        <= {PAIR_W{1'b0}};
            rd_ptr_sync_clk_q <= FIFO_ZERO_PTR;
        end else begin
            rd_gray_s0        <= rd_pair_gray_q;
            rd_gray_s1        <= rd_gray_s0;
            rd_ptr_sync_clk_q <= {gray2bin_pair(rd_gray_s1), 1'b0};
        end
    end
    wire [FIFO_ADDR_W:0] fifo_used_clk = wr_ptr_q - rd_ptr_sync_clk_q;
    wire [FIFO_ADDR_W:0] fifo_free_clk = FIFO_DEPTH[FIFO_ADDR_W:0] - fifo_used_clk;

    // =========================================================================
    // CRTC + 3-Stage Pixel & Cursor Compositor Pipeline (pix_clk domain)
    // =========================================================================
    reg [11:0] h_cnt      = 12'd0;
    reg [11:0] v_cnt      = 12'd0;
    reg        in_h_act_q = 1'b1;
    reg        in_v_act_q = 1'b0;
    reg        h_zero_q   = 1'b1;
    reg        h_end_q     = 1'b0;
    reg        v_end_q     = 1'b0;
    reg        v_act_end_q = 1'b0;

    wire de_s0       = en_p_q && !act_blank && in_h_act_q && in_v_act_q;

    wire hsync_raw_s0 = (h_cnt >= act_h_sync_start) && (h_cnt < act_h_sync_end);
    wire vsync_raw_s0 = (v_cnt >= act_v_sync_start) && (v_cnt < act_v_sync_end);
    wire hsync_s0     = en_p_q ? (act_hsync_pol ? hsync_raw_s0 : ~hsync_raw_s0) : 1'b0;
    wire vsync_s0     = en_p_q ? (act_vsync_pol ? vsync_raw_s0 : ~vsync_raw_s0) : 1'b0;

    reg signed [16:0] cur_tl_x_q  = 17'sd0, cur_tl_y_q  = 17'sd0;
    reg signed [16:0] cur_off_x_q = 17'sd0, cur_off_y_q = 17'sd0;
    wire signed [16:0] cur_dx = $signed({5'd0, h_cnt}) + cur_off_x_q;
    wire signed [16:0] cur_dy = $signed({5'd0, v_cnt}) + cur_off_y_q;

    wire [1:0] virt_x_lo_s0 = act_origin_x[1:0] + h_cnt[1:0];
    wire cur_hit_s0     = pix_cur_en && de_s0 && (cur_dx[16:6] == 11'd0) && (cur_dy[16:6] == 11'd0);
    assign cur_rd_addr_s0 = {cur_dy[5:0], cur_dx[5:0]};

    assign fifo_rd_en_s0 = de_s0 && !act_test_pat &&
                           (act_fmt_rgb888 || h_zero_q ||
                            (act_fmt_pal8 ? (virt_x_lo_s0 == 2'b00) : !virt_x_lo_s0[0]));

    wire [FIFO_ADDR_W:0] rd_ptr_next = rd_ptr_q + FIFO_ONE_PTR;

    // Pipeline Stage 0b Registers (isolates BRAM controls from CRTC comparators)
    reg        v_sync_rst_s0b = 1'b1;
    reg        de_s0b         = 1'b0;
    reg        hsync_s0b      = 1'b0;
    reg        vsync_s0b      = 1'b0;
    reg        blank_s0b      = 1'b0;
    reg        test_pat_s0b   = 1'b0;
    reg        fmt_s0b        = 1'b0;
    reg        fmt8_s0b       = 1'b0;
    reg [1:0]  lane_s0b       = 2'b00;
    reg        cur_hit_s0b    = 1'b0;
    reg [11:0] h_cnt_s0b      = 12'd0;
    reg [11:0] h_act_s0b      = 12'd640;

    // Pipeline Stage 1 Registers
    reg        de_s1       = 1'b0;
    reg        hsync_s1    = 1'b0;
    reg        vsync_s1    = 1'b0;
    reg        blank_s1    = 1'b0;
    reg        test_pat_s1 = 1'b0;
    reg        fmt_s1      = 1'b0;
    reg        fmt8_s1     = 1'b0;
    reg [1:0]  lane_s1     = 2'b00;
    reg        cur_hit_s1  = 1'b0;
    reg [11:0] h_cnt_s1    = 12'd0;
    reg [11:0] h_act_s1    = 12'd640;

    // Pipeline Stage 1a Registers (isolates 16 KB FIFO BRAM mux before unpacker)
    reg        de_s1a           = 1'b0;
    reg        hsync_s1a        = 1'b0;
    reg        vsync_s1a        = 1'b0;
    reg        blank_s1a        = 1'b0;
    reg        test_pat_s1a     = 1'b0;
    reg        fmt_s1a          = 1'b0;
    reg        fmt8_s1a         = 1'b0;
    reg [1:0]  lane_s1a         = 2'b00;
    reg        cur_hit_s1a      = 1'b0;
    reg [7:0]  cur_idx_s1a      = 8'd0;
    reg [11:0] h_cnt_s1a        = 12'd0;
    reg [11:0] h_act_s1a        = 12'd640;
    reg [31:0] fifo_rd_data_s1a = 32'd0;

    // Pipeline Stage 1b Registers (decouples cursor & fb BRAM reads from palette BRAMs)
    reg        de_s1b         = 1'b0;
    reg        hsync_s1b      = 1'b0;
    reg        vsync_s1b      = 1'b0;
    reg        cur_hit_s1b    = 1'b0;
    reg [7:0]  fb_pal_idx_s1b = 8'd0;
    reg        fb_use_pal_s1b = 1'b0;
    reg [23:0] fb_rgb_s1b     = 24'd0;
    assign fb_pal_idx_pix     = fb_pal_idx_s1b;

    // Pipeline Stage 2 Registers (aligned with synchronous 1-cycle cursor & fb palette BRAMs)
    reg        de_s2         = 1'b0;
    reg        hsync_s2      = 1'b0;
    reg        vsync_s2      = 1'b0;
    reg        cur_hit_s2    = 1'b0;
    reg        fb_use_pal_s2 = 1'b0;
    reg [23:0] fb_rgb_s2     = 24'd0;

    // Pipeline Stage 2p Registers (isolates BRAM DOBDO clock-to-out from 2a ALU)
    reg        de_s2p       = 1'b0;
    reg        hsync_s2p    = 1'b0;
    reg        vsync_s2p    = 1'b0;
    reg        cur_hit_s2p  = 1'b0;
    reg [23:0] fb_rgb_s2p   = 24'd0;
    reg [31:0] cur_pal_raw_s2p = 32'd0;

    // Pipeline Stage 2a Registers (captures cursor palette output + 5-bit inv alpha)
    reg        de_s2a       = 1'b0;
    reg        hsync_s2a    = 1'b0;
    reg        vsync_s2a    = 1'b0;
    reg        cur_hit_s2a  = 1'b0;
    reg [23:0] fb_rgb_s2a   = 24'd0;
    reg [31:0] cur_argb_s2a = 32'd0;
    reg [4:0]  inv_a4_s2a   = 5'd16;

    // Pipeline Stage 2b Registers (2-input partial-product terms for 150 MHz timing)
    reg        de_s2b       = 1'b0;
    reg        hsync_s2b    = 1'b0;
    reg        vsync_s2b    = 1'b0;
    reg        cur_hit_s2b  = 1'b0;
    reg        inv_full_s2b = 1'b1;
    reg [7:0]  cur_a_s2b    = 8'd0;
    reg [23:0] fb_rgb_s2b   = 24'd0;
    reg [23:0] cur_rgb_s2b  = 24'd0;
    reg [9:0]  cur_lo_r     = 10'd0, cur_lo_g = 10'd0, cur_lo_b = 10'd0;
    reg [11:0] cur_hi_r     = 12'd0, cur_hi_g = 12'd0, cur_hi_b = 12'd0;
    reg [9:0]  fb_lo_r      = 10'd0, fb_lo_g  = 10'd0, fb_lo_b  = 10'd0;
    reg [11:0] fb_hi_r      = 12'd0, fb_hi_g  = 12'd0, fb_hi_b  = 12'd0;

    // Pipeline Stage 3 Registers (splits 4b*8b alpha multiply from final add + output mux)
    reg        de_s3       = 1'b0;
    reg        hsync_s3    = 1'b0;
    reg        vsync_s3    = 1'b0;
    reg        cur_hit_s3  = 1'b0;
    reg [7:0]  cur_a_s3    = 8'd0;
    reg [23:0] fb_rgb_s3   = 24'd0;
    reg [23:0] cur_rgb_s3  = 24'd0;
    reg [11:0] mul_cur_r   = 12'd0, mul_cur_g = 12'd0, mul_cur_b = 12'd0;
    reg [12:0] mul_fb_r    = 13'd0, mul_fb_g  = 13'd0, mul_fb_b  = 13'd0;

    // Pipeline Stage 3b Registers (isolates 13-bit blend add from final output mux)
    reg        de_s3b        = 1'b0;
    reg        hsync_s3b     = 1'b0;
    reg        vsync_s3b     = 1'b0;
    reg        cur_hit_s3b   = 1'b0;
    reg [7:0]  cur_a_s3b     = 8'd0;
    reg [23:0] fb_rgb_s3b    = 24'd0;
    reg [23:0] cur_rgb_s3b   = 24'd0;
    reg [23:0] blend_rgb_s3b = 24'd0;

    // RGB565 & 8bpp palette lane select & Test pattern generator (Stage 1a -> Stage 1b)
    wire [15:0] p16_s1a = lane_s1a[0] ? fifo_rd_data_s1a[31:16] : fifo_rd_data_s1a[15:0];
    wire [23:0] rgb565_unpacked_s1a = {
        p16_s1a[15:11], p16_s1a[15:13],
        p16_s1a[10:5],  p16_s1a[10:9],
        p16_s1a[4:0],   p16_s1a[4:2]
    };
    reg  [7:0]  p8_s1a;
    always @(*) begin
        case (lane_s1a)
            2'd0:    p8_s1a = fifo_rd_data_s1a[7:0];
            2'd1:    p8_s1a = fifo_rd_data_s1a[15:8];
            2'd2:    p8_s1a = fifo_rd_data_s1a[23:16];
            default: p8_s1a = fifo_rd_data_s1a[31:24];
        endcase
    end

    // 8 crisp SMPTE-style bars (64 px wide on VGA) with zero division
    wire [2:0] tp_bar_idx = h_cnt_s1a[8:6];
    reg [23:0] tp_rgb_s1a;
    always @(*) begin
        case (tp_bar_idx)
            3'd0: tp_rgb_s1a = 24'hFF_FF_FF;
            3'd1: tp_rgb_s1a = 24'hFF_FF_00;
            3'd2: tp_rgb_s1a = 24'h00_FF_FF;
            3'd3: tp_rgb_s1a = 24'h00_FF_00;
            3'd4: tp_rgb_s1a = 24'hFF_00_FF;
            3'd5: tp_rgb_s1a = 24'hFF_00_00;
            3'd6: tp_rgb_s1a = 24'h00_00_FF;
            default: tp_rgb_s1a = 24'h18_24_36;
        endcase
    end

    // Explicit 2-bit shift-add partial terms (pipelined Stage 2 -> 2b -> 3 for 150 MHz timing)
    function [9:0] mul_lo2x8;
        input [1:0] k;
        input [7:0] c;
        begin
            mul_lo2x8 = (k[0] ? {2'd0, c} : 10'd0) + (k[1] ? {1'b0, c, 1'b0} : 10'd0);
        end
    endfunction

    function [11:0] mul_hi2x8;
        input [1:0] k;
        input [7:0] c;
        begin
            mul_hi2x8 = (k[0] ? {2'd0, c, 2'b00} : 12'd0) + (k[1] ? {1'b0, c, 3'b000} : 12'd0);
        end
    endfunction

    // Stage 2a -> Stage 2b & Stage 3 -> Output Mux
    wire [7:0]  cur_a      = cur_argb_s2a[31:24];
    wire [3:0]  a4         = cur_a[7:4];
    wire [12:0] blend_r_s3 = {1'b0, mul_cur_r} + mul_fb_r;
    wire [12:0] blend_g_s3 = {1'b0, mul_cur_g} + mul_fb_g;
    wire [12:0] blend_b_s3 = {1'b0, mul_cur_b} + mul_fb_b;

    reg [23:0] out_rgb_comb;
    always @(*) begin
        if (!de_s3b) begin
            out_rgb_comb = 24'd0;
        end else if (!cur_hit_s3b || cur_a_s3b == 8'h00) begin
            out_rgb_comb = fb_rgb_s3b;
        end else if (cur_a_s3b == 8'hFF) begin
            out_rgb_comb = cur_rgb_s3b;
        end else if (cur_a_s3b == 8'h01) begin
            out_rgb_comb = ~fb_rgb_s3b;
        end else begin
            out_rgb_comb = blend_rgb_s3b;
        end
    end

    always @(posedge pix_clk or negedge pix_rst_n) begin
        if (!pix_rst_n) begin
            h_cnt            <= 12'd0;
            v_cnt            <= 12'd0;
            in_h_act_q       <= 1'b1;
            in_v_act_q       <= 1'b0;
            h_zero_q         <= 1'b1;
            h_end_q          <= 1'b0;
            v_end_q          <= 1'b0;
            v_act_end_q      <= 1'b0;
            rd_ptr_q         <= FIFO_ZERO_PTR;
            rd_pair_gray_q   <= {PAIR_W{1'b0}};
            frame_sync_pix   <= 1'b1;
            in_vblank_pix    <= 1'b1;
            rd_en_s1         <= 1'b0;
            fifo_empty_s1    <= 1'b0;
            overrun_tog_pix  <= 1'b0;
            cur_tl_x_q       <= 17'sd0;
            cur_tl_y_q       <= 17'sd0;
            cur_off_x_q      <= 17'sd0;
            cur_off_y_q      <= 17'sd0;

            act_h_active     <= 12'd640;
            act_h_act_m1_q   <= 12'd639;
            act_h_sync_start <= 12'd656;
            act_h_sync_end   <= 12'd752;
            act_h_total      <= 12'd800;
            act_h_m2_q       <= 12'd798;
            act_v_active     <= 12'd480;
            act_v_act_m1_q   <= 12'd479;
            act_v_sync_start <= 12'd490;
            act_v_sync_end   <= 12'd492;
            act_v_total      <= 12'd525;
            act_v_m1_q       <= 12'd524;
            act_hsync_pol    <= 1'b0;
            act_vsync_pol    <= 1'b0;
            act_blank        <= 1'b0;
            act_test_pat     <= 1'b0;
            act_fmt_rgb888   <= 1'b0;
            act_fmt_pal8     <= 1'b0;
            act_origin_x     <= 12'd0;
            act_origin_y     <= 12'd0;

            fifo_rd_en_s0b <= 1'b0; v_sync_rst_s0b <= 1'b1; cur_rd_addr_s0b <= 12'd0;
            de_s0b      <= 1'b0; hsync_s0b <= 1'b0; vsync_s0b <= 1'b0;
            blank_s0b   <= 1'b0; test_pat_s0b <= 1'b0; fmt_s0b <= 1'b0;
            fmt8_s0b    <= 1'b0; lane_s0b <= 2'b00; cur_hit_s0b <= 1'b0;
            h_cnt_s0b   <= 12'd0; h_act_s0b <= 12'd640;

            de_s1       <= 1'b0; hsync_s1 <= 1'b0; vsync_s1 <= 1'b0;
            blank_s1    <= 1'b0; test_pat_s1 <= 1'b0; fmt_s1 <= 1'b0;
            fmt8_s1     <= 1'b0; lane_s1 <= 2'b00; cur_hit_s1 <= 1'b0;
            h_cnt_s1    <= 12'd0; h_act_s1 <= 12'd640;

            de_s1a      <= 1'b0; hsync_s1a <= 1'b0; vsync_s1a <= 1'b0;
            blank_s1a   <= 1'b0; test_pat_s1a <= 1'b0; fmt_s1a <= 1'b0;
            fmt8_s1a    <= 1'b0; lane_s1a <= 2'b00; cur_hit_s1a <= 1'b0;
            cur_idx_s1a <= 8'd0; h_cnt_s1a <= 12'd0; h_act_s1a <= 12'd640;
            fifo_rd_data_s1a <= 32'd0;

            de_s1b      <= 1'b0; hsync_s1b <= 1'b0; vsync_s1b <= 1'b0;
            cur_hit_s1b <= 1'b0; cur_idx_s1b <= 8'd0;
            fb_pal_idx_s1b <= 8'd0; fb_use_pal_s1b <= 1'b0; fb_rgb_s1b <= 24'd0;

            de_s2       <= 1'b0; hsync_s2 <= 1'b0; vsync_s2 <= 1'b0;
            cur_hit_s2  <= 1'b0; fb_use_pal_s2 <= 1'b0; fb_rgb_s2 <= 24'd0;
            cur_hit_s2  <= 1'b0; fb_rgb_s2 <= 24'd0;

            de_s2p      <= 1'b0; hsync_s2p <= 1'b0; vsync_s2p <= 1'b0;
            cur_hit_s2p <= 1'b0; fb_rgb_s2p <= 24'd0; cur_pal_raw_s2p <= 32'd0;

            de_s2a      <= 1'b0; hsync_s2a <= 1'b0; vsync_s2a <= 1'b0;
            cur_hit_s2a <= 1'b0; fb_rgb_s2a <= 24'd0; cur_argb_s2a <= 32'd0;
            inv_a4_s2a  <= 5'd16;

            de_s2b      <= 1'b0; hsync_s2b <= 1'b0; vsync_s2b <= 1'b0;
            cur_hit_s2b <= 1'b0; inv_full_s2b <= 1'b1; cur_a_s2b <= 8'd0;
            fb_rgb_s2b  <= 24'd0; cur_rgb_s2b <= 24'd0;
            cur_lo_r    <= 10'd0; cur_lo_g <= 10'd0; cur_lo_b <= 10'd0;
            cur_hi_r    <= 12'd0; cur_hi_g <= 12'd0; cur_hi_b <= 12'd0;
            fb_lo_r     <= 10'd0; fb_lo_g  <= 10'd0; fb_lo_b  <= 10'd0;
            fb_hi_r     <= 12'd0; fb_hi_g  <= 12'd0; fb_hi_b  <= 12'd0;

            de_s3       <= 1'b0; hsync_s3 <= 1'b0; vsync_s3 <= 1'b0;
            cur_hit_s3  <= 1'b0; cur_a_s3 <= 8'd0;
            fb_rgb_s3   <= 24'd0; cur_rgb_s3 <= 24'd0;
            mul_cur_r   <= 12'd0; mul_cur_g <= 12'd0; mul_cur_b <= 12'd0;
            mul_fb_r    <= 13'd0; mul_fb_g  <= 13'd0; mul_fb_b  <= 13'd0;

            de_s3b        <= 1'b0; hsync_s3b <= 1'b0; vsync_s3b <= 1'b0;
            cur_hit_s3b   <= 1'b0; cur_a_s3b <= 8'd0;
            fb_rgb_s3b    <= 24'd0; cur_rgb_s3b <= 24'd0;
            blend_rgb_s3b <= 24'd0;

            vid_hsync <= 1'b0; vid_vsync <= 1'b0; vid_de <= 1'b0;
            vid_r     <= 8'd0; vid_g     <= 8'd0; vid_b  <= 8'd0;
        end else begin
            // Pre-registered cursor offsets (single-adder Stage 0 check)
            cur_tl_x_q  <= $signed({pix_cur_x[15], pix_cur_x}) - $signed({11'd0, pix_cur_hot_x});
            cur_tl_y_q  <= $signed({pix_cur_y[15], pix_cur_y}) - $signed({11'd0, pix_cur_hot_y});
            cur_off_x_q <= $signed({5'd0, act_origin_x}) - cur_tl_x_q;
            cur_off_y_q <= $signed({5'd0, act_origin_y}) - cur_tl_y_q;

            // CRTC counters & parameter latching
            if (!en_p_q) begin
                h_cnt            <= 12'd0;
                v_cnt            <= act_v_active;
                in_h_act_q       <= (h_active != 12'd0);
                in_v_act_q       <= 1'b0;
                h_zero_q         <= 1'b1;
                h_end_q          <= (h_total <= 12'd1);
                v_end_q          <= 1'b0;
                v_act_end_q      <= 1'b0;
                frame_sync_pix   <= 1'b1;
                in_vblank_pix    <= 1'b1;
                act_h_active     <= h_active;
                act_h_act_m1_q   <= (h_active > 12'd0) ? (h_active - 12'd1) : 12'd0;
                act_h_sync_start <= h_sync_start;
                act_h_sync_end   <= h_sync_end;
                act_h_total      <= h_total;
                act_h_m2_q       <= (h_total > 12'd2) ? (h_total - 12'd2) : 12'd0;
                act_v_active     <= v_active;
                act_v_act_m1_q   <= (v_active > 12'd0) ? (v_active - 12'd1) : 12'd0;
                act_v_sync_start <= v_sync_start;
                act_v_sync_end   <= v_sync_end;
                act_v_total      <= v_total;
                act_v_m1_q       <= (v_total > 12'd1) ? (v_total - 12'd1) : 12'd0;
                act_hsync_pol    <= hsync_pol;
                act_vsync_pol    <= vsync_pol;
                act_blank        <= cfg_blank;
                act_test_pat     <= cfg_test_pat;
                act_fmt_rgb888   <= cfg_fmt_rgb888;
                act_fmt_pal8     <= cfg_fmt_pal8;
                act_origin_x     <= cfg_origin_x;
                act_origin_y     <= cfg_origin_y;
            end else begin
                if (h_end_q) begin
                    h_cnt    <= 12'd0;
                    h_zero_q <= 1'b1;
                    h_end_q  <= 1'b0;
                    if (v_end_q) begin
                        v_cnt      <= 12'd0;
                        in_h_act_q <= (h_active != 12'd0);
                        in_v_act_q <= (v_active != 12'd0);
                    end else begin
                        v_cnt      <= v_cnt + 12'd1;
                        in_h_act_q <= (act_h_active != 12'd0);
                        if (v_act_end_q)
                            in_v_act_q <= 1'b0;
                    end
                end else begin
                    h_cnt       <= h_cnt + 12'd1;
                    h_zero_q    <= 1'b0;
                    h_end_q     <= (h_cnt >= act_h_m2_q);
                    v_end_q     <= (v_cnt >= act_v_m1_q);
                    v_act_end_q <= (v_cnt == act_v_act_m1_q);
                    if (h_cnt == act_h_act_m1_q)
                        in_h_act_q <= 1'b0;
                end

                // Latch updated frame timing right at end of frame (last VBlank line)
                if (v_end_q && h_end_q) begin
                    act_h_active     <= h_active;
                    act_h_act_m1_q   <= (h_active > 12'd0) ? (h_active - 12'd1) : 12'd0;
                    act_h_sync_start <= h_sync_start;
                    act_h_sync_end   <= h_sync_end;
                    act_h_total      <= h_total;
                    act_h_m2_q       <= (h_total > 12'd2) ? (h_total - 12'd2) : 12'd0;
                    act_v_active     <= v_active;
                    act_v_act_m1_q   <= (v_active > 12'd0) ? (v_active - 12'd1) : 12'd0;
                    act_hsync_pol    <= hsync_pol;
                    act_vsync_pol    <= vsync_pol;
                    act_blank        <= cfg_blank;
                    act_test_pat     <= cfg_test_pat;
                    act_fmt_rgb888   <= cfg_fmt_rgb888;
                    act_fmt_pal8     <= cfg_fmt_pal8;
                    act_origin_x     <= cfg_origin_x;
                    act_origin_y     <= cfg_origin_y;
                end

                frame_sync_pix <= (v_cnt == act_v_active);
                in_vblank_pix  <= (v_cnt >= act_v_active);
            end

            if (v_sync_rst_s0b) begin
                rd_ptr_q       <= FIFO_ZERO_PTR;
                rd_pair_gray_q <= {PAIR_W{1'b0}};
                rd_en_s1       <= 1'b0;
                fifo_empty_s1  <= 1'b0;
            end else begin
                rd_en_s1      <= fifo_rd_en_s0b;
                fifo_empty_s1 <= (rd_ptr_q == wr_ptr_sync_q);
                if (fifo_rd_en_s0b && (rd_ptr_q != wr_ptr_sync_q)) begin
                    rd_ptr_q       <= rd_ptr_next;
                    rd_pair_gray_q <= rd_ptr_next[FIFO_ADDR_W:1] ^ {1'b0, rd_ptr_next[FIFO_ADDR_W:2]};
                end
                if (rd_en_s1 && fifo_empty_s1)
                    overrun_tog_pix <= ~overrun_tog_pix;
            end

            // Stage 0 -> Stage 0b (BRAM control isolation)
            fifo_rd_en_s0b  <= fifo_rd_en_s0;
            v_sync_rst_s0b  <= !en_p_q || (v_cnt == act_v_active);
            cur_rd_addr_s0b <= cur_rd_addr_s0;
            de_s0b          <= de_s0;
            hsync_s0b       <= hsync_s0;
            vsync_s0b       <= vsync_s0;
            blank_s0b       <= act_blank;
            test_pat_s0b    <= act_test_pat;
            fmt_s0b         <= act_fmt_rgb888;
            fmt8_s0b        <= act_fmt_pal8;
            lane_s0b        <= virt_x_lo_s0;
            cur_hit_s0b     <= cur_hit_s0;
            h_cnt_s0b       <= h_cnt;
            h_act_s0b       <= act_h_active;

            // Stage 0b -> Stage 1
            de_s1       <= de_s0b;
            hsync_s1    <= hsync_s0b;
            vsync_s1    <= vsync_s0b;
            blank_s1    <= blank_s0b;
            test_pat_s1 <= test_pat_s0b;
            fmt_s1      <= fmt_s0b;
            fmt8_s1     <= fmt8_s0b;
            lane_s1     <= lane_s0b;
            cur_hit_s1  <= cur_hit_s0b;
            h_cnt_s1    <= h_cnt_s0b;
            h_act_s1    <= h_act_s0b;

            // Stage 1 -> Stage 1a
            de_s1a           <= de_s1;
            hsync_s1a        <= hsync_s1;
            vsync_s1a        <= vsync_s1;
            blank_s1a        <= blank_s1;
            test_pat_s1a     <= test_pat_s1;
            fmt_s1a          <= fmt_s1;
            fmt8_s1a         <= fmt8_s1;
            lane_s1a         <= lane_s1;
            cur_hit_s1a      <= cur_hit_s1;
            cur_idx_s1a      <= cur_idx_s1;
            h_cnt_s1a        <= h_cnt_s1;
            h_act_s1a        <= h_act_s1;
            fifo_rd_data_s1a <= fifo_rd_data;

            // Stage 1a -> Stage 1b
            de_s1b         <= de_s1a;
            hsync_s1b      <= hsync_s1a;
            vsync_s1b      <= vsync_s1a;
            cur_hit_s1b    <= cur_hit_s1a;
            cur_idx_s1b    <= cur_idx_s1a;
            fb_pal_idx_s1b <= p8_s1a;
            fb_use_pal_s1b <= de_s1a && !blank_s1a && !test_pat_s1a && fmt8_s1a;

            if (!de_s1a || blank_s1a)
                fb_rgb_s1b <= 24'd0;
            else if (test_pat_s1a)
                fb_rgb_s1b <= tp_rgb_s1a;
            else if (fmt_s1a)
                fb_rgb_s1b <= fifo_rd_data_s1a[23:0];
            else
                fb_rgb_s1b <= rgb565_unpacked_s1a;

            // Stage 1b -> Stage 2 (parallel with 1-cycle synchronous cursor & fb palette reads)
            de_s2         <= de_s1b;
            hsync_s2      <= hsync_s1b;
            vsync_s2      <= vsync_s1b;
            cur_hit_s2    <= cur_hit_s1b;
            fb_use_pal_s2 <= fb_use_pal_s1b;
            fb_rgb_s2     <= fb_rgb_s1b;

            // Stage 2 -> Stage 2p (isolates BRAM output registers before mux + inv_a4)
            de_s2p          <= de_s2;
            hsync_s2p       <= hsync_s2;
            vsync_s2p       <= vsync_s2;
            cur_hit_s2p     <= cur_hit_s2;
            fb_rgb_s2p      <= fb_use_pal_s2 ? fb_pal_data_pix : fb_rgb_s2;
            cur_pal_raw_s2p <= cur_pal_data_pix;

            // Stage 2p -> Stage 2a (direct LUT4 two's-complement inv_a4, zero CARRY4)
            de_s2a        <= de_s2p;
            hsync_s2a     <= hsync_s2p;
            vsync_s2a     <= vsync_s2p;
            cur_hit_s2a   <= cur_hit_s2p;
            fb_rgb_s2a    <= fb_rgb_s2p;
            cur_argb_s2a  <= cur_pal_raw_s2p;
            inv_a4_s2a[4] <= ~(|cur_pal_raw_s2p[31:28]);
            inv_a4_s2a[3] <= cur_pal_raw_s2p[31] ^ (|cur_pal_raw_s2p[30:28]);
            inv_a4_s2a[2] <= cur_pal_raw_s2p[30] ^ (|cur_pal_raw_s2p[29:28]);
            inv_a4_s2a[1] <= cur_pal_raw_s2p[29] ^ cur_pal_raw_s2p[28];
            inv_a4_s2a[0] <= cur_pal_raw_s2p[28];

            // Stage 2a -> Stage 2b (partial products)
            de_s2b       <= de_s2a;
            hsync_s2b    <= hsync_s2a;
            vsync_s2b    <= vsync_s2a;
            cur_hit_s2b  <= cur_hit_s2a;
            inv_full_s2b <= inv_a4_s2a[4];
            cur_a_s2b    <= cur_a;
            fb_rgb_s2b   <= fb_rgb_s2a;
            cur_rgb_s2b  <= cur_argb_s2a[23:0];
            cur_lo_r     <= mul_lo2x8(a4[1:0], cur_argb_s2a[23:16]);
            cur_lo_g     <= mul_lo2x8(a4[1:0], cur_argb_s2a[15:8]);
            cur_lo_b     <= mul_lo2x8(a4[1:0], cur_argb_s2a[7:0]);
            cur_hi_r     <= mul_hi2x8(a4[3:2], cur_argb_s2a[23:16]);
            cur_hi_g     <= mul_hi2x8(a4[3:2], cur_argb_s2a[15:8]);
            cur_hi_b     <= mul_hi2x8(a4[3:2], cur_argb_s2a[7:0]);
            fb_lo_r      <= mul_lo2x8(inv_a4_s2a[1:0], fb_rgb_s2a[23:16]);
            fb_lo_g      <= mul_lo2x8(inv_a4_s2a[1:0], fb_rgb_s2a[15:8]);
            fb_lo_b      <= mul_lo2x8(inv_a4_s2a[1:0], fb_rgb_s2a[7:0]);
            fb_hi_r      <= mul_hi2x8(inv_a4_s2a[3:2], fb_rgb_s2a[23:16]);
            fb_hi_g      <= mul_hi2x8(inv_a4_s2a[3:2], fb_rgb_s2a[15:8]);
            fb_hi_b      <= mul_hi2x8(inv_a4_s2a[3:2], fb_rgb_s2a[7:0]);

            // Stage 2b -> Stage 3 (final 2-operand partial sum)
            de_s3       <= de_s2b;
            hsync_s3    <= hsync_s2b;
            vsync_s3    <= vsync_s2b;
            cur_hit_s3  <= cur_hit_s2b;
            cur_a_s3    <= cur_a_s2b;
            fb_rgb_s3   <= fb_rgb_s2b;
            cur_rgb_s3  <= cur_rgb_s2b;
            mul_cur_r   <= {2'd0, cur_lo_r} + cur_hi_r;
            mul_cur_g   <= {2'd0, cur_lo_g} + cur_hi_g;
            mul_cur_b   <= {2'd0, cur_lo_b} + cur_hi_b;
            mul_fb_r    <= inv_full_s2b ? {1'b0, fb_rgb_s2b[23:16], 4'b0000} : ({3'd0, fb_lo_r} + {1'b0, fb_hi_r});
            mul_fb_g    <= inv_full_s2b ? {1'b0, fb_rgb_s2b[15:8],  4'b0000} : ({3'd0, fb_lo_g} + {1'b0, fb_hi_g});
            mul_fb_b    <= inv_full_s2b ? {1'b0, fb_rgb_s2b[7:0],   4'b0000} : ({3'd0, fb_lo_b} + {1'b0, fb_hi_b});

            // Stage 3 -> Stage 3b (final blend sum)
            de_s3b        <= de_s3;
            hsync_s3b     <= hsync_s3;
            vsync_s3b     <= vsync_s3;
            cur_hit_s3b   <= cur_hit_s3;
            cur_a_s3b     <= cur_a_s3;
            fb_rgb_s3b    <= fb_rgb_s3;
            cur_rgb_s3b   <= cur_rgb_s3;
            blend_rgb_s3b <= {blend_r_s3[11:4], blend_g_s3[11:4], blend_b_s3[11:4]};

            // Stage 3b -> Registered Outputs
            vid_hsync <= hsync_s3b;
            vid_vsync <= vsync_s3b;
            vid_de    <= de_s3b;
            vid_r     <= out_rgb_comb[23:16];
            vid_g     <= out_rgb_comb[15:8];
            vid_b     <= out_rgb_comb[7:0];
        end
    end

    // =========================================================================
    // DMA Line Prefetch Engine (clk domain)
    // =========================================================================
    (* ASYNC_REG = "TRUE" *) reg fsync_s0 = 1'b1, fsync_s1 = 1'b1;
    (* ASYNC_REG = "TRUE" *) reg vbl_s0   = 1'b1, vbl_s1   = 1'b1, vbl_prev = 1'b1;
    (* ASYNC_REG = "TRUE" *) reg ov_s0    = 1'b0, ov_s1    = 1'b0, ov_prev  = 1'b0;

    assign in_vblank = vbl_s1;

    localparam [2:0]
        DMA_RST       = 3'd0,
        DMA_CALC      = 3'd1,
        DMA_LINE_INIT = 3'd2,
        DMA_BURST_OR_SGL = 3'd3,
        DMA_WAIT_DATA = 3'd4,
        DMA_LINE_NEXT = 3'd5,
        DMA_FRAME_DONE = 3'd6;

    reg [2:0]            dma_state = DMA_RST;
    reg                  sh_fmt    = 1'b0;
    reg                  sh_fmt8   = 1'b0;
    reg                  sh_en     = 1'b0;
    reg                  sh_test   = 1'b0;
    reg [MEM_ADDR_W-1:0] sh_base   = {MEM_ADDR_W{1'b0}};
    reg [15:0]           sh_pitch  = 16'd0;
    reg [11:0]           sh_hact   = 12'd640;
    reg [11:0]           sh_vact   = 12'd480;
    reg [11:0]           sh_orgx   = 12'd0;
    reg [11:0]           sh_orgy   = 12'd0;

    reg [MEM_ADDR_W-1:0] line_byte_addr = {MEM_ADDR_W{1'b0}};
    reg [MEM_ADDR_W-1:2] cur_word_addr  = {(MEM_ADDR_W-2){1'b0}};
    reg [11:0]           line_words_tot = 12'd0;
    reg [11:0]           line_words_rem = 12'd0;
    reg [11:0]           dma_y          = 12'd0;
    reg [6:0]            beats_rem      = 7'd0;
    reg                  req_acked      = 1'b1;

    wire [27:0]           org_y_mul_28   = {16'd0, sh_orgy} * {12'd0, sh_pitch};
    wire [13:0]           org_x_bytes_14 = sh_fmt8 ? {2'b00, sh_orgx} :
                                           (sh_fmt ? {sh_orgx, 2'b00} : {1'b0, sh_orgx, 1'b0});
    wire [MEM_ADDR_W-1:0] ext_org_x_off  = {{(MEM_ADDR_W-14){1'b0}}, org_x_bytes_14};
    wire [MEM_ADDR_W-1:0] ext_sh_pitch   = {{(MEM_ADDR_W-16){1'b0}}, sh_pitch};

    wire [FIFO_ADDR_W:0] wr_ptr_next_clk = wr_ptr_q + FIFO_ONE_PTR;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            fsync_s0       <= 1'b1; fsync_s1 <= 1'b1;
            vbl_s0         <= 1'b1; vbl_s1   <= 1'b1; vbl_prev <= 1'b1;
            ov_s0          <= 1'b0; ov_s1    <= 1'b0; ov_prev  <= 1'b0;
            vblank_pulse   <= 1'b0;
            overrun_pulse  <= 1'b0;
            dma_urgent     <= 1'b0;
            frame_cnt      <= 8'd0;

            dma_state       <= DMA_RST;
            fifo_wr_en      <= 1'b0;
            fifo_wr_wide    <= 1'b0;
            fifo_wr_addr    <= {FIFO_ADDR_W{1'b0}};
            fifo_wr_data    <= 32'd0;
            fifo_wr_data_hi <= 32'd0;
            wr_ptr_q        <= FIFO_ZERO_PTR;
            wr_pair_gray_q  <= {PAIR_W{1'b0}};

            vid_mem_req    <= 1'b0;
            vid_mem_burst  <= 1'b0;
            vid_mem_stream <= 2'd0;
            vid_mem_addr   <= {(MEM_ADDR_W-2){1'b0}};

            sh_fmt         <= 1'b0;
            sh_fmt8        <= 1'b0;
            sh_en          <= 1'b0;
            sh_test        <= 1'b0;
            sh_base        <= {MEM_ADDR_W{1'b0}};
            sh_pitch       <= 16'd0;
            sh_hact        <= 12'd640;
            sh_vact        <= 12'd480;
            sh_orgx        <= 12'd0;
            sh_orgy        <= 12'd0;
            line_byte_addr <= {MEM_ADDR_W{1'b0}};
            cur_word_addr  <= {(MEM_ADDR_W-2){1'b0}};
            line_words_tot <= 12'd0;
            line_words_rem <= 12'd0;
            dma_y          <= 12'd0;
            beats_rem      <= 7'd0;
            req_acked      <= 1'b1;
        end else begin
            fsync_s0      <= frame_sync_pix; fsync_s1 <= fsync_s0;
            vbl_s0        <= in_vblank_pix;  vbl_s1   <= vbl_s0;   vbl_prev <= vbl_s1;
            ov_s0         <= overrun_tog_pix; ov_s1   <= ov_s0;    ov_prev  <= ov_s1;

            vblank_pulse  <= !vbl_prev && vbl_s1;
            overrun_pulse <= (ov_s1 != ov_prev);
            dma_urgent    <= sh_en && !sh_test && !fsync_s1 &&
                             (dma_state != DMA_FRAME_DONE) && (fifo_free_clk > (FIFO_DEPTH >> 1));
            if (!vbl_prev && vbl_s1)
                frame_cnt <= frame_cnt + 8'd1;

            fifo_wr_en     <= 1'b0;
            fifo_wr_wide   <= 1'b0;
            wr_pair_gray_q <= wr_ptr_q[FIFO_ADDR_W:1] ^ {1'b0, wr_ptr_q[FIFO_ADDR_W:2]};

            // Drain any in-flight request/beats gracefully when req was sent
            if (vid_mem_req && vid_mem_ready) begin
                vid_mem_req    <= 1'b0;
                vid_mem_burst  <= 1'b0;
                vid_mem_stream <= 2'd0;
                req_acked      <= 1'b1;
            end

            // Frame sync reset takes highest priority once bus settles
            if (fsync_s1 || !cfg_en) begin
                // Wait for any outstanding read transaction to complete cleanly before resetting FIFO
                if (vid_mem_rvalid && beats_rem != 7'd0)
                    beats_rem <= beats_rem - 7'd1;

                if (!vid_mem_req && beats_rem == 7'd0) begin
                    dma_state      <= DMA_RST;
                    wr_ptr_q       <= FIFO_ZERO_PTR;
                    wr_pair_gray_q <= {PAIR_W{1'b0}};
                    vid_mem_stream <= 2'd0;
                    sh_fmt         <= cfg_fmt_rgb888;
                    sh_fmt8        <= cfg_fmt_pal8;
                    sh_en          <= cfg_en;
                    sh_test        <= cfg_test_pat || cfg_blank;
                    sh_base        <= cfg_fb_base;
                    sh_pitch       <= cfg_fb_pitch;
                    sh_hact        <= h_active;
                    sh_vact        <= v_active;
                    sh_orgx        <= cfg_origin_x;
                    sh_orgy        <= cfg_origin_y;
                end
            end else begin
                case (dma_state)
                    DMA_RST: begin
                        if (!sh_en || sh_test || sh_vact == 12'd0 || sh_hact == 12'd0) begin
                            dma_state <= DMA_FRAME_DONE;
                        end else begin
                            dma_state <= DMA_CALC;
                        end
                    end

                    DMA_CALC: begin
                        line_byte_addr <= sh_base + org_y_mul_28[MEM_ADDR_W-1:0] + ext_org_x_off;
                        line_words_tot <= sh_fmt8
                            ? ((sh_hact + {10'd0, sh_orgx[1:0]} + 12'd3) >> 2)
                            : (sh_fmt ? sh_hact : ((sh_hact + {11'd0, sh_orgx[0]} + 12'd1) >> 1));
                        dma_y          <= 12'd0;
                        dma_state      <= DMA_LINE_INIT;
                    end

                    DMA_LINE_INIT: begin
                        if (line_words_tot == 12'd0) begin
                            dma_state <= DMA_FRAME_DONE;
                        end else begin
                            cur_word_addr  <= line_byte_addr[MEM_ADDR_W-1:2];
                            line_words_rem <= line_words_tot;
                            dma_state      <= DMA_BURST_OR_SGL;
                        end
                    end

                    DMA_BURST_OR_SGL: begin
                        if (line_words_rem == 12'd0) begin
                            dma_state <= DMA_LINE_NEXT;
                        end else if ((WIDE_DMA != 0) && (wr_ptr_q[0] == 1'b0) &&
                                     (cur_word_addr[8:2] == 7'd0) && (line_words_rem >= 12'd128)) begin
                            if (fifo_free_clk >= 136) begin
                                vid_mem_req    <= 1'b1;
                                vid_mem_burst  <= 1'b1;
                                vid_mem_stream <= 2'd2;
                                vid_mem_addr   <= cur_word_addr;
                                req_acked      <= 1'b0;
                                beats_rem      <= 7'd64;
                                dma_state      <= DMA_WAIT_DATA;
                            end
                        end else if ((WIDE_DMA != 0) && (wr_ptr_q[0] == 1'b0) &&
                                     (cur_word_addr[7:2] == 6'd0) && (line_words_rem >= 12'd64)) begin
                            if (fifo_free_clk >= 72) begin
                                vid_mem_req    <= 1'b1;
                                vid_mem_burst  <= 1'b1;
                                vid_mem_stream <= 2'd1;
                                vid_mem_addr   <= cur_word_addr;
                                req_acked      <= 1'b0;
                                beats_rem      <= 7'd32;
                                dma_state      <= DMA_WAIT_DATA;
                            end
                        end else if ((cur_word_addr[3:2] == 2'b00) && (line_words_rem >= 12'd4)) begin
                            if (fifo_free_clk >= 8) begin
                                vid_mem_req    <= 1'b1;
                                vid_mem_burst  <= 1'b1;
                                vid_mem_stream <= 2'd0;
                                vid_mem_addr   <= cur_word_addr;
                                req_acked      <= 1'b0;
                                beats_rem      <= 7'd4;
                                dma_state      <= DMA_WAIT_DATA;
                            end
                        end else begin
                            if (fifo_free_clk >= 4) begin
                                vid_mem_req    <= 1'b1;
                                vid_mem_burst  <= 1'b0;
                                vid_mem_stream <= 2'd0;
                                vid_mem_addr   <= cur_word_addr;
                                req_acked      <= 1'b0;
                                beats_rem      <= 7'd1;
                                dma_state      <= DMA_WAIT_DATA;
                            end
                        end
                    end

                    DMA_WAIT_DATA: begin
                        if (vid_mem_rvalid && beats_rem != 7'd0) begin
                            fifo_wr_en   <= 1'b1;
                            fifo_wr_addr <= wr_ptr_q[FIFO_ADDR_W-1:0];
                            fifo_wr_data <= vid_mem_rdata;
                            if (vid_mem_rvalid_wide) begin
                                fifo_wr_wide    <= 1'b1;
                                fifo_wr_data_hi <= vid_mem_rdata_hi;
                                wr_ptr_q        <= wr_ptr_q + FIFO_TWO_PTR;
                                cur_word_addr   <= cur_word_addr + {{(MEM_ADDR_W-4){1'b0}}, 2'd2};
                                line_words_rem  <= line_words_rem - 12'd2;
                            end else begin
                                fifo_wr_wide    <= 1'b0;
                                fifo_wr_data_hi <= 32'd0;
                                wr_ptr_q        <= wr_ptr_next_clk;
                                cur_word_addr   <= cur_word_addr + {{(MEM_ADDR_W-3){1'b0}}, 1'b1};
                                line_words_rem  <= line_words_rem - 12'd1;
                            end
                            beats_rem <= beats_rem - 7'd1;
                            if (beats_rem == 7'd1 && (req_acked || (vid_mem_req && vid_mem_ready)))
                                dma_state <= DMA_BURST_OR_SGL;
                        end else if (beats_rem == 7'd0 && req_acked) begin
                            dma_state <= DMA_BURST_OR_SGL;
                        end
                    end

                    DMA_LINE_NEXT: begin
                        if (dma_y + 12'd1 >= sh_vact) begin
                            dma_state <= DMA_FRAME_DONE;
                        end else begin
                            dma_y          <= dma_y + 12'd1;
                            line_byte_addr <= line_byte_addr + ext_sh_pitch;
                            dma_state      <= DMA_LINE_INIT;
                        end
                    end

                    DMA_FRAME_DONE: begin
                        if (wr_ptr_q[0])
                            wr_ptr_q <= wr_ptr_q + FIFO_ONE_PTR;
                    end

                    default: dma_state <= DMA_RST;
                endcase
            end
        end
    end

endmodule
