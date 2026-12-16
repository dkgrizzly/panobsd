// SPDX-License-Identifier: GPL-3.0-or-later
// Icarus Verilog Testbench for crypto_accel (NIST AES-128/256, NIST SP 800-38D GHASH, RFC 8439 ChaCha20)

`timescale 1ns / 1ps

module tb_crypto_accel;

    reg clk = 1'b0;
    always #10 clk = ~clk; // 50 MHz

    reg         rst_n  = 1'b0;
    reg         hsel   = 1'b0;
    reg  [1:0]  htrans = 2'b00;
    reg         hwrite = 1'b0;
    reg  [31:0] haddr  = 32'd0;
    reg  [31:0] hwdata = 32'd0;
    wire [31:0] hrdata;
    wire        hreadyout;
    wire        hresp;

    crypto_accel #(
        .ENABLE_AES_DEC (1),
        .ENABLE_CHACHA  (1)
    ) dut (
        .clk       (clk),
        .rst_n     (rst_n),
        .hsel      (hsel),
        .htrans    (htrans),
        .hwrite    (hwrite),
        .haddr     (haddr),
        .hwdata    (hwdata),
        .hready_in (1'b1),
        .hrdata    (hrdata),
        .hreadyout (hreadyout),
        .hresp     (hresp)
    );

    integer fail_cnt = 0;

    task ahb_write(input [31:0] addr, input [31:0] data);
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
            hwdata = data;
            @(posedge clk);
            #1;
        end
    endtask

    task ahb_read(input [31:0] addr, output [31:0] val);
        begin
            @(negedge clk);
            hsel   = 1'b1;
            htrans = 2'b10;
            hwrite = 1'b0;
            haddr  = addr;
            @(posedge clk);
            @(negedge clk);
            hsel   = 1'b0;
            htrans = 2'b00;
            val    = hrdata;
        end
    endtask

    task check32(input [127:0] tag, input [31:0] got, input [31:0] exp);
        begin
            if (got !== exp) begin
                $display("FAIL [%0s]: got=0x%08x exp=0x%08x", tag, got, exp);
                fail_cnt = fail_cnt + 1;
            end
        end
    endtask

    reg [31:0] r0, r1, r2, r3, stat;
    integer cyc;

    initial begin
        rst_n = 1'b0;
        repeat (6) @(posedge clk);
        rst_n = 1'b1;
        repeat (2) @(posedge clk);

        // 1. ID and Capability Register Check
        ahb_read(32'h000, r0);
        check32("CRYPTO_ID", r0, 32'h50544352);
        ahb_read(32'h004, r0);
        check32("CRYPTO_CAP", r0, 32'h0000000F);

        // 2. NIST FIPS 197 Appendix B AES-128 Encrypt KAT
        // Key: 2b7e1516 28aed2a6 abf71588 09cf4f3c
        // PT:  3243f6a8 885a308d 313198a2 e0370734
        // CT:  3925841d 02dc09fb dc118597 196a0b32
        ahb_write(32'h020, 32'h2b7e1516);
        ahb_write(32'h024, 32'h28aed2a6);
        ahb_write(32'h028, 32'habf71588);
        ahb_write(32'h02C, 32'h09cf4f3c);
        ahb_write(32'h010, 32'h00000005); // ENC=1, INIT=1, KEY128
        for (cyc = 0; cyc < 100; cyc = cyc + 1) begin
            ahb_read(32'h014, stat);
            if (stat[0]) cyc = 100;
        end
        ahb_write(32'h040, 32'h3243f6a8);
        ahb_write(32'h044, 32'h885a308d);
        ahb_write(32'h048, 32'h313198a2);
        ahb_write(32'h04C, 32'he0370734);
        ahb_write(32'h010, 32'h00000006); // ENC=1, NEXT=1
        for (cyc = 0; cyc < 100; cyc = cyc + 1) begin
            ahb_read(32'h014, stat);
            if (stat[1] && stat[0]) cyc = 100;
        end
        ahb_read(32'h050, r0); check32("AES128_ENC0", r0, 32'h3925841d);
        ahb_read(32'h054, r1); check32("AES128_ENC1", r1, 32'h02dc09fb);
        ahb_read(32'h058, r2); check32("AES128_ENC2", r2, 32'hdc118597);
        ahb_read(32'h05C, r3); check32("AES128_ENC3", r3, 32'h196a0b32);

        // 3. NIST FIPS 197 AES-128 Decrypt KAT
        ahb_write(32'h040, 32'h3925841d);
        ahb_write(32'h044, 32'h02dc09fb);
        ahb_write(32'h048, 32'hdc118597);
        ahb_write(32'h04C, 32'h196a0b32);
        ahb_write(32'h010, 32'h00000002); // ENC=0, NEXT=1
        for (cyc = 0; cyc < 100; cyc = cyc + 1) begin
            ahb_read(32'h014, stat);
            if (stat[1] && stat[0]) cyc = 100;
        end
        ahb_read(32'h050, r0); check32("AES128_DEC0", r0, 32'h3243f6a8);
        ahb_read(32'h054, r1); check32("AES128_DEC1", r1, 32'h885a308d);
        ahb_read(32'h058, r2); check32("AES128_DEC2", r2, 32'h313198a2);
        ahb_read(32'h05C, r3); check32("AES128_DEC3", r3, 32'he0370734);

        // 4. NIST SP 800-38D AES-256-GCM KAT Test Case 13 (H = E(K, 0^128), single 0x0 block)
        // H = 66e94bd4 ef8a2c3b 884cfa59 ca342b2e -> Y = H * X with X=0 => 0, X=1 => H * 1 = H (wait: bit-0 of X in GCM is MSB, i.e., X=0x80000000_00000000_00000000_00000000 => Y = H!)
        ahb_write(32'h080, 32'h00000001); // CLEAR_Y
        ahb_write(32'h090, 32'h66e94bd4);
        ahb_write(32'h094, 32'hef8a2c3b);
        ahb_write(32'h098, 32'h884cfa59);
        ahb_write(32'h09C, 32'hca342b2e);
        ahb_write(32'h0A0, 32'h80000000); // 1 in GF(2^128) GCM bit ordering
        ahb_write(32'h0A4, 32'h00000000);
        ahb_write(32'h0A8, 32'h00000000);
        ahb_write(32'h0AC, 32'h00000000);
        ahb_write(32'h080, 32'h00000002); // NEXT
        for (cyc = 0; cyc < 100; cyc = cyc + 1) begin
            ahb_read(32'h084, stat);
            if (stat[0]) cyc = 100;
        end
        ahb_read(32'h0B0, r0); check32("GHASH_ID0", r0, 32'h66e94bd4);
        ahb_read(32'h0B4, r1); check32("GHASH_ID1", r1, 32'hef8a2c3b);
        ahb_read(32'h0B8, r2); check32("GHASH_ID2", r2, 32'h884cfa59);
        ahb_read(32'h0BC, r3); check32("GHASH_ID3", r3, 32'hca342b2e);

        // Also test NIST SP 800-38D Test Case 2 (C = 0x0388dace60b6a392f328c2b971b2fe78, len(A)=0, len(C)=128)
        // First block: H * C = 5e2ec746 91706288 2c85b068 5353deb7
        ahb_write(32'h080, 32'h00000001); // CLEAR_Y
        ahb_write(32'h0A0, 32'h0388dace);
        ahb_write(32'h0A4, 32'h60b6a392);
        ahb_write(32'h0A8, 32'hf328c2b9);
        ahb_write(32'h0AC, 32'h71b2fe78);
        ahb_write(32'h080, 32'h00000002); // NEXT
        for (cyc = 0; cyc < 100; cyc = cyc + 1) begin
            ahb_read(32'h084, stat);
            if (stat[0]) cyc = 100;
        end
        ahb_read(32'h0B0, r0); check32("GHASH_HC_0", r0, 32'h5e2ec746);
        ahb_read(32'h0B4, r1); check32("GHASH_HC_1", r1, 32'h91706288);
        ahb_read(32'h0B8, r2); check32("GHASH_HC_2", r2, 32'h2c85b068);
        ahb_read(32'h0BC, r3); check32("GHASH_HC_3", r3, 32'h5353deb7);

        // Length block L = 0x00000000_00000000_00000000_00000080 -> Y = f38cbb1a d69223dc c3457ae5 b6b0f885
        ahb_write(32'h0A0, 32'h00000000);
        ahb_write(32'h0A4, 32'h00000000);
        ahb_write(32'h0A8, 32'h00000000);
        ahb_write(32'h0AC, 32'h00000080);
        ahb_write(32'h080, 32'h00000002); // NEXT
        for (cyc = 0; cyc < 100; cyc = cyc + 1) begin
            ahb_read(32'h084, stat);
            if (stat[0]) cyc = 100;
        end
        ahb_read(32'h0B0, r0); check32("GHASH_TC2_0", r0, 32'hf38cbb1a);
        ahb_read(32'h0B4, r1); check32("GHASH_TC2_1", r1, 32'hd69223dc);
        ahb_read(32'h0B8, r2); check32("GHASH_TC2_2", r2, 32'hc3457ae5);
        ahb_read(32'h0BC, r3); check32("GHASH_TC2_3", r3, 32'hb6b0f885);

        // 5. RFC 8439 Section 2.3.2 ChaCha20 Block Function Test Vector
        // Key = 00010203 04050607 ... 1c1d1e1f (LE words: 0x03020100 .. 0x1f1e1d1c)
        // Nonce = 00000009 0000004a 00000000 (LE words: 0x09000000, 0x4a000000, 0x00000000), ctr = 1
        // Keystream first 4 LE32 words = 0xe4e7f110, 0x15593bd1, 0x1fdd0f50, 0xc47120a3
        ahb_write(32'h110, 32'h03020100);
        ahb_write(32'h114, 32'h07060504);
        ahb_write(32'h118, 32'h0b0a0908);
        ahb_write(32'h11C, 32'h0f0e0d0c);
        ahb_write(32'h120, 32'h13121110);
        ahb_write(32'h124, 32'h17161514);
        ahb_write(32'h128, 32'h1b1a1918);
        ahb_write(32'h12C, 32'h1f1e1d1c);
        ahb_write(32'h130, 32'h09000000);
        ahb_write(32'h134, 32'h4a000000);
        ahb_write(32'h138, 32'h00000000);
        ahb_write(32'h13C, 32'h00000001);
        ahb_write(32'h100, 32'h000000A1); // rounds=20 (20<<3=0xA0) | INIT(1)
        for (cyc = 0; cyc < 200; cyc = cyc + 1) begin
            ahb_read(32'h104, stat);
            if (stat[1] && stat[0]) cyc = 200;
        end
        ahb_read(32'h140, r0); check32("CHACHA_OUT0",  r0, 32'he4e7f110);
        ahb_read(32'h144, r1); check32("CHACHA_OUT1",  r1, 32'h15593bd1);
        ahb_read(32'h148, r2); check32("CHACHA_OUT2",  r2, 32'h1fdd0f50);
        ahb_read(32'h14C, r3); check32("CHACHA_OUT3",  r3, 32'hc47120a3);
        ahb_read(32'h17C, r0); check32("CHACHA_OUT15", r0, 32'h4e3c50a2);

        if (fail_cnt == 0) begin
            $display("PASS: tb_crypto_accel (AES-128 ENC/DEC, NIST GHASH, RFC 8439 ChaCha20)");
            $finish;
        end else begin
            $display("FAIL: tb_crypto_accel fail_cnt=%0d", fail_cnt);
            $fatal(1);
        end
    end

endmodule
