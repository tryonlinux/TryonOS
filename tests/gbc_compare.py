# gbc_compare.py: does gbc's picture (a .ppm from tests/gbc_test) match a test ROM's reference
# .png? Colours may differ (gbc tints them); every pixel must have the same colour as every
# other pixel that has its colour in the reference. Plain Python, no packages. Used by make gbc-test.
import sys, zlib, struct
def png(path):
    d = open(path,'rb').read(); i = 8; idat = b''; pal = None
    while i < len(d):
        n, t = struct.unpack('>I4s', d[i:i+8]); body = d[i+8:i+8+n]; i += 12 + n
        if t == b'IHDR': w, h, bd, ct = struct.unpack('>IIBB', body[:10])
        elif t == b'PLTE': pal = [body[j:j+3] for j in range(0, n, 3)]
        elif t == b'IDAT': idat += body
    raw = zlib.decompress(idat)
    bpp = {0:1, 2:3, 3:1, 4:2, 6:4}[ct]
    if bd < 8: assert ct in (0,3)
    stride = (w * bpp * bd + 7) // 8; out = []; prev = bytearray(stride); p = 0
    for y in range(h):
        f = raw[p]; line = bytearray(raw[p+1:p+1+stride]); p += 1 + stride
        b = max(1, bpp * bd // 8)
        for x in range(stride):
            a = line[x-b] if x >= b else 0; up = prev[x]; c = prev[x-b] if x >= b else 0
            if f == 1: line[x] = (line[x] + a) & 255
            elif f == 2: line[x] = (line[x] + up) & 255
            elif f == 3: line[x] = (line[x] + (a + up) // 2) & 255
            elif f == 4:
                pa, pb, pc = abs(up - c), abs(a - c), abs(a + up - 2 * c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else up if pb <= pc else c)) & 255
        prev = line
        for x in range(w):
            if bd < 8:
                v = (line[x * bd // 8] >> (8 - bd - (x * bd) % 8)) & ((1 << bd) - 1)
            else: v = tuple(line[x*bpp:(x+1)*bpp][:3]) if bpp >= 3 else line[x*bpp]
            if ct == 3: v = tuple(pal[v])
            out.append(v)
    return w, h, out
def ppm(path):
    d = open(path, 'rb').read(); hdr = d.split(b'\n', 1); px = hdr[1]
    return [tuple(px[i:i+3]) for i in range(0, len(px), 3)]
w, h, ref = png(sys.argv[1]); mine = ppm(sys.argv[2])
m = {}; bad = 0
for i, (r, o) in enumerate(zip(ref, mine)):
    if r not in m: m[r] = o
    if m[r] != o: bad += 1
inv = {}
for k, v in m.items(): inv.setdefault(v, []).append(k)
merged = sum(len(v) - 1 for v in inv.values())   # two reference colours drawn as one
if bad or merged or len(mine) != len(ref):
    print(f"FAILED: {bad} pixels differ, {merged} colours run together")
    sys.exit(1)
print(f"passed (matches the reference, {len(m)} colours)")
