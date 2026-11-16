#pragma once
// Does a valve draw current when its relay is on? (PLAN section 4.2)
//
// The INA219 measures the whole supply, so the check works on the step: the
// current with every valve off is tracked as the baseline, and after the valve
// outputs change and settle, the average over a short window is compared with
// it. Too small a step = broken wire, dead coil or a relay that did not
// switch. Too large = shorted coil or wiring.
//
// The relay's own coil is part of the step (roughly 30 mA at 12 V for a 5 V
// relay), so the minimum must sit above that and below the solenoid's current.
//
// Pure logic, no Arduino dependencies: unit-tested on the host (test/test_power).
#include <stdint.h>

namespace power {

enum class Verdict : uint8_t { None = 0, Ok = 1, Low = 2, High = 3 };

struct CurrentConfig {
    uint16_t minMa = 100;     // per open valve; 0 = do not check
    uint16_t maxMa = 1500;    // per open valve; 0 = do not check
    uint16_t settleMs = 800;  // ignore the inrush after the outputs change
    uint16_t windowMs = 1000; // then average over this long
};

class ValveCurrentCheck {
   public:
    CurrentConfig cfg;

    // Call with every current sample. valveMask = outputs the firmware has on.
    // inhibit = something else is switching valve current (a switch in HAND):
    // nothing is judged, and the baseline is measured again afterwards.
    // Returns a verdict once per change of the outputs, None otherwise.
    Verdict update(uint32_t nowMs, uint8_t valveMask, int32_t currentMa, bool inhibit = false);

    int32_t deltaMa() const { return delta_; }      // step judged last
    int32_t baselineMa() const { return base_; }
    bool haveBaseline() const { return haveBase_; }
    uint8_t judgedMask() const { return judgedMask_; }

   private:
    uint8_t mask_ = 0, judgedMask_ = 0;
    bool started_ = false, haveBase_ = false, judged_ = false;
    uint32_t changeMs_ = 0;
    int32_t base_ = 0, delta_ = 0;
    int64_t sum_ = 0;
    uint32_t n_ = 0;
};

}  // namespace power
