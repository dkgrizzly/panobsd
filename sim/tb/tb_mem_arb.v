// SPDX-License-Identifier: GPL-3.0-or-later
// PanoVNC Priority Memory Bus Arbiter Testbench (VID0 > VID1 > BLIT > DC > IC)

`timescale 1ns / 1ps

module tb_mem_arb;

    reg clk = 1'b0;
    always #10 clk = ~clk;

    reg rst_n = 1'b0;

    // 27-bit address space test (128 MB G2 range)
    reg         vid0_req = 1'b0, vid0_we = 1'b0, vid0_burst = 1'b0;
    reg  [26:2] vid0_addr = 25'd0;
    reg  [31:0] vid0_wdata = 32'd0;
    reg  [3:0]  vid0_wstrb = 4'd0;
    wire [31:0] vid0_rdata;
    wire        vid0_rvalid, vid0_ready;

    reg         vid1_req = 1'b0, vid1_we = 1'b0, vid1_burst = 1'b0;
    reg  [26:2] vid1_addr = 25'd0;
    reg  [31:0] vid1_wdata = 32'd0;
    reg  [3:0]  vid1_wstrb = 4'd0;
    wire [31:0] vid1_rdata;
    wire        vid1_rvalid, vid1_ready;

    reg         blit_req = 1'b0, blit_we = 1'b0, blit_burst = 1'b0;
    reg  [26:2] blit_addr = 25'd0;
    reg  [31:0] blit_wdata = 32'd0;
    reg  [3:0]  blit_wstrb = 4'd0;
    wire [31:0] blit_rdata;
    wire        blit_rvalid, blit_ready;

    reg         dc_req = 1'b0, dc_we = 1'b0, dc_burst = 1'b0;
    reg  [26:2] dc_addr = 25'd0;
    reg  [31:0] dc_wdata = 32'd0;
    reg  [3:0]  dc_wstrb = 4'd0;
    wire [31:0] dc_rdata;
    wire        dc_rvalid, dc_ready;

    reg         ic_req = 1'b0, ic_burst = 1'b0;
    reg  [26:2] ic_addr = 25'd0;
    wire [31:0] ic_rdata;
    wire        ic_rvalid, ic_ready;

    wire        mem_req, mem_we, mem_burst, mem_rvalid, mem_ready;
    wire [26:2] mem_addr;
    wire [31:0] mem_wdata, mem_rdata;
    wire [3:0]  mem_wstrb;

    ahb_interconnect #(
        .MEM_ADDR_W (27)
    ) dut (
        .clk               (clk),
        .rst_n             (rst_n),
        .i_haddr           (32'd0), .i_htrans(2'b00), .i_hready(), .i_hresp(), .i_hrdata(),
        .d_haddr           (32'd0), .d_hwrite(1'b0), .d_htrans(2'b00), .d_hsize(3'b010),
        .d_hwdata          (32'd0), .d_hready(), .d_hresp(), .d_hrdata(),
        .ia_boot_hsel      (), .ia_boot_hrdata(32'd0), .ia_boot_hreadyout(1'b1), .ia_boot_hresp(1'b0),
        .db_boot_hsel      (), .db_boot_hrdata(32'd0), .db_boot_hreadyout(1'b1), .db_boot_hresp(1'b0),
        .ic_hsel           (), .ic_hrdata(32'd0), .ic_hreadyout(1'b1), .ic_hresp(1'b0),
        .dc_hsel           (), .dc_hrdata(32'd0), .dc_hreadyout(1'b1), .dc_hresp(1'b0),
        .tim_hsel          (), .tim_hrdata(32'd0), .tim_hreadyout(1'b1), .tim_hresp(1'b0),
        .gpio_hsel         (), .gpio_hrdata(32'd0), .gpio_hreadyout(1'b1), .gpio_hresp(1'b0),
        .spi_hsel          (), .spi_hrdata(32'd0), .spi_hreadyout(1'b1), .spi_hresp(1'b0),
        .aud_ctrl_hsel     (), .aud_ctrl_hrdata(32'd0), .aud_ctrl_hreadyout(1'b1), .aud_ctrl_hresp(1'b0),
        .aud_i2s_hsel      (), .aud_i2s_hrdata(32'd0), .aud_i2s_hreadyout(1'b1), .aud_i2s_hresp(1'b0),
        .eth_hsel          (), .eth_hrdata(32'd0), .eth_hreadyout(1'b1), .eth_hresp(1'b0),
        .vga_hsel          (), .vga_hrdata(32'd0), .vga_hreadyout(1'b1), .vga_hresp(1'b0),
        .crypto_hsel       (), .crypto_hrdata(32'd0), .crypto_hreadyout(1'b1), .crypto_hresp(1'b0),
        .usb_hsel          (), .usb_hrdata(32'd0), .usb_hreadyout(1'b1), .usb_hresp(1'b0),
        .scratch_hsel      (), .scratch_hrdata(32'd0), .scratch_hreadyout(1'b1), .scratch_hresp(1'b0),

        .vid0_mem_req      (vid0_req), .vid0_mem_we(vid0_we), .vid0_mem_burst(vid0_burst), .vid0_mem_stream(2'd0),
        .vid0_mem_addr     (vid0_addr), .vid0_mem_wdata(vid0_wdata), .vid0_mem_wstrb(vid0_wstrb),
        .vid0_mem_rdata    (vid0_rdata), .vid0_mem_rdata_hi(), .vid0_mem_rvalid(vid0_rvalid), .vid0_mem_rvalid_wide(), .vid0_mem_ready(vid0_ready),

        .vid1_mem_req      (vid1_req), .vid1_mem_we(vid1_we), .vid1_mem_burst(vid1_burst), .vid1_mem_stream(2'd0),
        .vid1_mem_addr     (vid1_addr), .vid1_mem_wdata(vid1_wdata), .vid1_mem_wstrb(vid1_wstrb),
        .vid1_mem_rdata    (vid1_rdata), .vid1_mem_rdata_hi(), .vid1_mem_rvalid(vid1_rvalid), .vid1_mem_rvalid_wide(), .vid1_mem_ready(vid1_ready),

        .blit_mem_req      (blit_req), .blit_mem_we(blit_we), .blit_mem_burst(blit_burst), .blit_mem_stream(2'd0),
        .blit_mem_addr     (blit_addr), .blit_mem_wdata(blit_wdata), .blit_mem_wstrb(blit_wstrb),
        .blit_mem_rdata    (blit_rdata), .blit_mem_rvalid(blit_rvalid), .blit_mem_ready(blit_ready),

        .aud_mem_req       (1'b0), .aud_mem_we(1'b0), .aud_mem_burst(1'b0),
        .aud_mem_addr      (25'd0), .aud_mem_wdata(32'd0), .aud_mem_wstrb(4'd0),
        .aud_mem_rdata     (), .aud_mem_rvalid(), .aud_mem_ready(),

        .ic_mem_req        (ic_req), .ic_mem_we(1'b0), .ic_mem_burst(ic_burst),
        .ic_mem_addr       (ic_addr), .ic_mem_wdata(32'd0), .ic_mem_wstrb(4'd0),
        .ic_mem_rdata      (ic_rdata), .ic_mem_rvalid(ic_rvalid), .ic_mem_ready(ic_ready),

        .dc_mem_req        (dc_req), .dc_mem_we(dc_we), .dc_mem_burst(dc_burst),
        .dc_mem_addr       (dc_addr), .dc_mem_wdata(dc_wdata), .dc_mem_wstrb(dc_wstrb),
        .dc_mem_rdata      (dc_rdata), .dc_mem_rvalid(dc_rvalid), .dc_mem_ready(dc_ready),

        .mem_req           (mem_req), .mem_we(mem_we), .mem_burst(mem_burst), .mem_stream(),
        .mem_addr          (mem_addr), .mem_wdata(mem_wdata), .mem_wstrb(mem_wstrb),
        .mem_rdata         (mem_rdata), .mem_rdata_hi(32'd0), .mem_rvalid(mem_rvalid), .mem_rvalid_wide(1'b0), .mem_ready(mem_ready)
    );

    sim_ram #(
        .ADDR_BITS  (16),
        .LATENCY    (4),
        .MEM_ADDR_W (27)
    ) u_ram (
        .clk        (clk), .rst_n(rst_n),
        .mem_req    (mem_req), .mem_we(mem_we), .mem_burst(mem_burst),
        .mem_addr   (mem_addr), .mem_wdata(mem_wdata), .mem_wstrb(mem_wstrb),
        .mem_rdata  (mem_rdata), .mem_rvalid(mem_rvalid), .mem_ready(mem_ready)
    );

    integer cyc;
    integer vid0_beats = 0, vid1_beats = 0, blit_beats = 0, dc_beats = 0, ic_beats = 0;

    initial begin
        repeat (5) @(posedge clk);
        rst_n = 1'b1;
        @(posedge clk);

        // Seed distinct test words across upper G2 banks via BLIT & DC writes
        blit_addr = 25'h080_0000; blit_wdata = 32'h11223344; blit_wstrb = 4'hF; blit_we = 1'b1; blit_req = 1'b1;
        @(posedge clk);
        while (!blit_ready) @(posedge clk);
        blit_req = 1'b0; blit_we = 1'b0;

        dc_addr = 25'h100_0004; dc_wdata = 32'hAABBCCDD; dc_wstrb = 4'hF; dc_we = 1'b1; dc_req = 1'b1;
        @(posedge clk);
        while (!dc_ready) @(posedge clk);
        dc_req = 1'b0; dc_we = 1'b0;

        // Simultaneous contention across all 5 masters: VID0 > VID1 > BLIT > DC > IC must win strictly in order
        vid0_addr = 25'h080_0000; vid0_burst = 1'b1; vid0_req = 1'b1;
        vid1_addr = 25'h100_0004; vid1_burst = 1'b1; vid1_req = 1'b1;
        blit_addr = 25'h000_0010; blit_burst = 1'b0; blit_req = 1'b1;
        dc_addr   = 25'h000_0020; dc_burst   = 1'b0; dc_req   = 1'b1;
        ic_addr   = 25'h000_0030; ic_burst   = 1'b1; ic_req   = 1'b1;

        #1;
        if (!vid0_ready || vid1_ready || blit_ready || dc_ready || ic_ready) begin
            $display("FAIL: initial grant violated VID0 > VID1 > BLIT > DC > IC");
            $fatal(1);
        end

        for (cyc = 0; cyc < 120; cyc = cyc + 1) begin
            @(posedge clk);
            if (vid0_rvalid) begin
                vid0_beats = vid0_beats + 1;
                if (vid0_beats == 1 && vid0_rdata !== 32'h11223344) begin
                    $display("FAIL: VID0 rdata=%08x exp 11223344", vid0_rdata);
                    $fatal(1);
                end
                if (vid0_beats == 4) vid0_req = 1'b0;
            end
            if (vid1_rvalid) begin
                if (vid0_beats < 4) begin
                    $display("FAIL: VID1 received data before VID0 finished");
                    $fatal(1);
                end
                vid1_beats = vid1_beats + 1;
                if (vid1_beats == 1 && vid1_rdata !== 32'hAABBCCDD) begin
                    $display("FAIL: VID1 rdata=%08x exp AABBCCDD", vid1_rdata);
                    $fatal(1);
                end
                if (vid1_beats == 4) vid1_req = 1'b0;
            end
            if (blit_rvalid) begin
                if (vid1_beats < 4) begin
                    $display("FAIL: BLIT received data before VID1 finished");
                    $fatal(1);
                end
                blit_beats = blit_beats + 1;
                blit_req = 1'b0;
            end
            if (dc_rvalid) begin
                if (blit_beats < 1) begin
                    $display("FAIL: DC received data before BLIT finished");
                    $fatal(1);
                end
                dc_beats = dc_beats + 1;
                dc_req = 1'b0;
            end
            if (ic_rvalid) begin
                if (dc_beats < 1) begin
                    $display("FAIL: IC received data before DC finished");
                    $fatal(1);
                end
                ic_beats = ic_beats + 1;
                if (ic_beats == 4) ic_req = 1'b0;
            end
        end

        if (vid0_beats != 4 || vid1_beats != 4 || blit_beats != 1 || dc_beats != 1 || ic_beats != 4) begin
            $display("FAIL: beat counts vid0=%0d vid1=%0d blit=%0d dc=%0d ic=%0d",
                     vid0_beats, vid1_beats, blit_beats, dc_beats, ic_beats);
            $fatal(1);
        end

        $display("PASS: tb_mem_arb verified strict VID0 > VID1 > BLIT > DC > IC priority and burst lock.");
        $finish;
    end

endmodule
