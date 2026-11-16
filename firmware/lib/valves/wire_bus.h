#pragma once
// I2cBus on the Arduino Wire library. Wire.begin() is the caller's job.
#ifdef ARDUINO
#include <Wire.h>

#include "mcp23017.h"

class WireBus : public I2cBus {
   public:
    explicit WireBus(TwoWire& wire = Wire) : wire_(wire) {}
    bool write(uint8_t addr, uint8_t reg, const uint8_t* data, size_t n) override {
        wire_.beginTransmission(addr);
        wire_.write(reg);
        wire_.write(data, n);
        return wire_.endTransmission() == 0;
    }
    bool read(uint8_t addr, uint8_t reg, uint8_t* data, size_t n) override {
        wire_.beginTransmission(addr);
        wire_.write(reg);
        if (wire_.endTransmission(false) != 0) return false;
        if (wire_.requestFrom(addr, (uint8_t)n) != n) return false;
        for (size_t i = 0; i < n; i++) data[i] = (uint8_t)wire_.read();
        return true;
    }

   private:
    TwoWire& wire_;
};
#endif
