/*
 * Copyright (c) 1992, 1993
 *      The Regents of the University of California.  All rights reserved.
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 */

#ifndef _RISCV_MACHCONST_H_
#define _RISCV_MACHCONST_H_

/*
 * MIPS-style Virtual Segments (SPEC-001)
 */
#define USEG_BASE               0x00000000u
#define USEG_END                0x80000000u
#define KSEG0_BASE              0x80000000u
#define KSEG0_END               0x88000000u
#define KSEG1_MEM_BASE          0xA0000000u
#define KSEG1_MEM_END           0xA8000000u
#define KSEG1_IO_BASE           0xB0000000u
#define KSEG2_BASE              0xC0000000u

#define DRAM_PHYS_BASE          0x40000000u
#define DRAM_PHYS_SIZE          0x08000000u

#define PHYS_TO_KSEG0(pa)       ((unsigned)(pa) + 0x40000000u)
#define KSEG0_TO_PHYS(va)       ((unsigned)(va) - 0x40000000u)
#define PHYS_TO_KSEG1(pa)       ((unsigned)(pa) + 0x60000000u)
#define KSEG1_TO_PHYS(va)       ((unsigned)(va) - 0x60000000u)

#define MACH_PHYS_TO_CACHED(pa)     PHYS_TO_KSEG0(pa)
#define MACH_CACHED_TO_PHYS(va)     KSEG0_TO_PHYS(va)
#define MACH_PHYS_TO_UNCACHED(pa)   PHYS_TO_KSEG1(pa)
#define MACH_UNCACHED_TO_PHYS(va)   KSEG1_TO_PHYS(va)
#define MACH_IS_CACHED(va)          (((unsigned)(va) & 0xF8000000u) == 0x80000000u)
#define MACH_VIRT_TO_PHYS(va)       KSEG0_TO_PHYS(va)

/*
 * KSEG1 SoC Peripheral Windows (SPEC-002)
 */
#define PANO_SYS_BASE           0xB0000000u
#define PANO_SYS_ID             (*(volatile unsigned *)(PANO_SYS_BASE + 0x00u))
#define PANO_SYS_ID_G1          0x50560001u
#define PANO_SYS_ID_G2          0x50560002u
#define PANO_SYS_ID_G2C         0x50560102u
#define PANO_IS_G1()            (PANO_SYS_ID == PANO_SYS_ID_G1)
#define PANO_SYS_STATUS         (*(volatile unsigned *)(PANO_SYS_BASE + 0x04u))
#define PANO_CACHE_CTRL         (*(volatile unsigned *)(PANO_SYS_BASE + 0x08u))
#define PANO_SOFT_RESET         (*(volatile unsigned *)(PANO_SYS_BASE + 0x0Cu))
#define PANO_TIME_US_LO         (*(volatile unsigned *)(PANO_SYS_BASE + 0x10u))
#define PANO_TIME_US_HI         (*(volatile unsigned *)(PANO_SYS_BASE + 0x14u))
#define PANO_MTIMECMP_LO        (*(volatile unsigned *)(PANO_SYS_BASE + 0x18u))
#define PANO_MTIMECMP_HI        (*(volatile unsigned *)(PANO_SYS_BASE + 0x1Cu))
#define PANO_IRQ_PENDING        (*(volatile unsigned *)(PANO_SYS_BASE + 0x20u))
#define PANO_IRQ_ENABLE         (*(volatile unsigned *)(PANO_SYS_BASE + 0x24u))

#define PANO_GPIO_BASE          0xB0001000u
#define PANO_GPIO_OUT           (*(volatile unsigned *)(PANO_GPIO_BASE + 0x00u))
#define PANO_GPIO_IN            (*(volatile unsigned *)(PANO_GPIO_BASE + 0x04u))
#define PANO_UART_DATA          (*(volatile unsigned *)(PANO_GPIO_BASE + 0x10u))
#define PANO_UART_STATUS        (*(volatile unsigned *)(PANO_GPIO_BASE + 0x14u))
#define PANO_UART_BAUD          (*(volatile unsigned *)(PANO_GPIO_BASE + 0x18u))

#define PANO_UART_TX_FULL       (1u << 0)
#define PANO_UART_TX_EMPTY      (1u << 1)
#define PANO_UART_RX_EMPTY      (1u << 2)
#define PANO_UART_RX_FULL       (1u << 3)

#define PANO_GPIO_USB_RST_N     (1u << 4)
#define PANO_GPIO_UHUB_RST_N    (1u << 5)
#define PANO_GPIO_ETH_RST_N     (1u << 6)

#define PANO_SPI_BASE           0xB0002000u
#define PANO_AUD_CTRL_BASE      0xB0003000u
#define PANO_AUD_I2S_BASE       0xB0004000u
#define PANO_ETH_BASE           0xB0005000u
#define PANO_VID_BASE           0xB0006000u
#define PANO_CRYPTO_BASE        0xB0008000u
#define PANO_ULPI_BASE          0xB2000000u
#define PANO_ULPI_BRIDGE_BASE   0xB2040000u
#define PANO_ISP_BASE           0xB2000000u
#define PANO_ISP_BRIDGE_BASE    0xB2040000u
#define PANO_USB_BRIDGE_STAT    (*(volatile unsigned *)(PANO_ISP_BRIDGE_BASE + 0x04u))
#define PANO_USB_BRIDGE_DCM_OK  (1u << 0)

/*
 * Audio Clock Synthesizer (IDT / G2 Audio DCMs) & WM8750 I2C (KSEG1)
 */
#define PANO_IDT_WORD           (*(volatile unsigned *)(PANO_AUD_CTRL_BASE + 0x00u))
#define PANO_IDT_STATUS         (*(volatile unsigned *)(PANO_AUD_CTRL_BASE + 0x04u))
#define PANO_IDT_BUSY           (1u << 0)
#define PANO_IDT_VGA_25175KHZ   0x325CACu
#define PANO_AUD_I2C_CTRL       (*(volatile unsigned *)(PANO_AUD_CTRL_BASE + 0x10u))
#define PANO_AUD_I2C_CMD        (*(volatile unsigned *)(PANO_AUD_CTRL_BASE + 0x14u))
#define PANO_AUD_I2C_STATUS     (*(volatile unsigned *)(PANO_AUD_CTRL_BASE + 0x18u))

#define PANO_I2C_OP_START       (1u << 8)
#define PANO_I2C_OP_STOP        (2u << 8)
#define PANO_I2C_OP_WRITE       (3u << 8)
#define PANO_I2C_OP_READ        (4u << 8)
#define PANO_I2C_READ_NACK      (1u << 11)
#define PANO_I2C_STAT_BUSY      (1u << 8)
#define PANO_I2C_STAT_ACK_ERR   (1u << 9)

/*
 * Audio I2S TX/RX + DMA Engine (KSEG1)
 */
#define PANO_AUD_CTRL           (*(volatile unsigned *)(PANO_AUD_I2S_BASE + 0x00u))
#define PANO_AUD_STATUS         (*(volatile unsigned *)(PANO_AUD_I2S_BASE + 0x04u))
#define PANO_AUD_DMA_BASE       (*(volatile unsigned *)(PANO_AUD_I2S_BASE + 0x08u))
#define PANO_AUD_DMA_LEN        (*(volatile unsigned *)(PANO_AUD_I2S_BASE + 0x0Cu))
#define PANO_AUD_DMA_RD_OFF     (*(volatile unsigned *)(PANO_AUD_I2S_BASE + 0x10u))
#define PANO_AUD_IRQ_STAT       (*(volatile unsigned *)(PANO_AUD_I2S_BASE + 0x14u))
#define PANO_AUD_FRAMES         (*(volatile unsigned *)(PANO_AUD_I2S_BASE + 0x18u))
#define PANO_AUD_UNDERRUNS      (*(volatile unsigned *)(PANO_AUD_I2S_BASE + 0x1Cu))
#define PANO_AUD_PEAK_LR        (*(volatile unsigned *)(PANO_AUD_I2S_BASE + 0x20u))
#define PANO_AUD_SLIP_CTRL      (*(volatile unsigned *)(PANO_AUD_I2S_BASE + 0x24u))
#define PANO_AUD_SLIP_COUNT     (*(volatile unsigned *)(PANO_AUD_I2S_BASE + 0x28u))
#define PANO_AUD_PEAK_BASS_LR   (*(volatile unsigned *)(PANO_AUD_I2S_BASE + 0x2Cu))
#define PANO_AUD_PEAK_TREB_LR   (*(volatile unsigned *)(PANO_AUD_I2S_BASE + 0x30u))
#define PANO_AUD_FIFO_PUSH      (*(volatile unsigned *)(PANO_AUD_I2S_BASE + 0x34u))
#define PANO_AUD_ADC_LR         (*(volatile unsigned *)(PANO_AUD_I2S_BASE + 0x38u))
#define PANO_AUD_ADC_CNT        (*(volatile unsigned *)(PANO_AUD_I2S_BASE + 0x3Cu))

#define PANO_AUD_CTRL_TX_EN     (1u << 0)
#define PANO_AUD_CTRL_DMA_EN    (1u << 1)
#define PANO_AUD_CTRL_FMT_24B   (1u << 2)
#define PANO_AUD_CTRL_RATE_2X   (1u << 3)
#define PANO_AUD_CTRL_MUTE      (1u << 4)
#define PANO_AUD_CTRL_FIFO_CLR  (1u << 5)
#define PANO_AUD_CTRL_IRQ_HALF  (1u << 6)
#define PANO_AUD_CTRL_IRQ_WRAP  (1u << 7)
#define PANO_AUD_CTRL_IRQ_UND   (1u << 8)
#define PANO_AUD_CTRL_MONO_EN   (1u << 9)
#define PANO_AUD_CTRL_ADC_EN    (1u << 10)
#define PANO_AUD_IRQ_HALF       (1u << 0)
#define PANO_AUD_IRQ_WRAP       (1u << 1)
#define PANO_AUD_IRQ_UNDERRUN   (1u << 2)

/*
 * Display Controller, 2D Blitter & 64x64 Hardware Cursor (KSEG1)
 */
#define PANO_FB_OFFSET          0x07000000u
#define PANO_FB_PHYS_UNCACHED   0x67000000u
#define PANO_FB_KSEG1           0xA7000000u
#define PANO_FB_MAX_SIZE        (8u * 1024u * 1024u)

#define PANO_VID_CTRL(h)        (*(volatile unsigned *)(PANO_VID_BASE + (((unsigned)(h) << 8) + 0x00u)))
#define PANO_VID_STATUS(h)      (*(volatile unsigned *)(PANO_VID_BASE + (((unsigned)(h) << 8) + 0x04u)))
#define PANO_VID_FB_BASE(h)     (*(volatile unsigned *)(PANO_VID_BASE + (((unsigned)(h) << 8) + 0x08u)))
#define PANO_VID_FB_PITCH(h)    (*(volatile unsigned *)(PANO_VID_BASE + (((unsigned)(h) << 8) + 0x0Cu)))
#define PANO_VID_DDC            (*(volatile unsigned *)(PANO_VID_BASE + 0x10u))
#define PANO_VID_HTIM0(h)       (*(volatile unsigned *)(PANO_VID_BASE + (((unsigned)(h) << 8) + 0x14u)))
#define PANO_VID_HTIM1(h)       (*(volatile unsigned *)(PANO_VID_BASE + (((unsigned)(h) << 8) + 0x18u)))
#define PANO_VID_VTIM0(h)       (*(volatile unsigned *)(PANO_VID_BASE + (((unsigned)(h) << 8) + 0x1Cu)))
#define PANO_VID_VTIM1(h)       (*(volatile unsigned *)(PANO_VID_BASE + (((unsigned)(h) << 8) + 0x20u)))
#define PANO_VID_ORIGIN(h)      (*(volatile unsigned *)(PANO_VID_BASE + (((unsigned)(h) << 8) + 0x24u)))
#define PANO_VID_CLK_PROG(h)    (*(volatile unsigned *)(PANO_VID_BASE + (((unsigned)(h) << 8) + 0x28u)))

#define PANO_VID_CTRL_EN            (1u << 0)
#define PANO_VID_CTRL_BLANK         (1u << 1)
#define PANO_VID_CTRL_TEST_PAT      (1u << 2)
#define PANO_VID_CTRL_VSYNC_IRQ_EN  (1u << 3)
#define PANO_VID_CTRL_EXT_PIXCLK    (1u << 4)
#define PANO_VID_CTRL_FMT_RGB888    (1u << 5)
#define PANO_VID_CTRL_HSYNC_POS     (1u << 6)
#define PANO_VID_CTRL_VSYNC_POS     (1u << 7)
#define PANO_VID_CTRL_BLIT_IRQ_EN   (1u << 8)
#define PANO_VID_CTRL_MIRROR_H0     (1u << 8)
#define PANO_VID_CTRL_FMT_PAL8      (1u << 9)

#define PANO_VID_STAT_VBLANK_IRQ    (1u << 0)
#define PANO_VID_STAT_DMA_OVERRUN   (1u << 1)
#define PANO_VID_STAT_IN_VBLANK     (1u << 2)
#define PANO_VID_STAT_BLIT_BUSY     (1u << 3)
#define PANO_VID_STAT_BLIT_DONE_IRQ (1u << 4)
#define PANO_VID_STAT_CLK_LOCKED    (1u << 5)
#define PANO_VID_STAT_CLK_PROG_BUSY (1u << 6)
#define PANO_VID_STAT_DUAL_HEAD_CAP (1u << 16)

#define PANO_VID_DDC_SCL_OE_N       (1u << 0)
#define PANO_VID_DDC_SDA_OE_N       (1u << 1)
#define PANO_VID_DDC_ENC_SCL_OE_N   (1u << 2)
#define PANO_VID_DDC_ENC_SDA_OE_N   (1u << 3)
#define PANO_VID_DDC_SCL_IN         (1u << 8)
#define PANO_VID_DDC_SDA_IN         (1u << 9)
#define PANO_VID_DDC_ENC_SCL_IN     (1u << 10)
#define PANO_VID_DDC_ENC_SDA_IN     (1u << 11)

#define PANO_BLIT_CTRL          (*(volatile unsigned *)(PANO_VID_BASE + 0x200u))
#define PANO_BLIT_DST_BASE      (*(volatile unsigned *)(PANO_VID_BASE + 0x204u))
#define PANO_BLIT_SRC_BASE      (*(volatile unsigned *)(PANO_VID_BASE + 0x208u))
#define PANO_BLIT_PITCH         (*(volatile unsigned *)(PANO_VID_BASE + 0x20Cu))
#define PANO_BLIT_SRC_XY        (*(volatile unsigned *)(PANO_VID_BASE + 0x210u))
#define PANO_BLIT_DST_XY        (*(volatile unsigned *)(PANO_VID_BASE + 0x214u))
#define PANO_BLIT_SIZE          (*(volatile unsigned *)(PANO_VID_BASE + 0x218u))
#define PANO_BLIT_COLOR         (*(volatile unsigned *)(PANO_VID_BASE + 0x21Cu))

#define PANO_BLIT_OP_FILL       1u
#define PANO_BLIT_OP_COPY       2u
#define PANO_BLIT_FMT_RGB888    (1u << 2)
#define PANO_BLIT_FMT_PAL8      (1u << 3)
#define PANO_FB_PAL(i)          (*(volatile unsigned *)(PANO_VID_BASE + 0x800u + (((unsigned)(i) & 0xFFu) << 2)))

#define PANO_CUR_CTRL           (*(volatile unsigned *)(PANO_VID_BASE + 0x280u))
#define PANO_CUR_POS            (*(volatile unsigned *)(PANO_VID_BASE + 0x284u))
#define PANO_CUR_HOTSPOT        (*(volatile unsigned *)(PANO_VID_BASE + 0x288u))
#define PANO_CUR_PAL(i)         (*(volatile unsigned *)(PANO_VID_BASE + 0x400u + (((unsigned)(i) & 0xFFu) << 2)))
#define PANO_CUR_BITMAP(w)      (*(volatile unsigned *)(PANO_VID_BASE + 0x1000u + (((unsigned)(w) & 0x3FFu) << 2)))

/*
 * ULPI USB3300 Host Controller + USB2514 Hub I2C (KSEG1)
 */
#define PANO_ULPI_ID            (*(volatile unsigned *)(PANO_ULPI_BASE + 0x00u))
#define PANO_ULPI_CTRL          (*(volatile unsigned *)(PANO_ULPI_BASE + 0x04u))
#define PANO_ULPI_STAT          (*(volatile unsigned *)(PANO_ULPI_BASE + 0x08u))
#define PANO_ULPI_PHY_REG       (*(volatile unsigned *)(PANO_ULPI_BASE + 0x0Cu))
#define PANO_ULPI_XFER          (*(volatile unsigned *)(PANO_ULPI_BASE + 0x10u))
#define PANO_ULPI_SPLIT         (*(volatile unsigned *)(PANO_ULPI_BASE + 0x14u))
#define PANO_ULPI_STAT2         (*(volatile unsigned *)(PANO_ULPI_BASE + 0x18u))
#define PANO_ULPI_TX_BUF(i)     (*(volatile unsigned *)(PANO_ULPI_BASE + 0x40u + ((unsigned)(i) * 4u)))
#define PANO_ULPI_RX_BUF(i)     (*(volatile unsigned *)(PANO_ULPI_BASE + 0x80u + ((unsigned)(i) * 4u)))
#define PANO_ULPI_TX_BUF_HS(i)  (*(volatile unsigned *)(PANO_ULPI_BASE + 0x400u + ((unsigned)(i) * 4u)))
#define PANO_ULPI_RX_BUF_HS(i)  (*(volatile unsigned *)(PANO_ULPI_BASE + 0x800u + ((unsigned)(i) * 4u)))
#define PANO_UHUB_I2C_OUT       (*(volatile unsigned *)(PANO_ULPI_BRIDGE_BASE + 0x08u))

#define PANO_UHUB_I2C_SCL_OE_N  (1u << 0)
#define PANO_UHUB_I2C_SDA_OE_N  (1u << 1)

#define PANO_ULPI_ID_MAGIC      0x554C5049u
#define PANO_ULPI_CTRL_PHY_RST_N (1u << 0)
#define PANO_ULPI_CTRL_SOF_EN   (1u << 2)
#define PANO_ULPI_CTRL_LS_PRE   (1u << 3)
#define PANO_ULPI_CTRL_HS_MODE  (1u << 4)
#define PANO_ULPI_CTRL_CHIRP_GO (1u << 5)

#define PANO_ULPI_STAT_BUSY     (1u << 0)
#define PANO_ULPI_STAT_LINE_SHIFT 1u
#define PANO_ULPI_STAT_LINE_MASK  (0x3u << 1)
#define PANO_ULPI_STAT_VBUS_VALID (1u << 3)
#define PANO_ULPI_STAT_RX_OK    (1u << 4)
#define PANO_ULPI_STAT_RX_TMO   (1u << 5)
#define PANO_ULPI_STAT_RX_CRC_ERR (1u << 6)
#define PANO_ULPI_STAT_HS_CHIRP_OK (1u << 7)
#define PANO_ULPI_STAT_RX_PID_SHIFT 8u
#define PANO_ULPI_STAT_RX_LEN_SHIFT 12u

#define PANO_ULPI_PHY_RD        (1u << 14)
#define PANO_ULPI_PHY_ADDR_SHIFT 8u

#define PANO_ULPI_XFER_LEN_MASK 0x7Fu
#define PANO_ULPI_XFER_EP_SHIFT 7u
#define PANO_ULPI_XFER_ADDR_SHIFT 11u
#define PANO_ULPI_XFER_PID_SHIFT 18u
#define PANO_ULPI_XFER_DATA1    (1u << 22)
#define PANO_ULPI_XFER_HAS_DATA (1u << 23)
#define PANO_ULPI_XFER_SEND_ACK (1u << 24)
#define PANO_ULPI_XFER_LEN_HI_SHIFT 25u
#define PANO_ULPI_XFER_USE_SPLIT (1u << 28)

#define PANO_ULPI_SPLIT_HUB_MASK   0x7Fu
#define PANO_ULPI_SPLIT_CSPLIT     (1u << 7)
#define PANO_ULPI_SPLIT_PORT_SHIFT 8u
#define PANO_ULPI_SPLIT_EU         (1u << 15)
#define PANO_ULPI_SPLIT_LS         (1u << 16)
#define PANO_ULPI_SPLIT_ET_SHIFT   17u

#define PANO_ULPI_STAT2_RX_LEN_MASK  0x3FFu
#define PANO_ULPI_STAT2_HS_CHIRP_OK  (1u << 13)
#define PANO_ULPI_STAT2_HS_ACTIVE    (1u << 14)

#define PANO_IRQ_GPIO_BTN       (1u << 0)
#define PANO_IRQ_AUD            (1u << 1)
#define PANO_IRQ_VGA            (1u << 2)
#define PANO_IRQ_USB            (1u << 3)
#define PANO_IRQ_ETH            (1u << 4)
#define PANO_IRQ_UART_RX        (1u << 5)

/*
 * Gigabit Ethernet MAC & MDIO (KSEG1)
 */
#define PANO_ETH_CTRL           (*(volatile unsigned *)(PANO_ETH_BASE + 0x000u))
#define PANO_ETH_STATUS         (*(volatile unsigned *)(PANO_ETH_BASE + 0x004u))
#define PANO_ETH_RX_LEN         (*(volatile unsigned *)(PANO_ETH_BASE + 0x008u))
#define PANO_ETH_RX_POP         (*(volatile unsigned *)(PANO_ETH_BASE + 0x00Cu))
#define PANO_ETH_TX_PUSH        (*(volatile unsigned *)(PANO_ETH_BASE + 0x010u))
#define PANO_ETH_MDIO_CMD       (*(volatile unsigned *)(PANO_ETH_BASE + 0x014u))
#define PANO_ETH_MDIO_DATA      (*(volatile unsigned *)(PANO_ETH_BASE + 0x018u))
#define PANO_ETH_RX_DROPS       (*(volatile unsigned *)(PANO_ETH_BASE + 0x01Cu))
#define PANO_ETH_TX_COUNT       (*(volatile unsigned *)(PANO_ETH_BASE + 0x020u))
#define PANO_ETH_RX_COUNT       (*(volatile unsigned *)(PANO_ETH_BASE + 0x024u))
#define PANO_ETH_BUF_PTR        ((volatile unsigned *)(PANO_ETH_BASE + 0x800u))

#define PANO_ETH_CTRL_RX_EN     (1u << 0)
#define PANO_ETH_CTRL_TX_EN     (1u << 1)
#define PANO_ETH_CTRL_IRQ_RX    (1u << 2)
#define PANO_ETH_CTRL_IRQ_TX    (1u << 3)
#define PANO_ETH_CTRL_GMII      (1u << 4)
#define PANO_ETH_CTRL_SOFT_RST  (1u << 31)

#define PANO_ETH_STAT_RX_AVAIL  (1u << 0)
#define PANO_ETH_STAT_TX_READY  (1u << 1)
#define PANO_ETH_STAT_MDIO_BSY  (1u << 2)
#define PANO_ETH_STAT_PHY_LINK  (1u << 3)
#define PANO_ETH_STAT_PHY_INT   (1u << 4)
#define PANO_ETH_STAT_RX_FULL   (1u << 5)
#define PANO_ETH_STAT_TX_BUSY   (1u << 6)

#define PANO_ETH_MDIO_READ      (1u << 10)

#define PANO_CACHE_FLUSH_I      (1u << 0)
#define PANO_CACHE_FLUSH_D      (1u << 1)
#define PANO_SOFT_RESET_MAGIC   0x52535401u

/*
 * Hardware Crypto Accelerator (KSEG1, 0x1000_8000 physical)
 */
#define PANO_CRYPTO_ID          (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x000u))
#define PANO_CRYPTO_CAP         (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x004u))
#define PANO_CRYPTO_ID_MAGIC    0x50544352u /* "PTCR" */

#define PANO_CRYPTO_AES_CTRL    (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x010u))
#define PANO_CRYPTO_AES_STAT    (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x014u))
#define PANO_CRYPTO_AES_KEY(i)  (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x020u + ((unsigned)(i) << 2)))
#define PANO_CRYPTO_AES_BLK(i)  (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x040u + ((unsigned)(i) << 2)))
#define PANO_CRYPTO_AES_RES(i)  (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x050u + ((unsigned)(i) << 2)))

#define PANO_CRYPTO_AES_INIT    (1u << 0)
#define PANO_CRYPTO_AES_NEXT    (1u << 1)
#define PANO_CRYPTO_AES_ENC     (1u << 2)
#define PANO_CRYPTO_AES_KEY256  (1u << 3)
#define PANO_CRYPTO_STAT_READY  (1u << 0)
#define PANO_CRYPTO_STAT_VALID  (1u << 1)

#define PANO_CRYPTO_GHASH_CTRL  (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x080u))
#define PANO_CRYPTO_GHASH_STAT  (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x084u))
#define PANO_CRYPTO_GHASH_H(i)  (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x090u + ((unsigned)(i) << 2)))
#define PANO_CRYPTO_GHASH_X(i)  (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x0A0u + ((unsigned)(i) << 2)))
#define PANO_CRYPTO_GHASH_Y(i)  (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x0B0u + ((unsigned)(i) << 2)))

#define PANO_CRYPTO_GHASH_CLEAR (1u << 0)
#define PANO_CRYPTO_GHASH_NEXT  (1u << 1)
#define PANO_CRYPTO_GHASH_LOAD  (1u << 2)

#define PANO_CRYPTO_CC_CTRL     (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x100u))
#define PANO_CRYPTO_CC_STAT     (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x104u))
#define PANO_CRYPTO_CC_KEY(i)   (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x110u + ((unsigned)(i) << 2)))
#define PANO_CRYPTO_CC_IV(i)    (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x130u + ((unsigned)(i) << 2)))
#define PANO_CRYPTO_CC_CTR      (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x13Cu))
#define PANO_CRYPTO_CC_OUT(i)   (*(volatile unsigned *)(PANO_CRYPTO_BASE + 0x140u + ((unsigned)(i) << 2)))

#define PANO_CRYPTO_CC_INIT     (1u << 0)
#define PANO_CRYPTO_CC_NEXT     (1u << 1)
#define PANO_CRYPTO_CC_ROUNDS(r) (((unsigned)(r) & 0x1Fu) << 3)

/*
 * Hazard3 Custom M-Mode TLB CSRs (SPEC-001)
 */
#define CSR_MTLB_INDEX          0x7C0
#define CSR_MTLB_RANDOM         0x7C1
#define CSR_MTLB_WIRED          0x7C2
#define CSR_MTLB_ENTRYHI        0x7C3
#define CSR_MTLB_ENTRYLO        0x7C4
#define CSR_MTLB_CMD            0x7C5
#define CSR_MTLB_CTRL           0x7C6
#define CSR_MTLB_STATUS         0x7C7

#define MTLB_CMD_TLBR           0
#define MTLB_CMD_TLBWI          1
#define MTLB_CMD_TLBWR          2
#define MTLB_CMD_TLBP           3
#define MTLB_CMD_FLUSH_ALL      4
#define MTLB_CMD_FLUSH_ASID     5
#define MTLB_CMD_FLUSH_NONGB    6

#define MTLB_REASON_NONE        0
#define MTLB_REASON_MISS        1
#define MTLB_REASON_INVALID     2
#define MTLB_REASON_MOD         3
#define MTLB_REASON_PERM        4
#define MTLB_REASON_SEG         5

#define MTLB_WIRED_COUNT        2
#define MTLB_ENTRIES            64

/*
 * Standard RISC-V M-mode CSR bits
 */
#define MSTATUS_MIE             (1u << 3)
#define MSTATUS_MPIE            (1u << 7)
#define MSTATUS_MPP_MASK        (3u << 11)
#define MSTATUS_MPP_U           (0u << 11)
#define MSTATUS_MPP_M           (3u << 11)
#define MSTATUS_MPRV            (1u << 17)

#define MIE_MTIE                (1u << 7)
#define MIE_MEIE                (1u << 11)

#define MCAUSE_INT_BIT          0x80000000u
#define MCAUSE_IRQ_TIMER        0x80000007u
#define MCAUSE_IRQ_EXT          0x8000000Bu
#define MCAUSE_ILLEGAL_INSN     2u
#define MCAUSE_BREAKPOINT       3u
#define MCAUSE_LOAD_MISALIGN    4u
#define MCAUSE_STORE_MISALIGN   6u
#define MCAUSE_ECALL_U          8u
#define MCAUSE_ECALL_M          11u
#define MCAUSE_INSTR_PAGE_FAULT 12u
#define MCAUSE_LOAD_PAGE_FAULT  13u
#define MCAUSE_STORE_PAGE_FAULT 15u

#ifndef LOCORE
static inline void
tlb_flush_icache(void)
{
    PANO_CACHE_CTRL = PANO_CACHE_FLUSH_I;
    __asm__ volatile ("fence iorw, iorw; fence.i" ::: "memory");
}
#endif

#endif /* _RISCV_MACHCONST_H_ */
