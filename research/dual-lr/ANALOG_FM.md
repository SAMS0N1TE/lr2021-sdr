# Analog NFM and AFSK APRS from an LR2021

[Two LR2021s](README.md) / Analog FM

The LR2021 has no analog FM modulator. Its synthesizer word at 0xF40144
holds the RF frequency as MHz x 2^20 (1.048576 LSB per Hz), and the PLL
follows a new word within microseconds while the radio sends a CW carrier
(SetTxTestMode 0x020E `02` after packet type FSK). Writing the word at an
audio rate is frequency modulation.

## Method

- Setup on radio B: standby, SetPacketType 2, SetRfFrequency, SelPa 0,
  SetPaConfig, SetTxParams (48 us ramp), SetTxTestMode 02, then
  ReadRegMem32 0x0106 of 0xF40144 for the carrier word.
- A 25 kHz timer interrupt on the host (P4 core 1, priority 1) sends one
  9-byte WriteRegMem32 0x0104 frame per sample straight through the SPI
  peripheral registers at 16 MHz, without waiting. If the last frame is still
  shifting or BUSY is high, the tick is skipped. ISR time 6-11 us worst case.
- Never wait for SPI completion inside the interrupt: that trips the
  interrupt watchdog.
- Word = base + (audio x deviation x 1.048576) >> 15, plus an optional CTCSS
  sine. 0 underruns over minutes; skipped ticks < 0.05%.

## Quality (radio A grades radio B)

Radio A on the narrow route (LoRa BW 31.25 kHz, source 2, 125 kS/s IQ16), B
10 kHz above A's LO, FM discriminator at 25 kS/s, voice band 300-3400 Hz,
sine-fit SINAD.

| Signal | Result |
| --- | --- |
| Bare carrier, nothing written | 5.2 Hz rms residual FM |
| The same word rewritten at 25 kHz | 3.8-5.7 Hz rms (the method adds almost nothing) |
| 1 kHz tone at 2.5 kHz deviation | peak deviation 2446-2466 Hz, **SINAD 36-40 dB**, H2 -47 dB, H3 -50 dB |
| Word 0x393028f5 | 915.0100 MHz exactly |

## Receiver notes

- Use a narrow route for strong-signal tests. A 6-bit raw route (source 1)
  clips on a strong nearby signal: every value at +-63, with false lines on a
  plain carrier, at any PA level.
- Source 2 IQ16 is 7-bit x 256 (full scale +-16128), not +-32767. AGC
  thresholds set for 16-bit full scale never step down.
- With CTCSS on, high-pass at 300 Hz before measuring SINAD. A Goertzel at
  the nominal tone scallops by up to 1.5 dB (B's timer against A's TCXO), so
  search the peak and fit.

## Built on it

- **APRS from a LoRa chip:** AX.25 UI frames as Bell 202 AFSK (mark 1200,
  space 2200, NRZI, bit stuffing, 300 ms of flags, space +5.3 dB
  pre-emphasis). Radio A decoded B's packets **8 of 8** (59-byte frames,
  753 ms on air).
- **LoRa APRS to AFSK APRS gateway:** A receives LoRa APRS (SF12, 125 kHz,
  sync 0x12, `<` 0xFF 0x01 + TNC2), the gateway inserts its call in the path
  as a used digipeater (WIDE1-1 consumed), and B sends the frame as AFSK.
  With B also playing the LoRa tracker: **4 of 4** received (-14 dBm, SNR
  13-17 dB) and decoded as AFSK by A.
- **Voice:** 8 kHz audio upsampled to 25 kHz, 3.4 kHz low-pass, 750 us
  pre-emphasis, limiter, CTCSS and hang time.

## Limits

- VHF APRS (144.39 MHz) needs a board with a VHF match; the E80-900 modules
  are matched for 900 MHz.
- Sample timing follows the host timer. A program on the chip playing a RAM
  ring at a fixed rate would remove the host interrupt.
