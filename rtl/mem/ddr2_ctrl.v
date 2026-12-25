// SPDX-License-Identifier: GPL-3.0-or-later
// Clean-Room Dual-Bank Lockstep DDR2 Controller (2 x MT47H32M16NF-25E = 128 MB @ 100 MHz / 200 MT/s)
// Synchronous 50 MHz SoC Bus Front-End + 100 MHz JEDEC DDR2 FSM & 64x64 Stream Buffer

`timescale 1ns / 1ps

module ddr2_ctrl #(
    parameter integer SIM_FAST_INIT = 0,
    parameter integer MEM_ADDR_W    = 27 // [26:2] -> 128 MB
) (
    input  wire                  clk_50,
    input  wire                  clk_100,
    input  wire                  clk_100_90,
    input  wire                  rst_n,
    input  wire [2:0]            rd_tap,

    // PanoTune Memory Bus Slave (clk_50 domain)
    output wire                  mem_init_done,
    input  wire                  mem_req,
    input  wire                  mem_we,
    input  wire                  mem_burst,
    input  wire [1:0]            mem_stream,
    input  wire [MEM_ADDR_W-1:2] mem_addr,
    input  wire [31:0]           mem_wdata,
    input  wire [3:0]            mem_wstrb,
    output wire [31:0]           mem_rdata,
    output wire [31:0]           mem_rdata_hi,
    output reg                   mem_rvalid,
    output reg                   mem_rvalid_wide,
    output wire                  mem_ready,

    // DDR2A Pads (Bank 3)
    output wire                  ddr2a_ck_p,
    output wire                  ddr2a_ck_n,
    output wire                  ddr2a_cke,
    output wire                  ddr2a_odt,
    output wire                  ddr2a_ras_n,
    output wire                  ddr2a_cas_n,
    output wire                  ddr2a_we_n,
    output wire [2:0]            ddr2a_ba,
    output wire [12:0]           ddr2a_a,
    output wire [1:0]            ddr2a_dm,
    inout  wire [15:0]           ddr2a_dq,
    inout  wire [1:0]            ddr2a_dqs_p,
    inout  wire [1:0]            ddr2a_dqs_n,

    // DDR2B Pads (Bank 1)
    output wire                  ddr2b_ck_p,
    output wire                  ddr2b_ck_n,
    output wire                  ddr2b_cke,
    output wire                  ddr2b_odt,
    output wire                  ddr2b_ras_n,
    output wire                  ddr2b_cas_n,
    output wire                  ddr2b_we_n,
    output wire [2:0]            ddr2b_ba,
    output wire [12:0]           ddr2b_a,
    output wire [1:0]            ddr2b_dm,
    inout  wire [15:0]           ddr2b_dq,
    inout  wire [1:0]            ddr2b_dqs_p,
    inout  wire [1:0]            ddr2b_dqs_n
);

    // -------------------------------------------------------------------------
    // Timing Constants @ 100 MHz (tCK = 10 ns)
    // -------------------------------------------------------------------------
    localparam [15:0] INIT_WAIT_CYCLES = (SIM_FAST_INIT != 0) ? 16'd32 : 16'd20400; // >200 us
    localparam [15:0] INIT_CKE_CYCLES  = (SIM_FAST_INIT != 0) ? 16'd8  : 16'd48;    // >=400 ns
    localparam [9:0]  TREFI_CYCLES     = 10'd640; // 6.40 us (safe margin before 128w stream + tREFI<=780)

    localparam [3:0]
        WAIT_TRP  = 4'd0,  // 2 clk_100 (20 ns >= 12.5/15 ns)
        WAIT_TRCD = 4'd0,  // 2 clk_100 (20 ns >= 12.5/15 ns)
        WAIT_TRFC = 4'd10, // 12 clk_100 (120 ns >= 105 ns for 512Mb DDR2)
        WAIT_TMRD = 4'd1,  // 3 clk_100 (30 ns >= 20 ns / 2 tCK)
        WAIT_TWR  = 4'd1;  // 3 clk_100 (30 ns >= 15 ns after last beat; 7 tCK WR->PRE)

    // DDR2 Mode Registers:
    // EMR1 = 0x0001 (DLL Disabled for clean <= 125 MHz operation, AL=0)
    // MR   = 0x0432 (WR=3tCK, CL=3, Sequential, BL=4)
    localparam [12:0] EMR2_VAL     = 13'h0000;
    localparam [12:0] EMR3_VAL     = 13'h0000;
    localparam [12:0] EMR1_OCD_DEF = 13'h0381; // DLL disabled + OCD Default
    localparam [12:0] EMR1_OCD_EX  = 13'h0001; // DLL disabled + OCD Exit
    localparam [12:0] MR_VAL       = 13'h0432; // WR=3tCK, CL=3, Sequential, BL=4

    // -------------------------------------------------------------------------
    // Local Synchronous Reset Capture (clk_50 -> clk_100, breaks fanout path)
    // -------------------------------------------------------------------------
    reg rst_local_50 = 1'b0;
    reg rst_50_n     = 1'b0;
    always @(posedge clk_50) begin
        rst_local_50 <= rst_n;
        rst_50_n     <= rst_local_50;
    end

    reg rst100_s1 = 1'b0;
    reg rst_100_n = 1'b0;
    always @(posedge clk_100) begin
        rst100_s1 <= rst_local_50;
        rst_100_n <= rst100_s1;
    end

    // -------------------------------------------------------------------------
    // Synchronous 2:1 Handshake State (clk_50 <-> clk_100)
    // -------------------------------------------------------------------------
    reg                  init_done_50        = 1'b0;
    reg                  busy_50             = 1'b0;
    reg                  req_tog_50          = 1'b0;
    reg                  done_ack_50         = 1'b0;
    reg                  rd_streaming_50     = 1'b0;
    reg [1:0]            rd_out_idx_50       = 2'd0;
    reg                  stream_rd_active_50 = 1'b0;
    reg [6:0]            stream_rd_idx_50    = 7'd0;
    reg [6:0]            stream_rd_target_50 = 7'd0;
    reg                  stream_last_sent_50 = 1'b0;
    reg                  stream_dram_done_50 = 1'b0;

    reg                  req_we_50           = 1'b0;
    reg                  req_burst_50        = 1'b0;
    reg [1:0]            req_stream_50       = 2'd0;
    reg [MEM_ADDR_W-1:2] req_addr_50         = {(MEM_ADDR_W-2){1'b0}};
    reg [31:0]           req_wdata_50        = 32'd0;
    reg [3:0]            req_wstrb_50        = 4'b0000;

    reg                  init_done_r         = 1'b0;
    reg                  busy_100            = 1'b0;
    reg                  req_ack_100         = 1'b0;
    reg                  done_tog_100        = 1'b0;

    reg                  req_we_100          = 1'b0;
    reg [1:0]            req_stream_100      = 2'd0;
    reg [MEM_ADDR_W-1:2] req_addr_100        = {(MEM_ADDR_W-2){1'b0}};
    reg [31:0]           req_wdata_100       = 32'd0;
    reg [3:0]            req_wstrb_100       = 4'b0000;

    reg [6:0]            stream_cyc          = 7'd0;
    reg [6:0]            stream_cmd_end      = 7'd0;
    reg [6:0]            stream_end_cyc      = 7'd0;
    reg [9:0]            stream_col          = 10'd0;

    reg [31:0] rbuf0 = 32'd0, rbuf1 = 32'd0, rbuf2 = 32'd0, rbuf3 = 32'd0;

    // 64 x 64-bit stream read buffer (written @ clk_100, drained @ clk_50)
    reg [6:0]  sbuf_wr_cnt_100 = 7'd0;
    reg [31:0] mem_rdata_r     = 32'd0;
    wire [31:0] sbuf_rd_lo, sbuf_rd_hi;

    assign mem_rdata     = mem_rvalid_wide ? sbuf_rd_lo : mem_rdata_r;
    assign mem_rdata_hi  = sbuf_rd_hi;
    assign mem_init_done = init_done_50;
    assign mem_ready     = init_done_50 && !busy_50;

    wire sbuf_we_100   = (state == ST_STREAM_RD) && (stream_cyc >= 7'd10);
    wire sbuf_rd_en_50 = stream_rd_active_50 && !stream_last_sent_50 &&
                         (req_tog_50 == req_ack_100) && (sbuf_wr_cnt_100 > stream_rd_idx_50);

`ifdef SIMULATION
    reg [31:0] sbuf_lo_mem [0:63];
    reg [31:0] sbuf_hi_mem [0:63];
    reg [31:0] sbuf_rd_lo_r = 32'd0;
    reg [31:0] sbuf_rd_hi_r = 32'd0;
    integer sbuf_i;
    initial begin
        for (sbuf_i = 0; sbuf_i < 64; sbuf_i = sbuf_i + 1) begin
            sbuf_lo_mem[sbuf_i] = 32'd0;
            sbuf_hi_mem[sbuf_i] = 32'd0;
        end
    end
    always @(posedge clk_100) begin
        if (sbuf_we_100) begin
            sbuf_lo_mem[sbuf_wr_cnt_100[5:0]] <= rd_dq0;
            sbuf_hi_mem[sbuf_wr_cnt_100[5:0]] <= rd_dq1;
        end
    end
    always @(posedge clk_50) begin
        if (sbuf_rd_en_50) begin
            sbuf_rd_lo_r <= sbuf_lo_mem[stream_rd_idx_50[5:0]];
            sbuf_rd_hi_r <= sbuf_hi_mem[stream_rd_idx_50[5:0]];
        end
    end
    assign sbuf_rd_lo = sbuf_rd_lo_r;
    assign sbuf_rd_hi = sbuf_rd_hi_r;
`else
    wire [31:0] sbuf_doa_lo_u, sbuf_doa_hi_u;
    wire [3:0]  sbuf_dopa_lo_u, sbuf_dopb_lo_u, sbuf_dopa_hi_u, sbuf_dopb_hi_u;

    RAMB16BWER #(
        .SIM_DEVICE   ("SPARTAN6"),
        .DATA_WIDTH_A (36),
        .DATA_WIDTH_B (36),
        .WRITE_MODE_A ("WRITE_FIRST"),
        .WRITE_MODE_B ("READ_FIRST"),
        .DOA_REG      (0),
        .DOB_REG      (0)
    ) u_sbuf_lo (
        .CLKA(clk_100), .ENA(sbuf_we_100), .WEA({4{sbuf_we_100}}),
        .REGCEA(1'b1), .RSTA(1'b0),
        .ADDRA({3'b000, sbuf_wr_cnt_100[5:0], 5'b00000}),
        .DIA(rd_dq0), .DIPA(4'b0000), .DOA(sbuf_doa_lo_u), .DOPA(sbuf_dopa_lo_u),
        .CLKB(clk_50), .ENB(sbuf_rd_en_50), .WEB(4'b0000),
        .REGCEB(1'b1), .RSTB(1'b0),
        .ADDRB({3'b000, stream_rd_idx_50[5:0], 5'b00000}),
        .DIB(32'd0), .DIPB(4'b0000), .DOB(sbuf_rd_lo), .DOPB(sbuf_dopb_lo_u)
    );

    RAMB16BWER #(
        .SIM_DEVICE   ("SPARTAN6"),
        .DATA_WIDTH_A (36),
        .DATA_WIDTH_B (36),
        .WRITE_MODE_A ("WRITE_FIRST"),
        .WRITE_MODE_B ("READ_FIRST"),
        .DOA_REG      (0),
        .DOB_REG      (0)
    ) u_sbuf_hi (
        .CLKA(clk_100), .ENA(sbuf_we_100), .WEA({4{sbuf_we_100}}),
        .REGCEA(1'b1), .RSTA(1'b0),
        .ADDRA({3'b000, sbuf_wr_cnt_100[5:0], 5'b00000}),
        .DIA(rd_dq1), .DIPA(4'b0000), .DOA(sbuf_doa_hi_u), .DOPA(sbuf_dopa_hi_u),
        .CLKB(clk_50), .ENB(sbuf_rd_en_50), .WEB(4'b0000),
        .REGCEB(1'b1), .RSTB(1'b0),
        .ADDRB({3'b000, stream_rd_idx_50[5:0], 5'b00000}),
        .DIB(32'd0), .DIPB(4'b0000), .DOB(sbuf_rd_hi), .DOPB(sbuf_dopb_hi_u)
    );
`endif

    // -------------------------------------------------------------------------
    // clk_50 Slave Front-End
    // -------------------------------------------------------------------------
    always @(posedge clk_50) begin
        if (!rst_50_n) begin
            init_done_50        <= 1'b0;
            busy_50             <= 1'b0;
            req_tog_50          <= 1'b0;
            done_ack_50         <= 1'b0;
            rd_streaming_50     <= 1'b0;
            rd_out_idx_50       <= 2'd0;
            stream_rd_active_50 <= 1'b0;
            stream_rd_idx_50    <= 7'd0;
            stream_rd_target_50 <= 7'd0;
            stream_last_sent_50 <= 1'b0;
            stream_dram_done_50 <= 1'b0;
            req_we_50           <= 1'b0;
            req_burst_50        <= 1'b0;
            req_stream_50       <= 2'd0;
            req_addr_50         <= {(MEM_ADDR_W-2){1'b0}};
            req_wdata_50        <= 32'd0;
            req_wstrb_50        <= 4'b0000;
            mem_rvalid          <= 1'b0;
            mem_rvalid_wide     <= 1'b0;
            mem_rdata_r         <= 32'd0;
        end else begin
            init_done_50    <= init_done_r;
            mem_rvalid      <= 1'b0;
            mem_rvalid_wide <= 1'b0;

            if (rd_streaming_50) begin
                mem_rvalid <= 1'b1;
                case (rd_out_idx_50)
                    2'd1:    mem_rdata_r <= rbuf1;
                    2'd2:    mem_rdata_r <= rbuf2;
                    default: mem_rdata_r <= rbuf3;
                endcase
                if (rd_out_idx_50 == 2'd3) begin
                    rd_streaming_50 <= 1'b0;
                    busy_50         <= 1'b0;
                end else begin
                    rd_out_idx_50 <= rd_out_idx_50 + 2'd1;
                end
            end else if (stream_rd_active_50) begin
                if (done_tog_100 != done_ack_50) begin
                    done_ack_50         <= done_tog_100;
                    stream_dram_done_50 <= 1'b1;
                end
                if (sbuf_rd_en_50) begin
                    mem_rvalid       <= 1'b1;
                    mem_rvalid_wide  <= 1'b1;
                    stream_rd_idx_50 <= stream_rd_idx_50 + 7'd1;
                    if ((stream_rd_idx_50 + 7'd1) == stream_rd_target_50)
                        stream_last_sent_50 <= 1'b1;
                end else if (stream_last_sent_50 && (stream_dram_done_50 || (done_tog_100 != done_ack_50))) begin
                    stream_rd_active_50 <= 1'b0;
                    stream_last_sent_50 <= 1'b0;
                    busy_50             <= 1'b0;
                end
            end else if (busy_50 && (done_tog_100 != done_ack_50)) begin
                done_ack_50 <= done_tog_100;
                if (req_we_50) begin
                    busy_50 <= 1'b0;
                end else begin
                    mem_rvalid  <= 1'b1;
                    mem_rdata_r <= rbuf0;
                    if (!req_burst_50) begin
                        busy_50 <= 1'b0;
                    end else begin
                        rd_streaming_50 <= 1'b1;
                        rd_out_idx_50   <= 2'd1;
                    end
                end
            end else if (mem_req && init_done_50 && !busy_50) begin
                req_we_50     <= mem_we;
                req_burst_50  <= mem_burst;
                req_stream_50 <= mem_stream;
                req_addr_50   <= mem_addr;
                req_wdata_50  <= mem_wdata;
                req_wstrb_50  <= mem_wstrb;
                busy_50       <= 1'b1;
                req_tog_50    <= ~req_tog_50;
                if (!mem_we && (mem_stream != 2'd0)) begin
                    stream_rd_active_50 <= 1'b1;
                    stream_rd_idx_50    <= 7'd0;
                    stream_rd_target_50 <= (mem_stream == 2'd2) ? 7'd64 : 7'd32;
                    stream_last_sent_50 <= 1'b0;
                    stream_dram_done_50 <= 1'b0;
                end
            end
        end
    end

    // -------------------------------------------------------------------------
    // JEDEC DDR2 State Machine (clk_100 domain)
    // -------------------------------------------------------------------------
    localparam [4:0]
        ST_INIT_WAIT   = 5'd0,
        ST_INIT_CKE_HI = 5'd1,
        ST_INIT_PRE1   = 5'd2,
        ST_INIT_EMR2   = 5'd3,
        ST_INIT_EMR3   = 5'd4,
        ST_INIT_EMR1   = 5'd5,
        ST_INIT_MR     = 5'd6,
        ST_INIT_PRE2   = 5'd7,
        ST_INIT_REF1   = 5'd8,
        ST_INIT_REF2   = 5'd9,
        ST_INIT_OCD_D  = 5'd10,
        ST_INIT_OCD_E  = 5'd11,
        ST_IDLE        = 5'd12,
        ST_WAIT_NEXT   = 5'd13,
        ST_ACT_WAIT    = 5'd14,
        ST_WR_CMD      = 5'd15,
        ST_WR_PRE      = 5'd16,
        ST_WR_B01      = 5'd17,
        ST_WR_B23      = 5'd18,
        ST_WR_POST     = 5'd19,
        ST_WR_RECOV    = 5'd20,
        ST_RD_CMD      = 5'd21,
        ST_RD_WAIT     = 5'd22,
        ST_RD_CAP01    = 5'd23,
        ST_RD_CAP23    = 5'd24,
        ST_PRE         = 5'd25,
        ST_STREAM_RD   = 5'd26,
        ST_STREAM_PRE  = 5'd27,
        ST_STREAM_WR   = 5'd28;

    reg [4:0]  state      = ST_INIT_WAIT;
    reg [4:0]  next_state = ST_IDLE;
    reg [15:0] wait_cnt   = INIT_WAIT_CYCLES;
    reg [9:0]  ref_cnt    = 10'd0;
    reg        ref_req    = 1'b0;

    reg        cmd_cke    = 1'b0;
    reg        cmd_odt    = 1'b0;
    reg        cmd_ras_n  = 1'b1;
    reg        cmd_cas_n  = 1'b1;
    reg        cmd_we_n   = 1'b1;
    reg [2:0]  cmd_ba     = 3'b000;
    reg [12:0] cmd_a      = 13'd0;

    reg        wr_dq_oe   = 1'b0;
    reg [31:0] wr_dq0     = 32'd0;
    reg [31:0] wr_dq1     = 32'd0;
    reg [3:0]  wr_dm0     = 4'b1111;
    reg [3:0]  wr_dm1     = 4'b1111;
    reg        wr_dqs_oe  = 1'b0;
    reg        wr_dqs_hi  = 1'b0;

    wire [31:0] rd_dq0, rd_dq1;

    // 2 x MT47H32M16 (4 banks -> BA[1:0], BA[2]=0; 13 rows; 10 cols -> 128 MB)
    wire [2:0]  req_bank = {1'b0, req_addr_100[26:25]};
    wire [12:0] req_col  = {3'b000, req_addr_100[11:2]}; // A10=0

    ddr2_phy_s6 u_phy (
        .clk_100     (clk_100),
        .clk_100_90  (clk_100_90),
        .rst_100_n   (rst_100_n),
        .cmd_cke     (cmd_cke),
        .cmd_odt     (cmd_odt),
        .cmd_ras_n   (cmd_ras_n),
        .cmd_cas_n   (cmd_cas_n),
        .cmd_we_n    (cmd_we_n),
        .cmd_ba      (cmd_ba),
        .cmd_a       (cmd_a),
        .wr_dq_oe    (wr_dq_oe),
        .wr_dq0      (wr_dq0),
        .wr_dq1      (wr_dq1),
        .wr_dm0      (wr_dm0),
        .wr_dm1      (wr_dm1),
        .wr_dqs_oe   (wr_dqs_oe),
        .wr_dqs_hi   (wr_dqs_hi),
        .rd_tap      (rd_tap),
        .rd_dq0      (rd_dq0),
        .rd_dq1      (rd_dq1),
        .ddr2a_ck_p  (ddr2a_ck_p),
        .ddr2a_ck_n  (ddr2a_ck_n),
        .ddr2a_cke   (ddr2a_cke),
        .ddr2a_odt   (ddr2a_odt),
        .ddr2a_ras_n (ddr2a_ras_n),
        .ddr2a_cas_n (ddr2a_cas_n),
        .ddr2a_we_n  (ddr2a_we_n),
        .ddr2a_ba    (ddr2a_ba),
        .ddr2a_a     (ddr2a_a),
        .ddr2a_dm    (ddr2a_dm),
        .ddr2a_dq    (ddr2a_dq),
        .ddr2a_dqs_p (ddr2a_dqs_p),
        .ddr2a_dqs_n (ddr2a_dqs_n),
        .ddr2b_ck_p  (ddr2b_ck_p),
        .ddr2b_ck_n  (ddr2b_ck_n),
        .ddr2b_cke   (ddr2b_cke),
        .ddr2b_odt   (ddr2b_odt),
        .ddr2b_ras_n (ddr2b_ras_n),
        .ddr2b_cas_n (ddr2b_cas_n),
        .ddr2b_we_n  (ddr2b_we_n),
        .ddr2b_ba    (ddr2b_ba),
        .ddr2b_a     (ddr2b_a),
        .ddr2b_dm    (ddr2b_dm),
        .ddr2b_dq    (ddr2b_dq),
        .ddr2b_dqs_p (ddr2b_dqs_p),
        .ddr2b_dqs_n (ddr2b_dqs_n)
    );

    task issue_nop;
        begin
            cmd_ras_n <= 1'b1;
            cmd_cas_n <= 1'b1;
            cmd_we_n  <= 1'b1;
        end
    endtask

    always @(posedge clk_100) begin
        if (!rst_100_n) begin
            state           <= ST_INIT_WAIT;
            next_state      <= ST_IDLE;
            wait_cnt        <= INIT_WAIT_CYCLES;
            init_done_r     <= 1'b0;
            busy_100        <= 1'b0;
            req_ack_100     <= 1'b0;
            done_tog_100    <= 1'b0;
            req_we_100      <= 1'b0;
            req_stream_100  <= 2'd0;
            req_addr_100    <= {(MEM_ADDR_W-2){1'b0}};
            req_wdata_100   <= 32'd0;
            req_wstrb_100   <= 4'b0000;
            stream_cyc      <= 7'd0;
            stream_cmd_end  <= 7'd0;
            stream_end_cyc  <= 7'd0;
            stream_col      <= 10'd0;
            sbuf_wr_cnt_100 <= 7'd0;
            ref_cnt         <= 10'd0;
            ref_req         <= 1'b0;

            cmd_cke         <= 1'b0;
            cmd_odt         <= 1'b0;
            cmd_ras_n       <= 1'b1;
            cmd_cas_n       <= 1'b1;
            cmd_we_n        <= 1'b1;
            cmd_ba          <= 3'b000;
            cmd_a           <= 13'd0;

            wr_dq_oe        <= 1'b0;
            wr_dq0          <= 32'd0;
            wr_dq1          <= 32'd0;
            wr_dm0          <= 4'b1111;
            wr_dm1          <= 4'b1111;
            wr_dqs_oe       <= 1'b0;
            wr_dqs_hi       <= 1'b0;
            rbuf0           <= 32'd0;
            rbuf1           <= 32'd0;
            rbuf2           <= 32'd0;
            rbuf3           <= 32'd0;
        end else begin
            issue_nop();
            wr_dq_oe  <= 1'b0;
            wr_dqs_oe <= 1'b0;
            wr_dqs_hi <= 1'b0;
            wr_dm0    <= 4'b1111;
            wr_dm1    <= 4'b1111;

            if (init_done_r) begin
                if (ref_cnt == (TREFI_CYCLES - 10'd1)) begin
                    ref_cnt <= 10'd0;
                    ref_req <= 1'b1;
                end else begin
                    ref_cnt <= ref_cnt + 10'd1;
                end
            end

            case (state)
                ST_INIT_WAIT: begin
                    cmd_cke <= 1'b0;
                    if (wait_cnt == 16'd0) begin
                        cmd_cke  <= 1'b1;
                        wait_cnt <= INIT_CKE_CYCLES;
                        state    <= ST_INIT_CKE_HI;
                    end else begin
                        wait_cnt <= wait_cnt - 16'd1;
                    end
                end

                ST_INIT_CKE_HI: begin
                    cmd_cke <= 1'b1;
                    if (wait_cnt == 16'd0)
                        state <= ST_INIT_PRE1;
                    else
                        wait_cnt <= wait_cnt - 16'd1;
                end

                ST_INIT_PRE1: begin
                    cmd_cke    <= 1'b1;
                    cmd_ras_n  <= 1'b0; cmd_cas_n <= 1'b1; cmd_we_n <= 1'b0;
                    cmd_ba     <= 3'b000;
                    cmd_a      <= 13'h0400;
                    wait_cnt   <= {12'd0, WAIT_TRP};
                    next_state <= ST_INIT_EMR2;
                    state      <= ST_WAIT_NEXT;
                end

                ST_INIT_EMR2: begin
                    cmd_ras_n  <= 1'b0; cmd_cas_n <= 1'b0; cmd_we_n <= 1'b0;
                    cmd_ba     <= 3'b010; cmd_a <= EMR2_VAL;
                    wait_cnt   <= {12'd0, WAIT_TMRD};
                    next_state <= ST_INIT_EMR3;
                    state      <= ST_WAIT_NEXT;
                end

                ST_INIT_EMR3: begin
                    cmd_ras_n  <= 1'b0; cmd_cas_n <= 1'b0; cmd_we_n <= 1'b0;
                    cmd_ba     <= 3'b011; cmd_a <= EMR3_VAL;
                    wait_cnt   <= {12'd0, WAIT_TMRD};
                    next_state <= ST_INIT_EMR1;
                    state      <= ST_WAIT_NEXT;
                end

                ST_INIT_EMR1: begin
                    cmd_ras_n  <= 1'b0; cmd_cas_n <= 1'b0; cmd_we_n <= 1'b0;
                    cmd_ba     <= 3'b001; cmd_a <= EMR1_OCD_EX;
                    wait_cnt   <= {12'd0, WAIT_TMRD};
                    next_state <= ST_INIT_MR;
                    state      <= ST_WAIT_NEXT;
                end

                ST_INIT_MR: begin
                    cmd_ras_n  <= 1'b0; cmd_cas_n <= 1'b0; cmd_we_n <= 1'b0;
                    cmd_ba     <= 3'b000; cmd_a <= MR_VAL;
                    wait_cnt   <= {12'd0, WAIT_TMRD};
                    next_state <= ST_INIT_PRE2;
                    state      <= ST_WAIT_NEXT;
                end

                ST_INIT_PRE2: begin
                    cmd_ras_n  <= 1'b0; cmd_cas_n <= 1'b1; cmd_we_n <= 1'b0;
                    cmd_ba     <= 3'b000; cmd_a <= 13'h0400;
                    wait_cnt   <= {12'd0, WAIT_TRP};
                    next_state <= ST_INIT_REF1;
                    state      <= ST_WAIT_NEXT;
                end

                ST_INIT_REF1: begin
                    cmd_ras_n  <= 1'b0; cmd_cas_n <= 1'b0; cmd_we_n <= 1'b1;
                    wait_cnt   <= {12'd0, WAIT_TRFC};
                    next_state <= ST_INIT_REF2;
                    state      <= ST_WAIT_NEXT;
                end

                ST_INIT_REF2: begin
                    cmd_ras_n  <= 1'b0; cmd_cas_n <= 1'b0; cmd_we_n <= 1'b1;
                    wait_cnt   <= {12'd0, WAIT_TRFC};
                    next_state <= ST_INIT_OCD_D;
                    state      <= ST_WAIT_NEXT;
                end

                ST_INIT_OCD_D: begin
                    cmd_ras_n  <= 1'b0; cmd_cas_n <= 1'b0; cmd_we_n <= 1'b0;
                    cmd_ba     <= 3'b001; cmd_a <= EMR1_OCD_DEF;
                    wait_cnt   <= {12'd0, WAIT_TMRD};
                    next_state <= ST_INIT_OCD_E;
                    state      <= ST_WAIT_NEXT;
                end

                ST_INIT_OCD_E: begin
                    cmd_ras_n  <= 1'b0; cmd_cas_n <= 1'b0; cmd_we_n <= 1'b0;
                    cmd_ba     <= 3'b001; cmd_a <= EMR1_OCD_EX;
                    wait_cnt   <= {12'd0, WAIT_TMRD};
                    next_state <= ST_IDLE;
                    state      <= ST_WAIT_NEXT;
                end

                ST_WAIT_NEXT: begin
                    if (wait_cnt == 16'd0) begin
                        if (next_state == ST_IDLE) begin
                            init_done_r <= 1'b1;
                            if (busy_100) begin
                                busy_100     <= 1'b0;
                                done_tog_100 <= ~done_tog_100;
                            end
                        end
                        state <= next_state;
                    end else begin
                        wait_cnt <= wait_cnt - 16'd1;
                    end
                end

                ST_IDLE: begin
                    init_done_r <= 1'b1;
                    if (ref_req) begin
                        ref_req    <= 1'b0;
                        cmd_ras_n  <= 1'b0; cmd_cas_n <= 1'b0; cmd_we_n <= 1'b1;
                        wait_cnt   <= {12'd0, WAIT_TRFC};
                        next_state <= ST_IDLE;
                        state      <= ST_WAIT_NEXT;
                    end else if (req_tog_50 != req_ack_100) begin
                        req_we_100      <= req_we_50;
                        req_stream_100  <= req_stream_50;
                        req_addr_100    <= req_addr_50;
                        req_wdata_100   <= req_wdata_50;
                        req_wstrb_100   <= req_wstrb_50;
                        req_ack_100     <= req_tog_50;
                        busy_100        <= 1'b1;
                        sbuf_wr_cnt_100 <= 7'd0;

                        cmd_ras_n <= 1'b0; cmd_cas_n <= 1'b1; cmd_we_n <= 1'b1;
                        cmd_ba    <= {1'b0, req_addr_50[26:25]};
                        cmd_a     <= req_addr_50[24:12];
                        wait_cnt  <= {12'd0, WAIT_TRCD};
                        state     <= ST_ACT_WAIT;
                    end
                end

                ST_ACT_WAIT: begin
                    if (wait_cnt == 16'd0) begin
                        if (!req_we_100 && (req_stream_100 != 2'd0)) begin
                            stream_cyc     <= 7'd0;
                            stream_col     <= req_addr_100[11:2];
                            stream_cmd_end <= (req_stream_100 == 2'd2) ? 7'd62 : 7'd30;
                            stream_end_cyc <= (req_stream_100 == 2'd2) ? 7'd73 : 7'd41;
                            state          <= ST_STREAM_RD;
                        end else if (req_we_100 && (req_stream_100 != 2'd0)) begin
                            stream_cyc     <= 7'd0;
                            stream_col     <= req_addr_100[11:2];
                            stream_cmd_end <= (req_stream_100 == 2'd2) ? 7'd62 :
                                              ((req_stream_100 == 2'd1) ? 7'd30 : 7'd6);
                            stream_end_cyc <= (req_stream_100 == 2'd2) ? 7'd65 :
                                              ((req_stream_100 == 2'd1) ? 7'd33 : 7'd9);
                            state          <= ST_STREAM_WR;
                        end else begin
                            state <= req_we_100 ? ST_WR_CMD : ST_RD_CMD;
                        end
                    end else begin
                        wait_cnt <= wait_cnt - 16'd1;
                    end
                end

                // DDR2 Write Latency WL = AL(0) + CL(3) - 1 = 2 tCK
                ST_WR_CMD: begin
                    cmd_ras_n <= 1'b1; cmd_cas_n <= 1'b0; cmd_we_n <= 1'b0;
                    cmd_ba    <= req_bank;
                    cmd_a     <= req_col;
                    state     <= ST_WR_PRE;
                end

                ST_WR_PRE: begin
                    wr_dqs_oe <= 1'b1;
                    wr_dqs_hi <= 1'b0; // DQS preamble LOW before WL=2 rising DQS edge
                    state     <= ST_WR_B01;
                end

                ST_WR_B01: begin
                    wr_dqs_oe <= 1'b1;
                    wr_dqs_hi <= 1'b1;
                    wr_dq_oe  <= 1'b1;
                    wr_dq0    <= req_wdata_100;
                    wr_dm0    <= ~req_wstrb_100;
                    wr_dq1    <= 32'd0;
                    wr_dm1    <= 4'b1111;
                    state     <= ST_WR_B23;
                end

                ST_WR_B23: begin
                    wr_dqs_oe <= 1'b1;
                    wr_dqs_hi <= 1'b1;
                    wr_dq_oe  <= 1'b1;
                    wr_dq0    <= 32'd0;
                    wr_dm0    <= 4'b1111;
                    wr_dq1    <= 32'd0;
                    wr_dm1    <= 4'b1111;
                    state     <= ST_WR_POST;
                end

                ST_WR_POST: begin
                    wr_dqs_oe <= 1'b1;
                    wr_dqs_hi <= 1'b0;
                    wait_cnt  <= {12'd0, WAIT_TWR};
                    state     <= ST_WR_RECOV;
                end

                ST_WR_RECOV: begin
                    if (wait_cnt == 16'd0)
                        state <= ST_PRE;
                    else
                        wait_cnt <= wait_cnt - 16'd1;
                end

                // Read Burst (BL=4, CL=3)
                ST_RD_CMD: begin
                    cmd_ras_n <= 1'b1; cmd_cas_n <= 1'b0; cmd_we_n <= 1'b1;
                    cmd_ba    <= req_bank;
                    cmd_a     <= req_col;
                    wait_cnt  <= 16'd8;
                    state     <= ST_RD_WAIT;
                end

                ST_RD_WAIT: begin
                    if (wait_cnt == 16'd0)
                        state <= ST_RD_CAP01;
                    else
                        wait_cnt <= wait_cnt - 16'd1;
                end

                ST_RD_CAP01: begin
                    rbuf0 <= rd_dq0;
                    rbuf1 <= rd_dq1;
                    state <= ST_RD_CAP23;
                end

                ST_RD_CAP23: begin
                    rbuf2 <= rd_dq0;
                    rbuf3 <= rd_dq1;
                    state <= ST_PRE;
                end

                ST_PRE: begin
                    cmd_ras_n  <= 1'b0; cmd_cas_n <= 1'b1; cmd_we_n <= 1'b0;
                    cmd_ba     <= req_bank;
                    cmd_a      <= 13'd0;
                    wait_cnt   <= {12'd0, WAIT_TRP};
                    next_state <= ST_IDLE;
                    state      <= ST_WAIT_NEXT;
                end

                // Open-Page 64-bit Streaming Read (1 BL4/2 clk_100 = 800 MB/s peak into sbuf)
                ST_STREAM_RD: begin
                    if (!stream_cyc[0] && (stream_cyc <= stream_cmd_end)) begin
                        cmd_ras_n  <= 1'b1;
                        cmd_cas_n  <= 1'b0;
                        cmd_we_n   <= 1'b1;
                        cmd_ba     <= req_bank;
                        cmd_a      <= {3'b000, stream_col};
                        stream_col <= stream_col + 10'd4;
                    end
                    if (stream_cyc >= 7'd10)
                        sbuf_wr_cnt_100 <= sbuf_wr_cnt_100 + 7'd1;
                    if (stream_cyc == stream_end_cyc)
                        state <= ST_STREAM_PRE;
                    else
                        stream_cyc <= stream_cyc + 7'd1;
                end

                ST_STREAM_PRE: begin
                    cmd_ras_n  <= 1'b0; cmd_cas_n <= 1'b1; cmd_we_n <= 1'b0;
                    cmd_ba     <= req_bank;
                    cmd_a      <= 13'd0;
                    wait_cnt   <= {12'd0, WAIT_TRP};
                    next_state <= ST_IDLE;
                    state      <= ST_WAIT_NEXT;
                end

                // Open-Page 64-bit Streaming Write Fill (1 BL4/2 clk_100 = 800 MB/s peak)
                ST_STREAM_WR: begin
                    if (!stream_cyc[0] && (stream_cyc <= stream_cmd_end)) begin
                        cmd_ras_n  <= 1'b1;
                        cmd_cas_n  <= 1'b0;
                        cmd_we_n   <= 1'b0;
                        cmd_ba     <= req_bank;
                        cmd_a      <= {3'b000, stream_col};
                        stream_col <= stream_col + 10'd4;
                    end
                    if (stream_cyc == 7'd1) begin
                        wr_dqs_oe <= 1'b1;
                        wr_dqs_hi <= 1'b0;
                    end else if (stream_cyc >= 7'd2) begin
                        wr_dqs_oe <= 1'b1;
                        wr_dqs_hi <= 1'b1;
                        wr_dq_oe  <= 1'b1;
                        wr_dq0    <= req_wdata_100;
                        wr_dq1    <= req_wdata_100;
                        wr_dm0    <= ~req_wstrb_100;
                        wr_dm1    <= ~req_wstrb_100;
                    end
                    if (stream_cyc == stream_end_cyc)
                        state <= ST_WR_POST;
                    else
                        stream_cyc <= stream_cyc + 7'd1;
                end

                default: state <= ST_IDLE;
            endcase
        end
    end

endmodule
