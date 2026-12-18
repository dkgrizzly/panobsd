// SPDX-License-Identifier: GPL-3.0-or-later
// Icarus Verilog Testbench for PanoVNC Hardware 2D Blitter (blitter_2d.v)

`timescale 1ns / 1ps

module tb_blitter_2d;

    localparam integer MEM_ADDR_W = 25;
    localparam integer RAM_WORDS  = 16384; // 64 KB backing window

    reg  clk   = 1'b0;
    reg  rst_n = 1'b0;
    always #10 clk = ~clk;

    reg                  cmd_go     = 1'b0;
    reg [1:0]            cmd_op     = 2'd0;
    reg                  fmt_rgb888 = 1'b0;
    reg                  fmt_pal8   = 1'b0;
    reg [MEM_ADDR_W-1:0] dst_base   = 25'd0;
    reg [MEM_ADDR_W-1:0] src_base   = 25'd0;
    reg [15:0]           pitch      = 16'd128;
    reg [11:0]           src_x      = 12'd0, src_y = 12'd0;
    reg [11:0]           dst_x      = 12'd0, dst_y = 12'd0;
    reg [11:0]           width      = 12'd0, height = 12'd0;
    reg [31:0]           fill_color = 32'd0;
    wire                 busy, done_pulse;

    wire                  mem_req, mem_we, mem_burst, mem_rvalid, mem_ready;
    wire [1:0]            mem_stream;
    wire [MEM_ADDR_W-1:2] mem_addr;
    wire [31:0]           mem_wdata, mem_rdata;
    wire [3:0]            mem_wstrb;

    blitter_2d #(
        .MEM_ADDR_W (MEM_ADDR_W)
    ) dut (
        .clk             (clk),
        .rst_n           (rst_n),
        .cmd_go          (cmd_go),
        .cmd_op          (cmd_op),
        .fmt_rgb888      (fmt_rgb888),
        .fmt_pal8        (fmt_pal8),
        .dst_base        (dst_base),
        .src_base        (src_base),
        .pitch           (pitch),
        .src_x           (src_x),
        .src_y           (src_y),
        .dst_x           (dst_x),
        .dst_y           (dst_y),
        .width           (width),
        .height          (height),
        .fill_color      (fill_color),
        .pause_req       (1'b0),
        .busy            (busy),
        .done_pulse      (done_pulse),
        .blit_mem_req    (mem_req),
        .blit_mem_we     (mem_we),
        .blit_mem_burst  (mem_burst),
        .blit_mem_stream (mem_stream),
        .blit_mem_addr   (mem_addr),
        .blit_mem_wdata  (mem_wdata),
        .blit_mem_wstrb  (mem_wstrb),
        .blit_mem_rdata  (mem_rdata),
        .blit_mem_rvalid (mem_rvalid),
        .blit_mem_ready  (mem_ready)
    );

    // Wide streaming FillRect verification instance (WIDE_FILL=1)
    reg                  w_cmd_go = 1'b0, w_fmt_rgb888 = 1'b0, w_fmt_pal8 = 1'b0;
    reg [1:0]            w_cmd_op = 2'd0;
    reg [MEM_ADDR_W-1:0] w_dst_base = 25'd0, w_src_base = 25'd0;
    reg [15:0]           w_pitch = 16'd128;
    reg [11:0]           w_src_x = 12'd0, w_src_y = 12'd0, w_dst_x = 12'd0, w_dst_y = 12'd0;
    reg [11:0]           w_width = 12'd0, w_height = 12'd0;
    reg [31:0]           w_fill_color = 32'd0;
    wire                 w_busy, w_done_pulse;
    wire                 w_mem_req, w_mem_we, w_mem_burst;
    wire [1:0]           w_mem_stream;
    wire [MEM_ADDR_W-1:2] w_mem_addr;
    wire [31:0]          w_mem_wdata;
    wire [3:0]           w_mem_wstrb;
    reg                  w_mem_ready = 1'b1;
    reg                  w_pause_req = 1'b0;
    reg [2:0]            w_pause_cyc = 3'd0;
    reg [31:0]           wide_mem [0:RAM_WORDS-1];
    integer              stream_wr_cnt = 0;

    always @(posedge clk) begin
        if (!rst_n) begin
            w_pause_cyc <= 3'd0;
            w_pause_req <= 1'b0;
        end else begin
            w_pause_cyc <= w_pause_cyc + 3'd1;
            w_pause_req <= (w_pause_cyc < 3'd3);
        end
    end

    blitter_2d #(
        .MEM_ADDR_W (MEM_ADDR_W),
        .WIDE_FILL  (1)
    ) dut_wide (
        .clk             (clk),
        .rst_n           (rst_n),
        .cmd_go          (w_cmd_go),
        .cmd_op          (w_cmd_op),
        .fmt_rgb888      (w_fmt_rgb888),
        .fmt_pal8        (w_fmt_pal8),
        .dst_base        (w_dst_base),
        .src_base        (w_src_base),
        .pitch           (w_pitch),
        .src_x           (w_src_x),
        .src_y           (w_src_y),
        .dst_x           (w_dst_x),
        .dst_y           (w_dst_y),
        .width           (w_width),
        .height          (w_height),
        .fill_color      (w_fill_color),
        .pause_req       (w_pause_req),
        .busy            (w_busy),
        .done_pulse      (w_done_pulse),
        .blit_mem_req    (w_mem_req),
        .blit_mem_we     (w_mem_we),
        .blit_mem_burst  (w_mem_burst),
        .blit_mem_stream (w_mem_stream),
        .blit_mem_addr   (w_mem_addr),
        .blit_mem_wdata  (w_mem_wdata),
        .blit_mem_wstrb  (w_mem_wstrb),
        .blit_mem_rdata  (32'd0),
        .blit_mem_rvalid (1'b0),
        .blit_mem_ready  (w_mem_ready)
    );

    integer wi, wwords;
    reg [13:0] wbase_idx;
    always @(posedge clk) begin
        if (rst_n && w_mem_req && w_mem_we && w_mem_ready) begin
            wwords = (w_mem_stream == 2'd2) ? 128 :
                     ((w_mem_stream == 2'd1) ? 64 :
                     ((w_mem_stream == 2'd3) ? 16 : 1));
            if (w_mem_stream != 2'd0)
                stream_wr_cnt = stream_wr_cnt + 1;
            wbase_idx = w_mem_addr[15:2];
            for (wi = 0; wi < wwords; wi = wi + 1) begin
                if (w_mem_wstrb[0]) wide_mem[wbase_idx + wi][7:0]   <= w_mem_wdata[7:0];
                if (w_mem_wstrb[1]) wide_mem[wbase_idx + wi][15:8]  <= w_mem_wdata[15:8];
                if (w_mem_wstrb[2]) wide_mem[wbase_idx + wi][23:16] <= w_mem_wdata[23:16];
                if (w_mem_wstrb[3]) wide_mem[wbase_idx + wi][31:24] <= w_mem_wdata[31:24];
            end
        end
    end

    sim_ram #(
        .ADDR_BITS  (14),
        .LATENCY    (4),
        .MEM_ADDR_W (MEM_ADDR_W)
    ) u_ram (
        .clk        (clk),
        .rst_n      (rst_n),
        .mem_req    (mem_req),
        .mem_we     (mem_we),
        .mem_burst  (mem_burst),
        .mem_addr   (mem_addr),
        .mem_wdata  (mem_wdata),
        .mem_wstrb  (mem_wstrb),
        .mem_rdata  (mem_rdata),
        .mem_rvalid (mem_rvalid),
        .mem_ready  (mem_ready)
    );

    // Golden byte-addressed shadow memory (64 KB)
    reg [7:0] ref_mem [0:RAM_WORDS*4-1];

    task seed_pattern;
        integer i;
        reg [31:0] v;
        begin
            for (i = 0; i < RAM_WORDS; i = i + 1) begin
                v = 32'hA500_0000 ^ (i * 32'h0103_0507);
                u_ram.mem[i]       = v;
                wide_mem[i]        = v;
                ref_mem[i*4 + 0]   = v[7:0];
                ref_mem[i*4 + 1]   = v[15:8];
                ref_mem[i*4 + 2]   = v[23:16];
                ref_mem[i*4 + 3]   = v[31:24];
            end
        end
    endtask

    task run_fill(
        input                  is_32,
        input [MEM_ADDR_W-1:0] dbase,
        input [15:0]           p,
        input [11:0]           dx,
        input [11:0]           dy,
        input [11:0]           w,
        input [11:0]           h,
        input [31:0]           col
    );
        integer r, c, addr, bpp;
        integer cyc;
        begin
            bpp = is_32 ? 4 : 2;
            for (r = 0; r < h; r = r + 1) begin
                for (c = 0; c < w; c = c + 1) begin
                    addr = dbase + (dy + r) * p + (dx + c) * bpp;
                    ref_mem[addr + 0] = col[7:0];
                    ref_mem[addr + 1] = col[15:8];
                    if (is_32) begin
                        ref_mem[addr + 2] = col[23:16];
                        ref_mem[addr + 3] = col[31:24];
                    end
                end
            end

            @(negedge clk);
            cmd_op     = 2'd1;
            fmt_rgb888 = is_32;
            dst_base   = dbase;
            src_base   = dbase;
            pitch      = p;
            dst_x      = dx;
            dst_y      = dy;
            width      = w;
            height     = h;
            fill_color = col;
            cmd_go     = 1'b1;
            @(negedge clk);
            cmd_go     = 1'b0;

            cyc = 0;
            while (!done_pulse && cyc < 50000) begin
                @(posedge clk);
                cyc = cyc + 1;
            end
            if (!done_pulse) begin
                $display("FAIL: fill timeout");
                $finish;
            end
            @(posedge clk);
        end
    endtask

    reg [7:0] copy_tmp [0:RAM_WORDS*4-1];
    task run_copy(
        input                  is_32,
        input [MEM_ADDR_W-1:0] sbase,
        input [MEM_ADDR_W-1:0] dbase,
        input [15:0]           p,
        input [11:0]           sx,
        input [11:0]           sy,
        input [11:0]           dx,
        input [11:0]           dy,
        input [11:0]           w,
        input [11:0]           h
    );
        integer r, c, sa, da, bpp;
        integer cyc;
        begin
            bpp = is_32 ? 4 : 2;
            for (r = 0; r < RAM_WORDS*4; r = r + 1)
                copy_tmp[r] = ref_mem[r];
            for (r = 0; r < h; r = r + 1) begin
                for (c = 0; c < w; c = c + 1) begin
                    sa = sbase + (sy + r) * p + (sx + c) * bpp;
                    da = dbase + (dy + r) * p + (dx + c) * bpp;
                    ref_mem[da + 0] = copy_tmp[sa + 0];
                    ref_mem[da + 1] = copy_tmp[sa + 1];
                    if (is_32) begin
                        ref_mem[da + 2] = copy_tmp[sa + 2];
                        ref_mem[da + 3] = copy_tmp[sa + 3];
                    end
                end
            end

            @(negedge clk);
            cmd_op     = 2'd2;
            fmt_rgb888 = is_32;
            src_base   = sbase;
            dst_base   = dbase;
            pitch      = p;
            src_x      = sx;
            src_y      = sy;
            dst_x      = dx;
            dst_y      = dy;
            width      = w;
            height     = h;
            cmd_go     = 1'b1;
            @(negedge clk);
            cmd_go     = 1'b0;

            cyc = 0;
            while (!done_pulse && cyc < 100000) begin
                @(posedge clk);
                cyc = cyc + 1;
            end
            if (!done_pulse) begin
                $display("FAIL: copy timeout");
                $finish;
            end
            @(posedge clk);
        end
    endtask

    task verify_ram(input [8*40-1:0] label);
        integer widx, errors;
        reg [31:0] exp_w, got_w;
        begin
            errors = 0;
            for (widx = 0; widx < RAM_WORDS; widx = widx + 1) begin
                exp_w = {ref_mem[widx*4+3], ref_mem[widx*4+2], ref_mem[widx*4+1], ref_mem[widx*4+0]};
                got_w = u_ram.mem[widx];
                if (got_w !== exp_w) begin
                    if (errors < 8)
                        $display("FAIL [%s] word %0d (byte 0x%04x): got 0x%08x exp 0x%08x",
                                 label, widx, widx*4, got_w, exp_w);
                    errors = errors + 1;
                end
            end
            if (errors != 0) begin
                $display("FAIL [%s]: %0d mismatched words", label, errors);
                $finish;
            end
            $display("PASS [%s]", label);
        end
    endtask

    initial begin
        #50 rst_n = 1'b1;
        #40;
        seed_pattern();

        // RGB565 FillRect aligned, odd start, 1-pixel, odd-width
        run_fill(1'b0, 25'h0000, 16'd128, 12'd4, 12'd1, 12'd8, 12'd3, 32'h0000_F800);
        verify_ram("RGB565 Fill aligned");

        run_fill(1'b0, 25'h0000, 16'd128, 12'd3, 12'd5, 12'd9, 12'd4, 32'h0000_07E0);
        verify_ram("RGB565 Fill odd+odd");

        run_fill(1'b0, 25'h0000, 16'd128, 12'd7, 12'd9, 12'd1, 12'd2, 32'h0000_001F);
        verify_ram("RGB565 Fill 1px odd");

        // RGB565 CopyRect: burst forward, unaligned, and all 4 overlap directions
        run_copy(1'b0, 25'h0000, 25'h0000, 16'd128, 12'd0, 12'd0, 12'd16, 12'd20, 12'd12, 12'd4);
        verify_ram("RGB565 Copy burst");

        run_copy(1'b0, 25'h0000, 25'h0000, 16'd128, 12'd3, 12'd5, 12'd20, 12'd12, 12'd7, 12'd3);
        verify_ram("RGB565 Copy odd->even");

        run_copy(1'b0, 25'h0000, 25'h0000, 16'd128, 12'd8, 12'd20, 12'd4, 12'd20, 12'd10, 12'd3);
        verify_ram("RGB565 Copy overlap left");

        run_copy(1'b0, 25'h0000, 25'h0000, 16'd128, 12'd4, 12'd20, 12'd9, 12'd20, 12'd11, 12'd3);
        verify_ram("RGB565 Copy overlap right");

        run_copy(1'b0, 25'h0000, 25'h0000, 16'd128, 12'd4, 12'd20, 12'd4, 12'd22, 12'd10, 12'd4);
        verify_ram("RGB565 Copy overlap down");

        run_copy(1'b0, 25'h0000, 25'h0000, 16'd128, 12'd4, 12'd22, 12'd4, 12'd19, 12'd10, 12'd4);
        verify_ram("RGB565 Copy overlap up");

        // XRGB8888 Fill + Copy (burst + overlap down + overlap right)
        run_fill(1'b1, 25'h4000, 16'd256, 12'd2, 12'd1, 12'd7, 12'd5, 32'h0012_3456);
        verify_ram("XRGB8888 Fill");

        run_copy(1'b1, 25'h4000, 25'h4000, 16'd256, 12'd0, 12'd1, 12'd8, 12'd10, 12'd6, 12'd3);
        verify_ram("XRGB8888 Copy burst");

        run_copy(1'b1, 25'h4000, 25'h4000, 16'd256, 12'd4, 12'd10, 12'd7, 12'd10, 12'd6, 12'd3);
        verify_ram("XRGB8888 Copy overlap right");

        run_copy(1'b1, 25'h4000, 25'h4000, 16'd256, 12'd4, 12'd10, 12'd4, 12'd12, 12'd6, 12'd4);
        verify_ram("XRGB8888 Copy overlap down");

        // Zero-size safety guard
        run_fill(1'b0, 25'h0000, 16'd128, 12'd0, 12'd0, 12'd0, 12'd5, 32'hFFFF_FFFF);
        verify_ram("Zero-size guard");

        // Streaming FillRect checks (WIDE_FILL=1) across 1920x1080-scale row & unaligned edges
        seed_pattern();
        stream_wr_cnt = 0;
        begin : blk_wide_fill
            integer r, c, addr, bpp, cyc, errs_w, widx;
            reg [31:0] exp_w, got_w;
            // Test 1: RGB565 GUI panel fill (dx=660, w=600, pitch=3840)
            bpp = 2;
            for (r = 0; r < 2; r = r + 1)
                for (c = 0; c < 600; c = c + 1) begin
                    addr = (1 + r) * 3840 + (660 + c) * bpp;
                    ref_mem[addr + 0] = 8'h33; ref_mem[addr + 1] = 8'h1E;
                end
            @(negedge clk);
            w_cmd_op = 2'd1; w_fmt_rgb888 = 1'b0; w_dst_base = 25'd0; w_src_base = 25'd0;
            w_pitch = 16'd3840; w_dst_x = 12'd660; w_dst_y = 12'd1; w_width = 12'd600; w_height = 12'd2;
            w_fill_color = 32'h0000_1E33; w_cmd_go = 1'b1;
            @(negedge clk); w_cmd_go = 1'b0;
            cyc = 0;
            while (!w_done_pulse && cyc < 50000) begin @(posedge clk); cyc = cyc + 1; end
            if (!w_done_pulse) begin $display("FAIL: wide fill1 timeout"); $finish; end

            // Test 2: RGB565 full 1920px scanline crossing 4KB DDR2 page boundary (dy=4)
            for (r = 0; r < 2; r = r + 1)
                for (c = 0; c < 1920; c = c + 1) begin
                    addr = (4 + r) * 3840 + c * bpp;
                    ref_mem[addr + 0] = 8'hAA; ref_mem[addr + 1] = 8'h55;
                end
            @(negedge clk);
            w_dst_x = 12'd0; w_dst_y = 12'd4; w_width = 12'd1920; w_height = 12'd2;
            w_fill_color = 32'h0000_55AA; w_cmd_go = 1'b1;
            @(negedge clk); w_cmd_go = 1'b0;
            cyc = 0;
            while (!w_done_pulse && cyc < 50000) begin @(posedge clk); cyc = cyc + 1; end
            if (!w_done_pulse) begin $display("FAIL: wide fill2 timeout"); $finish; end

            // Test 3: XRGB8888 unaligned+streaming fill (pitch=2048, dx=3, dy=10, w=300)
            for (r = 0; r < 2; r = r + 1)
                for (c = 0; c < 300; c = c + 1) begin
                    addr = (10 + r) * 2048 + (3 + c) * 4;
                    ref_mem[addr + 0] = 8'h78; ref_mem[addr + 1] = 8'h56;
                    ref_mem[addr + 2] = 8'h34; ref_mem[addr + 3] = 8'h00;
                end
            @(negedge clk);
            w_fmt_rgb888 = 1'b1; w_pitch = 16'd2048; w_dst_x = 12'd3; w_dst_y = 12'd10;
            w_width = 12'd300; w_height = 12'd2; w_fill_color = 32'h0034_5678; w_cmd_go = 1'b1;
            @(negedge clk); w_cmd_go = 1'b0;
            cyc = 0;
            while (!w_done_pulse && cyc < 50000) begin @(posedge clk); cyc = cyc + 1; end
            if (!w_done_pulse) begin $display("FAIL: wide fill3 timeout"); $finish; end
            @(posedge clk);

            errs_w = 0;
            for (widx = 0; widx < RAM_WORDS; widx = widx + 1) begin
                exp_w = {ref_mem[widx*4+3], ref_mem[widx*4+2], ref_mem[widx*4+1], ref_mem[widx*4+0]};
                got_w = wide_mem[widx];
                if (got_w !== exp_w) begin
                    if (errs_w < 8)
                        $display("FAIL [WIDE_FILL] word %0d (0x%04x): got 0x%08x exp 0x%08x",
                                 widx, widx*4, got_w, exp_w);
                    errs_w = errs_w + 1;
                end
            end
            if (errs_w != 0 || stream_wr_cnt == 0) begin
                $display("FAIL [WIDE_FILL]: errs=%0d stream_wr_cnt=%0d", errs_w, stream_wr_cnt);
                $finish;
            end
            $display("PASS [WIDE_FILL] (stream_wr_cnt=%0d)", stream_wr_cnt);
        end

        // Paletted 8bpp FillRect + Overlap-Safe CopyRect test (unaligned pitch=640)
        begin : test_pal8
            integer r, c, addr, errs_p;
            integer widx;
            reg [7:0] ref8 [0:(RAM_WORDS*4)-1];
            for (widx = 0; widx < RAM_WORDS*4; widx = widx + 1) begin
                ref8[widx] = 8'd0;
            end
            for (widx = 0; widx < RAM_WORDS; widx = widx + 1) begin
                u_ram.mem[widx] = 32'd0;
            end

            // Fill 37x5 @ (3, 1) pitch 640 with index 0xA7
            for (r = 0; r < 5; r = r + 1)
                for (c = 0; c < 37; c = c + 1)
                    ref8[(1 + r) * 640 + (3 + c)] = 8'hA7;
            @(negedge clk);
            cmd_op = 2'd1; fmt_rgb888 = 1'b0; fmt_pal8 = 1'b1;
            dst_base = 25'd0; src_base = 25'd0; pitch = 16'd640;
            dst_x = 12'd3; dst_y = 12'd1; width = 12'd37; height = 12'd5;
            fill_color = 32'h0000_00A7; cmd_go = 1'b1;
            @(negedge clk); cmd_go = 1'b0;
            while (!done_pulse) @(posedge clk);

            // Paint distinct marker strip at (3, 1)..(12, 1) -> copy overlapping right (5, 1) and down (6, 2)
            for (c = 0; c < 10; c = c + 1) begin
                for (r = 0; r < 2; r = r + 1)
                    ref8[(1 + r) * 640 + (3 + c)] = 8'h20 + c[7:0] + r[7:0];
            end
            @(negedge clk);
            for (c = 0; c < 10; c = c + 1) begin
                for (r = 0; r < 2; r = r + 1) begin
                    addr = (1 + r) * 640 + (3 + c);
                    u_ram.mem[addr >> 2][(addr & 3)*8 +: 8] = ref8[addr];
                end
            end

            // Same-row rightward overlapping copy (3,1) -> (6,1), w=10, h=2
            for (r = 0; r < 2; r = r + 1)
                for (c = 9; c >= 0; c = c - 1)
                    ref8[(1 + r) * 640 + (6 + c)] = ref8[(1 + r) * 640 + (3 + c)];
            @(negedge clk);
            cmd_op = 2'd2; fmt_rgb888 = 1'b0; fmt_pal8 = 1'b1;
            src_x = 12'd3; src_y = 12'd1; dst_x = 12'd6; dst_y = 12'd1;
            width = 12'd10; height = 12'd2; cmd_go = 1'b1;
            @(negedge clk); cmd_go = 1'b0;
            while (!done_pulse) @(posedge clk);
            @(posedge clk);

            errs_p = 0;
            for (widx = 0; widx < 4096; widx = widx + 1) begin
                reg [31:0] exp_p;
                exp_p = {ref8[widx*4+3], ref8[widx*4+2], ref8[widx*4+1], ref8[widx*4+0]};
                if (u_ram.mem[widx] !== exp_p) begin
                    if (errs_p < 8)
                        $display("FAIL [PAL8] word %0d: got 0x%08x exp 0x%08x", widx, u_ram.mem[widx], exp_p);
                    errs_p = errs_p + 1;
                end
            end
            if (errs_p != 0) $finish;
            $display("PASS [PAL8 fill + overlap-safe copy]");
        end

        $display("ALL M3 BLITTER_2D TESTS PASSED");
        $finish;
    end

endmodule
