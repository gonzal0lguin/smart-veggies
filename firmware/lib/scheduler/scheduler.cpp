#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "scheduler.h"

namespace sched {

uint8_t Scheduler::due(uint32_t localEpoch, uint8_t* out, uint8_t cap, uint8_t catchUpMin) {
    uint32_t minute = localEpoch / 60;
    if (lastMinute_ == 0 || minute < lastMinute_ || minute - lastMinute_ > catchUpMin) lastMinute_ = minute - 1;
    uint8_t n = 0;
    for (uint32_t m = lastMinute_ + 1; m <= minute; m++) {
        uint32_t t = m * 60;
        for (uint8_t i = 0; i < MAX_PROGRAMS && n < cap; i++) {
            const Program& p = programs[i];
            if (p.enabled && (p.days & (1u << weekday(t))) && p.startMin == minuteOfDay(t)) out[n++] = i;
        }
    }
    lastMinute_ = minute;
    return n;
}

bool Scheduler::newDay(uint32_t localEpoch) {
    uint32_t day = localEpoch / 86400;
    if (lastDay_ == 0) lastDay_ = day;
    if (day == lastDay_) return false;
    // One day back is the clock being set back an hour around midnight: wait
    // for the date to move on. Further back is a corrected clock: start over.
    if (day < lastDay_) {
        if (lastDay_ - day > 1) lastDay_ = day;
        return false;
    }
    lastDay_ = day;
    return true;
}

void RainSkip::set(uint32_t hours, uint32_t utc, uint32_t uptimeS) {
    untilUtc_ = hours && utc ? utc + hours * 3600UL : 0;
    untilUptime_ = hours && !utc ? uptimeS + hours * 3600UL : 0;
}

bool RainSkip::active(uint32_t utc, uint32_t uptimeS) {
    if (untilUptime_) {
        if (uptimeS >= untilUptime_) {
            untilUptime_ = 0;
        } else if (utc) {
            untilUtc_ = utc + (untilUptime_ - uptimeS);
            untilUptime_ = 0;
        } else {
            return true;
        }
    }
    if (!untilUtc_) return false;
    if (utc && utc >= untilUtc_) untilUtc_ = 0;
    return untilUtc_ != 0;
}

const char* parseProgram(const char* text, uint8_t zoneCount, Program& out) {
    while (*text == ' ' || *text == '\t') text++;
    if (!strncmp(text, "off", 3) && (text[3] == 0 || text[3] == ' ' || text[3] == '\r' || text[3] == '\n')) {
        out = Program();
        return nullptr;
    }
    unsigned zone = 0, hh = 0, mm = 0;
    char hhmm[8] = "", days[8] = "", extra[2] = "";
    float litres = 0;
    int skip = 0;
    int n = sscanf(text, "%u %7s %f %7s %d %1s", &zone, hhmm, &litres, days, &skip, extra);
    if (n < 3) return "expected: zone HH:MM litres [days hex] [skip %]";
    if (n > 5) return "too many fields";
    if (zone < 1 || zone > zoneCount) return "no such zone";
    char colon = 0;
    if (sscanf(hhmm, "%u%c%u", &hh, &colon, &mm) != 3 || colon != ':' || hh > 23 || mm > 59) return "time must be HH:MM";
    if (!(litres > 0) || litres > 1000) return "litres must be 0.1..1000";
    uint8_t dayBits = EVERY_DAY;
    if (n >= 4) {
        char* end = nullptr;
        unsigned long d = strtoul(days, &end, 16);
        if (*end || d == 0 || d > EVERY_DAY) return "days must be hex 01..7F (bit 0 = Sunday)";
        dayBits = (uint8_t)d;
    }
    if (n >= 5 && (skip < 0 || skip > 100)) return "skip must be 0..100 %";
    Program p;
    p.enabled = 1;
    p.zone = (uint8_t)(zone - 1);
    p.startMin = (uint16_t)(hh * 60 + mm);
    p.ml = (uint32_t)(litres * 1000 + 0.5f);
    p.days = dayBits;
    p.skipAbovePct = (uint8_t)(n >= 5 ? skip : 0);
    out = p;
    return nullptr;
}

size_t formatProgram(const Program& p, char* buf, size_t cap) {
    int n = p.enabled ? snprintf(buf, cap, "%u %02u:%02u %u.%03u %02X %u", p.zone + 1, p.startMin / 60, p.startMin % 60,
                                 (unsigned)(p.ml / 1000), (unsigned)(p.ml % 1000), p.days, p.skipAbovePct)
                      : snprintf(buf, cap, "off");
    return n < 0 ? 0 : ((size_t)n < cap ? (size_t)n : cap - 1);
}

bool parsePrograms(const char* text, uint8_t zoneCount, Program* progs, char* err, size_t errCap) {
    Program next[MAX_PROGRAMS];
    memcpy(next, progs, sizeof(next));
    unsigned lineNo = 0;
    while (*text) {
        lineNo++;
        const char* end = strchr(text, '\n');
        size_t len = end ? (size_t)(end - text) : strlen(text);
        char line[64];
        if (len >= sizeof(line)) {
            snprintf(err, errCap, "line %u: too long", lineNo);
            return false;
        }
        memcpy(line, text, len);
        line[len] = 0;
        text += len + (end ? 1 : 0);
        char* l = line;
        while (*l == ' ' || *l == '\t') l++;
        if (!*l || *l == '#' || *l == '\r') continue;
        char* colon = nullptr;
        unsigned long n = strtoul(l, &colon, 10);
        if (colon == l || *colon != ':' || n < 1 || n > MAX_PROGRAMS) {
            snprintf(err, errCap, "line %u: must start with a program number 1..%u and ':'", lineNo, MAX_PROGRAMS);
            return false;
        }
        char* cr = strchr(colon, '\r');
        if (cr) *cr = 0;
        const char* why = parseProgram(colon + 1, zoneCount, next[n - 1]);
        if (why) {
            snprintf(err, errCap, "line %u (program %lu): %s", lineNo, n, why);
            return false;
        }
    }
    memcpy(progs, next, sizeof(next));
    return true;
}

}  // namespace sched
