// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBSD M3 Verilator Interactive Shell Smoke Test (init -> /etc/rc -> getty -> /bin/sh)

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

    // 115200 8N1 UART RX injector (into SoC uart_rxd)
    std::string tx_buf;
    size_t tx_pos   = 0;
    int tx_bit      = -1; // -1 idle, 0 start, 1..8 data LSB-first, 9..10 stop
    int tx_cnt      = 0;
    uint8_t tx_cur  = 0;

    enum {
        WAIT_BOOT = 0,
        WAIT_CMD1,
        WAIT_CMD2,
        WAIT_CMD3,
        DONE
    } stage = WAIT_BOOT;

    size_t stage_mark = 0;
    uint64_t prompt_hold_cyc = 0;
    bool sending = false;
    bool passed = false;
    bool failed = false;
    const uint64_t max_cycles_50 = 600000000ULL;

    for (uint64_t cyc50 = 0; cyc50 < max_cycles_50; cyc50++) {
        if (cyc50 == 10)
            top->rst_n = 1;

        // Drive uart_rxd from host->SoC UART transmitter
        if (tx_bit < 0) {
            top->uart_rxd = 1;
            if (tx_pos < tx_buf.size()) {
                tx_cur = static_cast<uint8_t>(tx_buf[tx_pos]);
                tx_bit = 0;
                tx_cnt = BIT_CLKS;
                top->uart_rxd = 0; // start bit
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
                    top->uart_rxd = 1; // stop + inter-byte gap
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

        if (sending)
            continue;

        if (stage == WAIT_BOOT) {
            size_t rc_pos = uart_log.find("PanoBSD /etc/rc complete");
            if (rc_pos != std::string::npos) {
                size_t p = uart_log.find("# ", rc_pos);
                if (p != std::string::npos) {
                    if (prompt_hold_cyc == 0)
                        prompt_hold_cyc = cyc50;
                    if (cyc50 - prompt_hold_cyc > 50000) {
                        stage_mark = p + 2;
                        tx_buf = "echo M3_PIPE_\"\"OK | cat\n";
                        tx_pos = 0;
                        sending = true;
                        prompt_hold_cyc = 0;
                        stage = WAIT_CMD1;
                    }
                }
            }
        } else if (stage == WAIT_CMD1) {
            size_t out_pos = uart_log.find("M3_PIPE_OK", stage_mark);
            if (out_pos != std::string::npos) {
                size_t p = uart_log.find("# ", out_pos);
                if (p != std::string::npos) {
                    if (prompt_hold_cyc == 0)
                        prompt_hold_cyc = cyc50;
                    if (cyc50 - prompt_hold_cyc > 20000) {
                        stage_mark = p + 2;
                        tx_buf = "ls /bin\n";
                        tx_pos = 0;
                        sending = true;
                        prompt_hold_cyc = 0;
                        stage = WAIT_CMD2;
                    }
                }
            }
        } else if (stage == WAIT_CMD2) {
            size_t sh_pos  = uart_log.find("sh", stage_mark);
            size_t cat_pos = uart_log.find("cat", stage_mark);
            if (sh_pos != std::string::npos && cat_pos != std::string::npos) {
                size_t after = (sh_pos > cat_pos) ? sh_pos : cat_pos;
                size_t p = uart_log.find("# ", after);
                if (p != std::string::npos) {
                    if (prompt_hold_cyc == 0)
                        prompt_hold_cyc = cyc50;
                    if (cyc50 - prompt_hold_cyc > 20000) {
                        stage_mark = p + 2;
                        tx_buf = "uname -s\n";
                        tx_pos = 0;
                        sending = true;
                        prompt_hold_cyc = 0;
                        stage = WAIT_CMD3;
                    }
                }
            }
        } else if (stage == WAIT_CMD3) {
            size_t u_pos = uart_log.find("4.4BSD", stage_mark);
            if (u_pos != std::string::npos) {
                size_t p = uart_log.find("# ", u_pos);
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
        std::fprintf(stderr, "\nFAIL M3 Shell Verilator Test (stage=%d)\n",
                     static_cast<int>(stage));
        return 1;
    }

    std::printf("\nVERILATOR M3 SHELL PASS\n");
    return 0;
}
