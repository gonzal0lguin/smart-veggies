// Host unit tests: INA219 driver and the valve current check.  pio test -e native
#include <string.h>
#include <unity.h>

#include "ina219.h"
#include "valve_current.h"

using namespace power;

void setUp() {}
void tearDown() {}

// ------------------------------------------------------------------ INA219
struct FakeIna : I2cBus {
    uint16_t reg[6];
    bool dead = false;
    FakeIna() { powerOn(); }
    void powerOn() {
        memset(reg, 0, sizeof(reg));
        reg[0] = 0x399F;  // power-on configuration
    }
    void apply(int32_t busMv, int32_t shuntUv, bool ovf = false) {
        reg[1] = (uint16_t)(int16_t)(shuntUv / 10);
        reg[2] = (uint16_t)(((busMv / 4) << 3) | 0x2 | (ovf ? 1 : 0));
    }
    bool write(uint8_t addr, uint8_t r, const uint8_t* d, size_t n) override {
        if (dead || addr != 0x40 || r > 5 || n != 2) return false;
        reg[r] = (uint16_t)((d[0] << 8) | d[1]);
        return true;
    }
    bool read(uint8_t addr, uint8_t r, uint8_t* d, size_t n) override {
        if (dead || addr != 0x40 || r > 5 || n != 2) return false;
        d[0] = (uint8_t)(reg[r] >> 8);
        d[1] = (uint8_t)reg[r];
        return true;
    }
};

static void test_ina_configures_and_converts() {
    FakeIna chip;
    Ina219 ina(chip, 0x40, 100);
    TEST_ASSERT_TRUE(ina.begin());
    TEST_ASSERT_EQUAL_HEX16(0x3DDF, chip.reg[0]);
    chip.apply(12480, 35000);  // 12.48 V, 35 mV over 0.1 ohm = 350 mA
    Ina219::Reading r;
    TEST_ASSERT_TRUE(ina.read(r));
    TEST_ASSERT_EQUAL(12480, r.busMv);
    TEST_ASSERT_EQUAL(35000, r.shuntUv);
    TEST_ASSERT_EQUAL(350, r.currentMa);
    TEST_ASSERT_FALSE(r.overflow);
}

static void test_ina_negative_current_and_other_shunt() {
    FakeIna chip;
    Ina219 ina(chip, 0x40, 50);
    TEST_ASSERT_TRUE(ina.begin());
    chip.apply(13200, -20000, true);
    Ina219::Reading r;
    TEST_ASSERT_TRUE(ina.read(r));
    TEST_ASSERT_EQUAL(-400, r.currentMa);
    TEST_ASSERT_TRUE(r.overflow);
}

static void test_ina_missing_reset_and_back() {
    FakeIna chip;
    chip.dead = true;
    Ina219 ina(chip, 0x40, 100);
    TEST_ASSERT_FALSE(ina.begin());
    TEST_ASSERT_FALSE(ina.present());
    chip.dead = false;
    Ina219::Reading r;
    TEST_ASSERT_FALSE(ina.read(r));  // found with the power-on setup: fixed, value not used
    TEST_ASSERT_EQUAL(1, ina.restored());
    TEST_ASSERT_EQUAL_HEX16(Ina219::CONFIG, chip.reg[0]);
    chip.apply(12000, 1000);
    TEST_ASSERT_TRUE(ina.read(r));
    TEST_ASSERT_EQUAL(10, r.currentMa);
    chip.dead = true;
    TEST_ASSERT_FALSE(ina.read(r));
    TEST_ASSERT_FALSE(ina.present());
}

// ------------------------------------------------------- valve current check
struct Bench {
    ValveCurrentCheck chk;
    uint32_t now = 0;
    // Runs `ms` at 5 samples a second; returns the last verdict that was not None.
    Verdict run(uint32_t ms, uint8_t mask, int32_t ma, bool inhibit = false) {
        Verdict last = Verdict::None;
        for (uint32_t t = 0; t < ms; t += 200) {
            now += 200;
            Verdict v = chk.update(now, mask, ma, inhibit);
            if (v != Verdict::None) {
                TEST_ASSERT_EQUAL_MESSAGE((int)Verdict::None, (int)last, "more than one verdict for one change");
                last = v;
            }
        }
        return last;
    }
};

static void test_valve_drawing_current_is_ok() {
    Bench b;
    TEST_ASSERT_EQUAL((int)Verdict::None, (int)b.run(5000, 0, 80));
    TEST_ASSERT_EQUAL(80, b.chk.baselineMa());
    TEST_ASSERT_EQUAL((int)Verdict::Ok, (int)b.run(5000, 0x01, 80 + 300));
    TEST_ASSERT_EQUAL(300, b.chk.deltaMa());
    TEST_ASSERT_EQUAL_HEX8(0x01, b.chk.judgedMask());
    TEST_ASSERT_EQUAL((int)Verdict::None, (int)b.run(60000, 0x01, 380));  // once per change
}

static void test_broken_wire_is_low() {
    Bench b;
    b.run(5000, 0, 80);
    TEST_ASSERT_EQUAL((int)Verdict::Low, (int)b.run(5000, 0x04, 80 + 30));  // only the relay coil
    TEST_ASSERT_EQUAL(30, b.chk.deltaMa());
}

static void test_shorted_coil_is_high() {
    Bench b;
    b.run(5000, 0, 80);
    TEST_ASSERT_EQUAL((int)Verdict::High, (int)b.run(5000, 0x02, 2500));
}

static void test_inrush_is_not_judged() {
    Bench b;
    b.run(5000, 0, 80);
    TEST_ASSERT_EQUAL((int)Verdict::None, (int)b.run(600, 0x01, 3000));  // inside the settle time
    TEST_ASSERT_EQUAL((int)Verdict::Ok, (int)b.run(3000, 0x01, 400));
}

static void test_two_valves_need_twice_the_step() {
    Bench b;
    b.run(5000, 0, 80);
    TEST_ASSERT_EQUAL((int)Verdict::Low, (int)b.run(5000, 0x41, 80 + 150));  // zone + master, one of them dead
    b.run(5000, 0, 80);
    TEST_ASSERT_EQUAL((int)Verdict::Ok, (int)b.run(5000, 0x41, 80 + 600));
}

static void test_baseline_follows_the_idle_load() {
    Bench b;
    b.run(5000, 0, 80);
    b.run(30000, 0, 200);  // display backlight came on
    TEST_ASSERT_INT_WITHIN(3, 200, b.chk.baselineMa());
    TEST_ASSERT_EQUAL((int)Verdict::Ok, (int)b.run(5000, 0x01, 500));
}

static void test_no_verdict_without_a_baseline() {
    Bench b;  // booted with a valve already wanted
    TEST_ASSERT_EQUAL((int)Verdict::None, (int)b.run(10000, 0x01, 380));
}

static void test_hand_switch_inhibits_and_forces_a_new_baseline() {
    Bench b;
    b.run(5000, 0, 80);
    TEST_ASSERT_EQUAL((int)Verdict::None, (int)b.run(5000, 0x01, 700, true));  // another valve on by hand
    TEST_ASSERT_EQUAL((int)Verdict::None, (int)b.run(5000, 0x01, 380));        // run goes on: not judged
    TEST_ASSERT_FALSE(b.chk.haveBaseline());
    b.run(5000, 0, 80);
    TEST_ASSERT_TRUE(b.chk.haveBaseline());
    TEST_ASSERT_EQUAL((int)Verdict::Ok, (int)b.run(5000, 0x01, 380));
}

static void test_thresholds_of_zero_switch_the_check_off() {
    Bench b;
    b.chk.cfg.minMa = 0;
    b.chk.cfg.maxMa = 0;
    b.run(5000, 0, 80);
    TEST_ASSERT_EQUAL((int)Verdict::Ok, (int)b.run(5000, 0x01, 80));
    b.run(5000, 0, 80);
    TEST_ASSERT_EQUAL((int)Verdict::Ok, (int)b.run(5000, 0x01, 9000));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_ina_configures_and_converts);
    RUN_TEST(test_ina_negative_current_and_other_shunt);
    RUN_TEST(test_ina_missing_reset_and_back);
    RUN_TEST(test_valve_drawing_current_is_ok);
    RUN_TEST(test_broken_wire_is_low);
    RUN_TEST(test_shorted_coil_is_high);
    RUN_TEST(test_inrush_is_not_judged);
    RUN_TEST(test_two_valves_need_twice_the_step);
    RUN_TEST(test_baseline_follows_the_idle_load);
    RUN_TEST(test_no_verdict_without_a_baseline);
    RUN_TEST(test_hand_switch_inhibits_and_forces_a_new_baseline);
    RUN_TEST(test_thresholds_of_zero_switch_the_check_off);
    return UNITY_END();
}
