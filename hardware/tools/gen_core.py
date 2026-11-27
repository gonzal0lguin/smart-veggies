#!/usr/bin/env python3
"""Generates hardware/core/core.kicad_sch: DRAFT schematic of the CORE board.

Every connection is a net label on a short wire stub at the pin, so the
netlist is defined here, in one table, and the drawing can be tidied in
KiCad afterwards. Re-running overwrites the schematic: once it is edited by
hand in KiCad, stop using this script (or change the table and re-run).

    python3 hardware/tools/gen_core.py && kicad-cli sch erc hardware/core/core.kicad_sch
"""
import os
import uuid

import sexp
from sexp import Sym as S

LIB = "/usr/share/kicad/symbols/"
OUT = os.path.join(os.path.dirname(__file__), "..", "core")
NC = None  # pin left unconnected on purpose (gets a no-connect flag)

R0805 = "Resistor_SMD:R_1206_3216Metric_Pad1.30x1.75mm_HandSolder"
C1206 = "Capacitor_SMD:C_1206_3216Metric_Pad1.33x1.80mm_HandSolder"
CP8 = "Capacitor_THT:CP_Radial_D8.0mm_P3.50mm"
SOT23 = "Package_TO_SOT_SMD:SOT-23"
SOD123 = "Diode_SMD:D_SOD-123"
LED = "LED_THT:LED_D3.0mm"


def pinsock(n):
    return "Connector_PinSocket_2.54mm:PinSocket_1x%02d_P2.54mm_Vertical" % n


def pinhead(n):
    return "Connector_PinHeader_2.54mm:PinHeader_1x%02d_P2.54mm_Vertical" % n


# ---------------------------------------------------------------- the circuit
# (ref, lib:symbol, value, footprint, {pin number: net}, note)
BLOCKS = [
    ("POWER IN: 9-16 V, fuse, reverse polarity, TVS, supply current (INA219)", [
        ("J1", "Connector:Screw_Terminal_01x02", "12V IN",
         "TerminalBlock_Phoenix:TerminalBlock_Phoenix_MKDS-1,5-2-5.08_1x02_P5.08mm_Horizontal",
         {"1": "VIN_RAW", "2": "GND"}),
        ("F1", "Device:Fuse", "PTC 2A hold", "Fuse:Fuse_1812_4532Metric", {"1": "VIN_RAW", "2": "VIN_F"}),
        # P-FET reverse-polarity protection: body diode conducts first, then the channel.
        ("Q1", "Transistor_FET:AO3401A", "AO3401A", SOT23, {"D": "VIN_F", "S": "+12V_P", "G": "Q1_G"}),
        ("R1", "Device:R", "10k", R0805, {"1": "Q1_G", "2": "GND"}),
        ("D1", "Device:D_Zener", "BZT52C10 (Vgs clamp)", SOD123, {"1": "+12V_P", "2": "Q1_G"}),
        ("D2", "Device:D_TVS", "SMBJ18CA", "Diode_SMD:D_SMB", {"1": "+12V_P", "2": "GND"}),
        # INA219 breakout, shunt in series: +12V_P (VIN+) -> +12V (VIN-).
        ("J2", "Connector_Generic:Conn_01x06", "INA219 module", pinsock(6),
         {"1": "+3V3", "2": "GND", "3": "SCL", "4": "SDA", "5": "+12V_P", "6": "+12V"}),
        ("C1", "Device:C_Polarized", "100uF 25V", CP8, {"1": "+12V", "2": "GND"}),
    ]),
    ("5 V (buck module) and 3.3 V for the board (the devkit keeps its own 3.3 V)", [
        ("J3", "Connector_Generic:Conn_01x04", "Buck 5V module (MP1584/LM2596)", pinsock(4),
         {"1": "+12V", "2": "GND", "3": "+5V", "4": "GND"}),
        ("C2", "Device:C_Polarized", "220uF 10V", CP8, {"1": "+5V", "2": "GND"}),
        ("U1", "Regulator_Linear:AMS1117-3.3", "AMS1117-3.3", None, {"1": "GND", "2": "+3V3", "3": "+5V"}),
        ("C3", "Device:C", "10uF", C1206, {"1": "+5V", "2": "GND"}),
        ("C4", "Device:C", "22uF", C1206, {"1": "+3V3", "2": "GND"}),
        # Keeps USB on the devkit from back-feeding the board's 5 V.
        ("D3", "Diode:SS14", "SS14", "Diode_SMD:D_SMA", {"1": "ESP_5V", "2": "+5V"}),
        ("#FLG1", "power:PWR_FLAG", "PWR_FLAG", None, {"1": "GND"}),
        ("#FLG2", "power:PWR_FLAG", "PWR_FLAG", None, {"1": "+5V"}),
    ]),
    ("ESP32 DevKit (38 pin, DevKitC layout) in two 1x19 sockets [VERIFY against the NodeMCU-32S in hand]", [
        ("J4", "Connector_Generic:Conn_01x19", "ESP32 left", pinsock(19), {
            "1": NC,  # 3V3 of the devkit: not tied to the board 3.3 V (two regulators)
            "2": NC,  # EN
            "3": "FLOW3",  # GPIO36 / SVP
            "4": "FLOW4",  # GPIO39 / SVN
            "5": "FLOW1",  # GPIO34
            "6": "FLOW2",  # GPIO35
            "7": "KNOB_B",  # GPIO32
            "8": "WDT_HEARTBEAT",  # GPIO33
            "9": "LORA_MODE",  # GPIO25
            "10": "KNOB_A",  # GPIO26
            "11": "LORA_AUX",  # GPIO27
            "12": "SENSOR_PWR_EN",  # GPIO14
            "13": NC,  # GPIO12 strapping, must be low at boot
            "14": "GND",
            "15": "KNOB_SW",  # GPIO13
            "16": NC, "17": NC, "18": NC,  # flash
            "19": "ESP_5V",
        }),
        ("J5", "Connector_Generic:Conn_01x19", "ESP32 right", pinsock(19), {
            "1": "GND",
            "2": "SPI_MOSI",  # GPIO23
            "3": "SCL",  # GPIO22
            "4": NC, "5": NC,  # TX0/RX0: USB console
            "6": "SDA",  # GPIO21
            "7": "GND",
            "8": "SPI_MISO",  # GPIO19
            "9": "SPI_SCK",  # GPIO18
            "10": "SD_CS",  # GPIO5
            "11": "LORA_TX",  # GPIO17 -> E32 RXD
            "12": "LORA_RX",  # GPIO16 <- E32 TXD
            "13": "ONEWIRE",  # GPIO4
            "14": NC,  # GPIO0 boot button
            "15": NC,  # GPIO2 on-board LED
            "16": "LCD_CS",  # GPIO15 (was 19, which the microSD needs as MISO)
            "17": NC, "18": NC, "19": NC,  # flash
        }),
    ]),
    ("E32-433T20D radio (socket), I2C, RTC, 1-Wire", [
        ("J6", "Connector_Generic:Conn_01x07", "E32-433T20D", pinsock(7), {
            "1": "LORA_MODE", "2": "LORA_MODE", "3": "LORA_TX", "4": "LORA_RX", "5": "LORA_AUX", "6": "+5V", "7": "GND"}),
        ("C5", "Device:C_Polarized", "100uF 10V", CP8, {"1": "+5V", "2": "GND"}),
        ("C6", "Device:C", "100nF", C1206, {"1": "+5V", "2": "GND"}),
        ("R2", "Device:R", "4k7", R0805, {"1": "+3V3", "2": "SDA"}),
        ("R3", "Device:R", "4k7", R0805, {"1": "+3V3", "2": "SCL"}),
        ("J7", "Connector_Generic:Conn_01x06", "DS3231 module (ZS-042)", pinsock(6),
         {"1": NC, "2": NC, "3": "SCL", "4": "SDA", "5": "+3V3", "6": "GND"}),
        ("J8", "Connector_Generic:Conn_01x04", "I2C aux (air T/RH)", pinhead(4),
         {"1": "GND", "2": "+3V3", "3": "SDA", "4": "SCL"}),
        ("R17", "Device:R", "4k7", R0805, {"1": "+3V3", "2": "ONEWIRE"}),
    ]),
    ("VALVE RAIL WATCHDOG: 12 V to the valves only while GPIO33 toggles (>= 10 Hz); off ~1 s after it stops", [
        ("C7", "Device:C", "1uF", C1206, {"1": "WDT_HEARTBEAT", "2": "WDT_AC"}),
        ("D4", "Diode:1N4148W", "1N4148W", None, {"1": "WDT_AC", "2": "GND"}),
        ("D5", "Diode:1N4148W", "1N4148W", None, {"1": "WDT_PUMP", "2": "WDT_AC"}),
        ("C8", "Device:C", "4.7uF", C1206, {"1": "WDT_PUMP", "2": "GND"}),
        ("R4", "Device:R", "220k", R0805, {"1": "WDT_PUMP", "2": "GND"}),
        ("Q2", "Transistor_FET:AO3400A", "AO3400A", SOT23, {"G": "WDT_PUMP", "S": "GND", "D": "VALVE_GATE_PULL"}),
        ("R5", "Device:R", "10k", R0805, {"1": "+12V", "2": "VALVE_GATE"}),
        ("R6", "Device:R", "10k", R0805, {"1": "VALVE_GATE", "2": "VALVE_GATE_PULL"}),
        ("Q3", "Transistor_FET:AO3401A", "AO3401A", SOT23, {"S": "+12V", "G": "VALVE_GATE", "D": "VALVE_12V_UF"}),
        ("F2", "Device:Fuse", "PTC 1.5A hold", "Fuse:Fuse_1812_4532Metric", {"1": "VALVE_12V_UF", "2": "VALVE_12V"}),
        ("R7", "Device:R", "4k7", R0805, {"1": "VALVE_12V", "2": "VALVE_LED"}),
        ("D6", "Device:LED", "valve rail on (red)", LED, {"1": "GND", "2": "VALVE_LED"}),
    ]),
    ("SWITCHED SENSOR RAIL (moisture sensors on IO-1): off at boot", [
        ("R10", "Device:R", "100k", R0805, {"1": "SENSOR_PWR_EN", "2": "GND"}),
        ("Q4", "Transistor_FET:AO3400A", "AO3400A", SOT23, {"G": "SENSOR_PWR_EN", "S": "GND", "D": "SENSOR_GATE"}),
        ("R12", "Device:R", "10k", R0805, {"1": "+3V3", "2": "SENSOR_GATE"}),
        ("Q5", "Transistor_FET:AO3401A", "AO3401A", SOT23, {"S": "+3V3", "G": "SENSOR_GATE", "D": "SENSOR_3V3"}),
        ("C12", "Device:C", "10uF", C1206, {"1": "SENSOR_3V3", "2": "GND"}),
    ]),
    ("PANEL: ST7920 128x64 LCD (serial mode), EC11 knob, microSD", [
        ("J9", "Connector_Generic:Conn_01x10", "LCD ST7920 (cable)", pinhead(10), {
            "1": "GND", "2": "+5V", "3": "LCD_CS", "4": "SPI_MOSI", "5": "SPI_SCK",
            "6": "GND",  # PSB low = serial
            "7": "+5V",  # RST
            "8": "+5V", "9": "GND",  # backlight A/K (module resistor)
            "10": NC}),  # V0: contrast pot on the module
        ("J10", "Connector_Generic:Conn_01x05", "EC11 knob (cable)", pinhead(5),
         {"1": "KNOB_A", "2": "GND", "3": "KNOB_B", "4": "KNOB_SW", "5": "GND"}),
        ("R13", "Device:R", "10k", R0805, {"1": "+3V3", "2": "KNOB_A"}),
        ("R14", "Device:R", "10k", R0805, {"1": "+3V3", "2": "KNOB_B"}),
        ("R15", "Device:R", "10k", R0805, {"1": "+3V3", "2": "KNOB_SW"}),
        ("C9", "Device:C", "10nF", C1206, {"1": "KNOB_A", "2": "GND"}),
        ("C10", "Device:C", "10nF", C1206, {"1": "KNOB_B", "2": "GND"}),
        ("C11", "Device:C", "10nF", C1206, {"1": "KNOB_SW", "2": "GND"}),
        ("J11", "Connector_Generic:Conn_01x06", "microSD module (3.3 V)", pinsock(6),
         {"1": "GND", "2": "+3V3", "3": "SPI_MISO", "4": "SPI_MOSI", "5": "SPI_SCK", "6": "SD_CS"}),
        ("R16", "Device:R", "10k", R0805, {"1": "+3V3", "2": "SD_CS"}),
    ]),
    ("STACKING BUS to IO-1 and later modules (pinout DRAFT; 27-38 reserved)", [
        ("J12", "Connector_Generic:Conn_02x20_Odd_Even", "STACK BUS",
         "Connector_PinHeader_2.54mm:PinHeader_2x20_P2.54mm_Vertical", dict({
             "1": "+12V", "2": "+12V", "3": "VALVE_12V", "4": "VALVE_12V", "5": "GND", "6": "GND",
             "7": "+5V", "8": "+5V", "9": "+3V3", "10": "+3V3", "11": "GND", "12": "GND",
             "13": "SDA", "14": "SCL", "15": "SPI_SCK", "16": "SPI_MOSI", "17": "SPI_MISO", "18": "SD_CS",
             "19": "FLOW1", "20": "FLOW2", "21": "FLOW3", "22": "FLOW4", "23": "ONEWIRE", "24": "SENSOR_3V3",
             "25": "GND", "26": "GND", "39": "GND", "40": "GND"}, **{str(i): NC for i in range(27, 39)})),
        ("H1", "Mechanical:MountingHole", "M3", "MountingHole:MountingHole_3.2mm_M3", {}),
        ("H2", "Mechanical:MountingHole", "M3", "MountingHole:MountingHole_3.2mm_M3", {}),
        ("H3", "Mechanical:MountingHole", "M3", "MountingHole:MountingHole_3.2mm_M3", {}),
        ("H4", "Mechanical:MountingHole", "M3", "MountingHole:MountingHole_3.2mm_M3", {}),
    ]),
]

NOTES = """DRAFT v0.1, generated by hardware/tools/gen_core.py. Not reviewed, not built. Check before layout:
- ESP32 devkit pinout (J4/J5) against the board in hand; NodeMCU-32S may differ from DevKitC.
- LCD chip select moves from GPIO19 to GPIO15 (19 is MISO for the microSD): firmware config PIN_LCD_CS.
- GPIO33 is the valve-rail heartbeat (firmware: toggle from loop() and keepAlive(), never from a timer).
  It was the 2nd fallback ADC pin; moisture is read by the ADS1115s on IO-1.
- GPIO14 (was DHT11) switches the sensor rail; the air sensor moves to I2C (J8).
- 3.3 V logic into the 5 V ST7920 is marginal (VIH 0.7 VDD); it worked on the breadboard? else add a 74AHCT125.
- E32 at 5 V for full power; its UART is 3.3 V compatible per datasheet [VERIFY].
- ZS-042 RTC module: remove its charge resistor if a CR2032 (not LIR2032) is fitted.
- Valve rail: Q3 4 A, F2 1.5 A hold: enough for two 0.5 A valves at once; INA219 sees the total supply.
- Not on this draft: RS-485 (needs 3 GPIOs: none free without moving the knob to the expander), W5500."""


# ------------------------------------------------------------- symbol library
_libs = {}


def lib_symbol(lib_id):
    lib, name = lib_id.split(":")
    if lib not in _libs:
        _libs[lib] = {s[1]: s for s in sexp.find(sexp.parse(open(LIB + lib + ".kicad_sym").read()), "symbol")}
    syms = _libs[lib]
    s = syms[name]
    ext = sexp.first(s, "extends")
    if ext:  # flatten: parent's graphics and pins, child's properties
        parent = syms[ext[1]]
        props = {p[1]: p for p in sexp.find(s, "property")}
        flat = [S("symbol"), name]
        for e in parent[2:]:
            if isinstance(e, list) and e[0] == "property" and e[1] in props:
                flat.append(props.pop(e[1]))
            elif isinstance(e, list) and e[0] == "symbol":
                flat.append([e[0], e[1].replace(ext[1], name, 1)] + e[2:])
            else:
                flat.append(e)
        flat[2:2] = list(props.values())
        s = flat
    s = list(s)
    s[1] = lib_id
    return s


def pins_of(s):
    out = {}

    def walk(x):
        for e in x:
            if isinstance(e, list):
                if e[0] == "pin":
                    at = sexp.first(e, "at")
                    out[sexp.first(e, "number")[1]] = (float(at[1]), float(at[2]), int(float(at[3])), sexp.first(e, "name")[1])
                else:
                    walk(e)

    walk(s)
    return out


# ---------------------------------------------------------------- generation
def U():
    return str(uuid.uuid4())


def font(hide=False, justify=None):
    e = [S("effects"), [S("font"), [S("size"), 1.27, 1.27]]]
    if justify:
        e.append([S("justify")] + [S(j) for j in justify.split()])
    out = [e]
    if hide:
        out.insert(0, [S("hide"), S("yes")])
    return out


def g(v):
    return round(v / 1.27) * 1.27


STUB = 2.54
CHAR = 1.05


def main():
    root = U()
    items, lib_syms, used = [], {}, set()
    x0, y0 = 25.4, 30.48
    col_x, col_y, col_w = x0, y0, 0.0
    page_h = 380.0
    nets = {}

    for title, parts in BLOCKS:
        # measure the block
        placed = []
        for ref, lid, val, fp, conn in parts:
            s = lib_symbol(lid)
            lib_syms[lid] = s
            pins = pins_of(s)
            byname = {v[3]: k for k, v in pins.items()}
            conn = {(k if k in pins else byname.get(k, k)): v for k, v in conn.items()}
            for p in conn:
                assert p in pins, (ref, p, list(pins))
            for p in pins:
                assert p in conn or not conn or lid.startswith("power:"), ("unassigned pin", ref, p)
            xs = [v[0] for v in pins.values()] or [0]
            ys = [-v[1] for v in pins.values()] or [0]
            lab = max([len(n) for n in conn.values() if n] + [0]) * CHAR + STUB + 2
            left = -min(xs + [-2.54]) + (lab if any(v[2] == 0 for v in pins.values()) else 2)
            right = max(xs + [2.54]) + (lab if any(v[2] == 180 for v in pins.values()) else 2)
            top = -min(ys + [-2.54]) + 6
            bot = max(ys + [2.54]) + 6
            placed.append((ref, lid, val, fp, conn, pins, left, right, top, bot))
        bw = min(sum(p[6] + p[7] for p in placed), 230)
        # rows inside the block
        rows, row, w = [], [], 0
        for p in placed:
            if row and w + p[6] + p[7] > 230:
                rows.append(row)
                row, w = [], 0
            row.append(p)
            w += p[6] + p[7]
        rows.append(row)
        bh = 10 + sum(max(p[8] + p[9] for p in r) for r in rows) + 6
        if col_y + bh > page_h:
            col_x += col_w + 15
            col_y, col_w = y0, 0
        bx, by = col_x, col_y
        items.append([S("text"), title, [S("exclude_from_sim"), S("no")], [S("at"), g(bx), g(by), 0],
                      [S("effects"), [S("font"), [S("size"), 2.0, 2.0], [S("bold"), S("yes")]], [S("justify"), S("left"), S("bottom")]],
                      [S("uuid"), U()]])
        cy = by + 6
        for r in rows:
            rh = max(p[8] + p[9] for p in r)
            cx = bx
            for ref, lid, val, fp, conn, pins, left, right, top, bot in r:
                X, Y = g(cx + left), g(cy + top)
                cx += left + right
                sym = [S("symbol"), [S("lib_id"), lid], [S("at"), X, Y, 0], [S("unit"), 1],
                       [S("exclude_from_sim"), S("no")], [S("in_bom"), S("no") if ref.startswith("#") else S("yes")],
                       [S("on_board"), S("no") if ref.startswith("#") else S("yes")], [S("dnp"), S("no")], [S("uuid"), U()]]
                ys = [-v[1] for v in pins.values()] or [0]
                sym.append([S("property"), "Reference", ref, [S("at"), X, g(Y + min(ys + [0]) - 3.81), 0]] + font(hide=ref.startswith("#")))
                sym.append([S("property"), "Value", val, [S("at"), X, g(Y + max(ys + [0]) + 3.81), 0]] + font())
                if fp is None:
                    fp = next((p[2] for p in sexp.find(lib_syms[lid], "property") if p[1] == "Footprint"), "")
                sym.append([S("property"), "Footprint", fp, [S("at"), X, Y, 0]] + font(hide=True))
                sym.append([S("property"), "Datasheet", "", [S("at"), X, Y, 0]] + font(hide=True))
                for pn in pins:
                    sym.append([S("pin"), pn, [S("uuid"), U()]])
                sym.append([S("instances"), [S("project"), "core", [S("path"), "/" + root, [S("reference"), ref], [S("unit"), 1]]]])
                items.append(sym)
                for pn, (px, py, ang, _t) in pins.items():
                    if lid.startswith("Mechanical:"):
                        continue
                    net = conn.get(pn)
                    ax, ay = X + px, Y - py
                    if net is None:
                        items.append([S("no_connect"), [S("at"), ax, ay], [S("uuid"), U()]])
                        continue
                    nets.setdefault(net, []).append("%s.%s" % (ref, pn))
                    dx, dy, la, jus = {0: (-1, 0, 180, "right bottom"), 180: (1, 0, 0, "left bottom"),
                                       90: (0, 1, 270, "right bottom"), 270: (0, -1, 90, "left bottom")}[ang]
                    ex, ey = ax + dx * STUB, ay + dy * STUB
                    items.append([S("wire"), [S("pts"), [S("xy"), ax, ay], [S("xy"), ex, ey]],
                                  [S("stroke"), [S("width"), 0], [S("type"), S("default")]], [S("uuid"), U()]])
                    items.append([S("label"), net, [S("at"), ex, ey, la]] + font(justify=jus) + [[S("uuid"), U()]])
            cy += rh
        col_y = cy + 12
        col_w = max(col_w, bw)

    items.append([S("text"), NOTES, [S("exclude_from_sim"), S("no")], [S("at"), g(col_x), g(col_y + 4), 0]] +
                 font(justify="left top") + [[S("uuid"), U()]])

    single = {n: p for n, p in nets.items() if len(p) < 2}
    assert not single, single

    doc = [S("kicad_sch"), [S("version"), 20260306], [S("generator"), "eeschema"], [S("generator_version"), "10.0"],
           [S("uuid"), root], [S("paper"), "A2"],
           [S("title_block"), [S("title"), "Garden node CORE board"], [S("date"), "2026-11-27"], [S("rev"), "0.1 DRAFT"],
            [S("company"), "sm-vegg"], [S("comment"), 1, "Generated by hardware/tools/gen_core.py; ERC-clean draft, not reviewed"]],
           [S("lib_symbols")] + list(lib_syms.values())] + items + [
           [S("sheet_instances"), [S("path"), "/", [S("page"), "1"]]], [S("embedded_fonts"), S("no")]]
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, "core.kicad_sch"), "w") as f:
        f.write(sexp.dump(doc) + "\n")
    pro = os.path.join(OUT, "core.kicad_pro")
    if not os.path.exists(pro):
        with open(pro, "w") as f:
            f.write('{\n  "meta": {\n    "filename": "core.kicad_pro",\n    "version": 1\n  }\n}\n')
    print("%d symbols, %d nets" % (sum(len(b[1]) for b in BLOCKS), len(nets)))


if __name__ == "__main__":
    main()
