"""Radio bus checks on the lr2021-sdr console: SPI clock sweep with 3 s FIFO
checks at 125 ksample/s, then the two-speed bus (commands at 16 MHz, FIFO
sessions at a faster clock) at 500 ksample/s IQ16 and 1 Msample/s IQ8.

usage: w16_spi.py PORT out.jsonl [freq_hz] [--fast 20000000,26666666] [--session 26666666]
Each result is one JSON line. Stops a clock step at its first failure.
"""
import sys, time, json, re
import serial

args = sys.argv[1:]
fast, session = [20000000, 26666666], 26666666
if '--fast' in args:
    i = args.index('--fast'); fast = [int(x) for x in args[i + 1].split(',') if x]; del args[i:i + 2]
if '--session' in args:
    i = args.index('--session'); session = int(args[i + 1]); del args[i:i + 2]
port, out = args[0], args[1]
freq = int(float(args[2])) if len(args) > 2 else 915000000

s = serial.Serial()
s.port, s.baudrate, s.timeout = port, 115200, 0.2
s.dtr = s.rts = False
s.open()
time.sleep(0.3); s.read(1 << 20)
fo = open(out, 'a')


def run(cmd, quiet=0.8, cap=20.0):
    s.write((cmd + '\r\n').encode())
    buf, end, hard = b'', time.time() + quiet, time.time() + cap
    while time.time() < min(end, hard):
        d = s.read(65536)
        if d:
            buf += d; end = time.time() + quiet
    return buf.decode(errors='replace').replace('\r', '')


def last(t, key):
    lines = [l.strip() for l in t.splitlines() if key in l]
    return lines[-1] if lines else t.strip()[-200:]


def emit(rec):
    rec['t'] = time.strftime('%H:%M:%S')
    print(json.dumps(rec), flush=True); fo.write(json.dumps(rec) + '\n'); fo.flush()


def checks(n, cmd, key, wait):
    res = []
    for i in range(n):
        t = run(cmd, wait, 20)
        line = last(t, key)
        ok = ' PASS' in line or line.endswith('PASS') or 'result=PASS' in line
        res.append(line[:220])
        if not ok:
            return False, res
    return True, res


emit({'step': 'tune', 'freq': freq, 'out': last(run('tune %d' % freq), 'tune')})
for hz in [16000000] + fast:
    v = last(run('spiclk %d' % hz), 'spiclk')
    b = last(run('spibench 200', 1.2), 'spibench')
    ok, res = checks(10 if hz == 16000000 else 5, 'check 3000', 'check', 4.5)
    after = last(run('spiclk'), 'spiclk')
    emit({'step': 'clock', 'hz': hz, 'spiclk': v, 'spibench': b, 'pass': ok, 'checks': res, 'after': after})
    if not ok or 'version=1.24' not in after:
        emit({'step': 'stop', 'hz': hz, 'note': 'failed; restoring at 16 MHz'})
        break
run('spiclk 16000000')
# After a failed fast clock the radio needs a restore at 16 MHz before more checks.
run('rxrestore', 1.5)
ok, res = checks(1, 'check 500', 'check', 1.5)
emit({'step': 'recover', 'pass': ok, 'checks': res})
if not ok:
    emit({'step': 'stop', 'note': 'radio did not recover at 16 MHz; reset the S3'})
    s.close(); sys.exit(1)

# Two-speed bus: commands and recovery at 16 MHz, FIFO sessions at `session`.
emit({'step': 'session', 'out': last(run('spiclk 16000000 0 2 %d' % session), 'spiclk')})
for name, rx in (('500k IQ16', 'rxbw 125000'), ('1M IQ8 route2 code25', 'rxbw 250000 2 25'),
                 ('1M IQ8 route1 code17', 'rxbw 250000 1 17 1000000')):
    r = last(run(rx), 'rxbw')
    ok, res = checks(5, 'scheck 3000', 'scheck', 4.5)
    emit({'step': 'scheck', 'mode': name, 'rxbw': r, 'pass': ok, 'checks': res})
emit({'step': 'restore', 'rxbw': last(run('rxbw 31250 0'), 'rxbw'),
      'spiclk': last(run('spiclk 16000000 0 2 16000000'), 'spiclk')})
s.close()
