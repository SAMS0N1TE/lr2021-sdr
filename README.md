<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/media/LR2021-SDR-banner-dark.png">
    <source media="(prefers-color-scheme: light)" srcset="docs/media/LR2021-SDR-banner-light.png">
    <img src="docs/media/LR2021-SDR-banner-light.png" alt="LR2021-SDR" width="900">
  </picture>
</p>

> **Now MIT licensed.** Fork it, modify it, or build it into your own products, just keep the copyright notice. See [LICENSE](LICENSE).

**A LoRa chip that tunes from 85 MHz to 2.74 GHz and streams raw I/Q at up to 800 kSPS.**

Decode P25 voice, pagers, FM, and Bluetooth LE or transmit custom waveforms straight from a Semtech LR2021, either standalone on a handheld with no external dongle or over USB/Wi-Fi as a standard SoapySDR device.

[![License: MIT](https://img.shields.io/badge/license-MIT-blue)](LICENSE)
[![Status: Experimental](https://img.shields.io/badge/status-experimental-orange)](docs/tx-playback.md#remaining-scope)
[![LR2021 ROM 1.24](https://img.shields.io/badge/LR2021-ROM%201.24-informational)](docs/hardware.md)

[Getting started](docs/getting-started.md) · [Use it as an SDR on a computer](docs/host-sdr.md) · [All guides](docs/README.md) · [LakeShark](https://github.com/SAMS0N1TE/LakeShark)

## New: HDSDR on Windows with a LilyGO T-Beam 1W2

<table>
  <tr>
    <td width="45%" align="center" valign="middle">
      <a href="docs/hdsdr.md"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/media/tbeam-1w2-line-dark.png"><img src="docs/media/tbeam-1w2-line.png" width="100%" alt="LilyGO T-Beam 1W2, front and back"></picture></a>
      <br><strong>LilyGO T-Beam 1W2</strong>
    </td>
    <td valign="middle">

Plug the board into a PC and pick it as the receiver in HDSDR: 100 MHz to
2.14 GHz, 16-bit I/Q at 250,000 samples/s. Receive only. The v0.4.0 downloads start
at 100 MHz, and a build from the current source starts at 85 MHz.

1. Flash [**lr2021-sdr-tbeam1w2-full.bin**](https://github.com/SAMS0N1TE/lr2021-sdr/releases/download/v0.4.0/lr2021-sdr-tbeam1w2-full.bin) at `0x0`, from the browser with [esptool-js](https://espressif.github.io/esptool-js/).
2. Copy [**ExtIO_LR2021.dll**](https://github.com/SAMS0N1TE/lr2021-sdr/releases/download/v0.4.0/ExtIO_LR2021.dll) next to `HDSDR.exe`.
3. Start HDSDR and pick **ExtIO_LR2021**.

[Step-by-step guide](docs/hdsdr.md) · [All downloads](https://github.com/SAMS0N1TE/lr2021-sdr/releases/tag/v0.4.0) · [Firmware details](firmware/esp32s3-tbeam1w2/README.md)

  </td>
  </tr>
</table>

## New findings

- **The whole FM broadcast band:** The chip's own tuning command refuses anything under 100 MHz, but its synthesizer goes lower when the frequency word is written by hand. A T-Beam 1W2 locks down to 83.7 MHz and a Meshnology W16 down to 84.7 MHz, and the library now does this by itself from 85 MHz. [Below 100 MHz](research/below-100mhz/README.md)
- **2.4 GHz through the fifth harmonic:** Tuned near 488 MHz on its high-frequency input, the LR2021 hears a 2440 MHz carrier about 14 dB weaker than when tuned there directly. [Odd harmonics](research/odd-harmonics/README.md)
- **Meshnology W16 support:** The ESP32-S3 bridge firmware has a W16 build, and the board's pins, bus clock, sample rates and receive floor are written up. [W16](research/w16/README.md) / [Firmware](firmware/esp32s3-tbeam1w2/README.md#meshnology-w16)
- **Bidirectional FLRC with an SX1262:** The LR2021's FLRC modem talks cleanly to an SX1262 running plain 260 kbit/s FSK, passing 1,600/1,600 uncoded frames each way and 450/450 coded frames per rate (1/2, 3/4, and 2/3) into the LR2021. FLRC turned out to be a standard K=7 convolutional code with MSK precoding, implemented in [`tools/lr2021_flrc_fsk.py`](tools/lr2021_flrc_fsk.py). [FLRC with an SX1262](research/flrc-over-fsk/README.md)
- **124 hops/s frequency hopping:** Writing the synthesizer word directly retunes the transmitter in about 9 µs on air, even mid-preamble. A 25-channel link across 903 to 927 MHz delivered 15,987 of 16,000 frames. [Hopping](research/live-tx-rx/README.md#fast-frequency-hopping)
- **Stock-compatible BLE LE Coded advertising:** Building S=8 and S=2 packets on the host and pushing them through the generic 2-GFSK modem produces advertising a stock ESP32-C6 scanner picks up (unlike the chip's native LE Coded TX, which wasn't heard). [LE Coded](research/live-tx-rx/README.md#le-coded-advertising)
- **Wider LoRa frequency-offset tolerance:** At SF7 BW500, the LR2021 still receives up to 185 kHz off frequency compared to 120 kHz on an SX1262. [LoRa receive](research/live-tx-rx/README.md#lora-receive)
- **I/Q transmit limits measured:** Burst timing holds within 1.5 µs, though frequency content beyond roughly 28 kHz from the carrier gets compressed, so wide FM and chirps need to stay inside that window. [I/Q transmit](research/live-tx-rx/README.md#iq-transmit)

| | |
| --- | --- |
| **85 MHz to 2.74 GHz** | Receive well past the datasheet's 150 to 960 MHz and 1.5 to 2.5 GHz bands, covering all of broadcast FM, airband, and 2.5 to 2.7 GHz. |
| **Up to 800 kSPS over Wi-Fi** | Lossless streaming to a host computer at up to 500 kSPS (16-bit I/Q) and 576 or 800 kSPS (8-bit I/Q). |
| **SoapySDR on Linux and macOS** | `driver=lr2021` for GNU Radio, SDR++, and other SoapySDR apps with timestamps, live gain, retuning, and transmit bursts, plus Rust crates. |
| **Transmit** | Immediate or microsecond-timed bursts via SoapySDR `writeStream`, verified on independent receivers at 433.92 and 915 MHz (P25 test bursts, custom waveforms, and remote replays). |
| **P25 Phase 1 voice** | Live calls decoded and played directly on the handheld. |
| **Bluetooth LE** | Native BLE engine captures advertising across all three channels. |

[![Sustained receive over Wi-Fi with every sample delivered: 125k, 250k and 500k samples/s of 16-bit I/Q, 576k and 800k samples/s of 8-bit I/Q](docs/images/receive-rates.png)](docs/host-sdr.md#receive)

*All five Wi-Fi receive modes ran for 60 seconds or more with zero dropped samples, and the 250 kSPS mode also ran cleanly for 10 minutes.*

[![Tone over noise floor from 40 MHz to 3.8 GHz on both inputs](docs/images/rx-tuning-range.svg)](research/rx-range-and-gain/README.md)

*Every dot is a verified signal that tracked receiver retuning; shaded regions mark the bands specified in the datasheet. This sweep used the chip's own tuning command, which stops at 100 MHz.*

Unless a section names another board, the measurements below come from a single LilyGO T-Display-P4 LR2021, so exact usable range will vary with a given module's RF front end. The bridge firmware drives the SPI bus directly through the ESP32-P4's registers at 26.67 MHz and drains the FIFO in chunks of up to 1,020 bytes. See the [GNSS and 2.4 GHz](research/gnss-wifi/README.md) and [L76K](research/l76k/README.md) notes for the satellite and GPS-module tests.

## How it works

Normally the [Semtech LR2021](https://www.semtech.com/products/wireless-rf/lora-plus/lr2021) handles LoRa, FSK, and FLRC demodulation internally, but an undocumented ROM command exposes the raw 16-bit I/Q baseband stream with amplitude and phase intact. Once you have raw baseband, you can write receivers in software just like any other SDR.

In **[LakeShark](https://github.com/SAMS0N1TE/LakeShark)**, an ESP32-P4 on the LilyGO T-Display-P4 runs those decoders right on the handheld for P25 Phase 1 voice, POCSAG pagers, and analog FM, with optional I/Q recording for offline work. If you'd rather work on a PC, flashing this repo's bridge firmware turns the same board into a USB or Wi-Fi transceiver for the host C library and SoapySDR module, or you can wire an LR2021 straight to a Linux host's SPI and GPIO pins.

Transmit works through the same baseband path. At 433.92 and 915 MHz the chip has transmitted custom waveforms, temperature packets, and P25 test bursts (with an independent receiver pulling **72 P25 voice frames** out of a single transmission). Recorded captures play back cleanly too: a Flipper Zero decoded Princeton remote keys replayed by the LR2021, and FSK replays preserve their original deviation.

This repo contains the core radio access library, host SDR stack (C client, SoapySDR module, Rust crates, and simulator), ESP32-P4 bridge/capture firmware, waveform utilities, and bench measurements. **LakeShark** sits on top of it for the live decoders, audio pipeline, and handheld UI.

[![LakeShark handheld alongside other radio hardware](https://github.com/user-attachments/assets/bdd8069b-3c1a-4dd6-a821-1526e724c950)](https://github.com/SAMS0N1TE/LakeShark)

*LakeShark running on the LilyGO T-Display P4.*

## What you can do

| Feature | What works | Guide |
| --- | --- | --- |
| Stream to a computer | 16-bit I/Q (125 to 500 kSPS) and 8-bit I/Q (576 or 800 kSPS) into SoapySDR or `rtl_tcp` apps over Wi-Fi or USB serial, with timestamps, live gain, and retuning. | [Host SDR](docs/host-sdr.md) |
| Receive in HDSDR on Windows | A LilyGO T-Beam 1W2 on USB as an HDSDR receiver through `ExtIO_LR2021.dll`: 16-bit I/Q at 125,000 or 250,000 samples/s, gain levels and the chip AGC. | [HDSDR](docs/hdsdr.md) |
| Transmit from a computer | Immediate or hardware-timed I/Q bursts through SoapySDR `writeStream`. | [Host SDR: transmit](docs/host-sdr.md#transmit) |
| Receive on the handheld | Standalone P25 Phase 1 voice, POCSAG, and analog FM via the LR2021 in LakeShark. | [Receive](docs/receive.md) |
| Record | Save raw I/Q captures for offline decoding, replay, and analysis. | [Recording](docs/voice-capture.md) |
| Transmit from the console | Upload and send custom waveforms or replay OOK/FSK captures. | [Transmit](docs/transmit.md) |
| Two radios on one ESP32-P4 | Dual LR2021s on separate SPI buses supporting LTE cell search, UAT 978, Classic Bluetooth LAP search, a live transponder, and FLRC links up to 1,263 kbps. | [Ebyte E80](docs/ebyte-e80.md) |

## Start here

- **Use it as a PC SDR:** Flash the [bridge firmware](firmware/esp32p4/README.md) and follow the [host SDR guide](docs/host-sdr.md).
- **Use it as a handheld:** Install [LakeShark](https://github.com/SAMS0N1TE/LakeShark) on the LR2021 version of the LilyGO T-Display P4.
- **Capture raw I/Q:** Use the console recorder covered in the [getting started guide](docs/getting-started.md).
- **Build with the library:** Start with the portable C library and [developer guide](docs/developer-guide.md).
- **Experiment with TX:** Check the [transmit guide](docs/transmit.md) and [current scope/limits](docs/tx-playback.md#remaining-scope).

Tested against **LR2021 ROM 1.24**. See [hardware and setup](docs/hardware.md) for board details.

## Use it as an SDR on a computer

The SoapySDR module (`driver=lr2021`) and Rust crates expose the LR2021 as a normal SDR on Linux and macOS, receiving from 85 MHz to 2.74 GHz and supporting 16-bit I/Q from 125 to 500 kSPS, 8-bit I/Q from the chip's auxiliary sources up to 800 kSPS, manual gain or chip AGC, sample timestamps, and half-duplex transmit bursts through `writeStream` via the `0x0293` path. You can connect over USB serial or Wi-Fi through the ESP32-P4 bridge firmware, wire it straight to a Linux host's SPI and GPIO lines, or test against the built-in simulator without hardware.

Join your Wi-Fi network once from the board's console:

```text
wifi set "<ssid>" "<password>"
```

Then probe it from the host over Wi-Fi or USB serial:

```bash
SoapySDRUtil --probe="driver=lr2021,host=192.168.1.50"
```

```bash
SoapySDRUtil --probe="driver=lr2021,serial=/dev/ttyACM0,baud=4000000,format=cs12"
```

Programs that read `rtl_tcp` (SDR++, SDR#, gqrx, OpenWebRX) work too, including on Windows, through the `lr2021_tcp` bridge server:

```bash
lr2021_tcp -d serial=COM5,baud=4000000,format=cs12
```

[![Share of samples delivered and radio FIFO margin for USB serial and Wi-Fi at 125k and 250k samples/s](docs/images/bridge-streaming.png)](firmware/esp32p4/README.md#use-it-from-a-computer)

*Wi-Fi carries lossless 16-bit I/Q at 250 kSPS, while USB serial handles 125 kSPS using 12-bit CS12 packing; the radio side never dropped a sample in any run.*

[![Radio transaction times and the highest sustained 16-bit rate before and after the register-path SPI bus](docs/images/radio-bus-speedup.png)](firmware/esp32p4/README.md#use-it-from-a-computer)

*Switching from DMA transactions to direct ESP32-P4 SPI register writes with large FIFO reads cut transaction times by up to 2.7× and doubled sustained 16-bit receive from 250 to 500 kSPS.*

[![HackRF spectrogram of a 433.92 MHz burst sent through SoapySDR writeStream](docs/images/tx-433-burst.png)](docs/host-sdr.md#transmit)

*A 16,000-sample burst sent at 125 kSPS through SoapySDR and captured on a HackRF One, landing cleanly at the expected +10 kHz offset for its full 129 ms duration.*

| Check on the LilyGO board | Result |
| --- | --- |
| SoapySDR receive over Wi-Fi (60 s at 125k, 250k, and 576k; 30 s at 500k) | Zero overflows; timestamps step by exactly one sample period |
| 8-bit I/Q at 576 kSPS, rate and orientation | A known tone shifts 49.99 kHz on a 50.000 kHz retune; usable passband reaches ±200 kHz |
| Gain-tagged samples (source 6) | Every sample carries its active manual gain step |
| Transmit at 250 kSPS, 915 MHz | Burst received for its exact 64 ms duration |
| Live gain change while streaming | No gap; stepping gain from 13 to 3 drops level by 38 dB |
| Retune while streaming | Single overflow, then clean samples at the new frequency |
| Timed transmit burst 2 s ahead | Fired 11 µs after the requested timestamp |
| Transmit during receive | Single receive overflow; receive resumes 0.4 s later |

[Install, device arguments, rates, gain and TX limits](docs/host-sdr.md) · [rtl_tcp server](docs/rtl-tcp.md) · [Bridge protocol](docs/bridge-protocol.md) · [Bridge firmware](firmware/esp32p4/README.md) · [SoapySDR module](soapy/README.md) · [Rust crates](rust/README.md) · [udev rules](udev/60-lr2021-sdr.rules)

Bench checks above were measured on a LilyGO T-Display-P4 LR2021, while CI automated tests run against the simulator ([what is tested where](docs/host-sdr.md#measurements-and-tests)).

## P25 receive and transmit

Live reception on the board produces audible P25 Phase 1 voice calls, and saved I/Q recordings decode cleanly offline as well.

[![Received P25 call showing I/Q waveform, signal envelope, spectrum, and waterfall](docs/images/voice-four-panel-purple.png)](docs/voice-capture.md)

*A one-second capture at 154.785 MHz that decoded offline into 27 IMBE voice frames.*

On the transmit side, an independent receiver recovered **72 voice frames** from a P25 test-tone burst and reconstructed the tone cleanly.

[P25 results and setup](docs/p25.md) · [Listen to the recovered TX tone](research/tx-p25/evidence/v13-p25-voice19200/recovered.wav)

## Two radios, transmit accuracy, and the RX FIFO

### Two LR2021s on one ESP32-P4

[![FLRC goodput between two LR2021s: 231, 504, 849 and 1263 kbps at 260, 650, 1300 and 2600 kbps on air](docs/images/flrc-goodput.png)](research/dual-lr/FLRC.md)

Wired two Ebyte E80 kits onto an ESP32-P4-NANO on independent SPI buses. Pushing FLRC at 2,600 kbps on air yielded **1,263 kbps** of byte-exact goodput with a bit error rate under 1e-4.

- Built-in console commands on the dual-radio build include LTE cell search, UAT 978, Classic Bluetooth LAP search, and a live transponder.
- Hardware packet timestamps between the two radios agree to within roughly 135 ns, with round-trip ranging characterized alongside it.

[Two-radio reports](research/dual-lr/README.md) / [Wiring and build](docs/ebyte-e80.md) / [E80 test report (PDF)](docs/ebyte-e80-test-results.pdf)

### Transmit accuracy

[![Transmit offset over the receive crystal per board, and carrier error at 903 MHz with and without correction](docs/images/lr2021-tx-accuracy.png)](research/dual-lr/TX_OFFSET.md)

Both boards tested transmit 0.04 to 0.07 ppm higher than the crystal offset measured on their own receivers. Once calibrated against an LTE cell and compensated for that small TX offset, a carrier aimed at 903.0015 MHz landed within **0.2 Hz** on the Ebyte board and **14.6 Hz** on the T-Display-P4 (down from 163 Hz off uncorrected).

### The RX FIFO stops when full

[![Spectrum of one carrier through an on-chip down-converter, before and after filling the samples lost at each FIFO switch](docs/images/chip-fifo-fill.png)](research/dual-lr/FIFO_SWITCH.md)

While writing an on-chip Patch RAM down-converter to mix and decimate 1 MSPS down to 125 kSPS, switching capture buffers on the FIFO-full interrupt turned a clean single carrier into a comb of spectral lines. Because the FIFO halts the moment it fills, roughly two input sample pairs get dropped on every switch; counting the exact elapsed time on the chip's 32 MHz clock and filling the gap cleans the spectrum right back up to a single line.

## Receiver measurements

### Continuous capture

[![Three LR2021 receive sessions showing duration and peak FIFO occupancy](docs/images/live-streaming-results.png)](docs/live-streaming.md)

Three live sessions ran for up to **391 seconds** with zero FIFO losses or queue drops while decoder processing stayed active, and the bridge firmware has since streamed continuously for 10 minutes at 250 kSPS.

[Read the live-streaming results](docs/live-streaming.md)

### Raw routes over Ethernet

<a href="research/lakeshark-streaming/README.md"><picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/lakeshark-fifo-margin-dark.png">
  <img alt="Per route, the time the 1024-byte FIFO lasts against the worst gap between FIFO reads, streamed over the board's RJ45 in LakeShark: 125k 16-bit clean; 576k 8-bit overflowing before the fixes and clean for 3 × 60 s after; 1M 8-bit overflowing" src="docs/images/lakeshark-fifo-margin-light.png">
</picture></a>

Over the board's RJ45 port in LakeShark, the **576 kSPS** 8-bit raw route (source 0) held up across **three 60-second runs without a single FIFO overflow**, with a worst-case read gap of 661 µs against the 889 µs FIFO depth. Getting there meant fixing two bottlenecks that previously caused overflows within a second: trimming the capture loop's sleep interval and moving a background map worker off the capture core (where it had been stalling reads by up to 475 µs). Host-drained 1 MSPS streaming still overflows here just like in the bridge firmware, so that rate requires on-chip down-conversion.

[Read the LakeShark port results](research/lakeshark-streaming/README.md)

### Receive range

The library receives from **85 MHz to 2740 MHz**. From 100 MHz up it uses the chip's own tuning command, and [below 100 MHz](research/below-100mhz/README.md) it writes the synthesizer word itself and checks the lock bit.

Retuning against the board's own clock harmonics showed the receive chain alive from 100 MHz to 2740 MHz, well outside the datasheet bands. To double-check with a known source, I put the board in a shielded enclosure and injected a receive-only test tone 30 kHz above each target frequency from a HackRF One:

| Frequency | Datasheet | Tone over the quiet capture |
| --- | --- | --- |
| 98 MHz | below the LF band | none, the chip's tuning command refuses it and the synthesizer stays where it was |
| 100 MHz | below the LF band | 14.5 and 16.3 dB in two runs (flags `IMG_CAL`, samples still carry the tone) |
| 103 MHz | below the LF band | 11.5 dB (`IMG_CAL` flagged) |
| 106 MHz | below the LF band | 15.7 dB |
| 1300 MHz | above the LF band | 37.6 dB |
| 2600 MHz | above the HF band | 35 dB |
| 2740 MHz | above the HF band | 42 dB |
| 2760 MHz | above the HF band | none (`PLL_LOCK`, no samples) |

Low-band checks used a VHF whip with the HackRF at TX gain 20; 2600 and 2740 MHz used a 433 MHz antenna at TX gain 0, with levels measured relative to the quiet capture ([method](research/rx-range-and-gain/README.md#shielded-tone-check)).

[Range, sample rate, gain and Bluetooth LE results](research/rx-range-and-gain/README.md)

### Packet decode

[![A 433 MHz 2-FSK burst with its envelope, spectrum, frequency trace with decoded fields, and waterfall](docs/images/fsk-decode.png)](tools/plot_fsk_decode.py)

*A triggered LakeShark capture decoded offline: 2400-baud 2-FSK, sync `D391 D391`, 4-byte payload, valid CRC-16.*

The recorder triggers 10 dB above the noise floor and keeps a 10 ms pre-trigger buffer so the full preamble is preserved. [`plot_fsk_decode.py`](tools/plot_fsk_decode.py) generates this breakdown from any LakeShark `.sub` I/Q capture.

<details>
<summary>Sample rates and known-tone checks</summary>

### Sample rates

[![Measured complex sample rates follow four times the configured LoRa bandwidth](docs/images/sample-rates.png)](docs/technical-overview.md#hardware)

Short-window known-tone checks across four LoRa bandwidths measured complex sample rates from roughly **125 kSPS to 1 MSPS**, with continuous 16-bit streaming sustaining up to **500 kSPS** over 26.67 MHz SPI.

### I/Q orientation

[![Captured I/Q samples and spectra of positive and negative RF-offset test tones](docs/images/tone-capture.png)](docs/technical-overview.md#known-tone-checks)

Separate +25 kHz and −15 kHz RF-offset tones confirm I/Q frequency orientation (spectra are normalized independently; amplitude is uncalibrated).

[Measurements and setup](docs/technical-overview.md#known-tone-checks)

</details>

## More documentation

- [All guides](docs/README.md)
- [Use the LR2021 as an SDR on a computer](docs/host-sdr.md)
- [Bridge protocol](docs/bridge-protocol.md)
- [ESP32-P4 bridge and capture firmware](firmware/esp32p4/README.md)
- [Hardware and setup](docs/hardware.md)
- [Developer guide](docs/developer-guide.md)
- [Research and measurements](docs/research.md)
- [Transmit capabilities and remaining work](docs/tx-playback.md#remaining-scope)
- [TX sample rate findings and capture replay](docs/tx-playback.md#sample-rate-and-frequency-findings)

## Contact

[support@terminalbay.com](mailto:support@terminalbay.com)

## Credits and license

### lr2021-re by Alex Beal

[Alex Beal](https://beala.substack.com)'s MIT-licensed [lr2021-re](https://github.com/beala/lr2021-re) builds on this repo and dives deep into the LR2021's internal CPU and Patch RAM. This repository pulls in several pieces from his work (keeping his copyright and license intact in [`third_party/lr2021-re`](third_party/lr2021-re/README.md)):

- The on-chip `pram` and `wfrun` programs for spectrum sweeps and 256-point FFTs running directly on the radio ([debug console](docs/debug-console.md#programs-on-the-radios-own-cpu))
- ROM, memory map, and register documentation ([ROM and memory](docs/rom-and-memory.md))
- Software LoRa receiver, MeshCore parser, and collided-packet recovery tools ([LoRa software receiver](docs/lora-software-receiver.md))
- Debug console commands ported from his MeshCore console
- The source 0 raw route (`raw0b`) in packet type `0x0B`

His write-ups are well worth reading: [Your node doesn't need a microcontroller](https://beala.substack.com/p/your-node-doesnt-need-a-microcontroller) (a standalone LoRa repeater, scanner, and Meshtastic client running on the LR2021 alone), [I designed my own LoRa board](https://beala.substack.com/p/i-designed-my-own-lora-board-with), and [the LR2021 datasheet](https://beala.substack.com/p/the-datasheet-for-the-new-semtech).

### Also

Inspired by [ESP-SDR](https://github.com/ESPARGOS/esp-sdr) and the ESPARGOS team's work exposing raw radio access (no ESP-SDR code is included).

Original LR2021 capture and hardware integration were developed for [LakeShark](https://github.com/SAMS0N1TE/LakeShark).

Licensed under the [MIT License](LICENSE).

For AI-assisted copying, attribution, and source-derived reimplementations, see the [AI use policy](AI_USE.md).
