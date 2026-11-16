#pragma once
// INA219 on the supply input: bus voltage (battery monitor) and the current
// through the shunt (does a valve really draw current when commanded?).
// Runs the chip in its 32 V / +-320 mV range, 16-sample averaging (8.5 ms per
// conversion), continuous. No calibration register: current is computed here
// from the shunt voltage. A chip found with a different configuration (it lost
// power) is set up again.
// Pure logic over an I2cBus, host-tested (test/test_power).
#include "i2c_bus.h"

class Ina219 {
   public:
    static constexpr uint8_t REG_CONFIG = 0x00;
    static constexpr uint8_t REG_SHUNT = 0x01;  // signed, 10 uV per bit
    static constexpr uint8_t REG_BUS = 0x02;    // bits 15..3 = 4 mV per bit, bit 0 = overflow
    // 32 V range | PGA /8 | bus ADC 16 samples | shunt ADC 16 samples | continuous both
    static constexpr uint16_t CONFIG = 0x2000 | 0x1800 | (0xB << 7) | (0xB << 3) | 0x7;

    struct Reading {
        int32_t busMv = 0;
        int32_t shuntUv = 0;
        int32_t currentMa = 0;
        bool overflow = false;  // shunt voltage outside the range: current is not valid
    };

    // shuntMilliohm: 100 for the usual 0.1 ohm module (3.2 A full scale).
    Ina219(I2cBus& bus, uint8_t address, uint16_t shuntMilliohm)
        : bus_(bus), addr_(address), shuntMilliohm_(shuntMilliohm ? shuntMilliohm : 100) {}

    bool begin();
    // False if the chip did not answer, or had to be set up again (read again later).
    bool read(Reading& out);

    bool present() const { return present_; }
    uint32_t errors() const { return errors_; }
    uint32_t restored() const { return restored_; }

   private:
    bool read16(uint8_t reg, uint16_t& v);
    bool write16(uint8_t reg, uint16_t v);

    I2cBus& bus_;
    uint8_t addr_;
    uint16_t shuntMilliohm_;
    bool present_ = false;
    uint32_t errors_ = 0, restored_ = 0;
};
