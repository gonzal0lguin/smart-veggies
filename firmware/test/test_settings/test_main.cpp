// Host unit tests: runtime settings (key table, limits, JSON).  pio test -e native
#include <string.h>
#include <unity.h>

#include "settings.h"

using namespace settings;

void setUp() {}
void tearDown() {}

static void test_defaults_are_consistent_and_in_range() {
    Settings s;
    TEST_ASSERT_NULL(check(s));
    for (size_t i = 0; i < keyCount(); i++) {
        int32_t lo, hi;
        range(i, lo, hi);
        TEST_ASSERT_TRUE(value(s, i) >= lo && value(s, i) <= hi);
    }
    TEST_ASSERT_EQUAL(1, s.soilZone[0]);
    TEST_ASSERT_EQUAL(1, s.soilZone[1]);
    TEST_ASSERT_EQUAL(6, s.soilZone[11]);
}

static void test_every_key_has_a_unique_name_and_round_trips() {
    Settings s;
    char a[32], b[32];
    for (size_t i = 0; i < keyCount(); i++) {
        TEST_ASSERT_TRUE(keyName(i, a, sizeof(a)));
        for (size_t j = i + 1; j < keyCount(); j++) {
            keyName(j, b, sizeof(b));
            TEST_ASSERT_TRUE_MESSAGE(strcmp(a, b) != 0, a);
        }
        int32_t v = -1;
        TEST_ASSERT_EQUAL(0, (int)get(s, a, v));
        TEST_ASSERT_EQUAL(value(s, i), v);
    }
    TEST_ASSERT_FALSE(keyName(keyCount(), a, sizeof(a)));
}

static void test_keys_reach_the_right_fields() {
    Settings s;
    TEST_ASSERT_EQUAL(0, (int)set(s, "telemetry_s", 120));
    TEST_ASSERT_EQUAL(0, (int)set(s, "leak_window_s", 900));
    TEST_ASSERT_EQUAL(0, (int)set(s, "z1.enabled", 0));
    TEST_ASSERT_EQUAL(0, (int)set(s, "z3.max_run_s", 900));
    TEST_ASSERT_EQUAL(0, (int)set(s, "z6.max_ml_min", 8000));
    TEST_ASSERT_EQUAL(0, (int)set(s, "s12.zone", 2));
    TEST_ASSERT_EQUAL(0, (int)set(s, "tz.std_min", -240));
    TEST_ASSERT_EQUAL(0, (int)set(s, "dst.end_hour", 24));
    TEST_ASSERT_EQUAL(120, s.telemetryS);
    TEST_ASSERT_EQUAL(900, s.leakWindowS);
    TEST_ASSERT_EQUAL(0, s.zone[0].enabled);
    TEST_ASSERT_EQUAL(900, s.zone[2].maxRunS);
    TEST_ASSERT_EQUAL(1800, s.zone[1].maxRunS);
    TEST_ASSERT_EQUAL(8000, s.zone[5].maxMlMin);
    TEST_ASSERT_EQUAL(2, s.soilZone[11]);
    TEST_ASSERT_EQUAL(-240, s.tzStdMin);
    TEST_ASSERT_EQUAL(24, s.dstEndHour);
}

static void test_bad_changes_are_refused_and_change_nothing() {
    Settings s;
    TEST_ASSERT_EQUAL((int)Result::UnknownKey, (int)set(s, "z7.max_run_s", 100));
    TEST_ASSERT_EQUAL((int)Result::UnknownKey, (int)set(s, "z0.max_run_s", 100));
    TEST_ASSERT_EQUAL((int)Result::UnknownKey, (int)set(s, "nonsense", 1));
    TEST_ASSERT_EQUAL((int)Result::OutOfRange, (int)set(s, "z1.max_run_s", 0));       // would be "no time limit"
    TEST_ASSERT_EQUAL((int)Result::OutOfRange, (int)set(s, "z1.max_run_s", 100000));
    TEST_ASSERT_EQUAL((int)Result::OutOfRange, (int)set(s, "z1.min_ml_min", 0));      // would disable no-flow detection
    TEST_ASSERT_EQUAL((int)Result::OutOfRange, (int)set(s, "s1.zone", 7));
    TEST_ASSERT_EQUAL((int)Result::Inconsistent, (int)set(s, "z2.min_ml_min", 7000));  // above max_ml_min
    TEST_ASSERT_EQUAL((int)Result::Inconsistent, (int)set(s, "z2.nominal_ml_min", 50));
    TEST_ASSERT_EQUAL((int)Result::Inconsistent, (int)set(s, "z2.max_daily_ml", 20000));  // below max_run_ml
    Settings d;
    TEST_ASSERT_EQUAL_MEMORY(&d, &s, sizeof(s));
}

static void test_json_full_round_trip() {
    Settings s;
    set(s, "z4.max_daily_ml", 60000);
    set(s, "status_s", 600);
    set(s, "tz.std_min", -240);
    char buf[2048];
    size_t n = toJson(s, buf, sizeof(buf));
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_EQUAL(n, strlen(buf));
    Settings t;
    ImportReport rep;
    TEST_ASSERT_EQUAL(0, (int)fromJson(t, buf, &rep));
    TEST_ASSERT_EQUAL(keyCount(), rep.applied);
    TEST_ASSERT_EQUAL_MEMORY(&s, &t, sizeof(s));
}

static void test_json_only_changed() {
    Settings s;
    char buf[256];
    TEST_ASSERT_EQUAL(2, toJson(s, buf, sizeof(buf), true));
    TEST_ASSERT_EQUAL_STRING("{}", buf);
    set(s, "z2.max_run_s", 600);
    set(s, "telemetry_s", 300);
    toJson(s, buf, sizeof(buf), true);
    TEST_ASSERT_EQUAL_STRING("{\"telemetry_s\":300,\"z2.max_run_s\":600}", buf);
    Settings t;
    TEST_ASSERT_EQUAL(0, (int)fromJson(t, buf));
    TEST_ASSERT_EQUAL_MEMORY(&s, &t, sizeof(s));
    TEST_ASSERT_EQUAL(0, (int)fromJson(t, "{}"));
}

static void test_json_buffer_too_small() {
    Settings s;
    char buf[64];
    TEST_ASSERT_EQUAL(0, toJson(s, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("", buf);
}

static void test_json_import_is_tolerant_of_other_firmware_versions() {
    Settings s;
    ImportReport rep;
    // unknown key (newer firmware), value outside today's range (older firmware), booleans, spacing
    const char* in = " { \"future_key\" : 5 ,\n \"z1.max_run_s\": 999999, \"z1.enabled\": false, \"status_s\":120 } ";
    TEST_ASSERT_EQUAL(0, (int)fromJson(s, in, &rep));
    TEST_ASSERT_EQUAL(2, rep.applied);
    TEST_ASSERT_EQUAL(1, rep.unknown);
    TEST_ASSERT_EQUAL(1, rep.outOfRange);
    TEST_ASSERT_EQUAL(1800, s.zone[0].maxRunS);
    TEST_ASSERT_EQUAL(0, s.zone[0].enabled);
    TEST_ASSERT_EQUAL(120, s.statusS);
}

static void test_json_errors_leave_settings_untouched() {
    Settings s, d;
    const char* bad[] = {
        "",
        "[]",
        "{\"status_s\":120",
        "{\"status_s\":120,}",
        "{\"status_s\":}",
        "{\"status_s\":1.5}",
        "{\"status_s\":\"120\"}",
        "{\"status_s\":{\"a\":1}}",
        "{status_s:120}",
        "{\"status_s\":120} x",
        "{\"status_s\":120 \"telemetry_s\":60}",
    };
    for (const char* j : bad) {
        TEST_ASSERT_EQUAL_MESSAGE((int)Result::Syntax, (int)fromJson(s, j), j);
        TEST_ASSERT_EQUAL_MEMORY(&d, &s, sizeof(s));
    }
    // each value is fine on its own, together they are not
    TEST_ASSERT_EQUAL((int)Result::Inconsistent, (int)fromJson(s, "{\"status_s\":120,\"z1.min_ml_min\":7000}"));
    TEST_ASSERT_EQUAL_MEMORY(&d, &s, sizeof(s));
    // ... while a consistent pair that had to change together is accepted
    TEST_ASSERT_EQUAL(0, (int)fromJson(s, "{\"z1.min_ml_min\":7000,\"z1.nominal_ml_min\":8000,\"z1.max_ml_min\":9000}"));
}

static void test_apply_to_irrigation_config_keeps_the_wiring() {
    Settings s;
    set(s, "z2.max_run_s", 600);
    set(s, "z2.max_run_ml", 5000);
    set(s, "z2.enabled", 0);
    set(s, "prime_s", 45);
    set(s, "leak_ml", 800);
    irr::Config c;
    c.zones = 6;
    c.zone[1].flowSensor = 0;
    c.masterValve = 6;
    applyTo(s, c);
    TEST_ASSERT_EQUAL(6, c.zones);
    TEST_ASSERT_EQUAL(0, c.zone[1].flowSensor);
    TEST_ASSERT_EQUAL(6, c.masterValve);
    TEST_ASSERT_FALSE(c.zone[1].enabled);
    TEST_ASSERT_TRUE(c.zone[0].enabled);
    TEST_ASSERT_EQUAL(600, c.zone[1].maxRunS);
    TEST_ASSERT_EQUAL(5000, c.zone[1].maxRunMl);
    TEST_ASSERT_EQUAL(1800, c.zone[0].maxRunS);
    TEST_ASSERT_EQUAL(45, c.primeTimeoutS);
    TEST_ASSERT_EQUAL(800, c.leakMl);
}

static void test_valve_current_and_hand_alarm() {
    Settings s;
    power::CurrentConfig c;
    TEST_ASSERT_EQUAL(0, (int)set(s, "valve_min_ma", 150));
    TEST_ASSERT_EQUAL(0, (int)set(s, "valve_max_ma", 900));
    applyTo(s, c);
    TEST_ASSERT_EQUAL(150, c.minMa);
    TEST_ASSERT_EQUAL(900, c.maxMa);
    TEST_ASSERT_EQUAL((int)Result::Inconsistent, (int)set(s, "valve_min_ma", 900));
    TEST_ASSERT_EQUAL(0, (int)set(s, "valve_max_ma", 0));  // 0 = side not checked, any minimum goes
    TEST_ASSERT_EQUAL(0, (int)set(s, "valve_min_ma", 900));
    TEST_ASSERT_EQUAL(0, (int)set(s, "hand_alarm_min", 0));
    TEST_ASSERT_EQUAL((int)Result::OutOfRange, (int)set(s, "hand_alarm_min", 2000));
    TEST_ASSERT_EQUAL(0, s.handAlarmMin);
}

static void test_time_zone() {
    Settings s;
    TEST_ASSERT_EQUAL(0, timeZone(s).dstMin);
    set(s, "tz.std_min", 60);
    set(s, "dst.minutes", 60);
    timeconv::TimeZone tz = timeZone(s);
    TEST_ASSERT_EQUAL(60, tz.stdMin);
    TEST_ASSERT_EQUAL(60, tz.dstMin);
    TEST_ASSERT_EQUAL(3, tz.start.month);
    TEST_ASSERT_EQUAL(10, tz.end.month);
    TEST_ASSERT_EQUAL((int)Result::Inconsistent, (int)set(s, "dst.end_month", 3));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_defaults_are_consistent_and_in_range);
    RUN_TEST(test_every_key_has_a_unique_name_and_round_trips);
    RUN_TEST(test_keys_reach_the_right_fields);
    RUN_TEST(test_bad_changes_are_refused_and_change_nothing);
    RUN_TEST(test_json_full_round_trip);
    RUN_TEST(test_json_only_changed);
    RUN_TEST(test_json_buffer_too_small);
    RUN_TEST(test_json_import_is_tolerant_of_other_firmware_versions);
    RUN_TEST(test_json_errors_leave_settings_untouched);
    RUN_TEST(test_apply_to_irrigation_config_keeps_the_wiring);
    RUN_TEST(test_valve_current_and_hand_alarm);
    RUN_TEST(test_time_zone);
    return UNITY_END();
}
