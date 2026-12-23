import sys, time, serial
port = sys.argv[1]; frames = int(sys.argv[2]) if len(sys.argv) > 2 else 300
s = serial.Serial(); s.port, s.baudrate, s.timeout = port, 115200, 0.2
s.dtr = s.rts = False; s.open(); time.sleep(0.3); s.read(1 << 20)
s.write(b'pram load\r\n'); time.sleep(2); s.read(1 << 20)
s.write(b'tune 915000000\r\n'); time.sleep(0.6); s.read(1 << 20)
t0 = time.time()
s.write(('wfrun 8 %d\r\n' % frames).encode())
buf, end = b'', time.time() + 6
while time.time() < end:
    d = s.read(65536)
    if d: buf += d; end = time.time() + 8
dt = time.time() - t0
i = buf.find(b'WFBIN')
print(buf[i:i + 60].split(b'\n')[0] if i >= 0 else 'no WFBIN header')
n = buf.count(b'\xa5\x5a')
print('frames~%d bytes=%d elapsed=%.2fs fps~%.0f' % (n, len(buf), dt, n / dt))
tail = buf.decode(errors='replace').splitlines()
print(tail[-6:])
