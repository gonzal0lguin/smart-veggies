#ifdef ARDUINO
#include "valves.h"

ValveBank::ValveBank(const int8_t* pins, uint8_t count, bool activeLow)
    : driver_(&gpio_), count_(count > MAX_VALVES ? MAX_VALVES : count) {
    for (uint8_t i = 0; i < count_; i++) gpio_.pins[i] = pins[i];
    gpio_.count = count_;
    gpio_.activeLow = activeLow;
}

ValveBank::ValveBank(ValveDriver& driver, uint8_t count) : driver_(&driver), count_(count > MAX_VALVES ? MAX_VALVES : count) {}

bool ValveBank::GpioDriver::set(uint8_t i, bool on) {
    digitalWrite(pins[i], (on != activeLow) ? HIGH : LOW);
    return true;
}

bool ValveBank::GpioDriver::begin() {
    for (uint8_t i = 0; i < count; i++) {
        set(i, false);  // set the level first so the relay does not click at start-up
        pinMode(pins[i], OUTPUT);
        set(i, false);
    }
    return true;
}

bool ValveBank::begin() {
    for (uint8_t i = 0; i < count_; i++) open_[i] = false;
    driverOk_ = driver_->begin();
    return driverOk_;
}

bool ValveBank::open(uint8_t i, uint32_t maxMs) {
    if (i >= count_ || maxMs == 0) return false;
    if (exclusive_)
        for (uint8_t j = 0; j < count_; j++)
            if (j != i) close(j);
    if (!driver_->set(i, true)) {
        // Unknown output state: ask for "off" (the driver keeps trying) and report it.
        driver_->set(i, false);
        driverOk_ = false;
        open_[i] = false;
        return false;
    }
    open_[i] = true;
    openedAt_[i] = millis();
    limitMs_[i] = maxMs;
    return true;
}

void ValveBank::close(uint8_t i) {
    if (i >= count_) return;
    if (!driver_->set(i, false)) driverOk_ = false;  // the driver retries in refresh()
    open_[i] = false;
}

void ValveBank::closeAll() {
    for (uint8_t i = 0; i < count_; i++) close(i);
}

void ValveBank::tick() {
    uint32_t now = millis();
    for (uint8_t i = 0; i < count_; i++)
        if (open_[i] && now - openedAt_[i] >= limitMs_[i]) close(i);
    if (now - lastRefresh_ >= 1000) {
        lastRefresh_ = now;
        driverOk_ = driver_->refresh();
    }
}

bool ValveBank::anyOpen() const {
    for (uint8_t i = 0; i < count_; i++)
        if (open_[i]) return true;
    return false;
}

uint32_t ValveBank::remainingMs(uint8_t i) const {
    if (!isOpen(i)) return 0;
    uint32_t elapsed = millis() - openedAt_[i];
    return elapsed >= limitMs_[i] ? 0 : limitMs_[i] - elapsed;
}
#endif
