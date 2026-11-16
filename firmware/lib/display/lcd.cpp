#ifdef ARDUINO
#include "lcd.h"

#include <string.h>

constexpr uint8_t ROW_H = 10, GLYPH_W = 6, TOP = 2;  // 6 rows x 10 px = 60 of 64

Lcd::Lcd(uint8_t cs, int8_t reset, int8_t backlight)
    : u8g2_(U8G2_R0, cs, reset < 0 ? U8X8_PIN_NONE : (uint8_t)reset), backlight_(backlight) {}

void Lcd::begin() {
    if (backlight_ >= 0) {
        pinMode(backlight_, OUTPUT);
        digitalWrite(backlight_, HIGH);
    }
    u8g2_.begin();
    u8g2_.setFont(u8g2_font_6x10_tf);
    u8g2_.setFontPosTop();
    u8g2_.setFontMode(1);  // transparent glyphs, so inverted rows work
}

void Lcd::show(const ui::Frame& frame, bool backlight) {
    if (backlight_ >= 0) digitalWrite(backlight_, backlight ? HIGH : LOW);
    if (drawn_ && !memcmp(&frame, &last_, sizeof(frame))) return;
    last_ = frame;
    drawn_ = true;
    u8g2_.clearBuffer();
    for (uint8_t r = 0; r < ui::ROWS; r++) {
        const uint8_t y = (uint8_t)(TOP + r * ROW_H);
        const bool inverted = frame.invert & (1u << r);
        u8g2_.setDrawColor(1);
        if (inverted) u8g2_.drawBox(0, y, 128, ROW_H);
        u8g2_.setDrawColor(inverted ? 0 : 1);
        u8g2_.drawStr(1, y + 1, frame.text[r]);
    }
    u8g2_.sendBuffer();
}
#endif
