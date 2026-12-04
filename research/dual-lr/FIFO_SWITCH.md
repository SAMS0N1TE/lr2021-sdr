# Samples lost at an on-chip RX FIFO buffer switch

[Two LR2021s](README.md) / FIFO switch

Seen on a LilyGO T-Display-P4 LR2021 running a Patch RAM program (not in this
repository) that reads raw source 1 at 1 MS/s, mixes by fs/4 and decimates
by 8 on the chip. It switches between two capture buffers on the FIFO
"full" interrupt (IRQ 42). The symptom: radio B's plain carrier came out as
two false tones.

## What happens

- Every switch found exactly T + 4 bytes in the buffer (452 for a threshold
  of 448), never more: **the FIFO stops at full**.
- The pairs that arrive between "full" and the handler restarting the FIFO
  at the other buffer are lost: 2 pairs at every switch at 1 MS/s (288 of
  288 switches in one 65 ms dump).
- At the fs/4 offset one lost pair is a 90 deg step of the channel, so 2 per
  buffer is a 180 deg step every 226 us. A carrier comes out as lines
  4425 Hz apart with the real one suppressed, and the output runs 0.9% short.
- A polling switch before full, as in Alex Beal's lr2021-re demodulator,
  loses nothing. A lossless switch on this path would need a trigger before
  full, and the chip CPU has none: the RX FIFO thresholds (ConfigFifoIrq)
  feed host DIOs only, IRQ 42 carries full and overflow, and the core has no
  timer.

## Fixes

- **Fixed fill:** after each buffer, put the lost pairs back as copies of
  the last mixed pair, stepping the fs/4 phase and the decimator count for
  each. One clean line and the exact output rate. A second dump showed 3 of
  288 switches losing 1 or 3 pairs instead of 2.
- **Counted fill:** right after each switch, wait for the first write into
  the new buffer and read the 32 MHz count at that edge (0xF22024, running
  once SetTimestampSource is on). Two such edges are a whole number of sample
  periods apart (32 counts at 1 MS/s), so the pairs that arrived between
  them, less the pairs the buffers kept, are what the switch lost. Fill that
  many.

| Measure | Value |
| --- | --- |
| Switches counted in 3 s | 12615 |
| Pairs lost per switch | 2.010 average, 6 at most |
| Failed counts | 0 |
| Carrier captures with a phase step, counted fill | 0 of 6 |
| Carrier captures, fixed fill of 2 | 3 bad switches across 6 |

- A loss 4 off the fixed fill is a 360 deg turn: invisible on a carrier, but
  still a 4 us time slip.
- On a too-strong signal the 6-bit raw samples clip. With the channel at
  +fs/4, the 3rd and 5th order products of a tone at offset d land at -3d
  and +5d inside the channel.
