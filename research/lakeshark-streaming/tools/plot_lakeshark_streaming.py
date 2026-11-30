#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Draw the LakeShark streaming results into docs/images, light and dark.

    python research/lakeshark-streaming/tools/plot_lakeshark_streaming.py

Reads ../data/measurements.json and ../data/runs.csv. Writes, each as
-light.png and -dark.png:
  lakeshark-fifo-margin    time the 1024-byte FIFO holds vs worst service gap, per route
  lakeshark-core0-wakes    worst capture-task resume delay per 576k start, by carto-idle's core
  lakeshark-ethernet-rx    TCP throughput each way with 6 vs 16 EMAC receive buffers
Colours: the dataviz reference palette (blue and orange slots, validated for
both surfaces), status red only for an overflow. Needs matplotlib.
"""
import csv
import json
import random
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

here = Path(__file__).resolve().parent
data = here.parent / "data"
out = here.parents[2] / "docs" / "images"

THEMES = {
    "light": dict(surface="#fcfcfb", ink="#0b0b0b", ink2="#52514e", muted="#898781", grid="#e1e0d9",
                  axis="#c3c2b7", band="#e1e0d9", s1="#2a78d6", s2="#eb6834", critical="#d03b3b"),
    "dark": dict(surface="#1a1a19", ink="#f0efec", ink2="#c3c2b7", muted="#898781", grid="#2c2c2a",
                 axis="#383835", band="#383835", s1="#3987e5", s2="#d95926", critical="#d03b3b"),
}


def frame(ax, t, grid_axis):
    ax.set_facecolor(t["surface"])
    for side in ("top", "right"):
        ax.spines[side].set_visible(False)
    for side in ("left", "bottom"):
        ax.spines[side].set_color(t["axis"])
    ax.tick_params(colors=t["ink2"], labelsize=10)
    ax.grid(axis=grid_axis, color=t["grid"], linewidth=0.8)
    ax.set_axisbelow(True)


def figure(t, size):
    fig, ax = plt.subplots(figsize=size, layout="constrained")
    fig.patch.set_facecolor(t["surface"])
    return fig, ax


def titles(fig, ax, t, title, subtitle):
    ax.set_title(subtitle, loc="left", color=t["ink2"], fontsize=10.5, pad=10)
    fig.suptitle(title, x=0.01, ha="left", color=t["ink"], fontsize=14, fontweight="semibold")


def save(fig, name, mode):
    path = out / f"{name}-{mode}.png"
    fig.savefig(path, dpi=170, facecolor=fig.get_facecolor())
    plt.close(fig)
    print("wrote", path.relative_to(here.parents[2]))


def fifo_margin(m, t, mode):
    keys = ["source2_125k_cs16", "source0_576k_iq8_before", "source0_576k_iq8_after", "source1_1m_iq8"]
    rows = [m["routes"][k] for k in keys][::-1]
    fig, ax = figure(t, (10, 5.2))
    frame(ax, t, "x")
    y = range(len(rows))
    ax.barh(y, [r["fifo_holds_us"] for r in rows], height=0.62, color=t["band"], edgecolor=t["surface"],
            linewidth=2, label="Time the 1024-byte FIFO holds", zorder=2)
    ax.barh(y, [r["worst_gap_us"] for r in rows], height=0.3, color=t["s1"], edgecolor=t["surface"],
            linewidth=2, label="Worst gap between FIFO services", zorder=3)
    for i, r in enumerate(rows):
        over = r["worst_gap_us"] >= r["fifo_holds_us"] or "overflow" in r["outcome"]
        end = max(r["fifo_holds_us"], r["worst_gap_us"])
        ax.text(end + 35, i + 0.08, f'{r["worst_gap_us"]:,} of {r["fifo_holds_us"]:,} µs',
                va="center", color=t["ink"], fontsize=10)
        ax.text(end + 35, i - 0.2, ("▲ " if over else "") + r["outcome"], va="center", fontsize=9.5,
                color=t["critical"] if over else t["ink2"])
    ax.set_yticks(list(y), [r["label"] for r in rows], color=t["ink"])
    ax.set_xlim(0, 2900)
    ax.set_xlabel("Microseconds", color=t["ink2"])
    leg = ax.legend(loc="lower right", frameon=False, fontsize=9.5, labelcolor=t["ink2"])
    titles(fig, ax, t, "LR2021 FIFO margin in LakeShark's bridge, over Ethernet",
           "A route holds while its worst service gap stays inside the time the FIFO takes to fill.")
    save(fig, "lakeshark-fifo-margin", mode)


def core0_wakes(runs, t, mode):
    groups = [("s0_576k_starts", "carto-idle on core 0\n(with the capture)"),
              ("s0_576k_starts_carto_core1", "carto-idle on core 1")]
    fig, ax = figure(t, (10, 5.2))
    frame(ax, t, "y")
    rng = random.Random(7)
    ax.axhline(250, color=t["muted"], linewidth=1, linestyle=(0, (4, 3)), zorder=1)
    ax.text(-0.56, 256, "250 µs", color=t["muted"], fontsize=9, va="bottom", ha="left")
    for gi, (label, name) in enumerate(groups):
        rows = [r for r in runs if r["label"] == label]
        xs = [gi + rng.uniform(-0.17, 0.17) for _ in rows]
        ys = [r.get("resume_late_us", 0) for r in rows]
        late = [(x, y, r) for x, y, r in zip(xs, ys, rows) if y > 250]
        ax.scatter(xs, ys, s=46, color=t["s1"] if gi else t["s2"], edgecolor=t["surface"], linewidth=1.2,
                   zorder=3, label=f"{name.splitlines()[0]}: {sum(r.get('ok', False) for r in rows)} of {len(rows)} starts clean")
        for x, y, r in late:
            if not r.get("ok", True):
                ax.scatter([x], [y], s=150, facecolor="none", edgecolor=t["critical"], linewidth=1.8, zorder=4)
        if late:
            right = max(x for x, _, _ in late) + 0.08
            top = max(y for _, y, _ in late)
            holders = sorted({r["holder"] for _, _, r in late})
            ax.text(right, top + 4, f'{len(late)} starts woke {min(y for _, y, _ in late):.0f}-{top:.0f} µs late,\n'
                    f'every time with {" / ".join(holders)} running on core 0', color=t["ink"], fontsize=9.5, va="center")
            bad = [r for _, _, r in late if not r.get("ok", True)]
            if bad:
                ax.text(right, top - 40, "▲ one of them overflowed the FIFO at %.2f s" % bad[0]["elapsed_s"],
                        color=t["critical"], fontsize=9.5, va="center")
    ax.set_xticks([0, 1], [g[1] for g in groups], color=t["ink"])
    ax.set_xlim(-0.6, 1.6)
    ax.set_ylim(0, 560)
    ax.set_ylabel("Worst resume delay after the wake timer (µs)", color=t["ink2"])
    ax.legend(loc="upper right", frameon=False, fontsize=9.5, labelcolor=t["ink2"])
    titles(fig, ax, t, "What held the LR2021 capture task at stream start",
           "Thirty 3 s starts of the 576k raw route each; one dot per start.  The timer fired on time, the task resumed late.")
    save(fig, "lakeshark-core0-wakes", mode)


def ethernet(m, t, mode):
    e = m["ethernet"]
    configs = [("rx_buffers_6", "6 receive buffers", "s2"), ("rx_buffers_16_pause", "16 receive buffers + PAUSE", "s1")]
    dirs = [("pc_to_board_mbit", "PC → board"), ("board_to_pc_mbit", "Board → PC")]
    fig, ax = figure(t, (10, 4.6))
    frame(ax, t, "x")
    h = 0.28
    for di, (key, name) in enumerate(dirs):
        for ci, (cfg, label, slot) in enumerate(configs):
            vals = sorted(e[cfg][key])
            n = len(vals)
            mid = vals[n // 2] if n % 2 else (vals[n // 2 - 1] + vals[n // 2]) / 2
            y = di + (ci - 0.5) * (h + 0.06)     # before above after; the axis is inverted below
            ax.barh(y, mid, height=h, color=t[slot], edgecolor=t["surface"], linewidth=2, zorder=3,
                    label=label if di == 0 else None)
            if n > 1:
                ax.errorbar(mid, y, xerr=[[mid - vals[0]], [vals[-1] - mid]], fmt="none", ecolor=t["ink2"],
                            elinewidth=1.2, capsize=4, capthick=1.2, zorder=4)
            ax.text(vals[-1] + 1.5, y, f"{mid:.1f} Mbit/s", va="center", color=t["ink"], fontsize=10)
    r6, r16 = e["rx_buffers_6"]["resent"], e["rx_buffers_16_pause"]["resent"]
    ax.text(0.8, 0.55, "PC → board: the PC had to resend %.1f%% of its segments; now %.2f%%" % (100 * r6["segments"] / r6["of"],
            100 * r16["segments"] / r16["of"]), color=t["ink2"], fontsize=9.5, va="center")
    ax.set_yticks([0, 1], [d[1] for d in dirs], color=t["ink"])
    ax.invert_yaxis()
    ax.set_xlim(0, 100)
    ax.set_xlabel("TCP throughput, Mbit/s (bar = median, whiskers = range of runs)", color=t["ink2"])
    ax.legend(loc="upper right", frameon=False, fontsize=9.5, labelcolor=t["ink2"])
    titles(fig, ax, t, "Board's RJ45 at 100 Mbit/s: the receive ring was the bottleneck",
           "6 EMAC buffers overflowed on a burst into the 32 KB TCP window.  Wi-Fi for reference: 11.6 up, 6.3 down.")
    save(fig, "lakeshark-ethernet-rx", mode)


def load_runs(path):
    """runs.csv as dicts: numbers as numbers, ok as a bool."""
    rows = []
    with open(path, newline="") as f:
        for r in csv.DictReader(f):
            for k, v in r.items():
                if k in ("label", "args", "holder") or v == "":
                    continue
                r[k] = v == "True" if k == "ok" else float(v) if "." in v else int(v)
            rows.append(r)
    return rows


def main():
    m = json.loads((data / "measurements.json").read_text())
    runs = load_runs(data / "runs.csv")
    plt.rcParams.update({"font.family": "DejaVu Sans", "axes.titleweight": "normal"})
    for mode, t in THEMES.items():
        fifo_margin(m, t, mode)
        core0_wakes(runs, t, mode)
        ethernet(m, t, mode)


if __name__ == "__main__":
    main()
