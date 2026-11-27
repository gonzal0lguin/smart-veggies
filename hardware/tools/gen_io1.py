#!/usr/bin/env python3
"""Generates hardware/io1/io1.kicad_sch: DRAFT schematic of the IO-1 board.

6 relays on an MCP23017 (0x20) through a ULN2803A, 6 HAND-OFF-AUTO switches
read by a second MCP23017 (0x21), 12 moisture channels on 3 ADS1115
(0x48/0x49/0x4A), 4 flow inputs (5 V sensors onto the core's input-only
GPIOs), 1-Wire and an I2C air-sensor terminal, and the ID EEPROM (0x50).
Same table format and caveats as gen_core.py (see kgen.py).

    python3 hardware/tools/gen_io1.py && kicad-cli sch erc hardware/io1/io1.kicad_sch
"""
from kgen import NC, R0805, C1206, CP8, LED, screw, stack_bus, holes, generate

SOIC8 = "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm"
DIP18 = "Package_DIP:DIP-18_W7.62mm"
XH6 = "Connector_JST:JST_XH_B6B-XH-A_1x06_P2.50mm_Vertical"
PTC = "Fuse:Fuse_1812_4532Metric"
ZONES = 6
R, C = "Device:R", "Device:C"
ESD = "Power_Protection:PRTR5V0U2X"


def esd(ref, a, b, rail):
    return (ref, ESD, "PRTR5V0U2X", None, {"1": "GND", "2": a, "3": b, "4": rail})


# --------------------------------------------------------------- power, ID
power = [
    stack_bus("J1", "STACK BUS (mates core J12)", unused=("SPI_SCK", "SPI_MOSI", "SPI_MISO", "SD_CS")),
    ("C1", "Device:C_Polarized", "100uF 25V", CP8, {"1": "VALVE_12V", "2": "GND"}),
    ("C2", "Device:C", "10uF", C1206, {"1": "+3V3", "2": "GND"}),
    ("#FLG1", "power:PWR_FLAG", "PWR_FLAG", None, {"1": "GND"}),
    ("#FLG2", "power:PWR_FLAG", "PWR_FLAG", None, {"1": "+3V3"}),
    ("#FLG3", "power:PWR_FLAG", "PWR_FLAG", None, {"1": "+5V"}),
    ("#FLG4", "power:PWR_FLAG", "PWR_FLAG", None, {"1": "VALVE_12V"}),
    ("#FLG5", "power:PWR_FLAG", "PWR_FLAG", None, {"1": "SENSOR_3V3"}),
    ("#FLG6", "power:PWR_FLAG", "PWR_FLAG", None, {"1": "+12V"}),
    # Module identity (PLAN 4.9): type, revision, address jumpers.
    ("U1", "Memory_EEPROM:24LC02", "24LC02 ID (0x50)", SOIC8,
     {"A0": "GND", "A1": "GND", "A2": "GND", "GND": "GND", "SDA": "SDA", "SCL": "SCL",
      "WP": "GND", "VCC": "+3V3"}),
    ("C3", C, "100nF", C1206, {"1": "+3V3", "2": "GND"}),
]

# --------------------------------------------------------------- expanders
def mcp(ref, value, a0, gpio):
    conn = {"V_{DD}": "+3V3", "V_{SS}": "GND", "SCK": "SCL", "SDA": "SDA", "A0": a0, "A1": "GND", "A2": "GND",
            "~{RESET}": "MCP_RST", "INTA": NC, "INTB": NC, "11": NC, "14": NC}
    for port in "AB":
        for i in range(8):
            conn["GP%s%d" % (port, i)] = gpio.get("GP%s%d" % (port, i))
    return (ref, "Interface_Expansion:MCP23017x-x-SO", value, None, conn)


hoa_gpio = {}
for z in range(ZONES):  # firmware HOA_PINS {{0,1},{2,3},...}: pin 0-7 = GPA0-7, 8-15 = GPB0-7
    for k, kind in enumerate("HA"):
        p = 2 * z + k
        hoa_gpio["GP%s%d" % ("AB"[p // 8], p % 8)] = "HOA_%s%d" % (kind, z + 1)

expanders = [
    mcp("U2", "MCP23017 relays (0x20)", "GND", {"GPA%d" % i: "RLY_IN%d" % (i + 1) for i in range(ZONES)}),
    ("C4", C, "100nF", C1206, {"1": "+3V3", "2": "GND"}),
    mcp("U3", "MCP23017 HOA sense (0x21)", "+3V3", hoa_gpio),
    ("C5", C, "100nF", C1206, {"1": "+3V3", "2": "GND"}),
    ("R1", R, "10k", R0805, {"1": "+3V3", "2": "MCP_RST"}),
]

# ---------------------------------------------------------- relay drivers
# ULN2803A inputs have 10k to GND inside: a floating expander pin (reset,
# flashing, chip dead) leaves the relay OFF. Relays are therefore ACTIVE HIGH
# (firmware: VALVE_RELAY_ACTIVE_LOW 0). Coils and contacts are both on the
# watchdog-gated VALVE_12V rail.
uln = {"I%d" % (i + 1): "RLY_IN%d" % (i + 1) for i in range(ZONES)}
uln.update({"I7": "GND", "I8": "GND", "GND": "GND", "COM": "VALVE_12V", "O7": NC, "O8": NC})
uln.update({"O%d" % (i + 1): "RLY_COIL%d" % (i + 1) for i in range(ZONES)})
relays = [("U4", "Transistor_Array:ULN2803A", "ULN2803A", DIP18, uln)]
for z in range(1, ZONES + 1):
    # SRD pins [VERIFY against the footprint]: 1 COM, 3 NO, 4 NC, 2/5 coil.
    relays.append(("K%d" % z, "Relay:SANYOU_SRD_Form_C", "SRD-12VDC-SL-C", None,
                   {"1": "VALVE_12V", "3": "RLY_%d" % z, "4": NC, "2": "RLY_COIL%d" % z, "5": "VALVE_12V"}))

# ----------------------------------------------------- HAND-OFF-AUTO, valves
# Each panel switch is a 2-pole 3-position (ON-OFF-ON) toggle on a 6-wire lead:
#   pole 1: common = valve, HAND throw = HAND_12V, AUTO throw = relay output
#   pole 2: common = GND, HAND throw -> HOA_Hn, AUTO throw -> HOA_An (MCP pull-ups)
# HAND is fed from the fused, UNSWITCHED +12V: it works with a dead MCU and
# bypasses the watchdog on purpose. OFF disconnects the valve.
hoa = [("F1", "Device:Fuse", "PTC 1.1A hold (HAND feed)", PTC, {"1": "+12V", "2": "HAND_12V"})]
valves = []
for z in range(1, ZONES + 1):
    hoa.append(("J%d" % (1 + z), "Connector_Generic:Conn_01x06", "HOA switch %d (panel)" % z, XH6,
                {"1": "VALVE_%d" % z, "2": "HAND_12V", "3": "RLY_%d" % z, "4": "GND",
                 "5": "HOA_H%d" % z, "6": "HOA_A%d" % z}))
    valves += [
        ("J%d" % (7 + z), "Connector:Screw_Terminal_01x02", "VALVE %d" % z, screw(2),
         {"1": "VALVE_%d" % z, "2": "GND"}),
        ("D%d" % z, "Diode:1N4007", "1N4007 flyback", None, {"K": "VALVE_%d" % z, "A": "GND"}),
        ("R%d" % (1 + z), R, "4k7", R0805, {"1": "VALVE_%d" % z, "2": "VLED_%d" % z}),
        ("D%d" % (6 + z), "Device:LED", "valve %d on" % z, LED, {"1": "GND", "2": "VLED_%d" % z}),
    ]

# ----------------------------------------------------------------- moisture
# Capacitive sensors on the switched SENSOR_3V3 rail (core Q5), via a PTC so a
# shorted field cable does not pull the rail down for everyone.
moist = [("F2", "Device:Fuse", "PTC 0.2A hold", PTC, {"1": "SENSOR_3V3", "2": "SENSOR_3V3_F"}),
         ("C6", C, "10uF", C1206, {"1": "SENSOR_3V3_F", "2": "GND"})]
ads_addr = [("U5", "GND", "0x48"), ("U6", "+3V3", "0x49"), ("U7", "SDA", "0x4A")]
for u, (ref, addr, hexa) in enumerate(ads_addr):
    moist.append((ref, "Analog_ADC:ADS1115IDGS", "ADS1115 (%s)" % hexa, None,
                  {"ADDR": addr, "ALERT/RDY": NC, "GND": "GND", "VDD": "+3V3", "SDA": "SDA", "SCL": "SCL",
                   **{"AIN%d" % i: "MOIST%d" % (4 * u + i + 1) for i in range(4)}}))
    moist.append(("C%d" % (7 + u), C, "100nF", C1206, {"1": "+3V3", "2": "GND"}))
moist_ch = []
for m in range(1, 13):
    moist_ch += [
        ("J%d" % (13 + m), "Connector:Screw_Terminal_01x03", "MOIST %d" % m, screw(3),
         {"1": "SENSOR_3V3_F", "2": "GND", "3": "MOIST%d_T" % m}),
        ("R%d" % (7 + m), R, "1k", R0805, {"1": "MOIST%d_T" % m, "2": "MOIST%d" % m}),
        ("C%d" % (9 + m), C, "100nF", C1206, {"1": "MOIST%d" % m, "2": "GND"}),
    ]
for k in range(6):
    moist_ch.append(esd("U%d" % (8 + k), "MOIST%d_T" % (2 * k + 1), "MOIST%d_T" % (2 * k + 2), "+3V3"))

# --------------------------------------------------------------------- flow
# 5 V Hall sensors (YF-S201 style, open collector or push-pull): 10k pull-up
# to 5 V at the terminal, 10k/18k divider (5 V -> 3.2 V) and 10 nF onto the
# core's input-only GPIO (no internal pull-ups there).
flow = [("F3", "Device:Fuse", "PTC 0.2A hold", PTC, {"1": "+5V", "2": "FLOW_5V"})]
for f in range(1, 5):
    flow += [
        ("J%d" % (25 + f), "Connector:Screw_Terminal_01x03", "FLOW %d" % f, screw(3),
         {"1": "FLOW_5V", "2": "GND", "3": "FLOW%d_T" % f}),
        ("R%d" % (17 + 3 * f), R, "10k", R0805, {"1": "FLOW_5V", "2": "FLOW%d_T" % f}),
        ("R%d" % (18 + 3 * f), R, "10k", R0805, {"1": "FLOW%d_T" % f, "2": "FLOW%d" % f}),
        ("R%d" % (19 + 3 * f), R, "18k", R0805, {"1": "FLOW%d" % f, "2": "GND"}),
        ("C%d" % (21 + f), C, "10nF", C1206, {"1": "FLOW%d" % f, "2": "GND"}),
    ]
flow += [esd("U14", "FLOW1_T", "FLOW2_T", "+5V"), esd("U15", "FLOW3_T", "FLOW4_T", "+5V")]

# ------------------------------------------------------- 1-Wire, air sensor
field = [
    ("J30", "Connector:Screw_Terminal_01x03", "1-WIRE (DS18B20)", screw(3),
     {"1": "+3V3", "2": "GND", "3": "ONEWIRE_T"}),
    ("R32", R, "47R", R0805, {"1": "ONEWIRE_T", "2": "ONEWIRE"}),
    ("J31", "Connector:Screw_Terminal_01x04", "AIR T/RH (SHT3x/4x, I2C)", screw(4),
     {"1": "+3V3", "2": "GND", "3": "SDA_T", "4": "SCL_T"}),
    ("R33", R, "47R", R0805, {"1": "SDA_T", "2": "SDA"}),
    ("R34", R, "47R", R0805, {"1": "SCL_T", "2": "SCL"}),
    esd("U16", "SDA_T", "SCL_T", "+3V3"),
    esd("U17", "ONEWIRE_T", NC, "+3V3"),
]

BLOCKS = [
    ("STACK BUS (same pinout as core J12; SPI not used here, passes through), ID EEPROM", power + holes("H1", "H2", "H3", "H4")),
    ("I2C EXPANDERS: relays 0x20 (GPA0-5), HAND/OFF/AUTO sense 0x21 (GPA0-GPB3 = H1,A1 ... H6,A6)", expanders),
    ("RELAYS: ULN2803A (inputs pulled low inside = OFF through reset), coils and contacts on VALVE_12V", relays),
    ("HAND-OFF-AUTO switch leads (panel) - HAND from fused unswitched 12 V, works with a dead MCU", hoa),
    ("VALVE OUTPUTS: flyback diode at the terminal, LED = valve powered (relay or HAND)", valves),
    ("MOISTURE: 3x ADS1115 = 12 channels, sensors on the switched SENSOR_3V3", moist),
    ("MOISTURE TERMINALS: 1k + 100nF into the ADC, ESD at the terminal", moist_ch),
    ("FLOW 1-4: 5 V sensors -> 3.2 V onto core GPIO34/35/36/39", flow),
    ("1-WIRE (pull-up on the core) and outdoor air sensor on I2C", field),
]

NOTES = """DRAFT v0.1, generated by hardware/tools/gen_io1.py. Not reviewed, not built. Check before layout:
- Relays are ACTIVE HIGH (ULN2803A): firmware VALVE_RELAY_ACTIVE_LOW must be 0 for this board (BOARD_IO1_V01).
- SRD relay pin numbers (COM/NO/NC/coil) against the footprint and the relay in hand.
- ULN2803A drops ~1 V: SRD-12VDC coils still pull in at 75 % (9 V) with 11 V across; check on the 12 V supply in use.
- HAND feed F1 1.1 A: about two valves in HAND at once; more trips it (by design, no MCU in that path).
- HOA sense lines rely on the MCP23017 internal pull-ups (~100k, firmware sets GPPU); wires stay inside the box.
- Moisture: ADS1115 at 3.3 V, so sensor outputs must stay below 3.3 V (capacitive v1.2 at 3.3 V: ~1.2-2.5 V).
- Flow: divider assumes a 5 V high level; a 3.3 V-output sensor would read 2.1 V (still high for the ESP32, VIH 2.5 V? [VERIFY]).
  FLOW4 (GPIO39) is spare unless a 4th sensor or a master-valve meter is fitted.
- I2C to the outdoor air sensor: keep the cable short (< 2 m) or add a P82B715 bus extender; 47R + ESD only.
- ID EEPROM WP tied low (writable); program type/rev at test, then decide whether to add a WP jumper.
- Field terminals on the board edges (PLAN 4.9); valves, moisture, flow on separate edges if the outline allows."""


def main():
    generate(BLOCKS, NOTES, "io1", "Garden node IO-1 board", "Generated by hardware/tools/gen_io1.py; ERC-clean draft, not reviewed",
             paper="A1", page_h=540.0)


if __name__ == "__main__":
    main()
