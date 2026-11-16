#pragma once
// How long the service WiFi stays up: it is opened for a number of minutes and
// every request from the phone starts that time again. Pure logic, host-tested.
#include <stdint.h>

namespace svc {

class Window {
   public:
    void open(uint32_t nowMs, uint16_t minutes) {
        active_ = minutes != 0;
        lengthMs_ = (uint32_t)minutes * 60000UL;
        since_ = nowMs;
    }
    void close() { active_ = false; }
    // A request arrived: the time starts again.
    void touch(uint32_t nowMs) {
        if (active_) since_ = nowMs;
    }
    // Holds the window open (a firmware upload in progress) until release().
    void hold() { held_ = true; }
    void release(uint32_t nowMs) {
        held_ = false;
        touch(nowMs);
    }
    // True once, at the moment the time runs out.
    bool expired(uint32_t nowMs) {
        if (!active_ || held_ || nowMs - since_ < lengthMs_) return false;
        active_ = false;
        return true;
    }
    bool active() const { return active_; }
    uint32_t secondsLeft(uint32_t nowMs) const {
        if (!active_) return 0;
        uint32_t used = nowMs - since_;
        return used >= lengthMs_ ? 0 : (lengthMs_ - used + 999) / 1000;
    }

   private:
    bool active_ = false, held_ = false;
    uint32_t since_ = 0, lengthMs_ = 0;
};

}  // namespace svc
