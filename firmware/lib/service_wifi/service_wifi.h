#pragma once
// Service WiFi: the node raises its own access point for a few minutes so a
// phone or laptop standing next to the box can read the status, download the
// data log, change settings and upload new firmware. The garden has no WiFi
// coverage and firmware cannot travel over LoRa, so this is the update path.
//
//   join the network (name and password are printed on the console and shown
//   on the display)  ->  http://192.168.4.1
//
// It is off unless switched on from the panel menu or the console (`wifi on`),
// and switches itself off when nobody has used it for a while. Everything it
// shows or changes goes through Host, so this module knows nothing about the
// rest of the firmware. ESP32 only.
#ifdef ARDUINO
#include <Arduino.h>
#include <WebServer.h>
#include <WiFi.h>

#include "service_window.h"

namespace svc {

struct Host {
    virtual ~Host() {}
    virtual void status(Print& out) = 0;                    // same text as the console `status`
    virtual void settingsJson(Print& out) = 0;              // every key
    // Apply and store. Returns nullptr when done, otherwise what is wrong; `note`
    // (may stay empty) is extra information shown either way.
    virtual const char* importSettings(const char* json, char* note, size_t noteCap) = 0;
    virtual void programsText(Print& out) = 0;              // "<n>: <program>" per line, all 12
    // Lines as written by programsText (only those listed change). nullptr =
    // saved, otherwise why nothing was changed.
    virtual const char* importPrograms(const char* text, char* err, size_t errCap) = 0;
    virtual void logCsv(Print& out, uint32_t lastN) = 0;
    virtual uint32_t logRecords() = 0;
    virtual void stopWatering() = 0;                        // close every valve now
    virtual void keepAlive() = 0;                           // called during long transfers (task watchdog)
    virtual const char* version() = 0;
};

class ServiceWifi {
   public:
    ServiceWifi(Host& host, const char* ssid, const char* password) : host_(host), ssid_(ssid), pass_(password), server_(80) {}

    bool start(uint32_t nowMs, uint16_t minutes);
    void stop();
    void poll(uint32_t nowMs);

    bool active() const { return window_.active(); }
    uint32_t secondsLeft(uint32_t nowMs) const { return window_.secondsLeft(nowMs); }
    const char* ssid() const { return ssid_; }
    const char* password() const { return pass_; }
    uint8_t clients() const { return active() ? WiFi.softAPgetStationNum() : 0; }
    // Set after a successful upload: the caller restarts the node.
    bool restartDue(uint32_t nowMs) const { return restartAt_ && (int32_t)(nowMs - restartAt_) >= 0; }
    const char* lastUpdateError() const { return updateError_; }

   private:
    void routes();
    void page();
    void uploadChunk();
    void uploadDone();

    Host& host_;
    const char* ssid_;
    const char* pass_;
    WebServer server_;
    Window window_;
    bool routesSet_ = false;
    bool uploading_ = false;
    uint32_t now_ = 0, restartAt_ = 0;
    char updateError_[48] = "";
};

}  // namespace svc
#endif  // ARDUINO
