// SPDX-License-Identifier: GPL-3.0-or-later
// PanoTune G2 Dual-Bank Lockstep DDR2 Controller Icarus Testbench

`timescale 1ns / 1ps

module tb_ddr2_ctrl;

    reg clk_100    = 1'b0;
    reg clk_100_90 = 1'b0;
    reg clk_50     = 1'b0;
    reg rst_n      = 1'b0;

    always #5.0 clk_100 = ~clk_100;
    always @(clk_100) clk_100_90 <= #2.5 clk_100;
    always @(posedge clk_100) clk_50 <= ~clk_50;

    reg        mem_req   = 1'b0;
    reg        mem_we    = 1'b0;
    reg        mem_burst = 1'b0;
    reg [1:0]  mem_stream = 2'd0;
    reg [26:2] mem_addr  = 25'd0;
    reg [31:0] mem_wdata = 32'd0;
    reg [3:0]  mem_wstrb = 4'b0000;
    wire [31:0] mem_rdata;
    wire [31:0] mem_rdata_hi;
    wire       mem_rvalid;
    wire       mem_rvalid_wide;
    wire       mem_ready;
    wire       mem_init_done;

    wire        ddr2a_ck_p, ddr2a_ck_n, ddr2a_cke, ddr2a_odt;
    wire        ddr2a_ras_n, ddr2a_cas_n, ddr2a_we_n;
    wire [2:0]  ddr2a_ba;
    wire [12:0] ddr2a_a;
    wire [1:0]  ddr2a_dm;
    wire [15:0] ddr2a_dq;
    wire [1:0]  ddr2a_dqs_p, ddr2a_dqs_n;

    wire        ddr2b_ck_p, ddr2b_ck_n, ddr2b_cke, ddr2b_odt;
    wire        ddr2b_ras_n, ddr2b_cas_n, ddr2b_we_n;
    wire [2:0]  ddr2b_ba;
    wire [12:0] ddr2b_a;
    wire [1:0]  ddr2b_dm;
    wire [15:0] ddr2b_dq;
    wire [1:0]  ddr2b_dqs_p, ddr2b_dqs_n;

    ddr2_ctrl #(
        .SIM_FAST_INIT (1),
        .MEM_ADDR_W    (27)
    ) dut (
        .clk_50        (clk_50),
        .clk_100       (clk_100),
        .clk_100_90    (clk_100_90),
        .rst_n         (rst_n),
        .rd_tap        (3'd4),
        .mem_init_done (mem_init_done),
        .mem_req         (mem_req),
        .mem_we          (mem_we),
        .mem_burst       (mem_burst),
        .mem_stream      (mem_stream),
        .mem_addr        (mem_addr),
        .mem_wdata       (mem_wdata),
        .mem_wstrb       (mem_wstrb),
        .mem_rdata       (mem_rdata),
        .mem_rdata_hi    (mem_rdata_hi),
        .mem_rvalid      (mem_rvalid),
        .mem_rvalid_wide (mem_rvalid_wide),
        .mem_ready       (mem_ready),
        .ddr2a_ck_p    (ddr2a_ck_p),  .ddr2a_ck_n  (ddr2a_ck_n),
        .ddr2a_cke     (ddr2a_cke),   .ddr2a_odt   (ddr2a_odt),
        .ddr2a_ras_n   (ddr2a_ras_n), .ddr2a_cas_n (ddr2a_cas_n),
        .ddr2a_we_n    (ddr2a_we_n),  .ddr2a_ba    (ddr2a_ba),
        .ddr2a_a       (ddr2a_a),     .ddr2a_dm    (ddr2a_dm),
        .ddr2a_dq      (ddr2a_dq),    .ddr2a_dqs_p (ddr2a_dqs_p), .ddr2a_dqs_n (ddr2a_dqs_n),
        .ddr2b_ck_p    (ddr2b_ck_p),  .ddr2b_ck_n  (ddr2b_ck_n),
        .ddr2b_cke     (ddr2b_cke),   .ddr2b_odt   (ddr2b_odt),
        .ddr2b_ras_n   (ddr2b_ras_n), .ddr2b_cas_n (ddr2b_cas_n),
        .ddr2b_we_n    (ddr2b_we_n),  .ddr2b_ba    (ddr2b_ba),
        .ddr2b_a       (ddr2b_a),     .ddr2b_dm    (ddr2b_dm),
        .ddr2b_dq      (ddr2b_dq),    .ddr2b_dqs_p (ddr2b_dqs_p), .ddr2b_dqs_n (ddr2b_dqs_n)
    );

    ddr2_model u_ddr2a (
        .ck_p(ddr2a_ck_p), .ck_n(ddr2a_ck_n), .cke(ddr2a_cke), .odt(ddr2a_odt),
        .ras_n(ddr2a_ras_n), .cas_n(ddr2a_cas_n), .we_n(ddr2a_we_n),
        .ba(ddr2a_ba), .a(ddr2a_a), .dm(ddr2a_dm),
        .dq(ddr2a_dq), .dqs_p(ddr2a_dqs_p), .dqs_n(ddr2a_dqs_n)
    );

    ddr2_model u_ddr2b (
        .ck_p(ddr2b_ck_p), .ck_n(ddr2b_ck_n), .cke(ddr2b_cke), .odt(ddr2b_odt),
        .ras_n(ddr2b_ras_n), .cas_n(ddr2b_cas_n), .we_n(ddr2b_we_n),
        .ba(ddr2b_ba), .a(ddr2b_a), .dm(ddr2b_dm),
        .dq(ddr2b_dq), .dqs_p(ddr2b_dqs_p), .dqs_n(ddr2b_dqs_n)
    );

    task do_write;
        input [26:2] addr;
        input [31:0] data;
        input [3:0]  strb;
        begin
            while (!mem_ready) @(posedge clk_50);
            mem_req   <= 1'b1;
            mem_we    <= 1'b1;
            mem_burst <= 1'b0;
            mem_addr  <= addr;
            mem_wdata <= data;
            mem_wstrb <= strb;
            @(posedge clk_50);
            while (!mem_ready) @(posedge clk_50);
            mem_req   <= 1'b0;
            @(posedge clk_50);
            while (!mem_ready) @(posedge clk_50);
        end
    endtask

    task do_read;
        input  [26:2] addr;
        output [31:0] data;
        begin
            while (!mem_ready) @(posedge clk_50);
            mem_req   <= 1'b1;
            mem_we    <= 1'b0;
            mem_burst <= 1'b0;
            mem_addr  <= addr;
            @(posedge clk_50);
            while (!mem_ready) @(posedge clk_50);
            mem_req   <= 1'b0;
            while (!mem_rvalid) @(posedge clk_50);
            data = mem_rdata;
        end
    endtask

    task do_burst_read;
        input  [26:2] addr;
        output [31:0] w0, w1, w2, w3;
        begin
            while (!mem_ready) @(posedge clk_50);
            mem_req   <= 1'b1;
            mem_we    <= 1'b0;
            mem_burst <= 1'b1;
            mem_addr  <= addr;
            @(posedge clk_50);
            while (!mem_ready) @(posedge clk_50);
            mem_req   <= 1'b0;
            while (!mem_rvalid) @(posedge clk_50);
            w0 = mem_rdata;
            @(posedge clk_50); w1 = mem_rdata;
            @(posedge clk_50); w2 = mem_rdata;
            @(posedge clk_50); w3 = mem_rdata;
        end
    endtask

    reg [31:0] rd_v;
    reg [31:0] b0, b1, b2, b3;
    integer errs = 0;
    integer si, scnt;

    initial begin
        #100;
        rst_n = 1'b1;
        while (!mem_init_done) @(posedge clk_50);

        if (!u_ddr2a.init_mr || !u_ddr2a.init_emr1 || u_ddr2a.init_refs != 2'd2 ||
            !u_ddr2b.init_mr || !u_ddr2b.init_emr1 || u_ddr2b.init_refs != 2'd2) begin
            $display("FAIL: JEDEC DDR2 init incomplete");
            $fatal(1);
        end

        // Test lower 32 MB + upper 96 MB + byte strobes + 4-word bursts
        do_write(25'h000_0040, 32'hCAFE_BABE, 4'b1111);
        do_write(25'h000_0041, 32'hDEAD_BEEF, 4'b1111);
        do_write(25'h000_0042, 32'h1234_5678, 4'b1111);
        do_write(25'h000_0043, 32'h9ABC_DEF0, 4'b1111);
        do_write(25'h180_0100, 32'h55AA_33CC, 4'b1111); // Bank 3 (upper 96 MB @ 96MB+1KB)
        do_write(25'h180_0100, 32'h00FF_0011, 4'b0101); // Partial byte write: expect 55FF_3311

        do_read(25'h180_0100, rd_v);
        if (rd_v !== 32'h55FF_3311) begin
            $display("FAIL: upper bank byte-masked read got %08x expected 55ff3311", rd_v);
            errs = errs + 1;
        end

        do_burst_read(25'h000_0040, b0, b1, b2, b3);
        if (b0 !== 32'hCAFE_BABE || b1 !== 32'hDEAD_BEEF ||
            b2 !== 32'h1234_5678 || b3 !== 32'h9ABC_DEF0) begin
            $display("FAIL: burst read got %08x %08x %08x %08x", b0, b1, b2, b3);
            errs = errs + 1;
        end

        // Wait past refresh interval (>8 us) and re-verify
        #9000;
        do_read(25'h180_0100, rd_v);
        if (rd_v !== 32'h55FF_3311) begin
            $display("FAIL: post-refresh read got %08x", rd_v);
            errs = errs + 1;
        end

        // Test open-page 64-bit streaming read (64 words = 256 B and 128 words = 512 B)
        for (si = 0; si < 128; si = si + 1)
            do_write(25'h000_0200 + si[24:0], 32'hA500_0000 ^ (si * 32'h0101_0001), 4'b1111);

        // 64-word stream (mem_stream = 2'd1)
        while (!mem_ready) @(posedge clk_50);
        mem_req    <= 1'b1;
        mem_we     <= 1'b0;
        mem_burst  <= 1'b1;
        mem_stream <= 2'd1;
        mem_addr   <= 25'h000_0200;
        @(posedge clk_50);
        while (!mem_ready) @(posedge clk_50);
        mem_req    <= 1'b0;
        mem_stream <= 2'd0;
        @(posedge clk_50);
        scnt = 0;
        while (!mem_ready) begin
            if (mem_rvalid) begin
                if (!mem_rvalid_wide) begin
                    $display("FAIL: stream=1 expected mem_rvalid_wide=1");
                    errs = errs + 1;
                end
                if (mem_rdata !== (32'hA500_0000 ^ ((scnt * 2) * 32'h0101_0001)) ||
                    mem_rdata_hi !== (32'hA500_0000 ^ ((scnt * 2 + 1) * 32'h0101_0001))) begin
                    $display("FAIL: stream=1 pair %0d got %08x/%08x", scnt, mem_rdata, mem_rdata_hi);
                    errs = errs + 1;
                end
                scnt = scnt + 1;
            end
            @(posedge clk_50);
        end
        if (scnt != 32) begin
            $display("FAIL: stream=1 beat count=%0d expected 32", scnt);
            errs = errs + 1;
        end

        // 128-word stream (mem_stream = 2'd2)
        while (!mem_ready) @(posedge clk_50);
        mem_req    <= 1'b1;
        mem_we     <= 1'b0;
        mem_burst  <= 1'b1;
        mem_stream <= 2'd2;
        mem_addr   <= 25'h000_0200;
        @(posedge clk_50);
        while (!mem_ready) @(posedge clk_50);
        mem_req    <= 1'b0;
        mem_stream <= 2'd0;
        @(posedge clk_50);
        scnt = 0;
        while (!mem_ready) begin
            if (mem_rvalid) begin
                if (!mem_rvalid_wide) begin
                    $display("FAIL: stream=2 expected mem_rvalid_wide=1");
                    errs = errs + 1;
                end
                if (mem_rdata !== (32'hA500_0000 ^ ((scnt * 2) * 32'h0101_0001)) ||
                    mem_rdata_hi !== (32'hA500_0000 ^ ((scnt * 2 + 1) * 32'h0101_0001))) begin
                    $display("FAIL: stream=2 pair %0d got %08x/%08x", scnt, mem_rdata, mem_rdata_hi);
                    errs = errs + 1;
                end
                scnt = scnt + 1;
            end
            @(posedge clk_50);
        end
        if (scnt != 64) begin
            $display("FAIL: stream=2 beat count=%0d expected 64", scnt);
            errs = errs + 1;
        end

        // Test open-page 64-bit streaming write fill (16w=2'd3, 64w=2'd1, 128w=2'd2) with guard words
        do_write(25'h000_03FF, 32'h1111_2222, 4'b1111); // guard before 16w/64w/128w
        do_write(25'h000_0410, 32'h3333_4444, 4'b1111); // guard after 16w
        do_write(25'h000_0440, 32'h5555_6666, 4'b1111); // guard after 64w
        do_write(25'h000_0480, 32'h7777_8888, 4'b1111); // guard after 128w

        // stream_wr = 2'd3 (16 words = 64 B)
        while (!mem_ready) @(posedge clk_50);
        mem_req    <= 1'b1;
        mem_we     <= 1'b1;
        mem_burst  <= 1'b1;
        mem_stream <= 2'd3;
        mem_addr   <= 25'h000_0400;
        mem_wdata  <= 32'hBEEF_1616;
        mem_wstrb  <= 4'b1111;
        @(posedge clk_50);
        while (!mem_ready) @(posedge clk_50);
        mem_req    <= 1'b0;
        mem_burst  <= 1'b0;
        mem_stream <= 2'd0;
        @(posedge clk_50);
        while (!mem_ready) @(posedge clk_50);
        for (si = 0; si < 16; si = si + 1) begin
            do_read(25'h000_0400 + si[24:0], rd_v);
            if (rd_v !== 32'hBEEF_1616) begin
                $display("FAIL: stream_wr=3 idx %0d got %08x", si, rd_v);
                errs = errs + 1;
            end
        end
        do_read(25'h000_03FF, rd_v);
        if (rd_v !== 32'h1111_2222) begin $display("FAIL: 16w pre-guard %08x", rd_v); errs = errs + 1; end
        do_read(25'h000_0410, rd_v);
        if (rd_v !== 32'h3333_4444) begin $display("FAIL: 16w post-guard %08x", rd_v); errs = errs + 1; end

        // stream_wr = 2'd1 (64 words = 256 B)
        while (!mem_ready) @(posedge clk_50);
        mem_req    <= 1'b1;
        mem_we     <= 1'b1;
        mem_burst  <= 1'b1;
        mem_stream <= 2'd1;
        mem_addr   <= 25'h000_0400;
        mem_wdata  <= 32'hCAFE_6464;
        mem_wstrb  <= 4'b1111;
        @(posedge clk_50);
        while (!mem_ready) @(posedge clk_50);
        mem_req    <= 1'b0;
        mem_burst  <= 1'b0;
        mem_stream <= 2'd0;
        @(posedge clk_50);
        while (!mem_ready) @(posedge clk_50);
        for (si = 0; si < 64; si = si + 1) begin
            do_read(25'h000_0400 + si[24:0], rd_v);
            if (rd_v !== 32'hCAFE_6464) begin
                $display("FAIL: stream_wr=1 idx %0d got %08x", si, rd_v);
                errs = errs + 1;
            end
        end
        do_read(25'h000_03FF, rd_v);
        if (rd_v !== 32'h1111_2222) begin $display("FAIL: 64w pre-guard %08x", rd_v); errs = errs + 1; end
        do_read(25'h000_0440, rd_v);
        if (rd_v !== 32'h5555_6666) begin $display("FAIL: 64w post-guard %08x", rd_v); errs = errs + 1; end

        // stream_wr = 2'd2 (128 words = 512 B)
        while (!mem_ready) @(posedge clk_50);
        mem_req    <= 1'b1;
        mem_we     <= 1'b1;
        mem_burst  <= 1'b1;
        mem_stream <= 2'd2;
        mem_addr   <= 25'h000_0400;
        mem_wdata  <= 32'hDEAD_1280;
        mem_wstrb  <= 4'b1111;
        @(posedge clk_50);
        while (!mem_ready) @(posedge clk_50);
        mem_req    <= 1'b0;
        mem_burst  <= 1'b0;
        mem_stream <= 2'd0;
        @(posedge clk_50);
        while (!mem_ready) @(posedge clk_50);
        for (si = 0; si < 128; si = si + 1) begin
            do_read(25'h000_0400 + si[24:0], rd_v);
            if (rd_v !== 32'hDEAD_1280) begin
                $display("FAIL: stream_wr=2 idx %0d got %08x", si, rd_v);
                errs = errs + 1;
            end
        end
        do_read(25'h000_03FF, rd_v);
        if (rd_v !== 32'h1111_2222) begin $display("FAIL: 128w pre-guard %08x", rd_v); errs = errs + 1; end
        do_read(25'h000_0480, rd_v);
        if (rd_v !== 32'h7777_8888) begin $display("FAIL: 128w post-guard %08x", rd_v); errs = errs + 1; end

        if (errs == 0)
            $display("ALL G2 DUAL-BANK 128MB DDR2 CONTROLLER CHECKS PASSED");
        else
            $fatal(1);
        $finish;
    end

endmodule
