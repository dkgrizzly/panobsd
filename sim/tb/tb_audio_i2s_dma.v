// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBSD M7 Audio I2S + 128 MB Burst DMA Unit Testbench

`timescale 1ns / 1ps

module tb_audio_i2s_dma;

    localparam integer MEM_ADDR_W = 27;

    reg clk        = 1'b0; // 50 MHz SoC bus clock
    reg audio_mclk = 1'b0; // 12.288 MHz MCLK (~40.69 ns half-period)
    reg rst_n      = 1'b0;

    always #10.0  clk        = ~clk;
    always #40.69 audio_mclk = ~audio_mclk;

    reg         hsel      = 1'b0;
    reg  [1:0]  htrans    = 2'b00;
    reg         hwrite    = 1'b0;
    reg  [31:0] haddr     = 32'd0;
    reg  [31:0] hwdata    = 32'd0;
    wire [31:0] hrdata;
    wire        hreadyout;
    wire        hresp;

    wire                  aud_mem_req;
    wire                  aud_mem_we;
    wire                  aud_mem_burst;
    wire [MEM_ADDR_W-1:2] aud_mem_addr;
    wire [31:0]           aud_mem_wdata;
    wire [3:0]            aud_mem_wstrb;
    reg  [31:0]           aud_mem_rdata  = 32'd0;
    reg                   aud_mem_rvalid = 1'b0;
    reg                   aud_mem_ready  = 1'b0;

    wire aud_irq;
    wire audio_bclk, audio_daclrc, audio_dacdat, audio_adclrc;

    audio_i2s_dma #(
        .MEM_ADDR_W (MEM_ADDR_W)
    ) dut (
        .clk            (clk),
        .rst_n          (rst_n),
        .hsel           (hsel),
        .htrans         (htrans),
        .hwrite         (hwrite),
        .haddr          (haddr),
        .hwdata         (hwdata),
        .hready_in      (1'b1),
        .hrdata         (hrdata),
        .hreadyout      (hreadyout),
        .hresp          (hresp),
        .aud_mem_req    (aud_mem_req),
        .aud_mem_we     (aud_mem_we),
        .aud_mem_burst  (aud_mem_burst),
        .aud_mem_addr   (aud_mem_addr),
        .aud_mem_wdata  (aud_mem_wdata),
        .aud_mem_wstrb  (aud_mem_wstrb),
        .aud_mem_rdata  (aud_mem_rdata),
        .aud_mem_rvalid (aud_mem_rvalid),
        .aud_mem_ready  (aud_mem_ready),
        .aud_irq        (aud_irq),
        .audio_mclk     (audio_mclk),
        .audio_bclk     (audio_bclk),
        .audio_daclrc   (audio_daclrc),
        .audio_dacdat   (audio_dacdat),
        .audio_adclrc   (audio_adclrc),
        .audio_adcdat   (1'b0)
    );

    // Mock 128 MB DDR2 4-word burst slave responding at high offset >= 0x0600_0000
    reg [1:0]  burst_st   = 2'd0;
    reg [1:0]  burst_beat = 2'd0;
    reg [26:2] burst_addr = 25'd0;
    integer    high_addr_bursts = 0;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            burst_st       <= 2'd0;
            burst_beat     <= 2'd0;
            burst_addr     <= 25'd0;
            aud_mem_ready  <= 1'b0;
            aud_mem_rvalid <= 1'b0;
            aud_mem_rdata  <= 32'd0;
        end else begin
            aud_mem_ready  <= 1'b0;
            aud_mem_rvalid <= 1'b0;
            case (burst_st)
                2'd0: begin
                    if (aud_mem_req && !aud_mem_we && aud_mem_burst) begin
                        aud_mem_ready <= 1'b1;
                        burst_addr    <= aud_mem_addr;
                        burst_beat    <= 2'd0;
                        burst_st      <= 2'd1;
                        if (aud_mem_addr[26:25] == 2'b11)
                            high_addr_bursts = high_addr_bursts + 1;
                    end
                end
                2'd1: begin
                    // 1-cycle latency before 4 beats
                    burst_st <= 2'd2;
                end
                2'd2: begin
                    aud_mem_rvalid <= 1'b1;
                    // Distinct stereo signed 16-bit waveform (L = +0x4000, R = -0x3000)
                    aud_mem_rdata  <= {16'hD000, 16'h4000};
                    if (burst_beat == 2'd3) begin
                        burst_st <= 2'd0;
                    end else begin
                        burst_beat <= burst_beat + 2'd1;
                        burst_addr <= burst_addr + 25'd1;
                    end
                end
                default: burst_st <= 2'd0;
            endcase
        end
    end

    task ahb_write(input [31:0] addr, input [31:0] val);
        begin
            @(negedge clk);
            hsel = 1'b1; htrans = 2'b10; hwrite = 1'b1; haddr = addr;
            @(negedge clk);
            hsel = 1'b0; htrans = 2'b00; hwrite = 1'b0; hwdata = val;
            @(negedge clk);
        end
    endtask

    task ahb_read(input [31:0] addr, output [31:0] val);
        begin
            @(negedge clk);
            hsel = 1'b1; htrans = 2'b10; hwrite = 1'b0; haddr = addr;
            @(negedge clk);
            hsel = 1'b0; htrans = 2'b00;
            #1;
            val = hrdata;
            @(negedge clk);
        end
    endtask

    reg [31:0] rd_val;
    integer cyc;
    integer bclk_edges = 0;
    integer lrc_edges  = 0;
    integer dat_ones   = 0;
    integer seen_half_irq = 0;
    integer seen_wrap_irq = 0;
    reg prev_bclk = 1'b0;
    reg prev_lrc  = 1'b0;

    always @(posedge clk) begin
        if (audio_bclk !== prev_bclk)
            bclk_edges = bclk_edges + 1;
        prev_bclk <= audio_bclk;
        if (audio_daclrc !== prev_lrc)
            lrc_edges = lrc_edges + 1;
        prev_lrc <= audio_daclrc;
        if (audio_dacdat)
            dat_ones = dat_ones + 1;
    end

    initial begin
        #100;
        rst_n = 1'b1;
        repeat (10) @(posedge clk);

        // Program high DDR2 ring at 0x0600_0000 (96 MB offset, tests >32 MB support), len = 256 bytes (64 frames)
        ahb_write(32'h1000_4000, 32'h0000_0020); // FIFO_CLR
        ahb_write(32'h1000_4008, 32'h0600_0000); // DMA_BASE
        ahb_write(32'h1000_400C, 32'h0000_0100); // DMA_LEN = 256 bytes (16 blocks)

        ahb_read(32'h1000_4008, rd_val);
        if (rd_val !== 32'h0600_0000) begin
            $display("FAIL: dma_base readback = %08x", rd_val);
            $finish(1);
        end

        // Enable TX_EN | DMA_EN | IRQ_HALF | IRQ_WRAP
        ahb_write(32'h1000_4000, 32'h0000_00C3);

        // Run up to 100,000 cycles (2 ms @ 50 MHz -> ~96 stereo frames @ 48 kHz)
        for (cyc = 0; cyc < 100000; cyc = cyc + 1) begin
            @(posedge clk);
            if (aud_irq) begin
                ahb_read(32'h1000_4014, rd_val);
                if (rd_val[0]) seen_half_irq = 1;
                if (rd_val[1]) seen_wrap_irq = 1;
                ahb_write(32'h1000_4014, rd_val); // W1C
                if (aud_irq) begin
                    $display("FAIL: aud_irq did not clear after W1C");
                    $finish(1);
                end
            end
            if (seen_half_irq && seen_wrap_irq && lrc_edges >= 10)
                cyc = 100000;
        end

        // Verify additional frame time so I2S telemetry updates
        repeat (50000) @(posedge clk);

        ahb_read(32'h1000_4018, rd_val); // AUD_FRAMES
        if (rd_val < 32'd16) begin
            $display("FAIL: frames_played = %0d (expected >= 16)", rd_val);
            $finish(1);
        end

        ahb_read(32'h1000_4020, rd_val); // AUD_PEAK_LR
        if (rd_val[15:0] == 16'd0 || rd_val[31:16] == 16'd0) begin
            $display("FAIL: peak_lr = %08x (expected non-zero L & R)", rd_val);
            $finish(1);
        end

        if (!seen_half_irq || !seen_wrap_irq) begin
            $display("FAIL: irq half=%0d wrap=%0d", seen_half_irq, seen_wrap_irq);
            $finish(1);
        end
        if (high_addr_bursts == 0 || bclk_edges < 100 || lrc_edges < 10 || dat_ones == 0) begin
            $display("FAIL: bursts=%0d bclk=%0d lrc=%0d dat=%0d",
                     high_addr_bursts, bclk_edges, lrc_edges, dat_ones);
            $finish(1);
        end

        $display("PASS: tb_audio_i2s_dma (high_bursts=%0d, bclk_edges=%0d, lrc_edges=%0d)",
                 high_addr_bursts, bclk_edges, lrc_edges);
        $finish(0);
    end

endmodule
