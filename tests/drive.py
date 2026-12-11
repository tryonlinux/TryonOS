#!/usr/bin/env python3
"""Boot TryonOS in QEMU without a window, type the given lines, print what it shows.
Usage: tests/drive.py 'help' 'hello you' ...   (\\x13 style escapes allowed in lines)
Environment: IMG (disk image), MEM (memory), DELAY (seconds after each line),
UNTIL (after the last line, wait until this text appears), TIMEOUT (seconds, for UNTIL)"""
import subprocess, time, os, sys, select, re
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ovmf = subprocess.check_output(['brew', '--prefix', 'qemu'], text=True).strip() + '/share/qemu/edk2-x86_64-code.fd'
p = subprocess.Popen(['qemu-system-x86_64', '-m', os.environ.get('MEM', '4G'), '-net', 'none', '-nographic',
    '-smp', os.environ.get('CPUS', '4'), '-accel', 'tcg,thread=multi,tb-size=2048', '-cpu', 'max'] + os.environ.get('QEMU_OPTS', '').split() + [
    '-drive', f'if=pflash,format=raw,readonly=on,file={ovmf}',
    '-drive', f'format=raw,file=' + os.environ.get('IMG', f'{root}/build/usb.img')],
    stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
out = b''
def pump(t):
    global out
    end = time.time() + t
    while time.time() < end:
        r, _, _ = select.select([p.stdout], [], [], 0.05)
        if r: out += os.read(p.stdout.fileno(), 65536)
def wait_for(s, t=20):
    end = time.time() + t
    while time.time() < end and s.encode() not in out: pump(0.2)
wait_for('Type \'help\'')
pump(0.5)
delay = float(os.environ.get('DELAY', '1.0'))
for line in sys.argv[1:]:
    line = line.encode().decode('unicode_escape')
    if not line.endswith('\x00'): line += '\r'
    else: line = line[:-1]
    for ch in line:
        p.stdin.write(ch.encode('latin1')); p.stdin.flush(); time.sleep(0.01)
    pump(delay)
if os.environ.get('UNTIL'):        # keep waiting for this text (e.g. a slow program finishing)
    wait_for(os.environ['UNTIL'], float(os.environ.get('TIMEOUT', '600')))
    pump(0.5)
p.kill()
txt = out.decode('latin1')
txt = re.sub(r'\x1b\[[0-9;?]*[A-Za-z]', '', txt)
start = txt.find('TryonOS 0.')
print(txt[start:] if start >= 0 else txt[-4000:])
