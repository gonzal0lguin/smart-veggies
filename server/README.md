# Server stack

Runs on the Raspberry Pi 4 (64-bit OS, booting from SSD): Mosquitto, Home
Assistant, InfluxDB, Grafana and `garden-brain` (our own service: data logging
by bed/zone, garden map, forecast-based recommendations).

Status: the compose file and the MQTT path have not been run end to end yet.
`garden-brain` was only checked in demo mode.

## First start

```bash
cp .env.example .env                 # set every password/token
touch mosquitto/passwd
docker compose run --rm mosquitto mosquitto_passwd -b /mosquitto/config/passwd garden '<MQTT_PASSWORD from .env>'
docker compose up -d
```

Then:

1. **Home Assistant** at `http://<pi>:8123`: Settings → Devices & services → add
   **MQTT**, broker `127.0.0.1`, port 1883, user `garden`. The gateway announces
   its entities by itself (device "Garden node1").
2. **Grafana** at `http://<pi>:3000`: add an InfluxDB data source, query language
   Flux, URL `http://influxdb:8086`, organisation `garden`, bucket `garden`, token
   from `.env`. Measurements: `soil` (tags bed, zone, sensor), `soil_temp`, `air`,
   `water_today`, `watering`, `power`.
3. **Garden map** at `http://<pi>:8080`. To show it inside Home Assistant, add a
   "Webpage" card pointing at that URL.
4. Put the same MQTT user/password and the Pi's address in the gateway's
   `firmware/include/secrets.h`.

## garden.yaml

Describes beds, zones, which moisture sensor sits where and what is planted.
Edit it when you plant or move something, then `docker compose restart garden-brain`.
Setting `site.latitude/longitude` enables the forecast; the coordinates are sent
only to Open-Meteo. Every three hours `garden-brain` then publishes (retained)
`garden/brain/forecast` (rain expected in the next 24 h, ET0, yesterday / today /
tomorrow and the next 24 hourly values) and `garden/brain/recommendation`
(`action`, the numbers behind it, and `auto_applied`). Both are archived, so
later analysis sees the forecast as it was when the decision was taken.
`FORECAST_URL` replaces the Open-Meteo address (the smoke test points it at a file).

## Without hardware

```bash
python3 garden-brain/brain.py --demo          # map with fake data, no broker (needs PyYAML)
pip install paho-mqtt
python3 tools/fake_node.py --user garden --password '<...>' --fast   # pretend node + gateway
mosquitto_pub -u garden -P '<...>' -t garden/node1/cmd -m '{"cmd":"water","zone":1,"litres":2}'
# node settings by name (same keys as `set` on the node console); the value in
# force is published, retained, on garden/node1/config/<key>
mosquitto_pub -u garden -P '<...>' -t garden/node1/cmd -m '{"cmd":"set","key":"z1.max_run_s","value":900}'
```

## Remote access and backups

Install Tailscale on the Pi for access from outside (no port forwarding).
Back up nightly, to another disk or machine: the folder `data/` (raw archive, see
below) and the docker volumes `ha-config`, `influx-data` and `grafana-data`.

## Data

Design: [../docs/PLAN.md](../docs/PLAN.md) section 12.

- `data/archive/<year>/<date>.jsonl` — every `garden/#` message as received, one
  JSON object per line (`rx` arrival time, `topic`, `data`). Written by
  `garden-brain`; this is the permanent record and is git-ignored.
- InfluxDB bucket `garden` — the same telemetry and watering events, tagged by
  bed and zone, for Grafana.
- Tables for analysis or model training:

  ```bash
  python3 tools/export_dataset.py data/archive out/ [--from 2026-11-01] [--to 2026-12-01]
  # -> out/telemetry.csv, out/events.csv (sorted by the node's time, de-duplicated),
  #    out/weather.csv (one row per forecast fetch), out/recommendations.csv
  ```

Data the node stored during an outage arrives later on
`garden/<node>/telemetry/backfill` and `.../event/backfill`: it is archived and
written to InfluxDB with its original timestamp, but does not change the live
values on the map or in Home Assistant.
