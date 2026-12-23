# W16 antenna sockets

[W16](README.md) / Antennas

## Connector

Both LR2021 antenna sockets on the W16 module are **I-PEX MHF III** (Chinese
listings call it IPEX-3, third generation IPEX). Meshnology's module drawing
labels both sockets as third generation IPEX; the specification table says
"Antenna connector: IPEX-3". The ESP32-S3 board's Wi-Fi socket is a different part,
IPEX 1.0 (U.FL size).

| Socket (silkscreen) | Band | Schematic |
| --- | --- | --- |
| 868/915M | Sub-GHz | ANT1, RFI_LF and RFO_LF1/2 through a low-pass match |
| 2.4G | 2.4 GHz | ANT2, RFI_HF and RFO_HF through a match |

There is no RF switch and no LNA or PA on the module: each band has its own
socket, so a 2.4 GHz antenna on the 868/915 socket does nothing, and the
reverse.

MHF III mates with Hirose **W.FL** and Amphenol **AMMC** plugs. It does not
mate with:

- **U.FL / I-PEX MHF I / IPEX 1** (the common LoRa and ESP32 pigtail). It is
  a larger part and will not snap on.
- **I-PEX MHF4 / MHF4L** (M.2 Wi-Fi card antennas). A similar small size with
  a different mating face.

Antennas sold for U.FL or MHF4 are the likely reason none fit. Listings often
call all of these "IPEX"; look for "MHF3", "IPEX3", "W.FL" or "AMMC".

## What to buy

| Option | Parts | Notes |
| --- | --- | --- |
| Direct fit | KYOCERA AVX **9000352F0-AE20L0100**, Digi-Key 478-9000352F0-AE20L0100-ND | Adhesive FPC, MHF3 / W.FL plug, 100 mm cable, 2.4 to 2.48 GHz (also 5 and 6 GHz), about 3 dBi |
| SMA pigtail + whip | Taoglas **CAB.A02**, Digi-Key 931-1100-ND, plus Linx **ANT-2.4-CW-RCL-SMA**, Digi-Key 343-ANT-2.4-CW-RCL-SMA-ND | CAB.A02: SMA bulkhead jack to W.FL / MHF3 right-angle plug, 95 mm, 0.81 mm cable. Whip: 2.4 to 2.485 GHz, 2.3 dBi, right-angle SMA male |
| RP-SMA pigtail + Wi-Fi dipole | Adafruit **5444** (Digi-Key 1528-5444-ND), plus any 2.4 GHz RP-SMA dipole such as Adafruit 944 (2 dBi) | 5444: RP-SMA bulkhead to W.FL / MHF3 right-angle plug, 200 mm |

A second CAB.A02 on the 868/915 socket takes any SMA sub-GHz antenna, for
example a stock 868/915 SMA whip from another board.

Links:

- https://www.digikey.com/en/products/detail/kyocera-avx/9000352F0-AE20L0100/21442793
- https://www.digikey.com/en/products/detail/taoglas-limited/CAB-A02/2332727
- https://www.digikey.com/en/products/detail/linx-technologies-inc/ANT-2-4-CW-RCL-SMA/13147743
- https://www.digikey.com/en/products/detail/adafruit-industries-llc/5444/16584003
- https://www.adafruit.com/product/944

## Before transmitting

Connect the antenna for the band first. With no antenna on a socket the
chip's PA drives an open port.
