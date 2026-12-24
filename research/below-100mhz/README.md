# Receiving below 100 MHz

[Research index](../../docs/research.md) / Below 100 MHz

`SetRfFrequency` on ROM 1.24 refuses anything under 100.0 MHz. The synthesizer
itself goes lower: with its frequency word written by hand the LR2021 receives
from about **84 MHz**, so the whole FM broadcast band is in reach. How low it goes
differs a little from board to board.

Measured on a LilyGO T-Beam 1W2 and a Meshnology W16, both ROM 1.24, indoors. The
table is from the T-Beam with the antenna it came with, unless it says W16.
Levels are the chip's own RSSI and are not calibrated.

## Results

| Question | Result |
| --- | --- |
| Lowest frequency that locks | 83.7 MHz on the T-Beam, 84.7 MHz on the W16 |
| W16, 0.1 MHz steps from 84.0 to 88.1 MHz, three passes | no lock from 84.0 to 84.6, locked from 84.7 up, the same in each pass |
| 84.0, 85.0, 87.5 and 100.5 MHz after a radio reset | locked 50 times out of 50 at each |
| 83.5 MHz after a radio reset | locked 0 times out of 10 |
| Lower divider settings than 32 | none, codes 9 to 15 give 32 or a smaller ratio |
| Noise level, gain step 13, 62.5 kHz | -104.5 dBm at 96 to 100 MHz, -106.0 dBm at 100 to 104 MHz, no step where the ROM's range ends |
| Stations heard | two local FM stations, both with a stereo pilot within 1 Hz of 19 kHz |

Both stations move one to one with the tuning, which rules out a fixed line of
the board. An RTL-SDR at the same desk finds the same two.
No station identification (RDS) decoded on either receiver in these short
recordings.

An [earlier test](../rx-range-and-gain/README.md#tuning-range) saw only noise
from 84 to 96 MHz. The ROM compares the frequency, returns an error and leaves
the synthesizer where it was, so that test was listening somewhere else.

## How

1. `SetRfFrequency` with 100000000. This leaves both dividers at 32, the setting
   the low end needs.
2. Configure the input, gain and modem as usual. `CalibFE` refuses every cell
   below 104 MHz (it returns an error and sets `IMG_CAL`), so use cell 26.
3. Write the frequency word, MHz x 2^20, to `0xF40144`.
4. `SetRx`.
5. Read `0xF40138`. Bit 31 is 1 when the synthesizer is locked. It reads 0 in
   standby on any frequency, so check it only in receive.

Step 3 has to come right before `SetRx`, because `SetRxPath` writes the ROM's
own word back. `SetRx`, a change of packet type and the modem commands leave
the word alone, and it can also be changed while the chip receives.

At 84.0, 86.5, 88.5, 96.0 and 99.9 MHz this order locked on the T-Beam
without any error flag. The register names come from the work in
[lr2021-re](https://github.com/beala/lr2021-re) and from reading the registers
back on this board.

## In the library

`lr2021_iq_dev` does this for any receive frequency below 100 MHz. Its
`receive` returns `LR2021_IQ_DATA` and puts the radio in standby when the lock bit
stays 0. A HAL of your own can take the word from `lr2021_iq_low_word()`. The
range it advertises (`LR2021_IQ_MIN_HZ`, SoapySDR, the HDSDR plug-in) starts at
85 MHz, where both boards lock. It still tries from 84 MHz (`LR2021_IQ_TRY_HZ`).

The order above was worked out on the T-Beam. The library's version of it ran on
the W16 through the bridge firmware: ten seconds each at 88, 95, 99.9, 101 and 915 MHz arrived
complete (1,249,930 pairs, none dropped). At 84 MHz, where that board does not
lock, the stream ended at once with `LR2021_IQ_DATA` and the next tuning worked.
Two hundred rounds of stop, tune and start between 902 and 928 MHz also came
through complete, the slowest in 107 ms.

Transmit keeps the chip's own limit of 100 MHz. Nothing was sent for these tests
and the low range is for receiving only.

## Not measured

- Sensitivity. That needs a signal generator.
- More than two boards, and how the lowest lock moves with temperature.
- Reception on other LF networks. The LF input's matching network is made
  for 868 and 915 MHz on this board, so a board with a different network will
  hear this range differently.
