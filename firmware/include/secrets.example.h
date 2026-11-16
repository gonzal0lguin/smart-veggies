#pragma once
// Copy to include/secrets.h (git-ignored) and fill in.

// Shared by node and gateway: authenticates commands over LoRa. Any string,
// 16+ random characters. Both boards must be built with the same value.
#define LINK_KEY "replace-with-16+-random-chars"

// Node only: password of the service WiFi the node raises on request (firmware
// upload, settings). 8 to 63 characters. Whoever knows it and stands next to
// the box while that network is on can replace the firmware.
#define SERVICE_WIFI_PASS "replace-with-8+-chars"

// Gateway only
#define WIFI_SSID "your-wifi"
#define WIFI_PASS "your-wifi-password"
#define MQTT_HOST "192.168.1.10"   // the Raspberry Pi
#define MQTT_PORT 1883
#define MQTT_USER "garden"
#define MQTT_PASS "replace-me"
#define TZ_OFFSET_MINUTES 0        // local time = UTC + this (fixed; for daylight saving set the dst.* rule on the node)
