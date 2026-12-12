#!/usr/bin/env python3
# make exfat-test: src/exfat.c against disk images made by macOS's own exFAT.
#  Reading: macOS writes a 6 GB image (nested folders, long and non-English names, a file in
#    FAT-chained pieces, an empty file, a file over 4 GB whose end was never written), then
#    build/exfat_test reads it all back; every size and checksum must match, seeking too.
#  Writing: build/exfat_test -write makes, writes, grows, cuts, renames, moves and deletes on a
#    small image; then macOS's fsck_exfat must find nothing wrong, and macOS must read back
#    exactly what the test says should be there.
# The images are deleted afterwards (kept if something's wrong, to look at).
import os, pathlib, random, re, subprocess, sys, tempfile, unicodedata

ROOT = pathlib.Path(__file__).resolve().parent.parent
TEST = ROOT / 'build' / 'exfat_test'
bad = 0

def fnv(data, h=0xcbf29ce484222325):
    for b in data:
        h = ((h ^ b) * 0x100000001b3) & 0xffffffffffffffff
    return h

def run(*a, check=True):
    return subprocess.run([str(x) for x in a], check=check, capture_output=True, text=True)

def wrong(*msg):
    global bad
    print('WRONG', *msg)
    bad += 1

def narrow(name):                               # how exfat_test prints names: ? for non-ASCII
    return ''.join(c if ord(c) < 128 else '?' for c in unicodedata.normalize('NFC', name))

class Image:
    def __init__(self, name, size):
        self.path = ROOT / 'build' / name
        if self.path.exists(): self.path.unlink()
        run('hdiutil', 'create', '-quiet', '-size', size, '-fs', 'ExFAT', '-volname', 'XTEST', '-layout', 'MBRSPUD',
            self.path.with_suffix('.dmg'))
        self.path.with_suffix('.dmg').rename(self.path)
    def mount(self):
        self.mnt = pathlib.Path(tempfile.mkdtemp(prefix='exfat-', dir=ROOT / 'build'))
        run('hdiutil', 'attach', '-quiet', '-imagekey', 'diskimage-class=CRawDiskImage', '-mountpoint', self.mnt, self.path)
        return self.mnt
    def unmount(self):
        run('hdiutil', 'detach', '-quiet', self.mnt)
        self.mnt.rmdir()

def interleaved(mnt, rnd):                      # two files written a piece each in turn
    pa, pb = mnt / 'split' / 'one.bin', mnt / 'split' / 'two.bin'
    pa.parent.mkdir()
    da, db = bytearray(), bytearray()
    for i in range(30):
        x, y = rnd.randbytes(70_000), rnd.randbytes(50_000)
        with open(pa, 'ab') as f: f.write(x); f.flush(); os.fsync(f.fileno())
        with open(pb, 'ab') as f: f.write(y); f.flush(); os.fsync(f.fileno())
        da += x; db += y
    return da, db

# ---------------------------------------------------------------- reading
img = Image('exfat-read.img', '6g')
mnt = img.mount()
want = {}
try:
    rnd = random.Random(7)
    def put(rel, data):
        p = mnt / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)
        want['/' + narrow(rel)] = (len(data), fnv(data))
    put('hello.txt', b'Hello from exFAT\n')
    put('empty', b'')
    put('a/b/c/deep.txt', b'deep down\n' * 100)
    put('A file with a really long name, longer than fifteen characters.txt', b'long name\n')
    put('café.txt', b'accent\n')
    put('random.bin', rnd.randbytes(3_000_000))
    for i in range(40):
        put('many/file%02d.txt' % i, ('file %d\n' % i).encode() * (i * 50))
    da, db = interleaved(mnt, rnd)
    want['/split/one.bin'] = (len(da), fnv(da))
    want['/split/two.bin'] = (len(db), fnv(db))
    head = b'START' + rnd.randbytes(10_000)     # over 4 GB: data at the start, the size set by
    (mnt / 'big.bin').write_bytes(head)         # truncate (nothing written past the start)
    os.truncate(mnt / 'big.bin', 4_500_000_000)
finally:
    img.unmount()

out = run(TEST, img.path).stdout.splitlines()
print(out[0])
got = {}
for line in out[1:]:
    parts = line.rsplit(' ', 2)
    if len(parts) == 3 and parts[1].isdigit(): got[parts[0]] = (int(parts[1]), int(parts[2], 16))
    elif not line.endswith('/ dir'): wrong(line)
for name, w in want.items():
    if got.get(name) != w: wrong(name, 'want', w, 'got', got.get(name))
for name in got:
    if name not in want and name != '/big.bin': wrong('extra', name)
def piece(path, off, n, expect):
    r = run(TEST, img.path, path, off, n).stdout.split()
    if (int(r[0]), int(r[1], 16)) != (len(expect), fnv(expect)): wrong('piece', path, off, n, r)
if got.get('/big.bin', (0,))[0] != 4_500_000_000: wrong('size of big.bin', got.get('/big.bin'))
piece('/big.bin', 0, len(head), head)
piece('/big.bin', 4_400_000_000, 1000, bytes(1000))
piece('/big.bin', 4_499_999_000, 5000, bytes(1000))      # only 1000 are left
piece('/split/one.bin', 1_234_567, 100_000, bytes(da[1_234_567:1_334_567]))
print('reading: %d files checked' % len(want))
if not bad: img.path.unlink()

# ---------------------------------------------------------------- writing
img = Image('exfat-write.img', '300m')
mnt = img.mount()
try:
    rnd = random.Random(8)
    (mnt / 'hello.txt').write_bytes(b'hello\n')
    (mnt / 'a/b/c').mkdir(parents=True)
    (mnt / 'a/b/c/deep.txt').write_bytes(b'deep\n')
    (mnt / 'random.bin').write_bytes(rnd.randbytes(3_000_000))
    interleaved(mnt, rnd)
finally:
    img.unmount()

r = run(TEST, img.path, '-write', check=False)
for line in r.stdout.splitlines():
    if line.startswith('FAIL'): wrong(line)
if r.returncode and not bad: wrong('exfat_test -write exited with', r.returncode)

dev = run('diskutil', 'image', 'attach', '--noMount', img.path).stdout.split()[0]
fsck = run('fsck_exfat', '-n', dev + 's1', check=False)
run('hdiutil', 'detach', '-quiet', dev)
if fsck.returncode != 0 or re.search(r'(?i)corrupt|error|incorrect|mismatch|invalid', fsck.stdout + fsck.stderr):
    wrong('fsck_exfat:\n' + fsck.stdout + fsck.stderr)

mnt = img.mount()
checked = 0
try:
    files = {}
    for p in mnt.rglob('*'):
        if p.is_file(): files['/' + narrow(str(p.relative_to(mnt)))] = p
    state = {}                                  # what each path should be at the end
    for line in r.stdout.splitlines():
        kind, _, rest = line.partition(' ')
        if kind == 'EXPECT':
            path, size, h = rest.rsplit(' ', 2)
            state[path] = (int(size), int(h, 16))
        elif kind == 'EXPECT-EXISTS': state[rest] = 'exists'
        elif kind == 'GONE': state[rest] = 'gone'
    for path, w in state.items():
        p = files.get(path)
        if w == 'gone':
            if p or (mnt / path[1:]).exists(): wrong('still there', path)
        elif not p: wrong('missing', path)
        elif w != 'exists':
            data = p.read_bytes()
            if (len(data), fnv(data)) != w: wrong(path, 'size', len(data), 'want', w[0])
        checked += 1
finally:
    img.unmount()
print('writing: %d things checked; fsck_exfat: %s' % (checked, 'clean' if fsck.returncode == 0 else 'NOT clean'))
if not bad: img.path.unlink()
print('all right' if not bad else '%d WRONG' % bad)
sys.exit(1 if bad else 0)
