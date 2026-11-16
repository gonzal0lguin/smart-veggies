#include "hoa.h"

namespace hoa {

const char* positionName(Position p) {
    switch (p) {
        case Position::Auto: return "auto";
        case Position::Hand: return "hand";
        case Position::Off: return "off";
    }
    return "?";
}

Switches::Switches(const Pins* pins, uint8_t count) : count_(count > MAX_ZONES ? MAX_ZONES : count) {
    for (uint8_t z = 0; z < MAX_ZONES; z++) pins_[z] = {NO_PIN, NO_PIN};
    for (uint8_t z = 0; z < count_; z++) {
        pins_[z] = pins[z];
        if (pins_[z].hand > 15) pins_[z].hand = NO_PIN;
        if (pins_[z].automatic > 15) pins_[z].automatic = NO_PIN;
        if (pins_[z].hand != NO_PIN) pinMask_ |= (uint16_t)(1u << pins_[z].hand);
        if (pins_[z].automatic != NO_PIN) pinMask_ |= (uint16_t)(1u << pins_[z].automatic);
    }
}

uint8_t Switches::mask(Position p) const {
    uint8_t m = 0;
    for (uint8_t z = 0; z < count_; z++)
        if (pos_[z] == p) m |= (uint8_t)(1u << z);
    return m;
}

Position Switches::decode(uint8_t zone, uint16_t levels, bool& fault) const {
    const Pins& p = pins_[zone];
    fault = false;
    const bool hasHand = p.hand != NO_PIN, hasAuto = p.automatic != NO_PIN;
    const bool hand = hasHand && !(levels & (1u << p.hand));
    const bool automatic = hasAuto && !(levels & (1u << p.automatic));
    if (!hasHand && !hasAuto) return Position::Auto;
    if (hand && automatic) return fault = true, Position::Off;
    if (hand) return Position::Hand;
    if (automatic || !hasAuto) return Position::Auto;  // hand-only wiring: not HAND = AUTO
    return Position::Off;
}

uint32_t Switches::handSeconds(uint8_t zone, uint32_t nowMs) const {
    if (zone >= count_ || pos_[zone] != Position::Hand) return 0;
    return (nowMs - handSinceMs_[zone]) / 1000;
}

void Switches::update(uint32_t nowMs, bool valid, uint16_t levels) {
    if (!started_) {
        started_ = true;
        lastValidMs_ = nowMs;
    }
    if (!valid) {
        if (readable_ && nowMs - lastValidMs_ >= UNREADABLE_MS) {
            readable_ = false;
            for (uint8_t z = 0; z < count_; z++) {
                pos_[z] = Position::Auto;
                candCount_[z] = 0;
            }
            fault_ = changed_ = alarm_ = 0;
        }
        return;
    }
    lastValidMs_ = nowMs;
    readable_ = true;

    for (uint8_t z = 0; z < count_; z++) {
        bool fault;
        Position p = decode(z, levels, fault);
        const bool isFault = fault_ & (1u << z);
        if (p == pos_[z] && fault == isFault) {
            candCount_[z] = 0;
        } else {
            if (candCount_[z] && (cand_[z] != p || candFault_[z] != fault)) candCount_[z] = 0;
            cand_[z] = p;
            candFault_[z] = fault;
            if (++candCount_[z] >= DEBOUNCE_SAMPLES) {
                candCount_[z] = 0;
                if (p == Position::Hand && pos_[z] != Position::Hand) {
                    handSinceMs_[z] = nowMs;
                    alarmsSent_[z] = 0;
                }
                pos_[z] = p;
                if (fault) fault_ |= (uint8_t)(1u << z);
                else fault_ &= (uint8_t)~(1u << z);
                changed_ |= (uint8_t)(1u << z);
            }
        }
        if (pos_[z] == Position::Hand && handAlarmS_) {
            uint32_t s = (nowMs - handSinceMs_[z]) / 1000;
            if (s >= (alarmsSent_[z] + 1) * handAlarmS_) {
                alarmsSent_[z] = s / handAlarmS_;
                alarmSeconds_[z] = s;
                alarm_ |= (uint8_t)(1u << z);
            }
        } else {
            alarm_ &= (uint8_t)~(1u << z);
        }
    }
}

bool Switches::popChange(Change& out) {
    for (uint8_t z = 0; z < count_; z++) {
        if (!(changed_ & (1u << z))) continue;
        changed_ &= (uint8_t)~(1u << z);
        out = {z, pos_[z], (fault_ & (1u << z)) != 0};
        return true;
    }
    return false;
}

bool Switches::popHandAlarm(uint8_t& zone, uint32_t& seconds) {
    for (uint8_t z = 0; z < count_; z++) {
        if (!(alarm_ & (1u << z))) continue;
        alarm_ &= (uint8_t)~(1u << z);
        zone = z;
        seconds = alarmSeconds_[z];
        return true;
    }
    return false;
}

}  // namespace hoa
