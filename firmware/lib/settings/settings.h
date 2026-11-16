#pragma once
// Runtime settings of the field node: zone limits, soil sensor placement,
// reporting periods, irrigation timing and the timezone rule.
//
// Every setting is an integer with a dotted key ("z3.max_run_s"), a hard range
// compiled into the firmware and a default. That one table serves the serial
// console, the JSON kept in NVS and, later, the web UI and remote CONFIG
// messages. A change is only accepted if the whole set stays consistent, so a
// typo can never leave a zone without a working safety limit.
//
// Pure logic, no Arduino dependencies: unit-tested on the host (test/test_settings).
// Storing the JSON text is the caller's job (the node uses NVS).
#include <stddef.h>
#include <stdint.h>

#include "irrigation.h"
#include "timeconv.h"
#include "valve_current.h"

namespace settings {

constexpr uint8_t ZONES = 6;
constexpr uint8_t SOIL_CHANNELS = 12;

struct Zone {
    int32_t enabled = 1;
    int32_t maxRunS = 1800;        // hard cap per run
    int32_t maxRunMl = 30000;      // hard cap per run
    int32_t maxDailyMl = 120000;   // hard cap per day
    int32_t nominalMlMin = 1000;   // expected drip flow; re-measure in Phase 1
    int32_t minMlMin = 100;        // less than this while watering = no-flow fault
    int32_t maxMlMin = 6000;       // more than this = burst fault
};

struct Settings {
    Zone zone[ZONES];
    int32_t soilZone[SOIL_CHANNELS];  // zone (1..ZONES) each moisture channel sits in, 0 = not used
    int32_t telemetryS = 60;
    int32_t statusS = 300;
    int32_t primeS = 30;        // flow must reach primeMl within this
    int32_t primeMl = 50;
    int32_t stallS = 30;        // low flow for this long while dosing = no-flow fault
    int32_t settleS = 10;       // pause after a valve closes
    int32_t leakMl = 500;       // this much flow with the valves closed ...
    int32_t leakWindowS = 600;  // ... within this window = leak alarm
    int32_t handAlarmMin = 30;  // repeat an alarm while a valve switch is left in HAND, 0 = never
    // Supply current step expected per open valve (INA219). 0 = that side is not checked.
    int32_t valveMinMa = 100;   // less = broken wire or dead coil (event only)
    int32_t valveMaxMa = 1500;  // more = short: the run is stopped
    // Timezone. With dstMin = 0 the node uses the offset the gateway (or the
    // console) last gave it. With dstMin > 0 it computes local time itself from
    // tzStdMin and the rule below, so the change happens without a gateway.
    int32_t tzStdMin = 0;       // standard time = UTC + this
    int32_t dstMin = 0;         // minutes added during daylight saving, 0 = no rule
    int32_t dstStartMonth = 3, dstStartWeek = 5, dstStartWday = 0, dstStartHour = 2;  // EU: last Sunday of March
    int32_t dstEndMonth = 10, dstEndWeek = 5, dstEndWday = 0, dstEndHour = 3;         // last Sunday of October

    Settings();
};

enum class Result : uint8_t { Ok = 0, UnknownKey, OutOfRange, Inconsistent, Syntax, NoRoom };
const char* resultText(Result r);

// ---- the key table
size_t keyCount();
// Name of key i ("telemetry_s", "z1.max_run_s", "s12.zone"); false if i is out of range.
bool keyName(size_t i, char* out, size_t cap);
int32_t value(const Settings& s, size_t i);
void range(size_t i, int32_t& lo, int32_t& hi);

Result get(const Settings& s, const char* key, int32_t& v);
// Range- and consistency-checked. On any error `s` is left untouched.
Result set(Settings& s, const char* key, int32_t v);
// nullptr if the set is consistent, otherwise what is wrong.
const char* check(const Settings& s);

// ---- JSON: one flat object, {"telemetry_s":60,"z1.max_run_s":900}
// Writes every key, or only those that differ from the defaults (what the node
// stores, so untouched settings follow the defaults of newer firmware).
// Returns the length, 0 if `cap` is too small.
size_t toJson(const Settings& s, char* out, size_t cap, bool onlyChanged = false);

struct ImportReport {
    uint16_t applied = 0;
    uint16_t unknown = 0;     // keys this firmware does not know: skipped
    uint16_t outOfRange = 0;  // values outside the hard range: skipped, the old value stays
};
// Applies the keys present. Syntax errors and an inconsistent result leave `s` untouched.
Result fromJson(Settings& s, const char* json, ImportReport* report = nullptr);

// ---- into the modules
// Copies limits and timing; the wiring (zone count, flow sensors, master valve) is not touched.
void applyTo(const Settings& s, irr::Config& cfg);
timeconv::TimeZone timeZone(const Settings& s);
void applyTo(const Settings& s, power::CurrentConfig& cfg);

}  // namespace settings
