// Field node application: sensors -> irrigation core -> valves, schedules,
// LoRa telemetry/events and authenticated remote commands, serial console.
//
//   pio run -e node -t upload -t monitor       real hardware
//   pio run -e node-sim -t upload -t monitor   bare ESP32, simulated flow + soil
//
// The node waters on its own (schedules + safety). The link only reports and
// accepts intents. Type `help` on the serial console.
#include <Arduino.h>
#include <DHTesp.h>
#include <DallasTemperature.h>
#include <OneWire.h>
#include <Preferences.h>
#include <Wire.h>
#include <esp_idf_version.h>
#include <esp_task_wdt.h>

#include "config.h"
#include "datalog.h"
#include "ds3231.h"
#include "e32.h"
#include "flow_meter.h"
#include "fs_storage.h"
#include "hoa.h"
#include "ina219.h"
#include "irrigation.h"
#include "ui.h"
#include "link.h"
#include "mcp23017.h"
#include "mcp_inputs.h"
#include "messages.h"
#include "scheduler.h"
#include "serial_cmd.h"
#include "service_wifi.h"
#include "settings.h"
#include "soil_moisture.h"
#include "timeconv.h"
#include "valve_current.h"
#include "valves.h"
#include "wire_bus.h"

enum Source : uint8_t { SRC_CONSOLE = 1, SRC_SCHEDULE = 2, SRC_REMOTE = 3, SRC_PANEL = 4 };

// The LCD and knob sit on the GPIOs the relays use on the breadboard.
#if defined(UI_LCD) && !defined(SIM)
#ifndef VALVE_MCP23017_ADDR
#error "UI_LCD needs the relays on the expander: define VALVE_MCP23017_ADDR in config.h"
#endif
#define PANEL_LCD 1
#include "lcd.h"
#include "rotary_encoder.h"
#endif

// ------------------------------------------------------------------ hardware
static const uint8_t flowPins[] = FLOW_PINS;
static const uint8_t zoneFlowSensor[] = ZONE_FLOW_SENSOR;
static const uint8_t adsAddresses[] = SOIL_ADS_ADDRESSES;
#ifndef SOIL_NO_FALLBACK_ADC
static const uint8_t adcPins[] = SOIL_FALLBACK_ADC_PINS;
#endif
static const uint8_t linkKey[] = LINK_KEY;
static const size_t linkKeyLen = sizeof(linkKey) - 1;

#ifndef SIM
static WireBus i2cBus;
#endif
#if defined(VALVE_MCP23017_ADDR) && !defined(SIM)
#define VALVES_ON_EXPANDER 1
static const uint8_t valveExpanderPins[] = VALVE_MCP_PINS;
static Mcp23017Valves valveDriver(i2cBus, VALVE_MCP23017_ADDR, valveExpanderPins, VALVE_COUNT, VALVE_RELAY_ACTIVE_LOW);
static ValveBank valves(valveDriver, VALVE_COUNT);
#else
static const int8_t valvePins[] = VALVE_PINS;
static ValveBank valves(valvePins, VALVE_COUNT, VALVE_RELAY_ACTIVE_LOW);
#endif
// Valve switches: real inputs if configured, typed on the console in the simulator.
#if defined(HOA_MCP23017_ADDR) || defined(SIM)
#define HAVE_HOA 1
static const hoa::Pins hoaPins[] = HOA_PINS;
static hoa::Switches hoaSwitches(hoaPins, VALVE_COUNT);
#ifdef SIM
static uint16_t simHoaLevels = 0;
#else
static Mcp23017Inputs hoaInputs(i2cBus, HOA_MCP23017_ADDR, hoaSwitches.pinMask());
#endif
#endif
#ifndef SIM
static Ina219 ina(i2cBus, INA219_ADDR, INA219_SHUNT_MILLIOHM);
static power::ValveCurrentCheck currentCheck;
static Ina219::Reading supply;
#endif
static bool inaFitted = false;
static uint16_t supplyMv = 0;         // 0 = not measured
static uint8_t hoaManual = 0;         // zones whose switch is in HAND
static uint8_t hoaLockout = 0;        // zones whose switch is in OFF
static uint8_t ioFaults = 0;          // bit n = proto::IoDevice n does not answer
static FlowMeter flow[FLOW_COUNT];
static SoilMoisture soil;
static OneWire oneWire(PIN_ONEWIRE);
static DallasTemperature probes(&oneWire);
static DHTesp dht;
static E32 radio(Serial2, PIN_LORA_RX, PIN_LORA_TX, PIN_LORA_MODE, PIN_LORA_AUX);
static LoraLink lora(radio, NODE_ADDRESS);
static Preferences prefs;
static LineReader console;
static FsStorage logStore;
static dlog::Log datalog(logStore, LOG_MAX_SEGMENTS);

static_assert(VALVE_COUNT == settings::ZONES && VALVE_COUNT == proto::ZONES, "zone count mismatch");
static_assert(settings::SOIL_CHANNELS == proto::SOIL_CHANNELS, "soil channel count mismatch");

// Wiring comes from config.h; limits and timing come from the settings
// (defaults in lib/settings, changes stored in NVS, `set` on the console).
static irr::Config makeIrrConfig() {
    irr::Config c;
    c.zones = VALVE_COUNT;
    for (uint8_t z = 0; z < VALVE_COUNT; z++)
        c.zone[z].flowSensor = zoneFlowSensor[z] < FLOW_COUNT ? zoneFlowSensor[z] : irr::NONE;
    settings::applyTo(settings::Settings(), c);
    return c;
}
static irr::Controller ctl(makeIrrConfig());
static sched::Scheduler schedule;
static sched::RainSkip rainSkip;
static settings::Settings cfg;
static timeconv::TimeZone tzRule;  // from cfg; used when cfg.dstMin != 0

// --------------------------------------------------------------------- state
static bool radioOk = false;
static bool autoMode = true;
static uint32_t cmdCounter = 0;       // last accepted authenticated counter (persisted)
static uint8_t lastCmdSeq = 0;
static proto::Ack lastCmdAck;         // re-sent when the gateway retries the same command
static uint16_t eventId = 0;
static uint32_t savedRainSkip = 0;    // rain-skip end (UTC) as stored in NVS
static bool statusDue = true;

// Outbox: telemetry and events are appended to the flash log and uploaded
// oldest-first, one at a time, each waiting for the gateway's ACK.
static bool logOk = false;
static uint32_t savedCursor = 0;      // upload position as stored in NVS
static bool outboxBusy = false;       // a logged record is in the link queue
static uint32_t outboxRecord = 0;     // its log sequence number
static uint8_t outboxFrameSeq = 0, outboxFrameType = 0;
static uint32_t outboxNextMs = 0;
static bool outboxStalled = false;    // last upload was not acknowledged

static float soilPct[proto::SOIL_CHANNELS];
static float soilMv[proto::SOIL_CHANNELS];
static float soilTemp[SOIL_TEMP_COUNT];
static float airTemp = NAN, airRh = NAN;

// Wall clock: set by the gateway (TIME) or the console and mirrored to the
// DS3231 if one is fitted, which restores it at boot. Without the RTC, schedules
// wait for the first time sync after a power cut.
static struct {
    bool valid = false;
    uint32_t baseEpoch = 0, baseMs = 0;
    int16_t tzMin = 0;
    void set(uint32_t epoch) {
        baseEpoch = epoch;
        baseMs = millis();
        valid = true;
    }
    uint32_t utc() {
        if (!valid) return 0;
        uint32_t el = millis() - baseMs;
        if (el >= 3600000UL) {  // re-base hourly so millis() wrap never matters
            baseEpoch += el / 1000;
            baseMs += el / 1000 * 1000;
            el = millis() - baseMs;
        }
        return baseEpoch + el / 1000;
    }
    // Offset from the daylight-saving rule if one is configured, otherwise the
    // fixed offset last given by the gateway or the console.
    int16_t offsetMin() { return tzRule.dstMin ? timeconv::offsetMinutes(tzRule, utc()) : tzMin; }
    uint32_t local() { return valid ? utc() + (int32_t)offsetMin() * 60 : 0; }
} wallClock;

static Ds3231 rtc;
static bool rtcPresent = false;

// Every clock change goes through here: RAM clock, RTC chip, and the timezone in NVS.
static void setClock(uint32_t epoch, int16_t tzMin, const char* source) {
    if (epoch < timeconv::MIN_VALID_EPOCH) {
        Serial.printf("clock: ignoring implausible time %u from %s\n", epoch, source);
        return;
    }
    wallClock.set(epoch);
    if (tzMin != wallClock.tzMin || !prefs.isKey("tz")) prefs.putShort("tz", tzMin);
    wallClock.tzMin = tzMin;
    bool saved = rtcPresent && rtc.write(epoch);
    Serial.printf("clock set from %s: %u (tz %+d min%s)%s\n", source, epoch, wallClock.offsetMin(),
                  tzRule.dstMin ? ", from the DST rule" : "", saved ? ", RTC updated" : rtcPresent ? ", RTC WRITE FAILED" : "");
}

static uint32_t uptimeS() {
    static uint32_t lastMs = 0, secs = 0, frac = 0;
    uint32_t now = millis();
    frac += now - lastMs;
    lastMs = now;
    secs += frac / 1000;
    frac %= 1000;
    return secs;
}

// ------------------------------------------------------------------ settings
static char cfgJson[2048];

// Pushes cfg into the modules. Limits apply from the next run on.
static void applySettings() {
    settings::applyTo(cfg, ctl.config());
    tzRule = settings::timeZone(cfg);
#ifdef HAVE_HOA
    hoaSwitches.setHandAlarm((uint32_t)cfg.handAlarmMin * 60);
#endif
#ifndef SIM
    settings::applyTo(cfg, currentCheck.cfg);
#endif
}

static void loadSettings() {
    size_t n = prefs.isKey("cfg") ? prefs.getString("cfg", cfgJson, sizeof(cfgJson)) : 0;
    if (n) {
        settings::ImportReport rep;
        settings::Result r = settings::fromJson(cfg, cfgJson, &rep);
        if (r != settings::Result::Ok)
            Serial.printf("settings: stored copy rejected (%s), using defaults\n", settings::resultText(r));
        else
            Serial.printf("settings: %u changed from default%s\n", rep.applied,
                          rep.unknown || rep.outOfRange ? " (some stored keys were skipped, see `set`)" : "");
    }
    applySettings();
}

static bool saveSettings() {
    if (!settings::toJson(cfg, cfgJson, sizeof(cfgJson), true)) return false;
    return prefs.putString("cfg", cfgJson) > 0;
}

// Zone (0-based) a moisture channel sits in, irr::NONE if not assigned.
static uint8_t soilZoneOf(uint8_t ch) { return cfg.soilZone[ch] > 0 ? (uint8_t)(cfg.soilZone[ch] - 1) : irr::NONE; }

static bool rainSkipActive() { return rainSkip.active(wallClock.utc(), uptimeS()); }

// Keeps the stored rain-skip end in step (set, cancelled, expired, or converted
// to a real time once the clock is known).
static void persistRainSkip() {
    if (rainSkip.untilUtc() == savedRainSkip) return;
    savedRainSkip = rainSkip.untilUtc();
    prefs.putUInt("rainskip", savedRainSkip);
}

// ----------------------------------------------------------- sensors / sim
#ifdef SIM
static double simFlowMl[FLOW_COUNT];
static uint32_t simRate[VALVE_COUNT];  // ml/min when open (0 = simulate a dead zone)
static uint32_t simLastMs = 0;

static void simBegin() {
    for (uint8_t z = 0; z < VALVE_COUNT; z++) simRate[z] = (uint32_t)cfg.zone[z].nominalMlMin;
    for (uint8_t i = 0; i < proto::SOIL_CHANNELS; i++) soilPct[i] = 35.0f + 3.0f * i;
    simHoaLevels = hoaSwitches.pinMask();  // every contact open ...
    for (uint8_t z = 0; z < VALVE_COUNT; z++) simHoaLevels &= (uint16_t)~(1u << hoaPins[z].automatic);  // ... then all in AUTO
}
static void simTick() {
    uint32_t now = millis(), dt = now - simLastMs;
    if (dt < 100) return;
    simLastMs = now;
    for (uint8_t z = 0; z < VALVE_COUNT; z++) {
        // The switch is in series with the relay: HAND feeds the valve, OFF disconnects it.
        bool open = ((valves.isOpen(z) || (hoaManual & (1u << z))) && !(hoaLockout & (1u << z)));
        if (open && zoneFlowSensor[z] < FLOW_COUNT) simFlowMl[zoneFlowSensor[z]] += simRate[z] * (dt / 60000.0);
        for (uint8_t ch = 0; ch < proto::SOIL_CHANNELS; ch++) {
            if (soilZoneOf(ch) != z) continue;
            // dries ~2 %/h, wets ~4 %/min while watered
            soilPct[ch] += (open && simRate[z] ? 4.0f : -0.033f) * (dt / 60000.0f);
            soilPct[ch] = constrain(soilPct[ch], 5.0f, 95.0f);
        }
    }
}
static uint32_t flowMl(uint8_t s) { return (uint32_t)simFlowMl[s]; }
static void readSensors() {
    for (uint8_t i = 0; i < SOIL_TEMP_COUNT; i++) soilTemp[i] = 18.0f + i;
    airTemp = 22.0f + 5.0f * sinf(millis() / 600000.0f);
    airRh = 55.0f;
}
#else
static uint32_t flowMl(uint8_t s) { return (uint32_t)((uint64_t)flow[s].pulses() * 1000 / flow[s].pulsesPerLitre()); }

static void loadCalibration() {
    for (uint8_t ch = 0; ch < soil.channels(); ch++) {
        char key[8];
        float v[2] = {0, 0};
        snprintf(key, sizeof(key), "cal%u", ch);
        if (prefs.getBytes(key, v, sizeof(v)) == sizeof(v)) {
            soil.calibration(ch).dryMv = v[0];
            soil.calibration(ch).wetMv = v[1];
        }
    }
    for (uint8_t s = 0; s < FLOW_COUNT; s++) {
        char key[8];
        snprintf(key, sizeof(key), "k%u", s);
        flow[s].setPulsesPerLitre(prefs.getFloat(key, FLOW_PULSES_PER_LITRE));
    }
}

// Soil + air every call; DS18B20 conversion is started here and read next time.
static void readSensors() {
    for (uint8_t ch = 0; ch < proto::SOIL_CHANNELS; ch++) {
        soilPct[ch] = soilMv[ch] = NAN;
        float mv;
        if (ch < soil.channels() && soil.readMilliVolts(ch, mv)) {
            soilMv[ch] = mv;
            soilPct[ch] = soil.toPercent(ch, mv);
        }
    }
    for (uint8_t i = 0; i < SOIL_TEMP_COUNT; i++) {
        float t = i < probes.getDeviceCount() ? probes.getTempCByIndex(i) : DEVICE_DISCONNECTED_C;
        soilTemp[i] = t == DEVICE_DISCONNECTED_C || t == 85.0f ? NAN : t;
    }
    probes.requestTemperatures();  // non-blocking, ready well before the next period
#if PIN_DHT >= 0
    TempAndHumidity air = dht.getTempAndHumidity();
    bool ok = dht.getStatus() == DHTesp::ERROR_NONE;
    airTemp = ok ? air.temperature : NAN;
    airRh = ok ? air.humidity : NAN;
#endif
}
#endif

// Mean moisture of a zone's calibrated sensors, NAN if it has none.
static float zoneMoisture(uint8_t zone) {
    float sum = 0;
    int n = 0;
    for (uint8_t ch = 0; ch < proto::SOIL_CHANNELS; ch++)
        if (soilZoneOf(ch) == zone && !isnan(soilPct[ch])) sum += soilPct[ch], n++;
    return n ? sum / n : NAN;
}

// ---------------------------------------------------------------------- link
static void sendTelemetry() {
    proto::Telemetry t;
    t.epoch = wallClock.utc();
    for (uint8_t ch = 0; ch < proto::SOIL_CHANNELS; ch++)
        if (!isnan(soilPct[ch])) t.soilHalfPct[ch] = (uint8_t)lroundf(constrain(soilPct[ch], 0.0f, 100.0f) * 2);
    for (uint8_t i = 0; i < proto::SOIL_TEMPS && i < SOIL_TEMP_COUNT; i++)
        if (!isnan(soilTemp[i])) t.soilTempC100[i] = (int16_t)lroundf(soilTemp[i] * 100);
    if (!isnan(airTemp)) t.airTempC100 = (int16_t)lroundf(airTemp * 100);
    if (!isnan(airRh)) t.airRhHalfPct = (uint8_t)lroundf(constrain(airRh, 0.0f, 100.0f) * 2);
    for (uint8_t z = 0; z < proto::ZONES && z < VALVE_COUNT; z++)
        t.todayDl[z] = (uint16_t)min<uint32_t>(ctl.dailyMl(z) / 100, 0xFFFF);
    t.supplyMv = supplyMv;
    proto::Frame f = lora.make(proto::ADDR_GATEWAY);
    proto::encode(t, f);
    // Without a valid clock a sample cannot be placed in time later: send it live only.
    if (logOk && wallClock.valid && datalog.append(f.type, f.payload, f.len)) return;
    if (radioOk) lora.send(f);
}

static uint8_t statusFlags() {
    uint8_t fl = 0;
    if (wallClock.valid) fl |= proto::ST_CLOCK_VALID;
    if (autoMode) fl |= proto::ST_AUTO;
    if (ctl.leakMask()) fl |= proto::ST_LEAK;
    if (rainSkipActive()) fl |= proto::ST_RAIN_SKIP;
    if (hoaManual) fl |= proto::ST_HAND;
    if (ioFaults) fl |= proto::ST_IO_FAULT;
#ifdef SIM
    fl |= proto::ST_SIM;
#endif
    return fl;
}

static void sendStatus() {
    proto::Status s;
    s.epoch = wallClock.utc();
    s.uptimeS = uptimeS();
    s.flags = statusFlags();
    s.activeZone = ctl.activeZone();
    for (uint8_t z = 0; z < proto::ZONES && z < VALVE_COUNT; z++) {
        s.zoneState[z] = (uint8_t)ctl.state(z);
        s.zoneFault[z] = ctl.fault(z);
        if (valves.isOpen(z)) s.valveMask |= 1u << z;
    }
    s.runMl = ctl.runMl();
    s.cmdCounter = cmdCounter;
    s.resetReason = (uint8_t)esp_reset_reason();
    proto::Frame f = lora.make(proto::ADDR_GATEWAY);
    proto::encode(s, f);
    lora.send(f);
}

static void sendEvent(uint8_t code, uint8_t zone, uint8_t detail, uint32_t a, uint32_t b) {
    proto::Event e;
    e.epoch = wallClock.utc();
    e.id = ++eventId;
    e.code = code;
    e.zone = zone;
    e.detail = detail;
    e.a = a;
    e.b = b;
    proto::Frame f = lora.make(proto::ADDR_GATEWAY);
    proto::encode(e, f);
    statusDue = true;
    if (logOk && datalog.append(f.type, f.payload, f.len)) return;
    if (radioOk && !lora.sendReliable(f)) Serial.println("link queue full: event not sent");
}

// Remember the upload position now and then; a stale value only causes resends.
static void saveCursor(bool force = false) {
    uint32_t c = datalog.cursor();
    if (c == savedCursor || (!force && datalog.backlog() && c - savedCursor < 16)) return;
    savedCursor = c;
    prefs.putUInt("logcur", c);
}

static void pumpOutbox() {
    if (!radioOk || !logOk || outboxBusy || lora.pending()) return;
    if ((int32_t)(millis() - outboxNextMs) < 0) return;
    dlog::Record rec;
    if (!datalog.peek(rec)) return saveCursor();  // may have skipped unreadable records
    proto::Frame f = lora.make(proto::ADDR_GATEWAY);
    f.type = rec.type;
    f.len = rec.len;
    memcpy(f.payload, rec.data, rec.len);
    if (!lora.sendReliable(f)) return;
    outboxBusy = true;
    outboxRecord = rec.seq;
    outboxFrameSeq = f.seq;
    outboxFrameType = f.type;
}

// ------------------------------------------------- calibration report
// Sensor calibration lives in NVS on the node, but a model on the server needs
// it to turn readings back into raw values. It is sent once per boot, as
// MSG_CONFIG_VALUE frames with "cal." keys (published retained on
// garden/node1/config/cal.*), starting when the gateway first acknowledges
// something, so it is not sent while nobody listens. {"cmd":"get","key":"cal"}
// sends it again. Unacknowledged: a lost value is fixed by asking again.
//   cal.s<n>.dry_mv / cal.s<n>.wet_mv   moisture channel n (0 = not calibrated)
//   cal.f<n>.ppl_x100                   flow sensor n, pulses per litre x 100
static int calNext = -1;          // next item to send, -1 = nothing to do
static bool calReported = false;  // sent once since boot
static uint32_t calNextMs = 0;

static void startCalReport() { calNext = 0, calNextMs = 0; }

static void pumpCalReport(uint32_t now) {
#ifdef SIM
    calNext = -1;
#else
    if (calNext < 0 || !radioOk || lora.pending() || (int32_t)(now - calNextMs) < 0) return;
    const int soilItems = 2 * soil.channels();
    if (calNext >= soilItems + FLOW_COUNT) {
        calNext = -1;
        calReported = true;
        return;
    }
    proto::ConfigValue m;
    if (calNext < soilItems) {
        uint8_t ch = (uint8_t)(calNext / 2);
        bool dry = calNext % 2 == 0;
        const SoilMoisture::Calibration& c = soil.calibration(ch);
        m.value = (int32_t)lroundf(dry ? c.dryMv : c.wetMv);
        snprintf(m.key, sizeof(m.key), "cal.s%u.%s", ch + 1, dry ? "dry_mv" : "wet_mv");
    } else {
        uint8_t i = (uint8_t)(calNext - soilItems);
        m.value = (int32_t)lroundf(flow[i].pulsesPerLitre() * 100.0f);
        snprintf(m.key, sizeof(m.key), "cal.f%u.ppl_x100", i + 1);
    }
    proto::Frame f = lora.make(proto::ADDR_GATEWAY);
    proto::encode(m, f);
    lora.send(f);
    calNext++;
    calNextMs = now + 1000;  // one a second: leaves the air free for commands
#endif
}

static void onOutboxResult(bool acked) {
    outboxBusy = false;
    if (acked && !calReported && calNext < 0) startCalReport();
    if (acked) {
        datalog.ack(outboxRecord);
        saveCursor();
        if (outboxStalled) Serial.printf("link: back, %u records to upload\n", datalog.backlog());
        outboxStalled = false;
        // Catching up: leave gaps on the air so commands can still get through.
        outboxNextMs = millis() + (datalog.backlog() > 1 ? BACKFILL_GAP_MS : 0);
    } else {
        if (!outboxStalled) Serial.println("link: no acknowledgement, keeping data in the log");
        outboxStalled = true;
        outboxNextMs = millis() + LOG_RETRY_S * 1000UL;
    }
}

// Executes a verified, fresh command. Returns the ack result; `detail` gets irr::Reject.
static uint8_t execute(const proto::Cmd& c, uint8_t& detail) {
    irr::Request r;
    r.zone = c.zone;
    r.source = SRC_REMOTE;
    switch (c.cmd) {
        case proto::CMD_WATER_VOLUME:
            r.targetMl = c.arg * 100UL;
            r.maxS = c.arg2;
            if (!r.targetMl) return proto::ACK_INVALID;
            detail = (uint8_t)ctl.request(r);
            return detail ? proto::ACK_REJECTED : proto::ACK_OK;
        case proto::CMD_WATER_TIME:
            r.maxS = c.arg;
            detail = (uint8_t)ctl.request(r);
            return detail ? proto::ACK_REJECTED : proto::ACK_OK;
        case proto::CMD_STOP_ALL:
            ctl.stopAll();
            valves.closeAll();
            return proto::ACK_OK;
        case proto::CMD_CLEAR_FAULT:
            ctl.clearFault(c.zone);
            return proto::ACK_OK;
        case proto::CMD_SET_AUTO:
            autoMode = c.arg != 0;
            prefs.putBool("auto", autoMode);
            return proto::ACK_OK;
        case proto::CMD_RAIN_SKIP:
            rainSkip.set(c.arg, wallClock.utc(), uptimeS());
            persistRainSkip();
            return proto::ACK_OK;
    }
    return proto::ACK_INVALID;
}

// Settings over the link: read or change one key. The value the key has
// afterwards is reported back either way, so the server sees what is in force.
static uint8_t executeConfig(const proto::Config& c, uint8_t& detail, bool& known) {
    if (!strcmp(c.key, "cal")) {  // not a setting: asks for the calibration report again
        known = false;
        if (c.op != proto::CFG_GET) {
            detail = (uint8_t)settings::Result::UnknownKey;
            return proto::ACK_INVALID;
        }
        startCalReport();
        detail = 0;
        return proto::ACK_OK;
    }
    int32_t v;
    settings::Result r = settings::get(cfg, c.key, v);
    known = r == settings::Result::Ok;
    if (known && c.op == proto::CFG_SET && v != c.value) {
        r = settings::set(cfg, c.key, c.value);
        if (r == settings::Result::Ok) {
            applySettings();
            if (!saveSettings()) {  // in force until the next restart only: say so
                detail = (uint8_t)settings::Result::NoRoom;
                return proto::ACK_INVALID;
            }
        }
    }
    detail = (uint8_t)r;
    return r == settings::Result::Ok ? proto::ACK_OK : proto::ACK_INVALID;
}

static void sendConfigValue(const char* key) {
    proto::ConfigValue m;
    if (settings::get(cfg, key, m.value) != settings::Result::Ok) return;
    snprintf(m.key, sizeof(m.key), "%s", key);
    proto::Frame f = lora.make(proto::ADDR_GATEWAY);
    proto::encode(m, f);
    lora.send(f);
}

static void onAuthenticated(proto::Frame& f) {
    const uint8_t seq = f.seq;
    if (!proto::verify(f, linkKey, linkKeyLen)) {
        Serial.println("link: bad MAC, ignored");
        return lora.sendAck(f, proto::ACK_BAD_AUTH, 0, cmdCounter);
    }
    proto::Cmd c;
    proto::TimeSync t;
    proto::Config k;
    bool isCmd = proto::decode(f, c), isTime = !isCmd && proto::decode(f, t);
    bool isConfig = !isCmd && !isTime && proto::decode(f, k);
    if (!isCmd && !isTime && !isConfig) return lora.sendAck(f, proto::ACK_INVALID, 0, cmdCounter);
    uint32_t counter = isCmd ? c.counter : isTime ? t.counter : k.counter;

    if (counter == cmdCounter && seq == lastCmdSeq && lastCmdAck.type == f.type) {  // retry: our ACK was lost
        lora.sendAck(f, lastCmdAck.result, lastCmdAck.detail, cmdCounter);
        if (isConfig) sendConfigValue(k.key);
        return;
    }
    if (counter <= cmdCounter) return lora.sendAck(f, proto::ACK_REPLAY, 0, cmdCounter);

    cmdCounter = counter;
    prefs.putUInt("counter", cmdCounter);
    uint8_t result = proto::ACK_OK, detail = 0;
    bool keyKnown = false;
    if (isTime) {
        setClock(t.epoch, t.tzMinutes, "gateway");
    } else if (isConfig) {
        result = executeConfig(k, detail, keyKnown);
        Serial.printf("remote %s %s", k.op == proto::CFG_SET ? "set" : "get", k.key);
        if (k.op == proto::CFG_SET) Serial.printf(" = %d", (int)k.value);
        Serial.printf(" -> %s\n", detail == (uint8_t)settings::Result::NoRoom && keyKnown ? "applied but NOT STORED" : settings::resultText((settings::Result)detail));
    } else if (c.expiry && wallClock.valid && wallClock.utc() > c.expiry) {
        result = proto::ACK_EXPIRED;
    } else {
        result = execute(c, detail);
        Serial.printf("remote cmd %u zone %u arg %u -> result %u/%u\n", c.cmd, c.zone, c.arg, result, detail);
    }
    lastCmdSeq = seq;
    lastCmdAck.type = f.type;
    lastCmdAck.result = result;
    lastCmdAck.detail = detail;
    lora.sendAck(f, result, detail, cmdCounter);
    if (isConfig && keyKnown) sendConfigValue(k.key);
    statusDue = true;
}

static void pollLink() {
    if (!radioOk) return;
    proto::Frame f;
    while (lora.poll(f)) {
        if (f.src != proto::ADDR_GATEWAY) continue;
        if (f.type == proto::MSG_CMD || f.type == proto::MSG_TIME || f.type == proto::MSG_CONFIG)
            onAuthenticated(f);
        else if (f.type == proto::MSG_PING) {
            f.dst = f.src;
            f.src = NODE_ADDRESS;
            f.type = proto::MSG_PONG;
            lora.send(f);
        }
    }
    LoraLink::Result r;
    while (lora.popResult(r))
        if (outboxBusy && r.frame.seq == outboxFrameSeq && r.frame.type == outboxFrameType) onOutboxResult(r.acked);
        else if (!r.acked) Serial.printf("link: frame type 0x%02X seq %u not acknowledged\n", r.frame.type, r.frame.seq);
}

// ------------------------------------------------------------------ schedules
static void saveSchedule() { prefs.putBytes("progs", schedule.programs, sizeof(schedule.programs)); }

static void runSchedules() {
    if (!wallClock.valid) return;
    uint32_t local = wallClock.local();
    if (schedule.newDay(local)) ctl.resetDaily();
    uint8_t due[sched::MAX_PROGRAMS];
    uint8_t n = schedule.due(local, due, sizeof(due));
    for (uint8_t i = 0; i < n; i++) {
        const sched::Program& p = schedule.programs[due[i]];
        float moist = zoneMoisture(p.zone);
        const char* skip = !autoMode                                                 ? "auto is off"
                           : rainSkipActive()                                        ? "rain skip"
                           : (p.skipAbovePct && !isnan(moist) && moist >= p.skipAbovePct) ? "soil already wet"
                                                                                     : nullptr;
        if (skip) {
            Serial.printf("program %u (zone %u) skipped: %s\n", due[i] + 1, p.zone + 1, skip);
            continue;
        }
        irr::Request r;
        r.zone = p.zone;
        r.targetMl = p.ml;
        r.maxS = p.seconds;
        r.source = SRC_SCHEDULE;
        irr::Reject res = ctl.request(r);
        Serial.printf("program %u -> zone %u: %s\n", due[i] + 1, p.zone + 1, res == irr::Reject::Ok ? "queued" : "REJECTED");
    }
}

// -------------------------------------------------------------------- console
static const char* stateName(irr::State s) {
    static const char* n[] = {"idle", "queued", "priming", "dosing", "settling"};
    return n[(uint8_t)s];
}

static void printStatus(Print& out = Serial) {
    out.printf("\nuptime %us  clock %s (utc %u, tz %+d%s)  auto %s  radio %s  link tx %u rx %u retries %u failed %u\n",
                  uptimeS(), wallClock.valid ? "ok" : "NOT SET", wallClock.utc(), wallClock.offsetMin(),
                  !tzRule.dstMin ? "" : timeconv::dstActive(tzRule, wallClock.utc()) ? " summer time" : " standard time",
                  autoMode ? "on" : "off",
                  radioOk ? "ok" : "MISSING", lora.txCount, lora.rxCount, lora.retries, lora.failed);
    if (wallClock.valid) {
        timeconv::Civil c = timeconv::fromEpoch(wallClock.local());
        out.printf("  local time %04u-%02u-%02u %02u:%02u:%02u  ", c.year, c.month, c.day, c.hour, c.minute, c.second);
    } else {
        out.print("  local time unknown: schedules are waiting for a time sync  ");
    }
    if (rainSkipActive()) {
        if (rainSkip.untilUtc()) out.printf("rain skip for another %.1f h  ", ((int32_t)(rainSkip.untilUtc() - wallClock.utc())) / 3600.0f);
        else out.print("rain skip active  ");
    }
    float boxC;
    if (rtcPresent && rtc.temperature(boxC)) out.printf("RTC ok, box %.1f C\n", boxC);
    else out.println(rtcPresent ? "RTC read error" : "RTC not fitted");
    for (uint8_t z = 0; z < VALVE_COUNT; z++) {
        float m = zoneMoisture(z);
        out.printf("  zone %u: %-8s valve %s  fault 0x%02X  today %.1f L  soil %s%.0f %%\n", z + 1, stateName(ctl.state(z)),
                      valves.isOpen(z) ? "OPEN" : "shut", ctl.fault(z), ctl.dailyMl(z) / 1000.0f, isnan(m) ? "n/a " : "",
                      isnan(m) ? 0.0f : m);
    }
#ifdef VALVES_ON_EXPANDER
    out.printf("  valve expander: %s, bus errors %u, restored %u\n", valves.driverOk() ? "ok" : "NOT ANSWERING",
                  valveDriver.errors(), valveDriver.restored());
#endif
#ifdef HAVE_HOA
    out.print("  valve switches:");
    for (uint8_t z = 0; z < VALVE_COUNT; z++)
        out.printf(" %u=%s%s", z + 1, hoa::positionName(hoaSwitches.position(z)),
                      hoaSwitches.faultMask() & (1u << z) ? "(CONTACT FAULT)" : "");
#ifdef SIM
    out.println("  (simulated)");
#else
    out.printf("  %s, bus errors %u, restored %u\n", hoaSwitches.readable() ? "ok" : "NOT READABLE: all treated as auto",
                  hoaInputs.errors(), hoaInputs.restored());
#endif
#endif
#ifndef SIM
    if (!inaFitted)
        out.println("  supply: INA219 not fitted (no supply voltage, no valve current check)");
    else if (!ina.present())
        out.println("  supply: INA219 NOT ANSWERING");
    else
        out.printf("  supply: %.2f V  %d mA%s  (idle %d mA, last valve step %d mA)\n", supply.busMv / 1000.0f, (int)supply.currentMa,
                      supply.overflow ? " OVER RANGE" : "", (int)currentCheck.baselineMa(), (int)currentCheck.deltaMa());
#endif
    if (logOk)
        out.printf("  log: %u waiting to upload%s, %u stored (room for %u), lost %u, flash %u/%u KiB\n", datalog.backlog(),
                      outboxStalled ? " (link down)" : "", datalog.head() - datalog.oldest(), datalog.capacity(), datalog.dropped,
                      (unsigned)(logStore.usedBytes() / 1024), (unsigned)(logStore.totalBytes() / 1024));
    else
        out.println("  log: NOT AVAILABLE (data is only sent live)");
    for (uint8_t s = 0; s < FLOW_COUNT; s++) out.printf("  flow %u: %.2f L total%s\n", s + 1, flowMl(s) / 1000.0f,
                                                           ctl.leakMask() & (1u << s) ? "  LEAK ALARM" : "");
    out.printf("  air %.1f C %.0f %%RH   soil temp %.1f / %.1f C   run %.2f L\n", airTemp, airRh, soilTemp[0], soilTemp[1],
                  ctl.runMl() / 1000.0f);
}

static void printPrograms() {
    for (uint8_t i = 0; i < sched::MAX_PROGRAMS; i++) {
        const sched::Program& p = schedule.programs[i];
        if (!p.enabled) continue;
        Serial.printf("  prog %u: zone %u at %02u:%02u days 0x%02X  %.1f L / %u s  skip above %u %%\n", i + 1, p.zone + 1,
                      p.startMin / 60, p.startMin % 60, p.days, p.ml / 1000.0f, p.seconds, p.skipAbovePct);
    }
}

// `set` console command: list, change, export, reset.
static void printSettings() {
    static const settings::Settings defaults;
    Serial.println("settings (* = changed from default; z<n> = zone, s<n> = moisture channel):");
    for (size_t i = 0; i < settings::keyCount(); i++) {
        char name[32];
        int32_t lo, hi;
        settings::keyName(i, name, sizeof(name));
        settings::range(i, lo, hi);
        bool changed = settings::value(cfg, i) != settings::value(defaults, i);
        Serial.printf("  %c %-20s %8d   (%d..%d)\n", changed ? '*' : ' ', name, settings::value(cfg, i), lo, hi);
        esp_task_wdt_reset();
    }
}

static void handleSet(const char* args) {
    char key[32] = "", val[16] = "";
    int n = sscanf(args, "%31s %15s", key, val);
    if (n <= 0) return printSettings();
    if (!strcmp(key, "json")) {
        if (settings::toJson(cfg, cfgJson, sizeof(cfgJson))) Serial.println(cfgJson);
        return;
    }
    if (!strcmp(key, "reset")) {
        cfg = settings::Settings();
        applySettings();
        prefs.remove("cfg");
        Serial.println("settings back to defaults");
        return;
    }
    int32_t v = 0;
    if (n == 1) {
        settings::Result r = settings::get(cfg, key, v);
        if (r == settings::Result::Ok) Serial.printf("%s = %d\n", key, v);
        else Serial.printf("%s: %s\n", key, settings::resultText(r));
        return;
    }
    char* end = nullptr;
    v = (int32_t)strtol(val, &end, 10);
    if (end == val || *end) {
        Serial.printf("%s: not a whole number\n", val);
        return;
    }
    settings::Result r = settings::set(cfg, key, v);
    if (r != settings::Result::Ok) {
        int32_t lo = 0, hi = 0;
        char name[32];
        for (size_t i = 0; settings::keyName(i, name, sizeof(name)); i++)
            if (!strcmp(name, key)) settings::range(i, lo, hi);
        if (r == settings::Result::OutOfRange) Serial.printf("%s NOT changed: allowed range is %d..%d\n", key, lo, hi);
        else Serial.printf("%s NOT changed: %s\n", key, settings::resultText(r));
        return;
    }
    applySettings();
    Serial.printf("%s = %d%s\n", key, v, saveSettings() ? "" : "  (SAVE FAILED: lost at the next reboot)");
    statusDue = true;
}

// Last n records as CSV, readable on site with nothing but a laptop.
static void printLog(uint32_t n, Print& out = Serial) {
    uint32_t from = datalog.head() - datalog.oldest() > n ? datalog.head() - n : datalog.oldest();
    out.println("seq,kind,utc,values...   (T: soil % x12, soil C x2, air C, air %RH, litres today x6;  E: id,code,zone,detail,a,b)");
    for (uint32_t seq = from; seq < datalog.head(); seq++) {
        dlog::Record rec;
        if (!datalog.read(seq, rec)) continue;
        proto::Frame f;
        f.type = rec.type;
        f.len = rec.len;
        memcpy(f.payload, rec.data, rec.len);
        proto::Telemetry t;
        proto::Event e;
        if (proto::decode(f, t)) {
            out.printf("%u,T,%u", seq, t.epoch);
            for (uint8_t v : t.soilHalfPct) v == proto::NO_DATA_U8 ? out.print(",") : out.printf(",%.1f", v / 2.0f);
            for (int16_t v : t.soilTempC100) v == proto::NO_DATA_I16 ? out.print(",") : out.printf(",%.2f", v / 100.0f);
            t.airTempC100 == proto::NO_DATA_I16 ? out.print(",") : out.printf(",%.2f", t.airTempC100 / 100.0f);
            t.airRhHalfPct == proto::NO_DATA_U8 ? out.print(",") : out.printf(",%.1f", t.airRhHalfPct / 2.0f);
            for (uint16_t v : t.todayDl) out.printf(",%.1f", v / 10.0f);
            out.println();
        } else if (proto::decode(f, e)) {
            out.printf("%u,E,%u,%u,%u,%u,%u,%u,%u\n", seq, e.epoch, e.id, e.code, e.zone, e.detail, e.a, e.b);
        }
        if (&out == &Serial) esp_task_wdt_reset();  // other outputs keep the node alive themselves
    }
}

// --------------------------------------------------------------- service WiFi
// Phone access next to the box: status, log download, settings, firmware
// upload (lib/service_wifi). Off until switched on from the panel or `wifi on`.
static void controlTick(uint32_t now);
static void saveCursor(bool force);

struct ServiceHost : svc::Host {
    void status(Print& out) override { printStatus(out); }
    void settingsJson(Print& out) override {
        if (settings::toJson(cfg, cfgJson, sizeof(cfgJson))) out.print(cfgJson);
        else out.print("{}");
    }
    const char* importSettings(const char* json, char* note, size_t noteCap) override {
        settings::Settings next = cfg;
        settings::ImportReport rep;
        settings::Result r = settings::fromJson(next, json, &rep);
        if (r != settings::Result::Ok) return r == settings::Result::Inconsistent ? settings::check(next) ? settings::check(next) : "values clash with each other" : settings::resultText(r);
        snprintf(note, noteCap, "%u applied, %u unknown keys skipped, %u out of range skipped", rep.applied, rep.unknown, rep.outOfRange);
        settings::Settings before = cfg;
        cfg = next;
        applySettings();
        if (saveSettings()) return nullptr;
        cfg = before;
        applySettings();
        return "could not be stored";
    }
    void programsText(Print& out) override {
        char line[40];
        for (uint8_t i = 0; i < sched::MAX_PROGRAMS; i++) {
            sched::formatProgram(schedule.programs[i], line, sizeof(line));
            out.printf("%u: %s\n", i + 1, line);
        }
    }
    const char* importPrograms(const char* text, char* err, size_t errCap) override {
        if (!sched::parsePrograms(text, VALVE_COUNT, schedule.programs, err, errCap)) return err;
        saveSchedule();
        Serial.println("programs changed from the service page:");
        printPrograms();
        return nullptr;
    }
    void logCsv(Print& out, uint32_t lastN) override {
        if (logOk) printLog(lastN, out);
    }
    uint32_t logRecords() override { return logOk ? datalog.head() - datalog.oldest() : 0; }
    void stopWatering() override {
        ctl.stopAll();
        valves.closeAll();
    }
    // Long transfers keep the main loop waiting: the irrigation core and the
    // valve time limits still have to run, so they are run from here.
    void keepAlive() override {
        esp_task_wdt_reset();
        controlTick(millis());
    }
    const char* version() override { return FW_VERSION; }
};
static ServiceHost serviceHost;
static char serviceSsid[24];
static svc::ServiceWifi serviceWifi(serviceHost, serviceSsid, SERVICE_WIFI_PASS);

static bool serviceWifiOn(uint16_t minutes) {
    bool ok = serviceWifi.start(millis(), minutes);
    if (ok) Serial.printf("service wifi ON for %u min after the last use: network \"%s\", password \"%s\", http://192.168.4.1\n", minutes, serviceSsid, SERVICE_WIFI_PASS);
    else Serial.println("service wifi: access point did NOT start");
    return ok;
}

static void serviceWifiOff() {
    if (serviceWifi.active()) Serial.println("service wifi off");
    serviceWifi.stop();
}

// ------------------------------------------------------------- on-site panel
// Everything the knob/display UI (lib/ui) reads or does. The same UI is driven
// from the console with `ui`, so it works without the display.
struct PanelHost : ui::Host {
    void status(ui::Status& s) override {
        s.clockValid = wallClock.valid;
        if (wallClock.valid) {
            timeconv::Civil c = timeconv::fromEpoch(wallClock.local());
            s.hour = c.hour;
            s.minute = c.minute;
        }
        s.autoMode = autoMode;
        s.linkOk = radioOk && !outboxStalled;
        s.leak = ctl.leakMask() != 0;
        s.ioFault = ioFaults != 0;
        s.rainSkip = rainSkipActive();
        s.rainSkipH = 0;
        if (s.rainSkip && rainSkip.untilUtc() > wallClock.utc()) s.rainSkipH = (uint16_t)((rainSkip.untilUtc() - wallClock.utc() + 3599) / 3600);
        s.activeZone = ctl.activeZone();
        s.runMl = ctl.runMl();
        s.supplyMv = supplyMv;
    }
    void zone(uint8_t z, ui::ZoneView& v) override {
        if (z >= VALVE_COUNT) return;
        v.state = ctl.state(z);
        v.open = valves.isOpen(z);
        v.fault = ctl.fault(z);
        v.sw = hoaManual & (1u << z) ? ui::SW_HAND : hoaLockout & (1u << z) ? ui::SW_OFF : ui::SW_AUTO;
        float m = zoneMoisture(z);
        v.soilPct = isnan(m) ? -1 : (int16_t)lroundf(m);
        v.todayMl = ctl.dailyMl(z);
    }
    irr::Reject runVolume(uint8_t zone, uint32_t ml) override {
        irr::Request r;
        r.zone = zone;
        r.targetMl = ml;
        r.source = SRC_PANEL;
        return ml ? ctl.request(r) : irr::Reject::Invalid;
    }
    irr::Reject runTime(uint8_t zone, uint16_t seconds) override {
        irr::Request r;
        r.zone = zone;
        r.maxS = seconds;
        r.source = SRC_PANEL;
        return seconds ? ctl.request(r) : irr::Reject::Invalid;
    }
    void stopAll() override {
        ctl.stopAll();
        valves.closeAll();
    }
    void clearFaults() override {
        for (uint8_t z = 0; z < VALVE_COUNT; z++) ctl.clearFault(z);
    }
    void setAuto(bool on) override {
        autoMode = on;
        prefs.putBool("auto", autoMode);
        statusDue = true;
    }
    void setRainSkip(uint16_t hours) override {
        rainSkip.set(hours, wallClock.utc(), uptimeS());
        persistRainSkip();
        statusDue = true;
    }
    settings::Settings& settings() override { return cfg; }
    bool settingsChanged() override {
        applySettings();
        return saveSettings();
    }
    uint8_t infoLines(ui::Info page) override {
        if (page == ui::Info::Diagnostics) return 10;
        uint8_t n = 0;
        for (const sched::Program& p : schedule.programs) n += p.enabled ? 1 : 0;
        return n;
    }
    void infoLine(ui::Info page, uint8_t i, char* out, size_t cap) override {
        if (page == ui::Info::Programs) {
            for (uint8_t k = 0; k < sched::MAX_PROGRAMS; k++) {
                const sched::Program& p = schedule.programs[k];
                if (!p.enabled || i--) continue;
                if (p.ml) snprintf(out, cap, "%u z%u %02u:%02u %.1f L", k + 1, p.zone + 1, p.startMin / 60, p.startMin % 60, p.ml / 1000.0f);
                else snprintf(out, cap, "%u z%u %02u:%02u %u s", k + 1, p.zone + 1, p.startMin / 60, p.startMin % 60, p.seconds);
                return;
            }
            return;
        }
        switch (i) {
            case 0: snprintf(out, cap, "firmware %s", FW_VERSION); break;
            case 1: snprintf(out, cap, "up %u h %u min", uptimeS() / 3600, uptimeS() / 60 % 60); break;
            case 2: snprintf(out, cap, "radio %s", radioOk ? "ok" : "MISSING"); break;
            case 3: snprintf(out, cap, "link tx %u rx %u", lora.txCount, lora.rxCount); break;
            case 4: snprintf(out, cap, "retries %u lost %u", lora.retries, lora.failed); break;
            case 5: snprintf(out, cap, "log waiting %u", logOk ? datalog.backlog() : 0); break;
            case 6: snprintf(out, cap, "clock %s rtc %s", wallClock.valid ? "ok" : "NOT SET", rtcPresent ? "ok" : "none"); break;
            case 7:
                if (supplyMv) snprintf(out, cap, "supply %.2f V", supplyMv / 1000.0f);
                else snprintf(out, cap, "supply not measured");
                break;
            case 8: snprintf(out, cap, "i/o faults 0x%02X", ioFaults); break;
            case 9:
                if (::serviceWifi.active()) snprintf(out, cap, "wifi on, off in %us", (unsigned)::serviceWifi.secondsLeft(millis()));
                else snprintf(out, cap, "service wifi off");
                break;
        }
    }
    bool serviceWifi() override { return ::serviceWifi.active(); }
    bool setServiceWifi(bool on) override {
        if (on) return serviceWifiOn(SERVICE_WIFI_MINUTES);
        serviceWifiOff();
        return true;
    }
    void serviceWifiInfo(char* ssid, size_t ssidCap, char* pass, size_t passCap) override {
        snprintf(ssid, ssidCap, "%s", serviceSsid);
        snprintf(pass, passCap, "%s", SERVICE_WIFI_PASS);
    }
};
static PanelHost panelHost;
static ui::Ui panel(panelHost);
#ifdef PANEL_LCD
static Lcd lcd(PIN_LCD_CS, PIN_LCD_RESET, PIN_LCD_BACKLIGHT);
static RotaryEncoder knob(PIN_KNOB_A, PIN_KNOB_B, PIN_KNOB_SW);

static void pollPanel(uint32_t now) {
    static uint32_t lastTurn = 0, lastDraw = 0;
    knob.tick();
    if (int d = knob.getDelta()) {
        uint32_t dt = now - lastTurn;
        lastTurn = now;
        panel.turn(d, dt < 25 ? 5 : dt < 60 ? 2 : 1);
    }
    for (RotaryEncoder::Event e; (e = knob.getEvent()) != RotaryEncoder::Event::None;) {
        if (e == RotaryEncoder::Event::Click) panel.click();
        else panel.longPress();
    }
    if (now - lastDraw >= 100) {
        lastDraw = now;
        lcd.show(panel.render(), panel.backlight());
    }
}
#endif

static void printPanel() {
    const ui::Frame& f = panel.render();
    Serial.println("  +---------------------+");
    for (uint8_t r = 0; r < ui::ROWS; r++) Serial.printf("  |%-21s|%s\n", f.text[r], f.invert & (1u << r) ? " <" : "");
    Serial.println("  +---------------------+");
}

static void help() {
    Serial.println("commands (zones and sensors are numbered from 1):");
    Serial.println("  status | sensors | progs");
    Serial.println("  water <zone> <litres> [max_s]     dose by volume");
    Serial.println("  run <zone> <seconds>              timed run");
    Serial.println("  stop                              close everything, empty the queue");
    Serial.println("  clear [zone]                      clear fault lock (all zones if omitted)");
    Serial.println("  auto on|off                       enable/disable schedules");
    Serial.println("  time <utc_epoch> [tz_minutes]     set the clock by hand");
    Serial.println("  prog <n> <zone> <HH:MM> <litres> [days_hex=7F] [skip_above_pct=0]");
    Serial.println("  prog <n> off");
    Serial.println("  log [dump <n> | clear]            data log: state, last n records, erase");
    Serial.println("  set                               list all settings (limits, periods, timezone)");
    Serial.println("  set <key> [value]                 show or change one, e.g. set z3.max_run_s 900");
    Serial.println("  set json | set reset              export as JSON, back to defaults");
    Serial.println("  ui [turn <n> | click | long]      show the panel screen / work the knob from here");
    Serial.println("  wifi [on [minutes] | off]         service WiFi for a phone: status, log, settings, firmware upload");
#ifdef SIM
    Serial.println("  sim <zone> <ml_per_min>           simulated flow of a zone (0 = dead zone)");
    Serial.println("  hoa <zone> auto|hand|off          simulated valve switch");
#else
    Serial.println("  cal dry|wet                       store moisture calibration point (all connected sensors)");
    Serial.println("  k <sensor> <pulses_per_litre>     flow sensor calibration");
#endif
}

static void handleLine(const char* line) {
    char cmd[12] = "", s1[12] = "", s2[12] = "";
    float a = 0, b = 0, c = 0;
    int n = sscanf(line, "%11s %11s %11s %f %f %f", cmd, s1, s2, &a, &b, &c);
    int i1 = atoi(s1);
    float f2 = atof(s2);
    bool zoneOk = i1 >= 1 && i1 <= VALVE_COUNT;
    irr::Request r;
    r.zone = (uint8_t)(i1 - 1);
    r.source = SRC_CONSOLE;

    if (!strcmp(cmd, "ui")) {
        if (!strcmp(s1, "turn")) panel.turn(atoi(s2));
        else if (!strcmp(s1, "click")) panel.click();
        else if (!strcmp(s1, "long")) panel.longPress();
        printPanel();
    } else if (!strcmp(cmd, "wifi")) {
        if (!strcmp(s1, "on")) serviceWifiOn(atoi(s2) > 0 ? (uint16_t)constrain(atoi(s2), 1, 120) : SERVICE_WIFI_MINUTES);
        else if (!strcmp(s1, "off")) serviceWifiOff();
        else if (serviceWifi.active())
            Serial.printf("  service wifi on: network \"%s\", password \"%s\", http://192.168.4.1, %u connected, off in %u s\n", serviceSsid,
                          SERVICE_WIFI_PASS, serviceWifi.clients(), (unsigned)serviceWifi.secondsLeft(millis()));
        else Serial.println("  service wifi off (wifi on [minutes] to start it)");
    } else if (!strcmp(cmd, "set")) {
        handleSet(strstr(line, "set") + 3);
    } else if (!strcmp(cmd, "status")) {
        printStatus();
    } else if (!strcmp(cmd, "sensors")) {
        for (uint8_t ch = 0; ch < proto::SOIL_CHANNELS; ch++)
            Serial.printf("  soil %2u (zone %d): %7.0f mV  %5.1f %%\n", ch + 1, cfg.soilZone[ch], soilMv[ch], soilPct[ch]);
    } else if (!strcmp(cmd, "progs")) {
        printPrograms();
    } else if (!strcmp(cmd, "water") && zoneOk && n >= 3 && f2 > 0) {
        r.targetMl = (uint32_t)(f2 * 1000);
        r.maxS = n >= 4 ? (uint16_t)a : 0;
        Serial.printf("water zone %d %.1f L: reject code %u\n", i1, f2, (uint8_t)ctl.request(r));
    } else if (!strcmp(cmd, "run") && zoneOk && n >= 3 && f2 >= 1) {
        r.maxS = (uint16_t)f2;
        Serial.printf("run zone %d %u s: reject code %u\n", i1, r.maxS, (uint8_t)ctl.request(r));
    } else if (!strcmp(cmd, "stop")) {
        ctl.stopAll();
        valves.closeAll();
        Serial.println("stopped");
    } else if (!strcmp(cmd, "clear")) {
        ctl.clearFault(zoneOk ? (uint8_t)(i1 - 1) : irr::NONE);
        statusDue = true;
    } else if (!strcmp(cmd, "auto") && n >= 2) {
        autoMode = !strcmp(s1, "on");
        prefs.putBool("auto", autoMode);
        statusDue = true;
    } else if (!strcmp(cmd, "time") && n >= 2) {
        setClock(strtoul(s1, nullptr, 10), n >= 3 ? (int16_t)atoi(s2) : wallClock.tzMin, "console");
    } else if (!strcmp(cmd, "log")) {
        if (!logOk) {
            Serial.println("log not available");
        } else if (!strcmp(s1, "clear")) {
            datalog.clear();
            saveCursor(true);
            outboxBusy = false;
            Serial.println("log erased");
        } else if (!strcmp(s1, "dump")) {
            printLog((uint32_t)max(1, atoi(s2)));
        } else {
            Serial.printf("log: records %u..%u, next to upload %u, waiting %u, lost %u, unreadable %u, write errors %u\n",
                          datalog.oldest(), datalog.head(), datalog.cursor(), datalog.backlog(), datalog.dropped, datalog.corrupt,
                          datalog.writeErrors);
        }
    } else if (!strcmp(cmd, "prog") && i1 >= 1 && i1 <= sched::MAX_PROGRAMS && n >= 3) {
        // everything after "prog <n>"
        const char* rest = line;
        for (int skip = 0; skip < 2; skip++) {
            while (*rest == ' ') rest++;
            while (*rest && *rest != ' ') rest++;
        }
        const char* why = sched::parseProgram(rest, VALVE_COUNT, schedule.programs[i1 - 1]);
        if (why) {
            Serial.printf("prog: %s\n", why);
            return;
        }
        saveSchedule();
        printPrograms();
#ifdef SIM
    } else if (!strcmp(cmd, "sim") && zoneOk && n >= 3) {
        simRate[i1 - 1] = (uint32_t)f2;
    } else if (!strcmp(cmd, "hoa") && zoneOk && n >= 3) {
        const hoa::Pins& p = hoaPins[i1 - 1];
        simHoaLevels |= (uint16_t)((1u << p.hand) | (1u << p.automatic));
        if (!strcmp(s2, "hand")) simHoaLevels &= (uint16_t)~(1u << p.hand);
        else if (!strcmp(s2, "auto")) simHoaLevels &= (uint16_t)~(1u << p.automatic);
        else if (strcmp(s2, "off")) Serial.println("  position must be auto, hand or off; switch left in off");
#else
    } else if (!strcmp(cmd, "cal") && n >= 2) {
        bool dry = !strcmp(s1, "dry");
        for (uint8_t ch = 0; ch < soil.channels(); ch++) {
            float mv;
            if (!soil.readMilliVolts(ch, mv)) continue;
            (dry ? soil.calibration(ch).dryMv : soil.calibration(ch).wetMv) = mv;
            float v[2] = {soil.calibration(ch).dryMv, soil.calibration(ch).wetMv};
            char key[8];
            snprintf(key, sizeof(key), "cal%u", ch);
            prefs.putBytes(key, v, sizeof(v));
            Serial.printf("  soil %u %s = %.0f mV\n", ch + 1, dry ? "dry" : "wet", mv);
        }
        if (calReported) startCalReport();  // the server keeps the latest values
    } else if (!strcmp(cmd, "k") && i1 >= 1 && i1 <= FLOW_COUNT && f2 > 0) {
        char key[8];
        snprintf(key, sizeof(key), "k%u", i1 - 1);
        flow[i1 - 1].setPulsesPerLitre(f2);
        prefs.putFloat(key, f2);
        if (calReported) startCalReport();
#endif
    } else {
        help();
    }
}

// ----------------------------------------------------------------- main loop
static const char* eventName(irr::EventCode c) {
    static const char* n[] = {"?", "run started", "run finished", "RUN FAULT", "LEAK", "leak cleared"};
    return n[(uint8_t)c <= 5 ? (uint8_t)c : 0];
}

// An I/O chip stopped or started answering: console, event to the server, status flag.
static void setIoFault(uint8_t device, bool lost, const char* name) {
    const uint8_t bit = (uint8_t)(1u << device);
    if (lost == (bool)(ioFaults & bit)) return;
    ioFaults ^= bit;
    Serial.printf("[%u] %s: %s\n", uptimeS(), name, lost ? "NOT ANSWERING" : "answering again");
    sendEvent(proto::EV_IO, proto::NO_ZONE, device, lost ? 0 : 1, 0);
}

#ifdef HAVE_HOA
static void pollSwitches(uint32_t now) {
    static uint32_t last = 0;
    uint16_t levels = 0;
#ifdef SIM
    if (now - last < 50) return;
    last = now;
    levels = simHoaLevels;
    hoaSwitches.update(now, true, levels);
#else
    if (now - last < (hoaInputs.present() ? 50u : 1000u)) return;  // do not hammer a silent chip
    last = now;
    bool valid = hoaInputs.read(levels);
    hoaSwitches.update(now, valid, levels);
    setIoFault(proto::IO_SWITCH_INPUTS, !hoaSwitches.readable(), "valve switch inputs");
#endif
    hoaManual = hoaSwitches.manualMask();
    hoaLockout = hoaSwitches.lockoutMask();
    hoa::Change c;
    while (hoaSwitches.popChange(c)) {
        Serial.printf("[%u] zone %u switch: %s%s\n", uptimeS(), c.zone + 1, hoa::positionName(c.position),
                      c.contactFault ? "  (BOTH CONTACTS CLOSED: check the wiring)" : "");
        sendEvent(proto::EV_HOA, c.zone, (uint8_t)c.position | (c.contactFault ? proto::HOA_CONTACT_FAULT : 0), 0, 0);
    }
    uint8_t zone;
    uint32_t seconds;
    while (hoaSwitches.popHandAlarm(zone, seconds)) {
        Serial.printf("[%u] zone %u switch LEFT IN HAND for %u min\n", uptimeS(), zone + 1, seconds / 60);
        sendEvent(proto::EV_HAND_ALARM, zone, 0, seconds, 0);
    }
}
#endif

#ifndef SIM
// Supply voltage for telemetry, and the current step when valve outputs change.
static void pollSupply(uint32_t now) {
    static uint32_t last = 0;
    if (!inaFitted || now - last < (ina.present() ? 200u : 2000u)) return;
    last = now;
    Ina219::Reading r;
    bool ok = ina.read(r);
    setIoFault(proto::IO_CURRENT_SENSOR, !ina.present(), "INA219");
    if (!ok) {
        if (!ina.present()) supplyMv = 0;
        return;
    }
    supply = r;
    supplyMv = (uint16_t)constrain(r.busMv, 0, 65535);
    uint8_t mask = 0;
    for (uint8_t i = 0; i < VALVE_COUNT; i++)
        if (valves.isOpen(i)) mask |= (uint8_t)(1u << i);
    // Over range means more than the shunt can measure: certainly too much.
    power::Verdict v = currentCheck.update(now, mask, r.overflow ? INT16_MAX : r.currentMa, hoaManual != 0);
    if (v != power::Verdict::Low && v != power::Verdict::High) return;
    const bool high = v == power::Verdict::High;
    Serial.printf("[%u] VALVE CURRENT %s: step %d mA with outputs 0x%02X (limits %d..%d mA per valve)%s\n", uptimeS(),
                  high ? "TOO HIGH" : "too low", (int)currentCheck.deltaMa(), currentCheck.judgedMask(), (int)cfg.valveMinMa,
                  (int)cfg.valveMaxMa, high ? ", stopping" : " (broken wire or dead coil?)");
    sendEvent(proto::EV_VALVE_CURRENT, ctl.activeZone(), high ? 2 : 1, (uint32_t)currentCheck.deltaMa(), currentCheck.judgedMask());
    if (high) {
        ctl.stopAll();
        valves.closeAll();
    }
}
#endif

static void applyValves() {
    uint8_t want = ctl.valveMask();
    for (uint8_t i = 0; i < VALVE_COUNT; i++) {
        bool on = want & (1u << i);
        // ValveBank's own time limit is a second, independent cap on top of the controller's.
        if (on && !valves.isOpen(i)) valves.open(i, (uint32_t)(cfg.zone[i].maxRunS + 60) * 1000UL);
        if (!on && valves.isOpen(i)) valves.close(i);
    }
    valves.tick();
#if PIN_VALVE_HEARTBEAT >= 0
    // Valve-rail watchdog: the rail is powered only while this toggles, and it
    // toggles only while a valve should be open. Runs from controlTick (loop and
    // service WiFi transfers) and never from a timer, so frozen firmware cuts it.
    static bool beat = false;
    beat = valves.anyOpen() ? !beat : false;
    digitalWrite(PIN_VALVE_HEARTBEAT, beat);
#endif
#ifdef VALVES_ON_EXPANDER
    setIoFault(proto::IO_VALVE_EXPANDER, !valves.driverOk(), "valve expander");
#endif
}

// Flow counting, irrigation core, safety checks and valve outputs. Runs every
// pass of loop(), and from the service WiFi during long transfers.
static void controlTick(uint32_t now) {
#ifdef SIM
    simTick();
#else
    for (auto& f : flow) f.update();
#endif

    irr::Inputs in;
    in.nowMs = now;
    for (uint8_t s = 0; s < FLOW_COUNT && s < irr::MAX_FLOW; s++) in.flowMl[s] = flowMl(s);
#ifdef HAVE_HOA
    pollSwitches(now);
#endif
    in.manualMask = hoaManual;
    in.lockoutMask = hoaLockout;
    ctl.tick(in);
    applyValves();
#ifndef SIM
    pollSupply(now);
#endif
}

void setup() {
#if PIN_VALVE_HEARTBEAT >= 0
    pinMode(PIN_VALVE_HEARTBEAT, OUTPUT);
    digitalWrite(PIN_VALVE_HEARTBEAT, LOW);
#endif
#ifndef SIM
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, I2C_FREQ_HZ);
#endif
    bool valvesOk = valves.begin();  // outputs off before anything else
    Serial.begin(115200);
    delay(300);
    Serial.printf("\n=== smart-veggies node %s%s ===\n", FW_VERSION,
#ifdef SIM
                  " [SIMULATED SENSORS]"
#else
                  ""
#endif
    );
#ifdef LINK_KEY_IS_DEFAULT
    Serial.println("WARNING: default LINK_KEY in use. Create include/secrets.h before deploying.");
#endif
#ifdef SERVICE_WIFI_PASS_IS_DEFAULT
    Serial.println("WARNING: default SERVICE_WIFI_PASS in use. Set your own in include/secrets.h before deploying.");
#endif
    snprintf(serviceSsid, sizeof(serviceSsid), "%s-%02u", SERVICE_WIFI_SSID, NODE_ADDRESS);
    WiFi.mode(WIFI_OFF);
#ifdef VALVES_ON_EXPANDER
    Serial.printf("valves: MCP23017 at 0x%02X %s\n", VALVE_MCP23017_ADDR,
                  valvesOk ? "found" : "NOT ANSWERING: no valve can open until it does");
#else
    (void)valvesOk;
#endif
    prefs.begin("node", false);
    autoMode = prefs.getBool("auto", true);
    cmdCounter = prefs.getUInt("counter", 0);
    wallClock.tzMin = prefs.getShort("tz", 0);
    prefs.getBytes("progs", schedule.programs, sizeof(schedule.programs));
    loadSettings();
    savedRainSkip = prefs.getUInt("rainskip", 0);
    rainSkip.restore(savedRainSkip);
    if (ctl.config().masterValve == irr::NONE) valves.setExclusive(true);

    savedCursor = prefs.getUInt("logcur", 0);
    logOk = logStore.begin();  // first boot formats the filesystem: a few seconds
    if (logOk) {
        datalog.begin(savedCursor);
        Serial.printf("log: %u records stored, %u waiting to upload\n", datalog.head() - datalog.oldest(), datalog.backlog());
    } else {
        Serial.println("log: filesystem NOT available, data will only be sent live");
    }

#ifdef SIM
    simBegin();
#else
#if defined(HAVE_HOA)
    Serial.printf("valve switches: MCP23017 at 0x%02X %s\n", HOA_MCP23017_ADDR,
                  hoaInputs.begin() ? "found" : "NOT ANSWERING: every switch is treated as auto");
#endif
    inaFitted = ina.begin();
    Serial.println(inaFitted ? "INA219 found: supply voltage and valve current are checked"
                             : "INA219 not found: no supply voltage, no valve current check");
    rtcPresent = rtc.probe();
    uint32_t rtcEpoch = 0;
    if (rtcPresent && rtc.read(rtcEpoch)) {
        wallClock.set(rtcEpoch);
        Serial.printf("RTC: clock restored, %u UTC (tz %+d min)\n", rtcEpoch, wallClock.tzMin);
    } else {
        Serial.println(rtcPresent ? "RTC: found but time not set (new chip or flat coin cell)" : "RTC: DS3231 not found");
    }
    for (uint8_t i = 0; i < FLOW_COUNT; i++) flow[i].begin(flowPins[i], FLOW_PULSES_PER_LITRE);
#if PIN_SENSOR_POWER >= 0
    pinMode(PIN_SENSOR_POWER, OUTPUT);
    digitalWrite(PIN_SENSOR_POWER, HIGH);  // always on for now; duty-cycling later (PLAN 4.6)
    delay(200);                            // capacitive sensors settle
#endif
#ifdef SOIL_NO_FALLBACK_ADC
    soil.begin(adsAddresses, sizeof(adsAddresses), nullptr, 0);
#else
    soil.begin(adsAddresses, sizeof(adsAddresses), adcPins, sizeof(adcPins));
#endif
    loadCalibration();
    probes.begin();
    probes.setWaitForConversion(false);
    probes.requestTemperatures();
#if PIN_DHT >= 0
    dht.setup(PIN_DHT, DHTesp::DHT11);
#endif
    Serial.printf("soil channels: %u (%s), DS18B20 probes: %u\n", soil.channels(), soil.usingAds() ? "ADS1115" : "ESP32 ADC",
                  probes.getDeviceCount());
#endif

    radioOk = radio.begin();
    Serial.println(radioOk ? "E32 radio found" : "E32 radio NOT found: running without link");
    lora.setRetry(LINK_RETRY_MS, LINK_ATTEMPTS);

#ifdef PANEL_LCD
    lcd.begin();
    knob.begin();
#endif
    // frozen firmware -> reset -> valves.begin() closes everything
#if ESP_IDF_VERSION_MAJOR >= 5
    esp_task_wdt_config_t wdt = {};
    wdt.timeout_ms = 15000;
    wdt.idle_core_mask = 0;
    wdt.trigger_panic = true;
    esp_task_wdt_reconfigure(&wdt);  // the core already started the watchdog
#else
    esp_task_wdt_init(15, true);
#endif
    esp_task_wdt_add(nullptr);
    sendEvent(proto::EV_BOOT, proto::NO_ZONE, (uint8_t)esp_reset_reason(), 0, 0);
    help();
}

void loop() {
    esp_task_wdt_reset();
    static uint32_t lastSensors = 0, lastTelemetry = 0, lastStatus = 0;
    uint32_t now = millis();

    controlTick(now);
    irr::Event e;
    while (ctl.popEvent(e)) {
        Serial.printf("[%u] %s: zone/sensor %u detail %u  %.2f L  %u s\n", uptimeS(), eventName(e.code), e.zone + 1, e.detail,
                      e.a / 1000.0f, e.b);
        sendEvent((uint8_t)e.code, e.zone, e.detail, e.a, e.b);
    }

    runSchedules();
    pollLink();
    rainSkipActive();  // lets an expired or newly dated skip reach NVS
    persistRainSkip();

    if (now - lastSensors >= 10000 || lastSensors == 0) {
        lastSensors = now ? now : 1;
        readSensors();
    }
    if (now - lastTelemetry >= (uint32_t)cfg.telemetryS * 1000UL) {  // sampled into the log, link or no link
        lastTelemetry = now;
        sendTelemetry();
    }
    if (radioOk && !lora.pending() && (statusDue || now - lastStatus >= (uint32_t)cfg.statusS * 1000UL)) {
        statusDue = false;
        lastStatus = now;
        sendStatus();
    }
    pumpOutbox();
    pumpCalReport(now);

    serviceWifi.poll(now);
    if (serviceWifi.restartDue(millis())) {  // new firmware stored: valves shut, upload position saved, restart
        ctl.stopAll();
        valves.closeAll();
        saveCursor(true);
        Serial.println("firmware updated over service wifi, restarting");
        Serial.flush();
        ESP.restart();
    }

    panel.tick(now);
#ifdef PANEL_LCD
    pollPanel(now);
#endif
    if (const char* line = console.poll()) handleLine(line);
    delay(5);
}
