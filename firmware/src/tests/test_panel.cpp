// TEST: ST7920 display and EC11 knob
//   ./scripts/test.sh panel
//
// Wiring in include/config.h ("Display and knob"). The display must be in
// serial mode (PSB to GND). Nothing else may be on GPIO 18, 19, 23, 26, 32, 13:
// unplug the relay board if it is still wired to those pins.
//   - six lines of text, sharp, no missing columns; adjust the contrast trimmer.
//   - turning the knob one click changes "pos" by exactly 1, in the right
//     direction, with no jumps when turned fast.
//   - click and long press are reported; the marked line follows the knob.
//   - in sunlight: still readable? (that is why this display was chosen)
#include <Arduino.h>

#include "config.h"
#include "lcd.h"
#include "rotary_encoder.h"

static Lcd lcd(PIN_LCD_CS, PIN_LCD_RESET, PIN_LCD_BACKLIGHT);
static RotaryEncoder knob(PIN_KNOB_A, PIN_KNOB_B, PIN_KNOB_SW);
static int clicks = 0, longs = 0;

void setup() {
    Serial.begin(115200);
    delay(300);
    Serial.println("\n=== TEST: ST7920 display + knob ===");
    lcd.begin();
    knob.begin();
}

void loop() {
    static uint32_t lastDraw = 0;
    knob.tick();
    for (RotaryEncoder::Event e; (e = knob.getEvent()) != RotaryEncoder::Event::None;) {
        if (e == RotaryEncoder::Event::Click) clicks++;
        else longs++;
        Serial.println(e == RotaryEncoder::Event::Click ? "click" : "long press");
    }
    if (int d = knob.getDelta()) Serial.printf("turn %+d -> pos %d\n", d, knob.getPosition());

    if (millis() - lastDraw >= 100) {
        lastDraw = millis();
        ui::Frame f = {};
        int pos = knob.getPosition();
        snprintf(f.text[0], sizeof(f.text[0]), "Display + knob test");
        snprintf(f.text[1], sizeof(f.text[1]), "pos %d  raw %ld", pos, knob.getRawCount());
        snprintf(f.text[2], sizeof(f.text[2]), "clicks %d  long %d", clicks, longs);
        snprintf(f.text[3], sizeof(f.text[3]), "button %s", knob.isPressed() ? "DOWN" : "up");
        snprintf(f.text[4], sizeof(f.text[4]), "0123456789ABCDEFGHIJK");
        snprintf(f.text[5], sizeof(f.text[5]), "uptime %lu s", millis() / 1000);
        f.invert = (uint8_t)(1u << (((pos % ui::ROWS) + ui::ROWS) % ui::ROWS));
        lcd.show(f, true);
    }
    delay(2);
}
