// SPDX-License-Identifier: GPL-3.0-or-later
// Parameterized Dual-Clock BRAM FIFO Storage (default 1024x32 = 4 KB, 2x RAMB16 Even/Odd)
// Supports ADDR_W=10 (4 KB), 11 (8 KB), 12 (16 KB) with 64b/32b Write and 32b Read.

`timescale 1ns / 1ps

module dp_bram_1024x32_cdc #(
    parameter integer ADDR_W = 10
) (
    input  wire              wr_clk,
    input  wire              wr_en,
    input  wire              wr_wide,
    input  wire [ADDR_W-1:0] wr_addr,
    input  wire [31:0]       wr_data,
    input  wire [31:0]       wr_data_hi,

    input  wire              rd_clk,
    input  wire              rd_en,
    input  wire [ADDR_W-1:0] rd_addr,
    output wire [31:0]       rd_data
);

    localparam integer DEPTH     = (1 << ADDR_W);
    localparam integer NUM_BANKS = (1 << (ADDR_W - 10));
    localparam integer BANK_BITS = (ADDR_W > 10) ? (ADDR_W - 10) : 1;

    wire        wr_en_even   = wr_en && (wr_wide || !wr_addr[0]);
    wire        wr_en_odd    = wr_en && (wr_wide ||  wr_addr[0]);
    wire [31:0] wr_data_even = wr_data;
    wire [31:0] wr_data_odd  = wr_wide ? wr_data_hi : wr_data;

`ifdef SIMULATION
    reg [31:0] mem [0:DEPTH-1];
    reg [31:0] q_b = 32'd0;

    integer k;
    initial begin
        for (k = 0; k < DEPTH; k = k + 1)
            mem[k] = 32'd0;
    end

    always @(posedge wr_clk) begin
        if (wr_en_even)
            mem[{wr_addr[ADDR_W-1:1], 1'b0}] <= wr_data_even;
        if (wr_en_odd)
            mem[{wr_addr[ADDR_W-1:1], 1'b1}] <= wr_data_odd;
    end

    always @(posedge rd_clk) begin
        if (rd_en)
            q_b <= mem[rd_addr];
    end

    assign rd_data = q_b;
`elsif TARGET_XC6S
    wire [BANK_BITS-1:0] wr_bank;
    wire [BANK_BITS-1:0] rd_bank;
    generate
        if (ADDR_W > 10) begin : gen_bank_sel_xc6s
            assign wr_bank = wr_addr[ADDR_W-1:10];
            assign rd_bank = rd_addr[ADDR_W-1:10];
        end else begin : gen_single_bank_xc6s
            assign wr_bank = {BANK_BITS{1'b0}};
            assign rd_bank = {BANK_BITS{1'b0}};
        end
    endgenerate

    wire [31:0] bank_dob_even [0:NUM_BANKS-1];
    wire [31:0] bank_dob_odd  [0:NUM_BANKS-1];

    genvar bk;
    generate
        for (bk = 0; bk < NUM_BANKS; bk = bk + 1) begin : gen_bank
            localparam [BANK_BITS-1:0] BK_IDX = bk;
            wire bk_we_even = wr_en_even && (wr_bank == BK_IDX);
            wire bk_we_odd  = wr_en_odd  && (wr_bank == BK_IDX);
            wire bk_rd_en   = rd_en      && (rd_bank == BK_IDX);
            wire [31:0] doa_ev_unused, doa_od_unused;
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
                .ENA    (bk_we_even),
                .WEA    ({4{bk_we_even}}),
                .REGCEA (1'b1),
                .RSTA   (1'b0),
                .ADDRA  ({wr_addr[9:1], 5'b00000}),
                .DIA    (wr_data_even),
                .DIPA   (4'b0000),
                .DOA    (doa_ev_unused),
                .DOPA   (dopa_ev_unused),

                .CLKB   (rd_clk),
                .ENB    (bk_rd_en),
                .WEB    (4'b0000),
                .REGCEB (1'b1),
                .RSTB   (1'b0),
                .ADDRB  ({rd_addr[9:1], 5'b00000}),
                .DIB    (32'd0),
                .DIPB   (4'b0000),
                .DOB    (bank_dob_even[bk]),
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
                .ENA    (bk_we_odd),
                .WEA    ({4{bk_we_odd}}),
                .REGCEA (1'b1),
                .RSTA   (1'b0),
                .ADDRA  ({wr_addr[9:1], 5'b00000}),
                .DIA    (wr_data_odd),
                .DIPA   (4'b0000),
                .DOA    (doa_od_unused),
                .DOPA   (dopa_od_unused),

                .CLKB   (rd_clk),
                .ENB    (bk_rd_en),
                .WEB    (4'b0000),
                .REGCEB (1'b1),
                .RSTB   (1'b0),
                .ADDRB  ({rd_addr[9:1], 5'b00000}),
                .DIB    (32'd0),
                .DIPB   (4'b0000),
                .DOB    (bank_dob_odd[bk]),
                .DOPB   (dopb_od_unused)
            );
        end
    endgenerate

    reg                 rd_odd_q  = 1'b0;
    reg [BANK_BITS-1:0] rd_bank_q = {BANK_BITS{1'b0}};
    always @(posedge rd_clk) begin
        if (rd_en) begin
            rd_odd_q  <= rd_addr[0];
            rd_bank_q <= rd_bank;
        end
    end
    assign rd_data = rd_odd_q ? bank_dob_odd[rd_bank_q] : bank_dob_even[rd_bank_q];
`else
    wire [BANK_BITS-1:0] wr_bank;
    wire [BANK_BITS-1:0] rd_bank;
    generate
        if (ADDR_W > 10) begin : gen_bank_sel_s3e
            assign wr_bank = wr_addr[ADDR_W-1:10];
            assign rd_bank = rd_addr[ADDR_W-1:10];
        end else begin : gen_single_bank_s3e
            assign wr_bank = {BANK_BITS{1'b0}};
            assign rd_bank = {BANK_BITS{1'b0}};
        end
    endgenerate

    wire [31:0] bank_dob_even [0:NUM_BANKS-1];
    wire [31:0] bank_dob_odd  [0:NUM_BANKS-1];

    genvar bk;
    generate
        for (bk = 0; bk < NUM_BANKS; bk = bk + 1) begin : gen_bank
            localparam [BANK_BITS-1:0] BK_IDX = bk;
            wire bk_we_even = wr_en_even && (wr_bank == BK_IDX);
            wire bk_we_odd  = wr_en_odd  && (wr_bank == BK_IDX);
            wire bk_rd_en   = rd_en      && (rd_bank == BK_IDX);
            wire [31:0] doa_ev_unused, doa_od_unused;
            wire [3:0]  dopa_ev_unused, dopa_od_unused;
            wire [3:0]  dopb_ev_unused, dopb_od_unused;

            RAMB16_S36_S36 #(
                .WRITE_MODE_A ("NO_CHANGE"),
                .WRITE_MODE_B ("READ_FIRST")
            ) u_ramb16_even (
                .CLKA   (wr_clk),
                .ENA    (bk_we_even),
                .WEA    (bk_we_even),
                .SSRA   (1'b0),
                .ADDRA  (wr_addr[9:1]),
                .DIA    (wr_data_even),
                .DIPA   (4'b0000),
                .DOA    (doa_ev_unused),
                .DOPA   (dopa_ev_unused),

                .CLKB   (rd_clk),
                .ENB    (bk_rd_en),
                .WEB    (1'b0),
                .SSRB   (1'b0),
                .ADDRB  (rd_addr[9:1]),
                .DIB    (32'd0),
                .DIPB   (4'b0000),
                .DOB    (bank_dob_even[bk]),
                .DOPB   (dopb_ev_unused)
            );

            RAMB16_S36_S36 #(
                .WRITE_MODE_A ("NO_CHANGE"),
                .WRITE_MODE_B ("READ_FIRST")
            ) u_ramb16_odd (
                .CLKA   (wr_clk),
                .ENA    (bk_we_odd),
                .WEA    (bk_we_odd),
                .SSRA   (1'b0),
                .ADDRA  (wr_addr[9:1]),
                .DIA    (wr_data_odd),
                .DIPA   (4'b0000),
                .DOA    (doa_od_unused),
                .DOPA   (dopa_od_unused),

                .CLKB   (rd_clk),
                .ENB    (bk_rd_en),
                .WEB    (1'b0),
                .SSRB   (1'b0),
                .ADDRB  (rd_addr[9:1]),
                .DIB    (32'd0),
                .DIPB   (4'b0000),
                .DOB    (bank_dob_odd[bk]),
                .DOPB   (dopb_od_unused)
            );
        end
    endgenerate

    reg                 rd_odd_q  = 1'b0;
    reg [BANK_BITS-1:0] rd_bank_q = {BANK_BITS{1'b0}};
    always @(posedge rd_clk) begin
        if (rd_en) begin
            rd_odd_q  <= rd_addr[0];
            rd_bank_q <= rd_bank;
        end
    end
    assign rd_data = rd_odd_q ? bank_dob_odd[rd_bank_q] : bank_dob_even[rd_bank_q];
`endif

endmodule
