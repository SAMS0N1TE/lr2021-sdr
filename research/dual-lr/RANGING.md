# LR2021 round-trip ranging between two LR2021s

[Two LR2021s](README.md) / Ranging

915 MHz whips a few cm apart, both radios at -9 dBm. Radio A is the
initiator, radio B the responder.

## Commands

Formats from the open `lr2021` Rust crate (0.13.1: cmd_ranging.rs,
status.rs, lora.rs). Multi-byte fields are big-endian.

- SetPacketType 0x0207 `4` (ranging).
- SetLoraModulationParams 0x0220: `SF << 4 | BW code, CR << 4 | LDRO`.
- SetLoraPacketParams 0x0221: `0, 12, 0, 0x02` (preamble 12, explicit
  header, CRC on). **Both sides need the same values.** With mismatched
  packet params the responder sees preamble and header errors (IRQ bits 5,
  8, 9), its request counter stays at 0, and every exchange times out.
- SetRangingAddr 0x0278 `addr32, 4` on the responder. SetRangingReqAddr
  0x0279 `addr32` on the initiator.
- SetRangingTxRxDelay 0x027B `u32`, from the crate's table per BW and SF
  (for example SF6/BW1000 21729, SF7/BW500 20567, SF9/BW250 19837).
- SetRangingParams 0x027C: `extended << 7 | spy << 6 | symbols`. Standard
  mode with 12 symbols unless noted.
- After setting the frequency, clear the low 7 bits of the PLL fraction,
  register 0xF40144, with WriteRegMemMask32 0x0105. The ROM's PRAM patch
  does this itself; a bare part needs the host to do it.
- The responder runs continuous RX (0x020C `FF FF FF`). The initiator sends
  SetTx and waits for IRQ bit 30 (exchange valid) or bit 31 (ranging
  timeout). The responder raises bit 28 for each response sent and bit 29
  for a request to another address.
- GetRangingResult 0x027A `0` returns rng as a signed 24-bit value, then one
  RSSI byte. Distance in metres = rng x 150 / (4096 x BW in MHz).
- GetRangingStats 0x027D returns five u16 counters: exchanges valid,
  requests valid, responses done, timeouts, requests discarded. They match
  the host's own counts.

## Standard mode

1500 of 1500 exchanges valid, no timeouts. Sigma is IQR-based.

| SF / BW | Per exchange | Median (zero offset) | Sigma | Outliers |
| --- | ---: | ---: | ---: | ---: |
| SF5 / 1000 kHz | 3.9 ms | -5.13 m | 0.24 m | 1 / 400 |
| SF6 / 1000 kHz | 5.6 ms | -3.88 m (another session -4.58) | 0.19 m | 0 / 400 |
| SF7 / 500 kHz | 16.2 ms | -5.86 m (others -6.08, -6.15) | 0.27 m | 5 / 300 |
| SF9 / 250 kHz | 119 ms | -9.96 m | 0.54 m | 5 / 200 |
| SF7 / 125 kHz | 60 ms | -1.46 m | 3.3 m | (50 exchanges) |

- The crate's delay table does not zero this pair of boards. The offset
  differs per SF/BW and moved 0.7 m between sessions at SF6/BW1000. Take a
  fresh zero for each setting with the two units side by side.
- With the SF7/BW500 offset subtracted, the median read 0.14 m.
- About 1-2.5% of exchanges are wild (metres to kilometres off; one at
  +153 km). Report the median and an IQR-based sigma, never a plain mean.
- SF6/BW1000 gives about 180 fixes a second at 0.19 m sigma: fast enough to
  track a moving unit, and to average down to a few cm.

## Extended mode

- Set bit 7 of SetRangingParams on both sides, and clear 0xF30B50 bits
  26:24 on both (WriteRegMemMask32 0x0105 `F3 0B 50 | 07 00 00 00 |
  00 00 00 00`). The Rust crate does this to fix a bad default.
- GetRangingResult `1` returns 8 data bytes: rng1 (s24), rssi1, rng2 (s24),
  then one more byte. Distance is the mean of rng1 and rng2.
- Counters per fix: the initiator's exchanges go up by 2, the responder's
  requests by 1 and its responses by 2.

| SF / BW | Per fix | Median | Sigma | rng2 - rng1 |
| --- | ---: | ---: | ---: | ---: |
| SF6 / 1000 kHz | 7.1 ms (5.6 standard) | -2.14 m | 0.12 m (0.16 standard) | 3.87 m |
| SF7 / 500 kHz | 23 ms | +6.81 m | 0.19 m | 25.2 m |
| SF9 / 250 kHz | 172 ms | +89.8 m | 0.81 m | 200 m |

- **Nothing was moving, so rng2 - rng1 is not Doppler.** The reverse leg
  carries a bias that grows with symbol time; the crate's delay table is
  calibrated for standard mode only. Calibrate both the zero and the
  rng2 - rng1 bias per setting before reading the difference as speed.
- Within one setting, extended mode gives a tighter spread than standard
  mode.

## Limits

- Measured with the two radios side by side only. Ranging across real
  distance needs a second host running the responder.
