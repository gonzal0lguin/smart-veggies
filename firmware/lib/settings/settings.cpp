#include "settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace settings {

Settings::Settings() {
    for (uint8_t ch = 0; ch < SOIL_CHANNELS; ch++) soilZone[ch] = ch / 2 < ZONES ? ch / 2 + 1 : 0;
}

// --------------------------------------------------------------- key table
struct Def {
    const char* name;
    int32_t lo, hi;
};

// Order must match the int32_t members of Settings after soilZone[] / of Zone.
static const Def GLOBALS[] = {
    {"telemetry_s", 10, 3600},
    {"status_s", 30, 3600},
    {"prime_s", 5, 300},
    {"prime_ml", 1, 5000},
    {"stall_s", 5, 600},
    {"settle_s", 1, 120},
    {"leak_ml", 50, 100000},
    {"leak_window_s", 30, 86400},
    {"hand_alarm_min", 0, 1440},
    {"valve_min_ma", 0, 5000},
    {"valve_max_ma", 0, 10000},
    {"tz.std_min", -720, 840},
    {"dst.minutes", 0, 120},
    {"dst.start_month", 1, 12},
    {"dst.start_week", 1, 5},
    {"dst.start_wday", 0, 6},
    {"dst.start_hour", 0, 24},
    {"dst.end_month", 1, 12},
    {"dst.end_week", 1, 5},
    {"dst.end_wday", 0, 6},
    {"dst.end_hour", 0, 24},
};
static const Def ZONE_FIELDS[] = {
    {"enabled", 0, 1},
    {"max_run_s", 10, 7200},
    {"max_run_ml", 100, 200000},
    {"max_daily_ml", 100, 1000000},
    {"nominal_ml_min", 10, 30000},
    {"min_ml_min", 1, 30000},
    {"max_ml_min", 100, 60000},
};
static const Def SOIL_FIELD = {"zone", 0, ZONES};

constexpr size_t N_GLOBAL = sizeof(GLOBALS) / sizeof(GLOBALS[0]);
constexpr size_t N_ZONE_FIELD = sizeof(ZONE_FIELDS) / sizeof(ZONE_FIELDS[0]);
constexpr size_t N_KEYS = N_GLOBAL + ZONES * N_ZONE_FIELD + SOIL_CHANNELS;

static_assert(sizeof(Zone) == N_ZONE_FIELD * sizeof(int32_t), "ZONE_FIELDS does not match struct Zone");
static_assert(sizeof(Settings) == N_KEYS * sizeof(int32_t), "key table does not match struct Settings");

static const int32_t* globalsOf(const Settings& s) { return &s.telemetryS; }

static const int32_t* field(const Settings& s, size_t i) {
    if (i < N_GLOBAL) return globalsOf(s) + i;
    i -= N_GLOBAL;
    if (i < ZONES * N_ZONE_FIELD) return &s.zone[i / N_ZONE_FIELD].enabled + i % N_ZONE_FIELD;
    i -= ZONES * N_ZONE_FIELD;
    return i < SOIL_CHANNELS ? &s.soilZone[i] : nullptr;
}
static int32_t* field(Settings& s, size_t i) { return const_cast<int32_t*>(field((const Settings&)s, i)); }

static const Def& defOf(size_t i) {
    if (i < N_GLOBAL) return GLOBALS[i];
    i -= N_GLOBAL;
    if (i < ZONES * N_ZONE_FIELD) return ZONE_FIELDS[i % N_ZONE_FIELD];
    return SOIL_FIELD;
}

size_t keyCount() { return N_KEYS; }

bool keyName(size_t i, char* out, size_t cap) {
    if (i >= N_KEYS) return false;
    const Def& d = defOf(i);
    int n;
    if (i < N_GLOBAL) {
        n = snprintf(out, cap, "%s", d.name);
    } else if (i < N_GLOBAL + ZONES * N_ZONE_FIELD) {
        n = snprintf(out, cap, "z%u.%s", (unsigned)((i - N_GLOBAL) / N_ZONE_FIELD + 1), d.name);
    } else {
        n = snprintf(out, cap, "s%u.%s", (unsigned)(i - N_GLOBAL - ZONES * N_ZONE_FIELD + 1), d.name);
    }
    return n > 0 && (size_t)n < cap;
}

int32_t value(const Settings& s, size_t i) {
    const int32_t* f = field(s, i);
    return f ? *f : 0;
}

void range(size_t i, int32_t& lo, int32_t& hi) {
    lo = hi = 0;
    if (i >= N_KEYS) return;
    lo = defOf(i).lo;
    hi = defOf(i).hi;
}

static bool find(const char* key, size_t& index) {
    char name[32];
    for (size_t i = 0; i < N_KEYS; i++)
        if (keyName(i, name, sizeof(name)) && !strcmp(name, key)) return index = i, true;
    return false;
}

const char* resultText(Result r) {
    switch (r) {
        case Result::Ok: return "ok";
        case Result::UnknownKey: return "unknown key";
        case Result::OutOfRange: return "value out of range";
        case Result::Inconsistent: return "inconsistent with the other settings";
        case Result::Syntax: return "syntax error";
        case Result::NoRoom: return "buffer too small";
    }
    return "?";
}

const char* check(const Settings& s) {
    for (const Zone& z : s.zone) {
        if (z.minMlMin >= z.maxMlMin) return "min_ml_min must be below max_ml_min";
        if (z.nominalMlMin < z.minMlMin || z.nominalMlMin > z.maxMlMin)
            return "nominal_ml_min must lie between min_ml_min and max_ml_min";
        if (z.maxRunMl > z.maxDailyMl) return "max_run_ml must not exceed max_daily_ml";
    }
    if (s.valveMinMa && s.valveMaxMa && s.valveMinMa >= s.valveMaxMa) return "valve_min_ma must be below valve_max_ma";
    if (s.dstMin && s.dstStartMonth == s.dstEndMonth) return "dst start and end must be in different months";
    return nullptr;
}

Result get(const Settings& s, const char* key, int32_t& v) {
    size_t i;
    if (!find(key, i)) return Result::UnknownKey;
    v = value(s, i);
    return Result::Ok;
}

Result set(Settings& s, const char* key, int32_t v) {
    size_t i;
    if (!find(key, i)) return Result::UnknownKey;
    if (v < defOf(i).lo || v > defOf(i).hi) return Result::OutOfRange;
    Settings next = s;
    *field(next, i) = v;
    if (check(next)) return Result::Inconsistent;
    s = next;
    return Result::Ok;
}

// -------------------------------------------------------------------- JSON
size_t toJson(const Settings& s, char* out, size_t cap, bool onlyChanged) {
    static const Settings defaults;
    size_t n = 0;
    bool first = true;
    if (cap < 3) return 0;
    out[n++] = '{';
    for (size_t i = 0; i < N_KEYS; i++) {
        if (onlyChanged && value(s, i) == value(defaults, i)) continue;
        char name[32];
        keyName(i, name, sizeof(name));
        int w = snprintf(out + n, cap - n, "%s\"%s\":%ld", first ? "" : ",", name, (long)value(s, i));
        if (w < 0 || (size_t)w + 2 > cap - n) return out[0] = 0, 0;  // keep room for "}\0"
        n += (size_t)w;
        first = false;
    }
    out[n++] = '}';
    out[n] = 0;
    return n;
}

static const char* skipWs(const char* p) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    return p;
}

Result fromJson(Settings& s, const char* json, ImportReport* report) {
    ImportReport rep;
    Settings next = s;
    const char* p = skipWs(json);
    if (*p++ != '{') return Result::Syntax;
    p = skipWs(p);
    while (*p != '}') {
        if (*p++ != '"') return Result::Syntax;
        char key[32];
        size_t k = 0;
        while (*p && *p != '"') {
            if (*p == '\\') return Result::Syntax;
            if (k < sizeof(key) - 1) key[k++] = *p;
            p++;
        }
        if (*p++ != '"') return Result::Syntax;
        key[k] = 0;
        p = skipWs(p);
        if (*p++ != ':') return Result::Syntax;
        p = skipWs(p);

        long v;
        if (!strncmp(p, "true", 4)) {
            v = 1, p += 4;
        } else if (!strncmp(p, "false", 5)) {
            v = 0, p += 5;
        } else {
            char* end = nullptr;
            v = strtol(p, &end, 10);
            if (end == p) return Result::Syntax;
            p = end;
        }
        p = skipWs(p);
        if (*p != ',' && *p != '}') return Result::Syntax;  // also catches fractions and nested values
        if (*p == ',') {
            p = skipWs(p + 1);
            if (*p == '}') return Result::Syntax;
        }

        size_t i;
        if (!find(key, i)) {
            rep.unknown++;
        } else if (v < defOf(i).lo || v > defOf(i).hi) {
            rep.outOfRange++;
        } else {
            *field(next, i) = (int32_t)v;
            rep.applied++;
        }
    }
    if (*skipWs(p + 1)) return Result::Syntax;
    if (report) *report = rep;
    if (check(next)) return Result::Inconsistent;
    s = next;
    return Result::Ok;
}

// ------------------------------------------------------------ into modules
void applyTo(const Settings& s, irr::Config& cfg) {
    for (uint8_t z = 0; z < ZONES && z < irr::MAX_ZONES; z++) {
        irr::ZoneConfig& zc = cfg.zone[z];
        const Zone& zs = s.zone[z];
        zc.enabled = zs.enabled != 0;
        zc.maxRunS = (uint16_t)zs.maxRunS;
        zc.maxRunMl = (uint32_t)zs.maxRunMl;
        zc.maxDailyMl = (uint32_t)zs.maxDailyMl;
        zc.nominalMlPerMin = (uint32_t)zs.nominalMlMin;
        zc.minMlPerMin = (uint32_t)zs.minMlMin;
        zc.maxMlPerMin = (uint32_t)zs.maxMlMin;
    }
    cfg.primeTimeoutS = (uint16_t)s.primeS;
    cfg.primeMl = (uint32_t)s.primeMl;
    cfg.stallS = (uint16_t)s.stallS;
    cfg.settleS = (uint16_t)s.settleS;
    cfg.leakMl = (uint32_t)s.leakMl;
    cfg.leakWindowS = (uint16_t)s.leakWindowS;
}

void applyTo(const Settings& s, power::CurrentConfig& cfg) {
    cfg.minMa = (uint16_t)s.valveMinMa;
    cfg.maxMa = (uint16_t)s.valveMaxMa;
}

timeconv::TimeZone timeZone(const Settings& s) {
    timeconv::TimeZone tz;
    tz.stdMin = (int16_t)s.tzStdMin;
    tz.dstMin = (int16_t)s.dstMin;
    tz.start = {(uint8_t)s.dstStartMonth, (uint8_t)s.dstStartWeek, (uint8_t)s.dstStartWday, (uint8_t)s.dstStartHour};
    tz.end = {(uint8_t)s.dstEndMonth, (uint8_t)s.dstEndWeek, (uint8_t)s.dstEndWday, (uint8_t)s.dstEndHour};
    return tz;
}

}  // namespace settings
