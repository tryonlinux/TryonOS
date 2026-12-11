#!/usr/bin/env python3
"""Opens a TryonOS diary (diary.vault) on a Mac or PC, so the diary never depends on TryonOS.

    python3 tools/diary.py /Volumes/STICK/home/diary.vault              the diary as JSON
    python3 tools/diary.py diary.vault --text > diary.txt               as plain text, oldest first
    python3 tools/diary.py diary.vault --markdown > diary.md

It asks for the passphrase (not shown). What it prints is the diary unencrypted: keep it safe.

The format is described at the top of src/bin/apps/diary.c. AES-256, ChaCha20 and HMAC-SHA-512 are
done here in Python; Argon2id (which is slow in plain Python) uses argon2-cffi if it's
installed (pip install argon2-cffi), otherwise OpenSSL 3.2+ (brew install openssl), otherwise
plain Python (minutes, but it works).
"""
import getpass, hashlib, hmac, json, shutil, struct, subprocess, sys

M64 = (1 << 64) - 1

# ---------------------------------------------------------------- Argon2id (RFC 9106)
def blake2b(data, n):
    return hashlib.blake2b(data, digest_size=n).digest()

def hprime(data, n):
    x = struct.pack('<I', n) + data
    if n <= 64:
        return blake2b(x, n)
    v = blake2b(x, 64)
    out = v[:32]
    while n - len(out) > 64:
        v = blake2b(v, 64)
        out += v[:32]
    return out + blake2b(v, n - len(out))

def _G(v, a, b, c, d):
    va, vb, vc, vd = v[a], v[b], v[c], v[d]
    va = (va + vb + 2 * (va & 0xffffffff) * (vb & 0xffffffff)) & M64
    vd ^= va; vd = (vd >> 32 | vd << 32) & M64
    vc = (vc + vd + 2 * (vc & 0xffffffff) * (vd & 0xffffffff)) & M64
    vb ^= vc; vb = (vb >> 24 | vb << 40) & M64
    va = (va + vb + 2 * (va & 0xffffffff) * (vb & 0xffffffff)) & M64
    vd ^= va; vd = (vd >> 16 | vd << 48) & M64
    vc = (vc + vd + 2 * (vc & 0xffffffff) * (vd & 0xffffffff)) & M64
    vb ^= vc; vb = (vb >> 63 | vb << 1) & M64
    v[a], v[b], v[c], v[d] = va, vb, vc, vd

def _P(v, i):
    _G(v, i[0], i[4], i[8], i[12]); _G(v, i[1], i[5], i[9], i[13])
    _G(v, i[2], i[6], i[10], i[14]); _G(v, i[3], i[7], i[11], i[15])
    _G(v, i[0], i[5], i[10], i[15]); _G(v, i[1], i[6], i[11], i[12])
    _G(v, i[2], i[7], i[8], i[13]); _G(v, i[3], i[4], i[9], i[14])

ROWS = [list(range(16 * r, 16 * r + 16)) for r in range(8)]
COLS = [[2 * c + o + 16 * k for k in range(8) for o in (0, 1)] for c in range(8)]

def compress(x, y):
    r = [a ^ b for a, b in zip(x, y)]
    v = r[:]
    for i in ROWS: _P(v, i)
    for i in COLS: _P(v, i)
    return [a ^ b for a, b in zip(r, v)]

def argon2id_python(pw, salt, m, t, p, n):
    h0 = blake2b(struct.pack('<6I', p, n, m, t, 0x13, 2) + struct.pack('<I', len(pw)) + pw +
                 struct.pack('<I', len(salt)) + salt + struct.pack('<II', 0, 0), 64)
    blocks = m // (4 * p) * 4 * p
    q, seg = blocks // p, blocks // p // 4
    mem = [[None] * q for _ in range(p)]
    for l in range(p):
        for k in range(2):
            mem[l][k] = list(struct.unpack('<128Q', hprime(h0 + struct.pack('<II', k, l), 1024)))
    zero = [0] * 128
    for ps in range(t):
        for sl in range(4):
            print(f'\r  Argon2id in Python: pass {ps + 1} of {t}, {sl * 25}%  ', end='', file=sys.stderr)
            for l in range(p):
                indep = ps == 0 and sl < 2
                ctr, addr = 0, None
                start = 2 if ps == 0 and sl == 0 else 0
                for i in range(start, seg):
                    col = sl * seg + i
                    prev = mem[l][col - 1 if col else q - 1]
                    if indep:
                        if i % 128 == 0 or addr is None:
                            ctr += 1
                            inp = [ps, l, sl, blocks, t, 2, ctr] + [0] * 121
                            addr = compress(zero, compress(zero, inp))
                        rnd = addr[i % 128]
                    else:
                        rnd = prev[0]
                    rl = l if ps == 0 and sl == 0 else (rnd >> 32) % p
                    same = rl == l
                    if ps == 0:
                        area = i - 1 if sl == 0 else (sl * seg + i - 1 if same else sl * seg - (i == 0))
                    else:
                        area = q - seg + i - 1 if same else q - seg - (i == 0)
                    x = (rnd & 0xffffffff) ** 2 >> 32
                    rel = area - 1 - (area * x >> 32)
                    begin = 0 if ps == 0 or sl == 3 else (sl + 1) * seg
                    new = compress(prev, mem[rl][(begin + rel) % q])
                    if ps:
                        new = [a ^ b for a, b in zip(new, mem[l][col])]
                    mem[l][col] = new
    print(file=sys.stderr)
    last = mem[0][q - 1]
    for l in range(1, p):
        last = [a ^ b for a, b in zip(last, mem[l][q - 1])]
    return hprime(struct.pack('<128Q', *last), n)

def argon2id(pw, salt, m, t, p, n):
    try:
        from argon2.low_level import hash_secret_raw, Type
        return hash_secret_raw(pw, salt, t, m, p, n, Type.ID)
    except ImportError:
        pass
    for openssl in (shutil.which('openssl', path='/opt/homebrew/opt/openssl/bin:/usr/local/opt/openssl/bin'), shutil.which('openssl')):
        if not openssl:
            continue
        # (the passphrase goes to OpenSSL on its command line, briefly visible to other
        # programs on this computer; install argon2-cffi to avoid that)
        r = subprocess.run([openssl, 'kdf', '-keylen', str(n), '-kdfopt', 'hexpass:' + pw.hex(),
                            '-kdfopt', 'hexsalt:' + salt.hex(), '-kdfopt', f'memcost:{m}', '-kdfopt', f'iter:{t}',
                            '-kdfopt', f'lanes:{p}', 'ARGON2ID'], capture_output=True, text=True)
        if r.returncode == 0:
            return bytes.fromhex(r.stdout.strip().replace(':', ''))
    print('(no argon2-cffi or OpenSSL 3.2+: doing Argon2id in plain Python, which takes a while)', file=sys.stderr)
    return argon2id_python(pw, salt, m, t, p, n)

# ---------------------------------------------------------------- AES-256 (FIPS 197)
def _xtime(x):
    return (x << 1 ^ (0x1b if x & 0x80 else 0)) & 255

def _sbox():
    s = [0] * 256
    p = q = 1
    while True:
        p = p ^ _xtime(p)
        q ^= q << 1; q ^= q << 2; q ^= q << 4; q &= 255
        if q & 0x80: q ^= 0x09
        rot = lambda v, k: (v << k | v >> (8 - k)) & 255
        s[p] = q ^ rot(q, 1) ^ rot(q, 2) ^ rot(q, 3) ^ rot(q, 4) ^ 0x63
        if p == 1: break
    s[0] = 0x63
    return s
SBOX = _sbox()

def aes_keys(key):
    w = [list(key[i:i + 4]) for i in range(0, 32, 4)]
    rcon = 1
    for i in range(8, 60):
        t = w[i - 1][:]
        if i % 8 == 0:
            t = [SBOX[t[1]] ^ rcon, SBOX[t[2]], SBOX[t[3]], SBOX[t[0]]]
            rcon = _xtime(rcon)
        elif i % 8 == 4:
            t = [SBOX[b] for b in t]
        w.append([a ^ b for a, b in zip(w[i - 8], t)])
    return [sum(w[4 * r:4 * r + 4], []) for r in range(15)]

def aes_block(rk, b):
    s = [x ^ k for x, k in zip(b, rk[0])]
    for r in range(1, 15):
        s = [SBOX[s[(i + 4 * (i % 4)) % 16]] for i in range(16)]
        if r < 14:
            for c in range(0, 16, 4):
                a0, a1, a2, a3 = s[c:c + 4]
                al = a0 ^ a1 ^ a2 ^ a3
                s[c:c + 4] = [a0 ^ al ^ _xtime(a0 ^ a1), a1 ^ al ^ _xtime(a1 ^ a2),
                              a2 ^ al ^ _xtime(a2 ^ a3), a3 ^ al ^ _xtime(a3 ^ a0)]
        s = [x ^ k for x, k in zip(s, rk[r])]
    return bytes(s)

def aes_ctr(key, iv, data):
    rk, ctr, out = aes_keys(key), int.from_bytes(iv, 'big'), bytearray()
    for i in range(0, len(data), 16):
        ks = aes_block(rk, list(ctr.to_bytes(16, 'big')))
        out += bytes(a ^ b for a, b in zip(data[i:i + 16], ks))
        ctr = (ctr + 1) % (1 << 128)
    return bytes(out)

# ---------------------------------------------------------------- ChaCha20 (RFC 8439)
def chacha20(key, nonce, counter, data):
    M = 0xffffffff
    rotl = lambda v, n: (v << n | v >> (32 - n)) & M
    def qr(x, a, b, c, d):
        x[a] = (x[a] + x[b]) & M; x[d] = rotl(x[d] ^ x[a], 16)
        x[c] = (x[c] + x[d]) & M; x[b] = rotl(x[b] ^ x[c], 12)
        x[a] = (x[a] + x[b]) & M; x[d] = rotl(x[d] ^ x[a], 8)
        x[c] = (x[c] + x[d]) & M; x[b] = rotl(x[b] ^ x[c], 7)
    s = [0x61707865, 0x3320646e, 0x79622d32, 0x6b206574] + list(struct.unpack('<8I', key)) + [0] + list(struct.unpack('<3I', nonce))
    out = bytearray()
    for i in range(0, len(data), 64):
        s[12] = (counter + i // 64) & M
        x = s[:]
        for _ in range(10):
            qr(x, 0, 4, 8, 12); qr(x, 1, 5, 9, 13); qr(x, 2, 6, 10, 14); qr(x, 3, 7, 11, 15)
            qr(x, 0, 5, 10, 15); qr(x, 1, 6, 11, 12); qr(x, 2, 7, 8, 13); qr(x, 3, 4, 9, 14)
        ks = struct.pack('<16I', *((a + b) & M for a, b in zip(x, s)))
        out += bytes(a ^ b for a, b in zip(data[i:i + 64], ks))
    return bytes(out)

# ---------------------------------------------------------------- the vault
def open_vault(v, passphrase):
    if len(v) < 160 or v[:8] != b'TDIARY\0\1' or struct.unpack('<I', v[8:12])[0] != 1:
        sys.exit("this isn't a TryonOS diary file")
    m, t, p = struct.unpack('<3I', v[12:24])
    salt, iv, nonce = v[24:56], v[56:72], v[72:84]
    n = struct.unpack('<Q', v[88:96])[0]
    if n != len(v) - 160:
        sys.exit('the diary file is damaged (wrong length)')
    keys = argon2id(passphrase, salt, m, t, p, 128)
    mac = hmac.new(keys[64:], v[:96 + n], hashlib.sha512).digest()
    if not hmac.compare_digest(mac, v[96 + n:]):
        sys.exit('wrong passphrase (or the file was changed)')
    text = aes_ctr(keys[:32], iv, chacha20(keys[32:64], nonce, 0, v[96:96 + n]))
    return json.loads(text.decode('utf-8'))

def as_text(d, md):
    out = []
    for e in sorted(d['entries'], key=lambda e: e['created']):
        title = e['title'] or '(no title)'
        out.append(f"## {title}\n" if md else f"{title}\n{'=' * len(title)}\n")
        facts = [e['created'], e['notebook']]
        for k in ('location', 'mood', 'weather'):
            if e.get(k): facts.append(f'{k}: {e[k]}')
        if e['tags']: facts.append('tags: ' + ', '.join(e['tags']))
        out.append(('*' + ' · '.join(facts) + '*' if md else '   '.join(facts)) + '\n')
        out.append(e['text'].rstrip() + '\n\n')
    return '\n'.join(out) if not md else '# Diary\n\n' + '\n'.join(out)

def main():
    args = sys.argv[1:]
    if not args or args[0].startswith('-'):
        sys.exit(__doc__)
    v = open(args[0], 'rb').read()
    pw = getpass.getpass('Passphrase: ').encode('utf-8')
    d = open_vault(v, pw)
    if '--text' in args or '--markdown' in args:
        sys.stdout.write(as_text(d, '--markdown' in args))
    else:
        json.dump(d, sys.stdout, indent=1, ensure_ascii=False)
        print()

if __name__ == '__main__':
    main()
