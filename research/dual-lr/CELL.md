# LTE cell search and a two-radio cell watch

[Two LR2021s](README.md) / LTE cells

Console commands ([cell.c](../../firmware/esp32p4/main/cell.c)):

- `cell <MHz> [a|b] [gN] [rKSPS] [cCODE]`: one capture, PSS/SSS search
  around one centre.
- `cellscan <from MHz> <to MHz> [step kHz] [a|b] [gN] [rKSPS] [cCODE] [pPMR]`:
  the same over a range.
- `cellwatch [secs] [swap] [base S]`: both radios at once, below.

## What the LR2021 sees of LTE

- Source 0 (raw route 1) streams IQ8 behind an FSK channel filter. 1 MS/s
  (filter code 16, 1026 kHz) would pass all 62 PSS/SSS subcarriers, but
  2 MB/s overflows the FIFO on 16 MHz SPI (capture error -4), and 26.67 MHz
  SPI fails on jumper wires.
- **576 kS/s with filter code 17 (513 kHz)** captures cleanly. Only
  subcarriers with |f| < 0.95 x 256 kHz are used: 32 of the 62, which is
  enough.
- One capture takes 95 ms: about 60 ms of receive setup and 28 ms of data.
  The full analysis takes 122 ms on one P4 core.

## Detector

- PSS correlation metric |c|^2 / (E_window x E_ref) for the three roots,
  folded over the five 5 ms periods of a 25 ms capture and judged by
  peak-to-mean ratio (PMR) over one period. A single-burst peak is not
  enough: spurious peaks did not repeat 5 ms later.
- CFO comes from the two halves of the correlation, averaged over bursts.
  SSS: the symbol before each PSS, equalized with that burst's PSS channel,
  168 x 2 hypotheses with the half-frame alternating burst to burst.
  PCI = 3 x N_ID1 + N_ID2.
- Five carrier hypotheses per capture: the capture is mixed by
  -200..+200 kHz and the PSS tables are rebuilt for the subcarriers still
  inside the filter, so one capture covers five points of the 100 kHz
  raster. A fast first look uses 3 bursts and a stride-2 correlation with a
  +-1 sample refine; a hit is confirmed by a full 5-burst capture at the
  found centre.

## Results (indoors, 915 MHz whip)

| Capture | PSS PMR | SSS ratio |
| --- | ---: | ---: |
| Five LTE carriers from nearby towers, 700 and 850 MHz bands | 11-30 | 1.5-2.1 |
| Frequencies with no cell (negative controls) | 3-5 | 1.00-1.03 |

- Cells came back with the same PCI on repeat captures (up to 6 in a row).
- CFO spread between repeats of one cell: +-500 Hz at this capture length.
- The weakest carrier decoded on radio A only; board B is 16 dB noisier in
  this range (see [UAT_GFSK](UAT_GFSK.md#noise-floor-across-the-band)).

## cellwatch

- Radio B sweeps 617-652, 728-768 and 869-894 MHz in 200 kHz steps with
  GetRssiInst behind a 384 kHz GFSK filter. Each step is Standby(XOSC),
  SetRfFrequency, SetRx, a 400 us settle and 4 reads, so a 503-bin sweep
  takes 640 ms. The sweep runs on core 1; on core 0 it starved the idle task.
- Radio A works through B's blocks. It re-checks known cells, searches new
  wide blocks at the centre and at the 5/10 MHz carrier centres from each
  edge, and checks narrow 850 MHz carriers for the GSM FCCH (a 67.7 kHz tone
  for 577 us; a steady spur fills every window and is rejected).
- A blind scan runs in parallel for cells below the power threshold: some
  carriers decode but never rise 8 dB over the floor at 384 kHz. Eight wide
  captures per pass give a full round of all three bands in about 270 s.
- Alarms: any GSM FCCH (US 2G is shut down, so a 2G carrier is the classic
  IMSI-catcher downgrade); an LTE cell whose CFO sits more than 1.5 kHz from
  the median of the other cells (eNodeBs hold 50 ppb, 37 Hz at 750 MHz, and
  the board's own TCXO offset is common to every cell); a new PCI or a PCI
  change on a known carrier. Alarms arm after the first full blind round.
- `swap` trades the two radios' roles.

## Limits

- The 600 MHz blocks are wide and strong but show no LTE PSS at the centre:
  NR (n71) puts its SSB on the GSCN raster. NR SSB search is not done.
- MIB (PBCH) is not decoded, so bandwidth and SFN are unknown.
- 60 ms of each capture is receive setup; a faster retune would speed the
  scan.
- The library's checked FIFO stream refuses raw routes. Source 0 needs
  `lr2021_iq_stream_session` with a duration of (skip + samples) / rate +
  8 ms; a shorter capture returns -10.
