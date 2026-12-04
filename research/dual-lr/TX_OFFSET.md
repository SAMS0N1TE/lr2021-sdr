# LR2021 transmit sits above the crystal its receiver measures

[Two LR2021s](README.md) / TX offset

Two LR2021 boards: radio B of the two-Ebyte P4-NANO, and a LilyGO
T-Display-P4 with an LR2021.

## Method

- Reference: the PSS of a local LTE cell, which holds 50 ppb.
- Receive side: the radio's own cell capture (576 kS/s, 49 ms, as in
  [CELL](CELL.md)) against the PSS. The 5 ms phase gives the offset modulo
  200 Hz; a prior (a GPS calibration or the last value) picks the step.
- Transmit side: the radio keys a plain carrier at 903.0015 MHz, dithered
  across the synthesizer's 122 Hz steps. One HackRF capture holds both the
  cell and the LR2021 carrier, so the HackRF's own frequency error cancels.

## Results

| Radio | Crystal, receive side (ppm) | Transmit over that crystal value (ppm) |
| --- | --- | --- |
| Ebyte E80, radio B | -0.048 (GPS calibration -0.03..-0.06; cell -0.047, -0.050) | +0.044 |
| T-Display-P4 LR2021 | -0.244..-0.249, warm | +0.065, +0.064, +0.067 (three runs) |

- Both parts transmit 0.04-0.07 ppm above the crystal value their own
  receiver measures: 40-60 Hz at 903 MHz. The offset was the same at -9 and
  0 dBm on B.
- A transmit correction must add this offset to the receive-side crystal
  value. With it, B's FT8 carrier landed 0.2 Hz from the aim
  (903001499.8 Hz), and the T-Display's within about 15 Hz (its offset still
  moves with warm-up).
- Over the air, with both corrections in, the T-Display decoded B's FT8 at
  915.0 MHz in USB mode: SNR +7 dB, time offset -0.1 s, 1488 Hz audio.

Carrier error at 903.0015 MHz, one HackRF capture each:

| Radio | Correction | Error (Hz) |
| --- | --- | ---: |
| T-Display-P4 | none | -163 |
| T-Display-P4 | crystal -0.249 ppm + transmit +0.055 ppm | +14.6 |
| Ebyte E80, radio B | crystal -0.050 ppm only | +40 |
| Ebyte E80, radio B | crystal + transmit +0.044 ppm | +0.2 |

## T-Display warm-up

| Time after boot | Crystal (ppm) |
| --- | --- |
| 1-2 min | -0.29 |
| about 5 min and later | -0.244..-0.249 |

Seen after two reboots. Calibrate warm. The Ebyte radio showed no such move.
