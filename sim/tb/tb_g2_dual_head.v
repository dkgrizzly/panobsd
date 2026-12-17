// SPDX-License-Identifier: GPL-3.0-or-later
// Icarus Verilog Testbench for M4 G2 Independent Dual-Head Extended Desktop & CH7301C DDR TX

`timescale 1ns / 1ps

module tb_g2_dual_head;

    localparam integer MEM_ADDR_W = 27;

    reg clk      = 1'b0; // 50 MHz G2 bus clock
    reg pix0_clk = 1'b0; // 31.25 MHz async Head 0 pixel clock
    reg pix1_clk = 1'b0; // 27.78 MHz async Head 1 pixel clock
    reg rst_n    = 1'b0;

    always #10 clk      = ~clk;
    always #16 pix0_clk = ~pix0_clk;
    always #18 pix1_clk = ~pix1_clk;

    reg         hsel   = 1'b0;
    reg  [1:0]  htrans = 2'b00;
    reg         hwrite = 1'b0;
    reg  [31:0] haddr  = 32'd0;
    reg  [31:0] hwdata = 32'd0;
    wire [31:0] hrdata;
    wire        hreadyout, hresp;

    wire                  vid0_req, vid0_we, vid0_burst, vid0_rvalid, vid0_ready;
    wire [MEM_ADDR_W-1:2] vid0_addr;
    wire [31:0]           vid0_wdata, vid0_rdata;
    wire [3:0]            vid0_wstrb;

    wire                  vid1_req, vid1_we, vid1_burst, vid1_rvalid, vid1_ready;
    wire [MEM_ADDR_W-1:2] vid1_addr;
    wire [31:0]           vid1_wdata, vid1_rdata;
    wire [3:0]            vid1_wstrb;

    wire                  blit_req, blit_we, blit_burst, blit_rvalid, blit_ready;
    wire [1:0]            blit_stream;
    wire [MEM_ADDR_W-1:2] blit_addr;
    wire [31:0]           blit_wdata, blit_rdata;
    wire [3:0]            blit_wstrb;

    wire                  mem_req, mem_we, mem_burst, mem_rvalid, mem_ready;
    wire [MEM_ADDR_W-1:2] mem_addr;
    wire [31:0]           mem_wdata, mem_rdata;
    wire [3:0]            mem_wstrb;

    wire vga_irq, vid0_sel, vid0_req_clk, vid1_sel, vid1_req_clk;
    wire [7:0] vid0_m, vid0_d, vid1_m, vid1_d;

    wire vid0_hsync, vid0_vsync, vid0_de;
    wire [7:0] vid0_r, vid0_g, vid0_b;
    wire vid1_hsync, vid1_vsync, vid1_de;
    wire [7:0] vid1_r, vid1_g, vid1_b;
    tri1 vga_scl, vga_sda, enc_scl, enc_sda;

    video_ctrl #(
        .MEM_ADDR_W (MEM_ADDR_W),
        .DUAL_HEAD  (1)
    ) dut (
        .clk                (clk),
        .rst_n              (rst_n),
        .pix0_clk           (pix0_clk),
        .pix1_clk           (pix1_clk),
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
        .vid1_mem_req       (vid1_req),
        .vid1_mem_we        (vid1_we),
        .vid1_mem_burst     (vid1_burst),
        .vid1_mem_stream    (),
        .vid1_mem_addr      (vid1_addr),
        .vid1_mem_wdata     (vid1_wdata),
        .vid1_mem_wstrb     (vid1_wstrb),
        .vid1_mem_rdata     (vid1_rdata),
        .vid1_mem_rdata_hi  (32'd0),
        .vid1_mem_rvalid    (vid1_rvalid),
        .vid1_mem_rvalid_wide(1'b0),
        .vid1_mem_ready     (vid1_ready),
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
        .vid0_clk_sel_ext   (vid0_sel),
        .vid0_clk_prog_req  (vid0_req_clk),
        .vid0_clk_prog_m    (vid0_m),
        .vid0_clk_prog_d    (vid0_d),
        .vid0_clk_prog_busy (1'b0),
        .vid0_clk_locked    (1'b1),
        .vid1_clk_sel_ext   (vid1_sel),
        .vid1_clk_prog_req  (vid1_req_clk),
        .vid1_clk_prog_m    (vid1_m),
        .vid1_clk_prog_d    (vid1_d),
        .vid1_clk_prog_busy (1'b0),
        .vid1_clk_locked    (1'b1),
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

    wire        dvi0_hsync, dvi0_vsync, dvi0_de, dvi0_clk_p, dvi0_clk_n, dvi0_rst_n;
    wire [11:0] dvi0_data;
    dvi_ch7301_tx #(.HAS_CLK_N(1)) u_ch7301_0 (
        .pix_clk(pix0_clk), .pix_clk_90(pix0_clk), .rst_n(rst_n),
        .hsync_in(vid0_hsync), .vsync_in(vid0_vsync), .de_in(vid0_de),
        .r_in(vid0_r), .g_in(vid0_g), .b_in(vid0_b),
        .dvi_hsync(dvi0_hsync), .dvi_vsync(dvi0_vsync), .dvi_de(dvi0_de),
        .dvi_clk_p(dvi0_clk_p), .dvi_clk_n(dvi0_clk_n), .dvi_data(dvi0_data), .dvi_reset_n(dvi0_rst_n)
    );

    wire        dvi1_hsync, dvi1_vsync, dvi1_de, dvi1_clk_p, dvi1_clk_n_unused, dvi1_rst_n;
    wire [11:0] dvi1_data;
    dvi_ch7301_tx #(.HAS_CLK_N(0)) u_ch7301_1 (
        .pix_clk(pix1_clk), .pix_clk_90(pix1_clk), .rst_n(rst_n),
        .hsync_in(vid1_hsync), .vsync_in(vid1_vsync), .de_in(vid1_de),
        .r_in(vid1_r), .g_in(vid1_g), .b_in(vid1_b),
        .dvi_hsync(dvi1_hsync), .dvi_vsync(dvi1_vsync), .dvi_de(dvi1_de),
        .dvi_clk_p(dvi1_clk_p), .dvi_clk_n(dvi1_clk_n_unused), .dvi_data(dvi1_data), .dvi_reset_n(dvi1_rst_n)
    );

    ahb_interconnect #(.MEM_ADDR_W(MEM_ADDR_W)) u_arb (
        .clk(clk), .rst_n(rst_n),
        .i_haddr(32'd0), .i_htrans(2'b00), .i_hready(), .i_hresp(), .i_hrdata(),
        .d_haddr(32'd0), .d_hwrite(1'b0), .d_htrans(2'b00), .d_hsize(3'd2), .d_hwdata(32'd0), .d_hready(), .d_hresp(), .d_hrdata(),
        .ia_boot_hsel(), .ia_boot_hrdata(32'd0), .ia_boot_hreadyout(1'b1), .ia_boot_hresp(1'b0),
        .db_boot_hsel(), .db_boot_hrdata(32'd0), .db_boot_hreadyout(1'b1), .db_boot_hresp(1'b0),
        .ic_hsel(), .ic_hrdata(32'd0), .ic_hreadyout(1'b1), .ic_hresp(1'b0),
        .dc_hsel(), .dc_hrdata(32'd0), .dc_hreadyout(1'b1), .dc_hresp(1'b0),
        .tim_hsel(), .tim_hrdata(32'd0), .tim_hreadyout(1'b1), .tim_hresp(1'b0),
        .gpio_hsel(), .gpio_hrdata(32'd0), .gpio_hreadyout(1'b1), .gpio_hresp(1'b0),
        .spi_hsel(), .spi_hrdata(32'd0), .spi_hreadyout(1'b1), .spi_hresp(1'b0),
        .aud_ctrl_hsel(), .aud_ctrl_hrdata(32'd0), .aud_ctrl_hreadyout(1'b1), .aud_ctrl_hresp(1'b0),
        .aud_i2s_hsel(), .aud_i2s_hrdata(32'd0), .aud_i2s_hreadyout(1'b1), .aud_i2s_hresp(1'b0),
        .eth_hsel(), .eth_hrdata(32'd0), .eth_hreadyout(1'b1), .eth_hresp(1'b0),
        .usb_hsel(), .usb_hrdata(32'd0), .usb_hreadyout(1'b1), .usb_hresp(1'b0),
        .scratch_hsel(), .scratch_hrdata(32'd0), .scratch_hreadyout(1'b1), .scratch_hresp(1'b0),
        .vga_hsel(), .vga_hrdata(32'd0), .vga_hreadyout(1'b1), .vga_hresp(1'b0),
        .crypto_hsel(), .crypto_hrdata(32'd0), .crypto_hreadyout(1'b1), .crypto_hresp(1'b0),
        .vid0_mem_req(vid0_req), .vid0_mem_we(vid0_we), .vid0_mem_burst(vid0_burst), .vid0_mem_stream(2'd0),
        .vid0_mem_addr(vid0_addr), .vid0_mem_wdata(vid0_wdata), .vid0_mem_wstrb(vid0_wstrb),
        .vid0_mem_rdata(vid0_rdata), .vid0_mem_rdata_hi(), .vid0_mem_rvalid(vid0_rvalid), .vid0_mem_rvalid_wide(), .vid0_mem_ready(vid0_ready),
        .vid1_mem_req(vid1_req), .vid1_mem_we(vid1_we), .vid1_mem_burst(vid1_burst), .vid1_mem_stream(2'd0),
        .vid1_mem_addr(vid1_addr), .vid1_mem_wdata(vid1_wdata), .vid1_mem_wstrb(vid1_wstrb),
        .vid1_mem_rdata(vid1_rdata), .vid1_mem_rdata_hi(), .vid1_mem_rvalid(vid1_rvalid), .vid1_mem_rvalid_wide(), .vid1_mem_ready(vid1_ready),
        .blit_mem_req(blit_req), .blit_mem_we(blit_we), .blit_mem_burst(blit_burst), .blit_mem_stream(blit_stream),
        .blit_mem_addr(blit_addr), .blit_mem_wdata(blit_wdata), .blit_mem_wstrb(blit_wstrb),
        .blit_mem_rdata(blit_rdata), .blit_mem_rvalid(blit_rvalid), .blit_mem_ready(blit_ready),
        .aud_mem_req(1'b0), .aud_mem_we(1'b0), .aud_mem_burst(1'b0), .aud_mem_addr({(MEM_ADDR_W-2){1'b0}}), .aud_mem_wdata(32'd0), .aud_mem_wstrb(4'd0),
        .aud_mem_rdata(), .aud_mem_rvalid(), .aud_mem_ready(),
        .ic_mem_req(1'b0), .ic_mem_we(1'b0), .ic_mem_burst(1'b0), .ic_mem_addr(25'd0), .ic_mem_wdata(32'd0), .ic_mem_wstrb(4'd0),
        .ic_mem_rdata(), .ic_mem_rvalid(), .ic_mem_ready(),
        .dc_mem_req(1'b0), .dc_mem_we(1'b0), .dc_mem_burst(1'b0), .dc_mem_addr(25'd0), .dc_mem_wdata(32'd0), .dc_mem_wstrb(4'd0),
        .dc_mem_rdata(), .dc_mem_rvalid(), .dc_mem_ready(),
        .mem_req(mem_req), .mem_we(mem_we), .mem_burst(mem_burst), .mem_stream(), .mem_addr(mem_addr),
        .mem_wdata(mem_wdata), .mem_wstrb(mem_wstrb), .mem_rdata(mem_rdata), .mem_rdata_hi(32'd0), .mem_rvalid(mem_rvalid), .mem_rvalid_wide(1'b0), .mem_ready(mem_ready)
    );

    sim_ram #(.ADDR_BITS(16), .LATENCY(3), .MEM_ADDR_W(MEM_ADDR_W)) u_ram (
        .clk(clk), .rst_n(rst_n),
        .mem_req(mem_req), .mem_we(mem_we), .mem_burst(mem_burst), .mem_addr(mem_addr),
        .mem_wdata(mem_wdata), .mem_wstrb(mem_wstrb), .mem_rdata(mem_rdata),
        .mem_rvalid(mem_rvalid), .mem_ready(mem_ready)
    );

    task ahb_write(input [31:0] addr, input [31:0] val);
        begin
            @(negedge clk);
            hsel = 1'b1; htrans = 2'b10; hwrite = 1'b1; haddr = addr;
            @(negedge clk);
            hsel = 1'b0; htrans = 2'b00; hwrite = 1'b0; hwdata = val;
            @(negedge clk);
        end
    endtask

    task ahb_read(input [31:0] addr, output [31:0] val);
        begin
            @(negedge clk);
            hsel = 1'b1; htrans = 2'b10; hwrite = 1'b0; haddr = addr;
            @(negedge clk);
            hsel = 1'b0; htrans = 2'b00;
            @(posedge clk);
            #1 val = hrdata;
        end
    endtask

    // Decode CH7301C IDF=0 12-bit DDR outputs directly from dvi0_data and dvi1_data
    reg [23:0] h0_cap [0:15][0:63];
    reg [23:0] h1_cap [0:15][0:63];

    task capture_dvi0;
        integer cx, cy, tmo;
        reg [11:0] d_rise, d_fall;
        begin
            tmo = 0;
            while (dvi0_vsync === 1'b1 && tmo < 20000) begin @(posedge pix0_clk); tmo = tmo + 1; end
            while (dvi0_vsync === 1'b0 && tmo < 20000) begin @(posedge pix0_clk); tmo = tmo + 1; end
            cx = 0; cy = 0;
            while (cy < 16 && tmo < 40000) begin
                @(posedge pix0_clk);
                #1;
                tmo = tmo + 1;
                if (dvi0_de) begin
                    d_rise = dvi0_data;
                    @(negedge pix0_clk);
                    #1 d_fall = dvi0_data;
                    if (cx < 64 && cy < 16)
                        h0_cap[cy][cx] = {d_fall[11:4], d_fall[3:0], d_rise[11:8], d_rise[7:0]};
                    cx = cx + 1;
                    if (cx == 64) begin cx = 0; cy = cy + 1; end
                end
            end
            if (cy != 16) begin $display("FAIL: dvi0 timeout cy=%0d", cy); $finish; end
        end
    endtask

    task capture_dvi1;
        integer cx, cy, tmo;
        reg [11:0] d_rise, d_fall;
        begin
            tmo = 0;
            while (dvi1_vsync === 1'b1 && tmo < 20000) begin @(posedge pix1_clk); tmo = tmo + 1; end
            while (dvi1_vsync === 1'b0 && tmo < 20000) begin @(posedge pix1_clk); tmo = tmo + 1; end
            cx = 0; cy = 0;
            while (cy < 16 && tmo < 40000) begin
                @(posedge pix1_clk);
                #1;
                tmo = tmo + 1;
                if (dvi1_de) begin
                    d_rise = dvi1_data;
                    @(negedge pix1_clk);
                    #1 d_fall = dvi1_data;
                    if (cx < 64 && cy < 16)
                        h1_cap[cy][cx] = {d_fall[11:4], d_fall[3:0], d_rise[11:8], d_rise[7:0]};
                    cx = cx + 1;
                    if (cx == 64) begin cx = 0; cy = cy + 1; end
                end
            end
            if (cy != 16) begin $display("FAIL: dvi1 timeout cy=%0d", cy); $finish; end
        end
    endtask

    integer i;
    reg [31:0] st0, st1;

    initial begin
        #60 rst_n = 1'b1;
        #60;

        ahb_read(32'h1000_6004, st0);
        if (!st0[16]) begin
            $display("FAIL: DUAL_HEAD_CAP bit not set (st0=0x%08x)", st0);
            $finish;
        end
        if (dvi0_rst_n !== 1'b1 || dvi1_rst_n !== 1'b1) begin
            $display("FAIL: CH7301C reset_n not high");
            $finish;
        end
        if (dvi0_clk_n !== ~dvi0_clk_p) begin
            $display("FAIL: dvi0 differential clock mismatch");
            $finish;
        end

        // Clear cursor & load palette
        for (i = 0; i < 1024; i = i + 1)
            ahb_write(32'h1000_7000 + (i << 2), 32'd0);
        ahb_write(32'h1000_6400, 32'h0000_0000);
        ahb_write(32'h1000_6404, 32'hFFFF_FFFF); // 1 = Opaque White
        ahb_write(32'h1000_6408, 32'h8000_FF00); // 2 = 50% Green
        ahb_write(32'h1000_640C, 32'h0100_0000); // 3 = XOR
        // Row 0 cols 0..3 = [1, 2, 3, 1]
        ahb_write(32'h1000_7000, 32'h01_03_02_01);

        // Fill virtual 128x16 RGB565 desktop (pitch=256): Left [0..63] Red, Right [64..127] Cyan
        ahb_write(32'h1000_6204, 32'h0);
        ahb_write(32'h1000_620C, 32'd256);
        ahb_write(32'h1000_6214, {16'd0, 16'd0});
        ahb_write(32'h1000_6218, {16'd16, 16'd64});
        ahb_write(32'h1000_621C, 32'hF800);
        ahb_write(32'h1000_6200, 32'd1);
        ahb_read(32'h1000_6004, st0);
        while (st0[3]) ahb_read(32'h1000_6004, st0);

        ahb_write(32'h1000_6214, {16'd0, 16'd64});
        ahb_write(32'h1000_6218, {16'd16, 16'd64});
        ahb_write(32'h1000_621C, 32'h07FF);
        ahb_write(32'h1000_6200, 32'd1);
        ahb_read(32'h1000_6004, st0);
        while (st0[3]) ahb_read(32'h1000_6004, st0);

        // Cursor at virtual (62, 4) straddling Head 0 [62..63] and Head 1 [0..1]
        ahb_write(32'h1000_6284, {16'd4, 16'd62});
        ahb_write(32'h1000_6288, 32'd0);
        ahb_write(32'h1000_6280, 32'd1);

        // Enable Head 0 (64x16 @ origin 0,0) and Head 1 (64x16 @ origin 64,0) simultaneously
        ahb_write(32'h1000_6008, 32'd0);
        ahb_write(32'h1000_600C, 32'd256);
        ahb_write(32'h1000_6014, {16'd96, 16'd64});
        ahb_write(32'h1000_6018, {16'd76, 16'd68});
        ahb_write(32'h1000_601C, {16'd22, 16'd16});
        ahb_write(32'h1000_6020, {16'd19, 16'd17});
        ahb_write(32'h1000_6024, 32'd0);

        ahb_write(32'h1000_6108, 32'd0);
        ahb_write(32'h1000_610C, 32'd256);
        ahb_write(32'h1000_6114, {16'd104, 16'd64}); // Different H_TOTAL on Head 1
        ahb_write(32'h1000_6118, {16'd78,  16'd70});
        ahb_write(32'h1000_611C, {16'd24,  16'd16}); // Different V_TOTAL on Head 1
        ahb_write(32'h1000_6120, {16'd20,  16'd18});
        ahb_write(32'h1000_6124, {16'd0,   16'd64}); // Origin = (64, 0)

        ahb_write(32'h1000_6000, 32'd1);
        ahb_write(32'h1000_6100, 32'd1);

        // Capture frames simultaneously from both CH7301C DDR outputs
        fork
            begin capture_dvi0(); capture_dvi0(); end
            begin capture_dvi1(); capture_dvi1(); end
        join

        ahb_read(32'h1000_6004, st0);
        ahb_read(32'h1000_6104, st1);
        if (st0[1] || st1[1]) begin
            $display("FAIL: dual-head dma_overrun! st0=0x%08x st1=0x%08x", st0, st1);
            $finish;
        end

        if (h0_cap[0][0] !== 24'hFF_00_00 || h1_cap[0][0] !== 24'h00_FF_FF) begin
            $display("FAIL: background colors h0=0x%06x h1=0x%06x", h0_cap[0][0], h1_cap[0][0]);
            $finish;
        end
        // Seam cursor checks: Head 0 (62,4)=White, (63,4)=50% Green on Red (127,127,0)
        // Head 1 (0,4)=XOR on Cyan (255,0,0), (1,4)=White
        if (h0_cap[4][62] !== 24'hFF_FF_FF || h0_cap[4][63] !== 24'h7F_7F_00 ||
            h1_cap[4][0]  !== 24'hFF_00_00 || h1_cap[4][1]  !== 24'hFF_FF_FF) begin
            $display("FAIL: seam cursor mismatch h0[62]=0x%06x h0[63]=0x%06x h1[0]=0x%06x h1[1]=0x%06x",
                     h0_cap[4][62], h0_cap[4][63], h1_cap[4][0], h1_cap[4][1]);
            $finish;
        end

        $display("PASS: M4 G2 Dual-Head CH7301C DDR TX + Extended Seam Cursor + Overrun=0");
        $display("ALL M4 G2 DUAL_HEAD RTL TESTS PASSED");
        $finish;
    end

endmodule
