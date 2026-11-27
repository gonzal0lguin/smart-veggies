#include "ui.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace ui {

static const char* const MENU[] = {"Manual run", "Stop all", "Schedules", "Rain skip", "Clear faults",
                                   "Zones",      "Programs", "Settings",  "Diagnostics", "Service WiFi", "Back"};
enum MenuItem { M_RUN, M_STOP, M_AUTO, M_RAIN, M_CLEAR, M_ZONES, M_PROGRAMS, M_SETTINGS, M_DIAG, M_WIFI, M_BACK, M_COUNT };
enum RunField { F_ZONE, F_BY, F_AMOUNT, F_START, F_BACK, F_COUNT };
enum ProgField { P_ON, P_ZONE, P_START, P_LITRES, P_DAYS, P_SKIP, P_SAVE, P_CANCEL, P_COUNT };

// Weekday choices offered by the knob (bit 0 = Sunday): the common patterns,
// then each single day. A program set elsewhere to another mix keeps it
// until the field is turned.
static const uint8_t DAY_CHOICES[] = {sched::EVERY_DAY, 0x2A /* M W F */, 0x54 /* T T S */, 0x55 /* S T T S */,
                                      0x3E /* Mon-Fri */, 0x41 /* weekend */, 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40};
constexpr int DAY_CHOICE_COUNT = (int)(sizeof(DAY_CHOICES) / sizeof(DAY_CHOICES[0]));

static void dayLetters(uint8_t days, char* out) {  // "SMTWTFS", '-' = not that day
    static const char L[] = "SMTWTFS";
    for (int d = 0; d < 7; d++) out[d] = days & (1u << d) ? L[d] : '-';
    out[7] = 0;
}

static void litresText(uint32_t ml, char* out, size_t cap) {
    if (ml % 100) snprintf(out, cap, "%u.%03u", (unsigned)(ml / 1000), (unsigned)(ml % 1000));
    else snprintf(out, cap, "%u.%u", (unsigned)(ml / 1000), (unsigned)(ml / 100 % 10));
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

const char* rejectText(irr::Reject r) {
    switch (r) {
        case irr::Reject::Ok: return "ok";
        case irr::Reject::BadZone: return "no such zone";
        case irr::Reject::Disabled: return "zone is disabled";
        case irr::Reject::Locked: return "zone has a fault";
        case irr::Reject::QueueFull: return "queue is full";
        case irr::Reject::Invalid: return "invalid amount";
        case irr::Reject::DailyLimit: return "daily limit reached";
        case irr::Reject::LockedOut: return "switch is OFF";
        case irr::Reject::Leak: return "leak alarm";
    }
    return "refused";
}

static const char* stateWord(const ZoneView& z) {
    if (z.sw == SW_OFF) return "OFF";
    if (z.sw == SW_HAND) return "HAND";
    if (z.fault) return "FLT!";
    switch (z.state) {
        case irr::State::Idle: return "idle";
        case irr::State::Queued: return "wait";
        case irr::State::Priming: return "prim";
        case irr::State::Dosing: return "DOSE";
        case irr::State::Settling: return "setl";
    }
    return "?";
}

// ------------------------------------------------------------------ helpers
void Ui::put(uint8_t row, const char* fmt, ...) {
    if (row >= ROWS) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(frame_.text[row], COLS + 1, fmt, ap);
    va_end(ap);
}

void Ui::toast(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(toast_, sizeof(toast_), fmt, ap);
    va_end(ap);
    toastUntil_ = now_ + TOAST_MS;
}

void Ui::input() {
    lastInput_ = now_;
    started_ = true;
}

void Ui::go(Screen s) {
    screen_ = s;
    cursor_ = 0;
    editing_ = false;
}

void Ui::back() {
    editing_ = false;
    switch (screen_) {
        case Screen::Home: break;
        case Screen::Menu: screen_ = Screen::Home; break;
        case Screen::SettingEdit:
            screen_ = Screen::Settings;
            cursor_ = (int)editKey_;
            break;
        case Screen::ProgramEdit:
            screen_ = Screen::Programs;
            cursor_ = progIndex_;
            break;
        default: screen_ = Screen::Menu; break;
    }
}

void Ui::tick(uint32_t nowMs) {
    now_ = nowMs;
    if (!started_) {
        started_ = true;
        lastInput_ = nowMs;
    }
    if (screen_ != Screen::Home && now_ - lastInput_ >= IDLE_HOME_MS) {
        editing_ = false;
        screen_ = Screen::Home;
    }
}

int Ui::listCount() const {
    if (screen_ == Screen::Menu) return M_COUNT;
    if (screen_ == Screen::Settings) return (int)settings::keyCount();
    if (screen_ == Screen::ManualRun) return F_COUNT;
    if (screen_ == Screen::Programs) return sched::MAX_PROGRAMS;
    if (screen_ == Screen::ProgramEdit) return P_COUNT;
    return 0;
}

// Litres are edited in tenths, minutes in whole minutes; both capped by the zone's own limits.
void Ui::amountLimits(int32_t& lo, int32_t& hi, int32_t& step) const {
    const settings::Zone& z = host_.settings().zone[runZone_];
    if (runByTime_) {
        lo = 1, step = 1;
        hi = z.maxRunS / 60 < 1 ? 1 : z.maxRunS / 60;
    } else {
        lo = 5, step = 5;
        hi = z.maxRunMl / 100 < 5 ? 5 : z.maxRunMl / 100;
    }
}

void Ui::start() {
    irr::Reject r = runByTime_ ? host_.runTime((uint8_t)runZone_, (uint16_t)(runMinutes_ * 60))
                               : host_.runVolume((uint8_t)runZone_, (uint32_t)runLitresX10_ * 100);
    if (r == irr::Reject::Ok) {
        toast("zone %d started", runZone_ + 1);
        screen_ = Screen::Home;
    } else {
        toast("%s", rejectText(r));
    }
}

// Turning while a program field is being edited. Litres are in tenths, capped by the zone's own limit.
void Ui::turnProgram(int detents, int accel) {
    sched::Program& p = prog_;
    switch (cursor_) {
        case P_ZONE: p.zone = (uint8_t)clampi(p.zone + detents, 0, settings::ZONES - 1); break;
        case P_START: {
            int m = ((int)p.startMin + detents * 5 * accel) % 1440;
            p.startMin = (uint16_t)(m < 0 ? m + 1440 : m);
            break;
        }
        case P_LITRES: {
            int32_t hi = host_.settings().zone[p.zone].maxRunMl / 100;
            if (hi < 5) hi = 5;
            p.ml = (uint32_t)clampi((int)(p.ml / 100) + detents * 5 * accel, 5, hi) * 100;
            break;
        }
        case P_DAYS: {
            int i = 0;
            while (i < DAY_CHOICE_COUNT && DAY_CHOICES[i] != p.days) i++;
            if (i == DAY_CHOICE_COUNT) i = detents > 0 ? -1 : 0;  // a mix not in the list
            i = ((i + detents) % DAY_CHOICE_COUNT + DAY_CHOICE_COUNT) % DAY_CHOICE_COUNT;
            p.days = DAY_CHOICES[i];
            break;
        }
        case P_SKIP: p.skipAbovePct = (uint8_t)clampi(p.skipAbovePct + detents * 5, 0, 100); break;
    }
}

// -------------------------------------------------------------------- input
void Ui::turn(int detents, int accel) {
    input();
    if (!detents) return;
    if (accel < 1) accel = 1;
    switch (screen_) {
        case Screen::Home: break;
        case Screen::Menu:
            menuCursor_ = clampi(menuCursor_ + detents, 0, M_COUNT - 1);
            break;
        case Screen::ManualRun:
            if (!editing_) {
                cursor_ = clampi(cursor_ + detents, 0, F_COUNT - 1);
            } else if (cursor_ == F_ZONE) {
                runZone_ = clampi(runZone_ + detents, 0, settings::ZONES - 1);
            } else if (cursor_ == F_BY) {
                runByTime_ = detents > 0;
            } else if (cursor_ == F_AMOUNT) {
                int32_t lo, hi, step;
                amountLimits(lo, hi, step);
                int32_t& v = runByTime_ ? runMinutes_ : runLitresX10_;
                v = clampi(v + detents * step * accel, lo, hi);
            }
            break;
        case Screen::RainSkip: rainHours_ = clampi(rainHours_ + detents * 6, 0, 168); break;
        case Screen::Zones: cursor_ = clampi(cursor_ + detents, 0, settings::ZONES - 1); break;
        case Screen::Programs: cursor_ = clampi(cursor_ + detents, 0, sched::MAX_PROGRAMS - 1); break;
        case Screen::ProgramEdit:
            if (editing_) turnProgram(detents, accel);
            else cursor_ = clampi(cursor_ + detents, 0, P_COUNT - 1);
            break;
        case Screen::Diagnostics: {
            int lines = host_.infoLines(Info::Diagnostics);
            int max = lines > ROWS - 1 ? lines - (ROWS - 1) : 0;
            cursor_ = clampi(cursor_ + detents, 0, max);
            break;
        }
        case Screen::Settings: cursor_ = clampi(cursor_ + detents * accel, 0, (int)settings::keyCount() - 1); break;
        case Screen::SettingEdit: {
            int32_t lo, hi;
            settings::range(editKey_, lo, hi);
            int64_t span = (int64_t)hi - lo;
            int32_t step = span <= 200 ? 1 : span <= 5000 ? 10 : span <= 100000 ? 100 : 1000;
            if (accel == 1 && step > 1) step /= 10;  // slow turns give the fine step
            int64_t v = (int64_t)editValue_ + (int64_t)detents * step * accel;
            editValue_ = (int32_t)(v < lo ? lo : v > hi ? hi : v);
            break;
        }
    }
}

void Ui::click() {
    input();
    switch (screen_) {
        case Screen::Home:
            screen_ = Screen::Menu;
            menuCursor_ = 0;
            break;
        case Screen::Menu:
            switch (menuCursor_) {
                case M_RUN: {
                    go(Screen::ManualRun);
                    int32_t lo, hi, step;
                    amountLimits(lo, hi, step);
                    int32_t& v = runByTime_ ? runMinutes_ : runLitresX10_;
                    v = clampi(v, lo, hi);
                    break;
                }
                case M_STOP:
                    host_.stopAll();
                    toast("all valves closed");
                    screen_ = Screen::Home;
                    break;
                case M_AUTO: {
                    Status s;
                    host_.status(s);
                    host_.setAuto(!s.autoMode);
                    break;
                }
                case M_RAIN: go(Screen::RainSkip); break;
                case M_CLEAR:
                    host_.clearFaults();
                    toast("faults cleared");
                    break;
                case M_ZONES: go(Screen::Zones); break;
                case M_PROGRAMS: go(Screen::Programs); break;
                case M_SETTINGS: go(Screen::Settings); break;
                case M_DIAG: go(Screen::Diagnostics); break;
                case M_WIFI:
                    if (!host_.serviceWifi() && !host_.setServiceWifi(true)) toast("WiFi did not start");
                    else go(Screen::Wifi);
                    break;
                default: back(); break;
            }
            break;
        case Screen::Wifi:
            if (host_.serviceWifi()) {
                host_.setServiceWifi(false);
                toast("WiFi off");
            }
            back();
            break;
        case Screen::ManualRun:
            if (cursor_ == F_START) start();
            else if (cursor_ == F_BACK) back();
            else {
                editing_ = !editing_;
                if (!editing_) {  // zone or mode changed: keep the amount inside the new limits
                    int32_t lo, hi, step;
                    amountLimits(lo, hi, step);
                    int32_t& v = runByTime_ ? runMinutes_ : runLitresX10_;
                    v = clampi(v, lo, hi);
                }
            }
            break;
        case Screen::RainSkip:
            host_.setRainSkip((uint16_t)rainHours_);
            if (rainHours_) toast("no schedules for %ld h", (long)rainHours_);
            else toast("rain skip cancelled");
            screen_ = Screen::Home;
            break;
        case Screen::Programs:
            progIndex_ = (uint8_t)cursor_;
            prog_ = host_.program(progIndex_);
            if (!prog_.ml && !prog_.seconds) {  // never set: start from something sensible
                prog_.ml = 2000;
                prog_.startMin = 6 * 60;
                prog_.days = sched::EVERY_DAY;
            }
            if (!prog_.days) prog_.days = sched::EVERY_DAY;
            if (prog_.zone >= settings::ZONES) prog_.zone = 0;
            go(Screen::ProgramEdit);
            break;
        case Screen::ProgramEdit:
            if (cursor_ == P_ON) {
                prog_.enabled = !prog_.enabled;
            } else if (cursor_ == P_SAVE) {
                host_.program(progIndex_) = prog_;
                toast(host_.programsChanged() ? "program %u saved" : "NOT STORED", progIndex_ + 1u);
                back();
            } else if (cursor_ == P_CANCEL) {
                back();
            } else {
                editing_ = !editing_;
                if (!editing_ && cursor_ == P_ZONE && prog_.ml) {  // keep litres inside the new zone's limit
                    cursor_ = P_LITRES;
                    turnProgram(0, 1);
                    cursor_ = P_ZONE;
                }
            }
            break;
        case Screen::Settings:
            editKey_ = (size_t)cursor_;
            editValue_ = settings::value(host_.settings(), editKey_);
            screen_ = Screen::SettingEdit;
            break;
        case Screen::SettingEdit: {
            char name[32];
            settings::keyName(editKey_, name, sizeof(name));
            settings::Result r = settings::set(host_.settings(), name, editValue_);
            if (r != settings::Result::Ok) {
                toast("%s", r == settings::Result::Inconsistent ? "clashes with others" : settings::resultText(r));
            } else {
                toast(host_.settingsChanged() ? "saved" : "NOT STORED");
                back();
            }
            break;
        }
        default: back(); break;
    }
}

void Ui::longPress() {
    input();
    if (screen_ == Screen::Home) {
        host_.stopAll();
        toast("all valves closed");
    } else if ((screen_ == Screen::ManualRun || screen_ == Screen::ProgramEdit) && editing_) {
        editing_ = false;
    } else {
        back();
    }
}

// ------------------------------------------------------------------- render
void Ui::programField(int f, char* out, size_t cap) {
    const sched::Program& p = prog_;
    const bool ed = editing_ && f == cursor_;
    const char* a = ed ? "<" : "";
    const char* b = ed ? ">" : "";
    char v[12];
    switch (f) {
        case P_ON: snprintf(out, cap, "Program   %s", p.enabled ? "ON" : "off"); break;
        case P_ZONE: snprintf(out, cap, "Zone      %s%u%s", a, p.zone + 1u, b); break;
        case P_START: snprintf(out, cap, "Start     %s%02u:%02u%s", a, p.startMin / 60u, p.startMin % 60u, b); break;
        case P_LITRES:
            litresText(p.ml, v, sizeof(v));
            snprintf(out, cap, "Litres    %s%s%s", a, v, b);
            break;
        case P_DAYS:
            dayLetters(p.days, v);
            snprintf(out, cap, "Days      %s%s%s", a, v, b);
            break;
        case P_SKIP:
            if (p.skipAbovePct) snprintf(v, sizeof(v), "%u%%", p.skipAbovePct);
            else snprintf(v, sizeof(v), "never");
            snprintf(out, cap, "Skip if>= %s%s%s", a, v, b);
            break;
        case P_SAVE: snprintf(out, cap, "Save"); break;
        case P_CANCEL: snprintf(out, cap, "Cancel"); break;
    }
}

void Ui::listItem(int i, char* out, size_t cap) {
    if (screen_ == Screen::Menu) {
        if (i == M_AUTO) {
            Status s;
            host_.status(s);
            snprintf(out, cap, "Schedules: %s", s.autoMode ? "on" : "OFF");
        } else {
            snprintf(out, cap, "%s", MENU[i]);
        }
    } else if (screen_ == Screen::Settings) {
        char name[32], val[14];
        settings::keyName((size_t)i, name, sizeof(name));
        int vl = snprintf(val, sizeof(val), "%ld", (long)settings::value(host_.settings(), (size_t)i));
        int room = COLS - 1 - vl;  // name is cut rather than the value
        snprintf(out, cap, "%-*.*s %s", room, room, name, val);
    } else if (screen_ == Screen::Programs) {
        const sched::Program& p = host_.program((uint8_t)i);
        char amount[12];
        if (p.ml) litresText(p.ml, amount, sizeof(amount)), strcat(amount, "L");
        else snprintf(amount, sizeof(amount), "%us", p.seconds);
        if (!p.enabled) snprintf(out, cap, "%2d off", i + 1);
        else snprintf(out, cap, "%2d z%u %02u:%02u %s%s", i + 1, p.zone + 1u, p.startMin / 60u, p.startMin % 60u, amount,
                      p.days == sched::EVERY_DAY ? "" : " *");  // * = not every day
    } else if (screen_ == Screen::ProgramEdit) {
        programField(i, out, cap);
    }
}

void Ui::list(const char* title, int count, int cursor) {
    put(0, "%s", title);
    int top = clampi(cursor - 2, 0, count > ROWS - 1 ? count - (ROWS - 1) : 0);
    for (int r = 1; r < ROWS; r++) {
        int i = top + r - 1;
        if (i >= count) break;
        char item[40];
        listItem(i, item, sizeof(item));
        put((uint8_t)r, "%s", item);
        if (i == cursor) frame_.invert |= (uint8_t)(1u << r);
    }
}

void Ui::renderHome() {
    Status s;
    host_.status(s);
    char clock[6] = "--:--";
    if (s.clockValid) snprintf(clock, sizeof(clock), "%02u:%02u", s.hour % 24u, s.minute % 60u);
    put(0, "%s  %-6s %s", clock, s.autoMode ? "auto" : "MANUAL", s.linkOk ? "link ok" : "NO LINK");

    uint32_t today = 0;
    bool anyFault = false, anyHand = false;
    for (uint8_t z = 0; z < settings::ZONES; z += 2) {
        char cell[2][24];
        for (uint8_t k = 0; k < 2; k++) {
            ZoneView v;
            host_.zone((uint8_t)(z + k), v);
            today += v.todayMl;
            anyFault |= v.fault != 0;
            anyHand |= v.sw == SW_HAND;
            char soil[12] = " --";
            if (v.soilPct >= 0) snprintf(soil, sizeof(soil), "%2d%%", v.soilPct > 99 ? 99 : v.soilPct);
            snprintf(cell[k], sizeof(cell[k]), "%u %-4s %s", (unsigned)(z + k + 1), stateWord(v), soil);
        }
        put((uint8_t)(1 + z / 2), "%-10s %s", cell[0], cell[1]);
    }

    if (s.activeZone != irr::NONE) put(4, "zone %u: %.1f L so far", s.activeZone + 1u, s.runMl / 1000.0);
    else put(4, "today %.1f L", today / 1000.0);

    if (s.leak) put(5, "LEAK: water flowing!");
    else if (s.ioFault) put(5, "I/O CHIP FAULT");
    else if (anyFault) put(5, "FAULT: see Zones");
    else if (anyHand) put(5, "valve switch in HAND");
    else if (s.rainSkip && s.rainSkipH) put(5, "rain skip %u h left", s.rainSkipH);
    else if (s.rainSkip) put(5, "rain skip active");
    else if (s.supplyMv) put(5, "supply %.1f V", s.supplyMv / 1000.0);
}

void Ui::renderManual() {
    put(0, "Manual run");
    for (int f = 0; f < F_COUNT; f++) {
        const bool ed = editing_ && f == cursor_;
        const char* a = ed ? "<" : "";
        const char* b = ed ? ">" : "";
        switch (f) {
            case F_ZONE: put(1, "Zone     %s%d%s", a, runZone_ + 1, b); break;
            case F_BY: put(2, "By       %s%s%s", a, runByTime_ ? "minutes" : "litres", b); break;
            case F_AMOUNT:
                if (runByTime_) put(3, "Amount   %s%ld min%s", a, (long)runMinutes_, b);
                else put(3, "Amount   %s%ld.%ld L%s", a, (long)(runLitresX10_ / 10), (long)(runLitresX10_ % 10), b);
                break;
            case F_START: put(4, "START"); break;
            case F_BACK: put(5, "Back"); break;
        }
    }
    frame_.invert |= (uint8_t)(1u << (cursor_ + 1));
}

void Ui::renderZone() {
    ZoneView v;
    host_.zone((uint8_t)cursor_, v);
    static const char* const st[] = {"idle", "queued", "priming", "dosing", "settling"};
    static const char* const sw[] = {"auto", "HAND", "OFF"};
    put(0, "Zone %d of %d", cursor_ + 1, (int)settings::ZONES);
    put(1, "state  %s", (uint8_t)v.state < 5 ? st[(uint8_t)v.state] : "?");
    put(2, "valve  %s  sw %s", v.open ? "OPEN" : "shut", v.sw < 3 ? sw[v.sw] : "?");
    if (v.soilPct >= 0) put(3, "soil   %d %%", v.soilPct);
    else put(3, "soil   no sensor");
    put(4, "today  %.1f L", v.todayMl / 1000.0);
    if (v.fault & irr::FAULT_BURST) put(5, "FAULT: flow too high");
    else if (v.fault & irr::FAULT_NO_FLOW) put(5, "FAULT: no flow");
    else if (v.fault) put(5, "FAULT 0x%02X", v.fault);
    else put(5, "turn=zone click=back");
}

void Ui::renderInfo(Info page, const char* title) {
    put(0, "%s", title);
    int lines = host_.infoLines(page);
    if (!lines) put(2, "(nothing)");
    for (int r = 1; r < ROWS; r++) {
        int i = cursor_ + r - 1;
        if (i >= lines) break;
        char line[48];
        line[0] = 0;
        host_.infoLine(page, (uint8_t)i, line, sizeof(line));
        put((uint8_t)r, "%s", line);
    }
}

void Ui::renderWifi() {
    if (!host_.serviceWifi()) {
        put(0, "Service WiFi  off");
        put(2, "switched itself off");
        put(5, "click = back");
        return;
    }
    char ssid[COLS + 1] = "", pass[COLS + 1] = "";
    host_.serviceWifiInfo(ssid, sizeof(ssid), pass, sizeof(pass));
    put(0, "Service WiFi  ON");
    put(1, "net  %s", ssid);
    put(2, "pass %s", pass);
    put(3, "http://192.168.4.1");
    put(5, "click = switch off");
}

void Ui::renderSettingEdit() {
    char name[32];
    int32_t lo, hi;
    settings::keyName(editKey_, name, sizeof(name));
    settings::range(editKey_, lo, hi);
    put(0, "%s", name);
    put(2, "value  <%ld>", (long)editValue_);
    put(3, "was    %ld", (long)settings::value(host_.settings(), editKey_));
    put(4, "range  %ld..%ld", (long)lo, (long)hi);
    put(5, "click=save hold=back");
}

const Frame& Ui::render() {
    memset(&frame_, 0, sizeof(frame_));
    switch (screen_) {
        case Screen::Home: renderHome(); break;
        case Screen::Menu: list("Menu", M_COUNT, menuCursor_); break;
        case Screen::ManualRun: renderManual(); break;
        case Screen::RainSkip:
            put(0, "Rain skip");
            put(2, "no schedules for");
            put(3, "  <%ld> hours", (long)rainHours_);
            if (!rainHours_) put(4, "  (0 = cancel skip)");
            put(5, "click=set hold=back");
            break;
        case Screen::Zones: renderZone(); break;
        case Screen::Programs: list("Programs", sched::MAX_PROGRAMS, cursor_); break;
        case Screen::ProgramEdit: {
            char t[COLS + 1];
            snprintf(t, sizeof(t), "Program %u", progIndex_ + 1u);
            list(t, P_COUNT, cursor_);
            break;
        }
        case Screen::Diagnostics: renderInfo(Info::Diagnostics, "Diagnostics"); break;
        case Screen::Wifi: renderWifi(); break;
        case Screen::Settings: list("Settings", (int)settings::keyCount(), cursor_); break;
        case Screen::SettingEdit: renderSettingEdit(); break;
    }
    if (toast_[0] && (int32_t)(toastUntil_ - now_) > 0) {
        put(ROWS - 1, "%s", toast_);
        frame_.invert &= (uint8_t)~(1u << (ROWS - 1));
    } else {
        toast_[0] = 0;
    }
    return frame_;
}

}  // namespace ui
