// SPDX-License-Identifier: GPL-3.0-or-later
// Behavioral SMSC USB3300 ULPI PHY + USB2514 HS Hub + Port 1 HS Mass Storage (NYET/PING) + Port 2 LS Boot Keyboard (SPLIT)

`timescale 1ns / 1ps

module ulpi_hs_hub_model (
    input  wire       ulpi_clk,
    input  wire       rst_n,      // USB3300 RESET_N (from ulpi_usb_host usb_rst_n)
    output reg        ulpi_dir = 1'b0,
    output reg        ulpi_nxt = 1'b0,
    input  wire       ulpi_stp,
    input  wire [7:0] ulpi_data_i,
    output reg  [7:0] ulpi_data_o = 8'h00
);

    function [15:0] calc_crc16_byte;
        input [15:0] c_in;
        input [7:0]  b;
        reg [15:0] c;
        integer i;
        reg fb;
        begin
            c = c_in;
            for (i = 0; i < 8; i = i + 1) begin
                fb = b[i] ^ c[0];
                c  = {1'b0, c[15:1]} ^ (fb ? 16'hA001 : 16'h0000);
            end
            calc_crc16_byte = c;
        end
    endfunction

    localparam [1:0] DEV_HUB = 2'd0, DEV_MSC = 2'd1, DEV_KBD = 2'd2;

    localparam [3:0]
        M_IDLE        = 4'd0,
        M_PHY_RD_TURN = 4'd1,
        M_PHY_RD_DAT  = 4'd2,
        M_PHY_WR_DAT  = 4'd3,
        M_PHY_WR_STP  = 4'd4,
        M_TX_SKIP1    = 4'd5,
        M_TX_CAP      = 4'd6,
        M_RXCMD_0     = 4'd7,
        M_RXCMD_1     = 4'd8,
        M_REP_GAP     = 4'd9,
        M_REP_TURN    = 4'd10,
        M_REP_PID     = 4'd11,
        M_REP_DAT     = 4'd12,
        M_REP_CRC0    = 4'd13,
        M_REP_CRC1    = 4'd14,
        M_REP_END     = 4'd15;

    reg [3:0] m_state = M_IDLE;

    reg [7:0] phy_regs [0:63];
    reg [7:0] disk_mem [0:65535]; // 128 sectors x 512 bytes
    reg [7:0] pkt_buf  [0:520];
    reg [7:0] ep0_buf  [0:255];

    reg [5:0]  paddr = 6'd0;
    reg [9:0]  pkt_cnt = 10'd0;
    reg [3:0]  tx_pid = 4'd0;

    // Pending RXCMD queue (attach J-state, device Chirp-K start/end)
    reg        need_attach_rxcmd = 1'b0;
    reg [1:0]  chirp_seq_phase   = 2'd0; // 0=none, 1=wait->K, 2=hold->SE0
    reg [7:0]  chirp_timer       = 8'd0;
    reg [7:0]  pending_rxcmd     = 8'h00;

    // Device & transaction state
    reg [6:0]  hub_addr = 7'd0;
    reg [6:0]  msc_addr = 7'd0;
    reg [6:0]  kbd_addr = 7'd0;
    reg [1:0]  pending_addr_dev = 2'd0;
    reg [6:0]  pending_addr_val = 7'd0;
    reg        pending_addr_arm = 1'b0;

    reg        port_rst_chg [1:2];
    reg        spl_active = 1'b0;
    reg        spl_sc     = 1'b0;
    reg        cs_toggle  = 1'b0;

    reg [3:0]  cur_tok_pid = 4'd0;
    reg [6:0]  cur_addr    = 7'd0;
    reg [3:0]  cur_ep      = 4'd0;

    reg [8:0]  ep0_len = 9'd0;
    reg [8:0]  ep0_off = 9'd0;
    reg        ep0_dt  = 1'b1;

    // MSC BOT state
    reg [31:0] cbw_tag      = 32'd0;
    reg [7:0]  msc_op       = 8'd0;
    reg [31:0] msc_lba      = 32'd0;
    reg [15:0] bulk_in_rem  = 16'd0;
    reg [15:0] bulk_in_off  = 16'd0;
    reg [15:0] bulk_out_rem = 16'd0;
    reg [15:0] bulk_out_off = 16'd0;
    reg        csw_pending  = 1'b0;
    reg        msc_dt_in    = 1'b0;
    reg        ping_nak_next = 1'b0;

    // Reply generator state
    reg [3:0]  rep_pid      = 4'd0;
    reg [9:0]  rep_len      = 10'd0;
    reg [9:0]  rep_idx      = 10'd0;
    reg [1:0]  rep_src      = 2'd0; // 0=ep0_buf, 1=msc_inq, 2=msc_cap, 3=disk_mem, 4=csw (use 3-bit!)
    reg [2:0]  rep_src3     = 3'd0;
    reg [15:0] rep_crc      = 16'hFFFF;
    reg [3:0]  rep_gap      = 4'd0;
    reg [9:0]  rep_base_off = 10'd0;
    reg        rep_is_msc_data = 1'b0;

    wire [1:0] target_dev = (cur_addr != 7'd0) ?
        ((cur_addr == hub_addr) ? DEV_HUB :
         (cur_addr == msc_addr) ? DEV_MSC : DEV_KBD) :
        ((hub_addr == 7'd0) ? DEV_HUB :
         (msc_addr == 7'd0) ? DEV_MSC : DEV_KBD);

    function [7:0] get_reply_byte;
        input [2:0]  src;
        input [9:0]  idx;
        input [9:0]  base_off;
        input [31:0] lba;
        input [31:0] tag;
        reg [15:0] d_off;
        begin
            case (src)
                3'd0: get_reply_byte = ep0_buf[base_off + idx];
                3'd1: begin // SCSI INQUIRY (36 bytes): "PanoBSD " + "HS USB Disk     "
                    case (idx)
                        10'd0:  get_reply_byte = 8'h00;
                        10'd1:  get_reply_byte = 8'h80;
                        10'd2:  get_reply_byte = 8'h04;
                        10'd3:  get_reply_byte = 8'h02;
                        10'd4:  get_reply_byte = 8'd31;
                        10'd8:  get_reply_byte = "P";
                        10'd9:  get_reply_byte = "a";
                        10'd10: get_reply_byte = "n";
                        10'd11: get_reply_byte = "o";
                        10'd12: get_reply_byte = "B";
                        10'd13: get_reply_byte = "S";
                        10'd14: get_reply_byte = "D";
                        10'd15: get_reply_byte = " ";
                        10'd16: get_reply_byte = "H";
                        10'd17: get_reply_byte = "S";
                        10'd18: get_reply_byte = " ";
                        10'd19: get_reply_byte = "U";
                        10'd20: get_reply_byte = "S";
                        10'd21: get_reply_byte = "B";
                        10'd22: get_reply_byte = " ";
                        10'd23: get_reply_byte = "D";
                        10'd24: get_reply_byte = "i";
                        10'd25: get_reply_byte = "s";
                        10'd26: get_reply_byte = "k";
                        default: get_reply_byte = (idx >= 10'd27) ? 8'h20 : 8'h00;
                    endcase
                end
                3'd2: begin // SCSI READ CAPACITY(10): last_lba=127, blk_sz=512
                    case (idx)
                        10'd0: get_reply_byte = 8'h00;
                        10'd1: get_reply_byte = 8'h00;
                        10'd2: get_reply_byte = 8'h00;
                        10'd3: get_reply_byte = 8'd127;
                        10'd4: get_reply_byte = 8'h00;
                        10'd5: get_reply_byte = 8'h00;
                        10'd6: get_reply_byte = 8'h02;
                        10'd7: get_reply_byte = 8'h00;
                        default: get_reply_byte = 8'h00;
                    endcase
                end
                3'd3: begin // disk_mem
                    d_off = (lba[6:0] * 16'd512) + bulk_in_off + {6'd0, idx};
                    get_reply_byte = disk_mem[d_off];
                end
                3'd4: begin // BOT CSW (13 bytes)
                    case (idx)
                        10'd0: get_reply_byte = 8'h55; // 'U'
                        10'd1: get_reply_byte = 8'h53; // 'S'
                        10'd2: get_reply_byte = 8'h42; // 'B'
                        10'd3: get_reply_byte = 8'h53; // 'S'
                        10'd4: get_reply_byte = tag[7:0];
                        10'd5: get_reply_byte = tag[15:8];
                        10'd6: get_reply_byte = tag[23:16];
                        10'd7: get_reply_byte = tag[31:24];
                        default: get_reply_byte = 8'h00;
                    endcase
                end
                default: get_reply_byte = 8'h00;
            endcase
        end
    endfunction

    task setup_ep0_descriptor;
        input [1:0]  tdev;
        input [7:0]  bmReq;
        input [7:0]  bReq;
        input [15:0] wVal;
        input [15:0] wIdx;
        input [15:0] wLen;
        integer j;
        begin
            for (j = 0; j < 64; j = j + 1) ep0_buf[j] <= 8'h00;
            ep0_off <= 9'd0;
            ep0_dt  <= 1'b1;

            if (bReq == 8'h05) begin
                // SET_ADDRESS
                ep0_len          <= 9'd0;
                pending_addr_dev <= tdev;
                pending_addr_val <= wVal[6:0];
                pending_addr_arm <= 1'b1;
            end else if (bmReq == 8'h80 && bReq == 8'h06 && wVal[15:8] == 8'h01) begin
                // GET_DESCRIPTOR Device (18 bytes)
                ep0_buf[0] <= 8'd18; ep0_buf[1] <= 8'd1; ep0_buf[2] <= 8'h00; ep0_buf[3] <= 8'h02;
                ep0_buf[4] <= (tdev == DEV_HUB) ? 8'h09 : 8'h00;
                ep0_buf[5] <= 8'h00;
                ep0_buf[6] <= (tdev == DEV_HUB) ? 8'h01 : 8'h00; // Single TT hub
                ep0_buf[7] <= (tdev == DEV_KBD) ? 8'd8 : 8'd64;
                if (tdev == DEV_HUB) begin
                    ep0_buf[8] <= 8'h24; ep0_buf[9] <= 8'h04; ep0_buf[10] <= 8'h14; ep0_buf[11] <= 8'h25;
                end else if (tdev == DEV_MSC) begin
                    ep0_buf[8] <= 8'h34; ep0_buf[9] <= 8'h12; ep0_buf[10] <= 8'h78; ep0_buf[11] <= 8'h56;
                end else begin
                    ep0_buf[8] <= 8'hAD; ep0_buf[9] <= 8'hDE; ep0_buf[10] <= 8'h01; ep0_buf[11] <= 8'h00;
                end
                ep0_buf[17] <= 8'd1;
                ep0_len <= (wLen < 16'd18) ? wLen[8:0] : 9'd18;
            end else if (bmReq == 8'h80 && bReq == 8'h06 && wVal[15:8] == 8'h02) begin
                // GET_DESCRIPTOR Configuration
                if (tdev == DEV_HUB) begin
                    ep0_buf[0] <= 8'd9; ep0_buf[1] <= 8'd2; ep0_buf[2] <= 8'd25; ep0_buf[3] <= 8'd0;
                    ep0_buf[4] <= 8'd1; ep0_buf[5] <= 8'd1; ep0_buf[7] <= 8'hE0; ep0_buf[8] <= 8'd1;
                    ep0_buf[9]  <= 8'd9; ep0_buf[10] <= 8'd4; ep0_buf[13] <= 8'd1; ep0_buf[14] <= 8'h09;
                    ep0_buf[18] <= 8'd7; ep0_buf[19] <= 8'd5; ep0_buf[20] <= 8'h81; ep0_buf[21] <= 8'h03;
                    ep0_buf[22] <= 8'd1; ep0_buf[24] <= 8'd12;
                    ep0_len <= (wLen < 16'd25) ? wLen[8:0] : 9'd25;
                end else if (tdev == DEV_MSC) begin
                    ep0_buf[0] <= 8'd9; ep0_buf[1] <= 8'd2; ep0_buf[2] <= 8'd32; ep0_buf[3] <= 8'd0;
                    ep0_buf[4] <= 8'd1; ep0_buf[5] <= 8'd1; ep0_buf[7] <= 8'h80; ep0_buf[8] <= 8'd50;
                    ep0_buf[9]  <= 8'd9; ep0_buf[10] <= 8'd4; ep0_buf[13] <= 8'd2;
                    ep0_buf[14] <= 8'h08; ep0_buf[15] <= 8'h06; ep0_buf[16] <= 8'h50; // SCSI BOT
                    // Bulk IN 0x81 wMaxPacketSize = 512 (0x0200)
                    ep0_buf[18] <= 8'd7; ep0_buf[19] <= 8'd5; ep0_buf[20] <= 8'h81; ep0_buf[21] <= 8'h02;
                    ep0_buf[22] <= 8'h00; ep0_buf[23] <= 8'h02;
                    // Bulk OUT 0x02 wMaxPacketSize = 512 (0x0200)
                    ep0_buf[25] <= 8'd7; ep0_buf[26] <= 8'd5; ep0_buf[27] <= 8'h02; ep0_buf[28] <= 8'h02;
                    ep0_buf[29] <= 8'h00; ep0_buf[30] <= 8'h02;
                    ep0_len <= (wLen < 16'd32) ? wLen[8:0] : 9'd32;
                end else begin
                    // Port 2 Boot Keyboard (proto=1, HID rdesc_len=0 -> Boot protocol)
                    ep0_buf[0] <= 8'd9; ep0_buf[1] <= 8'd2; ep0_buf[2] <= 8'd34; ep0_buf[3] <= 8'd0;
                    ep0_buf[4] <= 8'd1; ep0_buf[5] <= 8'd1; ep0_buf[7] <= 8'hA0; ep0_buf[8] <= 8'd25;
                    ep0_buf[9]  <= 8'd9; ep0_buf[10] <= 8'd4; ep0_buf[13] <= 8'd1;
                    ep0_buf[14] <= 8'h03; ep0_buf[15] <= 8'h01; ep0_buf[16] <= 8'h01;
                    ep0_buf[18] <= 8'd9; ep0_buf[19] <= 8'h21; ep0_buf[20] <= 8'h10; ep0_buf[21] <= 8'h01;
                    ep0_buf[23] <= 8'd1; ep0_buf[24] <= 8'h22; ep0_buf[25] <= 8'd0;  ep0_buf[26] <= 8'd0;
                    ep0_buf[27] <= 8'd7; ep0_buf[28] <= 8'd5;  ep0_buf[29] <= 8'h81; ep0_buf[30] <= 8'h03;
                    ep0_buf[31] <= 8'd8; ep0_buf[32] <= 8'd0;  ep0_buf[33] <= 8'd10;
                    ep0_len <= (wLen < 16'd34) ? wLen[8:0] : 9'd34;
                end
            end else if (tdev == DEV_HUB && bmReq == 8'hA0 && bReq == 8'h06) begin
                // GET_HUB_DESCRIPTOR (0x29): 2 ports
                ep0_buf[0] <= 8'd9; ep0_buf[1] <= 8'h29; ep0_buf[2] <= 8'd2;
                ep0_buf[5] <= 8'd5;
                ep0_len <= (wLen < 16'd9) ? wLen[8:0] : 9'd9;
            end else if (tdev == DEV_HUB && bmReq == 8'h23 && bReq == 8'h03 && wVal == 16'd4) begin
                // SET_PORT_FEATURE(PORT_RESET)
                if (wIdx == 16'd1 || wIdx == 16'd2)
                    port_rst_chg[wIdx[1:0]] <= 1'b1;
                ep0_len <= 9'd0;
            end else if (tdev == DEV_HUB && bmReq == 8'h23 && bReq == 8'h01 && wVal == 16'd20) begin
                // CLEAR_PORT_FEATURE(C_PORT_RESET)
                if (wIdx == 16'd1 || wIdx == 16'd2)
                    port_rst_chg[wIdx[1:0]] <= 1'b0;
                ep0_len <= 9'd0;
            end else if (tdev == DEV_HUB && bmReq == 8'hA3 && bReq == 8'h00) begin
                // GET_PORT_STATUS: Port 1 = HS (0x0503), Port 2 = LS (0x0303)
                if (wIdx == 16'd1) begin
                    ep0_buf[0] <= 8'h03; ep0_buf[1] <= 8'h05;
                    ep0_buf[2] <= port_rst_chg[1] ? 8'h10 : 8'h00; ep0_buf[3] <= 8'h00;
                end else if (wIdx == 16'd2) begin
                    ep0_buf[0] <= 8'h03; ep0_buf[1] <= 8'h03;
                    ep0_buf[2] <= port_rst_chg[2] ? 8'h10 : 8'h00; ep0_buf[3] <= 8'h00;
                end
                ep0_len <= 9'd4;
            end else if (tdev == DEV_MSC && bmReq == 8'hA1 && bReq == 8'hFE) begin
                // BOT GET_MAX_LUN = 0
                ep0_buf[0] <= 8'h00;
                ep0_len <= 9'd1;
            end else begin
                ep0_len <= 9'd0;
            end
        end
    endtask

    integer init_i;
    initial begin
        for (init_i = 0; init_i < 64; init_i = init_i + 1) phy_regs[init_i] = 8'h00;
        phy_regs[6'h00] = 8'h24; // SMSC VID
        phy_regs[6'h01] = 8'h04;
        phy_regs[6'h04] = 8'h41;
        phy_regs[6'h0A] = 8'h06;
        for (init_i = 0; init_i < 65536; init_i = init_i + 1) disk_mem[init_i] = 8'h00;
    end

    integer wr_i;
    reg [9:0]  dlen;
    reg [8:0]  ep0_mps;
    reg [8:0]  ep0_rem;
    reg [9:0]  ep0_take;
    reg [15:0] chunk16;
    reg        was_ss, was_cs;

    always @(posedge ulpi_clk) begin
        if (!rst_n) begin
            ulpi_dir          <= 1'b0;
            ulpi_nxt          <= 1'b0;
            ulpi_data_o       <= 8'h00;
            m_state           <= M_IDLE;
            need_attach_rxcmd <= 1'b1;
            chirp_seq_phase   <= 2'd0;
            chirp_timer       <= 8'd0;
            hub_addr          <= 7'd0;
            msc_addr          <= 7'd0;
            kbd_addr          <= 7'd0;
            pending_addr_arm  <= 1'b0;
            spl_active        <= 1'b0;
            spl_sc            <= 1'b0;
            port_rst_chg[1]   <= 1'b0;
            port_rst_chg[2]   <= 1'b0;
            cs_toggle         <= 1'b0;
            bulk_in_rem       <= 16'd0;
            bulk_in_off       <= 16'd0;
            bulk_out_rem      <= 16'd0;
            bulk_out_off      <= 16'd0;
            csw_pending       <= 1'b0;
            msc_dt_in         <= 1'b0;
            ping_nak_next     <= 1'b0;
            rep_is_msc_data   <= 1'b0;
        end else begin
            case (m_state)
                M_IDLE: begin
                    ulpi_dir    <= 1'b0;
                    ulpi_nxt    <= 1'b0;
                    ulpi_data_o <= 8'h00;

                    if (chirp_seq_phase == 2'd1) begin
                        if (chirp_timer != 8'd0) begin
                            chirp_timer <= chirp_timer - 8'd1;
                        end else begin
                            pending_rxcmd   <= 8'h0E; // VBUS=11, LineState=2'b10 (Chirp-K)
                            chirp_seq_phase <= 2'd2;
                            chirp_timer     <= 8'd24;
                            m_state         <= M_RXCMD_0;
                        end
                    end else if (chirp_seq_phase == 2'd2 && chirp_timer == 8'd0) begin
                        pending_rxcmd   <= 8'h0C; // VBUS=11, LineState=2'b00 (SE0 end of Chirp-K)
                        chirp_seq_phase <= 2'd0;
                        m_state         <= M_RXCMD_0;
                    end else begin
                        if (chirp_seq_phase == 2'd2)
                            chirp_timer <= chirp_timer - 8'd1;

                        if (need_attach_rxcmd) begin
                            need_attach_rxcmd <= 1'b0;
                            pending_rxcmd     <= 8'h0D; // VBUS=11, LineState=2'b01 (Hub J-state attached)
                            m_state           <= M_RXCMD_0;
                        end else if (!ulpi_stp && ulpi_data_i[7:6] != 2'b00) begin
                            paddr   <= ulpi_data_i[5:0];
                            tx_pid  <= ulpi_data_i[3:0];
                            ulpi_nxt <= 1'b1;
                            if (ulpi_data_i[7:6] == 2'b11) begin
                                m_state <= M_PHY_RD_TURN;
                            end else if (ulpi_data_i[7:6] == 2'b10) begin
                                m_state <= M_PHY_WR_DAT;
                            end else begin
                                pkt_buf[0] <= ulpi_data_i;
                                pkt_cnt    <= 10'd1;
                                m_state    <= M_TX_SKIP1;
                            end
                        end
                    end
                end

                M_RXCMD_0: begin
                    ulpi_dir    <= 1'b1;
                    ulpi_nxt    <= 1'b0;
                    ulpi_data_o <= pending_rxcmd;
                    m_state     <= M_RXCMD_1;
                end

                M_RXCMD_1: begin
                    ulpi_dir    <= 1'b1;
                    ulpi_nxt    <= 1'b0;
                    ulpi_data_o <= pending_rxcmd;
                    m_state     <= M_IDLE;
                end

                M_PHY_RD_TURN: begin
                    ulpi_nxt    <= 1'b0;
                    ulpi_dir    <= 1'b1;
                    ulpi_data_o <= phy_regs[paddr];
                    m_state     <= M_PHY_RD_DAT;
                end

                M_PHY_RD_DAT: begin
                    ulpi_dir    <= 1'b1;
                    ulpi_data_o <= phy_regs[paddr];
                    m_state     <= M_IDLE;
                end

                M_PHY_WR_DAT: begin
                    // Cycle where host just observed nxt=1 and drives wdata on next clock
                    m_state <= M_PHY_WR_STP;
                end

                M_PHY_WR_STP: begin
                    if (!ulpi_stp) begin
                        phy_regs[paddr] <= ulpi_data_i;
                        if (paddr == 6'h04 && ulpi_data_i == 8'h50) begin
                            chirp_seq_phase <= 2'd1;
                            chirp_timer     <= 8'd20;
                        end
                    end else begin
                        ulpi_nxt <= 1'b0;
                        m_state  <= M_IDLE;
                    end
                end

                M_TX_SKIP1: begin
                    m_state <= M_TX_CAP;
                end

                M_TX_CAP: begin
                    if (ulpi_stp) begin
                        ulpi_nxt <= 1'b0;
                        // Dispatch completed host packet
                        if (tx_pid == 4'h0 || tx_pid == 4'h5) begin
                            m_state <= M_IDLE; // NOPID chirp / SOF
                        end else if (tx_pid == 4'h2) begin
                            // Host ACK for previous IN packet
                            if (pending_addr_arm) begin
                                pending_addr_arm <= 1'b0;
                                if (pending_addr_dev == DEV_HUB) hub_addr <= pending_addr_val;
                                else if (pending_addr_dev == DEV_MSC) msc_addr <= pending_addr_val;
                                else kbd_addr <= pending_addr_val;
                            end
                            if (rep_is_msc_data) begin
                                rep_is_msc_data <= 1'b0;
                                if (bulk_in_rem > rep_len) begin
                                    bulk_in_rem <= bulk_in_rem - {6'd0, rep_len};
                                    bulk_in_off <= bulk_in_off + {6'd0, rep_len};
                                end else begin
                                    bulk_in_rem <= 16'd0;
                                end
                            end
                            m_state <= M_IDLE;
                        end else if (tx_pid == 4'h8) begin
                            // SPLIT token captured
                            spl_active <= 1'b1;
                            spl_sc     <= pkt_buf[1][7];
                            m_state    <= M_IDLE;
                        end else if (tx_pid == 4'hD || tx_pid == 4'h1) begin
                            // SETUP or OUT token
                            cur_tok_pid <= tx_pid;
                            cur_addr    <= pkt_buf[1][6:0];
                            cur_ep      <= {pkt_buf[2][2:0], pkt_buf[1][7]};
                            if (spl_active && spl_sc) begin
                                // CSPLIT SETUP / CSPLIT OUT (no DATA phase)
                                spl_active <= 1'b0;
                                if (!cs_toggle) begin
                                    cs_toggle <= 1'b1;
                                    rep_pid   <= 4'h6; // NYET
                                end else begin
                                    cs_toggle <= 1'b0;
                                    rep_pid   <= 4'h2; // ACK
                                    if (pending_addr_arm) begin
                                        pending_addr_arm <= 1'b0;
                                        if (pending_addr_dev == DEV_HUB) hub_addr <= pending_addr_val;
                                        else if (pending_addr_dev == DEV_MSC) msc_addr <= pending_addr_val;
                                        else kbd_addr <= pending_addr_val;
                                    end
                                end
                                rep_len         <= 10'd0;
                                rep_is_msc_data <= 1'b0;
                                rep_gap         <= 4'd3;
                                m_state         <= M_REP_GAP;
                            end else begin
                                m_state <= M_IDLE; // Wait for DATA0/1
                            end
                        end else if (tx_pid == 4'h4) begin
                            // PING
                            spl_active <= 1'b0;
                            if (ping_nak_next) begin
                                ping_nak_next <= 1'b0;
                                rep_pid       <= 4'hA; // NAK once
                            end else begin
                                rep_pid <= 4'h2; // ACK
                            end
                            rep_len         <= 10'd0;
                            rep_is_msc_data <= 1'b0;
                            rep_gap         <= 4'd3;
                            m_state         <= M_REP_GAP;
                        end else if (tx_pid == 4'h9) begin
                            // IN token
                            was_ss = spl_active && !spl_sc;
                            was_cs = spl_active && spl_sc;
                            spl_active <= 1'b0;
                            cur_tok_pid <= 4'h9;
                            cur_addr    <= pkt_buf[1][6:0];
                            cur_ep      <= {pkt_buf[2][2:0], pkt_buf[1][7]};
                            rep_is_msc_data <= 1'b0;

                            if (was_ss) begin
                                rep_pid <= 4'h2; // ACK SSPLIT IN
                                rep_len <= 10'd0;
                            end else if (was_cs && !cs_toggle) begin
                                cs_toggle <= 1'b1;
                                rep_pid   <= 4'h6; // NYET on first CSPLIT
                                rep_len   <= 10'd0;
                            end else begin
                                if (was_cs)
                                    cs_toggle <= 1'b0;
                                if ({pkt_buf[2][2:0], pkt_buf[1][7]} == 4'd0) begin
                                    // Control EP0 IN (data or ZLP status)
                                    ep0_mps = (target_dev == DEV_KBD) ? 9'd8 : 9'd64;
                                    ep0_rem = (ep0_len > ep0_off) ? (ep0_len - ep0_off) : 9'd0;
                                    ep0_take = (ep0_rem > ep0_mps) ? ep0_mps : ep0_rem;
                                    rep_pid      <= ep0_dt ? 4'hB : 4'h3;
                                    ep0_dt       <= ~ep0_dt;
                                    rep_len      <= {1'b0, ep0_take};
                                    rep_src3     <= 3'd0;
                                    rep_base_off <= {1'b0, ep0_off};
                                    ep0_off      <= ep0_off + ep0_take[8:0];
                                end else if (was_cs) begin
                                    // KBD INT IN idle -> NAK
                                    rep_pid <= 4'hA;
                                    rep_len <= 10'd0;
                                end else if (bulk_in_rem > 16'd0) begin
                                    // MSC Bulk IN data (up to 512 bytes)
                                    chunk16 = (bulk_in_rem > 16'd512) ? 16'd512 : bulk_in_rem;
                                    rep_pid         <= msc_dt_in ? 4'hB : 4'h3;
                                    msc_dt_in       <= ~msc_dt_in;
                                    rep_len         <= chunk16[9:0];
                                    rep_src3        <= (msc_op == 8'h12) ? 3'd1 :
                                                       ((msc_op == 8'h25) ? 3'd2 : 3'd3);
                                    rep_base_off    <= 10'd0;
                                    rep_is_msc_data <= 1'b1;
                                end else if (csw_pending) begin
                                    csw_pending  <= 1'b0;
                                    rep_pid      <= msc_dt_in ? 4'hB : 4'h3;
                                    msc_dt_in    <= ~msc_dt_in;
                                    rep_len      <= 10'd13;
                                    rep_src3     <= 3'd4;
                                    rep_base_off <= 10'd0;
                                end else begin
                                    rep_pid <= 4'hA;
                                    rep_len <= 10'd0;
                                end
                            end
                            rep_gap <= 4'd3;
                            m_state <= M_REP_GAP;
                        end else if (tx_pid == 4'h3 || tx_pid == 4'hB) begin
                            // DATA0 / DATA1 received from host
                            was_ss = spl_active && !spl_sc;
                            spl_active <= 1'b0;
                            dlen = (pkt_cnt >= 10'd3) ? (pkt_cnt - 10'd3) : 10'd0;
                            rep_is_msc_data <= 1'b0;

                            if (cur_tok_pid == 4'hD && dlen >= 10'd8) begin
                                // SETUP payload
                                setup_ep0_descriptor(target_dev,
                                    pkt_buf[1], pkt_buf[2],
                                    {pkt_buf[4], pkt_buf[3]},
                                    {pkt_buf[6], pkt_buf[5]},
                                    {pkt_buf[8], pkt_buf[7]});
                                rep_pid <= 4'h2; // ACK
                                rep_len <= 10'd0;
                            end else if (was_ss || cur_ep == 4'd0) begin
                                rep_pid <= 4'h2; // ACK
                                rep_len <= 10'd0;
                            end else if (dlen == 10'd31 &&
                                         pkt_buf[1] == 8'h55 && pkt_buf[2] == 8'h53 &&
                                         pkt_buf[3] == 8'h42 && pkt_buf[4] == 8'h43) begin
                                // SCSI BOT CBW
                                cbw_tag     <= {pkt_buf[8], pkt_buf[7], pkt_buf[6], pkt_buf[5]};
                                msc_op      <= pkt_buf[16];
                                msc_lba     <= {pkt_buf[18], pkt_buf[19], pkt_buf[20], pkt_buf[21]};
                                bulk_in_off <= 16'd0;
                                bulk_out_off <= 16'd0;
                                csw_pending <= 1'b1;
                                if (pkt_buf[16] == 8'h12 || pkt_buf[16] == 8'h25 || pkt_buf[16] == 8'h28) begin
                                    bulk_in_rem  <= {pkt_buf[10], pkt_buf[9]};
                                    bulk_out_rem <= 16'd0;
                                end else if (pkt_buf[16] == 8'h2A) begin
                                    bulk_in_rem  <= 16'd0;
                                    bulk_out_rem <= {pkt_buf[10], pkt_buf[9]};
                                end else begin
                                    bulk_in_rem  <= 16'd0;
                                    bulk_out_rem <= 16'd0;
                                end
                                rep_pid <= 4'h2; // ACK CBW
                                rep_len <= 10'd0;
                            end else if (bulk_out_rem > 16'd0) begin
                                // SCSI WRITE(10) DATA block -> save into disk_mem & reply NYET!
                                for (wr_i = 0; wr_i < 512; wr_i = wr_i + 1) begin
                                    if (wr_i < dlen)
                                        disk_mem[(msc_lba[6:0] * 16'd512) + bulk_out_off + wr_i] <= pkt_buf[1 + wr_i];
                                end
                                bulk_out_off  <= bulk_out_off + {6'd0, dlen};
                                bulk_out_rem  <= (bulk_out_rem > {6'd0, dlen}) ?
                                                 (bulk_out_rem - {6'd0, dlen}) : 16'd0;
                                ping_nak_next <= 1'b1;
                                rep_pid       <= 4'h6; // NYET! Exercises PING -> ACK!
                                rep_len       <= 10'd0;
                            end else begin
                                rep_pid <= 4'h2;
                                rep_len <= 10'd0;
                            end
                            rep_gap <= 4'd3;
                            m_state <= M_REP_GAP;
                        end else begin
                            m_state <= M_IDLE;
                        end
                    end else if (pkt_cnt < 10'd520) begin
                        pkt_buf[pkt_cnt] <= ulpi_data_i;
                        pkt_cnt          <= pkt_cnt + 10'd1;
                    end
                end

                M_REP_GAP: begin
                    if (rep_gap != 4'd0) begin
                        rep_gap <= rep_gap - 4'd1;
                    end else begin
                        ulpi_dir    <= 1'b1;
                        ulpi_nxt    <= 1'b0;
                        ulpi_data_o <= 8'h19; // RXCMD RX_ACTIVE=1
                        m_state     <= M_REP_TURN;
                    end
                end

                M_REP_TURN: begin
                    ulpi_nxt    <= 1'b1;
                    ulpi_data_o <= {4'b0100, rep_pid};
                    rep_idx     <= 10'd0;
                    rep_crc     <= 16'hFFFF;
                    m_state     <= M_REP_PID;
                end

                M_REP_PID: begin
                    if ((rep_pid == 4'h3 || rep_pid == 4'hB) && rep_len > 10'd0) begin
                        ulpi_data_o <= get_reply_byte(rep_src3, 10'd0, rep_base_off, msc_lba, cbw_tag);
                        rep_crc     <= calc_crc16_byte(16'hFFFF,
                                       get_reply_byte(rep_src3, 10'd0, rep_base_off, msc_lba, cbw_tag));
                        rep_idx     <= 10'd1;
                        m_state     <= M_REP_DAT;
                    end else if (rep_pid == 4'h3 || rep_pid == 4'hB) begin
                        // Zero-length DATA1: CRC16 = 0x0000
                        ulpi_data_o <= 8'h00;
                        m_state     <= M_REP_CRC0;
                    end else begin
                        ulpi_nxt    <= 1'b0;
                        ulpi_data_o <= 8'h09; // RX_ACTIVE=0
                        m_state     <= M_REP_END;
                    end
                end

                M_REP_DAT: begin
                    if (rep_idx < rep_len) begin
                        ulpi_data_o <= get_reply_byte(rep_src3, rep_idx, rep_base_off, msc_lba, cbw_tag);
                        rep_crc     <= calc_crc16_byte(rep_crc,
                                       get_reply_byte(rep_src3, rep_idx, rep_base_off, msc_lba, cbw_tag));
                        rep_idx     <= rep_idx + 10'd1;
                    end else begin
                        ulpi_data_o <= ~rep_crc[7:0];
                        m_state     <= M_REP_CRC0;
                    end
                end

                M_REP_CRC0: begin
                    ulpi_data_o <= (rep_len == 10'd0) ? 8'h00 : ~rep_crc[15:8];
                    m_state     <= M_REP_CRC1;
                end

                M_REP_CRC1: begin
                    ulpi_nxt    <= 1'b0;
                    ulpi_data_o <= 8'h09; // RX_ACTIVE=0
                    m_state     <= M_REP_END;
                end

                M_REP_END: begin
                    ulpi_dir    <= 1'b0;
                    ulpi_nxt    <= 1'b0;
                    ulpi_data_o <= 8'h00;
                    m_state     <= M_IDLE;
                end

                default: m_state <= M_IDLE;
            endcase
        end
    end

endmodule
