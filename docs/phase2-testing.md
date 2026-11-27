# Phase 2/3 software — what exists and how to prove it on hardware

Everything here was written before any hardware was available. Verified so far:
all firmwares compile, and the pure logic passes 58 unit tests on the PC
(`pio test -e native`): frame codec, message codecs, command authentication,
irrigation core, scheduler, clock maths, data log. The server side passes a smoke
test against a fake node (`server/tests/smoke_test.py`). **Nothing has run on an
ESP32 yet**: no radio link, no real gateway, no flash filesystem, and the full
docker stack has never been started.

Do the Phase 1 bench tests first ([phase1-bringup.md](phase1-bringup.md)); they
can change constants used here.

## Step 1 — node simulator on a bare ESP32 (needs only one board, no wiring)

`cd firmware && pio run -e node-sim -t upload -t monitor`

| Check | Expected | OK? |
|---|---|---|
| `water 1 2` | run started → finished, about 2.0 L in about 120 s | |
| `water 1 1`, `water 2 1`, `water 3 1` quickly | run one after another, never two valves open (`status`) | |
| `sim 2 0` then `water 2 1` | RUN FAULT (no flow) after ~30 s, zone 2 locked; `clear 2` unlocks | |
| `sim 3 15000` then `water 3 5` | RUN FAULT (burst) within ~15 s | |
| `run 4 30` | timed run stops at 30 s | |
| `stop` during a run | valve closes at once | |
| `time <epoch>` then `prog 1 1 HH:MM 1` for two minutes ahead | program fires once at that minute | |
| `auto off`, repeat the program | skipped | |
| press EN during a run | board resets, no valve output comes back on | |
| `set` | lists every setting with its allowed range | |
| `set z1.max_run_s 20` then `run 1 60` | run stops at 20 s (time limit); `set` marks the key with `*` | |
| `set z1.max_run_s 0`, `set z1.min_ml_min 9000` | both refused (range / inconsistent), value unchanged | |
| `set telemetry_s 10`, press EN | still 10 s after the reboot; `set reset` restores 60 | |
| `set tz.std_min 60`, `set dst.minutes 60`, `time 1774745940` | `status`: 01:59 standard time; a minute later 03:00 summer time (EU rule, 29 March 2026) | |
| `time 1792889940` | 02:59 summer time, a minute later 02:00 standard time (25 October 2026) | |
| `hoa 2 hand` | `zone 2 switch: hand`; flow 1 counts up with no run and no leak alarm; `status` shows `2=hand` | |
| `hoa 2 auto`, then `hoa 1 off` and `water 1 1` | request refused; `hoa 1 off` during a run stops it at once | |
| `ui` | the panel's home screen: clock, six zones, today's litres | |
| `ui click`, `ui click` (Manual run), `ui turn 3`, `ui click` | `zone 1 started` on the screen; the run appears in `status` | |
| `ui long` on the home screen during a run | valve closes, `all valves closed` | |
| `ui click`, `ui turn 7`, `ui click`, pick a key, `ui click`, `ui turn -5`, `ui click` | `saved`; `set` shows the new value marked `*` | |
| `ui click`, `ui turn 6`, `ui click` (Programs), `ui click` (program 1), `ui click` (ON), `ui turn 6` (Save), `ui click` | `program 1 saved`; the console prints `prog 1: zone 1 at 06:00 days 0x7F  2.0 L ...`; still there after pressing EN (`progs`) | |
| `set hand_alarm_min 1`, `hoa 3 hand`, wait | `LEFT IN HAND for 1 min`, repeated every minute until `hoa 3 auto` | |

Zone/sensor numbers in the console start at 1. `help` lists everything.

## Step 2 — node ⇄ gateway over LoRa (two boards, two E32)

1. `cp include/secrets.example.h include/secrets.h`, set `LINK_KEY` (same for
   both boards), WiFi and MQTT. Rebuild **both** firmwares.
2. Server: follow [../server/README.md](../server/README.md) (or just Mosquitto).
3. Flash `node-sim` (or `node`) and `gateway`.

| Check | Expected | OK? |
|---|---|---|
| `mosquitto_sub -v -t 'garden/#'` | telemetry every 60 s, status retained, gateway status | |
| Node boot | `boot` event; within ~30 s node prints `clock set` | |
| `{"cmd":"water","zone":1,"litres":2,"id":"t1"}` to `garden/node1/cmd` | `cmd/result` ok with id t1; run_started / run_finished events | |
| Same command with zone 9 | result invalid | |
| Command to a locked zone | result rejected, detail locked | |
| Gateway built with a different `LINK_KEY` | node prints "bad MAC", result bad_auth, nothing waters | |
| Power-cycle the gateway, send a command | still accepted (counter resync) | |
| Node unplugged, send a command | result no_answer after the retries | |
| `{"cmd":"rain_skip","hours":24}`, then press EN on the node | `status` still shows `rain skip for another 23.x h` after the reboot | |
| Home Assistant | device "Garden node1" appears with soil, zone and button entities | |
| Garden map `http://<pi>:8080` | beds show live values | |

## Step 3 — real sensors and valves (after Phase 1)

Flash `node`. `cal dry` / `cal wet` for the moisture sensors, `k <sensor> <pulses/L>`
with the value measured in the flow test, then repeat the watering checks of
step 1 with real water, including closing the tap mid-run (no-flow fault) and
opening a line end (burst fault). Tune the zone limits to the measured zone
flow with `set z<n>.nominal_ml_min`, `min_ml_min`, `max_ml_min` (no rebuild
needed; `set` lists everything), and place the moisture channels with
`set s<n>.zone <zone>`.

### Step 2b — settings from the server (same two boards)

Publish on `garden/node1/cmd` (e.g. `mosquitto_pub -t garden/node1/cmd -m '...'`)
and watch `mosquitto_sub -v -t 'garden/node1/#'`:

1. `{"cmd":"get","key":"telemetry_s","id":"g1"}` → `cmd/result` ok, and
   `garden/node1/config/telemetry_s` = `60` (retained).
2. `{"cmd":"set","key":"z1.max_run_s","value":900,"id":"s1"}` → ok;
   `config/z1.max_run_s` = `900`; the node console shows `remote set ...` and
   `set z1.max_run_s` shows 900 after a reset.
3. `{"cmd":"set","key":"z1.max_run_s","value":5,"id":"s2"}` → `ok:false`,
   detail `out_of_range`; the retained value stays 900.
4. `{"cmd":"get","key":"no.such","id":"g2"}` → detail `unknown_key`, no
   config topic.
5. A setting that clashes with others (e.g. `z1.max_run_ml` below
   `prime_ml`) → detail `inconsistent`, nothing changes.
6. Power the node off, send a `set`: `no_answer` after the retries; power on,
   send it again: ok.
7. Calibration: after a node reset, within a minute of the first telemetry,
   retained `config/cal.s0.dry_mv`, `cal.s0.wet_mv` … and `cal.f0.ppl_x100`
   appear (one per second) and match `cal` / `k` on the node console.
   `{"cmd":"get","key":"cal","id":"c1"}` → ok, and they are sent again.

| Check | Result |
|---|---|
| get / set / retained value | |
| out of range, unknown key, clash refused | |
| survives node reset | |
| calibration topics after boot and on `get cal` | |

## Step 4 — DS3231 clock (when the module arrives)

Wire it to I2C (SDA 21, SCL 22, 3.3 V), coin cell fitted, flash `node`.

| Check | Expected | Result |
|---|---|---|
| Boot with a new chip | `RTC: found but time not set` | |
| `time <utc_epoch> <tz_minutes>` on the console | `clock set from console … RTC updated` | |
| `status` | correct local date/time, `RTC ok, box <temp> C` | |
| Unplug power for a minute, plug back in | `RTC: clock restored`, time and timezone correct | |
| Same with the gateway off | a program set with `prog` still starts on time | |
| Gateway time sync | `clock set from gateway … RTC updated` | |
| After a week | drift under a few seconds (compare with `status`) | |

## Step 5 — data log and backfill (two boards, gateway + broker running)

The node stores telemetry and events on its internal flash and uploads them when
the gateway acknowledges (PLAN section 12.1). The first boot formats the
filesystem and takes a few seconds longer. Works with `node-sim` too.

| Check | Expected | OK? |
|---|---|---|
| First boot | `log: 0 records stored`, no reset loop | |
| `status` after a few minutes | `log: 0 waiting to upload`, stored count rising | |
| `log dump 5` | CSV lines `seq,T,<utc>,…` and `seq,E,…` with plausible values | |
| Unplug the gateway for 15 min, water a zone meanwhile | node prints `no acknowledgement, keeping data in the log` once; `status` shows the backlog growing | |
| Plug the gateway back in | `link: back, N records to upload`; backlog falls to 0, about one record every 3–4 s | |
| `mosquitto_sub -v -t 'garden/#'` during catch-up | old samples and the watering events arrive on `…/backfill` topics with their original `t` | |
| Garden map / Home Assistant during catch-up | current values are not replaced by old ones | |
| Gateway running but broker stopped for 10 min | same behaviour: nothing lost | |
| Reset the node during catch-up | resumes; at most a few records repeated, none missing | |
| Send a `water` command during catch-up | accepted within a few seconds | |
| `server/data/archive/…jsonl` afterwards, then `tools/export_dataset.py` | no gap in `telemetry.csv` across the outage | |
| Node with no clock (no RTC, gateway off) | telemetry not logged (`status`: stored count only rises with events) | |
| After a week | `status`: flash use steady, `lost 0`; `log` shows no write errors | |

## Step 6 — relays on the MCP23017 expander (when the module arrives)

Wire the expander to I2C (SDA 21, SCL 22, 3.3 V, address jumpers to GND = 0x20),
relay inputs to GPA0–GPA5, **each with a 10 k pull resistor to its off level**
(3.3 V for an active-low relay board). Uncomment `VALVE_MCP23017_ADDR` in
`include/config.h`, then `./scripts/test.sh valves`.

| Check | Expected | OK? |
|---|---|---|
| Power-up, EN reset, flashing | no relay clicks | |
| `status` | `MCP23017 at 0x20: ok, bus errors 0, restored 0` | |
| `on 1 5`, `cycle` | same behaviour as on GPIOs | |
| Unplug the expander's 3.3 V while a relay is on | relay drops; `status`: NOT ANSWERING | |
| Plug it back within the time limit | relay comes back on within about a second; `restored 1` | |
| Unplug SDA, `on 2 5` | nothing switches, `status`: NOT ANSWERING; after reconnecting everything is off | |
| Boot with the expander missing | no crash; `on` does nothing | |
| Flash `node` (same `config.h`), `water 1 1` with the expander unplugged | run ends in a no-flow fault, `status` shows `valve expander: NOT ANSWERING` | |
| Relay coil switching next to the I2C wires for an hour (`cycle` repeatedly) | `bus errors` stays 0 or very low | |

## Step 7 — supply monitor and valve switches (when the parts arrive)

INA219 module in the supply line before the valve rail (I2C address 0x40).
Switches: one HAND-OFF-AUTO switch per valve with a second pole for sensing
(common to GND, HAND throw and AUTO throw to two inputs of a second MCP23017 at
0x21; wiring in `firmware/lib/hoa/hoa.h`). Uncomment `HOA_MCP23017_ADDR` in
`include/config.h`, then `./scripts/test.sh io`.

| Check | Expected | OK? |
|---|---|---|
| Boot | `INA219 at 0x40: found`; the voltage line matches a multimeter within ~0.1 V | |
| `on 1 5` with a valve connected | `valve step ... mA: ok`. Write the step down: ______ mA | |
| `on 1 5` with the valve wire pulled off | `TOO LOW`. Write the step down (relay only): ______ mA | |
| Compare the two steps with the limits | `valve_min_ma` (default 100) must lie between them; change it with `set` on the node if not | |
| Each switch through HAND, OFF, AUTO | one line per change with the right zone; no extra lines while the lever moves | |
| Unplug the switch expander | `NOT READABLE` after about 3 s; positions return when it is plugged back | |
| Flash `node`, switch 1 to HAND with water on | valve opens with no firmware involved; `status`: `1=hand`; no leak alarm; server gets a `hoa` event | |
| Switch 1 to OFF, `water 1 1` | refused; valve stays shut | |
| `water 2 1` with valve 2's wire pulled off | `VALVE CURRENT too low` on the console and a `valve_current` event, before the no-flow fault | |
| Unplug the INA219 while the node runs | `INA219: NOT ANSWERING`, an `io` event, status `io_fault`; watering still works | |
| ESP32 held in reset, switch 3 to HAND | valve 3 opens (hand operation needs no firmware) | |

## Step 8 — display and knob (when the parts arrive)

ST7920 128x64 in serial mode (PSB to GND): E → GPIO 18, R/W → 23, RS → 19;
knob A/B/switch → 26/32/13 (other side to GND). These are the breadboard relay
pins, so the relays must already be on the expander (Step 6).
`./scripts/test.sh panel` first, then uncomment `UI_LCD` in `include/config.h`
and flash `node`.

| Check | Expected | OK? |
|---|---|---|
| `panel` test: text | six sharp lines, full width (`0123456789ABCDEFGHIJK` complete) | |
| `panel` test: knob | one click = one step in the right direction, no jumps when spun; click and long press reported | |
| Display in direct sun | readable | |
| `node`: home screen | same content as `ui` on the console, updates as zones change | |
| Manual run from the knob | starts; long press on the home screen stops it | |
| Change a setting from the knob | `saved`, survives a reboot | |
| Edit a program from the knob (start time, litres, days) | `program n saved`; `progs` shows the same; survives a reboot | |
| Leave a menu open for a minute | returns to the home screen | |
| Watering while the knob is used | flow counting and the link are not disturbed (litres still right) | |

## Step 9 — service WiFi and firmware upload (one board, a phone or laptop)

Works on `node-sim`, so it can be tried before any other hardware arrives.

1. Console: `wifi on`. The network name (`veggies-node-01`) and password are
   printed. With the display fitted: Menu → Service WiFi shows the same.
2. Join that network with a phone, open `http://192.168.4.1`. Expected: the
   status block refreshes every 5 s and matches the console `status`.
3. `water 1 2`, then press **Stop all watering** on the page: the run ends.
4. Settings: change `telemetry_s` in the text box, Save. Expected "settings
   saved"; `set telemetry_s` on the console shows the new value and it survives
   a reset. A value outside its range is reported as skipped; broken JSON is
   refused and nothing changes.
4b. Programs: the box lists all 12 (`n: off` when unused). Change one line to
   `1: 1 06:30 2.5 3E 60`, Save. Expected "programs saved", and `progs` on
   the console shows zone 1 at 06:30, 2.5 L, Monday to Friday, skip above
   60 %; it survives a reset. A wrong line (e.g. zone 9) is refused with its
   line number and no program changes.
5. Data log: download "last day". Expected a CSV with the same lines as
   `log dump`. Start `water 1 5` and download "everything" meanwhile: the run
   must still end at its target (the irrigation core keeps running during
   transfers).
6. Firmware: build (`pio run -e node-sim`), upload
   `.pio/build/node-sim/firmware.bin` from the page during a watering run.
   Expected: valves close, progress to 100 %, the node restarts into the new
   build (boot event), settings, programs and the log are still there.
7. Upload a file that is not firmware (any other file): expected "update
   FAILED", the node keeps running the old firmware without a restart.
8. Leave everything alone: the network disappears 10 minutes after the last
   use (`SERVICE_WIFI_MINUTES`); an open status page does not keep it up.
9. With the radio fitted: telemetry and commands keep working while the
   WiFi is on. Note the supply current with WiFi on (INA219, `status`).

| Check | Result |
|---|---|
| Page loads, status matches | |
| Settings change stored, bad input refused | |
| Programs edited, bad line refused | |
| Log download complete, run not disturbed | |
| Firmware upload + restart, data kept | |
| Bad file refused | |
| Switches itself off | |

## Known limitations (deliberate, to do next)

- **Clock**: DS3231 support is written but untested (see Step 4). Without the
  chip, schedules wait after a power cut until the gateway has set the clock.
- Daylight saving needs the rule entered once on the node (`set tz.std_min`,
  `set dst.minutes 60`, `dst.start_*` / `dst.end_*`; the default rule is the EU
  one). Without it the offset is the fixed one from the gateway's `secrets.h`.
  A program inside the skipped hour does not run that day; one inside the
  repeated hour runs twice.
- Settings from the server (Step 2b) have only run against the fake node in
  the smoke test, never between two boards. One key per command; garden-brain
  does not send settings on its own.
- Radio collisions (node telemetry vs. a command) are only handled by retrying.
  `LINK_RETRY_MS` must be set from the air rate chosen in the range test.
- Service WiFi (Step 9) is compile-checked only; only its time-out logic is
  tested on the PC. It is protected by the network password alone
  (`SERVICE_WIFI_PASS` in `secrets.h`; the built-in default is public) and only
  while it is switched on. A firmware
  that starts but misbehaves is not rolled back automatically: keep the USB
  cable as the way back.
- The panel menu cannot yet calibrate sensors or run a link test (console
  only). Programs edited from the knob are volume runs only (litres, as with
  `prog`); the days are chosen from a fixed list (every day, M-W-F, T-T-S,
  Sun-Tue-Thu-Sat, Mon-Fri, weekend, or a single day). The display driver is
  compile-checked only; what the screens show is tested on the PC.
- Valve current: a step that is too low is only reported (the no-flow fault
  stops the run); one that is too high stops everything. Nothing is checked
  while a switch is in HAND. The `flow` and `valves` bring-up tests do not
  read the switches. No low-supply-voltage alarm on the node: the voltage is
  in telemetry (`supply_v`) for the server to judge.
- Data log: while catching up after an outage, telemetry on the dashboards lags
  until the queue is empty (status stays live). No SD card support yet.
- The weather forecast and each recommendation are archived
  (`garden/brain/forecast`, `.../recommendation`), checked only with a canned
  forecast in the smoke test: the real Open-Meteo request has not been run.
- Soil probes are identified by bus order, not by address.
- Valves are driven from GPIOs by default; the MCP23017 backend is written
  and checked against a register model of the chip only (Step 6). A failing
  expander, switch-input chip or INA219 is reported as an `io` event and sets
  `io_fault` in the status.
  The `flow` bring-up test still uses GPIO relays only.
- Whether the YF-S201 can measure drip flow is still open (Phase 1, test 4). If
  not, zones fall back to timed watering until a low-flow sensor is fitted.
