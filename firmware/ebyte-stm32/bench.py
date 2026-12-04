#!/usr/bin/env python3
"""Run receive-only Ebyte RAM diagnostics. Requires pyserial."""
import argparse
import json
from pathlib import Path
import struct
from time import monotonic
import zlib

BAUD = 115200
BEACON = b"EBYTE-LR2021-RAM/1\n"
REQUEST = struct.Struct("<4s6I")
REPLY = struct.Struct("<4sIi14I3iI")
FIELDS = (
    "op", "result", "rom_major", "rom_minor", "errors", "rx_path", "spi_hz",
    "rate_hz", "data_len", "data_crc", "validated_bytes", "fifo_peak",
    "fifo_flags", "polls", "elapsed_us", "max_service_gap_us", "capture_error",
    "recovery_error", "rssi_half_dbm", "header_crc",
)
GRID_HZ = (
    80_000_000, 96_000_000, 98_000_000, 100_000_000, 103_000_000, 106_000_000,
    154_785_000, 433_920_000, 769_000_000, 850_000_000, 915_000_000,
    960_000_000, 1_300_000_000, 1_480_000_000, 1_500_000_000, 2_440_000_000,
    2_600_000_000, 2_740_000_000, 2_756_000_000, 2_760_000_000, 2_800_000_000,
)
PATHS = {"lf": 0, "hf": 1, "auto": 2}


def expect(port, token, deadline):
    tail = b""
    while monotonic() < deadline:
        tail = (tail + port.read(1))[-len(token):]
        if tail == token:
            return
    raise TimeoutError(f"No {token!r} on {port.port}. Load the RAM image first.")


def read_exact(port, count, deadline):
    data = bytearray()
    while len(data) < count and monotonic() < deadline:
        data.extend(port.read(count - len(data)))
    if len(data) != count:
        raise TimeoutError(f"Response ended at {len(data)}/{count} bytes.")
    return bytes(data)


def run(port, op, hz, bandwidth, path, duration, spi_hz):
    # The factory firmware can transmit arbitrary serial input as LoRa packets.
    # Wait for a fresh diagnostic beacon before sending each diagnostic request.
    port.reset_input_buffer()
    expect(port, BEACON, monotonic() + 2)
    request = REQUEST.pack(b"EQB1", op, hz, bandwidth, path, duration, spi_hz)
    port.write(request + struct.pack("<I", zlib.crc32(request)))
    deadline = monotonic() + duration / 1000 + 5
    expect(port, b"EQR1", deadline)
    header = b"EQR1" + read_exact(port, REPLY.size - 4, deadline)
    row = dict(zip(FIELDS, REPLY.unpack(header)[1:], strict=True))
    if zlib.crc32(header[:-4]) != row.pop("header_crc") or row["op"] != op:
        raise ValueError("Invalid diagnostic response header.")
    length = row["data_len"]
    if length > 4096 or length % 4 or (length and (row["result"] or length != row["validated_bytes"])):
        raise ValueError("Invalid I/Q length.")
    raw = read_exact(port, length, deadline)
    if zlib.crc32(raw) != row["data_crc"]:
        raise ValueError("I/Q CRC mismatch.")
    row["frequency_hz"] = hz
    row["bandwidth_hz"] = bandwidth
    row["requested_ms"] = duration
    row["rssi_dbm"] = None if row["rssi_half_dbm"] == -(1 << 31) else row["rssi_half_dbm"] / 2
    if row["elapsed_us"]:
        row["validated_pairs_per_s"] = round(row["validated_bytes"] * 250000 / row["elapsed_us"])
    return row, raw


def measure_tone(raw, rate_hz, expected_hz):
    import numpy as np

    samples = np.frombuffer(raw, dtype="<i2").reshape(-1, 2).astype(float)
    iq = samples[:, 0] + 1j * samples[:, 1]
    iq -= np.mean(iq)
    freqs = np.fft.fftfreq(len(iq), d=1 / rate_hz)
    spectrum = np.abs(np.fft.fft(iq * np.hanning(len(iq)))) ** 2
    indices = np.flatnonzero(np.abs(freqs - expected_hz) <= 1500)
    if not len(indices) or not np.any(spectrum):
        return None
    peak = indices[np.argmax(spectrum[indices])]
    noise = np.median(spectrum[np.abs(freqs) > 2000])
    return {
        "expected_offset_hz": expected_hz,
        "measured_offset_hz": round(float(freqs[peak]), 1),
        "peak_above_median_db": round(float(10 * np.log10(spectrum[peak] / noise)), 2)
        if noise > 0 and spectrum[peak] > 0 else None,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True,
                        help="the carrier's CH340 serial port, for example /dev/ttyUSB0")
    parser.add_argument("--spi", type=int, choices=(8, 16), default=8, help="SPI MHz")
    parser.add_argument("--path", choices=PATHS, default="auto")
    parser.add_argument("--rate", type=int, choices=(125000, 250000), default=125000)
    parser.add_argument("--log", type=Path, help="append measurements as JSONL")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("identity")
    probe = commands.add_parser("probe", help="test RX status and RSSI at each frequency")
    probe.add_argument("hz", nargs="*", type=int, help="defaults to the carrier and edge grid")
    window = commands.add_parser("window", help="save a checked IQ16LE window")
    window.add_argument("hz", type=int)
    window.add_argument("output", type=Path)
    window.add_argument("--ms", type=int, default=3)
    tone = commands.add_parser("tone", help="track a known tone across two LO settings")
    tone.add_argument("signal_hz", type=int)
    tone.add_argument("output", type=Path, help="directory for raw capture files")
    bench = commands.add_parser("bench", help="measure continuous SPI/FIFO servicing without UART in the loop")
    bench.add_argument("hz", type=int)
    bench.add_argument("--ms", type=int, default=10000)
    args = parser.parse_args()

    if args.command == "identity":
        operations = [(0, 915_000_000, 0, None, None)]
    elif args.command == "probe":
        operations = [(1, hz, 0, None, None) for hz in (args.hz or GRID_HZ)]
    elif args.command == "window":
        limit = 3 if args.rate == 250000 else 7
        if not 1 <= args.ms <= limit:
            parser.error(f"--ms must be 1..{limit} at this rate")
        operations = [(2, args.hz, args.ms, args.output, None)]
    elif args.command == "tone":
        args.output.mkdir(parents=True, exist_ok=True)
        operations = [(2, args.signal_hz + delta, 3 if args.rate == 250000 else 7,
                       args.output / f"{args.signal_hz + delta}.iq16", -delta)
                      for delta in (-25000, 25000)]
    else:
        if not 1 <= args.ms <= 60000:
            parser.error("--ms must be 1..60000")
        operations = [(3, args.hz, args.ms, None, None)]
    for op, hz, _, _, _ in operations:
        low, high = (80_000_000, 2_800_000_000) if op == 1 else (100_000_000, 2_740_000_000)
        if not low <= hz <= high:
            parser.error(f"{hz} Hz is outside this mode's {low}..{high} Hz bounds")

    import serial

    port = serial.Serial(baudrate=BAUD, timeout=0.1, write_timeout=1)
    port.port = args.port
    port.dtr = False
    port.rts = False
    ok = True
    try:
        with port:
            for op, hz, ms, output, tone_offset in operations:
                row, raw = run(port, op, hz, args.rate // 4, PATHS[args.path], ms, args.spi * 1_000_000)
                if raw:
                    if tone_offset is not None:
                        row["tone"] = measure_tone(raw, row["rate_hz"], tone_offset)
                    with output.open("xb") as stream:
                        stream.write(raw)
                    row["iq_file"] = str(output)
                line = json.dumps(row)
                print(line, flush=True)
                if args.log:
                    with args.log.open("a", encoding="utf-8") as log:
                        print(line, file=log)
                ok &= row["result"] == 0
    except (OSError, ValueError) as error:
        parser.exit(2, f"{error}\n")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
