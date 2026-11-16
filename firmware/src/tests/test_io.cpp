// TEST: supply monitor (INA219) and HAND-OFF-AUTO switch inputs
//   ./scripts/test.sh io
//
// INA219 (looked for at INA219_ADDR, include/config.h):
//   - the voltage matches a multimeter on the supply input within ~0.1 V.
//   - `on 1 5` opens valve 1 for 5 s and prints the current step it caused.
//     Note the step with a valve connected and with only the relay (valve
//     wire pulled off): the settings valve_min_ma / valve_max_ma go between.
// Switches (only with HOA_MCP23017_ADDR defined in include/config.h):
//   - move each switch through HAND, OFF and AUTO: one line per change, with
//     the right zone number. A wrong zone or swapped hand/auto = fix HOA_PINS.
//   - pull the expander's power: "NOT READABLE" after about 3 s, and the
//     positions come back when it returns.
#include <Arduino.h>
#include <Wire.h>

#include "config.h"
#include "hoa.h"
#include "ina219.h"
#include "mcp23017.h"
#include "mcp_inputs.h"
#include "serial_cmd.h"
#include "valve_current.h"
#include "valves.h"
#include "wire_bus.h"

static WireBus i2cBus;
#ifdef VALVE_MCP23017_ADDR
static const uint8_t valvePins[] = VALVE_MCP_PINS;
static Mcp23017Valves valveDriver(i2cBus, VALVE_MCP23017_ADDR, valvePins, VALVE_COUNT, VALVE_RELAY_ACTIVE_LOW);
static ValveBank valves(valveDriver, VALVE_COUNT);
#else
static const int8_t valvePins[] = VALVE_PINS;
static ValveBank valves(valvePins, VALVE_COUNT, VALVE_RELAY_ACTIVE_LOW);
#endif
static Ina219 ina(i2cBus, INA219_ADDR, INA219_SHUNT_MILLIOHM);
static power::ValveCurrentCheck currentCheck;
static bool inaFitted = false;
static Ina219::Reading supply;
#ifdef HOA_MCP23017_ADDR
static const hoa::Pins hoaPins[] = HOA_PINS;
static hoa::Switches switches(hoaPins, VALVE_COUNT);
static Mcp23017Inputs inputs(i2cBus, HOA_MCP23017_ADDR, switches.pinMask());
#endif
static LineReader console;
static bool live = true;

static void help() {
    Serial.println("commands:");
    Serial.println("  on <valve> [seconds]   open one valve (default 5 s) and report the current step");
    Serial.println("  off                    close all valves");
    Serial.println("  live                   toggle the once-a-second supply line");
    Serial.println("  status");
}

static void printStatus() {
    if (!inaFitted) Serial.printf("INA219: not found at 0x%02X\n", INA219_ADDR);
    else
        Serial.printf("supply %.2f V  %d mA%s  idle %d mA  (bus errors %u, restored %u)\n", supply.busMv / 1000.0f,
                      (int)supply.currentMa, supply.overflow ? " OVER RANGE" : "", (int)currentCheck.baselineMa(), ina.errors(),
                      ina.restored());
#ifdef HOA_MCP23017_ADDR
    Serial.print("switches:");
    for (uint8_t z = 0; z < VALVE_COUNT; z++)
        Serial.printf(" %u=%s%s", z + 1, hoa::positionName(switches.position(z)),
                      switches.faultMask() & (1u << z) ? "(CONTACT FAULT)" : "");
    Serial.printf("  %s (bus errors %u, restored %u)\n", switches.readable() ? "ok" : "NOT READABLE", inputs.errors(),
                  inputs.restored());
#else
    Serial.println("switches: HOA_MCP23017_ADDR is not defined in include/config.h");
#endif
}

void setup() {
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, I2C_FREQ_HZ);
    valves.begin();
    valves.setExclusive(true);
    Serial.begin(115200);
    delay(300);
    Serial.println("\n=== TEST: INA219 supply monitor + HOA switch inputs ===");
    inaFitted = ina.begin();
    Serial.printf("INA219 at 0x%02X: %s\n", INA219_ADDR, inaFitted ? "found" : "NOT FOUND");
#ifdef HOA_MCP23017_ADDR
    Serial.printf("switch inputs, MCP23017 at 0x%02X: %s\n", HOA_MCP23017_ADDR, inputs.begin() ? "found" : "NOT ANSWERING");
#endif
    help();
}

void loop() {
    uint32_t now = millis();
    static uint32_t lastIna = 0, lastLine = 0, lastSw = 0;
    valves.tick();

    if (inaFitted && now - lastIna >= 200) {
        lastIna = now;
        Ina219::Reading r;
        if (ina.read(r)) {
            supply = r;
            uint8_t mask = 0;
            for (uint8_t i = 0; i < VALVE_COUNT; i++)
                if (valves.isOpen(i)) mask |= (uint8_t)(1u << i);
            power::Verdict v = currentCheck.update(now, mask, r.overflow ? INT16_MAX : r.currentMa);
            if (v != power::Verdict::None)
                Serial.printf(">>> valve step %d mA: %s (limits %u..%u mA)\n", (int)currentCheck.deltaMa(),
                              v == power::Verdict::Ok ? "ok" : v == power::Verdict::Low ? "TOO LOW" : "TOO HIGH",
                              currentCheck.cfg.minMa, currentCheck.cfg.maxMa);
        }
    }
    if (inaFitted && live && now - lastLine >= 1000) {
        lastLine = now;
        if (ina.present()) Serial.printf("%.2f V  %d mA%s\n", supply.busMv / 1000.0f, (int)supply.currentMa, supply.overflow ? " OVER RANGE" : "");
        else Serial.println("INA219 NOT ANSWERING");
    }

#ifdef HOA_MCP23017_ADDR
    if (now - lastSw >= 50) {
        lastSw = now;
        static bool wasReadable = true;
        uint16_t levels = 0;
        bool valid = inputs.read(levels);
        switches.update(now, valid, levels);
        if (switches.readable() != wasReadable) {
            wasReadable = switches.readable();
            Serial.println(wasReadable ? "switch inputs readable again" : "switch inputs NOT READABLE");
        }
        hoa::Change c;
        while (switches.popChange(c))
            Serial.printf(">>> zone %u switch: %s%s   (inputs 0x%04X)\n", c.zone + 1, hoa::positionName(c.position),
                          c.contactFault ? "  BOTH CONTACTS CLOSED" : "", levels);
    }
#else
    (void)lastSw;
#endif

    if (const char* line = console.poll()) {
        char cmd[12] = "";
        int v = 0, s = 5;
        int n = sscanf(line, "%11s %d %d", cmd, &v, &s);
        if (!strcmp(cmd, "on") && n >= 2 && v >= 1 && v <= VALVE_COUNT) {
            s = constrain(s, 1, 60);
            bool ok = valves.open((uint8_t)(v - 1), (uint32_t)s * 1000UL);
            Serial.printf("valve %d %s\n", v, ok ? "on" : "NOT switched (expander not answering)");
        } else if (!strcmp(cmd, "off")) {
            valves.closeAll();
        } else if (!strcmp(cmd, "live")) {
            live = !live;
        } else if (!strcmp(cmd, "status")) {
            printStatus();
        } else {
            help();
        }
    }
    delay(5);
}
