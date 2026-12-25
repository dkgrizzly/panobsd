// SPDX-License-Identifier: GPL-3.0-or-later
// PanoVNC Panologic G2 Top-Level (XC6SLX150-2 / XC6SLX100-3, 128 MB Dual-Bank DDR2)

`timescale 1ns / 1ps

module panovnc_g2_top (
    input  wire        osc_clk,     // 125 MHz from Marvell 88E1119R CLK125 (Y13)
    input  wire        button,      // Active-low Pano button
    output wire        led_red,     // Active-high RGB LEDs
    output wire        led_green,
    output wire        led_blue,
    output wire        eth_rst_n,   // Permanently HIGH so Y13 keeps 125 MHz

    output wire        spi_cs_n,
    output wire        spi_clk,
    output wire        spi_mosi,
    input  wire        spi_miso,

    output wire        uart_txd,
    input  wire        uart_rxd,

    // Dual-Bank DDR2 Interface A (64 MB, Bank 3)
    output wire        ddr2a_ck_p,
    output wire        ddr2a_ck_n,
    output wire        ddr2a_cke,
    output wire        ddr2a_odt,
    output wire        ddr2a_ras_n,
    output wire        ddr2a_cas_n,
    output wire        ddr2a_we_n,
    output wire [2:0]  ddr2a_ba,
    output wire [12:0] ddr2a_a,
    output wire [1:0]  ddr2a_dm,
    inout  wire [15:0] ddr2a_dq,
    inout  wire [1:0]  ddr2a_dqs_p,
    inout  wire [1:0]  ddr2a_dqs_n,

    // Dual-Bank DDR2 Interface B (64 MB, Bank 1)
    output wire        ddr2b_ck_p,
    output wire        ddr2b_ck_n,
    output wire        ddr2b_cke,
    output wire        ddr2b_odt,
    output wire        ddr2b_ras_n,
    output wire        ddr2b_cas_n,
    output wire        ddr2b_we_n,
    output wire [2:0]  ddr2b_ba,
    output wire [12:0] ddr2b_a,
    output wire [1:0]  ddr2b_dm,
    inout  wire [15:0] ddr2b_dq,
    inout  wire [1:0]  ddr2b_dqs_p,
    inout  wire [1:0]  ddr2b_dqs_n,

    // Display Output (Chrontel CH7301C Common I2C & Primary DVI0 / Micro-HDMI DVI1)
    inout  wire        enc_scl,
    inout  wire        enc_sda,
    inout  wire        vga_scl,
    inout  wire        vga_sda,
    inout  wire        audio_scl,
    inout  wire        audio_sda,
    output wire        audio_bclk,
    output wire        audio_adclrc,
    input  wire        audio_adcdat,
    output wire        audio_daclrc,
    output wire        audio_dacdat,
    output wire        audio_mclk,

    output wire        dvi0_hsync,
    output wire        dvi0_vsync,
    output wire        dvi0_de,
    output wire        dvi0_clk_p,
    output wire        dvi0_clk_n,
    output wire [11:0] dvi0_data,
    output wire        dvi0_reset_n,

    output wire        dvi1_hsync,
    output wire        dvi1_vsync,
    output wire        dvi1_de,
    output wire        dvi1_clk_p,
    output wire [11:0] dvi1_data,
    output wire        dvi1_reset_n,

    // USB Host PHY (SMSC USB3300 ULPI) & 4-Port Hub (SMSC USB2514)
    input  wire        ulpi_clk,
    input  wire        ulpi_dir,
    input  wire        ulpi_nxt,
    output wire        ulpi_stp,
    inout  wire [7:0]  ulpi_data,
    output wire        usb_reset,
    output wire        uhub_reset_n,
    output wire        uhub_clkin,

    // Gigabit GMII/MII Ethernet PHY (Marvell 88E1119R; eth_rst_n held HIGH above)
    input  wire        eth_int_n,
    output wire        eth_mdc,
    inout  wire        eth_mdio,
    output wire        eth_gtx_clk,
    input  wire        eth_txc,
    output wire        eth_txen,
    output wire        eth_txer,
    output wire [7:0]  eth_txd,
    input  wire        eth_rxc,
    input  wire        eth_rxdv,
    input  wire        eth_rxer,
    input  wire [7:0]  eth_rxd,
    input  wire        eth_col,
    input  wire        eth_crs
);

    // Hold Marvell 88E1119R hardware reset deasserted so Y13 remains clocked at 125 MHz
    assign eth_rst_n = 1'b1;

    wire clk_125, clk_100, clk_100_90, clk_50, clk_25, clk_25_90, clk_24;
    wire pll_locked, usb_pll_locked, rst_n;
    wire soft_reset_req;

    reg soft_rst_n = 1'b1;
    always @(posedge clk_50) begin
        soft_rst_n <= ~soft_reset_req;
    end
    wire soc_rst_n = rst_n && soft_rst_n;

    g2_clock_reset u_g2_clk (
        .osc_125_in     (osc_clk),
        .ext_rst_n      (1'b1),
        .clk_125        (clk_125),
        .clk_100        (clk_100),
        .clk_100_90     (clk_100_90),
        .clk_50         (clk_50),
        .clk_25         (clk_25),
        .clk_25_90      (clk_25_90),
        .clk_24         (clk_24),
        .pll_locked     (pll_locked),
        .usb_pll_locked (usb_pll_locked),
        .rst_n          (rst_n)
    );

    wire        mem_init_done;
    wire        mem_req, mem_we, mem_burst, mem_rvalid, mem_rvalid_wide, mem_ready;
    wire [1:0]  mem_stream;
    wire [26:2] mem_addr;
    wire [31:0] mem_wdata, mem_rdata, mem_rdata_hi;
    wire [3:0]  mem_wstrb;
    wire [2:0]  ddr2_rd_tap;
    wire        usb_rst_n_unused, soc_eth_rst_n_unused, ulpi_rst_n_unused;
    wire        isp_cs_unused, isp_rd_unused, isp_wr_unused;
    wire [17:1] isp_a_unused;
    wire [15:0] isp_d_unused;
    wire        uhub_scl_unused, uhub_sda_unused;

    // Keep USB3300 Pin 9 RESET deasserted HIGH->LOW (active-HIGH RESET) so 60 MHz ulpi_clk runs
    assign usb_reset = 1'b0;

`ifdef SIMULATION
    assign uhub_clkin     = clk_24;
    wire   ulpi_clk_60g   = ulpi_clk;
    wire   ulpi_pll_60_ok = usb_pll_locked;
`else
    ODDR2 #(.DDR_ALIGNMENT("NONE"), .INIT(1'b0), .SRTYPE("SYNC")) u_oddr_uhub (
        .Q(uhub_clkin), .C0(clk_24), .C1(~clk_24), .CE(1'b1), .D0(1'b1), .D1(1'b0), .R(1'b0), .S(1'b0)
    );

    reg [16:0] ulpi_pll_hold = 17'd0;
    always @(posedge clk_50) begin
        if (!usb_pll_locked)
            ulpi_pll_hold <= 17'd0;
        else if (ulpi_pll_hold != 17'd100000)
            ulpi_pll_hold <= ulpi_pll_hold + 17'd1;
    end
    wire ulpi_pll_rst = (ulpi_pll_hold != 17'd100000);

    wire ulpi_clk_ibuf, ulpi_clk_pll, ulpi_clk_60g, ulpi_pll_60_ok;
    IBUFG u_ibufg_ulpi (.I(ulpi_clk), .O(ulpi_clk_ibuf));
    PLL_BASE #(
        .BANDWIDTH          ("OPTIMIZED"),
        .CLK_FEEDBACK       ("CLKOUT0"),
        .COMPENSATION       ("SOURCE_SYNCHRONOUS"),
        .DIVCLK_DIVIDE      (1),
        .CLKFBOUT_MULT      (1),
        .CLKFBOUT_PHASE     (0.000),
        .CLKOUT0_DIVIDE     (13),
        .CLKOUT0_PHASE      (0.000),
        .CLKOUT0_DUTY_CYCLE (0.500),
        .CLKIN_PERIOD       (16.666),
        .REF_JITTER         (0.010)
    ) u_pll_ulpi (
        .CLKFBOUT (),
        .CLKOUT0  (ulpi_clk_pll),
        .CLKOUT1  (), .CLKOUT2  (), .CLKOUT3  (), .CLKOUT4  (), .CLKOUT5  (),
        .LOCKED   (ulpi_pll_60_ok),
        .RST      (ulpi_pll_rst),
        .CLKFBIN  (ulpi_clk_60g),
        .CLKIN    (ulpi_clk_ibuf)
    );
    BUFG u_bufg_ulpi (.I(ulpi_clk_pll), .O(ulpi_clk_60g));
`endif

    ddr2_ctrl #(
        .SIM_FAST_INIT (0),
        .MEM_ADDR_W    (27)
    ) u_ddr2 (
        .clk_50        (clk_50),
        .clk_100       (clk_100),
        .clk_100_90    (clk_100_90),
        .rst_n         (soc_rst_n),
        .rd_tap        (ddr2_rd_tap),
        .mem_init_done (mem_init_done),
        .mem_req         (mem_req),
        .mem_we          (mem_we),
        .mem_burst       (mem_burst),
        .mem_stream      (mem_stream),
        .mem_addr        (mem_addr),
        .mem_wdata       (mem_wdata),
        .mem_wstrb       (mem_wstrb),
        .mem_rdata       (mem_rdata),
        .mem_rdata_hi    (mem_rdata_hi),
        .mem_rvalid      (mem_rvalid),
        .mem_rvalid_wide (mem_rvalid_wide),
        .mem_ready       (mem_ready),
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

`ifdef SYS_ID_G2C
    localparam [31:0] BOARD_SYS_ID = 32'h5056_0102;
`else
    localparam [31:0] BOARD_SYS_ID = 32'h5056_0002;
`endif

    wire        vid0_clk_sel_ext, vid0_clk_prog_req, vid0_clk_prog_busy, vid0_clk_locked;
    wire [7:0]  vid0_clk_prog_m, vid0_clk_prog_d;
    wire        pix0_clk, pix0_clk_90;

    wire        vid1_clk_sel_ext, vid1_clk_prog_req, vid1_clk_prog_busy, vid1_clk_locked;
    wire [7:0]  vid1_clk_prog_m, vid1_clk_prog_d;
    wire        pix1_clk, pix1_clk_90;

    wire        idt_sclk_unused, idt_data_unused, idt_strobe_unused;
    wire        mclk_sel_44k1, audio_mclk_bufg, aud_clk_locked_unused;

    wire        vga_hsync, vga_vsync, vga_blank_n;
    wire [7:0]  vga_r, vga_g, vga_b;
    wire        vid1_hsync, vid1_vsync, vid1_de;
    wire [7:0]  vid1_r, vid1_g, vid1_b;
    wire        dvi1_clk_n_unused;

    g2_video_clkgen u_g2_vid0_clk (
        .clk_50     (clk_50),
        .rst_n      (soc_rst_n),
        .clk_25     (clk_25),
        .clk_25_90  (clk_25_90),
        .sel_dyn    (vid0_clk_sel_ext),
        .prog_req   (vid0_clk_prog_req),
        .prog_m     (vid0_clk_prog_m),
        .prog_d     (vid0_clk_prog_d),
        .prog_busy  (vid0_clk_prog_busy),
        .locked     (vid0_clk_locked),
        .pix_clk    (pix0_clk),
        .pix_clk_90 (pix0_clk_90)
    );

    assign pix1_clk     = pix0_clk;
    assign pix1_clk_90  = pix0_clk_90;
    assign vid1_clk_prog_busy = 1'b0;
    assign vid1_clk_locked    = vid0_clk_locked;

    dvi_ch7301_tx #(
        .HAS_CLK_N (1)
    ) u_ch7301_0 (
        .pix_clk     (pix0_clk),
        .pix_clk_90  (pix0_clk_90),
        .rst_n       (soc_rst_n),
        .hsync_in    (vga_hsync),
        .vsync_in    (vga_vsync),
        .de_in       (vga_blank_n),
        .r_in        (vga_r),
        .g_in        (vga_g),
        .b_in        (vga_b),
        .dvi_hsync   (dvi0_hsync),
        .dvi_vsync   (dvi0_vsync),
        .dvi_de      (dvi0_de),
        .dvi_clk_p   (dvi0_clk_p),
        .dvi_clk_n   (dvi0_clk_n),
        .dvi_data    (dvi0_data),
        .dvi_reset_n (dvi0_reset_n)
    );

    // Hardware-mirrored Head 0 -> DVI1 (Micro-HDMI) with zero extra DDR2 DMA bandwidth
    dvi_ch7301_tx #(
        .HAS_CLK_N (0)
    ) u_ch7301_1 (
        .pix_clk     (pix0_clk),
        .pix_clk_90  (pix0_clk_90),
        .rst_n       (soc_rst_n),
        .hsync_in    (vga_hsync),
        .vsync_in    (vga_vsync),
        .de_in       (vga_blank_n),
        .r_in        (vga_r),
        .g_in        (vga_g),
        .b_in        (vga_b),
        .dvi_hsync   (dvi1_hsync),
        .dvi_vsync   (dvi1_vsync),
        .dvi_de      (dvi1_de),
        .dvi_clk_p   (dvi1_clk_p),
        .dvi_clk_n   (dvi1_clk_n_unused),
        .dvi_data    (dvi1_data),
        .dvi_reset_n (dvi1_reset_n)
    );

    g2_audio_clkgen u_g2_aud_clk (
        .clk_25          (clk_25),
        .rst_n           (soc_rst_n),
        .mclk_sel_44k1   (mclk_sel_44k1),
        .audio_mclk_bufg (audio_mclk_bufg),
        .locked          (aud_clk_locked_unused)
    );

`ifdef SIMULATION
    assign audio_mclk = audio_mclk_bufg;
`else
    ODDR2 #(.DDR_ALIGNMENT("NONE"), .INIT(1'b0), .SRTYPE("SYNC")) u_oddr_mclk (
        .Q(audio_mclk), .C0(audio_mclk_bufg), .C1(~audio_mclk_bufg), .CE(1'b1), .D0(1'b1), .D1(1'b0), .R(1'b0), .S(1'b0)
    );
`endif

    panovnc_soc #(
        .BOOT_INIT_HEX     ("build/boot.hex"),
        .CLK_MHZ           (8'd50),
        .SYS_ID_VAL        (BOARD_SYS_ID),
        .BTN_ACTIVE_LOW    (1),
        .LED_ACTIVE_LOW    (0),
        .MEM_ADDR_W        (27),
        .INTERNAL_MCLK_SEL (1),
        .DUAL_HEAD         (1),
        .USB_MODE_ULPI     (1),
        .ETH_SUPPORT_GMII  (1),
        .CRYPTO_ENABLE_AES_DEC (0),
        .CRYPTO_ENABLE_CHACHA  (0),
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
        .rst_n              (soc_rst_n),
        .dcm_locked         (pll_locked),
        .usb_dcm_locked     (usb_pll_locked && ulpi_pll_60_ok),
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
        .uhub_rst_n         (uhub_reset_n),
        .eth_rst_n          (soc_eth_rst_n_unused),
        .uart_txd           (uart_txd),
        .uart_rxd           (uart_rxd),
        .soft_reset_req     (soft_reset_req),
        .lpddr_rd_tap       (ddr2_rd_tap),
        .audio_mclk_in      (audio_mclk_bufg),
        .audio_bclk         (audio_bclk),
        .audio_daclrc       (audio_daclrc),
        .audio_dacdat       (audio_dacdat),
        .audio_adclrc       (audio_adclrc),
        .audio_adcdat       (audio_adcdat),
        .idt_sclk           (idt_sclk_unused),
        .idt_data           (idt_data_unused),
        .idt_strobe         (idt_strobe_unused),
        .mclk_sel_44k1      (mclk_sel_44k1),
        .audio_scl          (audio_scl),
        .audio_sda          (audio_sda),
        .pix0_clk           (pix0_clk),
        .pix1_clk           (pix1_clk),
        .vid0_clk_sel_ext   (vid0_clk_sel_ext),
        .vid0_clk_prog_req  (vid0_clk_prog_req),
        .vid0_clk_prog_m    (vid0_clk_prog_m),
        .vid0_clk_prog_d    (vid0_clk_prog_d),
        .vid0_clk_prog_busy (vid0_clk_prog_busy),
        .vid0_clk_locked    (vid0_clk_locked),
        .vid1_clk_sel_ext   (vid1_clk_sel_ext),
        .vid1_clk_prog_req  (vid1_clk_prog_req),
        .vid1_clk_prog_m    (vid1_clk_prog_m),
        .vid1_clk_prog_d    (vid1_clk_prog_d),
        .vid1_clk_prog_busy (vid1_clk_prog_busy),
        .vid1_clk_locked    (vid1_clk_locked),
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
        .usb_cs_n           (isp_cs_unused),
        .usb_rd_n           (isp_rd_unused),
        .usb_wr_n           (isp_wr_unused),
        .usb_irq            (1'b0),
        .usb_a              (isp_a_unused),
        .usb_d              (isp_d_unused),
        .uhub_hs_ind        (1'b1),
        .uhub_scl           (uhub_scl_unused),
        .uhub_sda           (uhub_sda_unused),
        .ulpi_clk           (ulpi_clk_60g),
        .ulpi_dir           (ulpi_dir),
        .ulpi_nxt           (ulpi_nxt),
        .ulpi_stp           (ulpi_stp),
        .ulpi_data          (ulpi_data),
        .ulpi_rst_n         (ulpi_rst_n_unused),
        .vga_scl            (vga_scl),
        .vga_sda            (vga_sda),
        .enc_scl            (enc_scl),
        .enc_sda            (enc_sda),
        .eth_mdio           (eth_mdio),
        .eth_mdc            (eth_mdc),
        .eth_rxd            (eth_rxd[3:0]),
        .eth_rxd_hi         (eth_rxd[7:4]),
        .eth_rxdv           (eth_rxdv),
        .eth_rxc            (eth_rxc),
        .eth_rxer           (eth_rxer),
        .eth_txer           (eth_txer),
        .eth_txc            (eth_txc),
        .eth_txen           (eth_txen),
        .eth_txd            (eth_txd[3:0]),
        .eth_txd_hi         (eth_txd[7:4]),
        .eth_gtx_clk_in     (clk_125),
        .eth_gtx_clk_out    (eth_gtx_clk),
        .eth_col            (eth_col),
        .eth_crs            (eth_crs),
        .eth_int_n          (eth_int_n),
        .eth_link           (1'b1)
    );

endmodule
