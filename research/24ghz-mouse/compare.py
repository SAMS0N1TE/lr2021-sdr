"""Compare LR2021 airtime and summarize the bundled 2.4 GHz power readings."""
import argparse
import csv
from collections import defaultdict
from math import ceil
from pathlib import Path
from statistics import median

HERE = Path(__file__).resolve().parent


def air(n):
    """Microseconds for one record, with fragmentation on the Nordic side."""
    if not 1 <= n <= 509:
        raise ValueError("One FLRC frame must fit the data and two CRC bytes")
    bits = n * 8 + 16
    plain = (32 + 21 + 32 + bits) / 2.6
    coded = (32 + 21 + 32 + ceil((bits + 6) * 4 / 3)) / 2.6

    def esb(address_bytes):
        return (8 * n + ceil(n / 32) * (8 + 8 * address_bytes + 9 + 16)) / 2

    return plain, coded, esb(3), esb(4), esb(5)


def load(name):
    with (HERE / name).open(encoding="utf8", newline="") as stream:
        return list(csv.DictReader(stream))


def rate(rows, counter):
    first, last = rows[0], rows[-1]
    elapsed = float(last["seconds"]) - float(first["seconds"])
    return (int(last[counter]) - int(first[counter])) / elapsed


def activity(rows):
    """Count each counter once. Skip the first two seconds after each cue."""
    peaks = defaultdict(list)
    seen = set()
    for row in rows:
        if row["counter"] in seen:
            continue
        seen.add(row["counter"])
        phase = row["phase"]
        if phase != "off_before" and float(row["phase_seconds"]) < 2:
            continue
        peak = max(float(row[key]) for key in list(row)[4:] if float(key) >= 2458)
        peaks[phase].append(peak)
    return {phase: (sum(v > -64 for v in values), len(values))
            for phase, values in peaks.items()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--window", nargs=4, type=int,
                        metavar=("BYTES", "SENT", "VALID", "US"),
                        help="Useful bytes per record, sent, unique valid records, elapsed us")
    args = parser.parse_args()
    print("Ideal airtime in us, including CRC16 and no acknowledgments")
    print(" bytes  FLRC 1   FLRC 3/4   ESB-3B   ESB-4B   ESB-5B  saving vs 4B")
    for n in (8, 16, 32, 64, 128, 192, 240):
        row = air(n)
        print(f"{n:6d} " + " ".join(f"{x:8.2f}" for x in row) +
              f"    {1 - row[0] / row[3]:6.1%}")
    print(f"128-byte gap budget to exceed 2 Mbps at zero loss: {512 - air(128)[0]:.2f} us")
    if args.window:
        n, sent, ok, us = args.window
        if min(n, sent, us) <= 0 or not 0 <= ok <= sent:
            parser.error("Use positive bytes, sent and duration with 0 <= valid <= sent")
        goodput = 8 * n * ok / us
        print(f"Goodput {goodput:.6f} Mbps, record loss {1 - ok / sent:.3%}")
        if goodput > 2.6:
            print("Above the raw FLRC rate. Check counts and timing units.")
        else:
            print("Exceeds single nRF24L01+ raw ceiling:", goodput > 2)

    band = [float(r["level_dBm"]) for r in load("band.csv")]
    print(f"Band: {len(band)} points, median {median(band):g}, max {max(band):g} dBm")
    trials = defaultdict(list)
    for r in load("timing.csv"):
        trials[(r["mode"], r["low_MHz"], r["high_MHz"])].append(r)
    for (mode, lo, hi), rows in trials.items():
        print(f"{lo}-{hi} MHz {mode}: {rate(rows, 'pass'):.2f} sweeps/s")
    for name in ("wide.csv", "focused.csv", "actions.csv"):
        rows = load(name)
        print(f"{name}: {rate(rows, 'counter'):.2f} updates/s")
        for phase, (hits, n) in activity(rows).items():
            print(f"  {phase:12s} {hits}/{n} above -64 dBm ({hits/n:.1%})")


if __name__ == "__main__":
    main()
