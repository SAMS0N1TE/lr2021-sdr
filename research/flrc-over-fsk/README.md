# FLRC with an SX1262

[Research index](../../docs/research.md) / FLRC with an SX1262

The LR2021's FLRC modem and an SX1262 in plain FSK can exchange packets both
ways, uncoded and at all three FLRC code rates. The SX1262 has no FLRC modem.
The host applies FLRC's bit transform and convolutional code in software, and
the SX1262 sends and receives the result as ordinary 260 kbit/s FSK.

[`tools/lr2021_flrc_fsk.py`](../../tools/lr2021_flrc_fsk.py) is the encoder
and decoder.

## Results

LilyGO T-Display-P4 LR2021 and T-Display-P4 SX1262 boards about 1 m apart,
internal antennas, 915 MHz, -9 dBm. Fixed-length frames, no CRC, every
payload numbered so a count means distinct packets received byte for byte.

| Direction | Code rate | Result |
| --- | --- | --- |
| LR2021 FLRC to SX1262 FSK | uncoded | 1,600 of 1,600 |
| SX1262 FSK to LR2021 FLRC | uncoded | 1,600 of 1,600 |
| SX1262 FSK to LR2021 FLRC | 1/2, 3/4, 2/3 | 450 of 450 at each rate |
| LR2021 FLRC to SX1262 FSK | 1/2, 3/4, 2/3 | 2,142 captured frames, all decoded by the tool |
| Same frames without the bit transform | uncoded | 0 of 400 and 0 of 200 |

The encoder reproduces, byte for byte, all 1,350 frames the LR2021 decoded
in the coded test.

Air times measured with an RTL-SDR for a 48-byte payload: 1.881 ms uncoded,
3.404 ms at 1/2, 2.404 ms at 3/4, 2.654 ms at 2/3.

## How FLRC goes on air

- Bits go out MSB first.
- **Bit transform.** Each wire bit is the input bit XOR the previous input
  bit XOR (bit index mod 2). The previous bit is 1 at the start of the sync
  word, and the last sync bit carries into the payload. This is MSK
  precoding: a coherent receiver sees the input bits directly, and an FSK
  receiver sees the transform.
- **Before the sync word.** The alternating preamble, then `A4 3E E2`.
- **Coded rates.** A rate 1/2, K=7 convolutional code: newest bit in bit 6,
  generators 0x5B then 0x79 (133 and 171 octal), six zero tail bits. 3/4 and
  2/3 are punctured from it. Keep patterns over the encoder output: `11` for
  1/2, `111001` for 3/4, `1110` for 2/3. The transform is applied after the
  code. No interleaving showed up at these lengths.
- The sync word is not coded.

## Settings

LR2021:

- SetPacketType 0x05 (FLRC).
- SetFlrcModulationParams 0x0248: `7, CR << 4`. Rate code 7 is 260 kbit/s.
  CR 0 is 1/2, 1 is 3/4, 2 is uncoded, 3 is 2/3. No pulse shaping.
- SetFlrcPacketParams 0x0249: 32-bit sync, fixed length, no CRC.
- SetFlrcSyncword 0x024C: slot 1, `D3 91 A6 C5` in these tests.

SX1262 (both directions):

- GFSK packet type, 260,000 bit/s, 65 kHz deviation, no pulse shaping,
  467 kHz receive filter.
- 32-bit sync word, fixed length, CRC off, whitening off.

Receiving from the LR2021: use the transformed FLRC sync as the SX1262 sync
word (`D391A6C5` becomes `6F0C20F2`). Read the coded length, then decode.

Sending to the LR2021: a 64-bit preamble, sync word `AA A4 3E E2`, then the
transformed FLRC sync word and coded payload, then one `55` byte.

## Tool

```sh
python tools/lr2021_flrc_fsk.py sync --sync D391A6C5
# tx fsk sync AAA43EE2  rx fsk sync 6F0C20F2

python tools/lr2021_flrc_fsk.py encode --cr 1/2 48656C6C6F2C204C52323032
# fsk sync AAA43EE2  payload 31 bytes
# 6F0C20F2F9CB485EBE84C66CC665230A6ADED9E76F323F371F3C149716F555

python tools/lr2021_flrc_fsk.py decode --cr 1/2 --length 12 \
    f9e76f30d148e5bde7b377a2494f9201c81ef1763d2b55acf557
# 4C5379009DC2E70C31567BA0
```

`decode` takes the bytes the FSK receiver read after the sync word.

An FSK receiver sees the transform's output, so one wrong bit there inverts
every input bit after it. The decoder runs the transform and the code as one
128-state Viterbi trellis, so a wrong wire bit costs one bit instead. With
three random wrong bits added to each of 60 captured frames per setting:

| Code rate | 12-byte payload | 48-byte payload |
| --- | ---: | ---: |
| 1/2 | 60 of 60 | 60 of 60 |
| 2/3 | 57 of 60 | 60 of 60 |
| 3/4 | 43 of 60 | 57 of 60 |

Uncoded frames have no protection: one wrong bit inverts the rest of the
frame, so carry a check in the payload.

## Limits

- Fixed length and no CRC in every test. The FLRC length header and CRC are
  not mapped yet.
- Only 260 kbit/s. The SX1262's FSK modem stops at 300 kbit/s.
- Short range only. Receiving from an SX1262, the LR2021 uses its own FLRC
  demodulator. Receiving from the LR2021, the SX1262 makes hard bit decisions
  with its FSK demodulator, so it should not reach FLRC sensitivity. Neither
  direction was range tested.
- With CRC off and nothing transmitting, the LR2021 reported 61 frames at 1/2
  and 46 at 2/3 in 190 s each, and none at 3/4 or uncoded. Use a CRC or a
  check in the payload.
