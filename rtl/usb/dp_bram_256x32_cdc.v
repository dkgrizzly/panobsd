// SPDX-License-Identifier: GPL-3.0-or-later
// 256 x 32-bit Dual-Clock BRAM Storage (1 KB, 1x RAMB16BWER) for ULPI HS Packet Buffers

`timescale 1ns / 1ps

module dp_bram_256x32_cdc (
    input  wire        clk_a,
    input  wire        en_a,
    input  wire        we_a,
    input  wire [7:0]  addr_a,
    input  wire [31:0] wdata_a,
    output wire [31:0] rdata_a,

    input  wire        clk_b,
    input  wire        en_b,
    input  wire [7:0]  addr_b,
    output wire [31:0] rdata_b
);

`ifdef SIMULATION
    reg [31:0] mem [0:255];
    reg [31:0] q_a = 32'd0;
    reg [31:0] q_b = 32'd0;

    integer k;
    initial begin
        for (k = 0; k < 256; k = k + 1)
            mem[k] = 32'd0;
    end

    always @(posedge clk_a) begin
        if (en_a) begin
            if (we_a)
                mem[addr_a] <= wdata_a;
            q_a <= we_a ? wdata_a : mem[addr_a];
        end
    end

    always @(posedge clk_b) begin
        if (en_b)
            q_b <= mem[addr_b];
    end

    assign rdata_a = q_a;
    assign rdata_b = q_b;
`elsif TARGET_XC6S
    wire [31:0] doa, dob;
    wire [3:0]  dopa_unused, dopb_unused;

    RAMB16BWER #(
        .SIM_DEVICE    ("SPARTAN6"),
        .DATA_WIDTH_A  (36),
        .DATA_WIDTH_B  (36),
        .WRITE_MODE_A  ("WRITE_FIRST"),
        .WRITE_MODE_B  ("READ_FIRST"),
        .DOA_REG       (0),
        .DOB_REG       (0)
    ) u_ramb16 (
        .CLKA   (clk_a),
        .ENA    (en_a),
        .WEA    ({4{we_a}}),
        .REGCEA (1'b1),
        .RSTA   (1'b0),
        .ADDRA  ({1'b0, addr_a, 5'b00000}),
        .DIA    (wdata_a),
        .DIPA   (4'b0000),
        .DOA    (doa),
        .DOPA   (dopa_unused),

        .CLKB   (clk_b),
        .ENB    (en_b),
        .WEB    (4'b0000),
        .REGCEB (1'b1),
        .RSTB   (1'b0),
        .ADDRB  ({1'b0, addr_b, 5'b00000}),
        .DIB    (32'd0),
        .DIPB   (4'b0000),
        .DOB    (dob),
        .DOPB   (dopb_unused)
    );

    assign rdata_a = doa;
    assign rdata_b = dob;
`else
    reg [31:0] mem [0:255];
    reg [31:0] q_a = 32'd0;
    reg [31:0] q_b = 32'd0;

    integer k;
    initial begin
        for (k = 0; k < 256; k = k + 1)
            mem[k] = 32'd0;
    end

    always @(posedge clk_a) begin
        if (en_a) begin
            if (we_a)
                mem[addr_a] <= wdata_a;
            q_a <= we_a ? wdata_a : mem[addr_a];
        end
    end

    always @(posedge clk_b) begin
        if (en_b)
            q_b <= mem[addr_b];
    end

    assign rdata_a = q_a;
    assign rdata_b = q_b;
`endif

endmodule
