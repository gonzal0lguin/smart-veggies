#pragma once
// Valve relays on an MCP23017 16-bit I2C expander (PLAN section 4.10).
//
// Why it is safe: the chip powers up with every pin as an input, so with a
// pull resistor on each relay input the valves are off through reset, flashing
// and a hung bus. begin() writes the OFF levels to the output latches BEFORE
// turning the pins into outputs, so nothing clicks. refresh() rewrites both
// about once a second: an expander that lost power and came back as all inputs
// (valves off) is restored to the wanted state, and a chip that stops
// answering is noticed.
//
// Only the pins given here are touched; the rest of the chip stays free for
// the HOA switch inputs and LEDs. Pure logic over an I2cBus, host-tested
// (test/test_mcp23017).
#include <stddef.h>
#include <stdint.h>

#include "valve_driver.h"

// Register-oriented I2C access: "write n bytes starting at register reg".
struct I2cBus {
    virtual ~I2cBus() {}
    virtual bool write(uint8_t addr, uint8_t reg, const uint8_t* data, size_t n) = 0;
    virtual bool read(uint8_t addr, uint8_t reg, uint8_t* data, size_t n) = 0;
};

class Mcp23017Valves : public ValveDriver {
   public:
    static constexpr uint8_t MAX_VALVES = 8;
    // Registers with IOCON.BANK = 0 (power-on default): A/B pairs are adjacent.
    static constexpr uint8_t REG_IODIR = 0x00;  // 1 = input
    static constexpr uint8_t REG_OLAT = 0x14;   // output latches

    // pins[i] = expander pin of valve i: 0..7 = GPA0..7, 8..15 = GPB0..7.
    Mcp23017Valves(I2cBus& bus, uint8_t address, const uint8_t* pins, uint8_t count, bool activeLow);

    bool begin() override;
    bool set(uint8_t i, bool on) override;
    bool refresh() override;

    bool present() const { return present_; }  // answered the last time we talked to it
    uint32_t errors() const { return errors_; }      // failed bus transfers
    uint32_t restored() const { return restored_; }  // times the chip was found reset or changed and put right

   private:
    bool sync();  // make the chip match want_
    bool read16(uint8_t reg, uint16_t& v);
    bool write16(uint8_t reg, uint16_t v);
    uint16_t levels() const;  // latch bits for our pins given want_

    I2cBus& bus_;
    uint8_t addr_;
    uint8_t pins_[MAX_VALVES] = {};
    uint8_t count_;
    bool activeLow_;
    uint16_t mask_ = 0;  // our pins
    uint8_t want_ = 0;   // bit i = valve i should be on
    bool present_ = false;
    uint32_t errors_ = 0, restored_ = 0;
};
