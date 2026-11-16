#include "mcp_inputs.h"

bool Mcp23017Inputs::read16(uint8_t reg, uint16_t& v) {
    uint8_t b[2];
    if (!bus_.read(addr_, reg, b, 2)) return errors_++, false;
    v = (uint16_t)(b[0] | (b[1] << 8));
    return true;
}

bool Mcp23017Inputs::write16(uint8_t reg, uint16_t v) {
    const uint8_t b[2] = {(uint8_t)(v & 0xFF), (uint8_t)(v >> 8)};
    if (!bus_.write(addr_, reg, b, 2)) return errors_++, false;
    return true;
}

int Mcp23017Inputs::setup() {
    uint16_t iodir, gppu;
    if (!read16(REG_IODIR, iodir) || !read16(REG_GPPU, gppu)) return -1;
    if ((iodir & mask_) == mask_ && (gppu & mask_) == mask_) return 1;
    if (!write16(REG_IODIR, (uint16_t)(iodir | mask_)) || !write16(REG_GPPU, (uint16_t)(gppu | mask_))) return -1;
    return 0;
}

bool Mcp23017Inputs::begin() {
    present_ = setup() >= 0;
    return present_;
}

bool Mcp23017Inputs::read(uint16_t& levels) {
    levels = 0;
    int s = setup();
    present_ = s >= 0;
    if (s < 0) return false;
    if (s == 0) return restored_++, false;  // pull-ups only just came back
    uint16_t gpio;
    if (!read16(REG_GPIO, gpio)) return present_ = false, false;
    levels = gpio & mask_;
    return true;
}
