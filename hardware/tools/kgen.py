"""Shared machinery for the generated DRAFT schematics (gen_core.py, gen_io1.py).

A board is a list of blocks: (title, [(ref, "Lib:Symbol", value, footprint or
None, {pin number or pin name: net or NC})]). Every connection becomes a net
label on a short wire stub, so the netlist is the table and the drawing can be
tidied in KiCad afterwards. Symbols come from the stock KiCad library.
"""
import os
import uuid

import sexp
from sexp import Sym as S

LIB = "/usr/share/kicad/symbols/"
HW = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
NC = None  # pin left unconnected on purpose (gets a no-connect flag)

R0805 = "Resistor_SMD:R_1206_3216Metric_Pad1.30x1.75mm_HandSolder"
C1206 = "Capacitor_SMD:C_1206_3216Metric_Pad1.33x1.80mm_HandSolder"
CP8 = "Capacitor_THT:CP_Radial_D8.0mm_P3.50mm"
SOT23 = "Package_TO_SOT_SMD:SOT-23"
SOD123 = "Diode_SMD:D_SOD-123"
LED = "LED_THT:LED_D3.0mm"
MHOLE = "MountingHole:MountingHole_3.2mm_M3"


def pinsock(n):
    return "Connector_PinSocket_2.54mm:PinSocket_1x%02d_P2.54mm_Vertical" % n


def pinhead(n):
    return "Connector_PinHeader_2.54mm:PinHeader_1x%02d_P2.54mm_Vertical" % n


def screw(n):
    return "TerminalBlock_Phoenix:TerminalBlock_Phoenix_MKDS-1,5-%d-5.08_1x%02d_P5.08mm_Horizontal" % (n, n)


# The stacking bus, identical on every board (2x20, 2.54 mm). Pins 27-38 reserved.
BUS = {
    "1": "+12V", "2": "+12V", "3": "VALVE_12V", "4": "VALVE_12V", "5": "GND", "6": "GND",
    "7": "+5V", "8": "+5V", "9": "+3V3", "10": "+3V3", "11": "GND", "12": "GND",
    "13": "SDA", "14": "SCL", "15": "SPI_SCK", "16": "SPI_MOSI", "17": "SPI_MISO", "18": "SD_CS",
    "19": "FLOW1", "20": "FLOW2", "21": "FLOW3", "22": "FLOW4", "23": "ONEWIRE", "24": "SENSOR_3V3",
    "25": "GND", "26": "GND", "39": "GND", "40": "GND"}


def stack_bus(ref, value, unused=()):
    """The bus connector; nets in `unused` are not used on this board (no-connect)."""
    conn = {str(i): BUS.get(str(i)) for i in range(1, 41)}
    conn = {k: (NC if v in unused else v) for k, v in conn.items()}
    return (ref, "Connector_Generic:Conn_02x20_Odd_Even", value,
            "Connector_PinHeader_2.54mm:PinHeader_2x20_P2.54mm_Vertical", conn)


def holes(*refs):
    return [(r, "Mechanical:MountingHole", "M3", MHOLE, {}) for r in refs]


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


def generate(blocks, notes, name, title, comment, paper="A2", page_h=380.0):
    root = U()
    items, lib_syms, used = [], {}, set()
    x0, y0 = 25.4, 30.48
    col_x, col_y, col_w = x0, y0, 0.0
    nets = {}

    for btitle, parts in blocks:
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
        items.append([S("text"), btitle, [S("exclude_from_sim"), S("no")], [S("at"), g(bx), g(by), 0],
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
                sym.append([S("instances"), [S("project"), name, [S("path"), "/" + root, [S("reference"), ref], [S("unit"), 1]]]])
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

    items.append([S("text"), notes, [S("exclude_from_sim"), S("no")], [S("at"), g(col_x), g(col_y + 4), 0]] +
                 font(justify="left top") + [[S("uuid"), U()]])

    single = {n: p for n, p in nets.items() if len(p) < 2}
    assert not single, single

    doc = [S("kicad_sch"), [S("version"), 20260306], [S("generator"), "eeschema"], [S("generator_version"), "10.0"],
           [S("uuid"), root], [S("paper"), paper],
           [S("title_block"), [S("title"), title], [S("date"), "2026-11-27"], [S("rev"), "0.1 DRAFT"],
            [S("company"), "sm-vegg"], [S("comment"), 1, comment]],
           [S("lib_symbols")] + list(lib_syms.values())] + items + [
           [S("sheet_instances"), [S("path"), "/", [S("page"), "1"]]], [S("embedded_fonts"), S("no")]]
    out = os.path.join(HW, name)
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, name + ".kicad_sch"), "w") as f:
        f.write(sexp.dump(doc) + "\n")
    pro = os.path.join(out, name + ".kicad_pro")
    if not os.path.exists(pro):
        with open(pro, "w") as f:
            f.write('{\n  "meta": {\n    "filename": "%s.kicad_pro",\n    "version": 1\n  }\n}\n' % name)
    print("%s: %d symbols, %d nets" % (name, sum(len(b[1]) for b in blocks), len(nets)))
    return nets
