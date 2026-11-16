#include "valve_current.h"

namespace power {

static uint8_t popcount8(uint8_t v) {
    uint8_t n = 0;
    for (; v; v &= (uint8_t)(v - 1)) n++;
    return n;
}

Verdict ValveCurrentCheck::update(uint32_t nowMs, uint8_t valveMask, int32_t currentMa, bool inhibit) {
    if (!started_ || valveMask != mask_ || inhibit) {
        started_ = true;
        mask_ = valveMask;
        changeMs_ = nowMs;
        sum_ = 0;
        n_ = 0;
        judged_ = false;
        if (inhibit) {
            haveBase_ = false;
            judged_ = true;  // outputs that are on now cannot be judged any more
        }
        return Verdict::None;
    }
    if (nowMs - changeMs_ < cfg.settleMs) return Verdict::None;

    if (mask_ == 0) {
        base_ = haveBase_ ? base_ + (currentMa - base_) / 4 : currentMa;
        haveBase_ = true;
        judged_ = false;
        return Verdict::None;
    }
    if (judged_ || !haveBase_) return Verdict::None;

    sum_ += currentMa;
    n_++;
    if (nowMs - changeMs_ < (uint32_t)cfg.settleMs + cfg.windowMs) return Verdict::None;

    judged_ = true;
    judgedMask_ = mask_;
    delta_ = (int32_t)(sum_ / (int64_t)n_) - base_;
    const int32_t valves = popcount8(mask_);
    if (cfg.minMa && delta_ < valves * (int32_t)cfg.minMa) return Verdict::Low;
    if (cfg.maxMa && delta_ > valves * (int32_t)cfg.maxMa) return Verdict::High;
    return Verdict::Ok;
}

}  // namespace power
