// SPDX-License-Identifier: GPL-3.0-or-later
// 4096 x 8-bit Dual-Clock Cursor Sprite BRAM (2x RAMB16_S9_S36 on G1, 2x RAMB16BWER on G2)
// Port B / Write: 1024 x 32-bit (clk domain)
// Port A / Read : 4096 x 8-bit  (pix_clk domain, 1-cycle registered output)

`timescale 1ns / 1ps

module dp_bram_cursor_64x64 (
    input  wire        wr_clk,
    input  wire        wr_en,
    input  wire [9:0]  wr_addr,
    input  wire [31:0] wr_data,

    input  wire        rd_clk,
    input  wire        rd_en,
    input  wire [11:0] rd_addr,
    output wire [7:0]  rd_data
);

`ifdef SIMULATION
    reg [7:0] mem [0:4095];
    reg [7:0] rd_q = 8'd0;

    integer k;
    initial begin
        for (k = 0; k < 4096; k = k + 1)
            mem[k] = 8'd0;
    end

    always @(posedge wr_clk) begin
        if (wr_en) begin
            mem[{wr_addr, 2'b00}] <= wr_data[7:0];
            mem[{wr_addr, 2'b01}] <= wr_data[15:8];
            mem[{wr_addr, 2'b10}] <= wr_data[23:16];
            mem[{wr_addr, 2'b11}] <= wr_data[31:24];
        end
    end

    always @(posedge rd_clk) begin
        if (rd_en)
            rd_q <= mem[rd_addr];
    end

    assign rd_data = rd_q;
`elsif TARGET_XC6S
    wire        wr_bank0 = wr_en && !wr_addr[9];
    wire        wr_bank1 = wr_en &&  wr_addr[9];
    reg         rd_bank_q = 1'b0;

    always @(posedge rd_clk) begin
        if (rd_en)
            rd_bank_q <= rd_addr[11];
    end

    wire [31:0] doa0, doa1, dob0_unused, dob1_unused;
    wire [3:0]  dopa0_unused, dopa1_unused, dopb0_unused, dopb1_unused;

    RAMB16BWER #(
        .SIM_DEVICE    ("SPARTAN6"),
        .DATA_WIDTH_A  (9),
        .DATA_WIDTH_B  (36),
        .WRITE_MODE_A  ("READ_FIRST"),
        .WRITE_MODE_B  ("NO_CHANGE"),
        .DOA_REG       (0),
        .DOB_REG       (0)
    ) u_bank0 (
        .CLKA   (rd_clk),
        .ENA    (rd_en),
        .WEA    (4'b0000),
        .REGCEA (1'b1),
        .RSTA   (1'b0),
        .ADDRA  ({rd_addr[10:0], 3'b000}),
        .DIA    (32'd0),
        .DIPA   (4'b0000),
        .DOA    (doa0),
        .DOPA   (dopa0_unused),

        .CLKB   (wr_clk),
        .ENB    (wr_bank0),
        .WEB    ({4{wr_bank0}}),
        .REGCEB (1'b1),
        .RSTB   (1'b0),
        .ADDRB  ({wr_addr[8:0], 5'b00000}),
        .DIB    (wr_data),
        .DIPB   (4'b0000),
        .DOB    (dob0_unused),
        .DOPB   (dopb0_unused)
    );

    RAMB16BWER #(
        .SIM_DEVICE    ("SPARTAN6"),
        .DATA_WIDTH_A  (9),
        .DATA_WIDTH_B  (36),
        .WRITE_MODE_A  ("READ_FIRST"),
        .WRITE_MODE_B  ("NO_CHANGE"),
        .DOA_REG       (0),
        .DOB_REG       (0)
    ) u_bank1 (
        .CLKA   (rd_clk),
        .ENA    (rd_en),
        .WEA    (4'b0000),
        .REGCEA (1'b1),
        .RSTA   (1'b0),
        .ADDRA  ({rd_addr[10:0], 3'b000}),
        .DIA    (32'd0),
        .DIPA   (4'b0000),
        .DOA    (doa1),
        .DOPA   (dopa1_unused),

        .CLKB   (wr_clk),
        .ENB    (wr_bank1),
        .WEB    ({4{wr_bank1}}),
        .REGCEB (1'b1),
        .RSTB   (1'b0),
        .ADDRB  ({wr_addr[8:0], 5'b00000}),
        .DIB    (wr_data),
        .DIPB   (4'b0000),
        .DOB    (dob1_unused),
        .DOPB   (dopb1_unused)
    );

    assign rd_data = rd_bank_q ? doa1[7:0] : doa0[7:0];
`else
    wire        wr_bank0 = wr_en && !wr_addr[9];
    wire        wr_bank1 = wr_en &&  wr_addr[9];
    reg         rd_bank_q = 1'b0;

    always @(posedge rd_clk) begin
        if (rd_en)
            rd_bank_q <= rd_addr[11];
    end

    wire [7:0]  doa0, doa1;
    wire        dopa0_unused, dopa1_unused;
    wire [31:0] dob0_unused, dob1_unused;
    wire [3:0]  dopb0_unused, dopb1_unused;

    RAMB16_S9_S36 #(
        .WRITE_MODE_A ("READ_FIRST"),
        .WRITE_MODE_B ("NO_CHANGE")
    ) u_bank0 (
        .CLKA   (rd_clk),
        .ENA    (rd_en),
        .WEA    (1'b0),
        .SSRA   (1'b0),
        .ADDRA  (rd_addr[10:0]),
        .DIA    (8'd0),
        .DIPA   (1'b0),
        .DOA    (doa0),
        .DOPA   (dopa0_unused),

        .CLKB   (wr_clk),
        .ENB    (wr_bank0),
        .WEB    (wr_bank0),
        .SSRB   (1'b0),
        .ADDRB  (wr_addr[8:0]),
        .DIB    (wr_data),
        .DIPB   (4'b0000),
        .DOB    (dob0_unused),
        .DOPB   (dopb0_unused)
    );

    RAMB16_S9_S36 #(
        .WRITE_MODE_A ("READ_FIRST"),
        .WRITE_MODE_B ("NO_CHANGE")
    ) u_bank1 (
        .CLKA   (rd_clk),
        .ENA    (rd_en),
        .WEA    (1'b0),
        .SSRA   (1'b0),
        .ADDRA  (rd_addr[10:0]),
        .DIA    (8'd0),
        .DIPA   (1'b0),
        .DOA    (doa1),
        .DOPA   (dopa1_unused),

        .CLKB   (wr_clk),
        .ENB    (wr_bank1),
        .WEB    (wr_bank1),
        .SSRB   (1'b0),
        .ADDRB  (wr_addr[8:0]),
        .DIB    (wr_data),
        .DIPB   (4'b0000),
        .DOB    (dob1_unused),
        .DOPB   (dopb1_unused)
    );

    assign rd_data = rd_bank_q ? doa1 : doa0;
`endif

endmodule
