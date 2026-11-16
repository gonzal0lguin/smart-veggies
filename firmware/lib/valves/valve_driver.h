#pragma once
// What ValveBank needs from the hardware that switches the relays. Two
// implementations: ESP32 GPIOs (breadboard, in valves.cpp) and an MCP23017
// I2C expander (IO board, mcp23017.h). No Arduino dependencies.
#include <stdint.h>

struct ValveDriver {
    virtual ~ValveDriver() {}
    // Every output to its OFF level, then enabled. False if the hardware does not answer.
    virtual bool begin() = 0;
    // False if the output could not be switched (the wanted state is kept for refresh()).
    virtual bool set(uint8_t i, bool on) = 0;
    // Called about once a second: re-asserts the wanted state. False while the hardware is not answering.
    virtual bool refresh() { return true; }
};
