#pragma once
// Register-oriented I2C access shared by the drivers that are unit-tested on
// the host (MCP23017, INA219): "n bytes starting at register reg". The node
// uses WireBus (wire_bus.h); the tests use register models of the chips.
#include <stddef.h>
#include <stdint.h>

struct I2cBus {
    virtual ~I2cBus() {}
    virtual bool write(uint8_t addr, uint8_t reg, const uint8_t* data, size_t n) = 0;
    virtual bool read(uint8_t addr, uint8_t reg, uint8_t* data, size_t n) = 0;
};
