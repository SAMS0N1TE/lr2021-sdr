"""Draws docs/images/odd-harmonics.svg from ../data: the 2.4 GHz band heard directly and at a fifth."""
import csv
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
OUT = HERE.parents[1] / "docs/images/odd-harmonics.svg"
W, H, LEFT, TOP, PANEL, GAP = 920, 428, 74, 74, 126, 26
LO, HI, FLOOR, CEIL = 2396, 2492, -130, -40
PANELS = (("direct", "Tuned to 2402 to 2482 MHz", "#2a78d6"), ("fifth", "Tuned to 480 to 498 MHz (a fifth)", "#eb6834"))


def x(mhz): return LEFT + (mhz - LO) / (HI - LO) * (W - LEFT - 24)


out = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" font-family="Segoe UI, Arial, sans-serif">',
       f'<rect width="{W}" height="{H}" fill="#fcfcfb"/>',
       f'<text x="{LEFT}" y="30" font-size="19" font-weight="600" fill="#0b0b0b">2.4 GHz heard directly, and with the receiver tuned to a fifth of it</text>',
       f'<text x="{LEFT}" y="52" font-size="13" fill="#52514e">Bars from the median to the strongest reading at each step, high-frequency input, chip RSSI in dBm</text>']
for i, (name, title, colour) in enumerate(PANELS):
    y0 = TOP + 20 + i * (PANEL + GAP)

    def y(dbm): return y0 + (CEIL - dbm) / (CEIL - FLOOR) * PANEL

    for dbm in (-120, -90, -60):
        out.append(f'<line x1="{LEFT}" x2="{W - 24}" y1="{y(dbm):.1f}" y2="{y(dbm):.1f}" stroke="#e1e0d9"/>')
        out.append(f'<text x="{LEFT - 8}" y="{y(dbm) + 4:.1f}" font-size="12" text-anchor="end" fill="#898781">{dbm}</text>')
    out.append(f'<text x="{LEFT}" y="{y0 - 4}" font-size="13" font-weight="600" fill="#0b0b0b">{title}</text>')
    rows = [r for r in csv.DictReader(open(HERE / "data" / f"{name}.csv")) if LO < float(r["heard_mhz"]) < HI]
    wide = min(9, (x(HI) - x(LO)) / len(rows) - 2)
    for r in rows:
        a, b = y(float(r["max_dbm"])), y(float(r["median_dbm"]))
        out.append(f'<rect x="{x(float(r["heard_mhz"])) - wide / 2:.1f}" y="{a:.1f}" width="{wide:.1f}" height="{max(1.5, b - a):.1f}" rx="1.5" fill="{colour}"/>')
base = TOP + 20 + 2 * PANEL + GAP
for mhz in range(2400, 2491, 10):
    out.append(f'<text x="{x(mhz):.1f}" y="{base + 18}" font-size="12" text-anchor="middle" fill="#898781">{mhz}</text>')
out.append(f'<text x="{(LEFT + W - 24) / 2}" y="{base + 38}" font-size="13" text-anchor="middle" fill="#52514e">Frequency of the signal in MHz (5 times the tuning in the lower panel)</text></svg>')
OUT.write_text("\n".join(out) + "\n", encoding="utf-8", newline="\n")
print(OUT)
