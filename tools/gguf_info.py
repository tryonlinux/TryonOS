# Prints what is inside a GGUF model file: its settings and its tensors. Usage: gguf_info.py model.gguf
import struct, sys
f = open(sys.argv[1], 'rb')
def rd(fmt): return struct.unpack('<' + fmt, f.read(struct.calcsize('<' + fmt)))[0]
def rstr(): return f.read(rd('Q')).decode('utf-8', 'replace')
SCAL = {0:'B',1:'b',2:'H',3:'h',4:'I',5:'i',6:'f',7:'?',10:'Q',11:'q',12:'d'}
def val(t):
    if t in SCAL: return rd(SCAL[t])
    if t == 8: return rstr()
    if t == 9:
        et, n = rd('I'), rd('Q')
        items = [val(et) for _ in range(n)]
        return f'[{n} items] ' + repr(items[:8])[:150]
assert f.read(4) == b'GGUF'
ver, nt, nkv = rd('I'), rd('Q'), rd('Q')
print('version', ver, 'tensors', nt, 'settings', nkv)
for _ in range(nkv):
    k = rstr(); t = rd('I'); print(f'  {k} = {val(t)}')
types = {}
for i in range(nt):
    name = rstr(); nd = rd('I'); dims = [rd('Q') for _ in range(nd)]; t = rd('I'); off = rd('Q')
    types[t] = types.get(t, 0) + 1
    if i < 14 or 'blk' not in name: print(f'  {name} {dims} type={t} offset={off}')
print('tensor types', types, 'data starts after', f.tell())
