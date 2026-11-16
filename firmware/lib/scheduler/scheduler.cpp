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

}  // namespace sched
