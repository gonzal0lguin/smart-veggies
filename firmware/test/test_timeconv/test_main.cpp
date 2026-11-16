// Host unit tests for calendar maths and the DS3231 register image:  pio test -e native
#include <unity.h>

#include "timeconv.h"

using namespace timeconv;

void setUp() {}
void tearDown() {}

static void test_known_dates() {
    Civil c = fromEpoch(1704067200UL);  // 2024-01-01 00:00:00 UTC, a Monday
    TEST_ASSERT_EQUAL(2024, c.year);
    TEST_ASSERT_EQUAL(1, c.month);
    TEST_ASSERT_EQUAL(1, c.day);
    TEST_ASSERT_EQUAL(0, c.hour);
    TEST_ASSERT_EQUAL(1, c.weekday);

    c = fromEpoch(1709251199UL);  // 2024-02-29 23:59:59 UTC (leap day), a Thursday
    TEST_ASSERT_EQUAL(2, c.month);
    TEST_ASSERT_EQUAL(29, c.day);
    TEST_ASSERT_EQUAL(23, c.hour);
    TEST_ASSERT_EQUAL(59, c.minute);
    TEST_ASSERT_EQUAL(59, c.second);
    TEST_ASSERT_EQUAL(4, c.weekday);

    c = fromEpoch(1794787200UL);  // 2026-11-16 00:00:00 UTC, a Monday
    TEST_ASSERT_EQUAL(2026, c.year);
    TEST_ASSERT_EQUAL(11, c.month);
    TEST_ASSERT_EQUAL(16, c.day);
    TEST_ASSERT_EQUAL(1, c.weekday);
}

static void test_epoch_roundtrip() {
    // A prime step walks through every time of day, month end and leap year up to 2099.
    for (uint32_t e = MIN_VALID_EPOCH; e < 4102444800UL - 400000UL; e += 345679UL)
        TEST_ASSERT_EQUAL_UINT32(e, toEpoch(fromEpoch(e)));
}

static void test_bcd() {
    TEST_ASSERT_EQUAL_HEX8(0x59, toBcd(59));
    TEST_ASSERT_EQUAL(59, fromBcd(0x59));
    for (uint8_t v = 0; v < 100; v++) TEST_ASSERT_EQUAL(v, fromBcd(toBcd(v)));
}

static void test_rtc_regs_known() {
    uint8_t r[RTC_REGS];
    toRtcRegs(1709251199UL, r);  // 2024-02-29 23:59:59, Thursday
    const uint8_t expect[RTC_REGS] = {0x59, 0x59, 0x23, 5, 0x29, 0x02, 0x24};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, r, RTC_REGS);
}

static void test_rtc_regs_roundtrip() {
    for (uint32_t e = MIN_VALID_EPOCH; e < 4102444800UL - 400000UL; e += 345679UL) {
        uint8_t r[RTC_REGS];
        uint32_t back = 0;
        toRtcRegs(e, r);
        TEST_ASSERT_TRUE(fromRtcRegs(r, back));
        TEST_ASSERT_EQUAL_UINT32(e, back);
    }
}

static void test_rtc_ignores_century_and_12h() {
    uint8_t r[RTC_REGS] = {0x00, 0x30, 0x40 | 0x20 | 0x07, 2, 0x16, 0x80 | 0x11, 0x26};  // 7:30 PM, century bit set
    uint32_t e = 0;
    TEST_ASSERT_TRUE(fromRtcRegs(r, e));
    Civil c = fromEpoch(e);
    TEST_ASSERT_EQUAL(19, c.hour);
    TEST_ASSERT_EQUAL(30, c.minute);
    TEST_ASSERT_EQUAL(11, c.month);
    r[2] = 0x40 | 0x12;  // 12 AM = midnight
    TEST_ASSERT_TRUE(fromRtcRegs(r, e));
    TEST_ASSERT_EQUAL(0, fromEpoch(e).hour);
}

static void test_rtc_rejects_garbage() {
    uint32_t e = 0;
    const uint8_t blank[RTC_REGS] = {0, 0, 0, 1, 1, 1, 0};  // factory default 2000-01-01: not a real time
    TEST_ASSERT_FALSE(fromRtcRegs(blank, e));
    const uint8_t ff[RTC_REGS] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};  // bus floating
    TEST_ASSERT_FALSE(fromRtcRegs(ff, e));
    const uint8_t month13[RTC_REGS] = {0x00, 0x00, 0x12, 1, 0x15, 0x13, 0x26};
    TEST_ASSERT_FALSE(fromRtcRegs(month13, e));
    const uint8_t hour24[RTC_REGS] = {0x00, 0x00, 0x24, 1, 0x15, 0x06, 0x26};
    TEST_ASSERT_FALSE(fromRtcRegs(hour24, e));
    const uint8_t day0[RTC_REGS] = {0x00, 0x00, 0x12, 1, 0x00, 0x06, 0x26};
    TEST_ASSERT_FALSE(fromRtcRegs(day0, e));
}

static uint32_t utc(uint16_t y, uint8_t mo, uint8_t d, uint8_t h, uint8_t mi = 0) { return toEpoch(Civil{y, mo, d, h, mi, 0, 0}); }

static void test_dst_rule_dates() {
    const DstRule lastSunMar = {3, 5, 0, 2}, firstSatSep = {9, 1, 6, 24}, secondSunMar = {3, 2, 0, 2};
    TEST_ASSERT_EQUAL_UINT32(utc(2026, 3, 29, 2), ruleTime(lastSunMar, 2026));
    TEST_ASSERT_EQUAL_UINT32(utc(2027, 3, 28, 2), ruleTime(lastSunMar, 2027));
    TEST_ASSERT_EQUAL_UINT32(utc(2026, 9, 6, 0), ruleTime(firstSatSep, 2026));  // Saturday the 5th at 24:00
    TEST_ASSERT_EQUAL_UINT32(utc(2026, 3, 8, 2), ruleTime(secondSunMar, 2026));
    const DstRule lastSatDec = {12, 5, 6, 0}, firstSunMonthStartsSunday = {11, 1, 0, 0};
    TEST_ASSERT_EQUAL_UINT32(utc(2026, 12, 26, 0), ruleTime(lastSatDec, 2026));
    TEST_ASSERT_EQUAL_UINT32(utc(2026, 11, 1, 0), ruleTime(firstSunMonthStartsSunday, 2026));
}

static void test_dst_europe() {
    TimeZone cet;  // default rule is the EU one
    cet.stdMin = 60;
    cet.dstMin = 60;
    TEST_ASSERT_EQUAL(60, offsetMinutes(cet, utc(2026, 1, 15, 12)));
    TEST_ASSERT_EQUAL(60, offsetMinutes(cet, utc(2026, 3, 29, 0, 59)));   // 01:59 local
    TEST_ASSERT_EQUAL(120, offsetMinutes(cet, utc(2026, 3, 29, 1, 0)));   // 02:00 becomes 03:00
    TEST_ASSERT_EQUAL(120, offsetMinutes(cet, utc(2026, 7, 1, 12)));
    TEST_ASSERT_EQUAL(120, offsetMinutes(cet, utc(2026, 10, 25, 0, 59)));  // 02:59 summer time
    TEST_ASSERT_EQUAL(60, offsetMinutes(cet, utc(2026, 10, 25, 1, 0)));    // 03:00 becomes 02:00
    TEST_ASSERT_EQUAL(60, offsetMinutes(cet, utc(2026, 12, 31, 23, 59)));
}

static void test_dst_southern_hemisphere() {
    TimeZone scl;  // Santiago: <-04>4<-03>,M9.1.6/24,M4.1.6/24
    scl.stdMin = -240;
    scl.dstMin = 60;
    scl.start = {9, 1, 6, 24};
    scl.end = {4, 1, 6, 24};
    TEST_ASSERT_EQUAL(-180, offsetMinutes(scl, utc(2026, 1, 15, 12)));  // summer
    TEST_ASSERT_EQUAL(-180, offsetMinutes(scl, utc(2026, 4, 5, 2, 59)));
    TEST_ASSERT_EQUAL(-240, offsetMinutes(scl, utc(2026, 4, 5, 3, 0)));  // Sat 24:00 summer time -> 23:00
    TEST_ASSERT_EQUAL(-240, offsetMinutes(scl, utc(2026, 7, 1, 12)));    // winter
    TEST_ASSERT_EQUAL(-240, offsetMinutes(scl, utc(2026, 9, 6, 3, 59)));
    TEST_ASSERT_EQUAL(-180, offsetMinutes(scl, utc(2026, 9, 6, 4, 0)));  // Sat 24:00 -> Sun 01:00
    TEST_ASSERT_EQUAL(-180, offsetMinutes(scl, utc(2026, 12, 31, 23, 59)));
    TEST_ASSERT_EQUAL(-180, offsetMinutes(scl, utc(2027, 1, 1, 0, 0)));
    TEST_ASSERT_EQUAL(-180, offsetMinutes(scl, utc(2027, 1, 1, 5, 0)));
}

static void test_no_dst_rule() {
    TimeZone tz;
    tz.stdMin = 330;
    TEST_ASSERT_EQUAL(330, offsetMinutes(tz, utc(2026, 7, 1, 12)));
    TEST_ASSERT_FALSE(dstActive(tz, utc(2026, 7, 1, 12)));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_known_dates);
    RUN_TEST(test_epoch_roundtrip);
    RUN_TEST(test_bcd);
    RUN_TEST(test_rtc_regs_known);
    RUN_TEST(test_rtc_regs_roundtrip);
    RUN_TEST(test_rtc_ignores_century_and_12h);
    RUN_TEST(test_rtc_rejects_garbage);
    RUN_TEST(test_dst_rule_dates);
    RUN_TEST(test_dst_europe);
    RUN_TEST(test_dst_southern_hemisphere);
    RUN_TEST(test_no_dst_rule);
    return UNITY_END();
}
