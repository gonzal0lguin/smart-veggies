#pragma once
// 128x64 ST7920 graphic LCD (hardware SPI: SCK 18, MOSI 23, plus chip select)
// showing the UI's 6 x 21 character frame in a 6x10 font. The panel is only
// rewritten when the frame changed. Arduino only; what is on the screen is
// decided in lib/ui, which is tested on the host.
#ifdef ARDUINO
#include <U8g2lib.h>

#include "ui.h"

class Lcd {
   public:
    // reset / backlight: -1 = not wired. Backlight pin high = lit.
    Lcd(uint8_t cs, int8_t reset = -1, int8_t backlight = -1);
    void begin();
    void show(const ui::Frame& frame, bool backlight);

   private:
    U8G2_ST7920_128X64_F_HW_SPI u8g2_;
    int8_t backlight_;
    ui::Frame last_ = {};
    bool drawn_ = false;
};
#endif
