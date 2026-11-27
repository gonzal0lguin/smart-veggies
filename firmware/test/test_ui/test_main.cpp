// Host unit tests: knob + display user interface.  pio test -e native
#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "ui.h"

using namespace ui;

void setUp() {}
void tearDown() {}

struct FakeHost : Host {
    Status st;
    ZoneView zones[settings::ZONES];
    settings::Settings cfg;
    int stops = 0, clears = 0, changed = 0;
    int runZone = -1;
    uint32_t runMl = 0;
    uint16_t runS = 0, rainHours = 999;
    irr::Reject answer = irr::Reject::Ok;
    bool storeOk = true;
    sched::Program progs[sched::MAX_PROGRAMS];
    int progSaves = 0;
    bool wifi = false, wifiStarts = true;

    void status(Status& out) override { out = st; }
    void zone(uint8_t z, ZoneView& out) override { out = zones[z]; }
    irr::Reject runVolume(uint8_t z, uint32_t ml) override { return runZone = z, runMl = ml, runS = 0, answer; }
    irr::Reject runTime(uint8_t z, uint16_t s) override { return runZone = z, runS = s, runMl = 0, answer; }
    void stopAll() override { stops++; }
    void clearFaults() override { clears++; }
    void setAuto(bool on) override { st.autoMode = on; }
    void setRainSkip(uint16_t h) override { rainHours = h; }
    settings::Settings& settings() override { return cfg; }
    bool settingsChanged() override { return changed++, storeOk; }
    sched::Program& program(uint8_t i) override { return progs[i]; }
    bool programsChanged() override { return progSaves++, storeOk; }
    uint8_t infoLines(Info) override { return 9; }
    void infoLine(Info, uint8_t i, char* out, size_t cap) override { snprintf(out, cap, "diag line %u", i); }
    bool serviceWifi() override { return wifi; }
    bool setServiceWifi(bool on) override { return wifi = on && wifiStarts, !on || wifiStarts; }
    void serviceWifiInfo(char* ssid, size_t ssidCap, char* pass, size_t passCap) override {
        snprintf(ssid, ssidCap, "veggies-node-01");
        snprintf(pass, passCap, "secret-pass");
    }
};

struct Rig {
    FakeHost host;
    Ui ui{host};
    uint32_t now = 1000;
    Rig() { ui.tick(now); }
    void wait(uint32_t ms) { ui.tick(now += ms); }
    const char* row(uint8_t r) { return ui.render().text[r]; }
    bool has(const char* needle) {
        const Frame& f = ui.render();
        for (uint8_t r = 0; r < ROWS; r++)
            if (strstr(f.text[r], needle)) return true;
        return false;
    }
    int selectedRow() {
        uint8_t inv = ui.render().invert;
        for (int r = 0; r < ROWS; r++)
            if (inv & (1u << r)) return r;
        return -1;
    }
    void menu(int item) {  // from Home
        ui.click();
        ui.turn(item);
        ui.click();
    }
};

static void test_home_shows_clock_zones_and_alerts() {
    Rig r;
    r.host.st.clockValid = true;
    r.host.st.hour = 7, r.host.st.minute = 5;
    r.host.st.linkOk = true;
    r.host.zones[0].soilPct = 42;
    r.host.zones[0].todayMl = 2500;
    r.host.zones[1].state = irr::State::Dosing;
    r.host.zones[1].soilPct = 100;
    r.host.zones[3].sw = SW_HAND;
    r.host.zones[4].fault = irr::FAULT_NO_FLOW;
    r.host.zones[5].sw = SW_OFF;
    TEST_ASSERT_EQUAL_STRING("07:05  auto   link ok", r.row(0));
    TEST_ASSERT_EQUAL_STRING("1 idle 42% 2 DOSE 99%", r.row(1));
    TEST_ASSERT_EQUAL_STRING("3 idle  -- 4 HAND  --", r.row(2));
    TEST_ASSERT_EQUAL_STRING("5 FLT!  -- 6 OFF   --", r.row(3));
    TEST_ASSERT_EQUAL_STRING("today 2.5 L", r.row(4));
    TEST_ASSERT_EQUAL_STRING("FAULT: see Zones", r.row(5));
    r.host.st.leak = true;
    TEST_ASSERT_EQUAL_STRING("LEAK: water flowing!", r.row(5));
    r.host.st.activeZone = 1;
    r.host.st.runMl = 1250;
    TEST_ASSERT_TRUE(r.has("zone 2: 1.2 L so far") || r.has("zone 2: 1.3 L so far"));
    r.host.st.clockValid = false;
    r.host.st.linkOk = false;
    r.host.st.autoMode = false;
    TEST_ASSERT_EQUAL_STRING("--:--  MANUAL NO LINK", r.row(0));
}

static void test_no_row_is_ever_longer_than_the_display() {
    Rig r;
    r.host.st.activeZone = 5;
    r.host.st.runMl = 123456;
    r.host.st.rainSkip = true;
    r.host.st.rainSkipH = 168;
    r.host.progs[0].enabled = 1, r.host.progs[0].ml = 999900, r.host.progs[0].startMin = 1439, r.host.progs[0].days = 0x2A;
    for (int step = 0; step < 400; step++) {
        const Frame& f = r.ui.render();
        for (uint8_t row = 0; row < ROWS; row++) TEST_ASSERT_TRUE(strlen(f.text[row]) <= COLS);
        // wander through everything
        if (step % 7 == 3) r.ui.click();
        else if (step % 31 == 30) r.ui.longPress();
        else r.ui.turn(step % 5 == 0 ? -1 : 1, 1 + step % 3);
        r.wait(100);
    }
}

static void test_long_press_on_home_stops_everything() {
    Rig r;
    r.ui.longPress();
    TEST_ASSERT_EQUAL(1, r.host.stops);
    TEST_ASSERT_EQUAL_STRING("all valves closed", r.row(5));
    r.wait(TOAST_MS + 100);
    TEST_ASSERT_FALSE(r.has("all valves closed"));
}

static void test_menu_scrolls_and_selection_is_marked() {
    Rig r;
    r.ui.click();
    TEST_ASSERT_EQUAL((int)Screen::Menu, (int)r.ui.screen());
    TEST_ASSERT_EQUAL_STRING("Menu", r.row(0));
    TEST_ASSERT_EQUAL_STRING("Manual run", r.row(1));
    TEST_ASSERT_EQUAL(1, r.selectedRow());
    r.ui.turn(-3);  // stays on the first item
    TEST_ASSERT_EQUAL(1, r.selectedRow());
    r.ui.turn(100);  // and stops on the last
    TEST_ASSERT_EQUAL_STRING("Back", r.row(5));
    TEST_ASSERT_EQUAL(5, r.selectedRow());
    r.ui.click();
    TEST_ASSERT_EQUAL((int)Screen::Home, (int)r.ui.screen());
}

static void test_manual_run_by_volume() {
    Rig r;
    r.menu(0);
    TEST_ASSERT_EQUAL((int)Screen::ManualRun, (int)r.ui.screen());
    r.ui.click();   // edit the zone
    r.ui.turn(2);
    TEST_ASSERT_TRUE(r.has("Zone     <3>"));
    r.ui.click();
    r.ui.turn(2);   // to Amount
    r.ui.click();
    r.ui.turn(4);   // 2.0 -> 4.0 L
    TEST_ASSERT_TRUE(r.has("<4.0 L>"));
    r.ui.click();
    r.ui.turn(1);   // START
    r.ui.click();
    TEST_ASSERT_EQUAL(2, r.host.runZone);
    TEST_ASSERT_EQUAL(4000, r.host.runMl);
    TEST_ASSERT_EQUAL((int)Screen::Home, (int)r.ui.screen());
    TEST_ASSERT_EQUAL_STRING("zone 3 started", r.row(5));
}

static void test_manual_run_by_time_respects_the_zone_limit() {
    Rig r;
    r.host.cfg.zone[0].maxRunS = 600;
    r.menu(0);
    r.ui.turn(1);   // By
    r.ui.click();
    r.ui.turn(1);
    r.ui.click();
    TEST_ASSERT_TRUE(r.has("minutes"));
    r.ui.turn(1);   // Amount
    r.ui.click();
    r.ui.turn(50, 5);
    TEST_ASSERT_TRUE(r.has("<10 min>"));  // capped at max_run_s
    r.ui.click();
    r.ui.turn(1);
    r.ui.click();
    TEST_ASSERT_EQUAL(0, r.host.runZone);
    TEST_ASSERT_EQUAL(600, r.host.runS);
}

static void test_refused_run_says_why_and_stays() {
    Rig r;
    r.host.answer = irr::Reject::LockedOut;
    r.menu(0);
    r.ui.turn(3);
    r.ui.click();
    TEST_ASSERT_EQUAL((int)Screen::ManualRun, (int)r.ui.screen());
    TEST_ASSERT_EQUAL_STRING("switch is OFF", r.row(5));
}

static void test_schedules_toggle_rain_skip_and_clear() {
    Rig r;
    r.ui.click();
    r.ui.turn(2);
    TEST_ASSERT_TRUE(r.has("Schedules: on"));
    r.ui.click();
    TEST_ASSERT_FALSE(r.host.st.autoMode);
    TEST_ASSERT_TRUE(r.has("Schedules: OFF"));
    r.ui.turn(1);   // Rain skip
    r.ui.click();
    r.ui.turn(2);   // 24 -> 36 h
    r.ui.click();
    TEST_ASSERT_EQUAL(36, r.host.rainHours);
    TEST_ASSERT_EQUAL((int)Screen::Home, (int)r.ui.screen());
    r.menu(4);
    TEST_ASSERT_EQUAL(1, r.host.clears);
    r.ui.longPress();  // clearing stays in the menu
    r.menu(1);
    TEST_ASSERT_EQUAL(1, r.host.stops);
}

static void test_service_wifi_from_the_menu() {
    Rig r;
    r.menu(9);
    TEST_ASSERT_TRUE(r.host.wifi);
    TEST_ASSERT_EQUAL((int)Screen::Wifi, (int)r.ui.screen());
    TEST_ASSERT_EQUAL_STRING("Service WiFi  ON", r.row(0));
    TEST_ASSERT_EQUAL_STRING("net  veggies-node-01", r.row(1));
    TEST_ASSERT_EQUAL_STRING("pass secret-pass", r.row(2));
    r.ui.longPress();  // leaving the page leaves it on
    TEST_ASSERT_EQUAL((int)Screen::Menu, (int)r.ui.screen());
    TEST_ASSERT_TRUE(r.host.wifi);
    r.ui.click();      // cursor is still on the item: shows the page again, no restart
    TEST_ASSERT_EQUAL((int)Screen::Wifi, (int)r.ui.screen());
    r.host.wifi = false;  // timed out meanwhile
    TEST_ASSERT_EQUAL_STRING("Service WiFi  off", r.row(0));
    r.host.wifi = true;
    r.ui.click();      // click switches it off
    TEST_ASSERT_FALSE(r.host.wifi);
    TEST_ASSERT_EQUAL((int)Screen::Menu, (int)r.ui.screen());
    r.ui.longPress();
    r.host.wifiStarts = false;
    r.menu(9);
    TEST_ASSERT_EQUAL((int)Screen::Menu, (int)r.ui.screen());
    TEST_ASSERT_TRUE(r.has("WiFi did not start"));
}

static void test_zone_and_info_pages() {
    Rig r;
    r.host.zones[1].fault = irr::FAULT_BURST;
    r.host.zones[1].open = true;
    r.menu(5);
    TEST_ASSERT_EQUAL_STRING("Zone 1 of 6", r.row(0));
    r.ui.turn(1);
    TEST_ASSERT_EQUAL_STRING("Zone 2 of 6", r.row(0));
    TEST_ASSERT_TRUE(r.has("valve  OPEN  sw auto"));
    TEST_ASSERT_EQUAL_STRING("FAULT: flow too high", r.row(5));
    r.ui.click();
    TEST_ASSERT_EQUAL((int)Screen::Menu, (int)r.ui.screen());
    r.ui.longPress();
    r.menu(8);
    TEST_ASSERT_EQUAL_STRING("diag line 0", r.row(1));
    r.ui.turn(100);
    TEST_ASSERT_EQUAL_STRING("diag line 8", r.row(5));  // 9 lines, 5 visible
}

static void test_setting_is_edited_checked_and_stored() {
    Rig r;
    r.menu(7);
    char name[32];
    size_t key = 0;
    for (; key < settings::keyCount(); key++) {
        settings::keyName(key, name, sizeof(name));
        if (!strcmp(name, "z2.max_run_s")) break;
    }
    r.ui.turn((int)key);
    TEST_ASSERT_TRUE(r.has("z2.max_run_s"));
    TEST_ASSERT_TRUE(r.has("1800"));
    r.ui.click();
    TEST_ASSERT_EQUAL((int)Screen::SettingEdit, (int)r.ui.screen());
    TEST_ASSERT_TRUE(r.has("range  10..7200"));
    r.ui.turn(-2, 5);  // fast: 500 s per detent
    TEST_ASSERT_TRUE(r.has("<800>"));
    r.ui.turn(5);       // slow: 10 s steps
    TEST_ASSERT_TRUE(r.has("<850>"));
    r.ui.click();
    TEST_ASSERT_EQUAL(850, r.host.cfg.zone[1].maxRunS);
    TEST_ASSERT_EQUAL(1, r.host.changed);
    TEST_ASSERT_EQUAL((int)Screen::Settings, (int)r.ui.screen());
    TEST_ASSERT_TRUE(r.has("z2.max_run_s"));  // list is where we left it
    // long press cancels an edit
    r.ui.click();
    r.ui.turn(-200, 5);
    TEST_ASSERT_TRUE(r.has("<10>"));  // clamped to the hard range
    r.ui.longPress();
    TEST_ASSERT_EQUAL(850, r.host.cfg.zone[1].maxRunS);
    TEST_ASSERT_EQUAL(1, r.host.changed);
}

static void test_inconsistent_setting_is_refused() {
    Rig r;
    r.menu(7);
    char name[32];
    size_t key = 0;
    for (; key < settings::keyCount(); key++) {
        settings::keyName(key, name, sizeof(name));
        if (!strcmp(name, "z1.min_ml_min")) break;
    }
    r.ui.turn((int)key);
    r.ui.click();
    r.ui.turn(100, 5);  // far above max_ml_min
    r.ui.click();
    TEST_ASSERT_EQUAL((int)Screen::SettingEdit, (int)r.ui.screen());
    TEST_ASSERT_EQUAL_STRING("clashes with others", r.row(5));
    TEST_ASSERT_EQUAL(100, r.host.cfg.zone[0].minMlMin);
    TEST_ASSERT_EQUAL(0, r.host.changed);
}

static void test_idle_returns_home_and_backlight_times_out() {
    Rig r;
    r.menu(7);
    r.ui.click();  // editing a setting
    r.wait(IDLE_HOME_MS - 1000);
    TEST_ASSERT_EQUAL((int)Screen::SettingEdit, (int)r.ui.screen());
    r.wait(2000);
    TEST_ASSERT_EQUAL((int)Screen::Home, (int)r.ui.screen());
    TEST_ASSERT_EQUAL(0, r.host.changed);
    TEST_ASSERT_TRUE(r.ui.backlight());
    r.wait(BACKLIGHT_MS);
    TEST_ASSERT_FALSE(r.ui.backlight());
    r.ui.turn(1);
    TEST_ASSERT_TRUE(r.ui.backlight());
}

static sched::Program prog(uint8_t zone, uint16_t startMin, uint32_t ml, uint8_t days = sched::EVERY_DAY) {
    sched::Program p;
    p.enabled = 1, p.zone = zone, p.startMin = startMin, p.ml = ml, p.days = days;
    return p;
}

static void test_programs_list_shows_all_twelve() {
    Rig r;
    r.host.progs[0] = prog(1, 6 * 60 + 30, 2500);
    r.host.progs[2] = prog(0, 21 * 60, 250, 0x2A);
    r.host.progs[3] = prog(5, 0, 4000);
    r.host.progs[3].enabled = 0;  // switched off but remembered
    r.menu(6);
    TEST_ASSERT_EQUAL((int)Screen::Programs, (int)r.ui.screen());
    TEST_ASSERT_EQUAL_STRING("Programs", r.row(0));
    TEST_ASSERT_EQUAL_STRING(" 1 z2 06:30 2.5L", r.row(1));
    TEST_ASSERT_EQUAL_STRING(" 2 off", r.row(2));
    TEST_ASSERT_EQUAL_STRING(" 3 z1 21:00 0.250L *", r.row(3));  // * = not every day
    TEST_ASSERT_EQUAL_STRING(" 4 off", r.row(4));
    TEST_ASSERT_EQUAL(1, r.selectedRow());
    r.ui.turn(100);
    TEST_ASSERT_EQUAL_STRING("12 off", r.row(5));
    TEST_ASSERT_EQUAL(5, r.selectedRow());
    r.ui.longPress();
    TEST_ASSERT_EQUAL((int)Screen::Menu, (int)r.ui.screen());
}

static void test_new_program_is_edited_and_saved() {
    Rig r;
    r.menu(6);
    r.ui.turn(1);
    r.ui.click();  // program 2, never set
    TEST_ASSERT_EQUAL((int)Screen::ProgramEdit, (int)r.ui.screen());
    TEST_ASSERT_EQUAL_STRING("Program 2", r.row(0));
    TEST_ASSERT_EQUAL_STRING("Program   off", r.row(1));
    TEST_ASSERT_EQUAL_STRING("Zone      1", r.row(2));
    TEST_ASSERT_EQUAL_STRING("Start     06:00", r.row(3));
    TEST_ASSERT_EQUAL_STRING("Litres    2.0", r.row(4));
    r.ui.click();  // on/off toggles at once
    TEST_ASSERT_EQUAL_STRING("Program   ON", r.row(1));
    r.ui.turn(1);
    r.ui.click();
    TEST_ASSERT_EQUAL_STRING("Zone      <1>", r.row(2));
    r.ui.turn(2);
    r.ui.click();
    TEST_ASSERT_EQUAL_STRING("Zone      3", r.row(2));
    r.ui.turn(1);
    r.ui.click();
    r.ui.turn(6);  // 5 min a detent
    r.ui.turn(3, 5);  // fast: 25 min a detent
    TEST_ASSERT_EQUAL_STRING("Start     <07:45>", r.row(3));
    r.ui.click();
    r.ui.turn(1);
    r.ui.click();
    r.ui.turn(1);  // 0.5 L a detent
    r.ui.click();
    r.ui.turn(1);
    r.ui.click();
    TEST_ASSERT_TRUE(r.has("Days      <SMTWTFS>"));
    r.ui.turn(1);
    TEST_ASSERT_TRUE(r.has("Days      <-M-W-F->"));
    r.ui.click();
    r.ui.turn(1);
    TEST_ASSERT_TRUE(r.has("Skip if>= never"));
    r.ui.click();
    r.ui.turn(12);
    TEST_ASSERT_TRUE(r.has("Skip if>= <60%>"));
    r.ui.longPress();  // leaves the field, keeps the value, stays in the editor
    TEST_ASSERT_EQUAL((int)Screen::ProgramEdit, (int)r.ui.screen());
    TEST_ASSERT_TRUE(r.has("Skip if>= 60%"));
    TEST_ASSERT_EQUAL(0, r.host.progSaves);
    TEST_ASSERT_EQUAL(0, r.host.progs[1].enabled);  // nothing written before Save
    r.ui.turn(1);
    TEST_ASSERT_EQUAL_STRING("Save", r.row(r.selectedRow()));
    r.ui.click();
    TEST_ASSERT_EQUAL(1, r.host.progSaves);
    TEST_ASSERT_EQUAL((int)Screen::Programs, (int)r.ui.screen());
    TEST_ASSERT_EQUAL_STRING("program 2 saved", r.row(5));
    TEST_ASSERT_EQUAL_STRING(" 2 z3 07:45 2.5L *", r.row(r.selectedRow()));
    // the same program the console and service page would write
    char text[48];
    sched::formatProgram(r.host.progs[1], text, sizeof(text));
    TEST_ASSERT_EQUAL_STRING("3 07:45 2.500 2A 60", text);
    sched::Program back;
    TEST_ASSERT_NULL(sched::parseProgram(text, settings::ZONES, back));
    const sched::Program& p = r.host.progs[1];
    TEST_ASSERT_TRUE(back.enabled == p.enabled && back.zone == p.zone && back.days == p.days && back.startMin == p.startMin &&
                     back.ml == p.ml && back.seconds == p.seconds && back.skipAbovePct == p.skipAbovePct);
}

static void test_program_edit_limits_cancel_and_store_failure() {
    Rig r;
    r.host.progs[0] = prog(0, 23 * 60 + 55, 20000);
    r.host.cfg.zone[1].maxRunMl = 5000;
    r.menu(6);
    r.ui.click();
    r.ui.turn(2);
    r.ui.click();
    r.ui.turn(1);  // start wraps past midnight
    TEST_ASSERT_TRUE(r.has("Start     <00:00>"));
    r.ui.turn(-2);
    TEST_ASSERT_TRUE(r.has("Start     <23:50>"));
    r.ui.click();
    r.ui.turn(1);
    r.ui.click();
    r.ui.turn(100, 5);
    TEST_ASSERT_TRUE(r.has("Litres    <30.0>"));  // zone 1 cap
    r.ui.turn(-100, 5);
    TEST_ASSERT_TRUE(r.has("Litres    <0.5>"));
    r.ui.turn(39, 1);
    r.ui.click();
    r.ui.turn(-2);  // back to the zone: zone 2 allows only 5 L
    r.ui.click();
    r.ui.turn(1);
    r.ui.click();
    TEST_ASSERT_TRUE(r.has("Litres    5.0"));
    // long press outside a field leaves without saving
    r.ui.longPress();
    TEST_ASSERT_EQUAL((int)Screen::Programs, (int)r.ui.screen());
    TEST_ASSERT_EQUAL(0, r.host.progSaves);
    TEST_ASSERT_EQUAL(20000, r.host.progs[0].ml);
    TEST_ASSERT_EQUAL(0, r.host.progs[0].zone);
    // switching a program off is a save like any other; a failed store says so
    r.host.storeOk = false;
    r.ui.click();
    r.ui.click();  // off
    r.ui.turn(100);
    r.ui.turn(-1);  // Save (Cancel is last)
    r.ui.click();
    TEST_ASSERT_EQUAL(1, r.host.progSaves);
    TEST_ASSERT_EQUAL(0, r.host.progs[0].enabled);
    TEST_ASSERT_EQUAL(20000, r.host.progs[0].ml);  // kept for switching it on again
    TEST_ASSERT_EQUAL_STRING("NOT STORED", r.row(5));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_home_shows_clock_zones_and_alerts);
    RUN_TEST(test_no_row_is_ever_longer_than_the_display);
    RUN_TEST(test_long_press_on_home_stops_everything);
    RUN_TEST(test_menu_scrolls_and_selection_is_marked);
    RUN_TEST(test_manual_run_by_volume);
    RUN_TEST(test_manual_run_by_time_respects_the_zone_limit);
    RUN_TEST(test_refused_run_says_why_and_stays);
    RUN_TEST(test_schedules_toggle_rain_skip_and_clear);
    RUN_TEST(test_zone_and_info_pages);
    RUN_TEST(test_service_wifi_from_the_menu);
    RUN_TEST(test_setting_is_edited_checked_and_stored);
    RUN_TEST(test_inconsistent_setting_is_refused);
    RUN_TEST(test_idle_returns_home_and_backlight_times_out);
    RUN_TEST(test_programs_list_shows_all_twelve);
    RUN_TEST(test_new_program_is_edited_and_saved);
    RUN_TEST(test_program_edit_limits_cancel_and_store_failure);
    return UNITY_END();
}
