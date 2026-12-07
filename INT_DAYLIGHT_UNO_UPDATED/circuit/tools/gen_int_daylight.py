#!/usr/bin/env python3
"""Circuit diagram for INT_DAYLIGHT (international daylight-saving clock).

Usage:  pip install cairosvg pypdf
        python3 gen_int_daylight.py <output_dir>
Writes <output_dir>/INT_DAYLIGHT_Circuit_Diagram.pdf (page 1: wiring, page 2: system overview).

Pins come from the sketches:
  ESP_WIFI_CLOCK5                      ESP8266: GPS TX -> D5 (GPIO14), D1 (GPIO5) -> UNO D0, 9600
  international_clock_uno_7seg_start12  ATmega328P: D0 RX in, D1 TX -> RS485 DI, D5 12/24 h switch,
                                        D13 GPS LED, A4/A5 DS3231, RS485 DE/RE tied to +5 V
"""
import io, os, sys

NET = {"pwr": "#e53935", "p33": "#fb8c00", "gnd": "#111111", "ser": "#6a1b9a", "gps": "#9c27b0",
       "i2c": "#00a83a", "rs": "#1565c0", "sig": "#455a64", "led": "#d50000", "xtl": "#546e7a"}
CLS = {"mcu": ("#0d47a1", "#e3f2fd"), "esp": ("#9c27b0", "#f3e5f5"), "gps": ("#00838f", "#e0f7fa"),
       "rtc": ("#455a64", "#eceff1"), "rs": ("#1565c0", "#e8eeff"), "brd": ("#ad1457", "#fce4ec")}
FONT = "DejaVu Sans, Arial, sans-serif"


def esc(s): return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


class D:
    def __init__(self, w, h):
        self.W, self.H, self.o = w, h, [f'<rect width="{w}" height="{h}" fill="#fff"/>']

    def a(self, s): self.o.append(s)

    def t(self, x, y, s, size=12, anchor="start", weight="normal", c="#263238", italic=False):
        it = ' font-style="italic"' if italic else ""
        self.a(f'<text x="{x}" y="{y}" font-size="{size}" text-anchor="{anchor}" font-weight="{weight}" fill="{c}"{it}>{esc(s)}</text>')

    def done(self):
        return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{self.W}" height="{self.H}" viewBox="0 0 {self.W} {self.H}" '
                f'font-family="{FONT}">\n' + "\n".join(self.o) + "\n</svg>\n")

    def frame(self, title, sub):
        self.a(f'<rect x="0" y="0" width="{self.W}" height="80" fill="#0d47a1"/>')
        self.t(self.W/2, 37, title, 24, "middle", "bold", "#fff")
        self.t(self.W/2, 63, sub, 13, "middle", c="#bbdefb")

    def wire(self, pts, net="sig", w=3.2):
        p = " ".join(f"{x},{y}" for x, y in pts)
        self.a(f'<polyline points="{p}" fill="none" stroke="{NET[net]}" stroke-width="{w}" stroke-linejoin="round" stroke-linecap="round"/>')

    def dot(self, x, y, net="sig"): self.a(f'<circle cx="{x}" cy="{y}" r="5" fill="{NET[net]}"/>')

    def nc(self, x, y):
        self.a(f'<path d="M{x-5},{y-5} L{x+5},{y+5} M{x-5},{y+5} L{x+5},{y-5}" stroke="#90a4ae" stroke-width="2.4"/>')

    def gnd(self, x, y):
        c = NET["gnd"]
        self.a(f'<line x1="{x}" y1="{y}" x2="{x}" y2="{y+10}" stroke="{c}" stroke-width="3.2"/>')
        for k, hw in enumerate((12, 8, 4)):
            self.a(f'<line x1="{x-hw}" y1="{y+10+k*6}" x2="{x+hw}" y2="{y+10+k*6}" stroke="{c}" stroke-width="3.2"/>')

    def vcc(self, x, y, label="+5V", net="pwr"):
        c = NET[net]
        self.a(f'<line x1="{x}" y1="{y}" x2="{x}" y2="{y-11}" stroke="{c}" stroke-width="3.2"/>'
               f'<line x1="{x-11}" y1="{y-11}" x2="{x+11}" y2="{y-11}" stroke="{c}" stroke-width="3.2"/>')
        self.t(x, y-17, label, 12, "middle", "bold", c)

    def tag(self, x, y, s, net, d="right"):
        c = NET[net]; w = 7.4*len(s) + 18
        if d == "right":
            pts = f"{x},{y} {x+9},{y-12} {x+w},{y-12} {x+w},{y+12} {x+9},{y+12}"; tx, ta = x+12, "start"
        else:
            pts = f"{x},{y} {x-9},{y-12} {x-w},{y-12} {x-w},{y+12} {x-9},{y+12}"; tx, ta = x-12, "end"
        self.a(f'<polygon points="{pts}" fill="{c}"/>')
        self.t(tx, y+5, s, 11.5, ta, "bold", "#fff")

    def module(self, x, y, w, ref, title, left, right, cls, pitch=40, sub=None, rows=None):
        """left/right: list of (num, name) or None. Pins every `pitch` from y+pitch. Returns {name: (x, y)}."""
        c, f = CLS[cls]
        n = rows or max(len(left), len(right)); h = (n+1)*pitch
        self.a(f'<rect x="{x}" y="{y-26}" width="{w}" height="{h+26}" rx="10" fill="{f}" stroke="{c}" stroke-width="3.5"/>')
        self.a(f'<path d="M{x+1.75},{y+6} V{y-16} Q{x+1.75},{y-24.25} {x+10},{y-24.25} H{x+w-10} '
               f'Q{x+w-1.75},{y-24.25} {x+w-1.75},{y-16} V{y+6} Z" fill="{c}"/>')
        self.t(x+w/2, y-5, title, 14, "middle", "bold", "#fff")
        self.t(x+w, y+h+18, ref, 12, "end", "bold", c)
        if sub: self.t(x, y+h+18, sub, 11.5, c="#455a64", italic=True)
        pins = {}
        for side, lst in (("L", left), ("R", right)):
            for i, p in enumerate(lst):
                if p is None: continue
                num, name = p; py = y + (i+1)*pitch
                if side == "L":
                    self.a(f'<line x1="{x-30}" y1="{py}" x2="{x}" y2="{py}" stroke="#263238" stroke-width="3"/>')
                    if num: self.t(x-15, py-6, num, 10, "middle", "bold", c)
                    self.t(x+9, py+5, name, 12.5, "start", "bold"); pins[name] = (x-30, py)
                else:
                    self.a(f'<line x1="{x+w}" y1="{py}" x2="{x+w+30}" y2="{py}" stroke="#263238" stroke-width="3"/>')
                    if num: self.t(x+w+15, py-6, num, 10, "middle", "bold", c)
                    self.t(x+w-9, py+5, name, 12.5, "end", "bold"); pins[name] = (x+w+30, py)
        return pins

    def res_h(self, x, y, label, net="sig"):      # x..x+60
        c = NET[net]
        self.a(f'<line x1="{x}" y1="{y}" x2="{x+60}" y2="{y}" stroke="{c}" stroke-width="3.2"/>')
        self.a(f'<rect x="{x+12}" y="{y-8}" width="36" height="16" rx="2" fill="#fff" stroke="{c}" stroke-width="3"/>')
        self.t(x+30, y-13, label, 11.5, "middle", "bold")

    def res_v(self, x, y, label, net="sig"):      # y..y+60
        c = NET[net]
        self.a(f'<line x1="{x}" y1="{y}" x2="{x}" y2="{y+60}" stroke="{c}" stroke-width="3.2"/>')
        self.a(f'<rect x="{x-8}" y="{y+12}" width="16" height="36" rx="2" fill="#fff" stroke="{c}" stroke-width="3"/>')
        self.t(x+14, y+35, label, 11.5, "start", "bold")

    def cap_v(self, x, y, label, net="sig"):      # plates around y+14; y..y+28
        c = NET[net]
        self.a(f'<line x1="{x}" y1="{y}" x2="{x}" y2="{y+10}" stroke="{c}" stroke-width="3"/>'
               f'<line x1="{x-11}" y1="{y+10}" x2="{x+11}" y2="{y+10}" stroke="{c}" stroke-width="3.4"/>'
               f'<line x1="{x-11}" y1="{y+18}" x2="{x+11}" y2="{y+18}" stroke="{c}" stroke-width="3.4"/>'
               f'<line x1="{x}" y1="{y+18}" x2="{x}" y2="{y+28}" stroke="{c}" stroke-width="3"/>')
        self.t(x+15, y+19, label, 11, "start", "bold")

    def led_v(self, x, y, label):                  # anode top at y, cathode bottom at y+30
        c = NET["led"]
        self.a(f'<polygon points="{x-10},{y+6} {x+10},{y+6} {x},{y+24}" fill="{c}"/>'
               f'<line x1="{x-10}" y1="{y+24}" x2="{x+10}" y2="{y+24}" stroke="{c}" stroke-width="3.2"/>'
               f'<line x1="{x}" y1="{y}" x2="{x}" y2="{y+6}" stroke="{c}" stroke-width="3"/>'
               f'<line x1="{x}" y1="{y+24}" x2="{x}" y2="{y+30}" stroke="{c}" stroke-width="3"/>'
               f'<path d="M{x+13},{y+10} l8,-7 M{x+13},{y+18} l8,-7" stroke="{c}" stroke-width="2"/>')
        self.t(x+26, y+20, label, 11.5, "start", "bold", c)

    def switch_v(self, x, y, label):               # contacts at y and y+40
        c = "#263238"
        self.a(f'<circle cx="{x}" cy="{y+6}" r="4" fill="#fff" stroke="{c}" stroke-width="2.4"/>'
               f'<circle cx="{x}" cy="{y+34}" r="4" fill="#fff" stroke="{c}" stroke-width="2.4"/>'
               f'<line x1="{x}" y1="{y}" x2="{x}" y2="{y+2}" stroke="{c}" stroke-width="3"/>'
               f'<line x1="{x}" y1="{y+38}" x2="{x}" y2="{y+40}" stroke="{c}" stroke-width="3"/>'
               f'<line x1="{x+2}" y1="{y+10}" x2="{x+18}" y2="{y+32}" stroke="{c}" stroke-width="3"/>')
        self.t(x+24, y+24, label, 11.5, "start", "bold")

    def crystal_v(self, x, y, label):              # y..y+40
        c = NET["xtl"]
        self.a(f'<line x1="{x}" y1="{y}" x2="{x}" y2="{y+10}" stroke="{c}" stroke-width="3"/>'
               f'<line x1="{x-10}" y1="{y+10}" x2="{x+10}" y2="{y+10}" stroke="{c}" stroke-width="3"/>'
               f'<rect x="{x-8}" y="{y+14}" width="16" height="12" fill="#fff" stroke="{c}" stroke-width="2.6"/>'
               f'<line x1="{x-10}" y1="{y+30}" x2="{x+10}" y2="{y+30}" stroke="{c}" stroke-width="3"/>'
               f'<line x1="{x}" y1="{y+30}" x2="{x}" y2="{y+40}" stroke="{c}" stroke-width="3"/>')
        self.t(x-16, y+24, label, 11.5, "end", "bold")

    def notes(self, x, y, w, lines, title="NOTES"):
        h = 40 + len(lines)*20
        self.a(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="8" fill="#fafafa" stroke="#37474f" stroke-width="2.5"/>')
        self.t(x+16, y+24, title, 13, weight="bold", c="#37474f")
        for k, s in enumerate(lines): self.t(x+16, y+48 + k*20, s, 12.5)

    def legend(self, x, y, items):
        for n, k in items:
            self.a(f'<line x1="{x}" y1="{y}" x2="{x+26}" y2="{y}" stroke="{NET[k]}" stroke-width="5"/>')
            self.t(x+32, y+5, n, 12, "start", "bold"); x += 32 + 7.2*len(n) + 24


# ======================================================================
def wiring():
    d = D(1900, 1300)
    d.frame("INT_DAYLIGHT — INTERNATIONAL CLOCK: CIRCUIT DIAGRAM",
            "ESP_WIFI_CLOCK5 (ESP8266)  +  international_clock_uno_7seg_start12 (ATmega328P / UNO)  →  RS485  →  7-segment boards")

    # ---------------- GPS (optional) ----------------
    g = d.module(60, 180, 200, "U4", "GPS module (optional)", [],
                 [("", "TX"), ("", "RX"), ("", "VCC"), ("", "GND")], "gps", pitch=50, sub="NMEA $GPRMC, 9600, 3.3 V")
    # ---------------- ESP8266 ----------------
    E = 380
    e = d.module(E, 180, 270, "U2", "ESP8266 (NodeMCU / D1 mini)",
                 [("", "D5 · GPIO14"), ("", "D6 · GPIO12"), ("", "3V3"), ("", "GND"), ("", "5V / USB")],
                 [("", "D1 · GPIO5"), ("", "D2 · GPIO4"), ("", "GND ")], "esp", pitch=50,
                 sub="hotspot INT_DAYLIGHT · 192.168.4.1")
    d.wire([g["TX"], e["D5 · GPIO14"]], "gps"); d.t((g["TX"][0]+e["D5 · GPIO14"][0])/2, g["TX"][1]-8, "NMEA →", 11, "middle", "bold", NET["gps"])
    d.nc(*g["RX"]); d.nc(*e["D6 · GPIO12"])
    d.wire([g["VCC"], e["3V3"]], "p33"); d.t((g["VCC"][0]+e["3V3"][0])/2, g["VCC"][1]-8, "3.3 V", 11, "middle", "bold", NET["p33"])
    d.wire([g["GND"], e["GND"]], "gnd"); x, y = g["GND"]; d.dot(x+40, y, "gnd"); d.wire([(x+40, y), (x+40, y+14)], "gnd"); d.gnd(x+40, y+14)
    d.nc(*e["D2 · GPIO4"])
    x, y = e["GND "]; d.wire([(x, y), (x+30, y), (x+30, y+16)], "gnd"); d.gnd(x+30, y+16)
    x, y = e["5V / USB"]; d.wire([(x, y), (x-20, y), (x-20, y+60)], "pwr"); d.tag(x-20, y+60, "5 V USB adapter", "pwr", "left")

    # ---------------- ATmega328P ----------------
    M = 980
    m = d.module(M, 180, 260, "U1", "ATmega328P / Arduino UNO",
                 [("2", "D0 · RX"), None, ("1", "RESET"), ("9", "XTAL1"), ("10", "XTAL2"), ("7", "VCC"), ("20", "AVCC"),
                  ("8", "GND"), ("22", "GND ")],
                 [("3", "D1 · TX"), ("19", "D13 · GPS LED"), ("11", "D5 · 12/24 h"), None, ("27", "A4 · SDA"),
                  ("28", "A5 · SCL")], "mcu", pitch=50, sub="16 MHz · DIP-28 pin numbers")
    # ESP D1 -> UNO D0
    xs, ys = e["D1 · GPIO5"]; xm, ym = m["D0 · RX"]
    d.wire([(xs, ys), (xm, ym)], "ser")
    d.t((xs+xm)/2, ys-10, "STIM,<epoch>  every 1 s · 9600", 11, "middle", "bold", NET["ser"])
    d.t(xs+12, ys+20, "or a GPS TX here (only one)", 11, "start", c="#6a1b9a", italic=True)
    # RESET 10k pull-up to +5 V
    x, y = m["RESET"]; d.wire([(x, y), (x-60, y)], "sig"); d.dot(x-60, y, "sig")
    d.res_v(x-60, y-60, "10k", "pwr"); d.vcc(x-60, y-60)
    # 16 MHz crystal + 2 x 22 pF
    x1, y1 = m["XTAL1"]; x2, y2 = m["XTAL2"]; xc = x1 - 70
    d.wire([(x1, y1), (x1-140, y1)], "xtl"); d.wire([(x2, y2), (x2-140, y2)], "xtl")
    d.dot(xc, y1, "xtl"); d.dot(xc, y2, "xtl")
    c = NET["xtl"]
    d.a(f'<line x1="{xc-10}" y1="{y1+14}" x2="{xc+10}" y2="{y1+14}" stroke="{c}" stroke-width="3"/>'
        f'<rect x="{xc-8}" y="{y1+18}" width="16" height="14" fill="#fff" stroke="{c}" stroke-width="2.6"/>'
        f'<line x1="{xc-10}" y1="{y1+36}" x2="{xc+10}" y2="{y1+36}" stroke="{c}" stroke-width="3"/>'
        f'<line x1="{xc}" y1="{y1}" x2="{xc}" y2="{y1+14}" stroke="{c}" stroke-width="3"/>'
        f'<line x1="{xc}" y1="{y1+36}" x2="{xc}" y2="{y2}" stroke="{c}" stroke-width="3"/>')
    d.t(xc+16, y1+29, "16 MHz", 11, "start", "bold")
    for yy in (y1, y2):
        xl = x1 - 140
        d.a(f'<line x1="{xl}" y1="{yy-11}" x2="{xl}" y2="{yy+11}" stroke="{c}" stroke-width="3.4"/>'
            f'<line x1="{xl-8}" y1="{yy-11}" x2="{xl-8}" y2="{yy+11}" stroke="{c}" stroke-width="3.4"/>')
        d.wire([(xl-8, yy), (xl-24, yy)], "xtl"); d.gnd(xl-24, yy)
        d.t(xl-4, yy-16, "22pF", 10.5, "middle", "bold")
    # VCC / AVCC / GND
    for n in ("VCC", "AVCC"):
        x, y = m[n]; d.wire([(x, y), (x-50, y)], "pwr"); d.vcc(x-50, y)
    for n in ("GND", "GND "):
        x, y = m[n]; d.wire([(x, y), (x-50, y)], "gnd"); d.gnd(x-50, y)

    # ---------------- GPS LED on D13 ----------------
    x, y = m["D13 · GPS LED"]
    d.res_h(x, y, "330 Ω", "led")
    d.wire([(x+60, y), (x+110, y), (x+110, y+10)], "led"); d.led_v(x+110, y+10, "LED1")
    d.wire([(x+110, y+40), (x+110, y+44)], "gnd"); d.gnd(x+110, y+44)
    # ---------------- 12/24 h switch on D5 ----------------
    x, y = m["D5 · 12/24 h"]
    d.wire([(x, y), (x+60, y), (x+60, y+20)], "sig"); d.switch_v(x+60, y+20, "SW1")
    d.wire([(x+60, y+60), (x+60, y+64)], "gnd"); d.gnd(x+60, y+64)

    # ---------------- DS3231 ----------------
    r = d.module(1520, 500, 220, "U3", "DS3231 RTC", [("", "SDA"), ("", "SCL"), ("", "VCC"), ("", "GND")], [],
                 "rtc", sub="I²C 0x68 · CR2032 backup")
    xa4, ya4 = m["A4 · SDA"]; xa5, ya5 = m["A5 · SCL"]
    d.wire([(xa4, ya4), (1420, ya4), (1420, r["SDA"][1]), r["SDA"]], "i2c")
    d.wire([(xa5, ya5), (1390, ya5), (1390, r["SCL"][1]), r["SCL"]], "i2c")
    x, y = r["VCC"]; d.wire([(x, y), (x-40, y)], "pwr"); d.vcc(x-40, y)
    x, y = r["GND"]; d.wire([(x, y), (x-40, y)], "gnd"); d.gnd(x-40, y)

    # ---------------- RS485 driver ----------------
    t = d.module(1520, 180, 220, "U5", "RS485 driver (MAX485)",
                 [("", "DI"), ("", "DE"), ("", "RE"), ("", "VCC"), ("", "GND")], [("", "A"), ("", "B")], "rs",
                 pitch=40, sub="transmit only")
    # D1/TX -> DI
    xs, ys = m["D1 · TX"]; xd, yd = t["DI"]
    d.wire([(xs, ys), (1440, ys), (1440, yd), (xd, yd)], "rs")
    d.t(1365, ys-10, "<X0HHMMY  frames · 9600", 11, "middle", "bold", NET["rs"])
    # DE + RE + VCC tied to +5 V
    xde, yde = t["DE"]; xre, yre = t["RE"]; xv, yv = t["VCC"]
    d.wire([(xde, yde), (xde-20, yde), (xde-20, yv), (xv, yv)], "pwr"); d.wire([(xre, yre), (xre-20, yre)], "pwr")
    d.dot(xde-20, yre, "pwr"); d.dot(xde-20, yv, "pwr")
    d.wire([(xde-20, yv), (xde-45, yv)], "pwr"); d.vcc(xde-45, yv)
    d.t(xde-30, yde-6, "DE/RE high", 10, "end", "bold", NET["pwr"])
    x, y = t["GND"]; d.wire([(x, y), (x-40, y)], "gnd"); d.gnd(x-40, y)
    # A/B -> bus to boards
    xa, ya = t["A"]; xb, yb = t["B"]
    d.wire([(xa, ya), (1840, ya), (1840, 900)], "rs"); d.wire([(xb, yb), (1865, yb), (1865, 930)], "rs")
    d.t(1852, ya-8, "A", 12, "middle", "bold", NET["rs"]); d.t(1877, yb-8, "B", 12, "middle", "bold", NET["rs"])

    # ---------------- 7-segment boards on the RS485 bus ----------------
    BY = 990
    d.wire([(1840, 900), (120, 900)], "rs"); d.wire([(1865, 930), (120, 930)], "rs")
    d.t(130, 890, "RS485 A", 12, weight="bold", c=NET["rs"]); d.t(130, 950, "RS485 B", 12, weight="bold", c=NET["rs"])
    names = [("1", "India (IST)", "+5:30"), ("2", "EST", "−5:00 US DST"), ("3", "CST", "−6:00 US DST"),
             ("4", "MST", "−7:00 US DST"), ("5", "PST", "−8:00 US DST"), ("6", "Tokyo", "+9:00")]
    c, f = CLS["brd"]
    for k, (n, city, off) in enumerate(names):
        bx = 210 + k*250
        d.wire([(bx+60, 900), (bx+60, BY)], "rs"); d.dot(bx+60, 900, "rs")
        d.wire([(bx+140, 930), (bx+140, BY)], "rs"); d.dot(bx+140, 930, "rs")
        d.a(f'<rect x="{bx}" y="{BY}" width="200" height="120" rx="10" fill="{f}" stroke="{c}" stroke-width="3"/>')
        d.t(bx+60, BY+16, "A", 10, "middle", "bold", NET["rs"]); d.t(bx+140, BY+16, "B", 10, "middle", "bold", NET["rs"])
        d.t(bx+100, BY+42, f"Board {n}", 15, "middle", "bold", c)
        d.t(bx+100, BY+64, city, 13, "middle", "bold")
        d.t(bx+100, BY+84, f"UTC {off}", 11.5, "middle", c="#455a64")
        d.t(bx+100, BY+106, "RS485 receiver + 7-seg", 10.5, "middle", c="#455a64", italic=True)

    d.notes(60, 560, 760, [
        "All GND is common: ESP8266, ATmega328P, RS485 driver, DS3231 and every board.",
        "ATmega328P runs at +5 V; 100 nF from VCC/AVCC to GND close to the chip.",
        "Crystal: 16 MHz between pins 9 and 10, 22 pF from each pin to GND.",
        "D0/D1 are shared with USB upload: unplug the ESP wire from D0 while uploading.",
        "Keep MONITOR_TEXT 0 with boards connected (any text goes to the boards).",
        "RS485: DE/RE tied to +5 V (RS485_DE_PIN -1). Add 120 Ω across A/B at the last board.",
        "SW1 on D5: closed (to GND) = 12-hour, open = 24-hour. LED1 on D13 blinks while GPS has a fix.",
        "GPS on the UNO's D0 instead of the ESP: same pin, use only one source.",
    ])
    d.legend(60, d.H-30, [("+5 V", "pwr"), ("3.3 V", "p33"), ("GND", "gnd"), ("ESP → UNO serial", "ser"),
                          ("GPS NMEA", "gps"), ("I²C RTC", "i2c"), ("RS485", "rs"), ("LED", "led")])
    return d.done()


def overview():
    d = D(1800, 900)
    d.frame("INT_DAYLIGHT — SYSTEM OVERVIEW", "time source → ESP8266 → ATmega328P (RTC + DST) → RS485 → 6 city boards")

    def block(x, y, w, h, title, cls, lines):
        c, f = CLS[cls]
        d.a(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="12" fill="{f}" stroke="{c}" stroke-width="3.5"/>')
        d.a(f'<rect x="{x}" y="{y}" width="{w}" height="38" rx="12" fill="{c}"/><rect x="{x}" y="{y+20}" width="{w}" height="18" fill="{c}"/>')
        d.t(x+w/2, y+26, title, 15, "middle", "bold", "#fff")
        for k, s in enumerate(lines): d.t(x+w/2, y+66+k*24, s, 13, "middle")

    def arrow(x1, y1, x2, y2, net, label=None):
        d.wire([(x1, y1), (x2, y2)], net, 4)
        import math
        a = math.atan2(y2-y1, x2-x1); L = 14
        p1 = (x2 - L*math.cos(a-0.45), y2 - L*math.sin(a-0.45)); p2 = (x2 - L*math.cos(a+0.45), y2 - L*math.sin(a+0.45))
        d.a(f'<polygon points="{x2},{y2} {p1[0]},{p1[1]} {p2[0]},{p2[1]}" fill="{NET[net]}"/>')
        if label: d.t((x1+x2)/2 + 10, (y1+y2)/2 - 8, label, 12, "start", "bold", NET[net])

    block(100, 140, 360, 140, "INTERNET (NTP)", "esp", ["pool.ntp.org", "time.google.com"])
    block(560, 140, 360, 140, "GPS MODULE (optional)", "gps", ["$GPRMC @ 9600", "on ESP D5 or UNO D0"])
    block(250, 380, 520, 170, "ESP8266 — ESP_WIFI_CLOCK5", "esp",
          ["Hotspot INT_DAYLIGHT @ 192.168.4.1", "Wi-Fi setup app · NTP / GPS → UTC", "sends STIM,<epoch> every 1 s"])
    block(1000, 380, 520, 170, "ATmega328P / UNO", "mcu",
          ["stores UTC in the DS3231", "UTC + offset + DST → local time", "12/24 h switch D5 · GPS LED D13"])
    block(1580, 395, 180, 140, "DS3231", "rtc", ["RTC backup", "I²C 0x68"])
    arrow(280, 280, 400, 380, "ser", "Wi-Fi"); arrow(740, 280, 620, 380, "gps", "D5")
    arrow(770, 465, 1000, 465, "ser", "D1 → D0  9600")
    d.wire([(1520, 465), (1580, 465)], "i2c", 4)
    arrow(1260, 550, 1260, 640, "rs", "D1/TX → RS485  \"<X0HHMMY\"")
    d.wire([(160, 660), (1700, 660)], "rs", 4)
    names = [("1", "India", "IST"), ("2", "EST", "US DST"), ("3", "CST", "US DST"), ("4", "MST", "US DST"),
             ("5", "PST", "US DST"), ("6", "Tokyo", "no DST")]
    for k, (n, c1, c2) in enumerate(names):
        bx = 160 + k*258
        d.wire([(bx+105, 660), (bx+105, 700)], "rs", 4)
        block(bx, 700, 210, 130, f"BOARD {n}", "brd", [c1, c2])
    d.t(100, 870, "Time priority: 1. GPS with a valid fix   2. Internet (NTP)   3. DS3231 RTC   "
                  "4. start-at-12 placeholder (empty RTC, no source)", 13, weight="bold")
    return d.done()


def write_pdf(path, svgs):
    import cairosvg
    from pypdf import PdfWriter, PdfReader
    w = PdfWriter()
    for svg in svgs:
        for pg in PdfReader(io.BytesIO(cairosvg.svg2pdf(bytestring=svg.encode("utf-8")))).pages:
            w.add_page(pg)
    with open(path, "wb") as f:
        w.write(f)


if __name__ == "__main__":
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    write_pdf(os.path.join(out, "INT_DAYLIGHT_Circuit_Diagram.pdf"), [wiring(), overview()])
    print("ok")
