// SPDX-License-Identifier: GPL-3.0-or-later
// 1024 x 32-bit Dual-Clock BRAM FIFO Storage (4 KB, 2x RAMB16 Even/Odd, 64b/32b Write / 32b Read)

`timescale 1ns / 1ps

module dp_bram_1024x32_cdc (
    input  wire        wr_clk,
    input  wire        wr_en,
    input  wire        wr_wide,
    input  wire [9:0]  wr_addr,
    input  wire [31:0] wr_data,
    input  wire [31:0] wr_data_hi,

    input  wire        rd_clk,
    input  wire        rd_en,
    input  wire [9:0]  rd_addr,
    output wire [31:0] rd_data
);

    wire        wr_en_even   = wr_en && (wr_wide || !wr_addr[0]);
    wire        wr_en_odd    = wr_en && (wr_wide ||  wr_addr[0]);
    wire [31:0] wr_data_even = wr_data;
    wire [31:0] wr_data_odd  = wr_wide ? wr_data_hi : wr_data;

`ifdef SIMULATION
    reg [31:0] mem [0:1023];
    reg [31:0] q_b = 32'd0;

    integer k;
    initial begin
        for (k = 0; k < 1024; k = k + 1)
            mem[k] = 32'd0;
    end

    always @(posedge wr_clk) begin
        if (wr_en_even)
            mem[{wr_addr[9:1], 1'b0}] <= wr_data_even;
        if (wr_en_odd)
            mem[{wr_addr[9:1], 1'b1}] <= wr_data_odd;
    end

    always @(posedge rd_clk) begin
        if (rd_en)
            q_b <= mem[rd_addr];
    end

    assign rd_data = q_b;
`elsif TARGET_XC6S
    wire [31:0] doa_ev_unused, doa_od_unused;
    wire [31:0] dob_even, dob_odd;
    wire [3:0]  dopa_ev_unused, dopa_od_unused;
    wire [3:0]  dopb_ev_unused, dopb_od_unused;

    RAMB16BWER #(
        .SIM_DEVICE    ("SPARTAN6"),
        .DATA_WIDTH_A  (36),
        .DATA_WIDTH_B  (36),
        .WRITE_MODE_A  ("NO_CHANGE"),
        .WRITE_MODE_B  ("READ_FIRST"),
        .DOA_REG       (0),
        .DOB_REG       (0)
    ) u_ramb16_even (
        .CLKA   (wr_clk),
        .ENA    (wr_en_even),
        .WEA    ({4{wr_en_even}}),
        .REGCEA (1'b1),
        .RSTA   (1'b0),
        .ADDRA  ({wr_addr[9:1], 5'b00000}),
        .DIA    (wr_data_even),
        .DIPA   (4'b0000),
        .DOA    (doa_ev_unused),
        .DOPA   (dopa_ev_unused),

        .CLKB   (rd_clk),
        .ENB    (rd_en),
        .WEB    (4'b0000),
        .REGCEB (1'b1),
        .RSTB   (1'b0),
        .ADDRB  ({rd_addr[9:1], 5'b00000}),
        .DIB    (32'd0),
        .DIPB   (4'b0000),
        .DOB    (dob_even),
        .DOPB   (dopb_ev_unused)
    );

    RAMB16BWER #(
        .SIM_DEVICE    ("SPARTAN6"),
        .DATA_WIDTH_A  (36),
        .DATA_WIDTH_B  (36),
        .WRITE_MODE_A  ("NO_CHANGE"),
        .WRITE_MODE_B  ("READ_FIRST"),
        .DOA_REG       (0),
        .DOB_REG       (0)
    ) u_ramb16_odd (
        .CLKA   (wr_clk),
        .ENA    (wr_en_odd),
        .WEA    ({4{wr_en_odd}}),
        .REGCEA (1'b1),
        .RSTA   (1'b0),
        .ADDRA  ({wr_addr[9:1], 5'b00000}),
        .DIA    (wr_data_odd),
        .DIPA   (4'b0000),
        .DOA    (doa_od_unused),
        .DOPA   (dopa_od_unused),

        .CLKB   (rd_clk),
        .ENB    (rd_en),
        .WEB    (4'b0000),
        .REGCEB (1'b1),
        .RSTB   (1'b0),
        .ADDRB  ({rd_addr[9:1], 5'b00000}),
        .DIB    (32'd0),
        .DIPB   (4'b0000),
        .DOB    (dob_odd),
        .DOPB   (dopb_od_unused)
    );

    reg rd_odd_q = 1'b0;
    always @(posedge rd_clk) begin
        if (rd_en)
            rd_odd_q <= rd_addr[0];
    end
    assign rd_data = rd_odd_q ? dob_odd : dob_even;
`else
    wire [31:0] doa_ev_unused, doa_od_unused;
    wire [31:0] dob_even, dob_odd;
    wire [3:0]  dopa_ev_unused, dopa_od_unused;
    wire [3:0]  dopb_ev_unused, dopb_od_unused;

    RAMB16_S36_S36 #(
        .WRITE_MODE_A ("NO_CHANGE"),
        .WRITE_MODE_B ("READ_FIRST")
    ) u_ramb16_even (
        .CLKA   (wr_clk),
        .ENA    (wr_en_even),
        .WEA    (wr_en_even),
        .SSRA   (1'b0),
        .ADDRA  (wr_addr[9:1]),
        .DIA    (wr_data_even),
        .DIPA   (4'b0000),
        .DOA    (doa_ev_unused),
        .DOPA   (dopa_ev_unused),

        .CLKB   (rd_clk),
        .ENB    (rd_en),
        .WEB    (1'b0),
        .SSRB   (1'b0),
        .ADDRB  (rd_addr[9:1]),
        .DIB    (32'd0),
        .DIPB   (4'b0000),
        .DOB    (dob_even),
        .DOPB   (dopb_ev_unused)
    );

    RAMB16_S36_S36 #(
        .WRITE_MODE_A ("NO_CHANGE"),
        .WRITE_MODE_B ("READ_FIRST")
    ) u_ramb16_odd (
        .CLKA   (wr_clk),
        .ENA    (wr_en_odd),
        .WEA    (wr_en_odd),
        .SSRA   (1'b0),
        .ADDRA  (wr_addr[9:1]),
        .DIA    (wr_data_odd),
        .DIPA   (4'b0000),
        .DOA    (doa_od_unused),
        .DOPA   (dopa_od_unused),

        .CLKB   (rd_clk),
        .ENB    (rd_en),
        .WEB    (1'b0),
        .SSRB   (1'b0),
        .ADDRB  (rd_addr[9:1]),
        .DIB    (32'd0),
        .DIPB   (4'b0000),
        .DOB    (dob_odd),
        .DOPB   (dopb_od_unused)
    );

    reg rd_odd_q = 1'b0;
    always @(posedge rd_clk) begin
        if (rd_en)
            rd_odd_q <= rd_addr[0];
    end
    assign rd_data = rd_odd_q ? dob_odd : dob_even;
`endif

endmodule
