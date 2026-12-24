// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBSD G1 Verilator Unified Kernel + ISP1760 USB (sd0a + ukbd0) + FB + Net Test

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "Vsoc_g1_sim_top.h"
#include "verilated.h"
#include "isp1760_sim_model.hpp"

static void push_ascii_hid(Isp1760SimModel &isp, const char *s)
{
    for (const char *p = s; *p; p++) {
        char c = *p;
        uint8_t usage = 0u;
        uint8_t mods  = 0u;
        if (c >= 'a' && c <= 'z') {
            usage = static_cast<uint8_t>(0x04 + (c - 'a'));
        } else if (c >= 'A' && c <= 'Z') {
            usage = static_cast<uint8_t>(0x04 + (c - 'A'));
            mods  = 0x02u; // Left Shift
        } else if (c >= '1' && c <= '9') {
            usage = static_cast<uint8_t>(0x1E + (c - '1'));
        } else if (c == '0') {
            usage = 0x27u;
        } else if (c == '\n') {
            usage = 0x28u;
        } else if (c == ' ') {
            usage = 0x2Cu;
        } else if (c == '_') {
            usage = 0x2Du;
            mods  = 0x02u;
        } else if (c == '>') {
            usage = 0x37u;
            mods  = 0x02u;
        } else if (c == '/') {
            usage = 0x38u;
        } else if (c == '-') {
            usage = 0x2Du;
        } else if (c == '.') {
            usage = 0x37u;
        }
        if (usage != 0u)
            isp.push_key(usage, mods);
    }
}

int main(int argc, char **argv)
{
    Verilated::commandArgs(argc, argv);

    Vsoc_g1_sim_top *top = new Vsoc_g1_sim_top;
    Isp1760SimModel isp;
    if (!isp.load_msc_image("build/g1_sim_usb.img")) {
        std::fprintf(stderr, "FAIL: cannot open build/g1_sim_usb.img\n");
        delete top;
        return 1;
    }

    top->clk_100     = 0;
    top->clk_50      = 0;
    top->clk_25      = 0;
    top->rst_n       = 0;
    top->button      = 0; // Active-high on G1: 0 = unpressed
    top->uart_rxd    = 1;
    top->usb_irq     = 1;
    top->sim_usb_d_i = 0xFFFFu;

    const int BIT_CLKS = 217; // 115200 baud @ 25 MHz
    int rx_state = 0;
    int rx_cnt   = 0;
    int rx_byte  = 0;
    int prev_txd = 1;
    std::string uart_log;

    std::string tx_buf;
    size_t tx_pos  = 0;
    int tx_bit     = -1;
    int tx_cnt     = 0;
    uint8_t tx_cur = 0;

    enum {
        WAIT_BOOT = 0,
        WAIT_RW,
        WAIT_FBTEST,
        WAIT_NETTEST,
        WAIT_HID,
        DONE
    } stage = WAIT_BOOT;

    size_t stage_mark = 0;
    uint64_t prompt_hold_cyc = 0;
    bool sending = false;
    bool passed  = false;
    bool failed  = false;
    const uint64_t max_cycles_25 = 600000000ULL;

    for (uint64_t cyc25 = 0; cyc25 < max_cycles_25; cyc25++) {
        if (cyc25 == 10)
            top->rst_n = 1;

        if (tx_bit < 0) {
            top->uart_rxd = 1;
            if (tx_pos < tx_buf.size()) {
                tx_cur = static_cast<uint8_t>(tx_buf[tx_pos]);
                tx_bit = 0;
                tx_cnt = BIT_CLKS;
                top->uart_rxd = 0;
            } else if (sending) {
                sending = false;
            }
        } else {
            if (--tx_cnt == 0) {
                tx_bit++;
                tx_cnt = BIT_CLKS;
                if (tx_bit >= 1 && tx_bit <= 8) {
                    top->uart_rxd = (tx_cur >> (tx_bit - 1)) & 1;
                } else if (tx_bit == 9 || tx_bit == 10) {
                    top->uart_rxd = 1;
                } else {
                    tx_bit = -1;
                    tx_pos++;
                    top->uart_rxd = 1;
                }
            }
        }

        for (int phase = 0; phase < 8; phase++) {
            top->clk_100 = (phase & 1) ? 1 : 0;
            top->clk_50  = ((phase & 3) == 1 || (phase & 3) == 2) ? 1 : 0;
            top->clk_25  = (phase >= 1 && phase <= 4) ? 1 : 0;
            top->eval();
            if (phase == 1)
                isp.eval(top);
        }

        if (cyc25 > 10) {
            int txd = top->uart_txd & 1;
            if (rx_state == 0) {
                if (prev_txd == 1 && txd == 0) {
                    rx_state = 1;
                    rx_cnt   = BIT_CLKS + (BIT_CLKS / 2);
                    rx_byte  = 0;
                }
            } else {
                if (--rx_cnt == 0) {
                    if (rx_state <= 8) {
                        rx_byte |= (txd << (rx_state - 1));
                        rx_state++;
                        rx_cnt = BIT_CLKS;
                    } else {
                        if (txd == 1) {
                            char c = static_cast<char>(rx_byte);
                            uart_log.push_back(c);
                            std::putchar(c);
                            std::fflush(stdout);
                        }
                        rx_state = 0;
                    }
                }
            }
            prev_txd = txd;
        }

        size_t panic_pos = uart_log.find("panic:");
        if (panic_pos != std::string::npos &&
            uart_log.find('\n', panic_pos) != std::string::npos) {
            failed = true;
            break;
        }

        if (sending)
            continue;

        if (stage == WAIT_BOOT) {
            bool has_g1   = uart_log.find("25 MHz (Panologic G1)") != std::string::npos;
            bool has_bufs = uart_log.find("using 128 buffers") != std::string::npos;
            bool has_fb   = uart_log.find("fb0:") != std::string::npos;
            bool has_usb  = uart_log.find("isp17600 at ") != std::string::npos;
            size_t pano_pos = uart_log.find("pano0 at 0xb0005000");
            if (has_g1 && has_bufs && has_fb && has_usb && pano_pos != std::string::npos) {
                size_t p = uart_log.find("# ", pano_pos);
                if (p != std::string::npos) {
                    if (prompt_hold_cyc == 0)
                        prompt_hold_cyc = cyc25;
                    if (cyc25 - prompt_hold_cyc > 100000) {
                        stage_mark = p + 2;
                        tx_buf = "echo G1_RW_OK > /tmp/g1_test && cat /tmp/g1_test\n";
                        tx_pos = 0;
                        sending = true;
                        prompt_hold_cyc = 0;
                        stage = WAIT_RW;
                    }
                }
            }
        } else if (stage == WAIT_RW) {
            size_t out_pos = uart_log.find("G1_RW_OK", stage_mark);
            if (out_pos != std::string::npos) {
                size_t p = uart_log.find("# ", out_pos);
                if (p != std::string::npos) {
                    stage_mark = p + 2;
                    tx_buf = "/usr/bin/fbtest\n";
                    tx_pos = 0;
                    sending = true;
                    stage = WAIT_FBTEST;
                }
            }
        } else if (stage == WAIT_FBTEST) {
            size_t out_pos = uart_log.find("M4_FB_HID_PASS", stage_mark);
            if (out_pos != std::string::npos) {
                size_t p = uart_log.find("# ", out_pos);
                if (p != std::string::npos) {
                    stage_mark = p + 2;
                    tx_buf = "/usr/bin/nettest\n";
                    tx_pos = 0;
                    sending = true;
                    stage = WAIT_NETTEST;
                }
            }
        } else if (stage == WAIT_NETTEST) {
            size_t out_pos = uart_log.find("M5_NET_PASS", stage_mark);
            if (out_pos != std::string::npos) {
                size_t p = uart_log.find("# ", out_pos);
                if (p != std::string::npos) {
                    stage_mark = p + 2;
                    push_ascii_hid(isp, "echo HID_G1_OK > /dev/uart0\n");
                    stage = WAIT_HID;
                }
            }
        } else if (stage == WAIT_HID) {
            if (uart_log.find("HID_G1_OK", stage_mark) != std::string::npos) {
                passed = true;
                stage = DONE;
                break;
            }
        }
    }

    delete top;

    if (!passed || failed) {
        std::fprintf(stderr, "\nFAIL G1 Kernel USB Verilator Test (stage=%d)\n",
                     static_cast<int>(stage));
        return 1;
    }

    std::printf("\nVERILATOR G1 KERNEL USB PASS\n");
    return 0;
}
