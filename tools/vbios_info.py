#!/usr/bin/env python3
# What's inside an NVIDIA VBIOS (saved on TryonOS with `gpu rom`): its images, the BIT table,
# and FWSEC, the signed program that starts the GPU's own firmware (see TODO.md, GPU entry).
#   python3 tools/vbios_info.py hw/x1-gen5-gpu-vbios.rom
#
# The layout (Ampere): a chain of ROM images, each with a PCIR header and NVIDIA's NPDE one:
#   x86 legacy (0x00) | EFI (0x03, marked "last") | FWSEC (0xe0, signature "NV") | FWSEC 2 (0xe0)
# The BIT table in the first image lists what's where; its 'p' token points to the falcon
# ("PMU lookup") table, which lists the firmware programs. Its pointers assume the first image
# and the FWSEC ones are side by side, without the EFI image between: so we subtract the first
# image's length and the first FWSEC image's length (as Linux's nova-core driver does).
import struct, sys

d = open(sys.argv[1], 'rb').read()
u8 = lambda o: d[o]
u16 = lambda o: struct.unpack_from('<H', d, o)[0]
u32 = lambda o: struct.unpack_from('<I', d, o)[0]
KIND = {0x00: 'x86 legacy', 0x03: 'EFI', 0xe0: 'NVIDIA firmware'}

# ---- the images
images, at = [], 0
while at < len(d) - 2 and u16(at) in (0xaa55, 0x4e56, 0xbb77):     # "U\xaa", "VN", ...
    p = at + u16(at + 0x18)
    if d[p:p + 4] not in (b'PCIR', b'NPDS'): break               # NVIDIA's images say NPDS
    size, code = u16(p + 0x10) * 512, u8(p + 0x14)
    npde = p + ((u16(p + 0x0a) + 15) & ~15)
    if d[npde:npde + 4] == b'NPDE': size = u16(npde + 8) * 512
    print(f'image at {at:#08x}: {size:#07x} bytes, {KIND.get(code, hex(code))}, PCI {u16(p+4):04x}:{u16(p+6):04x}')
    images.append((at, size, code))
    if not size: break
    at += size

# ---- the BIT table
bit = d.find(b'\xff\xb8BIT\x00')
if bit < 0: sys.exit('no BIT table')
hs, ts, tc = u8(bit + 8), u8(bit + 9), u8(bit + 10)
tokens = {}
for i in range(tc):
    t = bit + hs + i * ts
    tokens[chr(u8(t))] = (u8(t + 1), u16(t + 2), u16(t + 4))
print(f'BIT table at {bit:#x}: tokens {"".join(sorted(tokens))}')

# ---- the falcon table: which firmware programs there are
fw = [i for i in images if i[2] == 0xe0]
if 'p' not in tokens or len(fw) < 2: sys.exit('no falcon data / FWSEC images')
bias = images[0][1] + fw[0][1]
table = fw[1][0] + u32(tokens['p'][2]) - bias
hs, es, n = u8(table + 1), u8(table + 2), u8(table + 3)
APPS = {0x05: 'SEC-LIC', 0x45: 'FWSEC debug', 0x85: 'FWSEC prod'}
print(f'falcon table at {table:#x}: {n} entries')
for i in range(n):
    e = table + hs + i * es
    app, target, ptr = u8(e), u8(e + 1), u32(e + 2)
    if not app: continue
    desc = fw[1][0] + ptr - bias
    print(f'  app {app:#04x} {APPS.get(app, ""):12} target {target:#04x} descriptor at {desc:#x}')
    if app != 0x85: continue

    # ---- FWSEC prod: its descriptor (v3), program, and the DMEM mapper llm.asm patches
    h = u32(desc)
    ver, hdr = (h >> 8) & 0xff, h >> 16
    if not (h & 1) or ver != 3: print(f'    descriptor version {ver}: not v3'); continue
    stored, pkc, iface, _, imem, _, _, dmem = struct.unpack_from('<8I', d, desc + 4)
    sigs = u8(desc + 39)
    image = desc + hdr
    print(f'    v3 descriptor: program {stored:#x} bytes (code {imem:#x}, data {dmem:#x}), {sigs} signatures,'
          f' engines {u16(desc + 36):#x}, {"complete" if image + stored <= len(d) else "CUT OFF"}')
    it = image + imem + iface
    ih, ie, ic = u8(it + 1), u8(it + 2), u8(it + 3)
    for j in range(ic):
        x = it + ih + j * ie
        iid, off = u32(x), u32(x + 4)
        line = f'    interface {iid} at data {off:#x}'
        if iid == 4:
            m = image + imem + off
            mver, msize, coff, csize = u16(m + 4), u16(m + 6), u32(m + 8), u32(m + 12)
            ok = d[m:m + 4] == b'DMAP' and mver == 3 and msize >= 64 and csize >= 48 and coff + 48 <= dmem
            line += f': DMEM mapper v{mver}, command buffer {csize} bytes: {"usable for FRTS" if ok else "NOT as expected"}'
        print(line)
