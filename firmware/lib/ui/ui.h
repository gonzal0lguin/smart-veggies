#pragma once
// On-site user interface: what the knob does and what the display shows.
//
//   Home (clock, zones, active run, alerts)
//     click -> main menu            long press -> STOP ALL
//   Menus: turn to scroll, click to select or edit, long press = back/cancel.
//   Programs: list of all 12; click one to edit on/off, zone, start, litres,
//   weekdays and the soil skip level; nothing is stored until Save.
//   A minute without input returns to Home.
//
// Pure logic, no Arduino dependencies: the screen is a grid of 6 x 21
// characters (a 6x10 font on the 128x64 LCD), filled by render(). The node
// draws that grid on the ST7920 (lib/display) and can also print it on the
// serial console, so the whole UI can be driven without a display. Everything
// the UI reads or does goes through Host. Host-tested (test/test_ui).
#include <stddef.h>
#include <stdint.h>

#include "irrigation.h"
#include "scheduler.h"
#include "settings.h"

namespace ui {

constexpr uint8_t ROWS = 6;
constexpr uint8_t COLS = 21;
constexpr uint32_t IDLE_HOME_MS = 60000;    // back to Home after this long without input
constexpr uint32_t BACKLIGHT_MS = 120000;   // display lit this long after the last input
constexpr uint32_t TOAST_MS = 3000;

struct Frame {
    char text[ROWS][COLS + 1];
    uint8_t invert;  // bit r = row r is drawn inverted (the selected line)
};

enum Switch : uint8_t { SW_AUTO = 0, SW_HAND = 1, SW_OFF = 2 };

struct ZoneView {
    irr::State state = irr::State::Idle;
    bool open = false;
    uint8_t fault = 0;        // irr::Fault bits
    uint8_t sw = SW_AUTO;     // HAND-OFF-AUTO switch
    int16_t soilPct = -1;     // -1 = no sensor
    uint32_t todayMl = 0;
};

struct Status {
    bool clockValid = false;
    uint8_t hour = 0, minute = 0;
    bool autoMode = true;
    bool linkOk = false;
    bool leak = false;
    bool ioFault = false;
    bool rainSkip = false;
    uint16_t rainSkipH = 0;   // hours left, 0 = not known yet (no clock)
    uint8_t activeZone = irr::NONE;
    uint32_t runMl = 0;
    uint16_t supplyMv = 0;    // 0 = not measured
};

enum class Info : uint8_t { Diagnostics };

struct Host {
    virtual ~Host() {}
    virtual void status(Status& out) = 0;
    virtual void zone(uint8_t z, ZoneView& out) = 0;
    virtual irr::Reject runVolume(uint8_t zone, uint32_t ml) = 0;
    virtual irr::Reject runTime(uint8_t zone, uint16_t seconds) = 0;
    virtual void stopAll() = 0;
    virtual void clearFaults() = 0;
    virtual void setAuto(bool on) = 0;
    virtual void setRainSkip(uint16_t hours) = 0;  // 0 = cancel
    virtual settings::Settings& settings() = 0;
    virtual bool settingsChanged() = 0;  // apply and store; false = could not be stored
    // Watering programs, i < sched::MAX_PROGRAMS. The UI edits a copy and
    // writes it back only on Save, then calls programsChanged().
    virtual sched::Program& program(uint8_t i) = 0;
    virtual bool programsChanged() = 0;  // store; false = could not be stored
    virtual uint8_t infoLines(Info page) = 0;
    virtual void infoLine(Info page, uint8_t i, char* out, size_t cap) = 0;
    // Service WiFi (phone access for logs, settings and firmware upload).
    virtual bool serviceWifi() = 0;
    virtual bool setServiceWifi(bool on) = 0;  // false = could not be started
    // Network name and password, shown while it is on.
    virtual void serviceWifiInfo(char* ssid, size_t ssidCap, char* pass, size_t passCap) = 0;
};

enum class Screen : uint8_t { Home, Menu, ManualRun, RainSkip, Zones, Programs, ProgramEdit, Diagnostics, Settings, SettingEdit, Wifi };

class Ui {
   public:
    explicit Ui(Host& host) : host_(host) {}

    void tick(uint32_t nowMs);
    // accel: 1 normally, more when the knob is spun fast (bigger steps while editing).
    void turn(int detents, int accel = 1);
    void click();
    void longPress();

    const Frame& render();
    Screen screen() const { return screen_; }
    bool backlight() const { return !started_ || now_ - lastInput_ < BACKLIGHT_MS; }

   private:
    void go(Screen s);
    void back();
    void input();
    void toast(const char* fmt, ...);
    void put(uint8_t row, const char* fmt, ...);
    void list(const char* title, int count, int cursor);
    void listItem(int index, char* out, size_t cap);
    int listCount() const;
    void amountLimits(int32_t& lo, int32_t& hi, int32_t& step) const;
    void start();

    void renderHome();
    void renderManual();
    void renderZone();
    void renderInfo(Info page, const char* title);
    void renderSettingEdit();
    void renderWifi();
    void turnProgram(int detents, int accel);
    void programField(int field, char* out, size_t cap);

    Host& host_;
    Frame frame_ = {};
    Screen screen_ = Screen::Home;
    uint32_t now_ = 0, lastInput_ = 0, toastUntil_ = 0;
    bool started_ = false;
    char toast_[COLS + 1] = "";

    int menuCursor_ = 0;
    int cursor_ = 0;         // list position / scroll offset / zone on the current screen
    bool editing_ = false;
    // manual run
    int runZone_ = 0;
    bool runByTime_ = false;
    int32_t runLitresX10_ = 20, runMinutes_ = 5;
    // rain skip, setting being edited
    int32_t rainHours_ = 24;
    size_t editKey_ = 0;
    int32_t editValue_ = 0;
    // program being edited (a copy, written back on Save)
    uint8_t progIndex_ = 0;
    sched::Program prog_;
};

const char* rejectText(irr::Reject r);

}  // namespace ui
