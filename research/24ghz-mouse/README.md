# LR2021 at 2.4 GHz • 17 December 2026

A T-Display-P4 with LR2021 firmware 1.24 measured changes in received power during two rounds of mouse movement and clicking. The hit fractions were very similar. This experiment did not decode movement, button state or a device identity. No nRF24L01+ was on the bench.

![Received power during the movement and click windows](M170-actions.png)

## Reproduce the results

From this directory, use Python 3.10 or newer. No hardware or external packages are needed to process the CSV files.

    python compare.py
    python -m unittest

The optional `--window BYTES SENT VALID US` argument calculates goodput from a separate packet test. Supply useful bytes per record, total records sent, unique complete records verified at the receiver and elapsed microseconds including gaps. Do not use sweep counts as packet counts.

## Power measurements

The signal source was a Logitech M170 (M-R0060) with its USB receiver absent. The LR2021 swept in receive mode. Each reported cell contains a peak from a group of the 64 sweep points. Adjacent cells can share a boundary point. The centers in the files are labels, not measured carrier frequencies. Absolute power was not calibrated and no manual frequency correction was recorded.

| Trial | Span in MHz | Reported cells | Updates per second |
| --- | --- | ---: | ---: |
| [Chip timing](timing.csv) | 2405–2474 | 16 | 5.54 |
| [Host timing](timing.csv) | 2405–2474 | 16 | 3.87 |
| [Chip timing](timing.csv) | 2458–2474 | 12 | 7.70 |
| [Wide mouse run](wide.csv) | 2405–2474 | 32 | 5.38 |
| [Focused mouse run](focused.csv) | 2436–2474 | 12 | 9.27 |
| [Movement and clicks](actions.csv) | 2436–2474 | 12 | 9.27 |

Rates use the change in the board counter divided by elapsed host time between the first and last reads. The wide mouse run uses the first cell's valid sample count. Other runs use the completed sweep count. The three short timing trials ran for about five seconds each. The faster focused run changed span and reporting granularity. Its rate does not establish a speedup at fixed bandwidth.

For the action trial, keep the mouse off for 10 s, switch on and leave still for 10 s, then alternate 12 s of continuous movement and 12 s of stationary left-clicking twice. Switch off for the last 10 s. Timestamps describe the audio cues. They do not measure reaction time or individual clicks.

The three mouse CSVs contain elapsed seconds, cue label, seconds since that cue, a counter and one dBm reading per cell. Keep the first observation of each counter and skip the first two seconds after each audible transition. Count a hit when any cell centered at or above 2458 MHz exceeds −64 dBm. This reuses the region selected during the earlier focused test and avoids persistent background energy near 2437 MHz.

| Phase | Sweeps above threshold | Fraction |
| --- | ---: | ---: |
| Off, both windows | 0 / 156 | 0% |
| Still | 1 / 68 | 1.5% |
| Moving | 25 / 180 | 13.9% |
| Clicking | 23 / 170 | 13.5% |

See the [wide sweep](M170-sweep.png) and [focused sweep](M170-fast.png) for the earlier trials. The separate [single-pass band survey](band.csv) used 84 half-MHz-offset centers from 2400.5 to 2483.5 MHz. Its median was −108.5 dBm and its peak was −66 dBm. The −64 dBm cutoff approximates the Nordic power indicator only. Packet sensitivity, filter bandwidth and observation timing are separate considerations.

## Packet airtime model

For a 128-byte record the model gives **432.69 µs** at 2.6 Mbps uncoded FLRC and **642 µs** at 2 Mbps Enhanced ShockBurst with a four-byte address. The Nordic side needs four 32-byte frames. With eight useful bytes and a three-byte address the Nordic side is faster (60.5 vs 63.46 µs).

- Fixed-length FLRC uses 32 AGC bits, 21 timing bits, 32 sync bits and two CRC bytes per frame. The 3/4 coding case adds six tail bits before coding. See [Semtech LR2021](https://www.semtech.com/products/wireless-rf/lora-plus/lr2021), datasheet sections 18.2–18.4.
- Enhanced ShockBurst uses an eight-bit preamble, a three- to five-byte address, nine control bits and two CRC bytes per fragment. See the [Nordic product specification](https://docs-be.nordicsemi.com/bundle/nRF24L01P_PS_v1.0/raw/resource/enus/nRF24L01P_PS_v1.0.pdf#page=28), sections 6.4 and 7.3.

The estimates omit acknowledgments, retries, fragmentation metadata, host overhead and interframe gaps. To exceed 2 Mbps of useful data at 128 bytes with zero loss, the mean overhead beyond the modeled FLRC frame must stay below 79.31 µs. A future test could check for 20,000 verified records in each of five 10-second windows at no more than 1% loss. Compare with the separate [915 MHz two-radio results](../dual-lr/FLRC.md) for an example of the effect of host overhead.
