// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBSD M1 Verilator Full-SoC MMU / TLB / U-mode / A / B Verification Harness

#include <cstdio>
#include <cstdlib>
#include <string>
#include "Vsoc_g2_sim_top.h"
#include "verilated.h"

int main(int argc, char **argv)
{
    Verilated::commandArgs(argc, argv);

    Vsoc_g2_sim_top *top = new Vsoc_g2_sim_top;
    top->clk_50  = 0;
    top->clk_100 = 0;
    top->rst_n   = 0;
    top->button  = 1; // Active-LOW on G2
    top->uart_rxd = 1;

    // UART 115200 baud @ 50 MHz clk_50 = 434 clk_50 cycles per bit
    const int BIT_CLKS = 434;
    int rx_state = 0;
    int rx_cnt   = 0;
    int rx_byte  = 0;
    int prev_txd = 1;
    std::string uart_log;

    bool passed = false;
    bool failed = false;
    const uint64_t max_cycles_50 = 2000000ULL;

    for (uint64_t cyc50 = 0; cyc50 < max_cycles_50; cyc50++) {
        if (cyc50 == 10)
            top->rst_n = 1;

        // Emulate: always #5 clk_100 = ~clk_100; always @(posedge clk_100) clk_50 <= ~clk_50;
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

        if (uart_log.find("M1_MMU_PASS\n") != std::string::npos) {
            passed = true;
            break;
        }
        if (uart_log.find("M1_FAIL:") != std::string::npos &&
            uart_log.find('\n', uart_log.find("M1_FAIL:")) != std::string::npos) {
            failed = true;
            break;
        }
    }

    delete top;

    if (!passed || failed) {
        std::fprintf(stderr, "\nFAIL M1 Verilator MMU: uart_log='%s'\n", uart_log.c_str());
        return 1;
    }

    std::printf("VERILATOR M1 MMU/TLB/A/B PASS\n");
    return 0;
}
