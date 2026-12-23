"""Run `pram sweep` ranges on the lr2021-sdr console and save freq,rssi CSV.
usage: tb_sweep.py PORT out.csv start stop step [start stop step ...] (Hz)
"""
import sys, time, serial
port, out = sys.argv[1], sys.argv[2]
r = [int(float(a)) for a in sys.argv[3:]]
s = serial.Serial(); s.port, s.baudrate, s.timeout = port, 115200, 0.2
s.dtr = s.rts = False; s.open(); time.sleep(0.3); s.read(1 << 20)
s.write(b'pram load\r\n'); time.sleep(2); s.read(1 << 20)
rows = []
for i in range(0, len(r), 3):
    a, b, st = r[i:i + 3]
    s.write(('pram sweep %d %d %d\r\n' % (a, b, st)).encode())
    buf, end = b'', time.time() + 4
    while time.time() < end:
        d = s.read(65536)
        if d: buf += d; end = time.time() + 2
    for line in buf.decode(errors='replace').splitlines():
        p = line.strip().split(',')
        if len(p) == 2 and p[0].isdigit():
            rows.append((int(p[0]), float(p[1])))
        elif 'error' in line.lower() or 'st=-' in line:
            print(line.strip())
with open(out, 'w') as f:
    f.write('freq_hz,rssi_dbm\n')
    for a, b in rows: f.write('%d,%.1f\n' % (a, b))
print(len(rows), 'points')
