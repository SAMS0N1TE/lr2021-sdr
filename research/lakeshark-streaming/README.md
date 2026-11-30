# LakeShark port: raw routes over Ethernet

[Research index](../../docs/research.md) / LakeShark port: raw routes over Ethernet

How far the LR2021's raw I/Q routes stream in LakeShark, the ESP32-P4
firmware that carries this repository's capture engine on the same LilyGO
T-Display-P4 LR2021 (ROM 1.24), and what had to change for the 576 kS/s
route to hold. LakeShark serves the bridge protocol over TCP; these runs used
the board's RJ45 at 100 Mbit/s, cabled to a Windows PC through a USB-C
ASIX adapter. Measured on 2026-11-30.

Tags follow the rest of this repository: **[HW]** run on the board,
**[RE]** taken from earlier work here or from lr2021-re and not rerun.

## Status

| Question | Result |
| --- | --- |
| Does source 2 (125k CS16, the route every LakeShark receiver uses) stream over Ethernet? | **Yes** [HW]: 20 s clean, worst gap 1009 of 2048 µs, FIFO peak 508 |
| Does source 0 (576k IQ8, 1.152 MB/s) stream? | **It overflowed within 0.1 to 0.9 s.** After the two fixes below: **3 of 3 sixty-second runs clean** [HW], 34,549,760 pairs each, worst gap 649 to 661 of 889 µs, FIFO peak at most 762 of 1024 |
| Why did it overflow? | The live loop slept too long between drains, and a CartoCore worker on the capture core held the capture task up to 475 µs after its timer fired [HW] |
| Does source 1 at 1 MS/s (2 MB/s) stream? | **No** [HW], even busy-polling on the board with no network: overflow at 48 ms. A single FIFO read (up to 1020 bytes) took up to 431 µs of the 512 the FIFO holds. As here: 1 MS/s input needs the on-chip down-conversion |
| Do DMA FIFO reads help? | No difference on source 2 over 30 s, and they did not rescue 576k or 1M [HW] |
| Does the gain readback ([agc-readback](../agc-readback/README.md)) work in LakeShark? | **Yes** [HW]: step 13 of 13 under AGC in LoRa RX, gain value 138 to 141, RSSI -103 to -113 dBm on a quiet channel |
| How much of the chip DDC's int8 output did LakeShark use? | About two bits less than it could: shift 6 left values within ±32, and on noise they peaked near ±13. Shift 5 (±64) roughly triples the levels seen [HW] |

## FIFO margin per route

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../../docs/images/lakeshark-fifo-margin-dark.png">
  <img alt="Bars per route: the time the 1024-byte FIFO holds against the worst gap between FIFO services. Source 2 125k: 1,009 of 2,048 µs, clean. Source 0 576k before: 1,208 of 889 µs, overflow. Source 0 576k after: 661 of 889 µs, clean for 3 × 60 s. Source 1 1M: 503 of 512 µs, overflow in 48 ms." src="../../docs/images/lakeshark-fifo-margin-light.png">
</picture>

A route holds while its worst service gap stays inside the time the FIFO takes
to fill: 2048 µs at 500 kB/s, 889 µs at 1.152 MB/s, 512 µs at 2 MB/s. The
1M run's gap (503 µs) is measured between drains and leaves out the read
itself, which is why it overflowed with a gap under 512.

## Finding 1: the live loop's sleep [HW]

LakeShark's live capture loop sleeps on an interrupt-dispatched `esp_timer`
between drains, so the idle task and the rest of core 0 get time. At up to
500 kB/s it sleeps up to 400 µs. Above that it slept **a quarter of the
remaining FIFO headroom**, and at 576k that let the FIFO reach 858 of 1024
bytes before the next read. The board's own timing showed wakes up to 150 µs
late and level queries up to 162 µs, so any extra delay overflowed it.

A busy-polling run of the same route (`lora lrroute 910525 s0-576 13 2`,
no network) held for 2 s with a worst gap of 724 to 781 µs. It still held
with Ethernet saturated either way (86 Mbit/s out, 57 Mbit/s in), so the
network was not the cause.

Above 500 kB/s the loop now sleeps only while the FIFO stays under three
quarters full at the wake, after allowing 320 µs for a late wake and a slow
level query; otherwise it drains again at once. At 576k that is still about
190 µs of each ~400 µs cycle. Source 2, at exactly 500 kB/s, keeps the old
rule. With this alone, 60 s runs held in 4 of 5 and 30 s runs in 2 of 4, and
2 of 35 three-second starts still overflowed in their first 0.32 s. Two runs,
one before this change and one after, also ended on a single 138 ms stall
inside a FIFO read; its cause was not found, and it did not recur in the 33
runs after Finding 2's fix.

## Finding 2: a neighbour on the capture core [HW]

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../../docs/images/lakeshark-core0-wakes-dark.png">
  <img alt="Dot plot of the worst capture-task resume delay per 3 s start, thirty starts each. With carto-idle on core 0: 29 of 30 clean, three starts 435 to 475 µs late, one of which overflowed at 0.21 s. With carto-idle on core 1: 30 of 30 clean, worst 211 µs." src="../../docs/images/lakeshark-core0-wakes-light.png">
</picture>

The remaining failures were at stream start. The loop's own counters split
each wake into timer lateness (interrupt time minus deadline) and resume
lateness (task resume minus interrupt time). The interrupt fired on time,
within 25 to 177 µs, but the capture task, top priority on core 0, resumed
up to **475 µs** after it. To find out who held the core, the timer interrupt
now records the task it interrupted (`xTaskGetCurrentTaskHandleForCore` on its
own core); `lrbridge status` prints it for the worst wake.

Every late wake (3 of 30 starts, 435 to 475 µs) had `carto-idle` running:
LakeShark's map-engine worker. It runs one priority above idle, with its stack
in PSRAM and the P4's PIE vector unit enabled, and was pinned to core 0
because the console created it there. A task that low cannot normally hold
off a top-priority one, so something it does stalls the switch. Which step
that is (PSRAM or cache maintenance from its SD reads, or the PIE state) is
not identified. Pinned to core 1, the UI's core where it sits below the UI:
**30 of 30 starts clean**, worst resume 211 µs and none over 250, and the
three 60 s runs in the status table.

The general rule for anyone porting the capture engine: keep the capture
core free of background work that touches PSRAM, cache or coprocessor state,
not only of higher-priority tasks.

## Finding 3: 1 MS/s on LakeShark [HW]

At 2 MB/s the 1024-byte FIFO fills in 512 µs. On LakeShark a single FIFO read of up to 1020 bytes
at 26.67 MHz SPI took up to 431 µs including BUSY waits, and each pass also
makes two level queries (about 32 µs each, up to 162 µs) and a flag check
every 4 KB. The busy-polling run overflowed at 48 ms, and DMA reads made no
difference. That agrees with this repository's own result
([custom firmware](../../docs/custom-firmware.md#results-on-the-board-november-2026),
[RE]): a host-drained 1 MS/s stream overflows within milliseconds, and the
way to take 1 MS/s in is the on-chip down-conversion, which delivers 125k
pairs/s with no overruns. LakeShark has that route (its "chip wide"), but the
board measured here had it switched off by a saved setting. Predicted level
reads were not ported: they were never shown to help on hardware here either.

## Finding 4: the board's Ethernet receive ring [HW]

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../../docs/images/lakeshark-ethernet-rx-dark.png">
  <img alt="TCP throughput with 6 versus 16 receive buffers. PC to board: 4.2 to 54.5 Mbit/s median. Board to PC: 81.9 and 81.5 Mbit/s, unchanged. The PC resent 3.9% of its segments before and 0.06% after." src="../../docs/images/lakeshark-ethernet-rx-light.png">
</picture>

Not the radio, but it limits anything sent to the board over the cable, such
as a transmit upload. LakeShark's RJ45 build had 6 EMAC receive buffers. A PC
bursting into the board's 32 KB TCP window overflowed them: uploads ran at
3.6 to 4.7 Mbit/s with 3.9% of segments resent, while sending from the board
ran at about 81 Mbit/s. With 16 buffers (the least ESP-IDF's software flow
control accepts) and PAUSE frames advertised, uploads run at 52 to 56 Mbit/s
with 0.06% resent. The cost is 15.4 KB of internal DMA RAM, which LakeShark
won back most of by moving three lightly used task stacks to PSRAM.

## Finding 5: the chip DDC's output range [HW]

LakeShark's chip-wide route runs [ddc.bin](../../docs/custom-firmware.md) on
source 1 with CIC2 ÷8 (gain 64). Source 1 carries 6-bit values under the FSK
setup the raw routes use, so a shift of 6 leaves the int8 output within ±32.
Read through LakeShark's rtl_tcp server on noise, the I/Q peaked near ±13 with
48 distinct levels; with shift 5, 79 levels. Shift 4 would fill the int8 but
can wrap: the fs/4 mix can turn -32 into +32, and 32 × 64 / 16 = 128.
Whether `ddc.c` saturates its output was not checked (its source is not in
this repository), so shift 5 is the safe choice until it is.

## Reproduce

LakeShark side (its repository): `eth perf` on the board's console and
`tools/eth_perf.py <board>` for Ethernet; `lora lrroute`, `lrbridge status`
and `bench/lr2021sdr/bridge_test.py --tcp <board> --route 1 --gain 13` for the
routes. [`tools/bridge_runs.py`](tools/bridge_runs.py) repeats bridge streams
and logs each run with the board's timing; its settings are in its header.

Data: [`data/measurements.json`](data/measurements.json) (every value with
the run it came from) and [`data/runs.csv`](data/runs.csv) (one row per
bridge run: host result plus the board's drain and wake timing). Redraw the
figures with Python and matplotlib:

```sh
python research/lakeshark-streaming/tools/plot_lakeshark_streaming.py
```

The colours are a validated colourblind-safe pair for both light and dark
backgrounds; each figure is written in both, and the page picks one to match
the reader's theme.

## Provenance and licences

LakeShark is a separate project under the GNU GPL v3; this repository is MIT.
Nothing from LakeShark's source is included here. This report records
measurements and describes LakeShark's behaviour and console commands in its
own words; the fixes it mentions live in LakeShark, not in this repository.
The two scripts in [`tools/`](tools/) were written for this report and are
MIT like the rest of the repository. `bridge_runs.py` runs LakeShark's own
tools as separate programs and only reads their text output, so it needs a
LakeShark checkout to run but carries none of its code.
