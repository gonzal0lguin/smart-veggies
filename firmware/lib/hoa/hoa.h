#pragma once
// HAND-OFF-AUTO switches, one per valve (PLAN section 4.2).
//
// The switch itself does the work with no firmware involved: HAND powers the
// valve directly, OFF disconnects it, AUTO hands it to the relay. A second
// pole of the same switch tells the firmware where it stands: its common goes
// to GND, the HAND throw to one input and the AUTO throw to another (inputs
// pulled up, so a closed contact reads 0). Centre position = neither closed.
//
//   hand closed            -> HAND  (firmware: zone is watering by hand)
//   auto closed            -> AUTO
//   neither                -> OFF   (firmware: zone must not run)
//   both (wiring fault)    -> OFF, and flagged
//
// A broken sense wire therefore reads OFF: the zone stops being watered and
// says so, instead of being driven blind.
//
// Pure logic, no Arduino dependencies: unit-tested on the host (test/test_hoa).
#include <stddef.h>
#include <stdint.h>

namespace hoa {

constexpr uint8_t MAX_ZONES = 8;
constexpr uint8_t NO_PIN = 0xFF;
constexpr uint8_t DEBOUNCE_SAMPLES = 3;    // identical readings in a row before a change counts
constexpr uint32_t UNREADABLE_MS = 3000;   // no valid reading for this long = positions unknown

enum class Position : uint8_t { Auto = 0, Hand = 1, Off = 2 };
const char* positionName(Position p);

// Bit numbers in the 16-bit level word given to update(); NO_PIN = not wired.
// Both NO_PIN = the zone has no switch and is always AUTO.
struct Pins {
    uint8_t hand;
    uint8_t automatic;
};

struct Change {
    uint8_t zone;
    Position position;
    bool contactFault;  // both contacts read closed
};

class Switches {
   public:
    Switches(const Pins* pins, uint8_t count);

    uint16_t pinMask() const { return pinMask_; }
    // Repeat an alarm every `seconds` a switch stays in HAND; 0 = never.
    void setHandAlarm(uint32_t seconds) { handAlarmS_ = seconds; }

    // Call a few times a second. levels: bit n = input n is high (contact open).
    // valid = false when the inputs could not be read.
    void update(uint32_t nowMs, bool valid, uint16_t levels);

    Position position(uint8_t zone) const { return zone < count_ ? pos_[zone] : Position::Auto; }
    uint8_t manualMask() const { return mask(Position::Hand); }   // for irr::Inputs
    uint8_t lockoutMask() const { return mask(Position::Off); }
    uint8_t faultMask() const { return fault_; }
    // False once the inputs have been unreadable for UNREADABLE_MS. Every zone
    // is then treated as AUTO: a valve left in HAND shows up as a leak alarm
    // instead of being hidden by a position nobody can confirm.
    bool readable() const { return readable_; }
    uint32_t handSeconds(uint8_t zone, uint32_t nowMs) const;

    bool popChange(Change& out);
    bool popHandAlarm(uint8_t& zone, uint32_t& seconds);

   private:
    uint8_t mask(Position p) const;
    Position decode(uint8_t zone, uint16_t levels, bool& fault) const;

    Pins pins_[MAX_ZONES];
    uint8_t count_;
    uint16_t pinMask_ = 0;
    uint32_t handAlarmS_ = 0;

    Position pos_[MAX_ZONES] = {};
    Position cand_[MAX_ZONES] = {};
    bool candFault_[MAX_ZONES] = {};
    uint8_t candCount_[MAX_ZONES] = {};
    uint32_t handSinceMs_[MAX_ZONES] = {};
    uint32_t alarmsSent_[MAX_ZONES] = {};
    uint32_t alarmSeconds_[MAX_ZONES] = {};
    uint8_t fault_ = 0, changed_ = 0, alarm_ = 0;
    bool readable_ = true, started_ = false;
    uint32_t lastValidMs_ = 0;
};

}  // namespace hoa
