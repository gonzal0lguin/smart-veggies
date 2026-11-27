#!/usr/bin/env python3
"""Generates hardware/core/core.kicad_sch: DRAFT schematic of the CORE board.

Every connection is a net label on a short wire stub at the pin, so the
netlist is defined here, in one table, and the drawing can be tidied in
KiCad afterwards. Re-running overwrites the schematic: once it is edited by
hand in KiCad, stop using this script (or change the table and re-run).

    python3 hardware/tools/gen_core.py && kicad-cli sch erc hardware/core/core.kicad_sch
"""
from kgen import NC, R0805, C1206, CP8, SOT23, SOD123, LED, pinsock, pinhead, stack_bus, holes, generate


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
        stack_bus("J12", "STACK BUS"),
    ] + holes("H1", "H2", "H3", "H4")),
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


def main():
    generate(BLOCKS, NOTES, "core", "Garden node CORE board",
             "Generated by hardware/tools/gen_core.py; ERC-clean draft, not reviewed")


if __name__ == "__main__":
    main()
