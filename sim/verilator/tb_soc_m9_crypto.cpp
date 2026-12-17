// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBSD M9 Verilator Hardware Crypto (/dev/crypto, AES/GCM/ChaCha20/RNG) Verification

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "Vsoc_g2_sim_top.h"
#include "verilated.h"

int main(int argc, char **argv)
{
    Verilated::commandArgs(argc, argv);

    Vsoc_g2_sim_top *top = new Vsoc_g2_sim_top;
    top->clk_50   = 0;
    top->clk_100  = 0;
    top->rst_n    = 0;
    top->button   = 1;
    top->uart_rxd = 1;

    const int BIT_CLKS = 434; // 115200 baud @ 50 MHz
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
        WAIT_CRYPTOTEST,
        DONE
    } stage = WAIT_BOOT;

    size_t stage_mark = 0;
    uint64_t prompt_hold_cyc = 0;

    bool sending = false;
    bool passed  = false;
    bool failed  = false;
    const uint64_t max_cycles_50 = 600000000ULL;

    for (uint64_t cyc50 = 0; cyc50 < max_cycles_50; cyc50++) {
        if (cyc50 == 10)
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

        top->clk_100 = 1; top->eval();
        top->clk_50  = 1; top->eval();
        top->clk_100 = 0; top->eval();
        top->clk_100 = 1; top->eval();
        top->clk_50  = 0; top->eval();
        top->clk_100 = 0; top->eval();

        if (cyc50 > 10) {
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
        if (stage != WAIT_BOOT) {
            size_t fail_pos = uart_log.find("cryptotest: FAIL", stage_mark);
            if (fail_pos != std::string::npos &&
                uart_log.find('\n', fail_pos) != std::string::npos) {
                failed = true;
                break;
            }
        }

        if (sending)
            continue;

        if (stage == WAIT_BOOT) {
            size_t cr_pos = uart_log.find("crypto0 at 0xb0008000 (PTCR caps=0xf)");
            size_t rc_pos = uart_log.find("PanoBSD /etc/rc complete");
            if (cr_pos != std::string::npos && rc_pos != std::string::npos) {
                size_t p = uart_log.find("# ", rc_pos);
                if (p != std::string::npos) {
                    if (prompt_hold_cyc == 0)
                        prompt_hold_cyc = cyc50;
                    if (cyc50 - prompt_hold_cyc > 100000) {
                        stage_mark = p + 2;
                        tx_buf = "/usr/bin/cryptotest\n";
                        tx_pos = 0;
                        sending = true;
                        prompt_hold_cyc = 0;
                        stage = WAIT_CRYPTOTEST;
                    }
                }
            }
        } else if (stage == WAIT_CRYPTOTEST) {
            size_t out_pos = uart_log.find("M9_CRYPTO_PASS", stage_mark);
            if (out_pos != std::string::npos) {
                size_t p = uart_log.find("# ", out_pos);
                if (p != std::string::npos) {
                    passed = true;
                    stage = DONE;
                    break;
                }
            }
        }
    }

    delete top;

    if (!passed || failed) {
        std::fprintf(stderr, "\nFAIL M9 Crypto Verilator Test (stage=%d)\n",
                     static_cast<int>(stage));
        return 1;
    }

    std::printf("\nVERILATOR M9 CRYPTO PASS\n");
    return 0;
}
