// Host unit tests: HAND-OFF-AUTO switch sensing.  pio test -e native
#include <string.h>
#include <unity.h>

#include "hoa.h"
#include "mcp_inputs.h"

using namespace hoa;

void setUp() {}
void tearDown() {}

// ------------------------------------------------------------ switch logic
static const Pins PINS[6] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {8, 9}, {10, 11}};

struct Panel {
    Switches sw{PINS, 6};
    uint16_t levels = 0;
    uint32_t now = 1000;
    Panel() {
        for (uint8_t z = 0; z < 6; z++) put(z, Position::Auto);
    }
    void put(uint8_t z, Position p) {
        levels |= (uint16_t)((1u << PINS[z].hand) | (1u << PINS[z].automatic));  // both open
        if (p == Position::Hand) levels &= (uint16_t)~(1u << PINS[z].hand);
        if (p == Position::Auto) levels &= (uint16_t)~(1u << PINS[z].automatic);
    }
    void step(uint8_t n = 1, bool valid = true, uint32_t ms = 50) {
        while (n--) {
            now += ms;
            sw.update(now, valid, levels);
        }
    }
};

static void test_all_auto_reports_nothing() {
    Panel p;
    p.step(10);
    Change c;
    TEST_ASSERT_EQUAL_HEX8(0, p.sw.manualMask());
    TEST_ASSERT_EQUAL_HEX8(0, p.sw.lockoutMask());
    TEST_ASSERT_FALSE(p.sw.popChange(c));
    TEST_ASSERT_EQUAL_HEX16(0x0FFF, p.sw.pinMask());
}

static void test_hand_and_off_are_decoded_after_debounce() {
    Panel p;
    p.step(5);
    p.put(2, Position::Hand);
    p.put(4, Position::Off);
    p.step(DEBOUNCE_SAMPLES - 1);
    TEST_ASSERT_EQUAL_HEX8(0, p.sw.manualMask());  // not yet
    p.step(1);
    TEST_ASSERT_EQUAL_HEX8(0x04, p.sw.manualMask());
    TEST_ASSERT_EQUAL_HEX8(0x10, p.sw.lockoutMask());
    Change c;
    TEST_ASSERT_TRUE(p.sw.popChange(c));
    TEST_ASSERT_EQUAL(2, c.zone);
    TEST_ASSERT_EQUAL((int)Position::Hand, (int)c.position);
    TEST_ASSERT_FALSE(c.contactFault);
    TEST_ASSERT_TRUE(p.sw.popChange(c));
    TEST_ASSERT_EQUAL(4, c.zone);
    TEST_ASSERT_EQUAL((int)Position::Off, (int)c.position);
    TEST_ASSERT_FALSE(p.sw.popChange(c));
}

static void test_contact_bounce_is_ignored() {
    Panel p;
    p.step(5);
    for (int i = 0; i < 10; i++) {  // never the same reading three times in a row
        p.put(0, Position::Hand);
        p.step(2);
        p.put(0, Position::Auto);
        p.step(1);
    }
    Change c;
    TEST_ASSERT_FALSE(p.sw.popChange(c));
    TEST_ASSERT_EQUAL((int)Position::Auto, (int)p.sw.position(0));
}

static void test_passing_through_off_on_the_way_to_hand() {
    Panel p;
    p.step(5);
    p.put(1, Position::Off);  // the lever crosses the centre in one sample
    p.step(1);
    p.put(1, Position::Hand);
    p.step(DEBOUNCE_SAMPLES);
    Change c;
    TEST_ASSERT_TRUE(p.sw.popChange(c));
    TEST_ASSERT_EQUAL((int)Position::Hand, (int)c.position);
    TEST_ASSERT_FALSE(p.sw.popChange(c));
}

static void test_both_contacts_closed_is_a_fault_and_locks_the_zone() {
    Panel p;
    p.step(5);
    p.levels &= (uint16_t)~((1u << PINS[3].hand) | (1u << PINS[3].automatic));
    p.step(DEBOUNCE_SAMPLES);
    TEST_ASSERT_EQUAL_HEX8(0x08, p.sw.lockoutMask());
    TEST_ASSERT_EQUAL_HEX8(0x08, p.sw.faultMask());
    TEST_ASSERT_EQUAL_HEX8(0, p.sw.manualMask());
    Change c;
    TEST_ASSERT_TRUE(p.sw.popChange(c));
    TEST_ASSERT_TRUE(c.contactFault);
    p.put(3, Position::Auto);
    p.step(DEBOUNCE_SAMPLES);
    TEST_ASSERT_EQUAL_HEX8(0, p.sw.faultMask());
    TEST_ASSERT_EQUAL_HEX8(0, p.sw.lockoutMask());
}

static void test_broken_sense_wire_reads_off() {
    Panel p;
    p.step(5);
    p.levels |= (uint16_t)(1u << PINS[0].automatic);  // AUTO contact no longer reaches the input
    p.step(DEBOUNCE_SAMPLES);
    TEST_ASSERT_EQUAL_HEX8(0x01, p.sw.lockoutMask());
}

static void test_zone_without_switch_is_always_auto() {
    const Pins pins[3] = {{0, 1}, {NO_PIN, NO_PIN}, {4, NO_PIN}};
    Switches sw(pins, 3);
    TEST_ASSERT_EQUAL_HEX16(0x0013, sw.pinMask());
    uint16_t levels = 0x0010 | 0x0001;  // zone 0 auto closed; zone 2 hand contact open
    for (uint32_t t = 0; t < 500; t += 50) sw.update(t, true, levels);
    TEST_ASSERT_EQUAL_HEX8(0, sw.manualMask() | sw.lockoutMask());
    levels &= (uint16_t)~0x0010;  // hand-only wiring: closed = HAND
    for (uint32_t t = 500; t < 1000; t += 50) sw.update(t, true, levels);
    TEST_ASSERT_EQUAL_HEX8(0x04, sw.manualMask());
}

static void test_hand_alarm_repeats_while_left_in_hand() {
    Panel p;
    p.sw.setHandAlarm(600);
    p.put(0, Position::Hand);
    p.step(DEBOUNCE_SAMPLES);
    uint8_t zone;
    uint32_t s;
    p.step(100, true, 5000);  // 500 s
    TEST_ASSERT_FALSE(p.sw.popHandAlarm(zone, s));
    p.step(25, true, 5000);   // 625 s
    TEST_ASSERT_TRUE(p.sw.popHandAlarm(zone, s));
    TEST_ASSERT_EQUAL(0, zone);
    TEST_ASSERT_UINT32_WITHIN(10, 600, s);
    TEST_ASSERT_FALSE(p.sw.popHandAlarm(zone, s));
    p.step(120, true, 5000);  // 1225 s
    TEST_ASSERT_TRUE(p.sw.popHandAlarm(zone, s));
    TEST_ASSERT_UINT32_WITHIN(10, 1200, s);
    TEST_ASSERT_UINT32_WITHIN(10, 1225, p.sw.handSeconds(0, p.now));
    p.put(0, Position::Auto);
    p.step(DEBOUNCE_SAMPLES);
    p.step(250, true, 5000);
    TEST_ASSERT_FALSE(p.sw.popHandAlarm(zone, s));
    TEST_ASSERT_EQUAL(0, p.sw.handSeconds(0, p.now));
}

static void test_unreadable_inputs_fall_back_to_auto() {
    Panel p;
    p.put(0, Position::Hand);
    p.put(1, Position::Off);
    p.step(DEBOUNCE_SAMPLES);
    Change c;
    while (p.sw.popChange(c)) {}
    p.step(10, false);  // 0.5 s of failed reads: keep what we knew
    TEST_ASSERT_TRUE(p.sw.readable());
    TEST_ASSERT_EQUAL_HEX8(0x01, p.sw.manualMask());
    p.step(60, false);  // 3.5 s
    TEST_ASSERT_FALSE(p.sw.readable());
    TEST_ASSERT_EQUAL_HEX8(0, p.sw.manualMask());
    TEST_ASSERT_EQUAL_HEX8(0, p.sw.lockoutMask());
    TEST_ASSERT_FALSE(p.sw.popChange(c));
    p.step(DEBOUNCE_SAMPLES);  // back: positions are found again
    TEST_ASSERT_TRUE(p.sw.readable());
    TEST_ASSERT_EQUAL_HEX8(0x01, p.sw.manualMask());
    TEST_ASSERT_EQUAL_HEX8(0x02, p.sw.lockoutMask());
}

// ------------------------------------------------------------ expander inputs
struct FakeMcp : I2cBus {
    uint8_t reg[0x16];
    uint16_t external = 0xFFFF;  // what the switches do to the pins: 0 = contact to GND
    uint16_t driven = 0;         // pins a contact is connected to
    bool dead = false;
    FakeMcp() { powerOn(); }
    void powerOn() {
        memset(reg, 0, sizeof(reg));
        reg[0x00] = reg[0x01] = 0xFF;
    }
    uint16_t r16(uint8_t r) const { return (uint16_t)(reg[r] | (reg[r + 1] << 8)); }
    void w16(uint8_t r, uint16_t v) { reg[r] = (uint8_t)v, reg[r + 1] = (uint8_t)(v >> 8); }
    bool write(uint8_t addr, uint8_t r, const uint8_t* d, size_t n) override {
        if (dead || addr != 0x21) return false;
        for (size_t i = 0; i < n && r + i < sizeof(reg); i++) reg[r + i] = d[i];
        return true;
    }
    bool read(uint8_t addr, uint8_t r, uint8_t* d, size_t n) override {
        if (dead || addr != 0x21) return false;
        // Input pin: a closed contact wins, otherwise the pull-up; without pull-up it floats (reads 0 here).
        uint16_t gpio = (uint16_t)((external & driven) | (r16(0x0C) & ~driven));
        gpio = (uint16_t)((gpio & r16(0x00)) | (r16(0x14) & ~r16(0x00)));
        w16(0x12, gpio);
        for (size_t i = 0; i < n; i++) d[i] = r + i < sizeof(reg) ? reg[r + i] : 0;
        return true;
    }
};

static void test_inputs_enable_pullups_on_own_pins_only() {
    FakeMcp chip;
    chip.w16(0x00, 0xFFC0);  // pins 0..5 are relay outputs of the valve driver
    chip.w16(0x14, 0x003F);
    Mcp23017Inputs in(chip, 0x21, 0x0FC0);
    TEST_ASSERT_TRUE(in.begin());
    TEST_ASSERT_EQUAL_HEX16(0x0FC0, chip.r16(0x0C));
    TEST_ASSERT_EQUAL_HEX16(0xFFC0, chip.r16(0x00));  // outputs untouched
    TEST_ASSERT_EQUAL_HEX16(0x003F, chip.r16(0x14));
    uint16_t levels;
    TEST_ASSERT_TRUE(in.read(levels));
    TEST_ASSERT_EQUAL_HEX16(0x0FC0, levels);  // nothing connected: all high, other pins masked out
    chip.driven = 0x0040;
    chip.external = (uint16_t)~0x0040;
    TEST_ASSERT_TRUE(in.read(levels));
    TEST_ASSERT_EQUAL_HEX16(0x0F80, levels);
}

static void test_inputs_notice_a_reset_chip_and_a_dead_one() {
    FakeMcp chip;
    Mcp23017Inputs in(chip, 0x21, 0x0FFF);
    TEST_ASSERT_TRUE(in.begin());
    uint16_t levels;
    TEST_ASSERT_TRUE(in.read(levels));
    chip.powerOn();  // pull-ups gone: this reading must not be trusted
    TEST_ASSERT_FALSE(in.read(levels));
    TEST_ASSERT_EQUAL(1, in.restored());
    TEST_ASSERT_TRUE(in.present());
    TEST_ASSERT_TRUE(in.read(levels));
    TEST_ASSERT_EQUAL_HEX16(0x0FFF, levels);
    chip.dead = true;
    TEST_ASSERT_FALSE(in.read(levels));
    TEST_ASSERT_FALSE(in.present());
    TEST_ASSERT_TRUE(in.errors() > 0);
    chip.dead = false;
    TEST_ASSERT_TRUE(in.read(levels));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_all_auto_reports_nothing);
    RUN_TEST(test_hand_and_off_are_decoded_after_debounce);
    RUN_TEST(test_contact_bounce_is_ignored);
    RUN_TEST(test_passing_through_off_on_the_way_to_hand);
    RUN_TEST(test_both_contacts_closed_is_a_fault_and_locks_the_zone);
    RUN_TEST(test_broken_sense_wire_reads_off);
    RUN_TEST(test_zone_without_switch_is_always_auto);
    RUN_TEST(test_hand_alarm_repeats_while_left_in_hand);
    RUN_TEST(test_unreadable_inputs_fall_back_to_auto);
    RUN_TEST(test_inputs_enable_pullups_on_own_pins_only);
    RUN_TEST(test_inputs_notice_a_reset_chip_and_a_dead_one);
    return UNITY_END();
}
