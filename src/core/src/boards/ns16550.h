#pragma once

#include <deque>

#include "m2/common/types.h"

namespace m2 {

/// NS16550 register interface for an unconnected RS-232 port.
/// Local loopback lets the guest test the UART without an external device.
class Ns16550 {
public:
    u8 Read(PhysAddr offset) {
        const bool divisor_latch = (line_control_ & 0x80U) != 0;
        switch (offset) {
            case 0:
                if (divisor_latch) return divisor_low_;
                if (receive_.empty()) return 0;
                return PopReceive();
            case 1: return divisor_latch ? divisor_high_ : interrupt_enable_;
            case 2: return static_cast<u8>((fifo_enabled_ ? 0xc0U : 0U) | InterruptReason());
            case 3: return line_control_;
            case 4: return modem_control_;
            case 5: {
                const u8 status = static_cast<u8>(0x60U | (receive_.empty() ? 0U : 1U) | (overrun_ ? 2U : 0U));
                overrun_ = false;
                return status;
            }
            case 6:
                if (!(modem_control_ & 0x10U)) return 0;
                return static_cast<u8>(((modem_control_ & 1U) << 5U) | ((modem_control_ & 2U) << 3U) |
                                       ((modem_control_ & 0x0cU) << 4U));
            case 7: return scratch_;
            case 0x10: return board_control_;
            default: return 0;
        }
    }

    void Write(PhysAddr offset, u8 value) {
        const bool divisor_latch = (line_control_ & 0x80U) != 0;
        switch (offset) {
            case 0:
                if (divisor_latch) divisor_low_ = value;
                else if (modem_control_ & 0x10U) {
                    if (receive_.size() < (fifo_enabled_ ? 16U : 1U)) receive_.push_back(value);
                    else overrun_ = true;
                }
                break;
            case 1:
                if (divisor_latch) divisor_high_ = value;
                else interrupt_enable_ = value & 0x0fU;
                break;
            case 2: {
                const bool enable = (value & 1U) != 0;
                if (enable != fifo_enabled_ || (value & 2U)) receive_.clear();
                fifo_enabled_ = enable;
                break;
            }
            case 3: line_control_ = value; break;
            case 4: modem_control_ = value & 0x1fU; break;
            case 7: scratch_ = value; break;
            case 0x10: board_control_ = value; break;
            default: break;
        }
    }

private:
    u8 PopReceive() {
        const u8 value = receive_.front();
        receive_.pop_front();
        return value;
    }

    [[nodiscard]] u8 InterruptReason() const noexcept {
        if ((interrupt_enable_ & 4U) && overrun_) return 6;
        if ((interrupt_enable_ & 1U) && !receive_.empty()) return 4;
        if (interrupt_enable_ & 2U) return 2;
        return 1;
    }

    std::deque<u8> receive_;
    u8 divisor_low_ = 0, divisor_high_ = 0, interrupt_enable_ = 0;
    u8 line_control_ = 0, modem_control_ = 0, scratch_ = 0, board_control_ = 0;
    bool fifo_enabled_ = false, overrun_ = false;
};

}  // namespace m2
