// SPDX-License-Identifier: GPL-3.0-or-later
// PanoVNC Panologic G1 Hardware Top-Level (XC3S1600E-5FGG320C, 32 MB Mobile LPDDR)

`timescale 1ns / 1ps

module panovnc_top (
    input  wire        osc_clk,
    input  wire        button,
    output wire        led_red,
    output wire        led_green,
    output wire        led_blue,

    output wire        spi_cs_n,
    output wire        spi_clk,
    output wire        spi_mosi,
    input  wire        spi_miso,

    output wire        uart_txd,
    input  wire        uart_rxd,

    // Mobile LPDDR SDRAM (MT46H8M32LFB5-6, 32 MB)
    output wire        lpddr_ck_p,
    output wire        lpddr_ck_n,
    output wire        lpddr_cke,
    output wire        lpddr_ras_n,
    output wire        lpddr_cas_n,
    output wire        lpddr_we_n,
    output wire [1:0]  lpddr_ba,
    output wire [11:0] lpddr_a,
    output wire [3:0]  lpddr_dm,
    inout  wire [31:0] lpddr_dq,
    inout  wire [3:0]  lpddr_dqs,

    // IDT ICS307M Programmable Clock Synthesizer (Dedicated to VGA Pixel Clock)
    output wire        idt_sclk,
    output wire        idt_strobe,
    output wire        idt_data,
    output wire        idt_iclk,
    input  wire        idt_clk1,

    // VGA Out (TI THS8135 Video DAC + DDC EDID 0x50)
    output wire        vga_clk,
    output wire        vga_blank_n,
    output wire        vga_vsync,
    output wire        vga_hsync,
    output wire [7:0]  vga_r,
    output wire [7:0]  vga_g,
    output wire [7:0]  vga_b,
    inout  wire        vga_scl,
    inout  wire        vga_sda,
    inout  wire        audio_scl,
    inout  wire        audio_sda,

    // USB Host (NXP ISP1760BE) & Hub (SMSC USB2513)
    output wire        usb_cs_n,
    output wire        usb_rd_n,
    output wire        usb_wr_n,
    input  wire        usb_irq,
    output wire        usb_reset_n,
    output wire        usb_clkin,
    output wire [17:1] usb_a,
    inout  wire [15:0] usb_d,
    output wire        uhub_clkin,
    inout  wire        uhub_sda,
    inout  wire        uhub_scl,
    output wire        uhub_reset_n,
    input  wire        uhub_hs_ind,

    // 10/100 MII Ethernet PHY (Micrel KSZ8721BL)
    inout  wire        eth_mdio,
    output wire        eth_mdc,
    input  wire [3:0]  eth_rxd,
    input  wire        eth_rxdv,
    input  wire        eth_rxc,
    input  wire        eth_rxer,
    output wire        eth_txer,
    input  wire        eth_txc,
    output wire        eth_txen,
    output wire [3:0]  eth_txd,
    input  wire        eth_col,
    input  wire        eth_crs,
    input  wire        eth_int_n,
    input  wire        eth_link,
    output wire        eth_refclk,
    output wire        eth_rst_n
);

    wire clk_100, clk_50, clk_25, clk_24;
    wire dcm_locked, usb_dcm_locked, rst_n;
    wire soft_reset_req;

    reg soft_rst_n = 1'b1;
    always @(posedge clk_25) begin
        soft_rst_n <= ~soft_reset_req;
    end
    wire soc_rst_n = rst_n && soft_rst_n;

    wire clk_100_in;
`ifdef SIMULATION
    assign clk_100_in = osc_clk;
`else
    IBUFG u_ibufg_osc (.I(osc_clk), .O(clk_100_in));
`endif

    clock_reset_gen u_clk_rst (
        .clk_100_in     (clk_100_in),
        .ext_rst_n      (1'b1),
        .clk_100        (clk_100),
        .clk_50         (clk_50),
        .clk_25         (clk_25),
        .clk_24         (clk_24),
        .dcm_locked     (dcm_locked),
        .usb_dcm_locked (usb_dcm_locked),
        .rst_n          (rst_n)
    );

    wire        mem_init_done;
    wire        mem_req, mem_we, mem_burst, mem_rvalid, mem_ready;
    wire [24:2] mem_addr;
    wire [31:0] mem_wdata, mem_rdata;
    wire [3:0]  mem_wstrb;
    wire [2:0]  lpddr_rd_tap;
    wire        ulpi_stp_unused, ulpi_rst_n_unused;
    wire [7:0]  ulpi_data_unused;
    wire        eth_gtx_clk_out_unused;
    wire [3:0]  eth_txd_hi_unused;

    wire        vid0_clk_sel_ext;
    wire        vid0_clk_prog_req_unused, vid1_clk_sel_ext_unused, vid1_clk_prog_req_unused;
    wire [7:0]  vid0_clk_prog_m_unused, vid0_clk_prog_d_unused;
    wire [7:0]  vid1_clk_prog_m_unused, vid1_clk_prog_d_unused;
    wire        mclk_sel_44k1_unused;
    wire        vid1_hsync_unused, vid1_vsync_unused, vid1_de_unused;
    wire [7:0]  vid1_r_unused, vid1_g_unused, vid1_b_unused;
    wire        audio_scl_unused, audio_sda_unused;
    wire        enc_scl_unused, enc_sda_unused;

    reg clk_12_q = 1'b0;
    always @(posedge clk_24) begin
        clk_12_q <= ~clk_12_q;
    end

    wire pix0_clk;
    wire idt_clk_meas;
`ifdef SIMULATION
    assign idt_iclk     = clk_24;
    assign uhub_clkin   = clk_24;
    assign usb_clkin    = clk_12_q;
    assign eth_refclk   = clk_25;
    assign pix0_clk     = vid0_clk_sel_ext ? idt_clk1 : clk_25;
    assign vga_clk      = ~pix0_clk;
    assign idt_clk_meas = idt_clk1;
`else
    wire idt_clk1_ibuf;
    IBUFG u_ibufg_idt (.I(idt_clk1), .O(idt_clk1_ibuf));
    assign idt_clk_meas = idt_clk1_ibuf;

    BUFGMUX u_bufgmux_pix0 (
        .I0 (clk_25),
        .I1 (idt_clk1_ibuf),
        .S  (vid0_clk_sel_ext),
        .O  (pix0_clk)
    );

    ODDR2 #(
        .DDR_ALIGNMENT ("NONE"),
        .INIT          (1'b0),
        .SRTYPE        ("SYNC")
    ) u_oddr_uhub_clkin (
        .Q  (uhub_clkin),
        .C0 (clk_24),
        .C1 (~clk_24),
        .CE (1'b1),
        .D0 (1'b1),
        .D1 (1'b0),
        .R  (1'b0),
        .S  (1'b0)
    );

    ODDR2 #(
        .DDR_ALIGNMENT ("NONE"),
        .INIT          (1'b0),
        .SRTYPE        ("SYNC")
    ) u_oddr_usb_clkin (
        .Q  (usb_clkin),
        .C0 (clk_24),
        .C1 (~clk_24),
        .CE (1'b1),
        .D0 (clk_12_q),
        .D1 (clk_12_q),
        .R  (1'b0),
        .S  (1'b0)
    );

    // J2 (idt_iclk) shares an IOB pair with J1 (eth_refclk, ODDR2 on clk_25);
    // drive the 24 MHz ICS307M reference clock directly from clk_24 BUFG to avoid Place:17.
    assign idt_iclk = clk_24;

    ODDR2 #(
        .DDR_ALIGNMENT ("NONE"),
        .INIT          (1'b0),
        .SRTYPE        ("SYNC")
    ) u_oddr_eth_refclk (
        .Q  (eth_refclk),
        .C0 (clk_25),
        .C1 (~clk_25),
        .CE (1'b1),
        .D0 (1'b1),
        .D1 (1'b0),
        .R  (1'b0),
        .S  (1'b0)
    );

    ODDR2 #(
        .DDR_ALIGNMENT ("NONE"),
        .INIT          (1'b0),
        .SRTYPE        ("SYNC")
    ) u_oddr_vga_clk (
        .Q  (vga_clk),
        .C0 (pix0_clk),
        .C1 (~pix0_clk),
        .CE (1'b1),
        .D0 (1'b0),
        .D1 (1'b1),
        .R  (1'b0),
        .S  (1'b0)
    );
`endif

    lpddr_ctrl #(
        .SIM_FAST_INIT (0)
    ) u_lpddr (
        .clk_25        (clk_25),
        .rst_n         (soc_rst_n),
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

    panovnc_soc #(
        .BOOT_INIT_HEX         ("build/boot.hex"),
        .CLK_MHZ               (8'd25),
        .SYS_ID_VAL            (32'h5056_0001),
        .BTN_ACTIVE_LOW        (0),
        .LED_ACTIVE_LOW        (1),
        .MEM_ADDR_W            (25),
        .INTERNAL_MCLK_SEL     (0),
        .DUAL_HEAD             (0),
        .USB_MODE_ULPI         (0),
        .ETH_SUPPORT_GMII      (0),
        .CRYPTO_ENABLE_AES_DEC (0),
        .CRYPTO_ENABLE_CHACHA  (0),
        .WIDE_DMA              (0),
        .BOOT_ADDR_BITS        (10),
        .DCACHE_INDEX_BITS     (9),
        .ENABLE_L2             (0),
        .TLB_ENTRIES           (32),
        .TLB_IDX_W             (5),
        .VID_FIFO_ADDR_W       (10),
        .ETH_RX_RING_BITS      (2),
        .ETH_TX_RING_BITS      (0),
        .ENABLE_AUDIO          (0),
        .ENABLE_CRYPTO         (0),
        .PALETTE_USE_BRAM      (1)
    ) u_soc (
        .clk                (clk_25),
        .rst_n              (soc_rst_n),
        .dcm_locked         (dcm_locked),
        .usb_dcm_locked     (usb_dcm_locked),
        .mem_init_done      (mem_init_done),
        .mem_req            (mem_req),
        .mem_we             (mem_we),
        .mem_burst          (mem_burst),
        .mem_stream         (),
        .mem_addr           (mem_addr),
        .mem_wdata          (mem_wdata),
        .mem_wstrb          (mem_wstrb),
        .mem_rdata          (mem_rdata),
        .mem_rdata_hi       (32'd0),
        .mem_rvalid         (mem_rvalid),
        .mem_rvalid_wide    (1'b0),
        .mem_ready          (mem_ready),
        .spi_cs_n           (spi_cs_n),
        .spi_clk            (spi_clk),
        .spi_mosi           (spi_mosi),
        .spi_miso           (spi_miso),
        .button             (button),
        .led_red            (led_red),
        .led_green          (led_green),
        .led_blue           (led_blue),
        .usb_rst_n          (usb_reset_n),
        .uhub_rst_n         (uhub_reset_n),
        .eth_rst_n          (eth_rst_n),
        .uart_txd           (uart_txd),
        .uart_rxd           (uart_rxd),
        .soft_reset_req     (soft_reset_req),
        .lpddr_rd_tap       (lpddr_rd_tap),
        .audio_mclk_in      (idt_clk_meas),
        .audio_bclk         (),
        .audio_daclrc       (),
        .audio_dacdat       (),
        .audio_adclrc       (),
        .audio_adcdat       (1'b0),
        .idt_sclk           (idt_sclk),
        .idt_data           (idt_data),
        .idt_strobe         (idt_strobe),
        .mclk_sel_44k1      (mclk_sel_44k1_unused),
        .audio_scl          (audio_scl),
        .audio_sda          (audio_sda),
        .pix0_clk           (pix0_clk),
        .pix1_clk           (clk_25),
        .vid0_clk_sel_ext   (vid0_clk_sel_ext),
        .vid0_clk_prog_req  (vid0_clk_prog_req_unused),
        .vid0_clk_prog_m    (vid0_clk_prog_m_unused),
        .vid0_clk_prog_d    (vid0_clk_prog_d_unused),
        .vid0_clk_prog_busy (1'b0),
        .vid0_clk_locked    (1'b1),
        .vid1_clk_sel_ext   (vid1_clk_sel_ext_unused),
        .vid1_clk_prog_req  (vid1_clk_prog_req_unused),
        .vid1_clk_prog_m    (vid1_clk_prog_m_unused),
        .vid1_clk_prog_d    (vid1_clk_prog_d_unused),
        .vid1_clk_prog_busy (1'b0),
        .vid1_clk_locked    (1'b0),
        .vga_hsync          (vga_hsync),
        .vga_vsync          (vga_vsync),
        .vga_blank_n        (vga_blank_n),
        .vga_r              (vga_r),
        .vga_g              (vga_g),
        .vga_b              (vga_b),
        .vid1_hsync         (vid1_hsync_unused),
        .vid1_vsync         (vid1_vsync_unused),
        .vid1_de            (vid1_de_unused),
        .vid1_r             (vid1_r_unused),
        .vid1_g             (vid1_g_unused),
        .vid1_b             (vid1_b_unused),
        .usb_cs_n           (usb_cs_n),
        .usb_rd_n           (usb_rd_n),
        .usb_wr_n           (usb_wr_n),
        .usb_irq            (usb_irq),
        .usb_a              (usb_a),
        .usb_d              (usb_d),
        .uhub_hs_ind        (uhub_hs_ind),
        .uhub_scl           (uhub_scl),
        .uhub_sda           (uhub_sda),
        .ulpi_clk           (1'b0),
        .ulpi_dir           (1'b0),
        .ulpi_nxt           (1'b0),
        .ulpi_stp           (ulpi_stp_unused),
        .ulpi_data          (ulpi_data_unused),
        .ulpi_rst_n         (ulpi_rst_n_unused),
        .vga_scl            (vga_scl),
        .vga_sda            (vga_sda),
        .enc_scl            (enc_scl_unused),
        .enc_sda            (enc_sda_unused),
        .eth_mdio           (eth_mdio),
        .eth_mdc            (eth_mdc),
        .eth_rxd            (eth_rxd),
        .eth_rxd_hi         (4'd0),
        .eth_rxdv           (eth_rxdv),
        .eth_rxc            (eth_rxc),
        .eth_rxer           (eth_rxer),
        .eth_txer           (eth_txer),
        .eth_txc            (eth_txc),
        .eth_txen           (eth_txen),
        .eth_txd            (eth_txd),
        .eth_txd_hi         (eth_txd_hi_unused),
        .eth_gtx_clk_in     (1'b0),
        .eth_gtx_clk_out    (eth_gtx_clk_out_unused),
        .eth_col            (eth_col),
        .eth_crs            (eth_crs),
        .eth_int_n          (eth_int_n),
        .eth_link           (eth_link)
    );

endmodule
