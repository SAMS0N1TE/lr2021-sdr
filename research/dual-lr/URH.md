# Burst capture, classing and replay on two LR2021s

[Two LR2021s](README.md) / Burst replay

Radio A transmits at -9 dBm; radio B captures IQ8 at 250000 pairs/s. The
workflow follows Universal Radio Hacker: capture a burst, measure it, decode
it, send it again.

## Source 0 is level-normalised; source 1 keeps the envelope

- **Source 0** (FSK setup, RX filter code 26, route rate 250000) reads about
  9 dB over the floor for every burst at fixed gain steps 2, 4 and 8. That
  includes FSK packets and LoRa packets received at -25 dBm. The floor sits
  near 35 (IQ8 power units) in every case.
- On-off keying at source 0: each off chip dips for about 90 us, then the
  level climbs back to near the on level. The dip lasts the same at 2400,
  4800 and 9600 chips/s. Sliced at any fixed level, "1010" reads "1101", and
  edge slicing on dB fails too because the climb back reads as a rising edge.
- Phase coherence on source 0 stays high through the off chips: the level
  stage lifts whatever residual carrier is left.
- **Source 1** with input code 27 runs at 8 MHz / 32 = 250000 pairs/s, the
  same rate as source 0. SNR is 11 dB at gain step 4 and 15-16 dB at step 8,
  and the off chips are intact. OOK decodes exactly at 2400, 4800 and 9600
  chips/s (18/18 bytes each).
- Source 1 at code 27 suits narrow signals only. An FSK packet 20 kHz off
  centre with +-20 kHz deviation lost one tone at the converter filter and
  read as OOK. Capture FSK on source 0 and OOK on source 1.

## Replay loop (A sends, B checks)

- From a capture, the 16 bits after the longest 1010 preamble are the sync
  word, and whole bytes after that are the payload. A re-sends with the
  measured centre, baud and deviation (FSK, 16-bit sync, preamble at least
  16 bits), or chip by chip from the start of the preamble for OOK.
- Arm the capture only once the sender starts. Otherwise a neighbouring
  5 ms burst near 915 MHz can be caught first.

| Signal | Replays | Exact | Edited payloads |
| --- | ---: | ---: | ---: |
| FSK, 38400 baud, +-20 kHz | 3 | 3 | 1 |
| OOK, 4800 chips/s (25 bytes, trailing chips included) | 4 | 4 | 1 |

## LoRa from IQ8

At source 0, 250000 pairs/s, a LoRa SF7 BW62.5 packet reads as one-signed
frequency slopes: the p2..p98 swept span is 58.6 kHz and the median slope
gives SF 6.8. Every packet from a nearby LoRa mesh was classed as SF7 BW62.5
up-chirps.
