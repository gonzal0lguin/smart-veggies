#include "mcp23017.h"

Mcp23017Valves::Mcp23017Valves(I2cBus& bus, uint8_t address, const uint8_t* pins, uint8_t count, bool activeLow)
    : bus_(bus), addr_(address), count_(count > MAX_VALVES ? MAX_VALVES : count), activeLow_(activeLow) {
    for (uint8_t i = 0; i < count_; i++) {
        pins_[i] = pins[i] & 0x0F;
        mask_ |= (uint16_t)(1u << pins_[i]);
    }
}

bool Mcp23017Valves::read16(uint8_t reg, uint16_t& v) {
    uint8_t b[2];
    if (!bus_.read(addr_, reg, b, 2)) return errors_++, false;
    v = (uint16_t)(b[0] | (b[1] << 8));
    return true;
}

bool Mcp23017Valves::write16(uint8_t reg, uint16_t v) {
    const uint8_t b[2] = {(uint8_t)(v & 0xFF), (uint8_t)(v >> 8)};
    if (!bus_.write(addr_, reg, b, 2)) return errors_++, false;
    return true;
}

uint16_t Mcp23017Valves::levels() const {
    uint16_t v = 0;
    for (uint8_t i = 0; i < count_; i++) {
        bool on = want_ & (1u << i);
        if (on != activeLow_) v |= (uint16_t)(1u << pins_[i]);
    }
    return v;
}

// Latches first, direction second: a pin never becomes an output with the
// wrong level on it. Pins that are not ours keep whatever they have.
bool Mcp23017Valves::sync() {
    uint16_t olat, iodir;
    present_ = false;
    if (!read16(REG_OLAT, olat) || !read16(REG_IODIR, iodir)) return false;
    const uint16_t wantOlat = (uint16_t)((olat & ~mask_) | levels());
    const uint16_t wantIodir = (uint16_t)(iodir & ~mask_);
    if (olat != wantOlat && !write16(REG_OLAT, wantOlat)) return false;
    if (iodir != wantIodir && !write16(REG_IODIR, wantIodir)) return false;
    present_ = true;
    return true;
}

bool Mcp23017Valves::begin() {
    want_ = 0;
    return sync();
}

bool Mcp23017Valves::set(uint8_t i, bool on) {
    if (i >= count_) return false;
    if (on) want_ |= (uint8_t)(1u << i);
    else want_ &= (uint8_t)~(1u << i);
    return sync();
}

bool Mcp23017Valves::refresh() {
    uint16_t olat, iodir;
    // Was anything wrong before we fix it? (reset chip, or a bit flipped)
    bool ok = read16(REG_OLAT, olat) && read16(REG_IODIR, iodir);
    bool wrong = ok && ((olat & mask_) != levels() || (iodir & mask_) != 0);
    if (!ok) return present_ = false, false;
    if (!wrong) return present_ = true, true;
    if (!sync()) return false;
    restored_++;
    return true;
}
