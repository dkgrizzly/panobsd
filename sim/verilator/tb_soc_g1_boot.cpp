// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBSD G1 Verilator Two-Stage Boot Test (ROM -> 1 MB Flash PBCG -> ISP1760 USB /vmunix)

#include <cstdint>
#include <cstdio>
#include <string>
#include "Vsoc_g1_sim_top.h"
#include "verilated.h"
#include "isp1760_sim_model.hpp"

int main(int argc, char **argv)
{
    Verilated::commandArgs(argc, argv);

    Vsoc_g1_sim_top *top = new Vsoc_g1_sim_top;
    Isp1760SimModel isp;
    if (!isp.load_msc_image("build/g1_boot_usb.img")) {
        std::fprintf(stderr, "FAIL: cannot open build/g1_boot_usb.img\n");
        delete top;
        return 1;
    }

    top->clk_100  = 0;
    top->clk_50   = 0;
    top->clk_25   = 0;
    top->rst_n    = 0;
    top->button   = 0; // Active-high on G1: 0 = unpressed
    top->uart_rxd = 1;
    top->usb_irq  = 1;
    top->sim_usb_d_i = 0xFFFFu;

    const int BIT_CLKS = 217; // 115200 baud @ 25 MHz
    int rx_state = 0;
    int rx_cnt   = 0;
    int rx_byte  = 0;
    int prev_txd = 1;
    std::string uart_log;

    bool passed = false;
    bool failed = false;
    const uint64_t max_cycles_25 = 40000000ULL;

    for (uint64_t cyc25 = 0; cyc25 < max_cycles_25; cyc25++) {
        if (cyc25 == 10)
            top->rst_n = 1;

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

        if (uart_log.find("FAIL\n") != std::string::npos ||
            uart_log.find("ERR\n") != std::string::npos ||
            uart_log.find("ERROR") != std::string::npos) {
            failed = true;
            break;
        }

        if (uart_log.find("panoboot") != std::string::npos &&
            uart_log.find("G1_BOOT_KERNEL_PASS") != std::string::npos) {
            passed = true;
            break;
        }
    }

    delete top;

    if (!passed || failed) {
        std::fprintf(stderr, "\nFAIL G1 Verilator Two-Stage Boot Test\n");
        return 1;
    }

    std::printf("\nVERILATOR G1 BOOT PASS\n");
    return 0;
}
