// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBSD M3 Verilator Kernel Bring-Up Smoke Test (boot_rom -> panoboot -> vmunix -> md0a FFS)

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

    bool passed = false;
    bool failed = false;
    const uint64_t max_cycles_50 = 100000000ULL;

    for (uint64_t cyc50 = 0; cyc50 < max_cycles_50; cyc50++) {
        if (cyc50 == 10)
            top->rst_n = 1;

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

        if (uart_log.find("4.4BSD-Lite") != std::string::npos &&
            uart_log.find("real mem =") != std::string::npos &&
            uart_log.find("avail mem =") != std::string::npos &&
            uart_log.find("uart0 at") != std::string::npos &&
            uart_log.find("md0:") != std::string::npos &&
            (uart_log.find("init: not found") != std::string::npos ||
             uart_log.find("panic: no init") != std::string::npos)) {
            passed = true;
            break;
        }

        if (uart_log.find("panic:") != std::string::npos &&
            uart_log.find("panic: no init") == std::string::npos &&
            uart_log.find('\n', uart_log.find("panic:")) != std::string::npos) {
            failed = true;
            break;
        }
    }

    delete top;

    if (!passed || failed) {
        std::fprintf(stderr, "\nFAIL M3 Kernel Verilator Smoke Test\n");
        return 1;
    }

    std::printf("\nVERILATOR M3 KERNEL SMOKE PASS\n");
    return 0;
}
