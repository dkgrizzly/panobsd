// SPDX-License-Identifier: GPL-3.0-or-later
// PanoVNC Milestone 2 Verilator G2 SoC Simulation Top (panovnc_soc + 128 MB ddr2_ctrl + ddr2_model)

`timescale 1ns / 1ps

module soc_g2_sim_top #(
    parameter        BOOT_INIT_HEX     = "build/boot.hex",
    parameter        FLASH_INIT_HEX    = "build/flash_sim_g2.hex",
    parameter integer SIM_ULPI_HS_MODEL = 0
) (
    input  wire clk_50,
    input  wire clk_100,
    input  wire rst_n,
    input  wire button,
    input  wire       uart_rxd,
    output wire       led_red,
    output wire       led_green,
    output wire       led_blue,
    output wire       eth_rst_n,
    output wire       uart_txd,
    output wire       vga_hsync,
    output wire       vga_vsync,
    output wire       vga_blank_n,
    output wire [7:0] vga_r,
    output wire [7:0] vga_g,
    output wire [7:0] vga_b,
    output wire       vid1_hsync,
    output wire       vid1_vsync,
    output wire       vid1_de,
    output wire [7:0] vid1_r,
    output wire [7:0] vid1_g,
    output wire [7:0] vid1_b,
    output wire       audio_bclk,
    output wire       audio_daclrc,
    output wire       audio_dacdat,
    output wire       audio_adclrc
);

    assign eth_rst_n = 1'b1;

    wire        mem_init_done;
    wire        mem_req, mem_we, mem_burst, mem_rvalid, mem_rvalid_wide, mem_ready;
    wire [1:0]  mem_stream;
    wire [26:2] mem_addr;
    wire [31:0] mem_wdata, mem_rdata, mem_rdata_hi;
    wire [3:0]  mem_wstrb;
    wire        spi_cs_n, spi_clk, spi_mosi, spi_miso;
    wire        usb_rst_n_unused, uhub_rst_n_unused, soc_eth_rst_n_unused, soft_reset_req;
    wire [2:0]  ddr2_rd_tap;

    wire        idt_sclk, idt_data, idt_strobe, mclk_sel_44k1;
    wire        audio_scl_unused = 1'b1, audio_sda_unused = 1'b1;
    wire        vga_scl_unused   = 1'b1, vga_sda_unused   = 1'b1;
    wire        enc_scl_unused   = 1'b1, enc_sda_unused   = 1'b1;
    wire        audio_scl_oe, audio_sda_oe, vga_scl_oe, vga_sda_oe, enc_scl_oe, enc_sda_oe;
    wire        vid0_clk_sel_ext, vid0_clk_prog_req, vid1_clk_sel_ext, vid1_clk_prog_req;
    wire [7:0]  vid0_clk_prog_m, vid0_clk_prog_d, vid1_clk_prog_m, vid1_clk_prog_d;
    wire        usb_cs_n, usb_rd_n, usb_wr_n, uhub_scl_oe, uhub_sda_oe, usb_d_oe;
    wire [17:1] usb_a;
    wire [15:0] usb_d_o, usb_d_unused;
    wire        uhub_scl_unused, uhub_sda_unused;
    wire        ulpi_stp, ulpi_rst_n, ulpi_data_oe;
    wire [7:0]  ulpi_data_o, ulpi_data_unused;
    wire        eth_mdio_unused, eth_mdc_unused, eth_txer_unused, eth_txen_unused;
    wire [3:0]  eth_txd_unused, eth_txd_hi_unused;
    wire        eth_gtx_clk_out_unused, sim_mdio_o, sim_mdio_oe;

    wire        ddr2a_ck_p, ddr2a_ck_n, ddr2a_cke, ddr2a_odt;
    wire        ddr2a_ras_n, ddr2a_cas_n, ddr2a_we_n;
    wire [2:0]  ddr2a_ba;
    wire [12:0] ddr2a_a;
    wire [1:0]  ddr2a_dm;
    wire [15:0] ddr2a_dq;
    wire [1:0]  ddr2a_dqs_p, ddr2a_dqs_n;

    wire        ddr2b_ck_p, ddr2b_ck_n, ddr2b_cke, ddr2b_odt;
    wire        ddr2b_ras_n, ddr2b_cas_n, ddr2b_we_n;
    wire [2:0]  ddr2b_ba;
    wire [12:0] ddr2b_a;
    wire [1:0]  ddr2b_dm;
    wire [15:0] ddr2b_dq;
    wire [1:0]  ddr2b_dqs_p, ddr2b_dqs_n;

    reg clk_25_div = 1'b0;
    reg clk_12m5   = 1'b0;
    always @(posedge clk_50) begin
        clk_25_div <= ~clk_25_div;
        if (clk_25_div)
            clk_12m5 <= ~clk_12m5;
    end

    panovnc_soc #(
        .BOOT_INIT_HEX     (BOOT_INIT_HEX),
        .CLK_MHZ           (8'd50),
        .SYS_ID_VAL        (32'h5056_0002),
        .BTN_ACTIVE_LOW    (1),
        .LED_ACTIVE_LOW    (0),
        .MEM_ADDR_W        (27),
        .INTERNAL_MCLK_SEL (1),
        .DUAL_HEAD         (1),
        .USB_MODE_ULPI     (1),
        .SIM_FAST_CHIRP    (SIM_ULPI_HS_MODEL),
        .ETH_SUPPORT_GMII  (1),
        .CRYPTO_ENABLE_AES_DEC (1),
        .CRYPTO_ENABLE_CHACHA  (1),
        .WIDE_DMA              (1),
        .BOOT_ADDR_BITS        (10),
        .DCACHE_INDEX_BITS     (10),
        .ENABLE_L2             (1),
        .L2_INDEX_BITS         (13),
        .TLB_ENTRIES           (64),
        .TLB_IDX_W             (6),
        .AUD_FIFO_ADDR_W       (11),
        .VID_FIFO_ADDR_W       (12),
        .ETH_RX_RING_BITS      (4),
        .ETH_TX_RING_BITS      (2)
    ) u_soc (
        .clk                (clk_50),
        .rst_n              (rst_n),
        .dcm_locked         (1'b1),
        .usb_dcm_locked     (1'b1),
        .mem_init_done      (mem_init_done),
        .mem_req            (mem_req),
        .mem_we             (mem_we),
        .mem_burst          (mem_burst),
        .mem_stream         (mem_stream),
        .mem_addr           (mem_addr),
        .mem_wdata          (mem_wdata),
        .mem_wstrb          (mem_wstrb),
        .mem_rdata          (mem_rdata),
        .mem_rdata_hi       (mem_rdata_hi),
        .mem_rvalid         (mem_rvalid),
        .mem_rvalid_wide    (mem_rvalid_wide),
        .mem_ready          (mem_ready),
        .spi_cs_n           (spi_cs_n),
        .spi_clk            (spi_clk),
        .spi_mosi           (spi_mosi),
        .spi_miso           (spi_miso),
        .button             (button),
        .led_red            (led_red),
        .led_green          (led_green),
        .led_blue           (led_blue),
        .usb_rst_n          (usb_rst_n_unused),
        .uhub_rst_n         (uhub_rst_n_unused),
        .eth_rst_n          (soc_eth_rst_n_unused),
        .uart_txd           (uart_txd),
        .uart_rxd           (uart_rxd),
        .soft_reset_req     (soft_reset_req),
        .lpddr_rd_tap       (ddr2_rd_tap),
        .audio_mclk_in      (clk_12m5),
        .audio_bclk         (audio_bclk),
        .audio_daclrc       (audio_daclrc),
        .audio_dacdat       (audio_dacdat),
        .audio_adclrc       (audio_adclrc),
        .audio_adcdat       (1'b0),
        .idt_sclk           (idt_sclk),
        .idt_data           (idt_data),
        .idt_strobe         (idt_strobe),
        .mclk_sel_44k1      (mclk_sel_44k1),
        .audio_scl          (audio_scl_unused),
        .audio_sda          (audio_sda_unused),
        .pix0_clk           (clk_25_div),
        .pix1_clk           (clk_25_div),
        .vid0_clk_sel_ext   (vid0_clk_sel_ext),
        .vid0_clk_prog_req  (vid0_clk_prog_req),
        .vid0_clk_prog_m    (vid0_clk_prog_m),
        .vid0_clk_prog_d    (vid0_clk_prog_d),
        .vid0_clk_prog_busy (1'b0),
        .vid0_clk_locked    (1'b1),
        .vid1_clk_sel_ext   (vid1_clk_sel_ext),
        .vid1_clk_prog_req  (vid1_clk_prog_req),
        .vid1_clk_prog_m    (vid1_clk_prog_m),
        .vid1_clk_prog_d    (vid1_clk_prog_d),
        .vid1_clk_prog_busy (1'b0),
        .vid1_clk_locked    (1'b1),
        .vga_hsync          (vga_hsync),
        .vga_vsync          (vga_vsync),
        .vga_blank_n        (vga_blank_n),
        .vga_r              (vga_r),
        .vga_g              (vga_g),
        .vga_b              (vga_b),
        .vid1_hsync         (vid1_hsync),
        .vid1_vsync         (vid1_vsync),
        .vid1_de            (vid1_de),
        .vid1_r             (vid1_r),
        .vid1_g             (vid1_g),
        .vid1_b             (vid1_b),
        .usb_cs_n           (usb_cs_n),
        .usb_rd_n           (usb_rd_n),
        .usb_wr_n           (usb_wr_n),
        .usb_irq            (1'b0),
        .usb_a              (usb_a),
        .usb_d              (usb_d_unused),
        .uhub_hs_ind        (1'b0),
        .uhub_scl           (uhub_scl_unused),
        .uhub_sda           (uhub_sda_unused),
        .ulpi_clk           (clk_50),
        .ulpi_dir           (ulpi_dir_in),
        .ulpi_nxt           (ulpi_nxt_in),
        .ulpi_stp           (ulpi_stp),
        .ulpi_data          (ulpi_data_unused),
        .ulpi_rst_n         (ulpi_rst_n),
        .vga_scl            (vga_scl_unused),
        .vga_sda            (vga_sda_unused),
        .enc_scl            (enc_scl_unused),
        .enc_sda            (enc_sda_unused),
        .sim_vga_scl_i      (1'b1),
        .sim_vga_scl_oe_n   (vga_scl_oe),
        .sim_vga_sda_i      (1'b1),
        .sim_vga_sda_oe_n   (vga_sda_oe),
        .sim_enc_scl_i      (1'b1),
        .sim_enc_scl_oe_n   (enc_scl_oe),
        .sim_enc_sda_i      (1'b1),
        .sim_enc_sda_oe_n   (enc_sda_oe),
        .sim_audio_scl_i    (1'b1),
        .sim_audio_scl_oe_n (audio_scl_oe),
        .sim_audio_sda_i    (1'b1),
        .sim_audio_sda_oe_n (audio_sda_oe),
        .sim_usb_d_i        (16'd0),
        .sim_usb_d_o        (usb_d_o),
        .sim_usb_d_oe       (usb_d_oe),
        .sim_uhub_scl_i     (1'b1),
        .sim_uhub_scl_oe_n  (uhub_scl_oe),
        .sim_uhub_sda_i     (1'b1),
        .sim_uhub_sda_oe_n  (uhub_sda_oe),
        .sim_ulpi_data_i    (ulpi_data_in),
        .sim_ulpi_data_o    (ulpi_data_o),
        .sim_ulpi_data_oe   (ulpi_data_oe),
        .eth_mdio           (eth_mdio_unused),
        .eth_mdc            (eth_mdc_unused),
        .eth_rxd            (4'd0),
        .eth_rxd_hi         (4'd0),
        .eth_rxdv           (1'b0),
        .eth_rxc            (1'b0),
        .eth_rxer           (1'b0),
        .eth_txer           (eth_txer_unused),
        .eth_txc            (1'b0),
        .eth_txen           (eth_txen_unused),
        .eth_txd            (eth_txd_unused),
        .eth_txd_hi         (eth_txd_hi_unused),
        .eth_gtx_clk_in     (1'b0),
        .eth_gtx_clk_out    (eth_gtx_clk_out_unused),
        .eth_col            (1'b0),
        .eth_crs            (1'b0),
        .eth_int_n          (1'b1),
        .eth_link           (1'b1),
        .sim_mdio_i         (1'b1),
        .sim_mdio_o         (sim_mdio_o),
        .sim_mdio_oe        (sim_mdio_oe)
    );

    wire       ulpi_dir_in;
    wire       ulpi_nxt_in;
    wire [7:0] ulpi_data_in;
`ifdef SIM_ULPI_HS_MODEL
    ulpi_hs_hub_model u_ulpi_hs_model (
        .ulpi_clk    (clk_50),
        .rst_n       (ulpi_rst_n),
        .ulpi_dir    (ulpi_dir_in),
        .ulpi_nxt    (ulpi_nxt_in),
        .ulpi_stp    (ulpi_stp),
        .ulpi_data_i (ulpi_data_o),
        .ulpi_data_o (ulpi_data_in)
    );
`else
    assign ulpi_dir_in  = 1'b0;
    assign ulpi_nxt_in  = 1'b0;
    assign ulpi_data_in = 8'd0;
`endif

    ddr2_ctrl #(
        .SIM_FAST_INIT (1),
        .MEM_ADDR_W    (27)
    ) u_ddr2 (
        .clk_50        (clk_50),
        .clk_100       (clk_100),
        .clk_100_90    (1'b0),
        .rst_n         (rst_n),
        .rd_tap        (ddr2_rd_tap),
        .mem_init_done (mem_init_done),
        .mem_req       (mem_req),
        .mem_we        (mem_we),
        .mem_burst     (mem_burst),
        .mem_stream    (mem_stream),
        .mem_addr      (mem_addr),
        .mem_wdata     (mem_wdata),
        .mem_wstrb     (mem_wstrb),
        .mem_rdata     (mem_rdata),
        .mem_rdata_hi  (mem_rdata_hi),
        .mem_rvalid    (mem_rvalid),
        .mem_rvalid_wide(mem_rvalid_wide),
        .mem_ready     (mem_ready),
        .ddr2a_ck_p    (ddr2a_ck_p),  .ddr2a_ck_n  (ddr2a_ck_n),
        .ddr2a_cke     (ddr2a_cke),   .ddr2a_odt   (ddr2a_odt),
        .ddr2a_ras_n   (ddr2a_ras_n), .ddr2a_cas_n (ddr2a_cas_n),
        .ddr2a_we_n    (ddr2a_we_n),  .ddr2a_ba    (ddr2a_ba),
        .ddr2a_a       (ddr2a_a),     .ddr2a_dm    (ddr2a_dm),
        .ddr2a_dq      (ddr2a_dq),    .ddr2a_dqs_p (ddr2a_dqs_p), .ddr2a_dqs_n (ddr2a_dqs_n),
        .ddr2b_ck_p    (ddr2b_ck_p),  .ddr2b_ck_n  (ddr2b_ck_n),
        .ddr2b_cke     (ddr2b_cke),   .ddr2b_odt   (ddr2b_odt),
        .ddr2b_ras_n   (ddr2b_ras_n), .ddr2b_cas_n (ddr2b_cas_n),
        .ddr2b_we_n    (ddr2b_we_n),  .ddr2b_ba    (ddr2b_ba),
        .ddr2b_a       (ddr2b_a),     .ddr2b_dm    (ddr2b_dm),
        .ddr2b_dq      (ddr2b_dq),    .ddr2b_dqs_p (ddr2b_dqs_p), .ddr2b_dqs_n (ddr2b_dqs_n)
    );

    ddr2_model #(
        .ROW_BITS_SIM (13),
        .CHECK_TREFI  (0)
    ) u_dram_a (
        .ck_p  (ddr2a_ck_p), .ck_n  (ddr2a_ck_n), .cke  (ddr2a_cke), .odt   (ddr2a_odt),
        .ras_n (ddr2a_ras_n), .cas_n (ddr2a_cas_n), .we_n (ddr2a_we_n),
        .ba    (ddr2a_ba),   .a     (ddr2a_a),    .dm   (ddr2a_dm),   .dq    (ddr2a_dq),
        .dqs_p (ddr2a_dqs_p), .dqs_n (ddr2a_dqs_n)
    );

    ddr2_model #(
        .ROW_BITS_SIM (13),
        .CHECK_TREFI  (0)
    ) u_dram_b (
        .ck_p  (ddr2b_ck_p), .ck_n  (ddr2b_ck_n), .cke  (ddr2b_cke), .odt   (ddr2b_odt),
        .ras_n (ddr2b_ras_n), .cas_n (ddr2b_cas_n), .we_n (ddr2b_we_n),
        .ba    (ddr2b_ba),   .a     (ddr2b_a),    .dm   (ddr2b_dm),   .dq    (ddr2b_dq),
        .dqs_p (ddr2b_dqs_p), .dqs_n (ddr2b_dqs_n)
    );

    m25p80_model #(
        .INIT_HEX     (FLASH_INIT_HEX),
        .FLASH_BYTES  (16777216),
        .SECTOR_BYTES (262144),
        .JEDEC_ID     (24'h202018)
    ) u_flash (
        .spi_cs_n (spi_cs_n),
        .spi_clk  (spi_clk),
        .spi_mosi (spi_mosi),
        .spi_miso (spi_miso)
    );

endmodule
