#pragma once
// Watering programs: "zone Z, on these weekdays, at HH:MM, this much".
// Pure logic, host-tested. Works in LOCAL time (epoch seconds + tz offset).
#include <stddef.h>
#include <stdint.h>

namespace sched {

constexpr uint8_t MAX_PROGRAMS = 12;
constexpr uint8_t EVERY_DAY = 0x7F;

struct Program {
    uint8_t enabled = 0;
    uint8_t zone = 0;
    uint8_t days = EVERY_DAY;    // bit 0 = Sunday ... bit 6 = Saturday
    uint16_t startMin = 0;       // minutes after local midnight
    uint32_t ml = 0;             // volume target, 0 = timed run
    uint16_t seconds = 0;        // duration (timed) or time limit (volume, 0 = zone default)
    uint8_t skipAbovePct = 0;    // skip if the zone's soil moisture is at/above this (0 = always run)
};

inline uint8_t weekday(uint32_t localEpoch) { return (uint8_t)((localEpoch / 86400 + 4) % 7); }  // 0 = Sunday
inline uint16_t minuteOfDay(uint32_t localEpoch) { return (uint16_t)(localEpoch % 86400 / 60); }

class Scheduler {
   public:
    Program programs[MAX_PROGRAMS];

    // Call at least once a minute with the local time. Writes the indices of
    // programs that start now into `out`, returns how many. Each program fires
    // at most once per start minute. After a gap (boot, clock jump) of more
    // than `catchUpMin` minutes, missed starts are NOT replayed.
    uint8_t due(uint32_t localEpoch, uint8_t* out, uint8_t cap, uint8_t catchUpMin = 2);

    // True once each time the local date moves forward (for daily counters).
    // The hour repeated at the end of daylight saving does not count twice.
    bool newDay(uint32_t localEpoch);

   private:
    uint32_t lastMinute_ = 0;  // absolute minute already processed, 0 = none yet
    uint32_t lastDay_ = 0;
};

// "Rain skip": schedules are suspended for a number of hours. The end is kept
// as a UTC time so the caller can store it and restore it after a reboot.
// A skip set before the clock is known runs on uptime and is converted as
// soon as the time arrives.
class RainSkip {
   public:
    // hours = 0 cancels. utc = 0 while the clock is not set.
    void set(uint32_t hours, uint32_t utc, uint32_t uptimeS);
    void restore(uint32_t untilUtc) { untilUtc_ = untilUtc, untilUptime_ = 0; }
    // With a restored end time and no clock yet the answer is "yes": nothing
    // is scheduled without a clock anyway, and it is the dry side.
    bool active(uint32_t utc, uint32_t uptimeS);
    uint32_t untilUtc() const { return untilUtc_; }  // value to persist, 0 = nothing to keep

   private:
    uint32_t untilUtc_ = 0;
    uint32_t untilUptime_ = 0;
};

// Text form of one program, as typed at the console (`prog <n> ...`) and as
// sent by the service page: "<zone> <HH:MM> <litres> [days hex] [skip %]"
// (zone from 1) or "off". parseProgram returns nullptr when `out` was filled,
// otherwise a short reason and `out` is untouched.
const char* parseProgram(const char* text, uint8_t zoneCount, Program& out);
// Writes the same form ("off" for a disabled program); returns the length.
size_t formatProgram(const Program& p, char* buf, size_t cap);
// Several programs, one per line: "<n>: <program text>" (n from 1). Blank
// lines and lines starting with # are ignored; programs not listed keep
// their value. All or nothing: on an error `progs` is untouched, the reason
// (with the line number) is written to err and false is returned.
bool parsePrograms(const char* text, uint8_t zoneCount, Program* progs, char* err, size_t errCap);

}  // namespace sched
