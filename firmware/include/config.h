#pragma once
// =============================================================================
//  Hardware configuration — single source of truth for pins and constants.
//  Phase 1 (breadboard bring-up) pin map for an ESP32 NodeMCU-32S / DevKit.
//  Pins avoided on purpose: 0, 2, 5, 12, 15 (boot strapping), 6-11 (flash),
//  1/3 (USB serial). 34-39 are input-only without internal pull-ups.
// =============================================================================

// ------------------------------------------------------ LoRa E32-433T20D (UART2)
#define PIN_LORA_RX   16   // ESP RX2  <- E32 TXD
#define PIN_LORA_TX   17   // ESP TX2  -> E32 RXD
#define PIN_LORA_MODE 25   // -> E32 M0 and M1 tied together (0 = normal, 1 = config/sleep)
#define PIN_LORA_AUX  27   // <- E32 AUX (low = busy). Set to -1 if not wired.

// ------------------------------------------------------------------------ I2C
#define PIN_I2C_SDA 21
#define PIN_I2C_SCL 22
#define I2C_FREQ_HZ 100000

// ------------------------------------------------- Soil moisture (capacitive)
// Preferred: ADS1115 modules on I2C (ADDR pin: GND=0x48, VDD=0x49, SDA=0x4A),
// 4 sensors each. If no ADS1115 answers, the soil test falls back to the two
// ESP32 ADC1 pins below so sensors can be screened before the ADCs arrive.
#define SOIL_ADS_ADDRESSES {0x48, 0x49, 0x4A}
#define SOIL_FALLBACK_ADC_PINS {39, 33}

// ------------------------------------------------------- Temperature sensors
#define PIN_ONEWIRE 4      // DS18B20 data, 4.7k pull-up to 3.3 V
#define PIN_DHT     14     // DHT11 data (module with pull-up, or 10k to 3.3 V); -1 = none

// ---------------------------------------------------------------- Flow sensors
// YF-S201 powered from 5 V: signal MUST go through a divider (10k series,
// 20k to GND) or a level shifter before reaching these 3.3 V pins.
// One sensor per bed: it feeds both half-bed valves (zones run one at a time).
#define FLOW_PINS {34, 35, 36}
#define FLOW_COUNT 3
#define FLOW_PULSES_PER_LITRE 450.0f   // YF-S201 nominal (7.5 Hz per L/min); calibrate!

// --------------------------------------------------------------- Valve relays
// 6 zones = 3 beds x 2 halves (6-relay board). Zone z is fed through flow
// sensor ZONE_FLOW_SENSOR[z]. On the final IO board the relays move to an I2C
// expander (see docs/PLAN.md 4.10), which frees these GPIOs.
#define VALVE_PINS {18, 19, 23, 26, 32, 13}
#define VALVE_COUNT 6
#define ZONE_FLOW_SENSOR {0, 0, 1, 1, 2, 2}
// Most opto-isolated relay boards switch ON when the input is pulled LOW.
#define VALVE_RELAY_ACTIVE_LOW 1
// IO board: relays on an MCP23017 I2C expander instead of the GPIOs above.
// Uncomment the address (0x20..0x27, set by the A0-A2 jumpers) to use it in
// the node firmware and the `valves` bring-up test. Each relay input needs a
// pull resistor to its OFF level (to 3.3 V for an active-low board): the
// expander's pins are inputs until the firmware has started.
// #define VALVE_MCP23017_ADDR 0x20
#define VALVE_MCP_PINS {0, 1, 2, 3, 4, 5}   // expander pin per valve: 0-7 = GPA0-7, 8-15 = GPB0-7

// ------------------------------------------------- HAND-OFF-AUTO switch sensing
// One switch per valve, read through an MCP23017 (lib/hoa/hoa.h explains the
// wiring: sense pole common to GND, HAND throw and AUTO throw to two inputs).
// 6 switches need 12 inputs, so they do not fit next to 6 relays on one chip:
// by default a second expander. Uncomment the address to use it. The same
// address as the valves works too if the pins below do not overlap.
// #define HOA_MCP23017_ADDR 0x21
// {hand pin, auto pin} per zone, expander pin numbers as above, 255 = not wired.
#define HOA_PINS {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {8, 9}, {10, 11}}

// ------------------------------------------------- Supply monitor (INA219)
// On the supply input, before the valve rail. Looked for at boot; if it is
// not there the node runs without supply voltage and valve current checks.
#define INA219_ADDR 0x40
#define INA219_SHUNT_MILLIOHM 100   // the usual module: 0.1 ohm, 3.2 A full scale

// ------------------------------------------------------- Display and knob
// 128x64 ST7920 LCD in serial mode (PSB to GND) on the hardware SPI pins, and
// an EC11 knob. They use the GPIOs the relays have on the breadboard, so the
// panel needs the relays on the expander (VALVE_MCP23017_ADDR above).
// Without it the same menus can be driven from the serial console (`ui`).
// #define UI_LCD 1
#define PIN_LCD_SCK  18    // ST7920 E      (fixed: hardware SPI clock)
#define PIN_LCD_MOSI 23    // ST7920 R/W    (fixed: hardware SPI data)
#define PIN_LCD_CS   19    // ST7920 RS     (chip select, active high)
#define PIN_LCD_RESET -1   // -1 = RST tied to 5 V
#define PIN_LCD_BACKLIGHT -1   // -1 = always on; else a pin that switches it (high = lit)
#define PIN_KNOB_A  26
#define PIN_KNOB_B  32
#define PIN_KNOB_SW 13

// ------------------------------------------- Valve rail watchdog, sensor rail
// On the core board (hardware/core) the 12 V valve rail is only powered while
// this pin toggles (charge pump, drops ~1 s after it stops). The firmware
// toggles it from the control loop, only while a valve should be open.
// -1 = no such circuit (breadboard).
#define PIN_VALVE_HEARTBEAT -1
// Switches the 3.3 V moisture-sensor rail (high = on). -1 = always powered.
#define PIN_SENSOR_POWER -1

// ------------------------------------------------- Core board v0.1 pin moves
// Build with -DBOARD_CORE_V01 (or uncomment) for the core board draft: the LCD
// chip select leaves GPIO19 (microSD MISO), GPIO33 becomes the heartbeat and
// GPIO14 the sensor rail, so the DHT11 and the ESP32 ADC fallback go.
// #define BOARD_CORE_V01 1
#ifdef BOARD_CORE_V01
#undef PIN_LCD_CS
#define PIN_LCD_CS 15
#undef PIN_VALVE_HEARTBEAT
#define PIN_VALVE_HEARTBEAT 33
#undef PIN_SENSOR_POWER
#define PIN_SENSOR_POWER 14
#undef PIN_DHT
#define PIN_DHT -1
#define SOIL_NO_FALLBACK_ADC 1
#endif

// Build with -DBOARD_IO1_V01 for the IO-1 board draft (hardware/io1): relays
// on the MCP23017 at 0x20 through a ULN2803A, which switches them on with a
// HIGH (its inputs are pulled low inside, so they stay off through reset),
// and the HAND-OFF-AUTO positions on a second MCP23017 at 0x21.
#ifdef BOARD_IO1_V01
#undef VALVE_RELAY_ACTIVE_LOW
#define VALVE_RELAY_ACTIVE_LOW 0
#ifndef VALVE_MCP23017_ADDR
#define VALVE_MCP23017_ADDR 0x20
#endif
#ifndef HOA_MCP23017_ADDR
#define HOA_MCP23017_ADDR 0x21
#endif
#endif

// ------------------------------------------------------------------- Zones
// Zone limits (max run time/volume, flow thresholds), which zone each moisture
// channel sits in, reporting periods and the timezone rule are runtime
// settings: defaults in lib/settings/settings.h, changed with `set` on the
// node's console and stored in NVS.
#define SOIL_TEMP_COUNT 2

// ------------------------------------------------------------------- LoRa link
#define NODE_ADDRESS 0x01
#define LINK_RETRY_MS 4000         // > air time of frame + ack at the chosen air rate
#define LINK_ATTEMPTS 4

// Data log on the internal flash (lib/datalog). 80 segments x 256 records x 48 B
// = 0.96 MiB of the 1.4 MiB filesystem: 14 days at one sample a minute.
#define LOG_MAX_SEGMENTS 80
#define BACKFILL_GAP_MS 3000       // pause between records while catching up after an outage
#define LOG_RETRY_S 60             // wait this long after an upload nobody acknowledged
// Shared secret for command authentication. Override in include/secrets.h
// (not committed); the default only exists so a fresh checkout builds.
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef LINK_KEY
#define LINK_KEY "change-me-16byte"
#define LINK_KEY_IS_DEFAULT 1
#endif

// ---------------------------------------------------------------- Service WiFi
// The node's own access point for a phone next to the box (status, log
// download, settings, firmware upload at http://192.168.4.1). Started from the
// panel menu or with `wifi on`; switches itself off this long after the last use.
// The network is called <SERVICE_WIFI_SSID>-<node address>.
#define SERVICE_WIFI_SSID "veggies-node"
#define SERVICE_WIFI_MINUTES 10
#ifndef SERVICE_WIFI_PASS            // 8 to 63 characters; set your own in include/secrets.h
#define SERVICE_WIFI_PASS "garden-service"
#define SERVICE_WIFI_PASS_IS_DEFAULT 1
#endif

// ------------------------------------------------------------------------ Misc
#define PIN_LED 2          // on-board LED (strapping pin, output only after boot)

#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif
