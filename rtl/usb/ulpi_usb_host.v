// SPDX-License-Identifier: GPL-3.0-or-later
// Clean-Room ULPI USB 2.0 High-Speed (480 Mbps) + Full-Speed (12 Mbps) + Low-Speed USB Host Controller (0x2000_0000)
// Interfaces Spartan-6 SoC AHB-Lite bus to an external SMSC USB3300 ULPI PHY @ 60 MHz.

`timescale 1ns / 1ps

module ulpi_usb_host #(
    parameter integer SIM_FAST_CHIRP = 0
) (
    input  wire        clk,         // SoC bus clock (50 MHz on G2)
    input  wire        rst_n,

    // AHB-Lite Slave (0x2000_0000 window)
    input  wire        hsel,
    input  wire [1:0]  htrans,
    input  wire        hwrite,
    input  wire [31:0] haddr,
    input  wire [31:0] hwdata,
    input  wire        hready_in,
    output reg  [31:0] hrdata,
    output wire        hreadyout,
    output wire        hresp,
    output wire        usb_irq,

    // External ULPI PHY Pads (SMSC USB3300 @ 60 MHz)
    input  wire        ulpi_clk,
    input  wire        ulpi_dir,
    input  wire        ulpi_nxt,
    (* IOB = "TRUE" *) output reg         ulpi_stp,
    inout  wire [7:0]  ulpi_data,
    output wire        usb_rst_n
`ifdef VERILATOR
    ,
    input  wire [7:0]  sim_ulpi_data_i,
    output wire [7:0]  sim_ulpi_data_o,
    output wire        sim_ulpi_data_oe
`endif
);

    reg tx_rd_retry = 1'b0;
    assign hreadyout = !tx_rd_retry;
    assign hresp     = 1'b0;

    // -------------------------------------------------------------------------
    // USB CRC-5 (11-bit Tokens/SOF & 19-bit SPLIT) and CRC-16 (Data), LSB-First
    // -------------------------------------------------------------------------
    function [4:0] usb_crc5;
        input [10:0] d;
        reg [4:0] c;
        integer i;
        reg fb;
        begin
            c = 5'h1F;
            for (i = 0; i < 11; i = i + 1) begin
                fb = d[i] ^ c[0];
                c  = {1'b0, c[4:1]} ^ (fb ? 5'b10100 : 5'b00000);
            end
            usb_crc5 = ~c;
        end
    endfunction

    function [4:0] usb_crc5_19;
        input [18:0] d;
        reg [4:0] c;
        integer i;
        reg fb;
        begin
            c = 5'h1F;
            for (i = 0; i < 19; i = i + 1) begin
                fb = d[i] ^ c[0];
                c  = {1'b0, c[4:1]} ^ (fb ? 5'b10100 : 5'b00000);
            end
            usb_crc5_19 = ~c;
        end
    endfunction

    function [15:0] usb_crc16_byte;
        input [15:0] crc_in;
        input [7:0]  b;
        reg [15:0] c;
        integer i;
        reg fb;
        begin
            c = crc_in;
            for (i = 0; i < 8; i = i + 1) begin
                fb = b[i] ^ c[0];
                c  = {1'b0, c[15:1]} ^ (fb ? 16'hA001 : 16'h0000);
            end
            usb_crc16_byte = c;
        end
    endfunction

    // -------------------------------------------------------------------------
    // ULPI Tristate Data Bus
    // -------------------------------------------------------------------------
    (* IOB = "TRUE" *) reg [7:0] ulpi_tx_d = 8'h00;
    reg        ulpi_dir_q = 1'b0;
    wire [7:0] ulpi_rx_d;
    wire       ulpi_tx_en = !ulpi_dir;

`ifdef SIMULATION
`ifdef VERILATOR
    assign ulpi_data        = 8'h00;
    assign sim_ulpi_data_o  = ulpi_tx_d;
    assign sim_ulpi_data_oe = ulpi_tx_en;
    assign ulpi_rx_d        = sim_ulpi_data_i;
`else
    assign ulpi_data = ulpi_tx_en ? ulpi_tx_d : 8'hzz;
    assign ulpi_rx_d = ulpi_data;
`endif
`else
    genvar u;
    generate
        for (u = 0; u < 8; u = u + 1) begin : gen_ulpi_d
            IOBUF #(
                .DRIVE (12),
                .SLEW  ("FAST")
            ) u_ulpi_iob (
                .I  (ulpi_tx_d[u]),
                .O  (ulpi_rx_d[u]),
                .T  (ulpi_dir),
                .IO (ulpi_data[u])
            );
        end
    endgenerate
`endif

    // -------------------------------------------------------------------------
    // SoC-Domain Shared Control & Command Registers (clk domain)
    // -------------------------------------------------------------------------
    reg        ctrl_phy_rst_n    = 1'b0;
    reg        ctrl_sof_en       = 1'b0;
    reg        ctrl_ls_pre       = 1'b0;
    reg        ctrl_hs_mode      = 1'b0;
    reg        ctrl_clr_auto_tog = 1'b0;

    reg [31:0] dbg_trace [0:15];
    reg [4:0]  dbg_wr_idx  = 5'd0;
    reg [5:0]  dbg_prev_st = 6'd0;
    reg        dbg_nxt_q   = 1'b0;
    reg        dbg_stp_q   = 1'b0;
    reg [5:0]  dbg_st_q    = 6'd0;
    reg [7:0]  dbg_tx_q    = 8'd0;
    (* IOB = "FALSE" *) reg [7:0] dbg_rx_q = 8'd0;
    reg [4:0]  dbg_idx_q   = 5'd0;
    reg        dbg_en_q    = 1'b0;
    reg        dbg_clr_q   = 1'b0;
    integer bi;
    initial begin
        for (bi = 0; bi < 16; bi = bi + 1)
            dbg_trace[bi] = 32'd0;
    end

    // Command Request Handshake (clk -> ulpi_clk -> clk)
    reg        cmd_req_tog  = 1'b0;
    reg        cmd_ack_tog  = 1'b0;
    reg        cmd_is_phy   = 1'b0; // 1 = ULPI PHY reg R/W
    reg        cmd_is_chirp = 1'b0; // 1 = Hardware HS Reset/Chirp sequence
    reg        cmd_phy_rd   = 1'b0;
    reg [5:0]  cmd_phy_addr = 6'd0;
    reg [7:0]  cmd_phy_wdat = 8'd0;

    reg [9:0]  cmd_tx_len   = 10'd0;
    reg [3:0]  cmd_ep       = 4'd0;
    reg [6:0]  cmd_dev_addr = 7'd0;
    reg [3:0]  cmd_tok_pid  = 4'd0;
    reg        cmd_data1    = 1'b0;
    reg        cmd_has_data = 1'b0;
    reg        cmd_send_ack = 1'b0;
    reg        cmd_use_split = 1'b0;

    reg [6:0]  cmd_spl_hub  = 7'd0;
    reg        cmd_spl_sc   = 1'b0;
    reg [6:0]  cmd_spl_port = 7'd0;
    reg        cmd_spl_eu   = 1'b0;
    reg        cmd_spl_s    = 1'b0;
    reg [1:0]  cmd_spl_et   = 2'd0;

    // AHB Data Phase & BRAM Interconnect Signals
    reg        dph_act          = 1'b0;
    reg        dph_wr           = 1'b0;
    reg [9:0]  dph_addr         = 10'd0;
    reg [7:0]  tx_rd_stall_addr = 8'd0;

    wire [9:0] ahb_req_waddr   = haddr[11:2];
    wire       ahb_is_tx_req   = (ahb_req_waddr >= 10'h010 && ahb_req_waddr < 10'h020) ||
                                 (ahb_req_waddr >= 10'h100 && ahb_req_waddr < 10'h180);
    wire       ahb_is_rx_req   = (ahb_req_waddr >= 10'h020 && ahb_req_waddr < 10'h030) ||
                                 (ahb_req_waddr >= 10'h200 && ahb_req_waddr < 10'h280);
    wire [7:0] tx_req_idx      = haddr[10] ? {1'b0, haddr[8:2]} : {4'd0, haddr[5:2]};
    wire [7:0] rx_req_idx      = haddr[11] ? {1'b0, haddr[8:2]} : {4'd0, haddr[5:2]};

    wire       dph_is_tx_wr    = dph_act && dph_wr &&
                                 ((dph_addr >= 10'h010 && dph_addr < 10'h020) ||
                                  (dph_addr >= 10'h100 && dph_addr < 10'h180));
    wire [7:0] tx_dph_widx     = dph_addr[8] ? {1'b0, dph_addr[6:0]} : {4'd0, dph_addr[3:0]};
    wire       tx_ahb_rd_now   = hready_in && hsel && htrans[1] && !hwrite && ahb_is_tx_req;
    wire       rx_ahb_rd_now   = hready_in && hsel && htrans[1] && !hwrite && ahb_is_rx_req;

    wire       tx_ram_en_a     = dph_is_tx_wr || tx_ahb_rd_now || tx_rd_retry;
    wire       tx_ram_we_a     = dph_is_tx_wr;
    wire [7:0] tx_ram_addr_a   = dph_is_tx_wr ? tx_dph_widx :
                                 (tx_rd_retry ? tx_rd_stall_addr : tx_req_idx);
    wire [31:0] tx_ram_rdata_a;

    // -------------------------------------------------------------------------
    // Dual-Clock BRAM TX (512B+) and RX (512B+) Buffers
    // -------------------------------------------------------------------------
    reg        tx_ram_en_b = 1'b0;
    reg [7:0]  tx_ram_addr_b = 8'd0;
    wire [31:0] tx_ram_rdata_b;

    dp_bram_256x32_cdc u_tx_ram (
        .clk_a   (clk),
        .en_a    (tx_ram_en_a),
        .we_a    (tx_ram_we_a),
        .addr_a  (tx_ram_addr_a),
        .wdata_a (hwdata),
        .rdata_a (tx_ram_rdata_a),

        .clk_b   (ulpi_clk),
        .en_b    (tx_ram_en_b),
        .addr_b  (tx_ram_addr_b),
        .rdata_b (tx_ram_rdata_b)
    );

    reg        rx_ram_we_a   = 1'b0;
    reg [7:0]  rx_ram_addr_a = 8'd0;
    reg [31:0] rx_ram_wdata_a = 32'd0;
    wire [31:0] rx_ram_rdata_a_unused;
    wire [31:0] rx_ram_rdata_b;

    dp_bram_256x32_cdc u_rx_ram (
        .clk_a   (ulpi_clk),
        .en_a    (rx_ram_we_a),
        .we_a    (rx_ram_we_a),
        .addr_a  (rx_ram_addr_a),
        .wdata_a (rx_ram_wdata_a),
        .rdata_a (rx_ram_rdata_a_unused),

        .clk_b   (clk),
        .en_b    (rx_ahb_rd_now),
        .addr_b  (rx_req_idx),
        .rdata_b (rx_ram_rdata_b)
    );

    // -------------------------------------------------------------------------
    // ULPI Clock Domain FSM (60 MHz)
    // -------------------------------------------------------------------------
    (* ASYNC_REG = "TRUE" *) reg [1:0] req_sync      = 2'd0;
    (* ASYNC_REG = "TRUE" *) reg [1:0] rst_sync_u    = 2'd0;
    (* ASYNC_REG = "TRUE" *) reg [1:0] sof_en_sync   = 2'd0;
    (* ASYNC_REG = "TRUE" *) reg [1:0] ls_pre_sync   = 2'd0;
    (* ASYNC_REG = "TRUE" *) reg [1:0] hs_mode_sync  = 2'd0;
    (* ASYNC_REG = "TRUE" *) reg [1:0] clr_auto_sync = 2'd0;
    reg clr_auto_prev = 1'b0;

    assign usb_rst_n = ctrl_phy_rst_n;

    wire ulpi_async_rst_n = rst_n && ctrl_phy_rst_n;
    always @(posedge ulpi_clk or negedge ulpi_async_rst_n) begin
        if (!ulpi_async_rst_n) begin
            rst_sync_u    <= 2'd0;
            sof_en_sync   <= 2'd0;
            ls_pre_sync   <= 2'd0;
            hs_mode_sync  <= 2'd0;
            clr_auto_sync <= 2'd0;
        end else begin
            rst_sync_u    <= {rst_sync_u[0], 1'b1};
            sof_en_sync   <= {sof_en_sync[0], ctrl_sof_en};
            ls_pre_sync   <= {ls_pre_sync[0], ctrl_ls_pre};
            hs_mode_sync  <= {hs_mode_sync[0], ctrl_hs_mode};
            clr_auto_sync <= {clr_auto_sync[0], ctrl_clr_auto_tog};
        end
    end
    wire ulpi_rst_n = rst_sync_u[1];

    localparam [5:0]
        U_IDLE            = 6'd0,
        U_PHY_CMD         = 6'd1,
        U_PHY_WDAT        = 6'd2,
        U_PHY_RWAIT       = 6'd3,
        U_STP_1           = 6'd4,
        U_PRE_CMD         = 6'd5,
        U_PRE_STP         = 6'd6,
        U_TOK_CMD         = 6'd7,
        U_TOK_B0          = 6'd8,
        U_TOK_B1          = 6'd9,
        U_TOK_STP         = 6'd10,
        U_IPG_GAP         = 6'd11,
        U_DAT_CMD         = 6'd12,
        U_DAT_BYTE        = 6'd13,
        U_DAT_CRC0        = 6'd14,
        U_DAT_CRC1        = 6'd15,
        U_DAT_STP         = 6'd16,
        U_WAIT_RX         = 6'd17,
        U_RX_PKT          = 6'd18,
        U_ACK_GAP         = 6'd19,
        U_ACK_CMD         = 6'd20,
        U_ACK_STP         = 6'd21,
        U_DONE            = 6'd22,
        U_RX_END          = 6'd23,
        U_POST_TX         = 6'd24,
        U_SPL_CMD         = 6'd25,
        U_SPL_B0          = 6'd26,
        U_SPL_B1          = 6'd27,
        U_SPL_B2          = 6'd28,
        U_SPL_STP         = 6'd29,
        U_SPL_GAP         = 6'd30,
        U_CHIRP_WAIT_K    = 6'd31,
        U_CHIRP_WAIT_K_END= 6'd32,
        U_CHIRP_TX_CMD    = 6'd33,
        U_CHIRP_TX_DATA   = 6'd34,
        U_CHIRP_POST_GAP  = 6'd35,
        U_CHIRP_WR_CMD    = 6'd36,
        U_CHIRP_WR_DAT    = 6'd37,
        U_CHIRP_WR_STP    = 6'd38;

    localparam [20:0] CHIRP_WAIT_K_TMO  = (SIM_FAST_CHIRP != 0) ? 21'd2000 : 21'd1200000;
    localparam [20:0] CHIRP_K_END_TMO   = (SIM_FAST_CHIRP != 0) ? 21'd2000 : 21'd600000;
    localparam [11:0] CHIRP_K_QUAL      = (SIM_FAST_CHIRP != 0) ? 12'd8    : 12'd150;
    localparam [15:0] CHIRP_PRE_TX_GAP  = (SIM_FAST_CHIRP != 0) ? 16'd8    : 16'd1200;
    localparam [11:0] CHIRP_KJ_BYTES    = (SIM_FAST_CHIRP != 0) ? 12'd16   : 12'd3000;
    localparam [4:0]  CHIRP_KJ_COUNT    = (SIM_FAST_CHIRP != 0) ? 5'd6     : 5'd20;
    localparam [15:0] CHIRP_POST_GAP    = (SIM_FAST_CHIRP != 0) ? 16'd16   : 16'd9000;

    reg [5:0]  u_state      = U_IDLE;
    reg [5:0]  u_err_state  = 6'd0;
    reg        u_err_cause  = 1'b0;
    reg [15:0] u_cmd_tmo    = 16'd0;
    reg [15:0] sof_cnt      = 16'd0;
    reg [10:0] sof_frame    = 11'd0;
    reg [2:0]  sof_uframe   = 3'd0;
    reg        sof_pend     = 1'b0;
    reg        doing_sof    = 1'b0;
    reg        sof_guard_q  = 1'b0;

    reg        u_hs_auto     = 1'b0;
    reg        u_hs_chirp_ok = 1'b0;
    wire       u_hs_active   = hs_mode_sync[1] || u_hs_auto;
    wire       u_sof_en      = sof_en_sync[1]  || u_hs_auto;
    wire       u_chirp_active = (u_state >= U_CHIRP_WAIT_K && u_state <= U_CHIRP_WR_STP);

    (* IOB = "FALSE" *) reg [7:0] u_rxcmd     = 8'd0;
    (* IOB = "FALSE" *) reg [7:0] u_phy_rdata = 8'd0;
    reg        in_phy_rwait = 1'b0;
    reg [1:0]  u_line_st    = 2'd0;
    reg        u_vbus_vld   = 1'b0;

    reg [9:0]  u_tx_idx    = 10'd0;
    reg [31:0] tx_word_q   = 32'd0;
    reg [15:0] u_tx_crc16  = 16'hFFFF;
    reg [15:0] u_wait_tmo  = 16'd0;
    reg        u_phy_rseen = 1'b0;

    reg [20:0] chirp_tmo      = 21'd0;
    reg [11:0] chirp_k_cnt    = 12'd0;
    reg [11:0] chirp_byte_cnt = 12'd0;
    reg [4:0]  chirp_seg_cnt  = 5'd0;
    reg        chirp_cmd_sent  = 1'b0;
    reg        chirp_byte_last = 1'b0;
    reg        chirp_seg_last  = 1'b0;

    reg [9:0]  u_rx_bytes  = 10'd0;
    reg [3:0]  u_rx_pid    = 4'd0;
    reg        u_rx_got_pid = 1'b0;
    reg        u_rx_ok     = 1'b0;
    reg        u_rx_tmo    = 1'b0;
    reg        u_rx_crc_e  = 1'b0;
    reg [15:0] u_rx_crc16  = 16'hFFFF;
    reg        rx_pipe_vld = 1'b0;
    reg [7:0]  rx_pipe_d   = 8'd0;
    reg [23:0] rx_pack_lo  = 24'd0;

    wire [10:0] tok_crc_in = doing_sof ? sof_frame : {cmd_ep, cmd_dev_addr};
    wire [4:0]  tok_crc5   = usb_crc5(tok_crc_in);
    wire [7:0]  tok_b0     = doing_sof ? sof_frame[7:0] : {cmd_ep[0], cmd_dev_addr};
    wire [7:0]  tok_b1     = doing_sof ? {tok_crc5, sof_frame[10:8]} : {tok_crc5, cmd_ep[3:1]};

    // USB 2.0 Section 8.4.2.2 SPLIT token: {ET[1:0], E/U, S, Port[6:0], SC, HubAddr[6:0]}
    wire [18:0] spl_crc_in = {cmd_spl_et, cmd_spl_eu, cmd_spl_s, cmd_spl_port, cmd_spl_sc, cmd_spl_hub};
    wire [4:0]  spl_crc5   = usb_crc5_19(spl_crc_in);
    wire [7:0]  spl_b0     = {cmd_spl_sc, cmd_spl_hub};
    wire [7:0]  spl_b1     = {cmd_spl_s,  cmd_spl_port};
    wire [7:0]  spl_b2     = {spl_crc5, cmd_spl_et, cmd_spl_eu};

    wire [7:0] tx_cur_b = (u_tx_idx[1:0] == 2'd0) ? tx_word_q[7:0]   :
                          (u_tx_idx[1:0] == 2'd1) ? tx_word_q[15:8]  :
                          (u_tx_idx[1:0] == 2'd2) ? tx_word_q[23:16] :
                                                    tx_word_q[31:24];
    (* KEEP = "TRUE" *) wire       ulpi_bus_idle = !ulpi_dir && !ulpi_dir_q;
    (* KEEP = "TRUE" *) wire       ulpi_tx_adv   = ulpi_bus_idle && ulpi_nxt;
    (* KEEP = "TRUE" *) wire [7:0] tx_cur_b_k    = tx_cur_b;
    wire [15:0] tx_crc_nxt = usb_crc16_byte(u_tx_crc16, tx_cur_b_k);
    wire [15:0] tx_fcs     = ~u_tx_crc16;

    // TX BRAM Port B address & enable: prefetch word 0 during U_IPG_GAP, word idx+1 during TX
    always @(*) begin
        if (u_state == U_IPG_GAP) begin
            tx_ram_en_b   = 1'b1;
            tx_ram_addr_b = 8'd0;
        end else if (u_state == U_DAT_CMD || u_state == U_DAT_BYTE) begin
            tx_ram_en_b   = 1'b1;
            tx_ram_addr_b = u_tx_idx[9:2] + 8'd1;
        end else begin
            tx_ram_en_b   = 1'b0;
            tx_ram_addr_b = 8'd0;
        end
    end

    always @(posedge ulpi_clk or negedge ulpi_rst_n) begin
        if (!ulpi_rst_n) begin
            u_state        <= U_IDLE;
            u_err_state    <= 6'd0;
            u_err_cause    <= 1'b0;
            u_cmd_tmo      <= 16'd0;
            ulpi_stp       <= 1'b0;
            ulpi_tx_d      <= 8'h00;
            ulpi_dir_q     <= 1'b0;
            req_sync       <= 2'd0;
            cmd_ack_tog    <= 1'b0;
            clr_auto_prev  <= 1'b0;
            sof_cnt        <= 16'd0;
            sof_frame      <= 11'd0;
            sof_uframe     <= 3'd0;
            sof_pend       <= 1'b0;
            doing_sof      <= 1'b0;
            sof_guard_q    <= 1'b0;
            u_hs_auto      <= 1'b0;
            u_hs_chirp_ok  <= 1'b0;
            u_rxcmd        <= 8'd0;
            u_phy_rdata    <= 8'd0;
            in_phy_rwait   <= 1'b0;
            u_line_st      <= 2'd0;
            u_vbus_vld     <= 1'b0;
            u_tx_idx       <= 10'd0;
            tx_word_q      <= 32'd0;
            u_tx_crc16     <= 16'hFFFF;
            u_wait_tmo     <= 16'd0;
            u_phy_rseen    <= 1'b0;
            chirp_tmo      <= 21'd0;
            chirp_k_cnt    <= 12'd0;
            chirp_byte_cnt  <= 12'd0;
            chirp_seg_cnt   <= 5'd0;
            chirp_cmd_sent  <= 1'b0;
            chirp_byte_last <= 1'b0;
            chirp_seg_last  <= 1'b0;
            u_rx_bytes     <= 10'd0;
            u_rx_pid       <= 4'd0;
            u_rx_got_pid   <= 1'b0;
            u_rx_ok        <= 1'b0;
            u_rx_tmo       <= 1'b0;
            u_rx_crc_e     <= 1'b0;
            u_rx_crc16     <= 16'hFFFF;
            rx_pipe_vld    <= 1'b0;
            rx_pipe_d      <= 8'd0;
            rx_pack_lo     <= 24'd0;
            rx_ram_we_a    <= 1'b0;
            rx_ram_addr_a  <= 8'd0;
            rx_ram_wdata_a <= 32'd0;
            dbg_wr_idx     <= 5'd0;
            dbg_prev_st    <= 6'd0;
            dbg_nxt_q      <= 1'b0;
            dbg_stp_q      <= 1'b0;
            dbg_st_q       <= 6'd0;
            dbg_tx_q       <= 8'd0;
            dbg_rx_q       <= 8'd0;
            dbg_idx_q      <= 5'd0;
            dbg_en_q       <= 1'b0;
            dbg_clr_q      <= 1'b0;
        end else begin
            req_sync    <= {req_sync[0], cmd_req_tog};
            ulpi_dir_q  <= ulpi_dir;
            ulpi_stp    <= 1'b0;
            rx_pipe_vld <= 1'b0;
            rx_ram_we_a <= 1'b0;

            if (clr_auto_sync[1] != clr_auto_prev) begin
                clr_auto_prev <= clr_auto_sync[1];
                u_hs_auto     <= 1'b0;
            end

            // Pipeline trace inputs by 1 cycle so ULPI IOB pads do not feed dbg_trace directly.
            dbg_nxt_q   <= ulpi_nxt;
            dbg_stp_q   <= 1'b0;
            dbg_st_q    <= u_state;
            dbg_tx_q    <= 8'd0;
            dbg_rx_q    <= ulpi_rx_d;
            dbg_idx_q   <= u_tx_idx[4:0];
            dbg_en_q    <= (u_state != U_IDLE) && !cmd_is_phy && !doing_sof;
            dbg_clr_q   <= (u_state == U_IDLE && ulpi_bus_idle && (req_sync[1] != cmd_ack_tog) && !cmd_is_phy && !sof_guard_q);
            dbg_prev_st <= dbg_st_q;

            if (dbg_clr_q) begin
                dbg_wr_idx <= 5'd0;
            end else if (dbg_en_q && dbg_wr_idx < 5'd16 &&
                         ((dbg_st_q != dbg_prev_st) || ulpi_dir_q || dbg_nxt_q || dbg_stp_q)) begin
                dbg_trace[dbg_wr_idx[3:0]] <= {ulpi_dir_q, dbg_nxt_q, dbg_stp_q, dbg_st_q[4:0],
                                               dbg_tx_q, dbg_rx_q, dbg_st_q[5], 2'd0, dbg_idx_q};
                dbg_wr_idx <= dbg_wr_idx + 5'd1;
            end

            // Pack received bytes into 32-bit words in u_rx_ram
            if (rx_pipe_vld) begin
                if (u_rx_bytes < 10'd516) begin
                    case (u_rx_bytes[1:0])
                        2'd0: rx_pack_lo[7:0]   <= rx_pipe_d;
                        2'd1: rx_pack_lo[15:8]  <= rx_pipe_d;
                        2'd2: rx_pack_lo[23:16] <= rx_pipe_d;
                        2'd3: begin
                            rx_ram_we_a    <= 1'b1;
                            rx_ram_addr_a  <= u_rx_bytes[9:2];
                            rx_ram_wdata_a <= {rx_pipe_d, rx_pack_lo};
                        end
                    endcase
                    u_rx_bytes <= u_rx_bytes + 10'd1;
                end
                u_rx_crc16 <= usb_crc16_byte(u_rx_crc16, rx_pipe_d);
            end

            // Capture ULPI RXCMD whenever PHY owns bus past the 0->1 turnaround cycle
            if (ulpi_dir && ulpi_dir_q && !ulpi_nxt && !in_phy_rwait) begin
                u_rxcmd    <= ulpi_rx_d;
                u_line_st  <= ulpi_rx_d[1:0];
                u_vbus_vld <= (ulpi_rx_d[3:2] >= 2'b10);
            end

            // SOF / uSOF ticker: HS = 125 us (7500 clks), FS = 1 ms (60000 clks)
            if (!u_sof_en) begin
                sof_cnt     <= 16'd0;
                sof_uframe  <= 3'd0;
                sof_pend    <= 1'b0;
                sof_guard_q <= 1'b0;
            end else if (u_hs_active) begin
                if (sof_cnt >= 16'd7499) begin
                    sof_cnt     <= 16'd0;
                    sof_pend    <= 1'b1;
                    sof_guard_q <= 1'b1;
                end else begin
                    sof_cnt     <= sof_cnt + 16'd1;
                    sof_guard_q <= sof_pend || (sof_cnt >= 16'd6400);
                end
            end else begin
                if (sof_cnt >= 16'd59999) begin
                    sof_cnt     <= 16'd0;
                    sof_pend    <= 1'b1;
                    sof_guard_q <= 1'b1;
                end else begin
                    sof_cnt     <= sof_cnt + 16'd1;
                    sof_guard_q <= sof_pend || (sof_cnt >= 16'd49999);
                end
            end

            // Transaction watchdog (paused during U_IDLE, U_DONE, and HW Chirp FSM)
            if (u_state != U_IDLE && u_state != U_DONE && !u_chirp_active && u_cmd_tmo == 16'd0) begin
                u_err_state  <= u_state;
                u_err_cause  <= 1'b0;
                ulpi_tx_d    <= 8'h00;
                ulpi_stp     <= 1'b1;
                in_phy_rwait <= 1'b0;
                u_rx_tmo     <= 1'b1;
                u_cmd_tmo    <= 16'd60000;
                u_state      <= U_DONE;
            end else begin
                if (u_state == U_IDLE || u_chirp_active)
                    u_cmd_tmo <= 16'd60000;
                else
                    u_cmd_tmo <= u_cmd_tmo - 16'd1;

            case (u_state)
                U_IDLE: begin
                    ulpi_tx_d <= 8'h00;
                    doing_sof <= 1'b0;
                    if (ulpi_bus_idle && sof_pend && u_sof_en) begin
                        sof_pend  <= 1'b0;
                        doing_sof <= 1'b1;
                        ulpi_tx_d <= 8'h45; // USB PID SOF (0x5)
                        u_state   <= U_TOK_CMD;
                    end else if (ulpi_bus_idle && (req_sync[1] != cmd_ack_tog) &&
                                 (cmd_is_phy || cmd_is_chirp || !sof_guard_q)) begin
                        u_err_state <= 6'd0;
                        u_err_cause <= 1'b0;
                        u_rx_ok     <= 1'b0;
                        u_rx_tmo    <= 1'b0;
                        u_rx_crc_e  <= 1'b0;
                        u_rx_bytes  <= 10'd0;
                        u_rx_pid    <= 4'd0;
                        if (cmd_is_phy) begin
                            ulpi_tx_d <= {cmd_phy_rd ? 2'b11 : 2'b10, cmd_phy_addr};
                            u_state   <= U_PHY_CMD;
                        end else if (cmd_is_chirp) begin
                            u_hs_chirp_ok <= 1'b0;
                            chirp_k_cnt   <= 12'd0;
                            chirp_tmo     <= CHIRP_WAIT_K_TMO;
                            u_state       <= U_CHIRP_WAIT_K;
                        end else if (u_hs_active && cmd_use_split) begin
                            ulpi_tx_d <= 8'h48; // USB PID SPLIT (0x8)
                            u_state   <= U_SPL_CMD;
                        end else if (!u_hs_active && ls_pre_sync[1]) begin
                            ulpi_tx_d <= 8'h4C; // USB PID PRE (0xC)
                            u_state   <= U_PRE_CMD;
                        end else begin
                            ulpi_tx_d <= {4'b0100, cmd_tok_pid};
                            u_state   <= U_TOK_CMD;
                        end
                    end
                end

                // -------------------------------------------------------------
                // ULPI PHY Register R/W
                // -------------------------------------------------------------
                U_PHY_CMD: begin
                    if (ulpi_tx_adv) begin
                        if (cmd_phy_rd) begin
                            ulpi_tx_d    <= 8'h00;
                            u_wait_tmo   <= 16'd64;
                            u_phy_rseen  <= 1'b0;
                            in_phy_rwait <= 1'b1;
                            u_state      <= U_PHY_RWAIT;
                        end else begin
                            ulpi_tx_d <= cmd_phy_wdat;
                            u_state   <= U_PHY_WDAT;
                        end
                    end
                end

                U_PHY_WDAT: begin
                    if (ulpi_tx_adv) begin
                        ulpi_tx_d <= 8'h00;
                        ulpi_stp  <= 1'b1;
                        u_state   <= U_STP_1;
                    end
                end

                U_PHY_RWAIT: begin
                    if (ulpi_dir && ulpi_dir_q) begin
                        u_phy_rseen <= 1'b1;
                        u_phy_rdata <= ulpi_rx_d;
                    end else if (!ulpi_dir && u_phy_rseen) begin
                        u_rx_ok      <= 1'b1;
                        in_phy_rwait <= 1'b0;
                        u_state      <= U_DONE;
                    end else if (u_wait_tmo == 16'd0) begin
                        u_rx_tmo     <= 1'b1;
                        in_phy_rwait <= 1'b0;
                        u_state      <= U_DONE;
                    end else begin
                        u_wait_tmo <= u_wait_tmo - 16'd1;
                    end
                end

                U_STP_1: begin
                    ulpi_tx_d <= 8'h00;
                    u_rx_ok   <= 1'b1;
                    u_state   <= U_DONE;
                end

                // -------------------------------------------------------------
                // Hardware USB 2.0 High-Speed Reset & Chirp K/J Handshake FSM
                // (Assumes SW wrote FuncCtrl=0x50 before triggering CHIRP_GO)
                // -------------------------------------------------------------
                U_CHIRP_WAIT_K: begin
                    if (u_line_st == 2'b10) begin
                        if (chirp_k_cnt >= CHIRP_K_QUAL) begin
                            chirp_tmo <= CHIRP_K_END_TMO;
                            u_state   <= U_CHIRP_WAIT_K_END;
                        end else begin
                            chirp_k_cnt <= chirp_k_cnt + 12'd1;
                        end
                    end else begin
                        chirp_k_cnt <= 12'd0;
                        if (chirp_tmo == 21'd0) begin
                            u_hs_chirp_ok <= 1'b0;
                            u_rx_tmo      <= 1'b1;
                            u_state       <= U_DONE;
                        end else begin
                            chirp_tmo <= chirp_tmo - 21'd1;
                        end
                    end
                end

                U_CHIRP_WAIT_K_END: begin
                    if (u_line_st == 2'b00) begin
                        u_wait_tmo     <= CHIRP_PRE_TX_GAP;
                        chirp_cmd_sent <= 1'b0;
                        u_state        <= U_CHIRP_TX_CMD;
                    end else if (chirp_tmo == 21'd0) begin
                        u_hs_chirp_ok <= 1'b0;
                        u_rx_tmo      <= 1'b1;
                        u_state       <= U_DONE;
                    end else begin
                        chirp_tmo <= chirp_tmo - 21'd1;
                    end
                end

                U_CHIRP_TX_CMD: begin
                    if (u_wait_tmo != 16'd0) begin
                        u_wait_tmo <= u_wait_tmo - 16'd1;
                        if (u_wait_tmo == 16'd1 && ulpi_bus_idle) begin
                            ulpi_tx_d      <= 8'h40; // ULPI NOPID TX CMD
                            chirp_cmd_sent <= 1'b1;
                        end
                    end else if (!chirp_cmd_sent && ulpi_bus_idle) begin
                        ulpi_tx_d      <= 8'h40;
                        chirp_cmd_sent <= 1'b1;
                    end else if (ulpi_tx_adv) begin
                        ulpi_tx_d       <= 8'h00; // First Chirp-K byte
                        chirp_byte_cnt  <= 12'd1;
                        chirp_seg_cnt   <= 5'd0;
                        chirp_byte_last <= (CHIRP_KJ_BYTES <= 12'd1);
                        chirp_seg_last  <= (CHIRP_KJ_COUNT <= 5'd1);
                        u_state         <= U_CHIRP_TX_DATA;
                    end
                end

                U_CHIRP_TX_DATA: begin
                    if (ulpi_tx_adv) begin
                        if (!chirp_byte_last) begin
                            ulpi_tx_d       <= chirp_seg_cnt[0] ? 8'hFF : 8'h00;
                            chirp_byte_cnt  <= chirp_byte_cnt + 12'd1;
                            chirp_byte_last <= (chirp_byte_cnt + 12'd1 == CHIRP_KJ_BYTES);
                        end else if (!chirp_seg_last) begin
                            chirp_seg_cnt   <= chirp_seg_cnt + 5'd1;
                            chirp_byte_cnt  <= 12'd1;
                            chirp_byte_last <= (CHIRP_KJ_BYTES <= 12'd1);
                            chirp_seg_last  <= ({1'b0, chirp_seg_cnt} + 6'd2 >= {1'b0, CHIRP_KJ_COUNT});
                            ulpi_tx_d       <= chirp_seg_cnt[0] ? 8'h00 : 8'hFF;
                        end else begin
                            ulpi_tx_d  <= 8'h00;
                            ulpi_stp   <= 1'b1;
                            u_wait_tmo <= CHIRP_POST_GAP;
                            u_state    <= U_CHIRP_POST_GAP;
                        end
                    end
                end

                U_CHIRP_POST_GAP: begin
                    ulpi_tx_d <= 8'h00;
                    if (u_wait_tmo != 16'd0) begin
                        u_wait_tmo <= u_wait_tmo - 16'd1;
                    end else if (ulpi_bus_idle) begin
                        ulpi_tx_d <= 8'h84; // Write ULPI FUNC_CTRL (0x04)
                        u_state   <= U_CHIRP_WR_CMD;
                    end
                end

                U_CHIRP_WR_CMD: begin
                    if (ulpi_tx_adv) begin
                        ulpi_tx_d <= 8'h40; // HS Normal Mode (OpMode=00, Term=0, Xcvr=00)
                        u_state   <= U_CHIRP_WR_DAT;
                    end
                end

                U_CHIRP_WR_DAT: begin
                    if (ulpi_tx_adv) begin
                        ulpi_tx_d <= 8'h00;
                        ulpi_stp  <= 1'b1;
                        u_state   <= U_CHIRP_WR_STP;
                    end
                end

                U_CHIRP_WR_STP: begin
                    ulpi_tx_d     <= 8'h00;
                    u_hs_chirp_ok <= 1'b1;
                    u_hs_auto     <= 1'b1;
                    sof_cnt       <= 16'd0;
                    sof_uframe    <= 3'd0;
                    sof_pend      <= 1'b1;
                    u_rx_ok       <= 1'b1;
                    u_state       <= U_DONE;
                end

                // -------------------------------------------------------------
                // USB 2.0 HS Hub Transaction Translator SPLIT Token Sequence
                // -------------------------------------------------------------
                U_SPL_CMD: begin
                    if (ulpi_tx_adv) begin
                        ulpi_tx_d <= spl_b0;
                        u_state   <= U_SPL_B0;
                    end
                end

                U_SPL_B0: begin
                    if (ulpi_tx_adv) begin
                        ulpi_tx_d <= spl_b1;
                        u_state   <= U_SPL_B1;
                    end
                end

                U_SPL_B1: begin
                    if (ulpi_tx_adv) begin
                        ulpi_tx_d <= spl_b2;
                        u_state   <= U_SPL_B2;
                    end
                end

                U_SPL_B2: begin
                    if (ulpi_tx_adv) begin
                        ulpi_tx_d <= 8'h00;
                        ulpi_stp  <= 1'b1;
                        u_state   <= U_SPL_STP;
                    end
                end

                U_SPL_STP: begin
                    ulpi_tx_d  <= 8'h00;
                    u_wait_tmo <= 16'd14;
                    u_state    <= U_SPL_GAP;
                end

                U_SPL_GAP: begin
                    if (u_wait_tmo == 16'd0 && ulpi_bus_idle) begin
                        ulpi_tx_d <= {4'b0100, cmd_tok_pid};
                        u_state   <= U_TOK_CMD;
                    end else if (u_wait_tmo != 16'd0) begin
                        u_wait_tmo <= u_wait_tmo - 16'd1;
                    end
                end

                // -------------------------------------------------------------
                // Low-Speed PRE prefix before FS->LS token
                // -------------------------------------------------------------
                U_PRE_CMD: begin
                    if (ulpi_tx_adv) begin
                        ulpi_tx_d  <= 8'h00;
                        ulpi_stp   <= 1'b1;
                        u_wait_tmo <= 16'd110;
                        u_state    <= U_PRE_STP;
                    end
                end

                U_PRE_STP: begin
                    if (u_wait_tmo == 16'd0 && ulpi_bus_idle) begin
                        ulpi_tx_d <= {4'b0100, cmd_tok_pid};
                        u_state   <= U_TOK_CMD;
                    end else if (u_wait_tmo != 16'd0) begin
                        u_wait_tmo <= u_wait_tmo - 16'd1;
                    end
                end

                // -------------------------------------------------------------
                // Token Packet (SOF / IN / OUT / SETUP / PING)
                // -------------------------------------------------------------
                U_TOK_CMD: begin
                    if (ulpi_tx_adv) begin
                        ulpi_tx_d <= tok_b0;
                        u_state   <= U_TOK_B0;
                    end
                end

                U_TOK_B0: begin
                    if (ulpi_tx_adv) begin
                        ulpi_tx_d <= tok_b1;
                        u_state   <= U_TOK_B1;
                    end
                end

                U_TOK_B1: begin
                    if (ulpi_tx_adv) begin
                        ulpi_tx_d <= 8'h00;
                        ulpi_stp  <= 1'b1;
                        u_state   <= U_TOK_STP;
                    end
                end

                U_TOK_STP: begin
                    ulpi_tx_d <= 8'h00;
                    if (doing_sof) begin
                        if (u_hs_active) begin
                            if (sof_uframe == 3'd7)
                                sof_frame <= sof_frame + 11'd1;
                            sof_uframe <= sof_uframe + 3'd1;
                            u_wait_tmo <= 16'd16;
                        end else begin
                            sof_frame  <= sof_frame + 11'd1;
                            u_wait_tmo <= 16'd190;
                        end
                        u_state <= U_POST_TX;
                    end else if (cmd_has_data && (cmd_tok_pid == 4'h1 || cmd_tok_pid == 4'hD)) begin
                        u_wait_tmo <= u_hs_active ? 16'd14 :
                                      (ls_pre_sync[1] ? 16'd1450 : 16'd190);
                        u_state    <= U_IPG_GAP;
                    end else begin
                        u_rx_got_pid <= 1'b0;
                        u_rx_bytes   <= 10'd0;
                        u_rx_crc16   <= 16'hFFFF;
                        u_wait_tmo   <= u_hs_active ? 16'd600 :
                                      (ls_pre_sync[1] ? 16'd8000 : 16'd4000);
                        u_state      <= U_WAIT_RX;
                    end
                end

                // -------------------------------------------------------------
                // Data TX Phase (up to 512 bytes via BRAM Port B prefetch)
                // -------------------------------------------------------------
                U_IPG_GAP: begin
                    if (u_wait_tmo == 16'd0 && ulpi_bus_idle) begin
                        u_tx_idx   <= 10'd0;
                        tx_word_q  <= tx_ram_rdata_b;
                        u_tx_crc16 <= 16'hFFFF;
                        ulpi_tx_d  <= {4'b0100, cmd_data1 ? 4'hB : 4'h3}; // DATA1 / DATA0
                        u_state    <= U_DAT_CMD;
                    end else if (u_wait_tmo != 16'd0) begin
                        u_wait_tmo <= u_wait_tmo - 16'd1;
                    end
                end

                U_DAT_CMD: begin
                    if (ulpi_tx_adv) begin
                        if (cmd_tx_len == 10'd0) begin
                            ulpi_tx_d <= 8'h00; // Zero-length DATA CRC16 = 0x0000
                            u_state   <= U_DAT_CRC0;
                        end else begin
                            ulpi_tx_d  <= tx_cur_b_k;
                            u_tx_crc16 <= tx_crc_nxt;
                            u_tx_idx   <= 10'd1;
                            u_state    <= U_DAT_BYTE;
                        end
                    end
                end

                U_DAT_BYTE: begin
                    if (ulpi_tx_adv) begin
                        if (u_tx_idx < cmd_tx_len) begin
                            ulpi_tx_d  <= tx_cur_b_k;
                            u_tx_crc16 <= tx_crc_nxt;
                            u_tx_idx   <= u_tx_idx + 10'd1;
                            if (u_tx_idx[1:0] == 2'd3)
                                tx_word_q <= tx_ram_rdata_b;
                        end else begin
                            ulpi_tx_d <= tx_fcs[7:0];
                            u_state   <= U_DAT_CRC0;
                        end
                    end
                end

                U_DAT_CRC0: begin
                    if (ulpi_tx_adv) begin
                        ulpi_tx_d <= (cmd_tx_len == 10'd0) ? 8'h00 : tx_fcs[15:8];
                        u_state   <= U_DAT_CRC1;
                    end
                end

                U_DAT_CRC1: begin
                    if (ulpi_tx_adv) begin
                        ulpi_tx_d <= 8'h00;
                        ulpi_stp  <= 1'b1;
                        u_state   <= U_DAT_STP;
                    end
                end

                U_DAT_STP: begin
                    ulpi_tx_d    <= 8'h00;
                    u_rx_got_pid <= 1'b0;
                    u_rx_bytes   <= 10'd0;
                    u_rx_crc16   <= 16'hFFFF;
                    u_wait_tmo   <= u_hs_active ? 16'd600 :
                                  (ls_pre_sync[1] ? 16'd8000 : 16'd4000);
                    u_state      <= U_WAIT_RX;
                end

                // -------------------------------------------------------------
                // RX Phase (DATA0/1 or ACK/NAK/NYET/STALL) & Host ACK Reply
                // -------------------------------------------------------------
                U_WAIT_RX: begin
                    if (ulpi_dir && ulpi_dir_q && ulpi_nxt) begin
                        u_rx_pid     <= ulpi_rx_d[3:0];
                        u_rx_got_pid <= 1'b1;
                        u_rx_bytes   <= 10'd0;
                        u_rx_crc16   <= 16'hFFFF;
                        rx_pack_lo   <= 24'd0;
                        u_state      <= U_RX_PKT;
                    end else if (u_wait_tmo == 16'd0) begin
                        u_rx_tmo <= 1'b1;
                        u_state  <= U_DONE;
                    end else begin
                        u_wait_tmo <= u_wait_tmo - 16'd1;
                    end
                end

                U_RX_PKT: begin
                    if (!ulpi_dir) begin
                        u_state <= U_RX_END;
                    end else if (ulpi_dir_q && ulpi_nxt) begin
                        rx_pipe_vld <= 1'b1;
                        rx_pipe_d   <= ulpi_rx_d;
                    end
                end

                U_RX_END: begin
                    if (u_rx_pid == 4'h3 || u_rx_pid == 4'hB) begin
                        if (u_rx_bytes[1:0] != 2'd0) begin
                            rx_ram_we_a   <= 1'b1;
                            rx_ram_addr_a <= u_rx_bytes[9:2];
                            case (u_rx_bytes[1:0])
                                2'd1: rx_ram_wdata_a <= {24'd0, rx_pack_lo[7:0]};
                                2'd2: rx_ram_wdata_a <= {16'd0, rx_pack_lo[15:0]};
                                2'd3: rx_ram_wdata_a <= {8'd0,  rx_pack_lo[23:0]};
                                default: rx_ram_wdata_a <= 32'd0;
                            endcase
                        end
                        // DATA0 / DATA1: verify >= 2 CRC16 bytes & residue 0xB001
                        if (u_rx_bytes >= 10'd2 && u_rx_crc16 == 16'hB001) begin
                            u_rx_bytes <= u_rx_bytes - 10'd2;
                            u_rx_ok    <= 1'b1;
                            if (cmd_send_ack) begin
                                u_wait_tmo <= u_hs_active ? 16'd8 :
                                              (ls_pre_sync[1] ? 16'd120 : 16'd15);
                                u_state    <= U_ACK_GAP;
                            end else begin
                                u_state    <= U_DONE;
                            end
                        end else begin
                            u_rx_crc_e <= 1'b1;
                            u_state    <= U_DONE;
                        end
                    end else begin
                        // Handshake packet (ACK=0x2 / NYET=0x6 / NAK=0xA / STALL=0xE)
                        u_rx_ok <= (u_rx_pid == 4'h2 || u_rx_pid == 4'h6 ||
                                    u_rx_pid == 4'hA || u_rx_pid == 4'hE);
                        u_state <= U_DONE;
                    end
                end

                U_ACK_GAP: begin
                    if (ulpi_bus_idle && u_wait_tmo == 16'd0) begin
                        ulpi_tx_d <= 8'h42; // USB PID ACK (0x2)
                        u_state   <= U_ACK_CMD;
                    end else if (u_wait_tmo != 16'd0) begin
                        u_wait_tmo <= u_wait_tmo - 16'd1;
                    end
                end

                U_ACK_CMD: begin
                    if (ulpi_tx_adv) begin
                        ulpi_tx_d <= 8'h00;
                        ulpi_stp  <= 1'b1;
                        u_state   <= U_ACK_STP;
                    end
                end

                U_ACK_STP: begin
                    ulpi_tx_d  <= 8'h00;
                    u_wait_tmo <= u_hs_active ? 16'd16 :
                                  (ls_pre_sync[1] ? 16'd800 : 16'd120);
                    u_state    <= U_POST_TX;
                end

                U_POST_TX: begin
                    ulpi_tx_d <= 8'h00;
                    if (u_wait_tmo == 16'd0 && ulpi_bus_idle) begin
                        if (doing_sof)
                            u_state <= U_IDLE;
                        else
                            u_state <= U_DONE;
                    end else if (u_wait_tmo != 16'd0) begin
                        u_wait_tmo <= u_wait_tmo - 16'd1;
                    end
                end

                U_DONE: begin
                    ulpi_tx_d   <= 8'h00;
                    cmd_ack_tog <= req_sync[1];
                    u_state     <= U_IDLE;
                end

                default: u_state <= U_IDLE;
            endcase
            end
        end
    end

    // -------------------------------------------------------------------------
    // SoC CDC Status Sync & AHB-Lite Slave (clk domain)
    // -------------------------------------------------------------------------
    (* ASYNC_REG = "TRUE" *) reg [1:0] ack_sync = 2'd0;

    wire soc_busy = (cmd_req_tog != ack_sync[1]);
    assign usb_irq = 1'b0;

    wire [9:0] req_tx_len = {hwdata[27:25], hwdata[6:0]};

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            ack_sync          <= 2'd0;
            ctrl_phy_rst_n    <= 1'b0;
            ctrl_sof_en       <= 1'b0;
            ctrl_ls_pre       <= 1'b0;
            ctrl_hs_mode      <= 1'b0;
            ctrl_clr_auto_tog <= 1'b0;
            cmd_req_tog       <= 1'b0;
            cmd_is_phy        <= 1'b0;
            cmd_is_chirp      <= 1'b0;
            cmd_phy_rd        <= 1'b0;
            cmd_phy_addr      <= 6'd0;
            cmd_phy_wdat      <= 8'd0;
            cmd_tx_len        <= 10'd0;
            cmd_ep            <= 4'd0;
            cmd_dev_addr      <= 7'd0;
            cmd_tok_pid       <= 4'd0;
            cmd_data1         <= 1'b0;
            cmd_has_data      <= 1'b0;
            cmd_send_ack      <= 1'b0;
            cmd_use_split     <= 1'b0;
            cmd_spl_hub       <= 7'd0;
            cmd_spl_sc        <= 1'b0;
            cmd_spl_port      <= 7'd0;
            cmd_spl_eu        <= 1'b0;
            cmd_spl_s         <= 1'b0;
            cmd_spl_et        <= 2'd0;
            dph_act           <= 1'b0;
            dph_wr            <= 1'b0;
            dph_addr          <= 10'd0;
            tx_rd_retry       <= 1'b0;
            tx_rd_stall_addr  <= 8'd0;
        end else begin
            ack_sync <= {ack_sync[0], cmd_ack_tog};

            if (tx_rd_retry) begin
                tx_rd_retry <= 1'b0;
            end else if (dph_is_tx_wr && hready_in && hsel && htrans[1] && !hwrite && ahb_is_tx_req) begin
                tx_rd_retry      <= 1'b1;
                tx_rd_stall_addr <= tx_req_idx;
            end

            if (hready_in) begin
                dph_act  <= hsel && htrans[1];
                dph_wr   <= hwrite;
                dph_addr <= haddr[11:2];
            end

            if (dph_act && dph_wr && !tx_rd_retry) begin
                case (dph_addr)
                    10'h001: begin
                        ctrl_phy_rst_n <= hwdata[0];
                        ctrl_sof_en    <= hwdata[2];
                        ctrl_ls_pre    <= hwdata[3];
                        ctrl_hs_mode   <= hwdata[4];
                        if (!hwdata[0]) begin
                            cmd_req_tog       <= 1'b0;
                            ack_sync          <= 2'd0;
                            cmd_is_chirp      <= 1'b0;
                            ctrl_clr_auto_tog <= ~ctrl_clr_auto_tog;
                        end else if (hwdata[5] && !soc_busy) begin
                            cmd_is_phy   <= 1'b0;
                            cmd_is_chirp <= 1'b1;
                            cmd_req_tog  <= ~cmd_req_tog;
                        end else if (!hwdata[4] && !hwdata[5]) begin
                            ctrl_clr_auto_tog <= ~ctrl_clr_auto_tog;
                        end
                    end
                    10'h003: if (!soc_busy) begin
                        cmd_is_phy   <= 1'b1;
                        cmd_is_chirp <= 1'b0;
                        cmd_phy_wdat <= hwdata[7:0];
                        cmd_phy_addr <= hwdata[13:8];
                        cmd_phy_rd   <= hwdata[14];
                        cmd_req_tog  <= ~cmd_req_tog;
                    end
                    10'h004: if (!soc_busy) begin
                        cmd_is_phy    <= 1'b0;
                        cmd_is_chirp  <= 1'b0;
                        cmd_tx_len    <= (req_tx_len > 10'd512) ? 10'd512 : req_tx_len;
                        cmd_ep        <= hwdata[10:7];
                        cmd_dev_addr  <= hwdata[17:11];
                        cmd_tok_pid   <= hwdata[21:18];
                        cmd_data1     <= hwdata[22];
                        cmd_has_data  <= hwdata[23];
                        cmd_send_ack  <= hwdata[24];
                        cmd_use_split <= hwdata[28];
                        cmd_req_tog   <= ~cmd_req_tog;
                    end
                    10'h005: begin
                        cmd_spl_hub  <= hwdata[6:0];
                        cmd_spl_sc   <= hwdata[7];
                        cmd_spl_port <= hwdata[14:8];
                        cmd_spl_eu   <= hwdata[15];
                        cmd_spl_s    <= hwdata[16];
                        cmd_spl_et   <= hwdata[18:17];
                    end
                    default: ;
                endcase
            end
        end
    end

    wire [31:0] dbg_word_sel = dbg_trace[dph_addr[3:0]];
    always @(*) begin
        if ((dph_addr >= 10'h020 && dph_addr < 10'h030) ||
            (dph_addr >= 10'h200 && dph_addr < 10'h280)) begin
            hrdata = rx_ram_rdata_b;
        end else if ((dph_addr >= 10'h010 && dph_addr < 10'h020) ||
                     (dph_addr >= 10'h100 && dph_addr < 10'h180)) begin
            hrdata = tx_ram_rdata_a;
        end else if (dph_addr >= 10'h030 && dph_addr < 10'h040) begin
            hrdata = dbg_word_sel;
        end else begin
            case (dph_addr)
                10'h000: hrdata = 32'h554C_5049; // "ULPI"
                10'h001: hrdata = {26'd0, u_chirp_active, ctrl_hs_mode, ctrl_ls_pre,
                                   ctrl_sof_en, 1'b0, ctrl_phy_rst_n};
                10'h002: hrdata = {2'd0, sof_frame, u_rx_bytes[6:0], u_rx_pid, u_hs_chirp_ok,
                                   u_rx_crc_e, u_rx_tmo, u_rx_ok, u_vbus_vld, u_line_st, soc_busy};
                10'h003: hrdata = {u_err_state[4:0], u_state[4:0], u_err_cause, ulpi_dir, u_tx_idx[3:0],
                                   u_rxcmd, u_phy_rdata};
                10'h005: hrdata = {13'd0, cmd_spl_et, cmd_spl_s, cmd_spl_eu,
                                   cmd_spl_port, cmd_spl_sc, cmd_spl_hub};
                10'h006: hrdata = {5'd0, sof_frame, u_chirp_active, u_hs_active,
                                   u_hs_chirp_ok, sof_uframe, u_rx_bytes};
                default: hrdata = 32'd0;
            endcase
        end
    end

endmodule
