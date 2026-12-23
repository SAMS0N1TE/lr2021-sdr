"""Tune the lr2021-sdr console to each frequency, capture, dump, measure.

usage: tb_probe.py PORT out.jsonl f1 f2 ... (Hz; suffix M allowed) [--ms 20] [--off 30000]
Per frequency: tune result, capture result, sample count, mean power (dBFS of
full-scale int16), noise floor (median bin), top 3 tones (offset Hz, dB over floor).
Tunes `off` Hz above the target so a carrier at the target lands at -off.
"""
import sys, time, json, re
import numpy as np, serial

args = [a for a in sys.argv[1:]]
ms, off = 20, 30000
if '--ms' in args:
    i = args.index('--ms'); ms = int(args[i + 1]); del args[i:i + 2]
if '--off' in args:
    i = args.index('--off'); off = int(args[i + 1]); del args[i:i + 2]
port, out = args[0], args[1]
freqs = []
for a in args[2:]:
    freqs.append(int(float(a[:-1]) * 1e6) if a.endswith('M') else int(a))

s = serial.Serial()
s.port, s.baudrate, s.timeout = port, 115200, 0.2
s.dtr = s.rts = False
s.open()
time.sleep(0.3); s.read(1 << 20)


def run(cmd, quiet=1.0, cap=30.0):
    s.write((cmd + '\r\n').encode())
    buf, end, hard = b'', time.time() + quiet, time.time() + cap
    while time.time() < min(end, hard):
        d = s.read(65536)
        if d:
            buf += d; end = time.time() + quiet
    return buf.decode(errors='replace').replace('\r', '')


with open(out, 'a') as fo:
    for f in freqs:
        rec = {'f': f, 'tune_hz': f + off}
        t = run('tune %d' % (f + off), 0.6)
        m = re.search(r'result=(-?\d+)', t)
        rec['tune'] = int(m.group(1)) if m else None
        if rec['tune'] != 0:
            rec['text'] = t.strip()[-200:]
            print(json.dumps(rec)); fo.write(json.dumps(rec) + '\n'); fo.flush(); continue
        c = run('capture %d' % ms, 0.6)
        rec['capture'] = c.strip().splitlines()[-2][:160] if c.strip() else ''
        d = run('dump', 0.8, 60)
        data = bytearray()
        for line in d.splitlines():
            if line.startswith('lrfifo-hex:'):
                data += bytes.fromhex(line.split()[2])
        if len(data) < 64:
            rec['err'] = 'no data'
            print(json.dumps(rec)); fo.write(json.dumps(rec) + '\n'); fo.flush(); continue
        iq = np.frombuffer(bytes(data[:len(data) // 4 * 4]), dtype='<i2').astype(np.float64)
        x = (iq[0::2] + 1j * iq[1::2]) / 32768.0
        n = len(x)
        fs = n / (ms / 1000.0)
        rec['pairs'] = n; rec['fs'] = round(fs)
        x = x - x.mean()
        rec['pwr_dbfs'] = round(10 * np.log10(np.mean(np.abs(x) ** 2) + 1e-20), 2)
        N = 4096 if n >= 4096 else 1 << int(np.log2(n))
        segs = n // N
        P = np.zeros(N)
        w = np.hanning(N)
        for k in range(segs):
            P += np.abs(np.fft.fftshift(np.fft.fft(x[k * N:(k + 1) * N] * w))) ** 2
        P /= max(segs, 1)
        Pdb = 10 * np.log10(P + 1e-20)
        fr = np.fft.fftshift(np.fft.fftfreq(N, 1 / fs))
        mask = np.abs(fr) > fs / N * 3  # skip DC bins
        floor = np.median(Pdb[mask])
        rec['floor_db'] = round(float(floor), 2)
        idx = np.argsort(np.where(mask, Pdb, -999))[::-1]
        tones = []
        for i in idx:
            if len(tones) >= 3: break
            if any(abs(i - j) < 6 for j, _ in tones): continue
            tones.append((i, Pdb[i]))
        rec['tones'] = [[int(round(fr[i])), round(float(p - floor), 1)] for i, p in tones]
        g = run('gain', 0.4)
        m = re.search(r'step=(\d+).*rssi_raw=(\d+) \((-?[\d.]+) dBm\)', g)
        if m: rec['gain_step'], rec['rssi_dbm'] = int(m.group(1)), float(m.group(3))
        print(json.dumps(rec)); fo.write(json.dumps(rec) + '\n'); fo.flush()
s.close()
