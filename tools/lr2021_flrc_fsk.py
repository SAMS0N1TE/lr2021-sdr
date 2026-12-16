# SPDX-License-Identifier: MIT
"""FLRC frames as plain 2-FSK bits, so a radio without an FLRC modem
(an SX1262, for example) can send to and receive from an LR2021 in FLRC.

Radio settings for 260 kbit/s FLRC (LR2021 rate code 7, no shaping):
2-FSK, 260000 bit/s, 65 kHz deviation, no pulse shaping, 467 kHz RX filter,
32-bit sync, fixed length, no CRC, no whitening.

  encode: FSK sync word and payload that an LR2021 receives as FLRC.
  decode: payload from the bytes an FSK receiver read after the wire sync.
"""
import argparse
import sys

# Kept output bits per period of the rate 1/2 mother code.
PUNCTURE = {'1/2': (1, 1), '3/4': (1, 1, 1, 0, 0, 1), '2/3': (1, 1, 1, 0), '1': None}
# Sent after the alternating preamble and before the FLRC sync word.
TX_FSK_SYNC = bytes.fromhex('AAA43EE2')
POLY = (0x5B, 0x79)
TAIL = 6


def to_wire(data, prior=1):
    """Each bit XOR the previous input bit XOR (bit index mod 2), MSB first."""
    out = bytearray()
    for x in data:
        out.append(x ^ (x >> 1) ^ (prior << 7) ^ 0x55)
        prior = x & 1
    return bytes(out)


def from_wire(data, prior=1):
    out = bytearray()
    for x in data:
        v = x ^ (prior << 7) ^ 0x55
        v ^= v >> 1
        v ^= v >> 2
        v ^= v >> 4
        prior = v & 1
        out.append(v)
    return bytes(out)


def bits(data):
    return [(x >> k) & 1 for x in data for k in range(7, -1, -1)]


def octets(v):
    return bytes(sum(b << (7 - i) for i, b in enumerate(v[j:j + 8])) for j in range(0, len(v), 8))


def parity(x):
    return bin(x).count('1') & 1


def convolve(data):
    """K=7 code, newest bit in bit 6, outputs 0x5B then 0x79, six zero tail bits."""
    h, out = 0, []
    for b in bits(data) + [0] * TAIL:
        h = (h >> 1) | (b << 6)
        out += [parity(h & POLY[0]), parity(h & POLY[1])]
    return out


def code(data, cr):
    keep = PUNCTURE[cr]
    if keep is None:
        return bits(data)
    return [x for i, x in enumerate(convolve(data)) if keep[i % len(keep)]]


def coded_bits(length, cr):
    keep = PUNCTURE[cr]
    if keep is None:
        return 8 * length
    n = 2 * (8 * length + TAIL)
    return sum(keep[i % len(keep)] for i in range(n))


def viterbi(wire, length, keep, prior):
    """Hard decision decoder over the code and the wire transform together.
    The state is the encoder memory plus the last coded bit, so one wrong
    wire bit costs one bit instead of inverting the rest of the frame."""
    steps = 8 * length + TAIL
    inf = 1 << 30
    metric = [inf] * 128
    metric[prior] = 0
    paths, i = [], 0
    for t in range(steps):
        idx = []
        for k in (2 * t, 2 * t + 1):
            if keep[k % len(keep)]:
                idx.append(i)
                i += 1
            else:
                idx.append(None)
        new = [inf] * 128
        back = [0] * 128
        for st in range(128):
            m = metric[st]
            if m >= inf:
                continue
            s = st >> 1
            for b in (0, 1):
                h = s | (b << 6)
                cost, last = m, st & 1
                for g, wi in zip(POLY, idx):
                    if wi is None:
                        continue
                    o = parity(h & g)
                    if wi < len(wire):
                        cost += (o ^ last ^ (wi & 1)) != wire[wi]
                    last = o
                n = (((s >> 1) | (b << 5)) << 1) | last
                if cost < new[n]:
                    new[n] = cost
                    back[n] = st
        paths.append(back)
        metric = new
    # End on the zero state unless the tail was cut off.
    st = min(range(128), key=lambda k: (metric[k], k >> 1 != 0))
    best, out = metric[st], []
    for back in reversed(paths):
        out.append(st >> 6)
        st = back[st]
    out.reverse()
    return octets(out[:8 * length]), best


def encode(payload, sync, cr):
    """FSK sync word and payload for an LR2021 receiving fixed-length FLRC."""
    return TX_FSK_SYNC, to_wire(sync + octets(code(payload, cr))) + b'\x55'


def rx_sync(sync):
    """Sync word an FSK receiver matches to hear an LR2021's FLRC frames."""
    return to_wire(sync)


def decode(frame, sync, length, cr):
    """Payload and corrected bit count from the bytes read after rx_sync(sync)."""
    need = (coded_bits(length, cr) + 7) // 8
    if len(frame) < length:
        raise ValueError(f'{cr} with {length} bytes needs up to {need} bytes after the sync')
    prior = sync[-1] & 1
    if PUNCTURE[cr] is None:
        return from_wire(frame[:length], prior), 0
    return viterbi(bits(frame[:need]), length, PUNCTURE[cr], prior)


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('mode', choices=('encode', 'decode', 'sync'))
    p.add_argument('hex', nargs='?', default='')
    p.add_argument('--sync', default='D391A6C5', help='FLRC sync word, 32 bits')
    p.add_argument('--cr', default='1', choices=tuple(PUNCTURE), help='FLRC code rate')
    p.add_argument('--length', type=int, help='FLRC payload length in bytes (decode)')
    a = p.parse_args(argv)
    sync = bytes.fromhex(a.sync)
    data = bytes.fromhex(a.hex)
    if len(sync) != 4:
        p.error('--sync takes 4 bytes')
    if a.mode == 'sync':
        print(f'tx fsk sync {TX_FSK_SYNC.hex().upper()}  rx fsk sync {rx_sync(sync).hex().upper()}')
    elif a.mode == 'encode':
        s, body = encode(data, sync, a.cr)
        print(f'fsk sync {s.hex().upper()}  payload {len(body)} bytes')
        print(body.hex().upper())
    else:
        if not a.length:
            p.error('decode needs --length')
        out, errors = decode(data, sync, a.length, a.cr)
        print(out.hex().upper())
        print(f'corrected bits {errors}', file=sys.stderr)


if __name__ == '__main__':
    main()
