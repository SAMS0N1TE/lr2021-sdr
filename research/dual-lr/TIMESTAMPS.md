# LR2021 event timestamps across two radios

[Two LR2021s](README.md) / Timestamps

B sends FLRC packets, A receives, and both radios timestamp the same packet
in hardware. The host puts both timestamps on one CPU clock. This is the
base for time sync and time-difference location between units.

## Commands

Formats from the open `lr2021` Rust crate (0.15.0, cmd_common.rs).

- SetTimestampSource 0x0216, one byte: `index << 4 | source`. Three slots
  (0-2). Sources: 0 none, 1 TX done, 2 RX done, 3 sync, 4 header.
- GetTimestampValue 0x0217, one byte: the slot. The reply is a big-endian
  u32 in HF clock ticks: the time from the event to this request (per the
  crate, to the SPI NSS falling edge of the request). It is not valid across
  a sleep.
- These runs used B slot 0 = TX done, A slot 0 = sync, A slot 1 = RX done.

## Putting both radios on one clock

- Each read also takes the CPU cycle count just before the request frame
  goes out. The event lands at `cycles - ticks / f_tick` on the CPU clock,
  for either radio.
- The latched value stays until the next event of that kind, so it can be
  read K times. Each read places the event early by however long the request
  took to reach the chip, so the right estimator depends on the read path
  (below).
- Tick rate: read one latched event, wait 200 ms, read it again. Both radios
  measured 31.99978-31.99994 MHz against the P4's clock, within 0.3-3.5 ppm
  of each other. The shared offset of about -5 ppm is most likely the P4's
  crystal.
- **A radio in standby RC counts on the RC oscillator.** With B falling back
  to STBY_RC after each TX (0x0206 = 1), its tick read 32.025 MHz (+780 ppm
  against A) and one event scattered by 1.1-1.4 us between reads. With
  fallback FS (0x0206 = 3) both problems go away. Keep a timestamping radio
  on the TCXO (FS, RX or STBY_XOSC).
- **Check every reply's status.** A read clocked before the answer is ready
  returns the IRQ word with status OK (2), not data (3). Its small "ticks"
  look like the best read. Reject anything but a data reply.

## Two read paths need two estimators

64 back-to-back reads of one latched event per radio:

- **B** (one SPI driver transaction per read): estimates spread over about
  2 us below a hard ceiling. Host delay before the request only ever puts the
  event early, so **the latest of K** is right, as NTP keeps the fastest
  round trip.
- **A** (register-level frames in burst mode): a tight bulk that wanders
  slowly by about +-0.5 us over tens of reads, plus rare reads up to 0.8 us
  late. The latest of K picks exactly those, so **the median of K** is right.

## Results

A and B a few cm apart, 915 MHz, -9 dBm, 64-byte packets, B on FS fallback.
Every packet was received and timed (300 of 300 in each run). "Sigma" is
IQR-based, per packet.

Both radios on the latest of K:

| Rate kbps | K | A RX done - B TX done | Sigma | B same event twice | A same event twice |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 1300 | 6 | 4455 ns | 427 ns | 228 ns | 372 ns |
| 1300 | 16 | 4845 ns | 449 ns | 157 ns | 569 ns |
| 1300 | 48 | 5154 ns | 245 ns | 118 ns | 346 ns |
| 2600 | 16 | 3822 ns | 438 ns | 159 ns | 525 ns |
| 650 | 16 | 5509 ns | 456 ns | 165 ns | 536 ns |
| 260 | 16 | 12952 ns | 535 ns | 147 ns | 511 ns |

Per estimator:

| A, B estimator | K | A RX done - B TX done | Sigma | A same event twice | B same event twice |
| --- | ---: | ---: | ---: | ---: | ---: |
| latest, latest | 16 | 4352 ns | 474 ns | 621 ns | 190 ns |
| median, latest | 16 | 4020 ns | 191 ns | 129 ns | 171 ns |
| median, latest | 32 | 3894 ns | **135 ns** | 108 ns | 151 ns |

- **With A on the median, one packet places A's receive against B's send to
  0.135 us (40 m of radio path) at K 32.** K 32 costs about 1.5 ms of reads
  a packet.
- The median of a run repeats to about 50 ns between runs at the same
  settings, so averaging a few hundred packets reaches tens of ns.
- B's read noise falls as K rises: 1.4 us at K 1, 0.16 us at K 16, 0.12 us
  at K 48.
- The offset is the receiver's delay. It grows with symbol time (3.8 us at
  2600 kbps, 4.5 at 1300, 5.5 at 650, 13 at 260) and also moves with the
  estimator and K. Calibrate at the rate, estimator and K that will be used.
- Sync to RX done on A: 346.0 us at 1300 kbps for 64 bytes (512 payload bits
  = 394 us), 162.7 us at 2600 (197 us), 690.6 us at 650 (788 us). The sync
  event fires about 12% into the payload, or the payload count starts before
  the bytes it holds. Not explained.
- With A's control SPI at 2 MHz instead of 16 MHz, A's spread grew to 1.8 us
  and its offset moved by about 4 us, close to one byte at 2 MHz less one
  byte at 16 MHz. The chip seems to latch the count around the first SPI
  byte, not exactly at the NSS edge, so a fast control clock is part of the
  precision.

## Limits

- A sits in continuous RX and is polled by a receive task at the same time.
  Whether its remaining spread comes from the chip being busy in RX or from
  its SPI path is not separated. Why A's reads wander is not known; it looks
  like a beat between the chip's latch and another clock.
- Time-difference location between two hosts needs one packet heard by both
  as the common event; not done yet.
