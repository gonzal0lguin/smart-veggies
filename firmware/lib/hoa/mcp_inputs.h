#pragma once
// Switch inputs on an MCP23017: the given pins become inputs with the chip's
// internal pull-ups, so a contact to GND reads 0. Only those pins are touched,
// which lets the inputs share a chip with the valve relays (Mcp23017Valves).
// Every read first checks that the pull-ups are still on: a chip that lost
// power comes back without them and its inputs float.
// Pure logic over an I2cBus, host-tested (test/test_hoa).
#include "i2c_bus.h"

class Mcp23017Inputs {
   public:
    // Registers with IOCON.BANK = 0 (power-on default).
    static constexpr uint8_t REG_IODIR = 0x00;  // 1 = input
    static constexpr uint8_t REG_GPPU = 0x0C;   // 1 = 100k pull-up
    static constexpr uint8_t REG_GPIO = 0x12;   // pin levels

    // mask: bit n = expander pin n is ours (0..7 = GPA0..7, 8..15 = GPB0..7).
    Mcp23017Inputs(I2cBus& bus, uint8_t address, uint16_t mask) : bus_(bus), addr_(address), mask_(mask) {}

    bool begin();
    // Levels of our pins (the others read 0). False if the chip did not answer,
    // or was found without its setup: that is repaired, read again next time.
    bool read(uint16_t& levels);

    bool present() const { return present_; }
    uint32_t errors() const { return errors_; }
    uint32_t restored() const { return restored_; }

   private:
    bool read16(uint8_t reg, uint16_t& v);
    bool write16(uint8_t reg, uint16_t v);
    // 1 = was already right, 0 = had to be written, -1 = bus error
    int setup();

    I2cBus& bus_;
    uint8_t addr_;
    uint16_t mask_;
    bool present_ = false;
    uint32_t errors_ = 0, restored_ = 0;
};
