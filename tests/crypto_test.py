#!/usr/bin/env python3
# Compares build/crypto_test's output (src/crypto.c) with Python's hashlib, official test
# vectors, and OpenSSL 3+ (brew install openssl: Argon2id and AES-256-CTR). Run: make crypto-test
import hashlib, hmac, subprocess, sys

out = {}
for line in subprocess.run(['build/crypto_test'], capture_output=True, text=True, check=True).stdout.splitlines():
    k, v = line.rsplit(' ', 1)
    out[k] = v
msg = bytes((i * 7 + 3) & 255 for i in range(2000))
bad = 0
def check(name, want):
    global bad
    got = out.get(name)
    if got != want:
        bad += 1
        print('WRONG', name, '\n  got ', got, '\n  want', want)

n_checked = 0
for k in list(out):
    parts = k.split()
    if parts[0] == 'sha512':
        check(k, hashlib.sha512(msg[:int(parts[1])]).hexdigest())
    elif parts[0] == 'hmac':
        n = int(parts[1])
        check(k, hmac.new(msg[5:5 + n % 200], msg[:n], hashlib.sha512).hexdigest())
    elif parts[0] == 'blake2b':
        check(k, hashlib.blake2b(msg[:int(parts[1])], digest_size=int(parts[2])).hexdigest())
    else:
        continue
    n_checked += 1
check('sha512pieces 2000', hashlib.sha512(msg).hexdigest())
# official test vectors
check('argon2id-rfc', '0d640df58d78766c08c037a34a8b53c9d01ef0452d75b65eb52520e96b01e659')       # RFC 9106 5.3
check('aes256-fips', '8ea2b7ca516745bfeafc49904b496089')                                         # FIPS 197 C.3
check('chacha20-rfc', '6e2e359a2568f98041ba0728dd0d6981e97e7aec1d4360c20a27afccfd9fae0b'         # RFC 8439 2.4.2
      'f91b65c5524733ab8f593dabcd62b3571639d624e65152ab8f530c359f0861d807ca0dbf500d6a61'
      '56a38e088a22b65e52bc514d16ccf806818ce91ab77937365af90bbf74a35be6b40b8eedf2785e42874d')

# OpenSSL: Argon2id with the diary's kind of settings, and AES-256-CTR with a carrying counter
openssl = subprocess.run(['sh', '-c', 'command -v $(brew --prefix openssl 2>/dev/null)/bin/openssl || command -v openssl'],
                         capture_output=True, text=True).stdout.strip()
def argon(pw, salt, mem, it, n):
    r = subprocess.run([openssl, 'kdf', '-keylen', str(n), '-kdfopt', 'pass:' + pw, '-kdfopt', 'salt:' + salt,
                        '-kdfopt', f'memcost:{mem}', '-kdfopt', f'iter:{it}', '-kdfopt', 'lanes:1', 'ARGON2ID'],
                       capture_output=True, text=True)
    return r.stdout.strip().replace(':', '').lower() if r.returncode == 0 else None
a = argon('password', 'somesalt', 65536, 2, 32)
if a: check('argon2id-64m', a); check('argon2id-small', argon('pw', 'saltsaltsaltsalt', 64, 2, 100))
else: print('(no OpenSSL with Argon2id: skipped those two)')
key = bytes(range(32)).hex()
iv = bytes(range(0xf0, 0x100)); iv = (iv[:15] + b'\xfe').hex()
r = subprocess.run([openssl, 'enc', '-aes-256-ctr', '-K', key, '-iv', iv, '-nosalt'], input=msg[:100], capture_output=True)
check('aes256-ctr', r.stdout.hex())

print(f'{n_checked} hash results checked against hashlib; Argon2id, AES-256, AES-CTR and ChaCha20 against '
      'RFC/FIPS vectors and OpenSSL' + (f': {bad} WRONG' if bad else ': all right'))
sys.exit(1 if bad else 0)
