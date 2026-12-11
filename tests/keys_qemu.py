#!/usr/bin/env python3
"""Exercise real PS/2 and USB devices with QMP, including firmware reconnection.
Uses a disposable virtual FAT directory under build; never mounts or edits usb.img.
Run after make: python3 tests/keys_qemu.py [ps2|usb|auto]
For graphical movement/jump regression: make keys-graphics-build, then add --game.
"""
import json, os, pathlib, re, select, shutil, socket, subprocess, sys, tempfile, time
ROOT = pathlib.Path(__file__).resolve().parent.parent

def run(mode, game=False):
    if mode not in ('ps2', 'usb', 'auto'):
        raise ValueError('choose ps2, usb or auto (UEFI tests)')
    work = pathlib.Path(tempfile.mkdtemp(prefix='keys-', dir=ROOT / 'build'))
    disk = work / 'disk'
    for d in ['EFI/BOOT', 'bin/system', 'home']:
        (disk / d).mkdir(parents=True)
    shutil.copy(ROOT / ('build/keys-graphics/BOOTX64.EFI' if game else 'build/EFI/BOOT/BOOTX64.EFI'), disk / 'EFI/BOOT/BOOTX64.EFI')
    shutil.copy(ROOT / ('build/keys-graphics/keytest.efi' if game else 'build/bin/system/keytest.efi'), disk / 'bin/system/keytest.efi')
    # A second program proves that firmware input works again after the test exits.
    shutil.copy(ROOT / 'build/bin/date.efi', disk / 'bin/date.efi')
    if game:
        (disk/'bin/games').mkdir(parents=True)
        shutil.copy(ROOT/'build/keys-graphics/leap.efi',disk/'bin/games/leap.efi')
    qmp_path = '/tmp/tryonos-keys-%d.sock' % os.getpid()
    prefix = subprocess.check_output(['brew', '--prefix', 'qemu'], text=True).strip()
    cmd = ['qemu-system-x86_64', '-m', '256M', '-net', 'none', '-display', 'none',
           '-vga', 'none', '-serial', 'stdio', '-monitor', 'none', '-qmp', 'unix:%s,server=on,wait=off' % qmp_path,
           '-drive', 'if=pflash,format=raw,readonly=on,file=%s/share/qemu/edk2-x86_64-code.fd' % prefix,
           '-drive', 'format=raw,file=fat:rw:%s' % disk]
    if game:
        v = cmd.index('-vga'); del cmd[v:v+2]
        cmd += ['-debugcon', 'file:'+str(work/'debug.log'), '-smp', '4', '-accel', 'tcg,thread=multi', '-cpu', 'max']
    if mode in ('usb', 'auto'): cmd += ['-device', 'qemu-xhci', '-device', 'usb-kbd']
    p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    output = bytearray()
    sock = None
    def pump(seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            ready, _, _ = select.select([p.stdout], [], [], min(.05, max(0, end-time.monotonic())))
            if ready:
                data = os.read(p.stdout.fileno(), 65536)
                if not data: raise RuntimeError('QEMU exited')
                if not game: output.extend(data)
            if game and (work/'debug.log').exists():
                output[:] = (work/'debug.log').read_bytes()
    def wait(text, start=0, timeout=35):
        end = time.monotonic()+timeout
        while text.encode() not in output[start:]:
            if time.monotonic() > end: raise AssertionError('missing '+text)
            pump(.1)
    def type_serial(s):
        p.stdin.write(s.encode()); p.stdin.flush()
    try:
        end = time.monotonic()+10
        while not os.path.exists(qmp_path):
            if time.monotonic()>end: raise RuntimeError('no QMP socket')
            pump(.05)
        sock = socket.socket(socket.AF_UNIX); sock.settimeout(10); sock.connect(qmp_path); stream=sock.makefile('rwb', buffering=0)
        json.loads(stream.readline())
        def qmp(name, args=None):
            stream.write((json.dumps({'execute':name, 'arguments':args or {}})+'\n').encode())
            while True:
                r=json.loads(stream.readline())
                if 'error' in r: raise RuntimeError(r)
                if 'return' in r: return r['return']
        qmp('qmp_capabilities')
        def key(name, down):
            qmp('input-send-event', {'events':[{'type':'key','data':{'down':down,'key':{'type':'qcode','data':name}}}]})
            pump(.12)
        wait("Type 'help'")
        type_serial('keytest %s log\r' % mode)
        wait('READY')
        expected = {'ps2':'PS/2 (real releases)', 'usb':'USB HID (real releases)', 'auto':'PS/2 + USB HID (real releases)'}[mode]
        assert expected.encode() in output, 'wrong backend: '+expected
        start=len(output)
        key('left',True); key('a',True); key('spc',True)
        wait('PRESS LEFT',start); wait('PRESS A',start); wait('PRESS SPACE',start)
        pump(.6)
        assert b'RELEASE LEFT' not in output[start:], 'held key expired'
        key('a',False); wait('RELEASE A',start)
        assert b'RELEASE LEFT' not in output[start:] and b'RELEASE SPACE' not in output[start:]
        key('left',False); key('spc',False); wait('RELEASE LEFT',start); wait('RELEASE SPACE',start)
        key('shift',True); key('w',True); key('w',False); key('shift',False)
        wait('PRESS LSHIFT',start); wait('RELEASE LSHIFT',start); wait('RELEASE W',start)
        key('esc',True); key('esc',False); wait('firmware keyboard restored',start)
        pump(.3)
        if game:
            mark=len(output)
            for name in ['l','e','a','p','ret']:
                key(name,True); key(name,False)
            wait('INPUT want=0',mark)
            pump(1)
            mark=len(output)
            key('spc',True); wait('JUMP fired',mark); key('spc',False)
            key('right',True); wait('INPUT want=1',mark)
            pump(.15)
            mark=len(output)
            key('right',False); wait('INPUT want=0',mark)
            pump(.5)
            key('q',True); key('q',False); wait('leap: best score',mark)
            pump(.3)
        # Use the same physical keyboard, not serial, to start a second keytest.
        mark=len(output)
        for name in ['k','e','y','t','e','s','t','spc','f','i','r','m','w','a','r','e','spc','l','o','g','ret']:
            key(name,True); key(name,False)
        wait('firmware (estimated releases)',mark)
        wait('READY',mark)
        key('esc',True); key('esc',False); wait('firmware keyboard restored',mark)
        print(mode+': '+('graphical movement/jump, ' if game else '')+'real releases, simultaneous holds, modifiers, and shell input after exit passed', flush=True)
    except Exception:
        print(re.sub(r'\x1b\[[0-9;?]*[A-Za-z]','',output.decode(errors='replace'))[-6000:])
        raise
    finally:
        (work/'serial.log').write_bytes(output)
        p.terminate()
        try: p.wait(timeout=3)
        except subprocess.TimeoutExpired: p.kill(); p.wait()
        if sock: sock.close()
        if os.path.exists(qmp_path): os.unlink(qmp_path)
        print('QEMU log:',work/'serial.log')

if __name__=='__main__':
    game = '--game' in sys.argv
    for mode in ([a for a in sys.argv[1:] if a != '--game'] or ['ps2','usb']): run(mode,game)
