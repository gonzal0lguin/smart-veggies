#include <string.h>
// Host unit tests: watering programs.  pio test -e native
#include <unity.h>

#include "scheduler.h"

using namespace sched;

void setUp() {}
void tearDown() {}

// 2026-11-16 00:00:00 UTC is a Monday.
constexpr uint32_t MON = 1794787200u;

static uint32_t at(uint32_t day0, int day, int h, int m, int s = 0) { return day0 + day * 86400 + h * 3600 + m * 60 + s; }

static void test_weekday() {
    TEST_ASSERT_EQUAL(4, weekday(0));  // 1970-01-01 was a Thursday
    TEST_ASSERT_EQUAL(1, weekday(MON));
    TEST_ASSERT_EQUAL(0, weekday(MON + 6 * 86400));
    TEST_ASSERT_EQUAL(7 * 60 + 30, minuteOfDay(at(MON, 0, 7, 30, 59)));
}

static void test_fires_once_at_start_minute() {
    Scheduler s;
    s.programs[2].enabled = 1;
    s.programs[2].startMin = 7 * 60;
    uint8_t out[4];
    TEST_ASSERT_EQUAL(0, s.due(at(MON, 0, 6, 59, 30), out, 4));
    TEST_ASSERT_EQUAL(1, s.due(at(MON, 0, 7, 0, 1), out, 4));
    TEST_ASSERT_EQUAL(2, out[0]);
    for (int sec = 2; sec < 60; sec++) TEST_ASSERT_EQUAL(0, s.due(at(MON, 0, 7, 0, sec), out, 4));
    TEST_ASSERT_EQUAL(0, s.due(at(MON, 0, 7, 1), out, 4));
    TEST_ASSERT_EQUAL(1, s.due(at(MON, 1, 7, 0), out, 4));  // next day (after a long gap)
}

static void test_weekday_mask() {
    Scheduler s;
    s.programs[0].enabled = 1;
    s.programs[0].startMin = 600;
    s.programs[0].days = (1 << 1) | (1 << 3);  // Monday, Wednesday
    uint8_t out[4];
    int fired = 0;
    for (int d = 0; d < 7; d++) {
        s.due(at(MON, d, 9, 59), out, 4);
        int n = s.due(at(MON, d, 10, 0), out, 4);
        TEST_ASSERT_EQUAL((d == 0 || d == 2) ? 1 : 0, n);
        fired += n;
    }
    TEST_ASSERT_EQUAL(2, fired);
}

static void test_short_gap_is_caught_up_long_gap_is_not() {
    Scheduler s;
    s.programs[0].enabled = 1;
    s.programs[0].startMin = 8 * 60;
    uint8_t out[4];
    s.due(at(MON, 0, 7, 59), out, 4);
    TEST_ASSERT_EQUAL(1, s.due(at(MON, 0, 8, 1, 30), out, 4));  // loop was busy for 90 s
    Scheduler t = Scheduler();
    t.programs[0] = s.programs[0];
    t.due(at(MON, 0, 7, 0), out, 4);
    TEST_ASSERT_EQUAL(0, t.due(at(MON, 0, 8, 30), out, 4));  // clock jumped: do not replay
    TEST_ASSERT_EQUAL(0, t.due(at(MON, 0, 7, 0), out, 4));   // clock went backwards
}

static void test_first_call_in_start_minute_fires() {
    Scheduler s;
    s.programs[0].enabled = 1;
    s.programs[0].startMin = 8 * 60;
    uint8_t out[4];
    TEST_ASSERT_EQUAL(1, s.due(at(MON, 0, 8, 0, 20), out, 4));  // booted during the start minute
}

static void test_disabled_and_multiple() {
    Scheduler s;
    for (int i = 0; i < 3; i++) s.programs[i].startMin = 300;
    s.programs[0].enabled = s.programs[2].enabled = 1;
    uint8_t out[4];
    TEST_ASSERT_EQUAL(2, s.due(at(MON, 0, 5, 0), out, 4));
    TEST_ASSERT_EQUAL(0, out[0]);
    TEST_ASSERT_EQUAL(2, out[1]);
}

static void test_new_day() {
    Scheduler s;
    TEST_ASSERT_FALSE(s.newDay(at(MON, 0, 12, 0)));
    TEST_ASSERT_FALSE(s.newDay(at(MON, 0, 23, 59, 59)));
    TEST_ASSERT_TRUE(s.newDay(at(MON, 1, 0, 0)));
    TEST_ASSERT_FALSE(s.newDay(at(MON, 1, 0, 1)));
}

static void test_new_day_ignores_the_repeated_hour() {
    Scheduler s;
    s.newDay(at(MON, 0, 23, 30));
    TEST_ASSERT_TRUE(s.newDay(at(MON, 1, 0, 0)));     // midnight ...
    TEST_ASSERT_FALSE(s.newDay(at(MON, 0, 23, 0)));   // ... clock goes back an hour
    TEST_ASSERT_FALSE(s.newDay(at(MON, 1, 0, 0)));    // same midnight again: counters stay
    TEST_ASSERT_TRUE(s.newDay(at(MON, 2, 0, 0)));
    // a clock corrected by days starts a new reference without firing
    TEST_ASSERT_FALSE(s.newDay(at(MON, -3, 12, 0)));
    TEST_ASSERT_TRUE(s.newDay(at(MON, -2, 0, 0)));
}

static void test_rain_skip_with_clock() {
    RainSkip r;
    TEST_ASSERT_FALSE(r.active(MON, 10));
    r.set(24, MON, 10);
    TEST_ASSERT_EQUAL_UINT32(MON + 86400, r.untilUtc());
    TEST_ASSERT_TRUE(r.active(MON + 86399, 99999));
    TEST_ASSERT_FALSE(r.active(MON + 86400, 99999));
    TEST_ASSERT_EQUAL_UINT32(0, r.untilUtc());  // expired: nothing left to store
    r.set(24, MON, 10);
    r.set(0, MON, 10);  // cancel
    TEST_ASSERT_FALSE(r.active(MON + 1, 11));
    TEST_ASSERT_EQUAL_UINT32(0, r.untilUtc());
}

static void test_rain_skip_survives_reboot() {
    RainSkip before;
    before.set(12, MON, 500);
    RainSkip after;  // uptime starts again at 0
    after.restore(before.untilUtc());
    TEST_ASSERT_TRUE(after.active(0, 5));  // clock not set yet: stay on the dry side
    TEST_ASSERT_TRUE(after.active(MON + 3600, 60));
    TEST_ASSERT_FALSE(after.active(MON + 12 * 3600, 120));
}

static void test_rain_skip_set_before_the_clock_is_known() {
    RainSkip r;
    r.set(2, 0, 100);
    TEST_ASSERT_EQUAL_UINT32(0, r.untilUtc());
    TEST_ASSERT_TRUE(r.active(0, 100 + 3600));
    TEST_ASSERT_TRUE(r.active(MON, 100 + 3600));  // time arrives with one hour left
    TEST_ASSERT_EQUAL_UINT32(MON + 3600, r.untilUtc());
    TEST_ASSERT_FALSE(r.active(MON + 3600, 100 + 7200));
    RainSkip q;
    q.set(1, 0, 100);
    TEST_ASSERT_FALSE(q.active(0, 100 + 3600));  // ran out on uptime alone
}


static void test_program_text_round_trip() {
    sched::Program p;
    TEST_ASSERT_NULL(sched::parseProgram("2 06:30 2.5 3E 60", 6, p));
    TEST_ASSERT_EQUAL(1, p.enabled);
    TEST_ASSERT_EQUAL(1, p.zone);
    TEST_ASSERT_EQUAL(390, p.startMin);
    TEST_ASSERT_EQUAL(2500, p.ml);
    TEST_ASSERT_EQUAL_HEX8(0x3E, p.days);
    TEST_ASSERT_EQUAL(60, p.skipAbovePct);
    char buf[40];
    sched::formatProgram(p, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("2 06:30 2.500 3E 60", buf);
    sched::Program q;
    TEST_ASSERT_NULL(sched::parseProgram(buf, 6, q));
    TEST_ASSERT_EQUAL_MEMORY(&p, &q, sizeof(p));
    TEST_ASSERT_NULL(sched::parseProgram("1 7:05 0.3", 6, q));  // days and skip optional
    TEST_ASSERT_EQUAL_HEX8(sched::EVERY_DAY, q.days);
    TEST_ASSERT_EQUAL(300, q.ml);
    TEST_ASSERT_NULL(sched::parseProgram(" off", 6, q));
    TEST_ASSERT_EQUAL(0, q.enabled);
    sched::formatProgram(q, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("off", buf);
}

static void test_program_text_rejects_bad_input() {
    sched::Program p;
    p.zone = 5;
    const char* bad[] = {"", "2 06:30", "7 06:30 1", "0 06:30 1", "1 24:00 1", "1 06:60 1", "1 0630 1", "1 06:30 0",
                         "1 06:30 -1", "1 06:30 1 80", "1 06:30 1 00", "1 06:30 1 7Z", "1 06:30 1 7F 101",
                         "1 06:30 1 7F 50 x", "offset"};
    for (const char* t : bad) {
        TEST_ASSERT_NOT_NULL_MESSAGE(sched::parseProgram(t, 6, p), t);
        TEST_ASSERT_EQUAL(5, p.zone);  // untouched
    }
}


static void test_programs_text_all_or_nothing() {
    sched::Program progs[sched::MAX_PROGRAMS];
    progs[3].enabled = 1;
    progs[3].zone = 2;
    char err[80] = "";
    TEST_ASSERT_TRUE(sched::parsePrograms("# morning\r\n1: 2 06:30 2.5\r\n\n12: 6 21:00 1 41 70\n", 6, progs, err, sizeof(err)));
    TEST_ASSERT_EQUAL(1, progs[0].enabled);
    TEST_ASSERT_EQUAL(1, progs[0].zone);
    TEST_ASSERT_EQUAL(1, progs[11].enabled);
    TEST_ASSERT_EQUAL_HEX8(0x41, progs[11].days);
    TEST_ASSERT_EQUAL(2, progs[3].zone);  // not listed: kept
    sched::Program before[sched::MAX_PROGRAMS];
    memcpy(before, progs, sizeof(before));
    TEST_ASSERT_FALSE(sched::parsePrograms("1: off\n2: 9 06:00 1\n", 6, progs, err, sizeof(err)));
    TEST_ASSERT_EQUAL_STRING("line 2 (program 2): no such zone", err);
    TEST_ASSERT_EQUAL_MEMORY(before, progs, sizeof(before));  // program 1 not switched off
    TEST_ASSERT_FALSE(sched::parsePrograms("13: off", 6, progs, err, sizeof(err)));
    TEST_ASSERT_FALSE(sched::parsePrograms("x: off", 6, progs, err, sizeof(err)));
    TEST_ASSERT_FALSE(sched::parsePrograms("1 off", 6, progs, err, sizeof(err)));
    TEST_ASSERT_TRUE(sched::parsePrograms("1: off", 6, progs, err, sizeof(err)));
    TEST_ASSERT_EQUAL(0, progs[0].enabled);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_weekday);
    RUN_TEST(test_fires_once_at_start_minute);
    RUN_TEST(test_weekday_mask);
    RUN_TEST(test_short_gap_is_caught_up_long_gap_is_not);
    RUN_TEST(test_first_call_in_start_minute_fires);
    RUN_TEST(test_disabled_and_multiple);
    RUN_TEST(test_new_day);
    RUN_TEST(test_new_day_ignores_the_repeated_hour);
    RUN_TEST(test_rain_skip_with_clock);
    RUN_TEST(test_rain_skip_survives_reboot);
    RUN_TEST(test_rain_skip_set_before_the_clock_is_known);
    RUN_TEST(test_program_text_round_trip);
    RUN_TEST(test_program_text_rejects_bad_input);
    RUN_TEST(test_programs_text_all_or_nothing);
    return UNITY_END();
}
