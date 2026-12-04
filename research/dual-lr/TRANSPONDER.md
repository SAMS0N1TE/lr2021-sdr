# Live linear transponder on two LR2021s

[Two LR2021s](README.md) / Transponder

Console command: `xpond <rx MHz> [shift Hz, default -5000] [1..60 s] [pPOWER half-dB, default -18]`
([transponder.c](../../firmware/esp32p4/main/transponder.c)). f1 + shift must
be in an ISM band (902-928 or 433.05-434.79 MHz).

Radio A streams 125000 pairs/s of IQ16 (LoRa source 2, BW 31.25 kHz route) at
f1 through the checked extended FIFO. Its samples are scaled to radius 48 and
written to a ring in PSRAM. Radio B plays the ring back at f2 = f1 + shift
through the ROM 1.24 I/Q playback path (OOK packet setup and command 0x0293),
refilling its 1 KiB TX FIFO while A is still receiving. Any signal inside A's
window is re-radiated, as in a bent-pipe satellite transponder.

## Results

| Measure | Value |
| --- | --- |
| Radio A, validated bytes | 1.13 MB in 2 s, 1.65 MB in 3 s, no recovery |
| Radio B, TX FIFO minimum fill | 218 bytes, no underflow |
| Playback run length (ROM limit) | 32767 pairs, 262 ms at 125 kS/s |
| Gap between chained runs | 2.65 ms average, 2.69 ms max (99.0% duty) |
| Ring trimmed (TCXO rate mismatch plus gaps) | 4241 pairs dropped in 2 s |
| Round trip A -> air -> B -> air | about 8 ms (2 ms resolution) |

## Staircase check

50 ms after B starts, a 20 ms tone at baseband -shift is added to B's output.
It lands on f1, A hears it, B re-sends it at f1 + shift, and so on. A
measures power in 1 ms blocks at five bins and prints each onset.

| Bin | Onset after the ping | Level over base |
| --- | ---: | ---: |
| f1 (the ping) | 2 ms | +33 dB |
| f1 + shift | 10 ms | +31 dB |
| f1 + 2 x shift | one round trip later | +24.5 dB |

Gain cap: A's samples are scaled by at most 48 / (c x noise RMS), with the
noise measured over 100 ms before B starts. With both radios in one box
(B's -9 dBm reaches A at about -39 dBm), c = 10 runs at a loop gain near 1
and every bin fills; c = 40 keeps the staircase readable.

## Limits

- Latency comes from tone onsets at 1 ms block resolution; a correlated
  burst would be finer.
- The passband is the 31.25 kHz route. A decimated wider route (250k or
  500k) would widen it.
- Each 262 ms playback run ends in a 2.65 ms gap.
