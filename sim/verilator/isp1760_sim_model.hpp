// SPDX-License-Identifier: GPL-3.0-or-later
// Clean-Room Behavioral NXP ISP1760BE + USB2513 Hub + HID Keyboard + MSC BOT Model

#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

class Isp1760SimModel {
public:
    static constexpr uint32_t SRAM_SIZE = 0x10000u; // 64 KB ISP1760 address window

    Isp1760SimModel()
    {
        reset();
    }

    bool load_msc_image(const char *path)
    {
        FILE *f = std::fopen(path, "rb");
        if (!f)
            return false;
        std::fseek(f, 0, SEEK_END);
        long sz = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        if (sz <= 0 || (sz % 512L) != 0L) {
            std::fclose(f);
            return false;
        }
        msc_img_.resize(static_cast<size_t>(sz));
        size_t got = std::fread(msc_img_.data(), 1, msc_img_.size(), f);
        std::fclose(f);
        if (got != msc_img_.size()) {
            msc_img_.clear();
            return false;
        }
        msc_attached_ = true;
        return true;
    }

    void set_msc_attached(bool attached) { msc_attached_ = attached; }

    void push_key(uint8_t usage, uint8_t mods = 0u)
    {
        HidReport r{};
        r.bytes[0] = mods;
        r.bytes[2] = usage;
        kbd_queue_.push_back(r);
        HidReport rel{};
        kbd_queue_.push_back(rel);
    }

    const std::vector<uint8_t> &msc_bytes() const { return msc_img_; }

    void reset()
    {
        std::memset(sram_, 0, sizeof(sram_));
        usbcmd_     = 0u;
        configflag_ = 0u;
        portsc1_    = 0x00001001u; // PP=1, CCS=1 (USB2513 hub always attached on root port)
        hw_mode_    = 0u;
        scratch_    = 0u;
        buf_status_ = 0u;
        mem_reg_    = 0u;
        port1_ctrl_ = 0u;
        atl_done_   = 0u;
        atl_skip_   = 0xFFFFFFFFu;
        atl_last_   = 1u;
        int_done_   = 0u;
        int_skip_   = 0xFFFFFFFFu;
        int_last_   = 1u;
        hub_addr_   = 0u;
        msc_addr_   = 0u;
        kbd_addr_   = 0u;
        pend_addr_who_ = 0;
        pend_addr_val_ = 0u;
        hub_p1_st_  = msc_attached_ ? 0x0501u : 0x0100u; // Power + HS CCS
        hub_p2_st_  = 0x0101u;                           // Power + FS CCS
        hub_p1_chg_ = msc_attached_ ? 0x0001u : 0x0000u;
        hub_p2_chg_ = 0x0001u;
        bot_stage_  = BOT_IDLE;
        bot_tag_    = 0u;
        bot_len_    = 0u;
        bot_lba_    = 0u;
        bot_secs_   = 0u;
        bot_csw_st_ = 0u;
        bot_pos_    = 0u;
        prev_wr_n_  = true;
        prev_rd_n_  = true;
        atl_pend_delay_ = 0;
        int_pend_delay_ = 0;
    }

    template <typename TopT>
    void eval(TopT *top)
    {
        if (!top->rst_n || !top->usb_rst_n) {
            bool had_img = !msc_img_.empty();
            bool was_att = msc_attached_;
            if (had_img && was_att) {
                reset();
                msc_attached_ = true;
                hub_p1_st_    = 0x0501u;
                hub_p1_chg_   = 0x0001u;
            } else {
                reset();
            }
            top->usb_irq = 1; // inactive high
            top->sim_usb_d_i = 0xFFFFu;
            return;
        }

        top->usb_irq = 1;

        bool cs_n = (top->usb_cs_n & 1u) != 0u;
        bool rd_n = (top->usb_rd_n & 1u) != 0u;
        bool wr_n = (top->usb_wr_n & 1u) != 0u;
        uint32_t addr = (static_cast<uint32_t>(top->usb_a) << 1) & 0x3FFFEu;

        // Latch async write on rising edge of wr_n while cs_n is low
        if (!cs_n && !prev_wr_n_ && wr_n) {
            wr16(addr, static_cast<uint16_t>(top->sim_usb_d_o & 0xFFFFu));
        }

        // Drive combinational read data whenever cs_n == 0 and rd_n == 0
        if (!cs_n && !rd_n) {
            uint16_t val = rd16(addr);
            top->sim_usb_d_i = val;
        } else {
            top->sim_usb_d_i = 0xFFFFu;
        }

        // Clear *_DONE on rising edge of rd_n after a DONE register read
        if (!cs_n && !prev_rd_n_ && rd_n) {
            uint32_t reg_off = addr & 0xFFFFFFFCu;
            bool is_lo = ((addr & 2u) == 0u);
            if (reg_off == 0x0150u && is_lo)
                atl_done_ = 0u;
            else if (reg_off == 0x0140u && is_lo)
                int_done_ = 0u;
        }

        prev_wr_n_ = wr_n;
        prev_rd_n_ = rd_n;

        // Complete armed ATL PTD immediately as fallback if triggered via ATL_SKIP/PTD0 write
        if ((buf_status_ & 0x01u) && (atl_skip_ & 0x01u) == 0u) {
            uint32_t dw0 = rd32_sram(0x0C00u);
            uint32_t dw3 = rd32_sram(0x0C0Cu);
            if ((dw0 & 1u) && (dw3 & 0x80000000u)) {
                execute_atl_ptd0();
            }
        }
        atl_pend_delay_ = 0;

        // Service active INT PTDs (HID boot keyboard reports)
        if ((buf_status_ & 0x02u) && !kbd_queue_.empty()) {
            if (++int_pend_delay_ >= 32) {
                int_pend_delay_ = 0;
                service_int_ptds();
            }
        } else {
            int_pend_delay_ = 0;
        }
    }

private:
    struct HidReport {
        uint8_t bytes[8];
    };

    enum BotStage {
        BOT_IDLE = 0,
        BOT_DATA_IN,
        BOT_DATA_OUT,
        BOT_CSW
    };

    uint8_t  sram_[SRAM_SIZE];
    uint32_t usbcmd_, configflag_, portsc1_, hw_mode_, scratch_;
    uint32_t buf_status_, mem_reg_, port1_ctrl_;
    uint32_t atl_done_, atl_skip_, atl_last_;
    uint32_t int_done_, int_skip_, int_last_;

    uint8_t  hub_addr_, msc_addr_, kbd_addr_;
    int      pend_addr_who_ = 0;
    uint8_t  pend_addr_val_ = 0u;
    uint16_t hub_p1_st_, hub_p2_st_;
    uint16_t hub_p1_chg_, hub_p2_chg_;
    bool     msc_attached_ = false;
    std::vector<uint8_t> msc_img_;
    std::deque<HidReport> kbd_queue_;

    BotStage bot_stage_;
    uint32_t bot_tag_, bot_len_, bot_lba_, bot_pos_;
    uint16_t bot_secs_;
    uint8_t  bot_csw_st_;
    std::vector<uint8_t> bot_buf_;

    bool prev_wr_n_, prev_rd_n_;
    int  atl_pend_delay_, int_pend_delay_;

    uint32_t rd32_sram(uint32_t off) const
    {
        if (off + 3u >= SRAM_SIZE) return 0u;
        return static_cast<uint32_t>(sram_[off]) |
               (static_cast<uint32_t>(sram_[off + 1u]) << 8) |
               (static_cast<uint32_t>(sram_[off + 2u]) << 16) |
               (static_cast<uint32_t>(sram_[off + 3u]) << 24);
    }

    void wr32_sram(uint32_t off, uint32_t v)
    {
        if (off + 3u >= SRAM_SIZE) return;
        sram_[off + 0u] = static_cast<uint8_t>(v & 0xFFu);
        sram_[off + 1u] = static_cast<uint8_t>((v >> 8) & 0xFFu);
        sram_[off + 2u] = static_cast<uint8_t>((v >> 16) & 0xFFu);
        sram_[off + 3u] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    }

    static void set_u16_hi_or_lo(uint32_t &reg, uint32_t addr, uint16_t v)
    {
        if (addr & 2u)
            reg = (reg & 0x0000FFFFu) | (static_cast<uint32_t>(v) << 16);
        else
            reg = (reg & 0xFFFF0000u) | static_cast<uint32_t>(v);
    }

    uint16_t rd16(uint32_t addr) const
    {
        if (addr >= 0x0800u && addr < SRAM_SIZE) {
            return static_cast<uint16_t>(sram_[addr]) |
                   (static_cast<uint16_t>(sram_[addr + 1u]) << 8);
        }
        uint32_t reg = 0u;
        switch (addr & 0xFFFFFFFCu) {
        case 0x0020u: reg = usbcmd_; break;
        case 0x0060u: reg = configflag_; break;
        case 0x0064u: reg = portsc1_; break;
        case 0x0140u: reg = int_done_; break;
        case 0x0144u: reg = int_skip_; break;
        case 0x0148u: reg = int_last_; break;
        case 0x0150u: reg = atl_done_; break;
        case 0x0154u: reg = atl_skip_; break;
        case 0x0158u: reg = atl_last_; break;
        case 0x0300u: reg = hw_mode_; break;
        case 0x0304u: reg = 0x00011760u; break; // ISP1760BE
        case 0x0308u: reg = scratch_; break;
        case 0x0334u: reg = buf_status_; break;
        case 0x033Cu: reg = mem_reg_; break;
        case 0x0374u: reg = port1_ctrl_; break;
        default:      reg = 0u; break;
        }
        return (addr & 2u) ? static_cast<uint16_t>(reg >> 16) : static_cast<uint16_t>(reg & 0xFFFFu);
    }

    void wr16(uint32_t addr, uint16_t v)
    {
        if (addr >= 0x0800u && addr + 1u < SRAM_SIZE) {
            sram_[addr + 0u] = static_cast<uint8_t>(v & 0xFFu);
            sram_[addr + 1u] = static_cast<uint8_t>(v >> 8);
            return;
        }
        switch (addr & 0xFFFFFFFCu) {
        case 0x0020u:
            set_u16_hi_or_lo(usbcmd_, addr, v);
            usbcmd_ &= ~2u; // HCReset self-clears immediately
            break;
        case 0x0060u: set_u16_hi_or_lo(configflag_, addr, v); break;
        case 0x0064u:
            if ((addr & 2u) == 0u) {
                bool was_rst = (portsc1_ & (1u << 8)) != 0u;
                bool now_rst = (v & (1u << 8)) != 0u;
                portsc1_ = (portsc1_ & 0xFFFF0000u) | (static_cast<uint32_t>(v) & ~(1u << 2));
                if (was_rst && !now_rst) {
                    portsc1_ |= (1u << 2) | (1u << 0); // Port enabled + connected (HS hub)
                }
            } else {
                set_u16_hi_or_lo(portsc1_, addr, v);
            }
            break;
        case 0x0144u: set_u16_hi_or_lo(int_skip_, addr, v); break;
        case 0x0148u: set_u16_hi_or_lo(int_last_, addr, v); break;
        case 0x0154u: set_u16_hi_or_lo(atl_skip_, addr, v); break;
        case 0x0158u: set_u16_hi_or_lo(atl_last_, addr, v); break;
        case 0x0300u: set_u16_hi_or_lo(hw_mode_, addr, v); break;
        case 0x0308u: set_u16_hi_or_lo(scratch_, addr, v); break;
        case 0x030Cu:
            if ((addr & 2u) == 0u && (v & 1u)) {
                usbcmd_ = 0u;
                atl_done_ = 0u;
                int_done_ = 0u;
                atl_skip_ = 0xFFFFFFFFu;
                int_skip_ = 0xFFFFFFFFu;
                buf_status_ = 0u;
            }
            break;
        case 0x0334u:
            set_u16_hi_or_lo(buf_status_, addr, v);
            if ((addr & 2u) != 0u && (buf_status_ & 0x01u) && (atl_skip_ & 0x01u) == 0u) {
                uint32_t dw0 = rd32_sram(0x0C00u);
                uint32_t dw3 = rd32_sram(0x0C0Cu);
                if ((dw0 & 1u) && (dw3 & 0x80000000u))
                    execute_atl_ptd0();
            }
            break;
        case 0x033Cu: set_u16_hi_or_lo(mem_reg_, addr, v); break;
        case 0x0374u: set_u16_hi_or_lo(port1_ctrl_, addr, v); break;
        default: break;
        }
    }

    int target_dev(uint8_t addr) const
    {
        if (addr == 0u) {
            if (hub_addr_ == 0u) return 1; // hub
            if ((hub_p1_st_ & (1u << 1)) && msc_addr_ == 0u && msc_attached_) return 2; // msc
            if ((hub_p2_st_ & (1u << 1)) && kbd_addr_ == 0u) return 3; // kbd
            return 0;
        }
        if (addr == hub_addr_) return 1;
        if (addr == msc_addr_ && msc_attached_) return 2;
        if (addr == kbd_addr_) return 3;
        return 0;
    }

    void complete_ptd(uint32_t ptd_off, uint32_t dw3_bits, uint16_t xferred, uint8_t dt_next)
    {
        uint32_t dw0 = rd32_sram(ptd_off);
        uint32_t dw3 = (rd32_sram(ptd_off + 12u) & ~0x86007FFFu) |
                       (static_cast<uint32_t>(dt_next & 1u) << 25) |
                       (static_cast<uint32_t>(xferred & 0x7FFFu)) |
                       dw3_bits;
        wr32_sram(ptd_off + 12u, dw3);
        wr32_sram(ptd_off, dw0 & ~1u);
    }

    void execute_atl_ptd0()
    {
        uint32_t dw0 = rd32_sram(0x0C00u);
        uint32_t dw1 = rd32_sram(0x0C04u);
        uint32_t dw2 = rd32_sram(0x0C08u);
        uint32_t dw3 = rd32_sram(0x0C0Cu);

        uint16_t len     = static_cast<uint16_t>((dw0 >> 3) & 0x7FFFu);
        uint8_t  ep      = static_cast<uint8_t>(((dw0 >> 31) & 1u) | ((dw1 & 7u) << 1));
        uint8_t  devaddr = static_cast<uint8_t>((dw1 >> 3) & 0x7Fu);
        uint8_t  tok     = static_cast<uint8_t>((dw1 >> 10) & 3u); // 0=OUT, 1=IN, 2=SETUP
        uint16_t dsa     = static_cast<uint16_t>((dw2 >> 8) & 0xFFFFu);
        uint32_t pay_off = 0x0400u + (static_cast<uint32_t>(dsa) << 3);
        uint8_t  dt      = static_cast<uint8_t>((dw3 >> 25) & 1u);

        int who = target_dev(devaddr);
        if (who == 0 || pay_off + len > SRAM_SIZE) {
            complete_ptd(0x0C00u, (1u << 28), 0u, dt);
            atl_done_ |= 1u;
            return;
        }

        if (ep == 0u) {
            handle_ep0(who, tok, pay_off, len, dt);
        } else if (who == 2) {
            handle_msc_bulk(tok, pay_off, len, dt);
        } else {
            complete_ptd(0x0C00u, (1u << 30), 0u, dt); // HALT
        }
        atl_done_ |= 1u;
    }

    static std::vector<uint8_t> hid_report_desc()
    {
        return {
            0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x05, 0x07,
            0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01,
            0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x95, 0x01,
            0x75, 0x08, 0x81, 0x01, 0x95, 0x05, 0x75, 0x01,
            0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02,
            0x95, 0x01, 0x75, 0x03, 0x91, 0x01, 0x95, 0x06,
            0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x05, 0x07,
            0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0
        };
    }

    static std::vector<uint8_t> device_desc(int who)
    {
        if (who == 1) { // USB2513 HS Hub
            return { 18, 1, 0x00, 0x02, 0x09, 0x00, 0x01, 64,
                     0x24, 0x04, 0x13, 0x25, 0x00, 0x01, 0, 0, 0, 1 };
        }
        if (who == 2) { // High-Speed Mass Storage BOT
            return { 18, 1, 0x00, 0x02, 0x00, 0x00, 0x00, 64,
                     0x24, 0x04, 0x01, 0x17, 0x00, 0x01, 0, 0, 0, 1 };
        }
        // Full-Speed HID Boot Keyboard
        return { 18, 1, 0x10, 0x01, 0x00, 0x00, 0x00, 8,
                 0x5E, 0x04, 0x01, 0x00, 0x00, 0x01, 0, 0, 0, 1 };
    }

    static std::vector<uint8_t> config_desc(int who)
    {
        if (who == 1) {
            return {
                9, 2, 25, 0, 1, 1, 0, 0xE0, 1,
                9, 4, 0, 0, 1, 0x09, 0x00, 0x00, 0,
                7, 5, 0x81, 0x03, 1, 0, 12
            };
        }
        if (who == 2) {
            return {
                9, 2, 32, 0, 1, 1, 0, 0x80, 50,
                9, 4, 0, 0, 2, 0x08, 0x06, 0x50, 0,
                7, 5, 0x81, 0x02, 0x00, 0x02, 0,
                7, 5, 0x02, 0x02, 0x00, 0x02, 0
            };
        }
        return {
            9, 2, 34, 0, 1, 1, 0, 0xA0, 50,
            9, 4, 0, 0, 1, 0x03, 0x01, 0x01, 0,
            9, 0x21, 0x11, 0x01, 0, 1, 0x22, 63, 0,
            7, 5, 0x81, 0x03, 8, 0, 10
        };
    }

    void handle_ep0(int who, uint8_t tok, uint32_t pay_off, uint16_t len, uint8_t dt)
    {
        static uint8_t ep0_in_buf[512];
        static uint16_t ep0_in_len = 0;
        static uint16_t ep0_in_pos = 0;

        if (tok == 2u && len == 8u) { // SETUP
            uint8_t bmReq = sram_[pay_off + 0u];
            uint8_t bReq  = sram_[pay_off + 1u];
            uint16_t wVal = static_cast<uint16_t>(sram_[pay_off + 2u]) |
                            (static_cast<uint16_t>(sram_[pay_off + 3u]) << 8);
            uint16_t wIdx = static_cast<uint16_t>(sram_[pay_off + 4u]) |
                            (static_cast<uint16_t>(sram_[pay_off + 5u]) << 8);
            uint16_t wLen = static_cast<uint16_t>(sram_[pay_off + 6u]) |
                            (static_cast<uint16_t>(sram_[pay_off + 7u]) << 8);

            ep0_in_len = 0u;
            ep0_in_pos = 0u;

            if (bmReq == 0x80u && bReq == 0x06u) { // GET_DESCRIPTOR
                uint8_t dtype = static_cast<uint8_t>(wVal >> 8);
                std::vector<uint8_t> d;
                if (dtype == 1u) d = device_desc(who);
                else if (dtype == 2u) d = config_desc(who);
                if (!d.empty()) {
                    uint16_t copy_n = std::min<uint16_t>(wLen, static_cast<uint16_t>(d.size()));
                    std::memcpy(ep0_in_buf, d.data(), copy_n);
                    ep0_in_len = copy_n;
                }
            } else if (bmReq == 0x81u && bReq == 0x06u && (wVal >> 8) == 0x22u && who == 3) {
                auto rd = hid_report_desc();
                uint16_t copy_n = std::min<uint16_t>(wLen, static_cast<uint16_t>(rd.size()));
                std::memcpy(ep0_in_buf, rd.data(), copy_n);
                ep0_in_len = copy_n;
            } else if (bmReq == 0x00u && bReq == 0x05u) { // SET_ADDRESS (commit after status IN per USB 2.0)
                pend_addr_who_ = who;
                pend_addr_val_ = static_cast<uint8_t>(wVal & 0x7Fu);
            } else if (bmReq == 0xA0u && bReq == 0x06u && (wVal >> 8) == 0x29u && who == 1) {
                const uint8_t hd[9] = { 9, 0x29, 2, 0x00, 0x00, 2, 0, 0x00, 0xFF };
                uint16_t copy_n = std::min<uint16_t>(wLen, 9u);
                std::memcpy(ep0_in_buf, hd, copy_n);
                ep0_in_len = copy_n;
            } else if (bmReq == 0xA3u && bReq == 0x00u && who == 1) { // GET_PORT_STATUS
                uint16_t st = (wIdx == 1u) ? hub_p1_st_ : (wIdx == 2u ? hub_p2_st_ : 0u);
                uint16_t ch = (wIdx == 1u) ? hub_p1_chg_ : (wIdx == 2u ? hub_p2_chg_ : 0u);
                ep0_in_buf[0] = static_cast<uint8_t>(st & 0xFFu);
                ep0_in_buf[1] = static_cast<uint8_t>(st >> 8);
                ep0_in_buf[2] = static_cast<uint8_t>(ch & 0xFFu);
                ep0_in_buf[3] = static_cast<uint8_t>(ch >> 8);
                ep0_in_len = std::min<uint16_t>(wLen, 4u);
            } else if (bmReq == 0x23u && bReq == 0x03u && who == 1) { // SET_PORT_FEATURE
                if (wVal == 4u) { // PORT_RESET
                    if (wIdx == 1u && msc_attached_) {
                        hub_p1_st_ |= (1u << 1);
                        hub_p1_chg_ |= (1u << 4);
                    } else if (wIdx == 2u) {
                        hub_p2_st_ |= (1u << 1);
                        hub_p2_chg_ |= (1u << 4);
                    }
                }
            } else if (bmReq == 0x23u && bReq == 0x01u && who == 1) { // CLEAR_PORT_FEATURE
                if (wIdx == 1u && wVal >= 16u && wVal <= 20u)
                    hub_p1_chg_ &= ~(1u << (wVal - 16u));
                else if (wIdx == 2u && wVal >= 16u && wVal <= 20u)
                    hub_p2_chg_ &= ~(1u << (wVal - 16u));
            } else if (bmReq == 0xA1u && bReq == 0xFEu && who == 2) { // GET_MAX_LUN
                ep0_in_buf[0] = 0u;
                ep0_in_len = std::min<uint16_t>(wLen, 1u);
            }
            complete_ptd(0x0C00u, 0u, len, 1u);
        } else if (tok == 1u) { // IN
            uint16_t avail = (ep0_in_len > ep0_in_pos) ? static_cast<uint16_t>(ep0_in_len - ep0_in_pos) : 0u;
            uint16_t xfer  = std::min<uint16_t>(len, avail);
            if (xfer > 0u) {
                std::memcpy(&sram_[pay_off], ep0_in_buf + ep0_in_pos, xfer);
                ep0_in_pos += xfer;
            }
            if (len == 0u && pend_addr_who_ == who) {
                if (who == 1) hub_addr_ = pend_addr_val_;
                else if (who == 2) msc_addr_ = pend_addr_val_;
                else if (who == 3) kbd_addr_ = pend_addr_val_;
                pend_addr_who_ = 0;
            }
            complete_ptd(0x0C00u, 0u, xfer, dt ^ 1u);
        } else { // OUT status/data
            complete_ptd(0x0C00u, 0u, len, dt ^ 1u);
        }
    }

    static uint32_t rd32be_p(const uint8_t *p)
    {
        return (static_cast<uint32_t>(p[0]) << 24) |
               (static_cast<uint32_t>(p[1]) << 16) |
               (static_cast<uint32_t>(p[2]) << 8) |
               static_cast<uint32_t>(p[3]);
    }
    static void wr32be_p(uint8_t *p, uint32_t v)
    {
        p[0] = static_cast<uint8_t>(v >> 24);
        p[1] = static_cast<uint8_t>(v >> 16);
        p[2] = static_cast<uint8_t>(v >> 8);
        p[3] = static_cast<uint8_t>(v);
    }

    void handle_msc_bulk(uint8_t tok, uint32_t pay_off, uint16_t len, uint8_t dt)
    {
        if (tok == 0u) { // OUT
            if (bot_stage_ == BOT_IDLE && len == 31u &&
                sram_[pay_off + 0] == 0x55u && sram_[pay_off + 1] == 0x53u &&
                sram_[pay_off + 2] == 0x42u && sram_[pay_off + 3] == 0x43u) {
                const uint8_t *cbw = &sram_[pay_off];
                bot_tag_ = static_cast<uint32_t>(cbw[4]) |
                           (static_cast<uint32_t>(cbw[5]) << 8) |
                           (static_cast<uint32_t>(cbw[6]) << 16) |
                           (static_cast<uint32_t>(cbw[7]) << 24);
                bot_len_ = static_cast<uint32_t>(cbw[8]) |
                           (static_cast<uint32_t>(cbw[9]) << 8) |
                           (static_cast<uint32_t>(cbw[10]) << 16) |
                           (static_cast<uint32_t>(cbw[11]) << 24);
                uint8_t flags = cbw[12];
                const uint8_t *cdb = cbw + 15;
                bot_buf_.clear();
                bot_pos_ = 0u;
                bot_csw_st_ = 0u;

                uint32_t total_secs = static_cast<uint32_t>(msc_img_.size() / 512u);
                switch (cdb[0]) {
                case 0x12u: // INQUIRY
                    bot_buf_.assign(36, 0u);
                    bot_buf_[2] = 0x05u;
                    bot_buf_[4] = 31u;
                    std::memcpy(&bot_buf_[8],  "PANOBSD ", 8);
                    std::memcpy(&bot_buf_[16], "G1_USB_DISK     ", 16);
                    bot_stage_ = (bot_len_ > 0u) ? BOT_DATA_IN : BOT_CSW;
                    break;
                case 0x00u: // TEST UNIT READY
                    bot_stage_ = BOT_CSW;
                    break;
                case 0x03u: // REQUEST SENSE
                    bot_buf_.assign(18, 0u);
                    bot_buf_[0] = 0x70u;
                    bot_stage_ = (bot_len_ > 0u) ? BOT_DATA_IN : BOT_CSW;
                    break;
                case 0x25u: // READ CAPACITY (10)
                    bot_buf_.assign(8, 0u);
                    if (total_secs > 0u)
                        wr32be_p(&bot_buf_[0], total_secs - 1u);
                    wr32be_p(&bot_buf_[4], 512u);
                    bot_stage_ = BOT_DATA_IN;
                    break;
                case 0x28u: { // READ (10)
                    uint32_t lba = rd32be_p(&cdb[2]);
                    uint16_t cnt = (static_cast<uint16_t>(cdb[7]) << 8) | cdb[8];
                    uint32_t bytes = static_cast<uint32_t>(cnt) * 512u;
                    if (static_cast<size_t>(lba) * 512u + bytes <= msc_img_.size()) {
                        bot_buf_.assign(msc_img_.begin() + static_cast<size_t>(lba) * 512u,
                                        msc_img_.begin() + static_cast<size_t>(lba) * 512u + bytes);
                    } else {
                        bot_csw_st_ = 1u;
                    }
                    bot_stage_ = (bytes > 0u && bot_csw_st_ == 0u) ? BOT_DATA_IN : BOT_CSW;
                    break;
                }
                case 0x2Au: { // WRITE (10)
                    bot_lba_  = rd32be_p(&cdb[2]);
                    bot_secs_ = (static_cast<uint16_t>(cdb[7]) << 8) | cdb[8];
                    uint32_t bytes = static_cast<uint32_t>(bot_secs_) * 512u;
                    bot_buf_.clear();
                    bot_buf_.reserve(bytes);
                    bot_stage_ = (bytes > 0u && (flags & 0x80u) == 0u) ? BOT_DATA_OUT : BOT_CSW;
                    break;
                }
                default:
                    bot_csw_st_ = 1u;
                    bot_stage_ = BOT_CSW;
                    break;
                }
                complete_ptd(0x0C00u, 0u, len, dt ^ 1u);
                return;
            }
            if (bot_stage_ == BOT_DATA_OUT) {
                uint32_t expected = static_cast<uint32_t>(bot_secs_) * 512u;
                uint32_t take = std::min<uint32_t>(len, expected - static_cast<uint32_t>(bot_buf_.size()));
                bot_buf_.insert(bot_buf_.end(), &sram_[pay_off], &sram_[pay_off] + take);
                if (bot_buf_.size() >= expected) {
                    if (static_cast<size_t>(bot_lba_) * 512u + expected <= msc_img_.size()) {
                        std::memcpy(msc_img_.data() + static_cast<size_t>(bot_lba_) * 512u,
                                    bot_buf_.data(), expected);
                    } else {
                        bot_csw_st_ = 1u;
                    }
                    bot_stage_ = BOT_CSW;
                }
                complete_ptd(0x0C00u, 0u, static_cast<uint16_t>(take), dt ^ 1u);
                return;
            }
        } else if (tok == 1u) { // IN
            if (bot_stage_ == BOT_DATA_IN) {
                uint32_t rem  = static_cast<uint32_t>(bot_buf_.size()) - bot_pos_;
                uint16_t xfer = static_cast<uint16_t>(std::min<uint32_t>(len, rem));
                if (xfer > 0u) {
                    std::memcpy(&sram_[pay_off], bot_buf_.data() + bot_pos_, xfer);
                    bot_pos_ += xfer;
                }
                if (bot_pos_ >= bot_buf_.size())
                    bot_stage_ = BOT_CSW;
                complete_ptd(0x0C00u, 0u, xfer, dt ^ 1u);
                return;
            }
            if (bot_stage_ == BOT_CSW) {
                uint8_t csw[13] = {};
                csw[0] = 0x55u; csw[1] = 0x53u; csw[2] = 0x42u; csw[3] = 0x53u;
                csw[4] = static_cast<uint8_t>(bot_tag_ & 0xFFu);
                csw[5] = static_cast<uint8_t>((bot_tag_ >> 8) & 0xFFu);
                csw[6] = static_cast<uint8_t>((bot_tag_ >> 16) & 0xFFu);
                csw[7] = static_cast<uint8_t>((bot_tag_ >> 24) & 0xFFu);
                csw[12] = bot_csw_st_;
                uint16_t xfer = std::min<uint16_t>(len, 13u);
                std::memcpy(&sram_[pay_off], csw, xfer);
                bot_stage_ = BOT_IDLE;
                complete_ptd(0x0C00u, 0u, xfer, dt ^ 1u);
                return;
            }
        }
        complete_ptd(0x0C00u, (1u << 30), 0u, dt);
    }

    void service_int_ptds()
    {
        for (uint8_t slot = 0u; slot < 8u && !kbd_queue_.empty(); slot++) {
            if (int_skip_ & (1u << slot))
                continue;
            uint32_t ptd_off = 0x0800u + static_cast<uint32_t>(slot) * 32u;
            uint32_t dw0 = rd32_sram(ptd_off);
            uint32_t dw1 = rd32_sram(ptd_off + 4u);
            uint32_t dw2 = rd32_sram(ptd_off + 8u);
            uint32_t dw3 = rd32_sram(ptd_off + 12u);
            if ((dw0 & 1u) == 0u || (dw3 & 0x80000000u) == 0u)
                continue;
            uint8_t devaddr = static_cast<uint8_t>((dw1 >> 3) & 0x7Fu);
            if (devaddr != kbd_addr_ || kbd_addr_ == 0u)
                continue;
            uint16_t dsa = static_cast<uint16_t>((dw2 >> 8) & 0xFFFFu);
            uint32_t pay_off = 0x0400u + (static_cast<uint32_t>(dsa) << 3);
            if (pay_off + 8u > SRAM_SIZE)
                continue;
            const HidReport &rep = kbd_queue_.front();
            std::memcpy(&sram_[pay_off], rep.bytes, 8u);
            kbd_queue_.pop_front();
            uint8_t dt = static_cast<uint8_t>((dw3 >> 25) & 1u);
            complete_ptd(ptd_off, 0u, 8u, dt ^ 1u);
            int_done_ |= (1u << slot);
            break;
        }
    }
};
