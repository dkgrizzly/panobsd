// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBSD Verilator Top-Level for Panologic G1 (32 MB LPDDR + 1 MB M25P80 + ISP1760)

`timescale 1ns / 1ps

module soc_g1_sim_top #(
    parameter BOOT_INIT_HEX  = "build/boot.hex",
    parameter FLASH_INIT_HEX = "build/flash_g1.hex"
) (
    input  wire        clk_100,
    input  wire        clk_50,
    input  wire        clk_25,
    input  wire        rst_n,
    input  wire        button,

    output wire        uart_txd,
    input  wire        uart_rxd,

    // NXP ISP1760BE / SMSC USB2513 Parallel Bus (driven by Verilator C++ model)
    output wire        usb_cs_n,
    output wire        usb_rd_n,
    output wire        usb_wr_n,
    output wire        usb_rst_n,
    output wire        uhub_rst_n,
    output wire        eth_rst_n,
    output wire [17:1] usb_a,
    output wire [15:0] sim_usb_d_o,
    output wire        sim_usb_d_oe,
    input  wire [15:0] sim_usb_d_i,
    input  wire        usb_irq,

    // VGA Display Outputs
    output wire        vga_hsync,
    output wire        vga_vsync,
    output wire        vga_blank_n,
    output wire [7:0]  vga_r,
    output wire [7:0]  vga_g,
    output wire [7:0]  vga_b,

    // Ethernet MII TX Outputs (observability)
    output wire        eth_txen,
    output wire [3:0]  eth_txd,
    output wire        eth_mdc
);

    // -------------------------------------------------------------------------
    // SoC <-> LPDDR Controller / SPI Flash / Video / Ethernet Wires
    // -------------------------------------------------------------------------
    wire        mem_req;
    wire        mem_we;
    wire        mem_burst;
    wire [1:0]  mem_stream;
    wire [24:2] mem_addr;
    wire [31:0] mem_wdata;
    wire [3:0]  mem_wstrb;
    wire [31:0] mem_rdata;
    wire        mem_rvalid;
    wire        mem_ready;
    wire        mem_init_done;
    wire [2:0]  lpddr_rd_tap;
    wire        soft_reset_req;

    wire        spi_cs_n, spi_clk, spi_mosi, spi_miso;
    wire        led_red, led_green, led_blue;
    wire        audio_bclk, audio_daclrc, audio_dacdat, audio_adclrc;
    wire        idt_sclk, idt_data, idt_strobe, mclk_sel_44k1;
    wire        vid0_clk_sel_ext, vid0_clk_prog_req;
    wire [7:0]  vid0_clk_prog_m, vid0_clk_prog_d;
    wire        vid1_clk_sel_ext, vid1_clk_prog_req;
    wire [7:0]  vid1_clk_prog_m, vid1_clk_prog_d;
    wire        vid1_hsync, vid1_vsync, vid1_de;
    wire [7:0]  vid1_r, vid1_g, vid1_b;
    wire        ulpi_stp, ulpi_rst_n;
    wire        eth_txer, eth_gtx_clk_out;
    wire [3:0]  eth_txd_hi;

    wire        sim_vga_scl_oe_n, sim_vga_sda_oe_n;
    wire        sim_enc_scl_oe_n, sim_enc_sda_oe_n;
    wire        sim_audio_scl_oe_n, sim_audio_sda_oe_n;
    wire        sim_uhub_scl_oe_n, sim_uhub_sda_oe_n;
    wire [7:0]  sim_ulpi_data_o;
    wire        sim_ulpi_data_oe;
    wire        sim_mdio_o, sim_mdio_oe;
    reg         sim_mdio_i = 1'b1;

    // Dummy bidirectional wires required by Verilog module port bindings
    wire        audio_scl_w, audio_sda_w;
    wire [15:0] usb_d_w;
    wire        uhub_scl_w, uhub_sda_w;
    wire [7:0]  ulpi_data_w;
    wire        vga_scl_w, vga_sda_w, enc_scl_w, enc_sda_w, eth_mdio_w;

    // LPDDR physical wires
    wire        lpddr_ck_p, lpddr_ck_n, lpddr_cke;
    wire        lpddr_ras_n, lpddr_cas_n, lpddr_we_n;
    wire [1:0]  lpddr_ba;
    wire [11:0] lpddr_a;
    wire [3:0]  lpddr_dm;
    wire [31:0] lpddr_dq;
    wire [3:0]  lpddr_dqs;

    wire eff_rst_n = rst_n & !soft_reset_req;

    // -------------------------------------------------------------------------
    // Minimal Behavioral Micrel KSZ8721BL MDIO PHY Slave (PHY addr 1)
    // -------------------------------------------------------------------------
    reg        mdc_prev   = 1'b0;
    reg [5:0]  mdio_bit   = 6'd0;
    reg [5:0]  mdio_ones  = 6'd0;
    reg [31:0] mdio_shift = 32'd0;
    reg        mdio_is_rd = 1'b0;
    reg [4:0]  mdio_phy   = 5'd0;
    reg [4:0]  mdio_reg   = 5'd0;
    reg [15:0] mdio_rdata = 16'hFFFF;
    reg [15:0] phy_bmcr   = 16'h3100;

    function [15:0] ksz_reg_read;
        input [4:0] phy;
        input [4:0] r;
        begin
            if (phy != 5'd1) begin
                ksz_reg_read = 16'hFFFF;
            end else begin
                case (r)
                    5'd0:    ksz_reg_read = phy_bmcr; // BMCR: 100M FD AutoNeg
                    5'd1:    ksz_reg_read = 16'h786D; // BMSR: Link Up, AN Done
                    5'd2:    ksz_reg_read = 16'h0022; // PHYID1: Micrel
                    5'd3:    ksz_reg_read = 16'h1619; // PHYID2: KSZ8721BL
                    5'd4:    ksz_reg_read = 16'h01E1; // ANAR
                    5'd5:    ksz_reg_read = 16'h45E1; // ANLPAR
                    5'd31:   ksz_reg_read = 16'h8018; // 100BASE-TX Full Duplex
                    default: ksz_reg_read = 16'h0000;
                endcase
            end
        end
    endfunction

    always @(posedge clk_25 or negedge eff_rst_n) begin
        if (!eff_rst_n) begin
            mdc_prev   <= 1'b0;
            mdio_bit   <= 6'd0;
            mdio_ones  <= 6'd0;
            mdio_shift <= 32'd0;
            mdio_is_rd <= 1'b0;
            mdio_rdata <= 16'hFFFF;
            phy_bmcr   <= 16'h3100;
            sim_mdio_i <= 1'b1;
        end else begin
            mdc_prev <= eth_mdc;
            if (!mdc_prev && eth_mdc) begin
                if (mdio_bit == 6'd0) begin
                    if (!sim_mdio_oe || sim_mdio_o) begin
                        if (mdio_ones < 6'd32)
                            mdio_ones <= mdio_ones + 6'd1;
                    end else begin
                        if (mdio_ones >= 6'd20)
                            mdio_bit <= 6'd1;
                        mdio_ones <= 6'd0;
                    end
                    sim_mdio_i <= 1'b1;
                end else if (mdio_bit == 6'd1) begin
                    if (sim_mdio_oe && sim_mdio_o)
                        mdio_bit <= 6'd2;
                    else
                        mdio_bit <= 6'd0;
                end else if (mdio_bit < 6'd14) begin
                    mdio_shift <= {mdio_shift[30:0], (sim_mdio_oe ? sim_mdio_o : 1'b1)};
                    if (mdio_bit == 6'd13) begin
                        mdio_is_rd <= (mdio_shift[10:9] == 2'b10);
                        mdio_phy   <= mdio_shift[8:4];
                        mdio_reg   <= {mdio_shift[3:0], (sim_mdio_oe ? sim_mdio_o : 1'b1)};
                    end
                    mdio_bit <= mdio_bit + 6'd1;
                end else if (mdio_bit == 6'd14) begin
                    // TA bit 0
                    mdio_rdata <= ksz_reg_read(mdio_phy, mdio_reg);
                    sim_mdio_i <= mdio_is_rd ? 1'b0 : 1'b1;
                    mdio_bit   <= mdio_bit + 6'd1;
                end else if (mdio_bit == 6'd15) begin
                    // TA bit 1 -> first data bit on TA1->data transition
                    sim_mdio_i <= mdio_is_rd ? mdio_rdata[15] : 1'b1;
                    mdio_bit   <= mdio_bit + 6'd1;
                end else if (mdio_bit <= 6'd31) begin
                    if (mdio_is_rd) begin
                        sim_mdio_i <= (mdio_bit < 6'd31) ? mdio_rdata[30 - mdio_bit] : 1'b1;
                    end else begin
                        mdio_shift <= {mdio_shift[30:0], (sim_mdio_oe ? sim_mdio_o : 1'b1)};
                        if (mdio_bit == 6'd31 && mdio_phy == 5'd1 && mdio_reg == 5'd0)
                            phy_bmcr <= {mdio_shift[14:0], (sim_mdio_oe ? sim_mdio_o : 1'b1)} & 16'h7FFF;
                    end
                    mdio_bit <= (mdio_bit == 6'd31) ? 6'd0 : (mdio_bit + 6'd1);
                end else begin
                    mdio_bit <= 6'd0;
                end
            end
        end
    end

    // -------------------------------------------------------------------------
    // SoC Instance (Exact Panologic G1 Configuration)
    // -------------------------------------------------------------------------
    panovnc_soc #(
        .BOOT_INIT_HEX       (BOOT_INIT_HEX),
        .CLK_MHZ             (8'd25),
        .SYS_ID_VAL          (32'h5056_0001),
        .BTN_ACTIVE_LOW      (0),
        .LED_ACTIVE_LOW      (1),
        .MEM_ADDR_W          (25),
        .INTERNAL_MCLK_SEL   (0),
        .DUAL_HEAD           (0),
        .USB_MODE_ULPI       (0),
        .SIM_FAST_CHIRP      (1),
        .ETH_SUPPORT_GMII    (0),
        .WIDE_DMA            (0),
        .BOOT_ADDR_BITS      (10),
        .DCACHE_INDEX_BITS   (9),
        .ENABLE_L2           (0),
        .TLB_ENTRIES         (32),
        .TLB_IDX_W           (5),
        .VID_FIFO_ADDR_W     (10),
        .ETH_RX_RING_BITS    (2),
        .ETH_TX_RING_BITS    (0),
        .ENABLE_AUDIO        (0),
        .ENABLE_CRYPTO       (0),
        .PALETTE_USE_BRAM    (1)
    ) u_soc (
        .clk                 (clk_25),
        .rst_n               (eff_rst_n),
        .dcm_locked          (1'b1),
        .usb_dcm_locked      (1'b1),
        .mem_init_done       (mem_init_done),

        .mem_req             (mem_req),
        .mem_we              (mem_we),
        .mem_burst           (mem_burst),
        .mem_stream          (mem_stream),
        .mem_addr            (mem_addr),
        .mem_wdata           (mem_wdata),
        .mem_wstrb           (mem_wstrb),
        .mem_rdata           (mem_rdata),
        .mem_rdata_hi        (32'd0),
        .mem_rvalid          (mem_rvalid),
        .mem_rvalid_wide     (1'b0),
        .mem_ready           (mem_ready),

        .spi_cs_n            (spi_cs_n),
        .spi_clk             (spi_clk),
        .spi_mosi            (spi_mosi),
        .spi_miso            (spi_miso),

        .button              (button),
        .led_red             (led_red),
        .led_green           (led_green),
        .led_blue            (led_blue),
        .usb_rst_n           (usb_rst_n),
        .uhub_rst_n          (uhub_rst_n),
        .eth_rst_n           (eth_rst_n),

        .uart_txd            (uart_txd),
        .uart_rxd            (uart_rxd),

        .soft_reset_req      (soft_reset_req),
        .lpddr_rd_tap        (lpddr_rd_tap),

        .audio_mclk_in       (1'b0),
        .audio_bclk          (audio_bclk),
        .audio_daclrc        (audio_daclrc),
        .audio_dacdat        (audio_dacdat),
        .audio_adclrc        (audio_adclrc),
        .audio_adcdat        (1'b0),
        .idt_sclk            (idt_sclk),
        .idt_data            (idt_data),
        .idt_strobe          (idt_strobe),
        .mclk_sel_44k1       (mclk_sel_44k1),
        .audio_scl           (audio_scl_w),
        .audio_sda           (audio_sda_w),

        .pix0_clk            (clk_25),
        .pix1_clk            (clk_25),
        .vid0_clk_sel_ext    (vid0_clk_sel_ext),
        .vid0_clk_prog_req   (vid0_clk_prog_req),
        .vid0_clk_prog_m     (vid0_clk_prog_m),
        .vid0_clk_prog_d     (vid0_clk_prog_d),
        .vid0_clk_prog_busy  (1'b0),
        .vid0_clk_locked     (1'b0),
        .vid1_clk_sel_ext    (vid1_clk_sel_ext),
        .vid1_clk_prog_req   (vid1_clk_prog_req),
        .vid1_clk_prog_m     (vid1_clk_prog_m),
        .vid1_clk_prog_d     (vid1_clk_prog_d),
        .vid1_clk_prog_busy  (1'b0),
        .vid1_clk_locked     (1'b0),

        .vga_hsync           (vga_hsync),
        .vga_vsync           (vga_vsync),
        .vga_blank_n         (vga_blank_n),
        .vga_r               (vga_r),
        .vga_g               (vga_g),
        .vga_b               (vga_b),

        .vid1_hsync          (vid1_hsync),
        .vid1_vsync          (vid1_vsync),
        .vid1_de             (vid1_de),
        .vid1_r              (vid1_r),
        .vid1_g              (vid1_g),
        .vid1_b              (vid1_b),

        .usb_cs_n            (usb_cs_n),
        .usb_rd_n            (usb_rd_n),
        .usb_wr_n            (usb_wr_n),
        .usb_irq             (usb_irq),
        .usb_a               (usb_a),
        .usb_d               (usb_d_w),
        .uhub_hs_ind         (1'b1),
        .uhub_scl            (uhub_scl_w),
        .uhub_sda            (uhub_sda_w),
        .ulpi_clk            (1'b0),
        .ulpi_dir            (1'b0),
        .ulpi_nxt            (1'b0),
        .ulpi_stp            (ulpi_stp),
        .ulpi_data           (ulpi_data_w),
        .ulpi_rst_n          (ulpi_rst_n),

        .vga_scl             (vga_scl_w),
        .vga_sda             (vga_sda_w),
        .enc_scl             (enc_scl_w),
        .enc_sda             (enc_sda_w),

        .eth_mdio            (eth_mdio_w),
        .eth_mdc             (eth_mdc),
        .eth_rxd             (4'd0),
        .eth_rxd_hi          (4'd0),
        .eth_rxdv            (1'b0),
        .eth_rxc             (clk_25),
        .eth_rxer            (1'b0),
        .eth_txer            (eth_txer),
        .eth_txc             (clk_25),
        .eth_txen            (eth_txen),
        .eth_txd             (eth_txd),
        .eth_txd_hi          (eth_txd_hi),
        .eth_gtx_clk_in      (1'b0),
        .eth_gtx_clk_out     (eth_gtx_clk_out),
        .eth_col             (1'b0),
        .eth_crs             (1'b0),
        .eth_int_n           (1'b1),
        .eth_link            (1'b1),

        .sim_vga_scl_i       (1'b1),
        .sim_vga_scl_oe_n    (sim_vga_scl_oe_n),
        .sim_vga_sda_i       (1'b1),
        .sim_vga_sda_oe_n    (sim_vga_sda_oe_n),
        .sim_enc_scl_i       (1'b1),
        .sim_enc_scl_oe_n    (sim_enc_scl_oe_n),
        .sim_enc_sda_i       (1'b1),
        .sim_enc_sda_oe_n    (sim_enc_sda_oe_n),
        .sim_audio_scl_i     (1'b1),
        .sim_audio_scl_oe_n  (sim_audio_scl_oe_n),
        .sim_audio_sda_i     (1'b1),
        .sim_audio_sda_oe_n  (sim_audio_sda_oe_n),
        .sim_usb_d_i         (sim_usb_d_i),
        .sim_usb_d_o         (sim_usb_d_o),
        .sim_usb_d_oe        (sim_usb_d_oe),
        .sim_uhub_scl_i      (1'b1),
        .sim_uhub_scl_oe_n   (sim_uhub_scl_oe_n),
        .sim_uhub_sda_i      (1'b1),
        .sim_uhub_sda_oe_n   (sim_uhub_sda_oe_n),
        .sim_ulpi_data_i     (8'd0),
        .sim_ulpi_data_o     (sim_ulpi_data_o),
        .sim_ulpi_data_oe    (sim_ulpi_data_oe),
        .sim_mdio_i          (sim_mdio_i),
        .sim_mdio_o          (sim_mdio_o),
        .sim_mdio_oe         (sim_mdio_oe)
    );

    // -------------------------------------------------------------------------
    // Mobile LPDDR Controller + JEDEC LPDDR Model (32 MB)
    // -------------------------------------------------------------------------
    lpddr_ctrl #(
        .SIM_FAST_INIT (1)
    ) u_lpddr (
        .clk_25        (clk_25),
        .rst_n         (eff_rst_n),
        .clk_100       (clk_100),
        .clk_50        (clk_50),
        .rd_tap        (lpddr_rd_tap),
        .mem_init_done (mem_init_done),
        .mem_req       (mem_req),
        .mem_we        (mem_we),
        .mem_burst     (mem_burst),
        .mem_addr      (mem_addr),
        .mem_wdata     (mem_wdata),
        .mem_wstrb     (mem_wstrb),
        .mem_rdata     (mem_rdata),
        .mem_rvalid    (mem_rvalid),
        .mem_ready     (mem_ready),
        .lpddr_ck_p    (lpddr_ck_p),
        .lpddr_ck_n    (lpddr_ck_n),
        .lpddr_cke     (lpddr_cke),
        .lpddr_ras_n   (lpddr_ras_n),
        .lpddr_cas_n   (lpddr_cas_n),
        .lpddr_we_n    (lpddr_we_n),
        .lpddr_ba      (lpddr_ba),
        .lpddr_a       (lpddr_a),
        .lpddr_dm      (lpddr_dm),
        .lpddr_dq      (lpddr_dq),
        .lpddr_dqs     (lpddr_dqs)
    );

    lpddr_model #(
        .ROW_BITS_SIM (12),
        .CHECK_TREFI  (1)
    ) u_lpddr_mem (
        .lpddr_ck_p  (lpddr_ck_p),
        .lpddr_ck_n  (lpddr_ck_n),
        .lpddr_cke   (lpddr_cke),
        .lpddr_ras_n (lpddr_ras_n),
        .lpddr_cas_n (lpddr_cas_n),
        .lpddr_we_n  (lpddr_we_n),
        .lpddr_ba    (lpddr_ba),
        .lpddr_a     (lpddr_a),
        .lpddr_dm    (lpddr_dm),
        .lpddr_dq    (lpddr_dq),
        .lpddr_dqs   (lpddr_dqs)
    );

    // -------------------------------------------------------------------------
    // Stock 1 MB M25P80 SPI Flash Model
    // -------------------------------------------------------------------------
    m25p80_model #(
        .INIT_HEX     (FLASH_INIT_HEX),
        .FLASH_BYTES  (1048576),
        .SECTOR_BYTES (65536),
        .JEDEC_ID     (24'h202014)
    ) u_flash (
        .spi_cs_n (spi_cs_n),
        .spi_clk  (spi_clk),
        .spi_mosi (spi_mosi),
        .spi_miso (spi_miso)
    );

endmodule
