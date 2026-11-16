#pragma once
// Relay-driven valve outputs, on ESP32 GPIOs or through any ValveDriver
// (MCP23017 expander on the IO board, see mcp23017.h). A valve can only be opened WITH a time limit:
// tick() closes it when the limit expires, so no code path can leave water
// running forever. Call tick() often from the loop.
#ifdef ARDUINO
#include <Arduino.h>

#include "valve_driver.h"

class ValveBank {
   public:
    static constexpr uint8_t MAX_VALVES = 8;

    ValveBank(const int8_t* pins, uint8_t count, bool activeLow);  // relays on GPIOs
    ValveBank(ValveDriver& driver, uint8_t count);

    // Drives every output to the OFF level before making it an output.
    // False if the driver's hardware does not answer.
    bool begin();
    // Opens valve `i` for at most `maxMs`. With exclusive mode (default) all
    // other valves are closed first. Returns false for a bad index, maxMs == 0,
    // or when the output could not be switched (the valve then counts as closed).
    bool open(uint8_t i, uint32_t maxMs);
    void close(uint8_t i);
    void closeAll();
    void tick();

    bool isOpen(uint8_t i) const { return i < count_ && open_[i]; }
    bool anyOpen() const;
    uint32_t remainingMs(uint8_t i) const;
    uint8_t count() const { return count_; }
    void setExclusive(bool on) { exclusive_ = on; }
    // False while the driver's hardware is not answering (always true on GPIOs).
    bool driverOk() const { return driverOk_; }

   private:
    struct GpioDriver : ValveDriver {
        int8_t pins[MAX_VALVES] = {};
        uint8_t count = 0;
        bool activeLow = false;
        bool begin() override;
        bool set(uint8_t i, bool on) override;
    };

    GpioDriver gpio_;
    ValveDriver* driver_;
    uint8_t count_;
    bool driverOk_ = true;
    uint32_t lastRefresh_ = 0;
    bool exclusive_ = true;
    bool open_[MAX_VALVES] = {};
    uint32_t openedAt_[MAX_VALVES] = {};
    uint32_t limitMs_[MAX_VALVES] = {};
};
#endif
