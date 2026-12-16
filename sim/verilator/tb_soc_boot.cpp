// SPDX-License-Identifier: GPL-3.0-or-later
// Verilator Milestone 1 Boot & SoC Verification Harness (G1 25 MHz and G2 50 MHz)

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "Vsoc_m1_sim_top.h"
#include "verilated.h"

int main(int argc, char **argv)
{
    Verilated::commandArgs(argc, argv);

    bool expect_crc_err = false;
    bool g2_mode        = false;
    uint64_t max_cycles = 1000000ULL;
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--expect-crc-err") == 0)
            expect_crc_err = true;
        else if (std::strcmp(argv[i], "--g2") == 0)
            g2_mode = true;
    }

    Vsoc_m1_sim_top *top = new Vsoc_m1_sim_top;
    top->clk    = 0;
    top->rst_n  = 0;
    top->button = g2_mode ? 1 : 0; // Active-LOW on G2, Active-HIGH on G1

    // UART 115200: 217 cycles @ 25 MHz, 434 cycles @ 50 MHz
    const int BIT_CLKS = g2_mode ? 434 : 217;
    int rx_state = 0;
    int rx_cnt   = 0;
    int rx_byte  = 0;
    int prev_txd = 1;
    std::string uart_log;

    bool passed = false;
    bool failed = false;

    for (uint64_t cyc = 0; cyc < max_cycles; cyc++) {
        if (cyc == 10)
            top->rst_n = 1;

        top->clk = 1;
        top->eval();

        if (cyc > 10) {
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
                        }
                        rx_state = 0;
                    }
                }
            }
            prev_txd = txd;
        }

        top->clk = 0;
        top->eval();

        if (cyc > 10) {
            int ok_leds = g2_mode
                ? (top->led_green == 1 && top->led_blue == 1 && top->led_red == 0 && top->eth_rst_n == 1)
                : (top->led_green == 0 && top->led_blue == 0 && top->led_red == 1);
            int err_red = g2_mode ? (top->led_red == 1) : (top->led_red == 0);

            if (!expect_crc_err) {
                if (uart_log.find("BOOT OK\n") != std::string::npos &&
                    uart_log.find("PANOVNC APP PASS\n") != std::string::npos &&
                    ok_leds) {
                    passed = true;
                    break;
                }
                if (uart_log.find("ERR:") != std::string::npos ||
                    uart_log.find("CRC ERR") != std::string::npos ||
                    uart_log.find("HDR ERR") != std::string::npos ||
                    uart_log.find("LZ4 ERR") != std::string::npos) {
                    failed = true;
                    break;
                }
            } else {
                if (uart_log.find("CRC ERR\n") != std::string::npos && err_red) {
                    passed = true;
                    break;
                }
                if (uart_log.find("BOOT OK") != std::string::npos) {
                    failed = true;
                    break;
                }
            }
        }
    }

    delete top;

    if (!passed || failed) {
        std::fprintf(stderr, "\nFAIL M1 (g2=%d, expect_crc_err=%d): uart_log='%s'\n",
                     g2_mode ? 1 : 0, expect_crc_err ? 1 : 0, uart_log.c_str());
        return 1;
    }

    std::printf("VERILATOR M1 BOOT TEST PASS (g2=%d, expect_crc_err=%d)\n",
                g2_mode ? 1 : 0, expect_crc_err ? 1 : 0);
    return 0;
}
