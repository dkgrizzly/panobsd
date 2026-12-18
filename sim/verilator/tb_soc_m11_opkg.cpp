// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBSD M11 Verilator opkg Package Manager Verification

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
        WAIT_ARCH,
        WAIT_INSTALL,
        WAIT_RUN,
        WAIT_REMOVE,
        DONE
    } stage = WAIT_BOOT;

    size_t stage_mark = 0;
    uint64_t prompt_hold_cyc = 0;

    bool sending = false;
    bool passed  = false;
    bool failed  = false;
    const uint64_t max_cycles_50 = 1200000000ULL;
    uint64_t cyc50 = 0;

    for (cyc50 = 0; cyc50 < max_cycles_50; cyc50++) {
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
            size_t fail_pos = uart_log.find("Collected errors:", stage_mark);
            if (fail_pos != std::string::npos &&
                uart_log.find("# ", fail_pos) != std::string::npos) {
                failed = true;
                break;
            }
            size_t m11_fail_pos = uart_log.find("M11_OPKG_FAIL", stage_mark);
            if (m11_fail_pos != std::string::npos &&
                uart_log.find('\n', m11_fail_pos) != std::string::npos) {
                failed = true;
                break;
            }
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
                    if (cyc50 - prompt_hold_cyc > 100000) {
                        stage_mark = p + 2;
                        tx_buf = "opkg --version && opkg print-architecture\n";
                        tx_pos = 0;
                        sending = true;
                        prompt_hold_cyc = 0;
                        stage = WAIT_ARCH;
                    }
                }
            }
        } else if (stage == WAIT_ARCH) {
            size_t ver_pos = uart_log.find("0.3.2-PanoBSD", stage_mark);
            size_t arch_pos = uart_log.find("arch riscv32 10", stage_mark);
            if (ver_pos != std::string::npos && arch_pos != std::string::npos) {
                size_t after = (ver_pos > arch_pos) ? ver_pos : arch_pos;
                size_t p = uart_log.find("# ", after);
                if (p != std::string::npos) {
                    stage_mark = p + 2;
                    tx_buf = "opkg install /var/cache/opkg/lsx-0.1_riscv32.ar && opkg list-installed\n";
                    tx_pos = 0;
                    sending = true;
                    stage = WAIT_INSTALL;
                }
            }
        } else if (stage == WAIT_INSTALL) {
            size_t lsx_pos = uart_log.find("lsx - 0.1", stage_mark);
            if (lsx_pos != std::string::npos) {
                size_t p = uart_log.find("# ", lsx_pos);
                if (p != std::string::npos) {
                    stage_mark = p + 2;
                    tx_buf = "/usr/local/bin/lsx /bin && echo M11_LSX_OK\n";
                    tx_pos = 0;
                    sending = true;
                    stage = WAIT_RUN;
                }
            }
        } else if (stage == WAIT_RUN) {
            size_t cmd_nl = uart_log.find('\n', stage_mark);
            if (cmd_nl != std::string::npos) {
                size_t ok_pos = uart_log.find("M11_LSX_OK", cmd_nl + 1);
                if (ok_pos != std::string::npos) {
                    size_t sh_pos = uart_log.find("sh", cmd_nl + 1);
                    if (sh_pos == std::string::npos || sh_pos >= ok_pos) {
                        failed = true;
                        break;
                    }
                    size_t p = uart_log.find("# ", ok_pos);
                    if (p != std::string::npos) {
                        stage_mark = p + 2;
                        tx_buf = "opkg remove lsx && test ! -f /usr/local/bin/lsx && echo M11_OPKG_PASS\n";
                        tx_pos = 0;
                        sending = true;
                        stage = WAIT_REMOVE;
                    }
                }
            }
        } else if (stage == WAIT_REMOVE) {
            size_t cmd_nl = uart_log.find('\n', stage_mark);
            if (cmd_nl != std::string::npos) {
                size_t rem_pos = uart_log.find("Removing package lsx from root...", cmd_nl + 1);
                size_t pass_pos = uart_log.find("M11_OPKG_PASS", cmd_nl + 1);
                if (rem_pos != std::string::npos && pass_pos != std::string::npos && pass_pos > rem_pos) {
                    size_t p = uart_log.find("# ", pass_pos);
                    if (p != std::string::npos) {
                        passed = true;
                        stage = DONE;
                        break;
                    }
                }
            }
        }
    }

    delete top;

    if (!passed || failed) {
        std::fprintf(stderr, "\nFAIL M11 opkg Verilator Test (stage=%d cyc=%llu)\n",
                     static_cast<int>(stage),
                     static_cast<unsigned long long>(cyc50));
        return 1;
    }

    std::printf("\nVERILATOR M11 OPKG PASS\n");
    return 0;
}
