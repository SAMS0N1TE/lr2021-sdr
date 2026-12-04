# FLRC between two LR2021s

[Two LR2021s](README.md) / FLRC

915 MHz whips a few cm apart, sender at -9 dBm, receiver RSSI -28 dBm.
255-byte packets, pseudo-random payload, no CRC. Goodput counts byte-exact
packets only.

## Receiver setup (raw commands)

- SetPacketType 0x05.
- SetFlrcModulationParams 0x0248: `code, CR << 4` with no shaping.
- SetFlrcPacketParams 0x0249: `preamble_code << 2 | 2` (32-bit sync), then
  `0x4C` (TX sync slot 1, match slot 1, fixed length, no CRC), then the
  length big-endian.
- SetFlrcSyncword 0x024C: `1, word MSB first`.
- Continuous RX (0x020C `FF FF FF`). Read one packet per RX_DONE (IRQ bit 18).
- GetFlrcPacketStatus 0x024B returns 8 bytes. RSSI is
  `-(d2 << 1 | d4 bit 2) / 2`. The frequency offset field (d5..d7) read 0 Hz
  on every packet.
- Chip AGC (gain step 0). 1300 kbps and below came through clean without
  any DC-DC workaround on the receiver.

## Lean sender (raw commands)

Set up once: FLRC parameters, SelPa 0x020F `0` (LF PA), SetPaConfig 0x0202
`0, duty << 4 | slices, 0x10`, SetTxParams 0x0203 `power, 0x05` (48 us
ramp). Then per packet only IRQ clear (0x0116), TX FIFO clear (0x011F), the
FIFO write and SetTx (0x020D `0 0 0`), with a poll for TX_DONE (IRQ bit 19).
That is 330 us of host work at 16 MHz SPI.

**The fallback mode (0x0206) sets the packet rate.** With STBY_RC (`1`),
SetTx to TX_DONE is the air time plus about 2.3 ms at every rate: the part
restarts its reference and synthesizer for every packet. With FS (`3`), it
is the air time plus about 0.26 ms.

## Results

Full send per packet (standby, IRQ clear, packet params, FIFO clear, FIFO
write, SetTx, each with a status check), 2 MHz control SPI, 3.8 ms a packet
at every rate:

| Rate kbps | CR | Packets | Received | Exact | BER | Goodput kbps |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 2600 | none | 500 | 99.2% | 493 | 1.4e-4 | 403 |
| 2600 | 3/4 | 500 | 97.4% | 484 | 3.4e-4 | 391 |
| 1300 | none | 500 | 100% | 500 | 0 | 340 |
| 650 | none | 300 | 100% | 300 | 0 | 285 |
| 260 | none | 100 | 100% | 100 | 0 | 169 |

The same send with BUSY spun instead of slept takes 3.38 ms; with the packet
frames also at 16 MHz, 2.02 ms. What remains is command handling (six
commands, each with a status check), not the bus.

| Rate kbps | Received | BER | Goodput kbps |
| ---: | ---: | ---: | ---: |
| 2600 | 99.5% | 9e-5 | 647 |
| 1300 | 100% (1000 of 1000 exact) | 0 | 516 |
| 650 | 100% | 0 | 365 |
| 260 | 100% | 0 | 194 |

Lean sender:

| Rate kbps | Fallback | Packets | Received | Exact | BER | Goodput kbps |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 260 | RC | 100 | 100% | 100 | 0 | 187 |
| 1300 | RC | 500 | 100% | 500 | 0 | 466 |
| 2600 | RC | 500 | 98.8% | 490 | 1.4e-4 | 562 |
| 260 | FS | 100 | 100% | 100 | 0 | 231 |
| 650 | FS | 300 | 98.7% | 292 | 3.5e-5 | 504 |
| 1300 | FS | 1000 | 97.6% | 952 | 5.7e-5 | 849 |
| 2600 | FS | 500 | 94.6% | 446 | 9.5e-5 | **1263** |

1263 kbps of byte-exact payload is the best LR-to-LR rate so far.

## Receiver limits

- With FS fallback the receiver becomes the limit. Losses show up as junk
  and repeated packets, not misses. A receiver that reads one packet per
  RX_DONE must finish each read before the next packet ends; when a read
  took over 1 ms (2 MHz control SPI), the FIFO backed up, overflowed, and the
  reads after it were misaligned. Reading at 16 MHz with a tighter poll took
  2600 kbps from 0% to 94.6%.
- **The FIFO level is not a packet boundary in continuous FLRC RX.** Reading
  a packet whenever the FIFO level reaches the packet length slips out of
  step: junk reads held real packets shifted by 212, 176, 164, 128, 92 bytes,
  moving in 12-byte steps. One slip shifts every read after it (192 bytes
  over 1000 packets: 11.8% exact). Reading on RX_DONE gets 97-98% at every
  length with nothing shifted. The cause is not known; an aborted false sync
  may leave bytes in the FIFO.
- 2600 kbps is the only rate with errors at this short range, and CR 3/4 did
  not help. The receiver may be overloaded at -28 dBm. Lower power and
  longer range are untested.
- Re-arming the receive after each read (clear the FIFO, then SetRx) should
  keep alignment past 98%; untested. Full duplex (A on f1 and B on f2) is
  untested.
