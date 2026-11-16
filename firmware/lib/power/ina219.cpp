#include "ina219.h"

// The INA219 sends and expects the high byte first.
bool Ina219::read16(uint8_t reg, uint16_t& v) {
    uint8_t b[2];
    if (!bus_.read(addr_, reg, b, 2)) return errors_++, false;
    v = (uint16_t)((b[0] << 8) | b[1]);
    return true;
}

bool Ina219::write16(uint8_t reg, uint16_t v) {
    const uint8_t b[2] = {(uint8_t)(v >> 8), (uint8_t)(v & 0xFF)};
    if (!bus_.write(addr_, reg, b, 2)) return errors_++, false;
    return true;
}

bool Ina219::begin() {
    uint16_t cfg;
    present_ = write16(REG_CONFIG, CONFIG) && read16(REG_CONFIG, cfg) && cfg == CONFIG;
    return present_;
}

bool Ina219::read(Reading& out) {
    uint16_t cfg, shunt, bus;
    present_ = false;
    if (!read16(REG_CONFIG, cfg)) return false;
    if (cfg != CONFIG) {
        if (write16(REG_CONFIG, CONFIG)) {
            present_ = true;
            restored_++;
        }
        return false;
    }
    if (!read16(REG_SHUNT, shunt) || !read16(REG_BUS, bus)) return false;
    present_ = true;
    out.shuntUv = (int32_t)(int16_t)shunt * 10;
    out.busMv = (int32_t)(bus >> 3) * 4;
    out.overflow = bus & 1;
    out.currentMa = out.shuntUv / (int32_t)shuntMilliohm_;  // uV / mOhm = mA
    return true;
}
