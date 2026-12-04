# Classic Bluetooth LAP search on two LR2021s

[Two LR2021s](README.md) / Classic Bluetooth

2.4 GHz antennas on both boards. Console commands
([bt.c](../../firmware/esp32p4/main/bt.c)):

- `btraw <ch 0..78 | MHz> [a|b] [secs] [syncN] [preN] [lenN]`: one radio,
  raw bitstream at 2402 + ch MHz, byte rate and LAP hits.
- `btself [ch] [secs] [pPOWER half-dB]`: B sends synthetic access codes,
  A searches for them.
- `bthunt [secs] [chA] [chB] [hop S]`: both radios search at once, each on
  its own channel, optionally hopping every S seconds.

## Raw bitstream from the GFSK engine

GFSK 1 Mbps, no shaping, RX filter code 8 (1538 kHz), deviation 160 kHz,
fixed length, no CRC, no whitening.

| Sync length | Preamble detector | Result |
| --- | --- | --- |
| 0 | off | nothing |
| 0 | off, length 255 | one frame, then nothing after RX restart |
| 8 or 16 | off / 8 | nothing (needs a matching word) |
| no 0x80 flag | off | nothing |
| **0** | **8 bits** | **continuous: 625 kbit/s in noise, 790-815 kbit/s with traffic** |

With sync length 0 (length byte 0x80 | 0) and an 8-bit preamble detector,
the chip starts a fixed-length frame on any 0101 pattern, which noise
supplies within a few ms. Drain the FIFO in reads of up to 1020 bytes while
receiving and restart RX after RX_DONE. The first air bit is in bit 7 of
each byte.

### Frame length and duty cycle

- **The raw frame length is 13 bits.** A frame ends after (len mod 8192)
  bytes. The longest frame is 8191 bytes, 65 ms of bits.

| Set length | len mod 8192 | Mean bytes per frame |
| ---: | ---: | ---: |
| 16000 | 7808 | 7663 |
| 32000 | 7424 | 7296 |
| 60000 | 2656 | 2616 |
| 65000 | 7656 | 7514 |

- Each restart costs 11-14 ms (RX_DONE, IRQ clear, SetRx, and the preamble
  detector finding a 0101 pattern). Hopping 60 s runs:

| Length | Frames per second | Bytes per frame | Raw stream | Air time kept |
| ---: | ---: | ---: | ---: | ---: |
| 4000 | 23-24 | 3953 | 735-768 kbit/s | about 75% |
| 8191 | 12.6-12.7 | 8093 | 820-828 kbit/s | about 82% |

## Access-code search

- The 64-bit sync word carries the LAP in clear (air bits 34..57) and a
  Barker tail (58..63); bits 0..33 are BCH(64,30) parity. All of it is XORed
  with PN 0x83848D96BBCC54FC, bit i of that constant being p_i. Generator
  0x585713DA9.
- LAP 0x9E8B33 (GIAC) gives 0x4E7A2CCE331A3AE2 in air order (bit i = i-th
  bit on air), which is libbtbb's 0x475C58CC73345E72 bit-reversed.
- The word is affine in the LAP, so expected(LAP) = base ^ T0[b0] ^ T1[b1] ^
  T2[b2]. Each bit position costs three lookups and a popcount; a window
  within 1 bit error is a hit. Expected false hits: about 7e-5 per second per
  radio.

## Self test (`btself`)

B sends GFSK packets holding two GIAC access codes and one for LAP 0xC0FFEE
every 20 ms (HF PA, -10 and -15 dBm, channels 39 and 10). A streams raw bits
on the same channel.

| Packets sent | GIAC found | Test LAP found | Other LAPs | Bit errors, all hits |
| ---: | ---: | ---: | ---: | ---: |
| 218 | 217 and 193 | 113 and 103 | 0 | 2 to 6 |

The test LAP is found about half the time, which matches the raw stream's
duty cycle at length 4000.

## Over the air (`bthunt`)

180 s, both radios hopping every 5 s on different pseudo-random channels:

- **4 piconets** seen by both radios independently on many channels (93,
  37, 12 and 9 hits), plus 2 single sightings. These are the masters' LAPs,
  the lower 24 bits of their BD_ADDR, recovered from traffic alone: the
  devices were not discoverable.
- Raw stream on both radios at once: A 791 kbit/s, B 682 kbit/s, no errors.

## UAP from packet headers (not validated on air)

- After the sync word come a 4-bit trailer (none on ID packets) and 54
  header bits: 18 bits sent three times each (LT_ADDR 3, TYPE 4, FLOW, ARQN,
  SEQN, HEC 8), whitened with D^7 + D^4 + 1 seeded from CLK6..1 with the top
  bit set. The HEC LFSR, D^8 + D^7 + D^5 + D^2 + D + 1, is seeded with the
  UAP.
- **One header cannot give the UAP.** Whitening and HEC are both linear, so
  the 64 clock guesses always vote for the true UAP XOR the same fixed set
  of values, whatever the header holds.
- **Two headers from one piconet, timed against each other, can.** Within
  one raw frame the bits are contiguous at 1 us, so the gap is a whole number
  of 625 us slots and CLK6..1 moves on by that count. Adding the slot count
  does not commute with the whitening XOR, so wrong guesses mostly fall out.
- **Timing alone stops at two candidates:** c and c XOR 32 (CLK6 flipped)
  stay equally consistent under any slot count. The payload CRC settles the
  last bit, as in libbtbb. On 100 synthetic pairs the true UAP was in the top
  two for all four conventions the spec figures leave open (Galois or
  Fibonacci whitening, HEC sent high or low bit first); the third candidate
  reached 55-88% of the top.
- A timed pair must not cross an RX restart or a channel hop.
- Pairs need a busy link, such as audio streaming. In 9 minutes of hunting,
  0 timed pairs came up: the strongest piconet sent only ID packets (paging),
  and all piconets together gave 9-23 sync hits a minute.
