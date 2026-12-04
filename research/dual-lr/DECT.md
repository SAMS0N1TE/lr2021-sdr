# DECT 6.0 base scanning on two LR2021s

[Two LR2021s](README.md) / DECT

2.4 GHz antennas on both boards. US DECT 6.0 carriers are 1921.536 MHz +
n x 1.728 MHz, n = 0..4. The LR2021's HF input receives there with the same
GFSK setup as 2.4 GHz. GetRssiInst on each carrier: floor about -106 dBm,
base beacons up to -74 dBm.

## Raw stream

- GFSK at 1.152 Mbit/s, deviation 288 kHz, RX filter code 8 (1538 kHz), no
  shaping. Same raw setup as [Bluetooth](BT_CLASSIC.md#raw-bitstream-from-the-gfsk-engine):
  sync length 0 (0x80 | 0), 8-bit preamble detector, fixed length 4000 bytes
  (27.8 ms of bits). The first air bit is in bit 7.
- 1028 kbit/s parked on one carrier, about 630 kbit/s while cycling.
- S-field search: a 32-bit window against 0xAAAAE98A (base) and 0x55551675
  (handset), 1 bit error allowed. The next 64 bits are the A-field.
- **The R-CRC matches only with its last bit inverted**: 905 of 905 and 1235
  of 1235, plain 0. That is CRC-16 0x0589 over the 48 header and tail bits,
  init 0, then XOR 1.
- One carrier for 20 s: 1139 good A-fields from one base (1004 Nt, 77 Qt,
  58 Pt).

## Packet engine

- FSK packet setup: sync word 0xE98A (16 bits), 8-byte payload, 1152000 bps,
  deviation 288000 Hz. The RX filter must be at least bitrate + 2 x
  deviation = 1.728 MHz.
- The chip matches the sync behind the 0xAAAA preamble and returns exactly
  the A-field, re-arming in continuous RX. Stepping all five carriers every
  120 ms gave 5085 A-fields in 60 s (493 hops), several thousand passing the
  R-CRC.
- A 16-bit sync also passes junk, and a 16-bit CRC lets about 1 in 65536
  through, so a base seen only once is suspect.

## Two radios

Radio A hops every carrier with the chip's own sync matching to find bases.
Radio B parks on the carrier of the base A hears most and streams raw bits,
which also catch handset bursts (a call or a registration).

## What the bases report

- Three to four bases in range; one was found only by the hopping radio.
- Qt type 3 (fixed-part capabilities) reads FPC 85110 and HLC CE30 on most
  bases: ADPCM, GAP, standard authentication, standard ciphering, location
  registration, CLMS and COMS (HLC bit layout as in the Linux DECT stack).
- No handset bursts passed the CRC: no calls were in progress.

## Not done

- Slot timing, to separate two bases on one carrier and pair a handset with
  its base.
- B-field type and Mt/Ct contents, which show a call's bearer and whether
  ciphering is on.
