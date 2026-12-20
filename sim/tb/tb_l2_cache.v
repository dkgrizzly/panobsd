// SPDX-License-Identifier: GPL-3.0-or-later
// Icarus Verilog Unit Testbench for Unified Write-Back L2 Cache + L1 I/D + AHB Interconnect.

`timescale 1ns / 1ps

module tb_l2_cache;

    localparam integer MEM_ADDR_W = 25;
    localparam integer L2_IDX_W   = 7; // 128 lines = 2 KB in unit test so full flush & wrap are fast

    reg clk = 1'b0;
    always #10 clk = ~clk;

    reg rst_n = 1'b0;

    // AHB I-port signals
    reg  [31:0] i_haddr = 32'd0;
    reg  [1:0]  i_htrans = 2'b00;
    wire        i_hready;
    wire        i_hresp;
    wire [31:0] i_hrdata;

    // AHB D-port signals
    reg  [31:0] d_haddr = 32'd0;
    reg         d_hwrite = 1'b0;
    reg  [1:0]  d_htrans = 2'b00;
    reg  [2:0]  d_hsize = 3'b010;
    reg  [31:0] d_hwdata = 32'd0;
    wire        d_hready;
    wire        d_hresp;
    wire [31:0] d_hrdata;

    // Slave buses
    wire ia_boot_hsel, db_boot_hsel, ic_hsel, dc_hsel, tim_hsel, gpio_hsel, spi_hsel;
    wire [31:0] ic_hrdata, dc_hrdata;
    wire ic_hreadyout, ic_hresp, dc_hreadyout, dc_hresp;

    // L1 <-> L2 buses
    wire        ic_mem_req, ic_mem_we, ic_mem_burst, ic_mem_rvalid, ic_mem_ready;
    wire [MEM_ADDR_W-1:2] ic_mem_addr;
    wire [31:0] ic_mem_wdata, ic_mem_rdata;
    wire [3:0]  ic_mem_wstrb;

    wire        dc_mem_req, dc_mem_we, dc_mem_burst, dc_mem_uncached, dc_mem_rvalid, dc_mem_ready;
    wire [MEM_ADDR_W-1:2] dc_mem_addr;
    wire [31:0] dc_mem_wdata, dc_mem_rdata;
    wire [3:0]  dc_mem_wstrb;

    // L2 <-> AHB <-> RAM buses
    wire        l2_mem_req, l2_mem_we, l2_mem_burst, l2_mem_rvalid, l2_mem_ready;
    wire [MEM_ADDR_W-1:2] l2_mem_addr;
    wire [31:0] l2_mem_wdata, l2_mem_rdata;
    wire [3:0]  l2_mem_wstrb;

    wire        mem_req, mem_we, mem_burst, mem_rvalid, mem_ready;
    wire [MEM_ADDR_W-1:2] mem_addr;
    wire [31:0] mem_wdata, mem_rdata;
    wire [3:0]  mem_wstrb;

    reg flush_i = 1'b0;
    reg flush_d = 1'b0;
    reg flush_l2 = 1'b0;

    ahb_interconnect #(.MEM_ADDR_W(MEM_ADDR_W)) u_ahb (
        .clk               (clk),
        .rst_n             (rst_n),
        .i_haddr           (i_haddr),
        .i_htrans          (i_htrans),
        .i_hready          (i_hready),
        .i_hresp           (i_hresp),
        .i_hrdata          (i_hrdata),
        .d_haddr           (d_haddr),
        .d_hwrite          (d_hwrite),
        .d_htrans          (d_htrans),
        .d_hsize           (d_hsize),
        .d_hwdata          (d_hwdata),
        .d_hready          (d_hready),
        .d_hresp           (d_hresp),
        .d_hrdata          (d_hrdata),
        .ia_boot_hsel      (ia_boot_hsel),
        .ia_boot_hrdata    (32'd0),
        .ia_boot_hreadyout (1'b1),
        .ia_boot_hresp     (1'b0),
        .db_boot_hsel      (db_boot_hsel),
        .db_boot_hrdata    (32'd0),
        .db_boot_hreadyout (1'b1),
        .db_boot_hresp     (1'b0),
        .ic_hsel           (ic_hsel),
        .ic_hrdata         (ic_hrdata),
        .ic_hreadyout      (ic_hreadyout),
        .ic_hresp          (ic_hresp),
        .dc_hsel           (dc_hsel),
        .dc_hrdata         (dc_hrdata),
        .dc_hreadyout      (dc_hreadyout),
        .dc_hresp          (dc_hresp),
        .tim_hsel          (tim_hsel),
        .tim_hrdata        (32'd0),
        .tim_hreadyout     (1'b1),
        .tim_hresp         (1'b0),
        .gpio_hsel         (gpio_hsel),
        .gpio_hrdata       (32'd0),
        .gpio_hreadyout    (1'b1),
        .gpio_hresp        (1'b0),
        .spi_hsel          (spi_hsel),
        .spi_hrdata        (32'd0),
        .spi_hreadyout     (1'b1),
        .spi_hresp         (1'b0),
        .aud_ctrl_hsel      (), .aud_ctrl_hrdata(32'd0), .aud_ctrl_hreadyout(1'b1), .aud_ctrl_hresp(1'b0),
        .aud_i2s_hsel       (), .aud_i2s_hrdata(32'd0), .aud_i2s_hreadyout(1'b1), .aud_i2s_hresp(1'b0),
        .eth_hsel           (), .eth_hrdata(32'd0), .eth_hreadyout(1'b1), .eth_hresp(1'b0),
        .usb_hsel           (), .usb_hrdata(32'd0), .usb_hreadyout(1'b1), .usb_hresp(1'b0),
        .vga_hsel           (), .vga_hrdata(32'd0), .vga_hreadyout(1'b1), .vga_hresp(1'b0),
        .crypto_hsel        (), .crypto_hrdata(32'd0), .crypto_hreadyout(1'b1), .crypto_hresp(1'b0),
        .vid0_mem_req       (1'b0), .vid0_mem_we(1'b0), .vid0_mem_burst(1'b0), .vid0_mem_stream(2'd0),
        .vid0_mem_addr      (23'd0), .vid0_mem_wdata(32'd0), .vid0_mem_wstrb(4'd0),
        .vid0_mem_rdata     (), .vid0_mem_rdata_hi(), .vid0_mem_rvalid(), .vid0_mem_rvalid_wide(), .vid0_mem_ready(),
        .vid1_mem_req       (1'b0), .vid1_mem_we(1'b0), .vid1_mem_burst(1'b0), .vid1_mem_stream(2'd0),
        .vid1_mem_addr      (23'd0), .vid1_mem_wdata(32'd0), .vid1_mem_wstrb(4'd0),
        .vid1_mem_rdata     (), .vid1_mem_rdata_hi(), .vid1_mem_rvalid(), .vid1_mem_rvalid_wide(), .vid1_mem_ready(),
        .blit_mem_req       (1'b0), .blit_mem_we(1'b0), .blit_mem_burst(1'b0), .blit_mem_stream(2'd0),
        .blit_mem_addr      (23'd0), .blit_mem_wdata(32'd0), .blit_mem_wstrb(4'd0),
        .blit_mem_rdata     (), .blit_mem_rvalid(), .blit_mem_ready(),
        .aud_mem_req        (1'b0), .aud_mem_we(1'b0), .aud_mem_burst(1'b0),
        .aud_mem_addr       (23'd0), .aud_mem_wdata(32'd0), .aud_mem_wstrb(4'd0),
        .aud_mem_rdata      (), .aud_mem_rvalid(), .aud_mem_ready(),
        .ic_mem_req         (1'b0), .ic_mem_we(1'b0), .ic_mem_burst(1'b0),
        .ic_mem_addr        (23'd0), .ic_mem_wdata(32'd0), .ic_mem_wstrb(4'd0),
        .ic_mem_rdata       (), .ic_mem_rvalid(), .ic_mem_ready(),
        .dc_mem_req         (l2_mem_req),
        .dc_mem_we          (l2_mem_we),
        .dc_mem_burst       (l2_mem_burst),
        .dc_mem_addr        (l2_mem_addr),
        .dc_mem_wdata       (l2_mem_wdata),
        .dc_mem_wstrb       (l2_mem_wstrb),
        .dc_mem_rdata       (l2_mem_rdata),
        .dc_mem_rvalid      (l2_mem_rvalid),
        .dc_mem_ready       (l2_mem_ready),
        .mem_req            (mem_req),
        .mem_we             (mem_we),
        .mem_burst          (mem_burst),
        .mem_stream         (),
        .mem_addr           (mem_addr),
        .mem_wdata          (mem_wdata),
        .mem_wstrb          (mem_wstrb),
        .mem_rdata          (mem_rdata),
        .mem_rdata_hi       (32'd0),
        .mem_rvalid         (mem_rvalid),
        .mem_rvalid_wide    (1'b0),
        .mem_ready          (mem_ready)
    );

    icache #(.MEM_ADDR_W(MEM_ADDR_W)) u_ic (
        .clk(clk), .rst_n(rst_n),
        .hsel(ic_hsel), .htrans(i_htrans), .haddr(i_haddr), .hready_in(i_hready),
        .hrdata(ic_hrdata), .hreadyout(ic_hreadyout), .hresp(ic_hresp),
        .flush(flush_i),
        .mem_req(ic_mem_req), .mem_we(ic_mem_we), .mem_burst(ic_mem_burst),
        .mem_addr(ic_mem_addr), .mem_wdata(ic_mem_wdata), .mem_wstrb(ic_mem_wstrb),
        .mem_rdata(ic_mem_rdata), .mem_rvalid(ic_mem_rvalid), .mem_ready(ic_mem_ready)
    );

    dcache #(.MEM_ADDR_W(MEM_ADDR_W), .INDEX_BITS(10)) u_dc (
        .clk(clk), .rst_n(rst_n),
        .hsel(dc_hsel), .htrans(d_htrans), .hwrite(d_hwrite), .hsize(d_hsize),
        .haddr(d_haddr), .hwdata(d_hwdata), .hready_in(d_hready),
        .hrdata(dc_hrdata), .hreadyout(dc_hreadyout), .hresp(dc_hresp),
        .flush(flush_d),
        .mem_req(dc_mem_req), .mem_we(dc_mem_we), .mem_burst(dc_mem_burst), .mem_uncached(dc_mem_uncached),
        .mem_addr(dc_mem_addr), .mem_wdata(dc_mem_wdata), .mem_wstrb(dc_mem_wstrb),
        .mem_rdata(dc_mem_rdata), .mem_rvalid(dc_mem_rvalid), .mem_ready(dc_mem_ready)
    );

    l2_cache #(.MEM_ADDR_W(MEM_ADDR_W), .INDEX_BITS(L2_IDX_W)) u_l2 (
        .clk(clk), .rst_n(rst_n),
        .flush_d(flush_l2),
        .dc_mem_req(dc_mem_req), .dc_mem_we(dc_mem_we), .dc_mem_burst(dc_mem_burst),
        .dc_mem_uncached(dc_mem_uncached), .dc_mem_addr(dc_mem_addr),
        .dc_mem_wdata(dc_mem_wdata), .dc_mem_wstrb(dc_mem_wstrb),
        .dc_mem_rdata(dc_mem_rdata), .dc_mem_rvalid(dc_mem_rvalid), .dc_mem_ready(dc_mem_ready),
        .ic_mem_req(ic_mem_req), .ic_mem_addr(ic_mem_addr),
        .ic_mem_rdata(ic_mem_rdata), .ic_mem_rvalid(ic_mem_rvalid), .ic_mem_ready(ic_mem_ready),
        .mem_req(l2_mem_req), .mem_we(l2_mem_we), .mem_burst(l2_mem_burst),
        .mem_addr(l2_mem_addr), .mem_wdata(l2_mem_wdata), .mem_wstrb(l2_mem_wstrb),
        .mem_rdata(l2_mem_rdata), .mem_rvalid(l2_mem_rvalid), .mem_ready(l2_mem_ready)
    );

    sim_ram #(.ADDR_BITS(12), .LATENCY(4), .MEM_ADDR_W(MEM_ADDR_W)) u_ram (
        .clk(clk), .rst_n(rst_n),
        .mem_req(mem_req), .mem_we(mem_we), .mem_burst(mem_burst),
        .mem_addr(mem_addr), .mem_wdata(mem_wdata), .mem_wstrb(mem_wstrb),
        .mem_rdata(mem_rdata), .mem_rvalid(mem_rvalid), .mem_ready(mem_ready)
    );

    task ahb_d_write(input [31:0] addr, input [2:0] size, input [31:0] data);
        begin
            @(posedge clk);
            while (!d_hready) @(posedge clk);
            d_haddr  <= addr;
            d_hwrite <= 1'b1;
            d_htrans <= 2'b10;
            d_hsize  <= size;
            @(posedge clk);
            while (!d_hready) @(posedge clk);
            d_htrans <= 2'b00;
            d_hwrite <= 1'b0;
            d_hwdata <= data;
            @(posedge clk);
            while (!d_hready) @(posedge clk);
        end
    endtask

    task ahb_d_read(input [31:0] addr, output [31:0] data, output integer cycles);
        begin
            cycles = 0;
            @(posedge clk);
            while (!d_hready) @(posedge clk);
            d_haddr  <= addr;
            d_hwrite <= 1'b0;
            d_htrans <= 2'b10;
            d_hsize  <= 3'b010;
            @(posedge clk);
            while (!d_hready) @(posedge clk);
            d_htrans <= 2'b00;
            @(posedge clk);
            cycles = 1;
            while (!d_hready) begin
                @(posedge clk);
                cycles = cycles + 1;
            end
            data = d_hrdata;
        end
    endtask

    task ahb_i_read(input [31:0] addr, output [31:0] data, output integer cycles);
        begin
            cycles = 0;
            @(posedge clk);
            while (!i_hready) @(posedge clk);
            i_haddr  <= addr;
            i_htrans <= 2'b10;
            @(posedge clk);
            while (!i_hready) @(posedge clk);
            i_htrans <= 2'b00;
            @(posedge clk);
            cycles = 1;
            while (!i_hready) begin
                @(posedge clk);
                cycles = cycles + 1;
            end
            data = i_hrdata;
        end
    endtask

    integer cyc, errs;
    reg [31:0] rval;

    initial begin
        errs = 0;
        u_ram.mem[12'h040] = 32'hAABB_CCDD; // 0x4000_0100
        u_ram.mem[12'h041] = 32'h1122_3344; // 0x4000_0104
        u_ram.mem[12'h240] = 32'h5566_7788; // 0x4000_0900 (same L2 index as 0x100 when L2=2KB!)
        u_ram.mem[12'h241] = 32'h99AA_BBCC;

        repeat (5) @(posedge clk);
        rst_n = 1'b1;
        repeat (160) @(posedge clk); // Wait for L2 ST_INIT

        // 1. D-cache cached write + byte merge -> stays dirty in L2, does NOT hit RAM until evict/flush
        ahb_d_write(32'h4000_0100, 3'b010, 32'hDEAD_BEEF);
        ahb_d_write(32'h4000_0105, 3'b000, 32'h0000_7E00);
        // Wait a few cycles for L2 write-allocate to finish
        repeat (25) @(posedge clk);
        if (u_ram.mem[12'h040] !== 32'hAABB_CCDD) begin
            $display("ERROR: write-back L2 leaked early to RAM: %08x", u_ram.mem[12'h040]);
            errs = errs + 1;
        end

        // 2. Flush L1D, then read via I-cache -> hits dirty L2 line without RAM miss latency!
        @(posedge clk);
        flush_d = 1'b1;
        @(posedge clk);
        flush_d = 1'b0;

        ahb_i_read(32'h4000_0100, rval, cyc);
        if (rval !== 32'hDEAD_BEEF) begin
            $display("ERROR: I$ from L2 got %08x expected DEADBEEF", rval);
            errs = errs + 1;
        end
        ahb_i_read(32'h4000_0104, rval, cyc);
        if (rval !== 32'h1122_7E44 || cyc != 1) begin
            $display("ERROR: I$ word1=%08x cyc=%0d", rval, cyc);
            errs = errs + 1;
        end

        // 3. Evict L2 line at index 0x100 by accessing alias 0x4000_0900 (2 KB L2 wrap)
        // Must write back DEADBEEF and 11227E44 to u_ram before filling 0x900!
        ahb_d_read(32'h4000_0900, rval, cyc);
        if (rval !== 32'h5566_7788) begin
            $display("ERROR: alias read=%08x expected 55667788", rval);
            errs = errs + 1;
        end
        if (u_ram.mem[12'h040] !== 32'hDEAD_BEEF || u_ram.mem[12'h041] !== 32'h1122_7E44) begin
            $display("ERROR: victim WB failed mem[040]=%08x mem[041]=%08x",
                     u_ram.mem[12'h040], u_ram.mem[12'h041]);
            errs = errs + 1;
        end

        // 4. Write 0x4000_0904 in L1/L2, then do UNCACHED (0x6000_0904) read -> must flush dirty L2 line first!
        ahb_d_write(32'h4000_0904, 3'b010, 32'hCAFE_1234);
        ahb_d_read(32'h6000_0904, rval, cyc);
        if (rval !== 32'hCAFE_1234) begin
            $display("ERROR: uncached read after dirty L2 write got %08x expected CAFE1234", rval);
            errs = errs + 1;
        end

        // 5. Uncached write invalidates L2 line, and cached write + flush_l2 writes back cleanly
        ahb_d_write(32'h4000_0908, 3'b010, 32'h4444_5555);
        repeat (25) @(posedge clk);
        @(posedge clk);
        flush_l2 = 1'b1;
        @(posedge clk);
        flush_l2 = 1'b0;
        repeat (300) @(posedge clk);
        if (u_ram.mem[12'h242] !== 32'h4444_5555) begin
            $display("ERROR: L2 flush writeback failed: mem[242]=%08x", u_ram.mem[12'h242]);
            errs = errs + 1;
        end

        if (errs == 0)
            $display("ALL L2 CACHE TESTS PASSED!");
        else
            $display("L2 CACHE TESTS FAILED (%0d errors)", errs);
        $finish;
    end

endmodule
