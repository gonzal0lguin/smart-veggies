// Host tests for the service WiFi time window (lib/service_wifi/service_window.h).
#include <unity.h>

#include "service_window.h"

void setUp() {}
void tearDown() {}

static void test_closed_until_opened() {
    svc::Window w;
    TEST_ASSERT_FALSE(w.active());
    TEST_ASSERT_FALSE(w.expired(1000000));
    TEST_ASSERT_EQUAL_UINT32(0, w.secondsLeft(5));
    w.open(1000, 0);  // zero minutes = not opened
    TEST_ASSERT_FALSE(w.active());
}

static void test_expires_once_after_its_time() {
    svc::Window w;
    w.open(1000, 10);
    TEST_ASSERT_TRUE(w.active());
    TEST_ASSERT_EQUAL_UINT32(600, w.secondsLeft(1000));
    TEST_ASSERT_FALSE(w.expired(1000 + 599999));
    TEST_ASSERT_EQUAL_UINT32(1, w.secondsLeft(1000 + 599999));
    TEST_ASSERT_TRUE(w.expired(1000 + 600000));
    TEST_ASSERT_FALSE(w.active());
    TEST_ASSERT_FALSE(w.expired(1000 + 700000));  // reported only once
}

static void test_requests_restart_the_time() {
    svc::Window w;
    w.open(0, 5);
    w.touch(290000);
    TEST_ASSERT_FALSE(w.expired(300000));
    TEST_ASSERT_EQUAL_UINT32(290, w.secondsLeft(300000));
    TEST_ASSERT_TRUE(w.expired(590000));
    w.touch(600000);  // a late request does not reopen it
    TEST_ASSERT_FALSE(w.active());
}

static void test_upload_holds_it_open() {
    svc::Window w;
    w.open(0, 1);
    w.hold();
    TEST_ASSERT_FALSE(w.expired(500000));
    w.release(500000);
    TEST_ASSERT_FALSE(w.expired(559999));
    TEST_ASSERT_TRUE(w.expired(560000));
}

static void test_close_and_millis_rollover() {
    svc::Window w;
    w.open(0xFFFFF000u, 1);
    TEST_ASSERT_FALSE(w.expired(0x00000100u));  // 4352 ms later, across the 32-bit wrap
    TEST_ASSERT_TRUE(w.expired(0xFFFFF000u + 60000u));
    w.open(0, 1);
    w.close();
    TEST_ASSERT_FALSE(w.active());
    TEST_ASSERT_FALSE(w.expired(100000));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_closed_until_opened);
    RUN_TEST(test_expires_once_after_its_time);
    RUN_TEST(test_requests_restart_the_time);
    RUN_TEST(test_upload_holds_it_open);
    RUN_TEST(test_close_and_millis_rollover);
    return UNITY_END();
}
