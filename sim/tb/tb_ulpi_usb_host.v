// SPDX-License-Identifier: GPL-3.0-or-later
// Icarus Verilog Unit Testbench for G2 ULPI Full/Low-Speed USB Host Controller

`timescale 1ns / 1ps

module tb_ulpi_usb_host;

    reg clk      = 1'b0;
    reg ulpi_clk = 1'b0;
    always #10   clk      = ~clk;      // 50 MHz SoC bus clock
    always #8.33 ulpi_clk = ~ulpi_clk; // 60 MHz ULPI PHY clock

    reg         rst_n = 1'b0;
    reg         hsel  = 1'b0;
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

    ulpi_usb_host u_dut (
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
            @(posedge clk);
            data = hrdata;
        end
    endtask

    // Behavioral USB3300 PHY responder
    reg [7:0] phy_regs [0:63];
    reg [7:0] captured_tx [0:31];
    integer   tx_cap_cnt = 0;
    reg [7:0] last_txcmd = 8'h00;

    task wait_not_busy;
        output [31:0] stat;
        integer t;
        begin
            stat = 32'h1;
            for (t = 0; t < 2000 && (stat & 32'h1); t = t + 1) begin
                #100;
                ahb_read(32'h2000_0008, stat);
            end
            if (stat & 32'h1) begin
                $display("FAIL: ULPI busy timeout");
                fail_count = fail_count + 1;
            end
        end
    endtask

    // Simple PHY ULPI responder thread on ulpi_clk
    reg [7:0] phy_cmd;
    reg [7:0] phy_addr;
    reg       phy_pending_in = 1'b0;
    integer   k;

    initial begin
        for (k = 0; k < 64; k = k + 1)
            phy_regs[k] = 8'h00;
        phy_regs[8'h04] = 8'h41;
        phy_regs[8'h0A] = 8'h06;
    end

    always @(posedge ulpi_clk) begin
        if (!rst_n || !usb_rst_n) begin
            ulpi_dir <= 1'b0;
            ulpi_nxt <= 1'b0;
            phy_drive <= 8'h00;
        end else if (!ulpi_dir) begin
            if (!ulpi_nxt && !ulpi_stp && (ulpi_data[7:6] != 2'b00)) begin
                last_txcmd = ulpi_data;
                ulpi_nxt <= 1'b1;
                if (ulpi_data[7:6] == 2'b11) begin
                    // PHY Reg Read
                    phy_addr = {2'b00, ulpi_data[5:0]};
                    @(posedge ulpi_clk);
                    ulpi_nxt  <= 1'b0;
                    ulpi_dir  <= 1'b1;
                    phy_drive <= phy_regs[phy_addr];
                    @(posedge ulpi_clk); // turnaround
                    @(posedge ulpi_clk); // data phase
                    ulpi_dir  <= 1'b0;
                end else if (ulpi_data[7:6] == 2'b10) begin
                    // PHY Reg Write
                    phy_addr = {2'b00, ulpi_data[5:0]};
                    @(posedge ulpi_clk);
                    @(posedge ulpi_clk);
                    phy_regs[phy_addr] = ulpi_data;
                    ulpi_nxt <= 1'b0;
                end else if (ulpi_data[7:6] == 2'b01) begin
                    // USB Transmit packet
                    tx_cap_cnt = 0;
                    captured_tx[0] = ulpi_data;
                    tx_cap_cnt = 1;
                    @(posedge ulpi_clk);
                    while (!ulpi_stp && tx_cap_cnt < 30) begin
                        @(posedge ulpi_clk);
                        if (!ulpi_stp) begin
                            captured_tx[tx_cap_cnt] = ulpi_data;
                            tx_cap_cnt = tx_cap_cnt + 1;
                        end
                    end
                    ulpi_nxt <= 1'b0;
                    if (last_txcmd == 8'h49) begin
                        // Host sent IN token (PID 0x9): respond with DATA1("AB", CRC16=0x16B4)
                        // CRC-16 of "AB" (0x41, 0x42): verified LSB-first -> compute in TB or send RXCMD + DATA1
                        // Let's compute exact USB CRC-16 for {'A','B'}: 0x097F inverted ~ -> 0xF680? Use helper!
                        phy_pending_in = 1'b1;
                    end
                end
            end else begin
                ulpi_nxt <= 1'b0;
            end
        end
    end

    // Send DATA1("AB") reply when IN token was captured
    reg [15:0] crc_ab;
    integer ci, cj;
    reg fb;
    always @(posedge phy_pending_in) begin
        phy_pending_in = 1'b0;
        crc_ab = 16'hFFFF;
        for (ci = 0; ci < 2; ci = ci + 1) begin
            phy_cmd = (ci == 0) ? 8'h41 : 8'h42;
            for (cj = 0; cj < 8; cj = cj + 1) begin
                fb = phy_cmd[cj] ^ crc_ab[0];
                crc_ab = {1'b0, crc_ab[15:1]} ^ (fb ? 16'hA001 : 16'h0000);
            end
        end
        crc_ab = ~crc_ab;

        repeat (4) @(posedge ulpi_clk);
        ulpi_dir  <= 1'b1;
        ulpi_nxt  <= 1'b0;
        phy_drive <= 8'h19; // RXCMD RX_ACTIVE=1
        @(posedge ulpi_clk); // DIR 0->1 turnaround
        ulpi_nxt  <= 1'b1;
        phy_drive <= 8'h4B; // PID DATA1 (0xB)
        @(posedge ulpi_clk);
        phy_drive <= 8'h41; // 'A'
        @(posedge ulpi_clk);
        phy_drive <= 8'h42; // 'B'
        @(posedge ulpi_clk);
        phy_drive <= crc_ab[7:0];
        @(posedge ulpi_clk);
        phy_drive <= crc_ab[15:8];
        @(posedge ulpi_clk);
        ulpi_nxt  <= 1'b0;
        phy_drive <= 8'h09; // RXCMD RX_ACTIVE=0
        @(posedge ulpi_clk);
        ulpi_dir  <= 1'b0;
    end

    reg [31:0] rdat;

    initial begin
        #100;
        rst_n = 1'b1;
        repeat (6) @(posedge clk);

        // 1) Check ID register = "ULPI"
        ahb_read(32'h2000_0000, rdat);
        check_eq32("REG_ULPI_ID", rdat, 32'h554C5049);

        // 2) Release PHY reset
        ahb_write(32'h2000_0004, 32'h0000_0001);
        repeat (10) @(posedge clk);

        // 3) PHY Register Write FUNC_CTRL (0x04) = 0x45 and read it back
        ahb_write(32'h2000_000C, 32'h0000_0445);
        wait_not_busy(rdat);
        ahb_write(32'h2000_000C, 32'h0000_4400); // RD=1, addr=0x04
        wait_not_busy(rdat);
        ahb_read(32'h2000_000C, rdat);
        check_eq32("PHY_REG_RD", rdat & 32'hFF, 32'h45);

        // 4) IN token transfer -> expect RX_OK, PID=0xB (DATA1), len=2, "AB" in RX_BUF(0)
        // ULPI_XFER: PID=0x9 << 18 | addr=1 << 11 | ep=1 << 7 | SEND_ACK(1<<24)
        ahb_write(32'h2000_0010, (32'h9 << 18) | (32'h1 << 11) | (32'h1 << 7) | (32'h1 << 24));
        wait_not_busy(rdat);
        if ((rdat & (32'h1 << 4)) == 0) begin
            $display("FAIL IN_XFER RX_OK missing: stat=0x%08x", rdat);
            fail_count = fail_count + 1;
        end
        check_eq32("IN_XFER_PID", (rdat >> 8) & 32'hF, 32'hB);
        check_eq32("IN_XFER_LEN", (rdat >> 12) & 32'h7F, 32'd2);
        ahb_read(32'h2000_0080, rdat);
        check_eq32("IN_XFER_DATA", rdat & 32'hFFFF, 32'h4241);

        if (fail_count == 0)
            $display("PASS tb_ulpi_usb_host: ID, PHY R/W, IN+DATA1+CRC16 verified.");
        else begin
            $display("FAIL tb_ulpi_usb_host: %0d error(s)", fail_count);
            $fatal(1);
        end
        $finish;
    end

endmodule
