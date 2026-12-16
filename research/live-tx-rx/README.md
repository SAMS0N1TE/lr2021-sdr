# Hopping, LE Coded transmit, I/Q transmit and LoRa receive

[Research index](../../docs/research.md) / Hopping, LE Coded, I/Q TX, LoRa RX

Live transmit and receive tests between a LilyGO T-Display-P4 LR2021 and a
T-Display-P4 SX1262 about 1 m apart, internal antennas, 915 MHz at -9 dBm
unless noted. The SX1262, the ESP32-C6 on the SX1262 board (Bluetooth LE
scanner) and an RTL-SDR on the LR2021 board's USB host were the independent
receivers. Every packet carried a numbered label, and counts are distinct
labels received byte for byte.

FLRC with an SX1262 has [its own page](../flrc-over-fsk/README.md).

## Fast frequency hopping

The synthesizer word at 0xF40144 (frequency in MHz times 2^20, written with
WriteRegMem32 in standby) retunes the LR2021 without SetRfFrequency. Host
time per retune: 114 us mean against 512 us for SetRfFrequency.

25 channels, 903 to 927 MHz, 1 MHz apart, visited as 903 + (12 + 7j) mod 25.
FSK at 300 kbit/s, 75 kHz deviation, 32-bit preamble, 8-byte frames. The
SX1262 followed each hop with SetRfFrequency.

| Retune | Hops per second | Delivered |
| --- | ---: | ---: |
| 0xF40144 write in standby | 123.8 | 15,987 of 16,000 |
| SetRfFrequency | 120.7 | 15,983 of 16,000 |

The receiver has to catch the first packet to lock onto the pattern.

**Settling.** The RTL-SDR watched the carrier step 300 to 900 kHz during a
transmission: 8.79 us median from the start of the step to within 5% of
the new frequency, 5.86 to 13.18 us over 40 edges. The SPI write itself took
124.5 us median.

**Retune during the preamble.** The register can also be written after
SetTx, while the preamble is going out. At 300 kbit/s, a 512-bit preamble
was the shortest with no losses (5,400 of 5,400). 384 bits delivered 1,187
of 1,200.

## LE Coded advertising

The LR2021's own LE Coded transmit (SetBleTx with S=8 or S=2) was never
heard by the ESP32-C6: 0 of 540 for each. RTL-SDR captures of it correlate
with a `C3` preamble pattern, where LE Coded uses `3C`.

The same advertising packets built on the host (K=4 code, pattern mapping,
whitening, CRC) and sent through the LR2021's generic 2-GFSK modem at
1 Mbit/s, BT 0.5, with a `3C` preamble were reported by the C6 as LE Coded:

| Packet | 3C preamble | C3 preamble |
| --- | ---: | ---: |
| S=8 | 53 of 1,620 | 0 of 1,620 |
| S=2 | 69 of 1,620 | 0 of 1,620 |

Counts are passive scan yield: the C6 scans one channel and PHY at a time.
LE 1M extended advertising got a similar share in the same setup (12 of
270).

LE 1M advertising power steps from -19 to +8 dBm: the C6's RSSI rose 0.83,
0.66 and 0.73 dB per requested dB on channels 37, 38 and 39.

## I/Q transmit

Uploaded I/Q samples at 915 MHz, measured with the RTL-SDR.

- **Timing is accurate.** 16 of 16 pulse widths within 1.5 us and 12 of 12
  2 ms periods within 0.49 us.
- **Frequency content past about 28 kHz is compressed.** At 250,000
  samples/s, tones up to 28 kHz came out within 0.03 kHz; a 50 kHz tone came
  out at 12.2 kHz. Chirps first left their track by 2 kHz at 29.2 to
  30.5 kHz (27.3 kHz at 125,000 samples/s).
- **Amplitude moves frequency near the limit.** A 30 kHz tone came out at
  10.79, 18.75 and 27.71 kHz for sample amplitudes 12, 28 and 52. At 15 kHz
  all three were within 20 Hz.
- **FSK made from I/Q works.** The SX1262 decoded 250 kbit/s FSK generated as
  I/Q at 500,000 samples/s. Hold the last bit's tone for at least 8 more
  samples: with 0, 2, 4, 8 and 16 extra samples it received 157, 265, 278,
  280 and 280 of 280.
- AM with 5 kHz modulation on an 8 kHz offset gave balanced sidebands at
  -8.4 dBc. A real 8 kHz cosine (tones at +8 and -8 kHz) had its third
  harmonic at -21.1 dBc.

## LoRa receive

**Frequency offset.** At SF7 BW500 (LR2021 on its external antenna) the
LR2021 received every packet up to 185 kHz off frequency and none at 187 kHz. The SX1262 received at 120 kHz
and missed at 125 kHz. The LR2021's limit changes with SF.

**On-chip LoRa scan at BW500.** The [on-chip LoRa scan](../../docs/custom-firmware.md)
(CAD, then receive) on one channel, 32-symbol preamble:

| SF | Scan, 1 CAD symbol | Scan, 2 CAD symbols | Continuous RX |
| --- | ---: | ---: | ---: |
| 5 | 0 of 210 | 0 of 210 | 210 of 210 |
| 6 | 51 of 165 | 45 of 165 | 165 of 165 |
| 7 to 10 | 208 of 208 | 208 of 208 | |

At BW250, SF5 and SF6 delivered 60 of 60 with either CAD length. SF6 at
BW500 has the same symbol time as SF5 at BW250 and still lost most packets,
so symbol time alone does not explain it.

**Gain.** Automatic gain and manual step 13 received the same. Manual step 1
lost SF5 (14 of 160) and 300 kbit/s FSK (0 of 480).

## 2.4 GHz on an RTL-SDR

An R820T tuner stops well short of 2.4 GHz, but its third harmonic reaches
it. With the tuner at (RF - 14.28 MHz) / 3 and the 6 MHz IF filter, it
received the LR2021's Bluetooth LE bursts on 2402, 2426 and 2480 MHz (18 of
18). The spectrum comes out inverted and is useful for relative
measurements only.

## Not shown

- **Sensitivity.** At 1 m both radios received 100% down to the lowest
  transmit step that still reached the air. Measuring a 50% point needs an
  attenuator.
- **Distance.** Ranging needs a second LR2021; see
  [Two LR2021s](../dual-lr/README.md).
