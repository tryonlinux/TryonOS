#!/usr/bin/env python3
"""Make a small Kiwix .zim from a big one: some articles and their pictures, for testing wiki.

    python3 -I tools/zim_extract.py BIG.zim SMALL.zim Jesus [Other_Article ...] [-links]
    python3 -I tools/zim_extract.py -web SMALL.zim Jesus [Other_Article ...]

-web fetches the articles and their pictures from en.wikipedia.org instead (on the Mac).

Each name is an article's path (the end of its Wikipedia address: "Jesus", "Ray_Charles").
The first one is the main page. -links also takes the articles they link to (text only,
none of their pictures). Writes ZIM 6.1 (everything in the C namespace), clusters packed
with zstd: the format wiki (src/wiki/zim.c) reads. Needs Python 3.14 (compression.zstd).
"""
import hashlib
import lzma
import os
import re
import struct
import sys
import urllib.parse
import uuid
from compression import zstd


class Zim:
    def __init__(self, path):
        self.f = open(path, "rb")
        h = self.at(0, 80)
        magic, self.major, self.minor = struct.unpack_from("<IHH", h, 0)
        if magic != 0x044D495A:
            sys.exit(f"{path}: not a ZIM file")
        (self.count, self.nclusters, self.url_ptr, _, self.cluster_ptr, mime_pos, self.main, _,
         self.checksum) = struct.unpack_from("<IIQQQQIIQ", h, 24)
        self.mimes, p = [], mime_pos
        data = self.at(p, 4096)
        while True:
            e = data.index(b"\0")
            if e == 0:
                break
            self.mimes.append(data[:e].decode())
            data = data[e + 1:]
        self.cache = {}

    def at(self, pos, n):
        self.f.seek(pos)
        return self.f.read(n)

    def entry(self, i):
        pos, = struct.unpack("<Q", self.at(self.url_ptr + 8 * i, 8))
        d = self.at(pos, 2048)
        mime, plen, ns = struct.unpack_from("<HBc", d, 0)
        if mime == 0xFFFF:
            red, = struct.unpack_from("<I", d, 8)
            rest = d[12 + plen:]
            e = dict(ns=ns.decode(), redirect=red)
        else:
            cl, blob = struct.unpack_from("<II", d, 8)
            rest = d[16 + plen:]
            e = dict(ns=ns.decode(), mime=self.mimes[mime], cluster=cl, blob=blob)
        url, title = rest.split(b"\0")[:2]
        e["url"], e["title"] = url.decode(), (title or url).decode()
        return e

    def find(self, ns, url):
        lo, hi = 0, self.count
        while lo < hi:
            m = (lo + hi) // 2
            e = self.entry(m)
            if (e["ns"], e["url"]) < (ns, url):
                lo = m + 1
            else:
                hi = m
        if lo < self.count:
            e = self.entry(lo)
            if (e["ns"], e["url"]) == (ns, url):
                return lo
        return None

    def resolve(self, i):
        for _ in range(16):
            e = self.entry(i)
            if "redirect" not in e:
                return i, e
            i = e["redirect"]
        return None, None

    def blob(self, e):
        c = e["cluster"]
        if c not in self.cache:
            if len(self.cache) > 8:
                self.cache.clear()
            a, = struct.unpack("<Q", self.at(self.cluster_ptr + 8 * c, 8))
            b = struct.unpack("<Q", self.at(self.cluster_ptr + 8 * c + 8, 8))[0] if c + 1 < self.nclusters else self.checksum
            raw = self.at(a, b - a)
            comp, ext = raw[0] & 15, raw[0] & 16
            body = raw[1:]
            if comp == 5:
                body = zstd.decompress(body)
            elif comp == 4:
                body = lzma.decompress(body)
            self.cache[c] = (body, 8 if ext else 4)
        body, w = self.cache[c]
        fmt = "<Q" if w == 8 else "<I"
        o1, = struct.unpack_from(fmt, body, w * e["blob"])
        o2, = struct.unpack_from(fmt, body, w * (e["blob"] + 1))
        return body[o1:o2]


def refs(html, base):
    """The C paths an article's pictures and links point to: (pictures, articles)"""
    def full(href):
        href = href.split("#")[0].split("?")[0]
        if not href or re.match(r"^[a-z]+:|^//", href):
            return None
        p = urllib.parse.urljoin("C/" + base, urllib.parse.unquote(href))
        return p[2:] if p.startswith("C/") else None
    def paths(pattern):
        out = []
        for m in re.findall(pattern, html):
            p = full(m.decode("utf-8", "replace").replace("&amp;", "&"))
            if p and p not in out:
                out.append(p)
        return out
    return paths(rb'<img[^>]*?\ssrc="([^"]*)"'), paths(rb'<a[^>]*?\shref="([^"]*)"')


def write(path, entries, main_url, meta):
    """entries: {url: (mime, bytes, title)}; written as ZIM 6.1 with zstd clusters"""
    items = [("C", u, m, d, t) for u, (m, d, t) in entries.items()]
    items += [("M", k, "text/plain", v.encode(), "") for k, v in meta.items()]
    items.append(("W", "mainPage", None, main_url, ""))           # a redirect
    items.sort(key=lambda x: (x[0], x[1]))
    # the articles in title order (X sorts after C, so adding it moves none of them)
    articles = sorted((i for i, it in enumerate(items) if it[0] == "C" and it[2] == "text/html"),
                      key=lambda i: items[i][4] or items[i][1])
    listing = struct.pack(f"<{len(articles)}I", *articles)
    items.append(("X", "listing/titleOrdered/v1", "application/octet-stream+zimlisting", listing, ""))
    index = {(ns, u): i for i, (ns, u, *_) in enumerate(items)}
    mimes = sorted({it[2] for it in items if it[2]})
    # clusters: pictures stored as they are (already packed), the rest zstd, ~1 MB each
    clusters, where = [], {}
    for packed in (False, True):
        cur, size = [], 0
        for i, (ns, u, m, d, t) in enumerate(items):
            if m is None or (m.startswith("image/") != packed):
                continue
            where[i] = (len(clusters), len(cur))
            cur.append(d)
            size += len(d)
            if size > 1 << 20:
                clusters.append((packed, cur))
                cur, size = [], 0
        if cur:
            clusters.append((packed, cur))
    cdata = []
    for packed, blobs in clusters:
        offs, o = [], 4 * (len(blobs) + 1)
        for b in blobs:
            offs.append(o)
            o += len(b)
        offs.append(o)
        body = struct.pack(f"<{len(offs)}I", *offs) + b"".join(blobs)
        cdata.append(bytes([1]) + body if packed else bytes([5]) + zstd.compress(body, level=19))
    dirents = []
    for i, (ns, u, m, d, t) in enumerate(items):
        name = u.encode() + b"\0" + (t.encode() if t and t != u else b"") + b"\0"
        if m is None:
            dirents.append(struct.pack("<HBcII", 0xFFFF, 0, ns.encode(), 0, index[("C", d)]) + name)
        else:
            c, b = where[i]
            dirents.append(struct.pack("<HBcIII", mimes.index(m), 0, ns.encode(), 0, c, b) + name)
    mime_list = b"".join(m.encode() + b"\0" for m in mimes) + b"\0"
    pos = 80 + len(mime_list)
    dirent_pos = []
    for d in dirents:
        dirent_pos.append(pos)
        pos += len(d)
    url_ptr = pos
    pos += 8 * len(items)
    title_ptr = pos
    pos += 4 * len(items)
    cluster_ptr = pos
    pos += 8 * len(cdata)
    cluster_pos = []
    for c in cdata:
        cluster_pos.append(pos)
        pos += len(c)
    checksum = pos
    titles = sorted(range(len(items)), key=lambda i: (items[i][0], items[i][4] or items[i][1]))
    head = struct.pack("<IHH16sIIQQQQIIQ", 0x044D495A, 6, 1, uuid.uuid4().bytes, len(items), len(cdata),
                       url_ptr, title_ptr, cluster_ptr, 80, index[("W", "mainPage")], 0xFFFFFFFF, checksum)
    out = (head + mime_list + b"".join(dirents) + struct.pack(f"<{len(items)}Q", *dirent_pos)
           + struct.pack(f"<{len(items)}I", *titles) + struct.pack(f"<{len(cdata)}Q", *cluster_pos)
           + b"".join(cdata))
    assert len(out) == checksum
    with open(path, "wb") as f:
        f.write(out + hashlib.md5(out).digest())


MIMES = {".jpg": "image/jpeg", ".jpeg": "image/jpeg", ".png": "image/png", ".gif": "image/gif", ".webp": "image/webp"}


def from_wikipedia(small, names):
    """-web: the articles straight from en.wikipedia.org (Parsoid HTML, as Kiwix uses) and
    their pictures (Wikimedia's thumbnails), on the Mac. TryonOS itself has no network."""
    import time
    import urllib.request
    ua = {"User-Agent": "TryonOS-wiki-test-builder/1.0 (offline reader test files)"}

    def get(url):
        for tries in range(4):
            try:
                with urllib.request.urlopen(urllib.request.Request(url, headers=ua), timeout=60) as r:
                    return r.read()
            except Exception as e:
                if tries == 3:
                    raise
                time.sleep(2 + 3 * tries)
    entries, firsts = {}, []
    for name in names:
        html = get("https://en.wikipedia.org/api/rest_v1/page/html/" + urllib.parse.quote(name, safe="")).decode()
        title = re.search(r"<title>(.*?)</title>", html)
        title = title.group(1) if title else name.replace("_", " ")
        html = re.sub(r'\s(srcset|data-src)="[^"]*"', "", html)

        def picture(m):
            tag = m.group(0)
            s = re.search(r'\ssrc="([^"]*)"', tag)
            w = re.search(r'\swidth="(\d+)"', tag)
            if not s or (w and int(w.group(1)) < 48):   # icons: wiki leaves them out anyway
                return tag
            url = s.group(1).replace("&amp;", "&").split("?")[0]
            url = "https:" + url if url.startswith("//") else url
            base = urllib.parse.unquote(url.split("/")[-1])
            ext = os.path.splitext(base)[1].lower()
            if ext not in MIMES or "wikimedia.org" not in url:
                return tag
            local = "_assets_/" + re.sub(r"[^A-Za-z0-9._()-]", "_", base)
            if local not in entries:
                try:
                    entries[local] = (MIMES[ext], get(url), "")
                    time.sleep(0.3)                     # gently: Wikimedia's servers are shared
                except Exception as e:
                    print(f"  picture failed: {base}: {e}")
                    return tag
            return tag.replace(s.group(0), f' src="./{urllib.parse.quote(local)}"')
        html = re.sub(r"<img[^>]*>", picture, html)
        entries[name] = ("text/html", html.encode(), title if title != name else "")
        firsts.append(name)
        print(f"{name}: {len(html) // 1024} KB of HTML, {sum(1 for k in entries if k.startswith('_assets_/'))} pictures so far")
    meta = {"Title": entries[firsts[0]][2] or firsts[0].replace("_", " "), "Language": "eng",
            "Description": "Wikipedia articles fetched for testing TryonOS's wiki (CC BY-SA 4.0)",
            "Creator": "Wikipedia", "Publisher": "TryonOS tools/zim_extract.py -web"}
    write(small, entries, firsts[0], meta)
    print(f"{small}: {len(firsts)} articles, {len(entries) - len(firsts)} pictures, {os.path.getsize(small) / 1e6:.1f} MB")


def main():
    if len(sys.argv) > 3 and sys.argv[1] == "-web":
        return from_wikipedia(sys.argv[2], sys.argv[3:])
    args = [a for a in sys.argv[1:] if a != "-links"]
    if len(args) < 3:
        sys.exit(__doc__)
    big, small, names = Zim(args[0]), args[1], args[2:]
    entries = {}

    def take(url, with_pics):
        i = big.find("C", url)
        if i is None:
            print(f"  not in {args[0]}: {url}")
            return None
        j, e = big.resolve(i)
        if e is None:
            return None
        if e["url"] != url:                     # a redirect: keep it as the article's own name
            url = e["url"]
        if url in entries:
            return url
        data = big.blob(e)
        entries[url] = (e["mime"], data, e["title"] if e["title"] != e["url"] else "")
        if with_pics and e["mime"] == "text/html":
            pics, _ = refs(data, url)
            for p in pics:
                k = big.find("C", p)
                if k is not None:
                    _, pe = big.resolve(k)
                    if pe and p not in entries:
                        entries[p] = (pe["mime"], big.blob(pe), "")
        return url

    firsts = [take(n, True) for n in names]
    if not firsts[0]:
        sys.exit("the first article isn't there")
    if "-links" in sys.argv:
        for u in [f for f in firsts if f]:
            for link in refs(entries[u][1], u)[1]:
                if link not in entries:
                    take(link, False)
    meta = {"Title": entries[firsts[0]][2] or firsts[0].replace("_", " "), "Language": "eng",
            "Description": "A few Wikipedia articles, for testing TryonOS's wiki",
            "Creator": "Wikipedia", "Publisher": "TryonOS tools/zim_extract.py"}
    write(small, entries, firsts[0], meta)
    n = sum(1 for m, *_ in entries.values() if m == "text/html")
    print(f"{small}: {n} articles, {len(entries) - n} other files, {os.path.getsize(small) / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
