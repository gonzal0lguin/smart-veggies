// Host unit tests: valve relays on an MCP23017 expander.  pio test -e native
#include <string.h>
#include <unity.h>

#include <vector>

#include "mcp23017.h"

void setUp() {}
void tearDown() {}

// Register-level model of the chip (BANK = 0, sequential addressing).
struct FakeMcp : I2cBus {
    uint8_t address = 0x20;
    uint8_t reg[0x16];
    bool dead = false;
    int failWrites = 0;  // next N writes are not acknowledged
    std::vector<uint8_t> writeLog;  // first register of each write, in order
    // The worst any of our pins ever saw: was it an output while its latch said "relay on"?
    uint16_t everDrivenLow = 0, everDrivenHigh = 0;

    FakeMcp() { powerOn(); }
    void powerOn() {
        memset(reg, 0, sizeof(reg));
        reg[0x00] = reg[0x01] = 0xFF;  // all inputs
    }
    uint16_t iodir() const { return (uint16_t)(reg[0x00] | (reg[0x01] << 8)); }
    uint16_t olat() const { return (uint16_t)(reg[0x14] | (reg[0x15] << 8)); }
    void note() {
        uint16_t outputs = (uint16_t)~iodir();
        everDrivenLow |= outputs & (uint16_t)~olat();
        everDrivenHigh |= outputs & olat();
    }
    bool write(uint8_t addr, uint8_t r, const uint8_t* d, size_t n) override {
        if (dead || addr != address) return false;
        if (failWrites) return failWrites--, false;
        writeLog.push_back(r);
        for (size_t i = 0; i < n && r + i < sizeof(reg); i++) {
            reg[r + i] = d[i];
            note();  // bytes land one at a time
        }
        return true;
    }
    bool read(uint8_t addr, uint8_t r, uint8_t* d, size_t n) override {
        if (dead || addr != address) return false;
        for (size_t i = 0; i < n; i++) d[i] = r + i < sizeof(reg) ? reg[r + i] : 0;
        return true;
    }
};

static const uint8_t PINS[6] = {0, 1, 2, 3, 4, 5};
constexpr uint16_t MASK = 0x003F;

static void test_begin_active_low_never_clicks_a_relay() {
    FakeMcp chip;
    Mcp23017Valves v(chip, 0x20, PINS, 6, true);
    TEST_ASSERT_TRUE(v.begin());
    TEST_ASSERT_TRUE(v.present());
    TEST_ASSERT_EQUAL_HEX16(MASK, chip.olat() & MASK);    // off = high
    TEST_ASSERT_EQUAL_HEX16(0, chip.iodir() & MASK);      // our pins are outputs
    TEST_ASSERT_EQUAL_HEX16(0xFFC0, chip.iodir() & ~MASK);  // the others are still inputs
    TEST_ASSERT_EQUAL_HEX16(0, chip.everDrivenLow & MASK);  // no pin was ever an output at the ON level
    TEST_ASSERT_EQUAL(Mcp23017Valves::REG_OLAT, chip.writeLog.front());  // latches before direction
}

static void test_begin_active_high() {
    FakeMcp chip;
    chip.reg[0x14] = 0xFF;  // latches left high by something else
    Mcp23017Valves v(chip, 0x20, PINS, 6, false);
    TEST_ASSERT_TRUE(v.begin());
    TEST_ASSERT_EQUAL_HEX16(0, chip.olat() & MASK);
    TEST_ASSERT_EQUAL_HEX16(0, chip.everDrivenHigh & MASK);
    TEST_ASSERT_EQUAL_HEX16(0x00C0, chip.olat() & ~MASK);  // foreign latch bits kept
}

static void test_set_switches_only_its_pin() {
    FakeMcp chip;
    Mcp23017Valves v(chip, 0x20, PINS, 6, true);
    v.begin();
    TEST_ASSERT_TRUE(v.set(2, true));
    TEST_ASSERT_EQUAL_HEX16(MASK & ~0x04, chip.olat() & MASK);
    TEST_ASSERT_TRUE(v.set(5, true));
    TEST_ASSERT_EQUAL_HEX16(MASK & ~0x24, chip.olat() & MASK);
    TEST_ASSERT_TRUE(v.set(2, false));
    TEST_ASSERT_EQUAL_HEX16(MASK & ~0x20, chip.olat() & MASK);
    TEST_ASSERT_FALSE(v.set(6, true));  // no such valve
    TEST_ASSERT_EQUAL_HEX16(MASK & ~0x20, chip.olat() & MASK);
}

static void test_port_b_pins_and_other_pins_untouched() {
    FakeMcp chip;
    const uint8_t pins[2] = {8, 15};  // GPB0, GPB7
    chip.reg[0x00] = 0xF0;  // someone else's outputs on port A
    chip.reg[0x14] = 0x05;
    Mcp23017Valves v(chip, 0x20, pins, 2, false);
    TEST_ASSERT_TRUE(v.begin());
    TEST_ASSERT_TRUE(v.set(1, true));
    TEST_ASSERT_EQUAL_HEX8(0x80, chip.reg[0x15]);
    TEST_ASSERT_EQUAL_HEX8(0x7E, chip.reg[0x01]);
    TEST_ASSERT_EQUAL_HEX8(0xF0, chip.reg[0x00]);
    TEST_ASSERT_EQUAL_HEX8(0x05, chip.reg[0x14]);
}

static void test_missing_chip() {
    FakeMcp chip;
    chip.dead = true;
    Mcp23017Valves v(chip, 0x20, PINS, 6, true);
    TEST_ASSERT_FALSE(v.begin());
    TEST_ASSERT_FALSE(v.present());
    TEST_ASSERT_FALSE(v.set(0, true));
    TEST_ASSERT_FALSE(v.refresh());
    TEST_ASSERT_TRUE(v.errors() >= 3);
    Mcp23017Valves other(chip, 0x21, PINS, 6, true);  // wrong address jumper
    chip.dead = false;
    TEST_ASSERT_FALSE(other.begin());
}

static void test_refresh_restores_a_chip_that_was_reset() {
    FakeMcp chip;
    Mcp23017Valves v(chip, 0x20, PINS, 6, true);
    v.begin();
    v.set(3, true);
    TEST_ASSERT_TRUE(v.refresh());
    TEST_ASSERT_EQUAL(0, v.restored());
    size_t writes = chip.writeLog.size();
    TEST_ASSERT_TRUE(v.refresh());
    TEST_ASSERT_EQUAL(writes, chip.writeLog.size());  // nothing wrong: read only

    chip.powerOn();  // brown-out: all inputs, latches 0 -> every relay released by its pull resistor
    chip.everDrivenLow = 0;
    TEST_ASSERT_TRUE(v.refresh());
    TEST_ASSERT_EQUAL(1, v.restored());
    TEST_ASSERT_EQUAL_HEX16(0, chip.iodir() & MASK);
    TEST_ASSERT_EQUAL_HEX16(MASK & ~0x08, chip.olat() & MASK);  // valve 4 on again, the rest off
    TEST_ASSERT_EQUAL_HEX16(0x08, chip.everDrivenLow & MASK);   // and only that one was ever driven on
}

static void test_failed_close_is_retried_until_it_sticks() {
    FakeMcp chip;
    Mcp23017Valves v(chip, 0x20, PINS, 6, true);
    v.begin();
    v.set(1, true);
    chip.failWrites = 2;
    TEST_ASSERT_FALSE(v.set(1, false));  // the close did not get through
    TEST_ASSERT_EQUAL_HEX16(MASK & ~0x02, chip.olat() & MASK);  // still on
    TEST_ASSERT_FALSE(v.refresh());      // second failure
    TEST_ASSERT_TRUE(v.refresh());
    TEST_ASSERT_EQUAL_HEX16(MASK, chip.olat() & MASK);  // closed
    TEST_ASSERT_TRUE(v.present());
    TEST_ASSERT_EQUAL(2, v.errors());
}

static void test_chip_that_disappears_and_returns() {
    FakeMcp chip;
    Mcp23017Valves v(chip, 0x20, PINS, 6, true);
    v.begin();
    chip.dead = true;
    TEST_ASSERT_FALSE(v.refresh());
    TEST_ASSERT_FALSE(v.present());
    TEST_ASSERT_FALSE(v.set(0, true));  // asked for while away ...
    v.set(0, false);                    // ... and withdrawn, as ValveBank does
    chip.dead = false;
    chip.powerOn();
    TEST_ASSERT_TRUE(v.refresh());
    TEST_ASSERT_TRUE(v.present());
    TEST_ASSERT_EQUAL_HEX16(MASK, chip.olat() & MASK);  // everything off
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_begin_active_low_never_clicks_a_relay);
    RUN_TEST(test_begin_active_high);
    RUN_TEST(test_set_switches_only_its_pin);
    RUN_TEST(test_port_b_pins_and_other_pins_untouched);
    RUN_TEST(test_missing_chip);
    RUN_TEST(test_refresh_restores_a_chip_that_was_reset);
    RUN_TEST(test_failed_close_is_retried_until_it_sticks);
    RUN_TEST(test_chip_that_disappears_and_returns);
    return UNITY_END();
}
