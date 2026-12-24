# Hearing a signal at five times the tuning

[Research index](../../docs/research.md) / Odd harmonics

Tuned near 488 MHz on its high-frequency input, the LR2021 receives 2440 MHz
only 14 dB weaker than when it is tuned there directly. A square-wave mixer
loses 20 log10(5) = 14.0 dB at its fifth harmonic, so this is the mixer working
as expected, with nothing in the input path stopping the signal.

![The 2.4 GHz band swept directly and at a fifth of its frequency](../../docs/images/odd-harmonics.svg)

## Levels

An unmodulated 2440 MHz carrier from one LR2021 board, received by another one
(Meshnology W16) in I/Q, with the gain held at the same step for both readings
and the line read from an 8192-point FFT. The carrier was at +8 or 0 dBm.

| Tuned to | Harmonic | Against direct |
| --- | --- | --- |
| 488.533 MHz | 5 | 13.7 to 14.5 dB weaker, four readings at two gain steps and two levels |
| 1220.333 MHz | 2 | 35 dB weaker |
| 813.778 MHz | 3 | 37 dB weaker |

The third should lose only 9.5 dB in a square-wave mixer and does not. With the
boards swapped, the other receiver (LilyGO T-Display-P4) gave 47 to 48 dB for
it. The synthesizer divides by 8 at 488 MHz and by 4 at 814 MHz, which may be
the reason. The line at the third was close to the receiver's own residue at the
centre on the W16, so take 37 dB as a rough figure.

Sweeps with automatic gain mislead here. The strongest 2.4 GHz Wi-Fi bursts read
only 8 to 10 dB lower at a third than directly, which says nothing about
sensitivity. Use a steady carrier and a fixed gain step for levels. The figure
above is such a sweep (T-Beam 1W2, `pram sweep`, 100 to 200 readings a step) and
only shows that the band is heard.

## Where to tune

The mixer oscillator runs a fixed distance d below the frequency you ask for, so
the harmonic does not land at exactly a third or a fifth. A signal at R comes out
at the centre through harmonic n when the radio is tuned to

    (R + (n - 1) * d) / n

d was 0.667 MHz in the raw stream used here. It depends on the receive bandwidth
(0.333 MHz in LoRa at 62.5 kHz). For 2440 MHz and n = 5 that is 488.533 MHz. A
line heard through harmonic n moves n kHz down for each kHz the tuning goes up,
which tells it apart from a real signal at the tuned frequency.

## Repeat it

On the console of the ESP32-S3 firmware:

```
tune 2437000000
rc 0128 0 00
rc 0200 0 1D 1E 6D 55
rc 021A 0 07
stream 0 0 131 0
streamdump
```

`tune` selects the high-frequency input and calibrates it, 0x0128 is standby,
0x0200 moves only the frequency (488.533 MHz), 0x021A holds the gain step, and
the last two record 131 ms of I/Q and send it. A plain `tune` below 1.1 GHz
would change to the low-frequency input, which hears no 2.4 GHz.

## Above 2.75 GHz

The same method was tried for 5 GHz Wi-Fi with the W16 at a third, a ninth, an
eleventh and a thirteenth of channels 36 to 60 and 149 to 169. No Wi-Fi showed.
The bursts at a third (1710 to 1780 and 1920 to 1930 MHz) are phones and DECT at
the tuned frequency itself, and the ones seen at a ninth fit the third harmonic
of the same phones. The second harmonic of the 2440 MHz carrier did not appear at
a ninth or an eleventh either.

There was no 5 GHz sender of known level in the room and the antenna is made for
2.4 GHz, so this does not prove that 5 GHz is out of reach. It does say that the
W16 with its own antennas does not hear ordinary Wi-Fi there.

## Files

`data/carrier.csv` has the carrier readings, the other CSV files the sweeps.
`tools/plot.py` draws the figure.
