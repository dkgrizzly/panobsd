// SPDX-License-Identifier: GPL-3.0-or-later
// Icarus Verilog Unit Testbench for USB 2.0 High-Speed ULPI Host Controller

`timescale 1ns / 1ps

module tb_ulpi_usb_hs;

    reg clk      = 1'b0;
    reg ulpi_clk = 1'b0;
    always #10   clk      = ~clk;      // 50 MHz SoC bus clock
    always #8.33 ulpi_clk = ~ulpi_clk; // 60 MHz ULPI PHY clock

    reg         rst_n  = 1'b0;
    reg         hsel   = 1'b0;
    reg  [1:0]  htrans = 2'b00;
    reg         hwrite = 1'b0;
    reg  [31:0] haddr  = 32'd0;
    reg  [31:0] hwdata = 32'd0;
    wire [31:0] hrdata;
    wire        hreadyout;
    wire        hresp;
    wire        usb_irq;

    reg         ulpi_dir = 1'b0;
    reg         ulpi_nxt = 1'b0;
    wire        ulpi_stp;
    wire [7:0]  ulpi_data;
    wire        usb_rst_n;

    reg  [7:0]  phy_drive = 8'h00;
    assign ulpi_data = ulpi_dir ? phy_drive : 8'hzz;

    ulpi_usb_host #(
        .SIM_FAST_CHIRP (1)
    ) u_dut (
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
        .hresp     (hresp),
        .usb_irq   (usb_irq),
        .ulpi_clk  (ulpi_clk),
        .ulpi_dir  (ulpi_dir),
        .ulpi_nxt  (ulpi_nxt),
        .ulpi_stp  (ulpi_stp),
        .ulpi_data (ulpi_data),
        .usb_rst_n (usb_rst_n)
    );

    integer fail_count = 0;

    task check_eq32;
        input [255:0] label;
        input [31:0]  got;
        input [31:0]  exp;
        begin
            if (got !== exp) begin
                $display("FAIL %0s: got 0x%08x expected 0x%08x", label, got, exp);
                fail_count = fail_count + 1;
            end
        end
    endtask

    task ahb_write;
        input [31:0] addr;
        input [31:0] data;
        begin
            @(posedge clk);
            hsel   <= 1'b1;
            htrans <= 2'b10;
            hwrite <= 1'b1;
            haddr  <= addr;
            @(posedge clk);
            hsel   <= 1'b0;
            htrans <= 2'b00;
            hwrite <= 1'b0;
            hwdata <= data;
            while (!hreadyout) @(posedge clk);
            @(posedge clk);
        end
    endtask

    task ahb_read;
        input  [31:0] addr;
        output [31:0] data;
        begin
            @(posedge clk);
            hsel   <= 1'b1;
            htrans <= 2'b10;
            hwrite <= 1'b0;
            haddr  <= addr;
            @(posedge clk);
            hsel   <= 1'b0;
            htrans <= 2'b00;
            while (!hreadyout) @(posedge clk);
            @(posedge clk);
            data = hrdata;
        end
    endtask

    task wait_not_busy;
        output [31:0] stat;
        integer t;
        begin
            stat = 32'h1;
            for (t = 0; t < 20000 && (stat & 32'h1); t = t + 1) begin
                #100;
                ahb_read(32'h2000_0008, stat);
            end
            if (stat & 32'h1) begin
                $display("FAIL: ULPI busy timeout");
                fail_count = fail_count + 1;
            end
        end
    endtask

    function [15:0] calc_crc16_byte;
        input [15:0] c_in;
        input [7:0]  b;
        reg [15:0] c;
        integer bi;
        reg fb;
        begin
            c = c_in;
            for (bi = 0; bi < 8; bi = bi + 1) begin
                fb = b[bi] ^ c[0];
                c  = {1'b0, c[15:1]} ^ (fb ? 16'hA001 : 16'h0000);
            end
            calc_crc16_byte = c;
        end
    endfunction

    function [4:0] calc_crc5_19;
        input [18:0] d;
        reg [4:0] c;
        integer bi;
        reg fb;
        begin
            c = 5'h1F;
            for (bi = 0; bi < 19; bi = bi + 1) begin
                fb = d[bi] ^ c[0];
                c  = {1'b0, c[4:1]} ^ (fb ? 5'b10100 : 5'b00000);
            end
            calc_crc5_19 = ~c;
        end
    endfunction

    // -------------------------------------------------------------------------
    // Behavioral HS ULPI PHY + USB 2.0 Device / Hub TT Responder
    // -------------------------------------------------------------------------
    reg [7:0] phy_regs [0:63];
    reg [7:0] cap_pkts [0:7][0:520];
    integer   cap_len  [0:7];
    integer   cap_num  = 0;

    reg       reply_req   = 1'b0;
    reg [3:0] reply_pid   = 4'h0;
    reg [9:0] reply_len   = 10'd0;
    reg       reply_bad_crc = 1'b0;
    reg [7:0] reply_data [0:511];

    reg       mode_in_512     = 1'b0;
    reg       mode_bad_crc    = 1'b0;
    reg       mode_split_test = 1'b0;
    integer   ping_naks_left  = 0;
    integer   csplit_phase    = 0;
    integer   saw_host_ack    = 0;
    integer   saw_chirp_kj    = 0;
    integer   chirp_k_bytes   = 0;
    integer   chirp_j_bytes   = 0;

    reg [7:0]  rx_cmd;
    reg [5:0]  paddr;
    reg [9:0]  pkt_i;
    integer    k;

    initial begin
        for (k = 0; k < 64; k = k + 1) phy_regs[k] = 8'h00;
        phy_regs[8'h04] = 8'h41;
        for (k = 0; k < 8; k = k + 1) cap_len[k] = 0;
        for (k = 0; k < 512; k = k + 1)
            reply_data[k] = ((k * 7) ^ 8'hA5) & 8'hFF;
    end

    task send_rxcmd;
        input [7:0] val;
        begin
            while (ulpi_dir) @(posedge ulpi_clk);
            ulpi_dir  <= 1'b1;
            ulpi_nxt  <= 1'b0;
            phy_drive <= val;
            @(posedge ulpi_clk);
            @(posedge ulpi_clk);
            ulpi_dir  <= 1'b0;
            phy_drive <= 8'h00;
            @(posedge ulpi_clk);
        end
    endtask

    always @(posedge ulpi_clk) begin
        if (!rst_n || !usb_rst_n) begin
            ulpi_dir <= 1'b0;
            ulpi_nxt <= 1'b0;
            phy_drive <= 8'h00;
        end else if (!ulpi_dir) begin
            if (!ulpi_nxt && !ulpi_stp && (ulpi_data[7:6] != 2'b00)) begin
                rx_cmd = ulpi_data;
                ulpi_nxt <= 1'b1;
                if (rx_cmd[7:6] == 2'b11) begin
                    paddr = rx_cmd[5:0];
                    @(posedge ulpi_clk);
                    ulpi_nxt  <= 1'b0;
                    ulpi_dir  <= 1'b1;
                    phy_drive <= phy_regs[paddr];
                    @(posedge ulpi_clk);
                    @(posedge ulpi_clk);
                    ulpi_dir  <= 1'b0;
                end else if (rx_cmd[7:6] == 2'b10) begin
                    paddr = rx_cmd[5:0];
                    @(posedge ulpi_clk);
                    @(posedge ulpi_clk);
                    phy_regs[paddr] = ulpi_data;
                    ulpi_nxt <= 1'b0;
                end else if (rx_cmd[7:6] == 2'b01) begin
                    // Transmit packet (NOPID, SOF, SPLIT, Token, DATA, ACK)
                    if (rx_cmd == 8'h40) begin
                        // Host Chirp K-J stream
                        chirp_k_bytes = 0;
                        chirp_j_bytes = 0;
                        @(posedge ulpi_clk);
                        while (!ulpi_stp) begin
                            @(posedge ulpi_clk);
                            if (!ulpi_stp) begin
                                if (ulpi_data == 8'h00) chirp_k_bytes = chirp_k_bytes + 1;
                                if (ulpi_data == 8'hFF) chirp_j_bytes = chirp_j_bytes + 1;
                            end
                        end
                        ulpi_nxt <= 1'b0;
                        if (chirp_k_bytes >= 40 && chirp_j_bytes >= 40)
                            saw_chirp_kj = 1;
                    end else begin
                        pkt_i = 0;
                        cap_pkts[cap_num & 7][0] = rx_cmd;
                        pkt_i = 1;
                        @(posedge ulpi_clk);
                        while (!ulpi_stp && pkt_i < 520) begin
                            @(posedge ulpi_clk);
                            if (!ulpi_stp) begin
                                cap_pkts[cap_num & 7][pkt_i] = ulpi_data;
                                pkt_i = pkt_i + 1;
                            end
                        end
                        ulpi_nxt <= 1'b0;

                        if (rx_cmd == 8'h42) begin
                            saw_host_ack = saw_host_ack + 1;
                        end else if (rx_cmd != 8'h45) begin
                            cap_len[cap_num & 7] = pkt_i;
                            cap_num = cap_num + 1;

                            if (rx_cmd == 8'h43 || rx_cmd == 8'h4B) begin
                                // Host DATA0/1 OUT -> reply NYET (0x6)
                                reply_pid     = 4'h6;
                                reply_len     = 0;
                                reply_bad_crc = 1'b0;
                                reply_req     = 1'b1;
                            end else if (rx_cmd == 8'h44) begin
                                // Host PING -> NAK while ping_naks_left > 0, else ACK
                                if (ping_naks_left > 0) begin
                                    ping_naks_left = ping_naks_left - 1;
                                    reply_pid = 4'hA;
                                end else begin
                                    reply_pid = 4'h2;
                                end
                                reply_len     = 0;
                                reply_bad_crc = 1'b0;
                                reply_req     = 1'b1;
                            end else if (rx_cmd == 8'h49 && mode_in_512) begin
                                // HS IN 512-byte DATA1
                                reply_pid     = 4'hB;
                                reply_len     = 10'd512;
                                reply_bad_crc = mode_bad_crc;
                                reply_req     = 1'b1;
                            end else if (rx_cmd == 8'h49 && mode_split_test) begin
                                // CSPLIT IN phase 0 -> NYET, phase 1 -> DATA0 (8B)
                                if (csplit_phase == 0) begin
                                    csplit_phase = 1;
                                    reply_pid    = 4'h6; // NYET
                                    reply_len    = 0;
                                end else begin
                                    reply_pid = 4'h3; // DATA0
                                    reply_len = 10'd8;
                                end
                                reply_bad_crc = 1'b0;
                                reply_req     = 1'b1;
                            end else if (rx_cmd == 8'h4D && mode_split_test) begin
                                // SSPLIT SETUP+DATA0 -> device expects DATA0 next, so no reply on SETUP
                            end else if (rx_cmd == 8'h48 && mode_split_test) begin
                                // After SSPLIT DATA0 above replies NYET? Handled via 0x43 above,
                                // wait: if mode_split_test, let SSPLIT DATA0 reply ACK!
                            end
                        end
                    end
                end
            end else begin
                ulpi_nxt <= 1'b0;
            end
        end
    end

    // Separate reply sender so always@(posedge ulpi_clk) stays clean
    reg [15:0] rep_crc;
    integer    ri;
    always @(posedge reply_req) begin
        reply_req = 1'b0;
        repeat (4) @(posedge ulpi_clk);
        while (ulpi_dir) @(posedge ulpi_clk);
        ulpi_dir  <= 1'b1;
        ulpi_nxt  <= 1'b0;
        phy_drive <= 8'h19; // RX_ACTIVE=1
        @(posedge ulpi_clk);
        ulpi_nxt  <= 1'b1;
        phy_drive <= {4'b0100, reply_pid};
        @(posedge ulpi_clk);

        if (reply_pid == 4'h3 || reply_pid == 4'hB) begin
            rep_crc = 16'hFFFF;
            for (ri = 0; ri < reply_len; ri = ri + 1) begin
                phy_drive <= reply_data[ri];
                rep_crc = calc_crc16_byte(rep_crc, reply_data[ri]);
                @(posedge ulpi_clk);
            end
            rep_crc = ~rep_crc;
            if (reply_bad_crc)
                rep_crc = rep_crc ^ 16'h0001;
            phy_drive <= rep_crc[7:0];
            @(posedge ulpi_clk);
            phy_drive <= rep_crc[15:8];
            @(posedge ulpi_clk);
        end

        ulpi_nxt  <= 1'b0;
        phy_drive <= 8'h09; // RX_ACTIVE=0
        @(posedge ulpi_clk);
        ulpi_dir  <= 1'b0;
        phy_drive <= 8'h00;
    end

    reg [31:0] rdat, rdat2;
    reg [15:0] crc_chk;
    reg [18:0] spl_vec;
    reg [4:0]  exp_spl_crc5;
    integer    w_idx;

    initial begin
        #100;
        rst_n = 1'b1;
        repeat (10) @(posedge clk);

        // Release PHY reset
        ahb_write(32'h2000_0004, 32'h0000_0001);
        repeat (10) @(posedge clk);

        // 1) Chirp timeout / FS fallback when NO Device Chirp-K arrives
        ahb_write(32'h2000_000C, 32'h0000_0450);
        wait_not_busy(rdat);
        ahb_write(32'h2000_0004, 32'h0000_0021); // CHIRP_GO=1
        wait_not_busy(rdat);
        check_eq32("CHIRP_FAIL_OK_BIT",  (rdat >> 7) & 32'h1, 32'h0);
        check_eq32("CHIRP_FAIL_TMO_BIT", (rdat >> 5) & 32'h1, 32'h1);
        ahb_read(32'h2000_0018, rdat2);
        check_eq32("STAT2_FS_AFTER_FAIL", (rdat2 >> 14) & 32'h1, 32'h0);

        // 2) Successful HS Chirp handshake + auto uSOF activation
        ahb_write(32'h2000_000C, 32'h0000_0450);
        wait_not_busy(rdat);
        ahb_write(32'h2000_0004, 32'h0000_0021); // CHIRP_GO=1
        repeat (30) @(posedge ulpi_clk);
        send_rxcmd(8'h0A); // RXCMD LineState = 2'b10 (Chirp-K)
        repeat (30) @(posedge ulpi_clk);
        send_rxcmd(8'h08); // RXCMD LineState = 2'b00 (SE0 end of Chirp-K)
        wait_not_busy(rdat);
        check_eq32("CHIRP_OK_STAT",   (rdat >> 7) & 32'h1, 32'h1);
        check_eq32("CHIRP_SAW_KJ",    saw_chirp_kj, 32'h1);
        check_eq32("CHIRP_FUNC_CTRL", phy_regs[8'h04], 32'h40);

        // Switch CTRL to HS_MODE | SOF_EN | PHY_RST_N cleanly
        ahb_write(32'h2000_0004, 32'h0000_0015);
        #160000; // wait ~160 us (> 1 uSOF period = 125 us)
        ahb_read(32'h2000_0018, rdat2);
        check_eq32("STAT2_HS_ACTIVE",  (rdat2 >> 14) & 32'h1, 32'h1);
        check_eq32("STAT2_CHIRP_OK",   (rdat2 >> 13) & 32'h1, 32'h1);
        if (((rdat2 >> 10) & 32'h7) == 0) begin
            $display("FAIL: uSOF counter did not advance (stat2=0x%08x)", rdat2);
            fail_count = fail_count + 1;
        end

        // 3) 512-byte HS Bulk OUT -> NYET + CRC-16 verify + PING (NAK -> ACK)
        for (w_idx = 0; w_idx < 128; w_idx = w_idx + 1) begin
            ahb_write(32'h2000_0400 + (w_idx * 4),
                      ((((w_idx*4+3)*3) & 8'hFF) << 24) |
                      ((((w_idx*4+2)*3) & 8'hFF) << 16) |
                      ((((w_idx*4+1)*3) & 8'hFF) << 8)  |
                      ((((w_idx*4+0)*3) & 8'hFF)));
        end
        cap_num = 0;
        // XFER: OUT(1), addr=2, ep=2, len=512 (LEN_HI=4, LEN_LO=0), DATA0, HAS_DATA
        ahb_write(32'h2000_0010, (32'd4 << 25) | (32'h1 << 23) | (32'h1 << 18) | (32'h2 << 11) | (32'h2 << 7));
        wait_not_busy(rdat);
        check_eq32("HS_OUT_OK",  (rdat >> 4) & 32'h1, 32'h1);
        check_eq32("HS_OUT_NYET", (rdat >> 8) & 32'hF, 32'h6);
        // Verify captured DATA0 packet length (1 PID + 512 data + 2 CRC16 = 515) & CRC16
        check_eq32("CAP_DATA_LEN", cap_len[1], 32'd515);
        crc_chk = 16'hFFFF;
        for (w_idx = 0; w_idx < 512; w_idx = w_idx + 1) begin
            if (cap_pkts[1][1 + w_idx] !== (((w_idx * 3) & 8'hFF))) begin
                $display("FAIL OUT byte %0d mismatch: got %02x exp %02x",
                         w_idx, cap_pkts[1][1 + w_idx], (w_idx * 3) & 8'hFF);
                fail_count = fail_count + 1;
            end
            crc_chk = calc_crc16_byte(crc_chk, cap_pkts[1][1 + w_idx]);
        end
        crc_chk = ~crc_chk;
        check_eq32("OUT_CRC_LO", cap_pkts[1][513], crc_chk[7:0]);
        check_eq32("OUT_CRC_HI", cap_pkts[1][514], crc_chk[15:8]);

        // PING -> NAK then PING -> ACK
        ping_naks_left = 1;
        ahb_write(32'h2000_0010, (32'h4 << 18) | (32'h2 << 11) | (32'h2 << 7));
        wait_not_busy(rdat);
        check_eq32("PING_NAK", (rdat >> 8) & 32'hF, 32'hA);
        ahb_write(32'h2000_0010, (32'h4 << 18) | (32'h2 << 11) | (32'h2 << 7));
        wait_not_busy(rdat);
        check_eq32("PING_ACK", (rdat >> 8) & 32'hF, 32'h2);

        // 4) 512-byte HS Bulk IN -> DATA1 + host ACK + RX_BUF check
        mode_in_512 = 1'b1;
        mode_bad_crc = 1'b0;
        saw_host_ack = 0;
        ahb_write(32'h2000_0010, (32'd4 << 25) | (32'h1 << 24) | (32'h9 << 18) | (32'h2 << 11) | (32'h1 << 7));
        wait_not_busy(rdat);
        check_eq32("HS_IN_OK",  (rdat >> 4) & 32'h1, 32'h1);
        check_eq32("HS_IN_PID", (rdat >> 8) & 32'hF, 32'hB);
        check_eq32("HS_IN_HOST_ACK", saw_host_ack, 32'd1);
        ahb_read(32'h2000_0018, rdat2);
        check_eq32("HS_IN_LEN512", rdat2 & 32'h3FF, 32'd512);
        for (w_idx = 0; w_idx < 128; w_idx = w_idx + 1) begin
            ahb_read(32'h2000_0800 + (w_idx * 4), rdat2);
            check_eq32("HS_IN_WORD",
                       rdat2,
                       ((((((w_idx*4+3)*7)^8'hA5)&8'hFF) << 24) |
                         (((((w_idx*4+2)*7)^8'hA5)&8'hFF) << 16) |
                         (((((w_idx*4+1)*7)^8'hA5)&8'hFF) << 8)  |
                         (((((w_idx*4+0)*7)^8'hA5)&8'hFF))));
        end

        // Bad CRC-16 IN packet -> RX_CRC_ERR=1 and NO host ACK
        mode_bad_crc = 1'b1;
        saw_host_ack = 0;
        ahb_write(32'h2000_0010, (32'd4 << 25) | (32'h1 << 24) | (32'h9 << 18) | (32'h2 << 11) | (32'h1 << 7));
        wait_not_busy(rdat);
        check_eq32("HS_IN_BADCRC_ERR", (rdat >> 6) & 32'h1, 32'h1);
        check_eq32("HS_IN_BADCRC_NOACK", saw_host_ack, 32'd0);
        mode_in_512 = 1'b0;

        // 5) SPLIT token formatting + CSPLIT NYET -> DATA0 (no host ACK on SPLIT!)
        mode_split_test = 1'b1;
        cap_num = 0;
        csplit_phase = 0;
        saw_host_ack = 0;
        // ULPI_SPLIT: hub=1, SC=1(CSPLIT), port=2, EU=0, S=1(LS), ET=3(Int)
        ahb_write(32'h2000_0014, (32'd3 << 17) | (32'd1 << 16) | (32'd2 << 8) | (32'd1 << 7) | 32'd1);
        // ULPI_XFER: USE_SPLIT(1<<28), IN(9), addr=3, ep=1, SEND_ACK=0
        ahb_write(32'h2000_0010, (32'h1 << 28) | (32'h9 << 18) | (32'h3 << 11) | (32'h1 << 7));
        wait_not_busy(rdat);
        check_eq32("CSPLIT_NYET", (rdat >> 8) & 32'hF, 32'h6);

        // Verify exact SPLIT token bytes + 19-bit CRC-5
        spl_vec = {2'd3, 1'b0, 1'b1, 7'd2, 1'b1, 7'd1};
        exp_spl_crc5 = calc_crc5_19(spl_vec);
        check_eq32("SPL_LEN", cap_len[0], 32'd4);
        check_eq32("SPL_CMD", cap_pkts[0][0], 32'h48);
        check_eq32("SPL_B0",  cap_pkts[0][1], {1'b1, 7'd1});
        check_eq32("SPL_B1",  cap_pkts[0][2], {1'b1, 7'd2});
        check_eq32("SPL_B2",  cap_pkts[0][3], {exp_spl_crc5, 2'd3, 1'b0});

        // Second CSPLIT returns DATA0 (8B) and MUST NOT emit host ACK
        ahb_write(32'h2000_0010, (32'h1 << 28) | (32'h9 << 18) | (32'h3 << 11) | (32'h1 << 7));
        wait_not_busy(rdat);
        check_eq32("CSPLIT_DATA0_OK",  (rdat >> 4) & 32'h1, 32'h1);
        check_eq32("CSPLIT_DATA0_PID", (rdat >> 8) & 32'hF, 32'h3);
        check_eq32("CSPLIT_DATA0_LEN", (rdat >> 12) & 32'h7F, 32'd8);
        check_eq32("CSPLIT_NO_ACK",    saw_host_ack, 32'd0);

        if (fail_count == 0)
            $display("PASS tb_ulpi_usb_hs: Chirp, 512B OUT/NYET, PING, 512B IN+CRC16, SPLIT verified.");
        else begin
            $display("FAIL tb_ulpi_usb_hs: %0d error(s)", fail_count);
            $fatal(1);
        end
        $finish;
    end

endmodule
