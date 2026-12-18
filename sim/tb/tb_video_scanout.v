// SPDX-License-Identifier: GPL-3.0-or-later
// Icarus Verilog Testbench for video_ctrl (RGB565 + XRGB8888 Scanout, Async CDC,
// Concurrent 2D Blitter Arbiter Contention, and 64x64 ARGB Cursor Overlay)

`timescale 1ns / 1ps

module tb_video_scanout;

    localparam integer MEM_ADDR_W = 25;

    reg clk      = 1'b0; // 25 MHz bus clock
    reg pix0_clk = 1'b0; // 31.25 MHz async pixel clock (non-integer ratio)
    reg rst_n    = 1'b0;

    always #20 clk      = ~clk;
    always #16 pix0_clk = ~pix0_clk;

    // AHB-Lite Slave signals
    reg         hsel      = 1'b0;
    reg  [1:0]  htrans    = 2'b00;
    reg         hwrite    = 1'b0;
    reg  [31:0] haddr     = 32'd0;
    reg  [31:0] hwdata    = 32'd0;
    wire [31:0] hrdata;
    wire        hreadyout, hresp;

    // Interconnect memory arbiter wires (VID0 > VID1 > BLIT > DC > IC)
    wire                  vid0_req, vid0_we, vid0_burst, vid0_rvalid, vid0_ready;
    wire [MEM_ADDR_W-1:2] vid0_addr;
    wire [31:0]           vid0_wdata, vid0_rdata;
    wire [3:0]            vid0_wstrb;

    wire                  blit_req, blit_we, blit_burst, blit_rvalid, blit_ready;
    wire [1:0]            blit_stream;
    wire [MEM_ADDR_W-1:2] blit_addr;
    wire [31:0]           blit_wdata, blit_rdata;
    wire [3:0]            blit_wstrb;

    wire                  mem_req, mem_we, mem_burst, mem_rvalid, mem_ready;
    wire [MEM_ADDR_W-1:2] mem_addr;
    wire [31:0]           mem_wdata, mem_rdata;
    wire [3:0]            mem_wstrb;

    wire vga_irq, vid0_clk_sel_ext, vid0_clk_prog_req, vid1_clk_sel_ext, vid1_clk_prog_req;
    wire [7:0] vid0_m, vid0_d, vid1_m, vid1_d;
    wire vid0_hsync, vid0_vsync, vid0_de;
    wire [7:0] vid0_r, vid0_g, vid0_b;
    wire vid1_hsync, vid1_vsync, vid1_de;
    wire [7:0] vid1_r, vid1_g, vid1_b;
    tri1 vga_scl, vga_sda, enc_scl, enc_sda;

    video_ctrl #(
        .MEM_ADDR_W (MEM_ADDR_W),
        .DUAL_HEAD  (0)
    ) dut (
        .clk                (clk),
        .rst_n              (rst_n),
        .pix0_clk           (pix0_clk),
        .pix1_clk           (pix0_clk),
        .hsel               (hsel),
        .htrans             (htrans),
        .hwrite             (hwrite),
        .haddr              (haddr),
        .hwdata             (hwdata),
        .hready_in          (hreadyout),
        .hrdata             (hrdata),
        .hreadyout          (hreadyout),
        .hresp              (hresp),
        .vid0_mem_req       (vid0_req),
        .vid0_mem_we        (vid0_we),
        .vid0_mem_burst     (vid0_burst),
        .vid0_mem_stream    (),
        .vid0_mem_addr      (vid0_addr),
        .vid0_mem_wdata     (vid0_wdata),
        .vid0_mem_wstrb     (vid0_wstrb),
        .vid0_mem_rdata     (vid0_rdata),
        .vid0_mem_rdata_hi  (32'd0),
        .vid0_mem_rvalid    (vid0_rvalid),
        .vid0_mem_rvalid_wide(1'b0),
        .vid0_mem_ready     (vid0_ready),
        .vid1_mem_req       (),
        .vid1_mem_we        (),
        .vid1_mem_burst     (),
        .vid1_mem_stream    (),
        .vid1_mem_addr      (),
        .vid1_mem_wdata     (),
        .vid1_mem_wstrb     (),
        .vid1_mem_rdata     (32'd0),
        .vid1_mem_rdata_hi  (32'd0),
        .vid1_mem_rvalid    (1'b0),
        .vid1_mem_rvalid_wide(1'b0),
        .vid1_mem_ready     (1'b0),
        .blit_mem_req       (blit_req),
        .blit_mem_we        (blit_we),
        .blit_mem_burst     (blit_burst),
        .blit_mem_stream    (blit_stream),
        .blit_mem_addr      (blit_addr),
        .blit_mem_wdata     (blit_wdata),
        .blit_mem_wstrb     (blit_wstrb),
        .blit_mem_rdata     (blit_rdata),
        .blit_mem_rvalid    (blit_rvalid),
        .blit_mem_ready     (blit_ready),
        .vga_irq            (vga_irq),
        .vid0_clk_sel_ext   (vid0_clk_sel_ext),
        .vid0_clk_prog_req  (vid0_clk_prog_req),
        .vid0_clk_prog_m    (vid0_m),
        .vid0_clk_prog_d    (vid0_d),
        .vid0_clk_prog_busy (1'b0),
        .vid0_clk_locked    (1'b1),
        .vid1_clk_sel_ext   (vid1_clk_sel_ext),
        .vid1_clk_prog_req  (vid1_clk_prog_req),
        .vid1_clk_prog_m    (vid1_m),
        .vid1_clk_prog_d    (vid1_d),
        .vid1_clk_prog_busy (1'b0),
        .vid1_clk_locked    (1'b0),
        .vid0_hsync         (vid0_hsync),
        .vid0_vsync         (vid0_vsync),
        .vid0_de            (vid0_de),
        .vid0_r             (vid0_r),
        .vid0_g             (vid0_g),
        .vid0_b             (vid0_b),
        .vid1_hsync         (vid1_hsync),
        .vid1_vsync         (vid1_vsync),
        .vid1_de            (vid1_de),
        .vid1_r             (vid1_r),
        .vid1_g             (vid1_g),
        .vid1_b             (vid1_b),
        .vga_scl            (vga_scl),
        .vga_sda            (vga_sda),
        .enc_scl            (enc_scl),
        .enc_sda            (enc_sda)
    );

    ahb_interconnect #(
        .MEM_ADDR_W (MEM_ADDR_W)
    ) u_arb (
        .clk               (clk),
        .rst_n             (rst_n),
        .i_haddr           (32'd0),
        .i_htrans          (2'b00),
        .i_hready          (),
        .i_hresp           (),
        .i_hrdata          (),
        .d_haddr           (32'd0),
        .d_hwrite          (1'b0),
        .d_htrans          (2'b00),
        .d_hsize           (3'd2),
        .d_hwdata          (32'd0),
        .d_hready          (),
        .d_hresp           (),
        .d_hrdata          (),
        .ia_boot_hsel      (),
        .ia_boot_hrdata    (32'd0),
        .ia_boot_hreadyout (1'b1),
        .ia_boot_hresp     (1'b0),
        .db_boot_hsel      (),
        .db_boot_hrdata    (32'd0),
        .db_boot_hreadyout (1'b1),
        .db_boot_hresp     (1'b0),
        .ic_hsel           (),
        .ic_hrdata         (32'd0),
        .ic_hreadyout      (1'b1),
        .ic_hresp          (1'b0),
        .dc_hsel           (),
        .dc_hrdata         (32'd0),
        .dc_hreadyout      (1'b1),
        .dc_hresp          (1'b0),
        .tim_hsel          (),
        .tim_hrdata        (32'd0),
        .tim_hreadyout     (1'b1),
        .tim_hresp         (1'b0),
        .gpio_hsel         (),
        .gpio_hrdata       (32'd0),
        .gpio_hreadyout    (1'b1),
        .gpio_hresp        (1'b0),
        .spi_hsel          (),
        .spi_hrdata        (32'd0),
        .spi_hreadyout     (1'b1),
        .spi_hresp         (1'b0),
        .aud_ctrl_hsel     (),
        .aud_ctrl_hrdata   (32'd0),
        .aud_ctrl_hreadyout(1'b1),
        .aud_ctrl_hresp    (1'b0),
        .aud_i2s_hsel      (),
        .aud_i2s_hrdata    (32'd0),
        .aud_i2s_hreadyout (1'b1),
        .aud_i2s_hresp     (1'b0),
        .eth_hsel          (),
        .eth_hrdata        (32'd0),
        .eth_hreadyout     (1'b1),
        .eth_hresp         (1'b0),
        .usb_hsel          (),
        .usb_hrdata        (32'd0),
        .usb_hreadyout     (1'b1),
        .usb_hresp         (1'b0),
        .scratch_hsel      (),
        .scratch_hrdata    (32'd0),
        .scratch_hreadyout (1'b1),
        .scratch_hresp     (1'b0),
        .vga_hsel          (),
        .vga_hrdata        (32'd0),
        .vga_hreadyout     (1'b1),
        .vga_hresp         (1'b0),
        .crypto_hsel       (),
        .crypto_hrdata     (32'd0),
        .crypto_hreadyout  (1'b1),
        .crypto_hresp      (1'b0),
        .vid0_mem_req      (vid0_req),
        .vid0_mem_we       (vid0_we),
        .vid0_mem_burst    (vid0_burst),
        .vid0_mem_stream   (2'd0),
        .vid0_mem_addr     (vid0_addr),
        .vid0_mem_wdata    (vid0_wdata),
        .vid0_mem_wstrb    (vid0_wstrb),
        .vid0_mem_rdata    (vid0_rdata),
        .vid0_mem_rdata_hi (),
        .vid0_mem_rvalid   (vid0_rvalid),
        .vid0_mem_rvalid_wide (),
        .vid0_mem_ready    (vid0_ready),
        .vid1_mem_req      (1'b0),
        .vid1_mem_we       (1'b0),
        .vid1_mem_burst    (1'b0),
        .vid1_mem_stream   (2'd0),
        .vid1_mem_addr     ({(MEM_ADDR_W-2){1'b0}}),
        .vid1_mem_wdata    (32'd0),
        .vid1_mem_wstrb    (4'd0),
        .vid1_mem_rdata    (),
        .vid1_mem_rdata_hi (),
        .vid1_mem_rvalid   (),
        .vid1_mem_rvalid_wide (),
        .vid1_mem_ready    (),
        .blit_mem_req      (blit_req),
        .blit_mem_we       (blit_we),
        .blit_mem_burst    (blit_burst),
        .blit_mem_stream   (blit_stream),
        .blit_mem_addr     (blit_addr),
        .blit_mem_wdata    (blit_wdata),
        .blit_mem_wstrb    (blit_wstrb),
        .blit_mem_rdata    (blit_rdata),
        .blit_mem_rvalid   (blit_rvalid),
        .blit_mem_ready    (blit_ready),
        .aud_mem_req       (1'b0),
        .aud_mem_we        (1'b0),
        .aud_mem_burst     (1'b0),
        .aud_mem_addr      ({(MEM_ADDR_W-2){1'b0}}),
        .aud_mem_wdata     (32'd0),
        .aud_mem_wstrb     (4'd0),
        .aud_mem_rdata     (),
        .aud_mem_rvalid    (),
        .aud_mem_ready     (),
        .ic_mem_req        (1'b0),
        .ic_mem_we         (1'b0),
        .ic_mem_burst      (1'b0),
        .ic_mem_addr       ({(MEM_ADDR_W-2){1'b0}}),
        .ic_mem_wdata      (32'd0),
        .ic_mem_wstrb      (4'd0),
        .ic_mem_rdata      (),
        .ic_mem_rvalid     (),
        .ic_mem_ready      (),
        .dc_mem_req        (1'b0),
        .dc_mem_we         (1'b0),
        .dc_mem_burst      (1'b0),
        .dc_mem_addr       ({(MEM_ADDR_W-2){1'b0}}),
        .dc_mem_wdata      (32'd0),
        .dc_mem_wstrb      (4'd0),
        .dc_mem_rdata      (),
        .dc_mem_rvalid     (),
        .dc_mem_ready      (),
        .mem_req           (mem_req),
        .mem_we            (mem_we),
        .mem_burst         (mem_burst),
        .mem_stream        (),
        .mem_addr          (mem_addr),
        .mem_wdata         (mem_wdata),
        .mem_wstrb         (mem_wstrb),
        .mem_rdata         (mem_rdata),
        .mem_rdata_hi      (32'd0),
        .mem_rvalid        (mem_rvalid),
        .mem_rvalid_wide   (1'b0),
        .mem_ready         (mem_ready)
    );

    sim_ram #(
        .ADDR_BITS  (15), // 128 KB window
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

    task ahb_write(input [31:0] addr, input [31:0] val);
        begin
            @(negedge clk);
            hsel   = 1'b1;
            htrans = 2'b10;
            hwrite = 1'b1;
            haddr  = addr;
            @(negedge clk);
            hsel   = 1'b0;
            htrans = 2'b00;
            hwrite = 1'b0;
            hwdata = val;
            @(negedge clk);
        end
    endtask

    task ahb_read(input [31:0] addr, output [31:0] val);
        begin
            @(negedge clk);
            hsel   = 1'b1;
            htrans = 2'b10;
            hwrite = 1'b0;
            haddr  = addr;
            @(negedge clk);
            hsel   = 1'b0;
            htrans = 2'b00;
            @(posedge clk);
            #1 val = hrdata;
        end
    endtask

    // Frame pixel capture in pix0_clk domain (up to 64x16)
    reg [23:0] cap_frame [0:15][0:63];
    integer cap_x = 0, cap_y = 0, cap_active = 0;

    task capture_next_frame;
        reg prev_vs;
        integer timeout;
        begin
            timeout = 0;
            // Wait for VSync rising or vsync boundary cleanly (hsync_pol=0 -> vsync idles high, pulse low)
            while (vid0_vsync === 1'b1 && timeout < 10000) begin
                @(posedge pix0_clk);
                timeout = timeout + 1;
            end
            while (vid0_vsync === 1'b0 && timeout < 10000) begin
                @(posedge pix0_clk);
                timeout = timeout + 1;
            end
            cap_y = 0;
            cap_x = 0;
            while (cap_y < 16 && timeout < 20000) begin
                @(posedge pix0_clk);
                timeout = timeout + 1;
                if (vid0_de) begin
                    if (cap_x < 64 && cap_y < 16)
                        cap_frame[cap_y][cap_x] = {vid0_r, vid0_g, vid0_b};
                    cap_x = cap_x + 1;
                    if (cap_x == 64) begin
                        cap_x = 0;
                        cap_y = cap_y + 1;
                    end
                end
            end
            if (cap_y != 16) begin
                $display("FAIL: frame capture timeout cap_y=%0d", cap_y);
                $finish;
            end
        end
    endtask

    integer x, y;
    reg [31:0] st_val;

    initial begin
        #100 rst_n = 1'b1;
        #100;

        // Clear cursor bitmap (1024 words = 0 -> transparent)
        for (x = 0; x < 1024; x = x + 1)
            ahb_write(32'h1000_7000 + (x << 2), 32'd0);

        // Set cursor palette:
        // 0: transparent, 1: opaque green (0xFF_00FF00), 2: 50% red (0x80_FF0000), 3: XOR (0x01_000000)
        ahb_write(32'h1000_6400, 32'h0000_0000);
        ahb_write(32'h1000_6404, 32'hFF00_FF00);
        ahb_write(32'h1000_6408, 32'h80FF_0000);
        ahb_write(32'h1000_640C, 32'h0100_0000);

        // Row 0 of cursor (word 0 = cols 0..3): [1, 2, 3, 0]
        ahb_write(32'h1000_7000, 32'h00_03_02_01);

        // Configure 64x16 RGB565 scanout at base 0x0000_0000, pitch = 128
        // Fill background framebuffer via blitter to solid blue RGB565 (0x001F -> 0x00,0x00,0xFF)
        ahb_write(32'h1000_6204, 32'h0000_0000); // BLIT_DST_BASE
        ahb_write(32'h1000_620C, 32'd128);        // BLIT_PITCH
        ahb_write(32'h1000_6214, 32'd0);          // BLIT_DST_XY (0,0)
        ahb_write(32'h1000_6218, {16'd16, 16'd64}); // BLIT_SIZE (64x16)
        ahb_write(32'h1000_621C, 32'h0000_001F);  // BLIT_COLOR (blue RGB565)
        ahb_write(32'h1000_6200, 32'd1);          // GO FILL
        ahb_read(32'h1000_6004, st_val);
        while (st_val[3]) ahb_read(32'h1000_6004, st_val);

        // Put cursor at (10, 4) with hotspot (0, 0)
        ahb_write(32'h1000_6284, {16'd4, 16'd10});
        ahb_write(32'h1000_6288, 32'd0);
        ahb_write(32'h1000_6280, 32'd1);

        // Enable 64x16 RGB565 display
        ahb_write(32'h1000_6008, 32'h0000_0000);
        ahb_write(32'h1000_600C, 32'd128);
        ahb_write(32'h1000_6014, {16'd88, 16'd64}); // htot=88, hact=64
        ahb_write(32'h1000_6018, {16'd76, 16'd68});
        ahb_write(32'h1000_601C, {16'd22, 16'd16}); // vtot=22, vact=16
        ahb_write(32'h1000_6020, {16'd19, 16'd17});
        ahb_write(32'h1000_6024, 32'd0);
        ahb_write(32'h1000_6000, 32'h0000_0009); // EN + VSYNC_IRQ_EN

        // Issue concurrent offscreen blits while frame scans out to verify VID0 > BLIT arbitration!
        ahb_write(32'h1000_6204, 32'h0001_0000);
        ahb_write(32'h1000_620C, 32'd128);
        ahb_write(32'h1000_6214, 32'd0);
        ahb_write(32'h1000_6218, {16'd16, 16'd64});
        ahb_write(32'h1000_621C, 32'h0000_FFFF);
        ahb_write(32'h1000_6200, 32'd1);

        capture_next_frame();
        capture_next_frame(); // 2nd frame guarantees blitter & cursor settled

        ahb_read(32'h1000_6004, st_val);
        if (st_val[1] !== 1'b0) begin
            $display("FAIL: RGB565 dma_overrun asserted! status=0x%08x", st_val);
            $finish;
        end

        // Verify pixels: bg is RGB(0,0,255); at y=4, x=10 is opaque green, x=11 is 50% red+blue (~127,0,127),
        // x=12 is XOR blue (~0,0,255 = RGB(255,255,0)), x=13 is transparent blue!
        if (cap_frame[0][0] !== 24'h00_00_FF) begin
            $display("FAIL: RGB565 bg (0,0) = 0x%06x exp 0x0000FF", cap_frame[0][0]);
            $finish;
        end
        if (cap_frame[4][10] !== 24'h00_FF_00) begin
            $display("FAIL: RGB565 cur opaque (10,4) = 0x%06x exp 0x00FF00", cap_frame[4][10]);
            $finish;
        end
        if (cap_frame[4][11] !== 24'h7F_00_7F) begin
            $display("FAIL: RGB565 cur 50%% blend (11,4) = 0x%06x exp 0x7F007F", cap_frame[4][11]);
            $finish;
        end
        if (cap_frame[4][12] !== 24'hFF_FF_00) begin
            $display("FAIL: RGB565 cur XOR (12,4) = 0x%06x exp 0xFFFF00", cap_frame[4][12]);
            $finish;
        end
        if (cap_frame[4][13] !== 24'h00_00_FF) begin
            $display("FAIL: RGB565 cur transp (13,4) = 0x%06x exp 0x0000FF", cap_frame[4][13]);
            $finish;
        end
        $display("PASS [RGB565 scanout + cursor overlay + concurrent blitter + overrun=0]");

        // Ensure Test 1's concurrent offscreen blit completed before configuring Test 2
        ahb_read(32'h1000_6004, st_val);
        while (st_val[3]) ahb_read(32'h1000_6004, st_val);

        // Test 2: XRGB8888 with viewport origin (4,2), pitch 320, negative cursor (-1, -1) w/ hotspot (0,0)
        // Base = 0x8000; fill 80x20 XRGB8888 to 0x00123456
        ahb_write(32'h1000_6204, 32'h0000_8000);
        ahb_write(32'h1000_620C, 32'd320);
        ahb_write(32'h1000_6214, 32'd0);
        ahb_write(32'h1000_6218, {16'd20, 16'd80});
        ahb_write(32'h1000_621C, 32'h0012_3456);
        ahb_write(32'h1000_6200, 32'h5); // OP_FILL | FMT_RGB888
        ahb_read(32'h1000_6004, st_val);
        while (st_val[3]) ahb_read(32'h1000_6004, st_val);

        // Place cursor at virt (3, 2) -> origin=(4,2) means screen (-1, 0), so col 1 (50% red) lands on screen (0,0)!
        ahb_write(32'h1000_6284, {16'd2, 16'd3});
        ahb_write(32'h1000_6288, 32'd0);

        ahb_write(32'h1000_6000, 32'd0); // disable cleanly
        ahb_write(32'h1000_6008, 32'h0000_8000);
        ahb_write(32'h1000_600C, 32'd320);
        ahb_write(32'h1000_6014, {16'd224, 16'd64}); // Keep within sim_ram LATENCY=4 @ 25MHz BW
        ahb_write(32'h1000_6018, {16'd120, 16'd100});
        ahb_write(32'h1000_601C, {16'd32,  16'd16});
        ahb_write(32'h1000_6020, {16'd20,  16'd18});
        ahb_write(32'h1000_6024, {16'd2, 16'd4}); // origin x=4, y=2
        ahb_write(32'h1000_6004, 32'h0000_0013); // W1C
        ahb_write(32'h1000_6000, 32'h0000_0029); // EN + FMT_RGB888 + VSYNC_IRQ_EN

        capture_next_frame();
        capture_next_frame();

        ahb_read(32'h1000_6004, st_val);
        if (st_val[1] !== 1'b0) begin
            $display("FAIL: XRGB8888 dma_overrun asserted! status=0x%08x", st_val);
            $finish;
        end
        if (cap_frame[0][2] !== 24'h12_34_56) begin
            $display("FAIL: XRGB8888 bg (2,0) = 0x%06x exp 0x123456", cap_frame[0][2]);
            $finish;
        end
        // Screen (0,0) = virt (4,2) = cursor col 1 (0x80_FF0000 over 0x123456):
        // R=(8*255+8*0x12)>>4 = (2040+144)>>4 = 136=0x88; G=(8*0x34)>>4=0x1A; B=(8*0x56)>>4=0x2B
        if (cap_frame[0][0] !== 24'h88_1A_2B) begin
            $display("FAIL: XRGB8888 clipped cur (0,0) = 0x%06x exp 0x881A2B", cap_frame[0][0]);
            $finish;
        end
        // Screen (1,0) = virt (5,2) = cursor col 2 XOR -> ~0x123456 = 0xEDCBA9
        if (cap_frame[0][1] !== 24'hED_CB_A9) begin
            $display("FAIL: XRGB8888 clipped cur XOR (1,0) = 0x%06x exp 0xEDCBA9", cap_frame[0][1]);
            $finish;
        end

        $display("PASS [XRGB8888 scanout + offset origin + clipped cursor + overrun=0]");

        // Test 3: Paletted 8bpp CLUT (0x800..0xBFF) + unaligned origin (1,0) + cursor overlay
        ahb_write(32'h1000_6800 + (32'h42 * 4), 32'h00_AA_55_CC); // index 0x42
        ahb_write(32'h1000_6800 + (32'h43 * 4), 32'h00_11_22_33); // index 0x43
        // Fill 80x20 paletted 8bpp at 0x10000 pitch 80 with 0x42
        ahb_write(32'h1000_6204, 32'h0001_0000);
        ahb_write(32'h1000_620C, 32'd80);
        ahb_write(32'h1000_6214, 32'd0);
        ahb_write(32'h1000_6218, {16'd20, 16'd80});
        ahb_write(32'h1000_621C, 32'h0000_0042);
        ahb_write(32'h1000_6200, 32'h9); // OP_FILL | FMT_PAL8 (bit 3)
        ahb_read(32'h1000_6004, st_val);
        while (st_val[3]) ahb_read(32'h1000_6004, st_val);
        // Paint 1x1 pixel at (3, 0) with 0x43
        ahb_write(32'h1000_6214, {16'd0, 16'd3});
        ahb_write(32'h1000_6218, {16'd1, 16'd1});
        ahb_write(32'h1000_621C, 32'h0000_0043);
        ahb_write(32'h1000_6200, 32'h9);
        ahb_read(32'h1000_6004, st_val);
        while (st_val[3]) ahb_read(32'h1000_6004, st_val);

        ahb_write(32'h1000_6280, 32'd0); // disable cursor for clean background readback
        ahb_write(32'h1000_6000, 32'd0);
        ahb_write(32'h1000_6008, 32'h0001_0000);
        ahb_write(32'h1000_600C, 32'd80);
        ahb_write(32'h1000_6024, {16'd0, 16'd1}); // origin x=1 -> virt(3,0) appears at screen(2,0)
        ahb_write(32'h1000_6004, 32'h0000_0013);
        ahb_write(32'h1000_6000, 32'h0000_0209); // EN + FMT_PAL8 (bit 9) + VSYNC_IRQ_EN

        capture_next_frame();
        capture_next_frame();
        ahb_read(32'h1000_6004, st_val);
        if (st_val[1] !== 1'b0) begin
            $display("FAIL: PAL8 dma_overrun asserted! status=0x%08x", st_val);
            $finish;
        end
        if (cap_frame[0][0] !== 24'hAA_55_CC) begin
            $display("FAIL: PAL8 px(0,0) = 0x%06x exp 0xAA55CC", cap_frame[0][0]);
            $finish;
        end
        if (cap_frame[0][2] !== 24'h11_22_33) begin
            $display("FAIL: PAL8 unaligned px(2,0) = 0x%06x exp 0x112233", cap_frame[0][2]);
            $finish;
        end
        if (cap_frame[0][3] !== 24'hAA_55_CC) begin
            $display("FAIL: PAL8 px(3,0) = 0x%06x exp 0xAA55CC", cap_frame[0][3]);
            $finish;
        end
        $display("PASS [PAL8 CLUT scanout + unaligned origin + overrun=0]");

        $display("ALL M3 VIDEO_SCANOUT TESTS PASSED");
        $finish;
    end

endmodule
