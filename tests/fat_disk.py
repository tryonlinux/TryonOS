"""A small FAT16 disk image made from a folder, and read back while QEMU uses it.

QEMU can show a folder as a disk by itself (fat:rw:), but then a file rewritten a little
longer keeps its old length on the host, and deleting one stops QEMU on an assertion.
"""
import shutil
import struct

START, SECTORS = 2048, 131072  # the partition: 64 MB
RESERVED, FAT, ROOT, PER_CLUSTER = 4, 128, 32, 4  # in sectors
CLUSTER = PER_CLUSTER * 512
DATA = (START + RESERVED + 2 * FAT + ROOT) * 512


def make(image, folder):
    clusters, used = {}, [0xfff8, 0xffff]

    def store(data):
        """Puts data in a run of new clusters; the first one's number, or 0 for none."""
        first = len(used)
        parts = [data[i:i + CLUSTER] for i in range(0, len(data), CLUSTER)]
        for i, part in enumerate(parts):
            clusters[first + i] = part
            used.append(first + i + 1 if i < len(parts) - 1 else 0xffff)
        return first if parts else 0

    def entry(short, attributes, first, size):
        # Dated 1 January 1980: firmware won't change the length of a file whose dates are blank.
        return struct.pack('<11sB2xHHH2xHHHI', short, attributes, 0, 33, 33, 0, 33, first, size)

    def listing(path, parent):
        """A folder's entries. Its own cluster is taken first, so what is inside can point back."""
        here = 0
        if parent is not None:
            here = len(used)
            used.append(0xffff)
        out = b'' if parent is None else entry(b'.          ', 16, here, 0) + entry(b'..         ', 16, parent, 0)
        for n, child in enumerate(sorted(path.iterdir())):
            short = b'%-8s%-3s' % (b'F%d' % n, child.suffix[1:4].upper().encode())
            check = 0
            for c in short:
                check = ((check & 1) << 7) + (check >> 1) + c & 255
            name = child.name.encode('utf-16le')
            if len(name) % 26:
                name += b'\0\0'
                name += b'\xff' * (-len(name) % 26)
            pieces = [name[i:i + 26] for i in range(0, len(name), 26)]
            for i in range(len(pieces), 0, -1):
                p = pieces[i - 1]
                out += struct.pack('<B10sBBB12sH4s', i | (64 if i == len(pieces) else 0), p[:10], 15, 0, check, p[10:22], 0, p[22:])
            if child.is_dir():
                out += entry(short, 16, listing(child, here), 0)
            else:
                data = child.read_bytes()
                out += entry(short, 32, store(data), len(data))
        if parent is None:
            return out
        assert len(out) <= CLUSTER, 'too many files in ' + str(path)
        clusters[here] = out
        return here

    root = listing(folder, None)
    table = struct.pack('<%dH' % len(used), *used)
    assert len(table) <= FAT * 512, 'the folder does not fit'
    with open(image, 'wb') as f:
        f.truncate((START + SECTORS) * 512)
        f.seek(446)
        f.write(struct.pack('<B3sB3sII', 0x80, b'\xfe\xff\xff', 0x0e, b'\xfe\xff\xff', START, SECTORS) + bytes(48) + b'\x55\xaa')
        f.seek(START * 512)
        f.write(struct.pack('<3s8sHBHBHHBHHHIIBBBI11s8s', b'\xeb\x3c\x90', b'TRYONOS ', 512, PER_CLUSTER, RESERVED, 2, ROOT * 16, 0,
                            0xf8, FAT, 63, 255, START, SECTORS, 0x80, 0, 0x29, 1, b'TRYONOS    ', b'FAT16   ').ljust(510, b'\0') + b'\x55\xaa')
        for copy in range(2):
            f.seek((START + RESERVED + copy * FAT) * 512)
            f.write(table)
        f.seek(DATA - ROOT * 512)
        f.write(root)
        for n, part in clusters.items():
            f.seek(DATA + (n - 2) * CLUSTER)
            f.write(part)


def extract(image, name, folder):
    """Makes folder hold exactly what the image's top folder of that name does."""
    with open(image, 'rb') as f:
        f.seek((START + RESERVED) * 512)
        table = struct.unpack('<%dH' % (FAT * 256), f.read(FAT * 512))

        def chain(n):
            out = []
            while 2 <= n < 0xfff8 and len(out) < len(table):
                f.seek(DATA + (n - 2) * CLUSTER)
                out.append(f.read(CLUSTER))
                n = table[n]
            return b''.join(out)

        def entries(data):
            long = b''
            for i in range(0, len(data) - 31, 32):
                e = data[i:i + 32]
                if not e[0]:
                    return
                if e[0] == 0xe5 or e[11] & 8 and e[11] != 15:
                    long = b''
                elif e[11] == 15:
                    long = e[1:11] + e[14:26] + e[28:32] + long
                else:
                    plain = e[:8].decode('latin1').rstrip().lower() + '.' + e[8:11].decode('latin1').rstrip().lower()
                    found = long.decode('utf-16le').split('\0')[0] or plain.rstrip('.')
                    long = b''
                    if e[0] != 0x2e:  # neither . nor ..
                        yield found, e[11] & 16, struct.unpack_from('<HI', e, 26)

        def into(data, where):
            where.mkdir(exist_ok=True)
            seen = set()
            for found, is_folder, (first, size) in entries(data):
                seen.add(found)
                if is_folder:
                    into(chain(first), where / found)
                else:
                    (where / found).write_bytes(chain(first)[:size])
            for old in list(where.iterdir()):
                if old.name not in seen:
                    shutil.rmtree(old) if old.is_dir() else old.unlink()

        f.seek(DATA - ROOT * 512)
        for found, is_folder, (first, _) in entries(f.read(ROOT * 512)):
            if is_folder and found.lower() == name:
                into(chain(first), folder)
