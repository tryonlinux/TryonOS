// exFAT, given as UEFI's file protocol (FILE): folders, reading, writing, seeking, making and
// deleting files and folders, renaming and moving. On a TryonOS stick it's the main file system
// (/bin, /home, /data...), with a small FAT32 partition in front to boot from, because exFAT holds
// files over 4 GB (a whole Wikipedia, a big model) and macOS, Windows and Linux all write it.
// lib.c includes this file; tests/exfat_test.c includes it on the Mac. It uses only memset,
// memcpy, malloc and free from whatever includes it, plus exfat_now() (the time, FAT-style), and
// reads and writes 512-byte sectors through the function it's given.
//
// exFAT in short (Microsoft's spec, public since 2019): a boot sector says where the FAT, the
// clusters and the root folder are. Which clusters are in use is a bitmap (a file in the root
// folder). The FAT is one 32-bit number a cluster: the next cluster of its file; a file in one
// piece can be marked "no FAT chain" instead, its clusters simply following one another. A folder
// is a file of 32-byte entries; one file is a set of them: 0x85 (attributes, dates, a checksum of
// the set), 0xc0 (first cluster, size, a hash of the name), then 0xc1s of 15 UTF-16 characters of
// its name each. Names are compared without case, through the volume's up-case table.

typedef int (*exfat_io_fn)(void *ctx, u64 lba, u32 count, void *buf, int write);   // 1 if it worked
static u32 exfat_now(void);                    // the includer's: the time as FAT dates have it

#define X_NOT_FOUND     0x800000000000000eULL
#define X_UNSUPPORTED   0x8000000000000003ULL
#define X_TOO_SMALL     0x8000000000000005ULL
#define X_DEVICE_ERROR  0x8000000000000007ULL
#define X_WRITE_PROTECT 0x8000000000000008ULL
#define X_VOLUME_FULL   0x800000000000000bULL
#define X_ACCESS_DENIED 0x800000000000000fULL
#define X_END           0xfffffff7u             // 0xfffffff8+: the end of a chain (0xfffffff7: bad)

// A chain of clusters: a file or a folder. size: its length in bytes (it has (size + cluster - 1)
// / cluster clusters); valid: how much of it has data (past that, reads give zeros).
typedef struct { u32 first; int contiguous; u64 size, valid; u32 at_cluster; u64 at_index; } CHAIN;

static struct {
    exfat_io_fn io;
    void *ctx;
    int writable, err;
    u64 fat, heap;                              // in 512-byte sectors, from the start of the disk
    u32 cshift, cbytes, clusters, root;         // cbytes = 1 << cshift
    u64 root_size;                              // the root folder's length (its chain's)
    CHAIN bitmap;                               // the allocation bitmap: one bit a cluster
    u32 up_first; u64 up_len;                   // the up-case table, read when first needed
    u16 *up;
    u64 free_bytes;
    int free_known;
    u32 next_free;
    CHAR16 label[12];
} XV;

// ---------------------------------------------------------------- sectors, the FAT, the bitmap
static u8 x_sec[512];
static u64 x_sec_at = ~0ull;
static u8 *x_sector(u64 lba) {
    if (lba != x_sec_at) {
        if (!XV.io(XV.ctx, lba, 1, x_sec, 0)) { x_sec_at = ~0ull; XV.err = 1; return 0; }
        x_sec_at = lba;
    }
    return x_sec;
}
static void x_sector_write(void) { if (!XV.io(XV.ctx, x_sec_at, 1, x_sec, 1)) XV.err = 1; }

static u8 x_fat_buf[4096];                      // 8 sectors of the FAT
static u64 x_fat_at = ~0ull;
static u32 *x_fat_slot(u32 c) {
    u64 s = XV.fat + (u64)c / 1024 * 8;
    if (s != x_fat_at) {
        if (!XV.io(XV.ctx, s, 8, x_fat_buf, 0)) { x_fat_at = ~0ull; XV.err = 1; return 0; }
        x_fat_at = s;
    }
    return (u32 *)x_fat_buf + c % 1024;
}
static u32 x_fat_get(u32 c) {
    if (c < 2 || c >= XV.clusters + 2) return 0xffffffffu;
    u32 *p = x_fat_slot(c);
    return p ? *p : 0xffffffffu;
}
static void x_fat_set(u32 c, u32 v) {
    u32 *p = x_fat_slot(c);
    if (!p) return;
    *p = v;
    u32 k = c % 1024 / 128;                     // write the sector it's in
    if (!XV.io(XV.ctx, x_fat_at + k, 1, x_fat_buf + k * 512, 1)) XV.err = 1;
}
static u64 x_lba(u32 c) { return XV.heap + ((u64)(c - 2) << (XV.cshift - 9)); }
static u64 x_count(CHAIN *ch) { return (ch->size + XV.cbytes - 1) >> XV.cshift; }

// The cluster holding byte pos, 0 if there's none.
static u32 x_cluster_at(CHAIN *ch, u64 pos) {
    u64 index = pos >> XV.cshift;
    if (!ch->first) return 0;
    if (ch->contiguous) return index < XV.clusters ? ch->first + (u32)index : 0;
    if (!ch->at_cluster || ch->at_index > index) { ch->at_cluster = ch->first; ch->at_index = 0; }
    while (ch->at_index < index) {
        u32 next = x_fat_get(ch->at_cluster);
        if (next < 2 || next >= X_END) return 0;
        ch->at_cluster = next;
        ch->at_index++;
    }
    return ch->at_cluster;
}

// n bytes at byte pos of a chain's clusters, read or written: whole sectors straight to or from
// buf, a run of side-by-side clusters at a time; part sectors through the sector cache.
static int x_io_at(CHAIN *ch, u64 pos, u64 n, u8 *buf, int write) {
    while (n) {
        u32 c = x_cluster_at(ch, pos);
        if (!c) return 0;
        u64 in = pos & (XV.cbytes - 1);
        u32 run = 1;                            // the clusters after it that follow on the disk
        while ((u64)run * XV.cbytes < in + n) {
            u32 next = ch->contiguous ? c + run : x_fat_get(c + run - 1);
            if (next != c + run || c + run >= XV.clusters + 2) break;
            run++;
        }
        u64 k = (u64)run * XV.cbytes - in;
        if (k > n) k = n;
        u64 lba = x_lba(c) + in / 512, off = in % 512, left = k;
        u8 *b = buf;
        while (left) {
            if (off == 0 && left >= 512) {      // whole sectors, up to 32 MB a time
                u64 count = left / 512;
                if (count > 0x10000) count = 0x10000;
                if (!XV.io(XV.ctx, lba, (u32)count, b, write)) { XV.err = 1; return 0; }
                if (x_sec_at >= lba && x_sec_at < lba + count) x_sec_at = ~0ull;
                lba += count; b += count * 512; left -= count * 512;
                continue;
            }
            u8 *s = x_sector(lba);
            if (!s) return 0;
            u64 m = 512 - off < left ? 512 - off : left;
            if (write) { memcpy(s + off, b, m); x_sector_write(); } else memcpy(b, s + off, m);
            b += m; left -= m; off = 0; lba++;
        }
        if (!ch->contiguous) { ch->at_cluster = c + run - 1; ch->at_index = (pos >> XV.cshift) + run - 1; }
        buf += k; pos += k; n -= k;
    }
    return !XV.err;
}
// Reading a file: zeros past its valid data.
static int x_read_at(CHAIN *ch, u64 pos, u64 n, u8 *buf) {
    if (pos >= ch->valid) { memset(buf, 0, n); return 1; }
    if (pos + n > ch->valid) { u64 k = ch->valid - pos; memset(buf + k, 0, n - k); n = k; }
    return x_io_at(ch, pos, n, buf, 0);
}

static u8 x_bm_buf[512];                        // one sector of the bitmap
static u64 x_bm_at = ~0ull;
static u8 *x_bm_byte(u32 c) {
    u64 byte = (c - 2) / 8, at = byte / 512 * 512;
    if (at != x_bm_at) {
        u64 n = XV.bitmap.size - at < 512 ? XV.bitmap.size - at : 512;
        if (!x_io_at(&XV.bitmap, at, n, x_bm_buf, 0)) { x_bm_at = ~0ull; return 0; }
        x_bm_at = at;
    }
    return x_bm_buf + byte % 512;
}
static int x_used(u32 c) { u8 *b = x_bm_byte(c); return !b || (*b >> ((c - 2) % 8) & 1); }
static void x_mark(u32 c, int used) {
    u8 *b = x_bm_byte(c);
    if (!b) return;
    u8 bit = (u8)(1 << ((c - 2) % 8));
    if (!!(*b & bit) == used) return;
    *b = used ? *b | bit : *b & ~bit;
    if (XV.free_known) XV.free_bytes += used ? -(u64)XV.cbytes : XV.cbytes;
    u64 n = XV.bitmap.size - x_bm_at < 512 ? XV.bitmap.size - x_bm_at : 512;
    x_io_at(&XV.bitmap, x_bm_at, n, x_bm_buf, 1);
}
static u32 x_find_free(void) {
    for (u32 i = 0; i < XV.clusters; i++) {
        u32 c = 2 + (XV.next_free - 2 + i) % XV.clusters;
        u8 *b = x_bm_byte(c);
        if (!b) return 0;
        if (*b == 0xff && (c - 2) % 8 == 0 && i + 8 <= XV.clusters) { i += 7; continue; }
        if (!(*b >> ((c - 2) % 8) & 1)) return c;
    }
    return 0;
}

static void x_zero(u32 c) {
    static u8 *zeros;
    if (!zeros && !(zeros = malloc(65536))) { XV.err = 1; return; }
    memset(zeros, 0, 65536);
    u32 step = XV.cbytes < 65536 ? XV.cbytes : 65536;
    for (u32 at = 0; at < XV.cbytes; at += step)
        if (!XV.io(XV.ctx, x_lba(c) + at / 512, step / 512, zeros, 1)) XV.err = 1;
    if (x_sec_at >= x_lba(c) && x_sec_at < x_lba(c) + (XV.cbytes >> 9)) x_sec_at = ~0ull;
}

// The chain's last cluster when it has n.
static u32 x_last(CHAIN *ch, u64 n) {
    if (!n || !ch->first) return 0;
    if (ch->contiguous) return ch->first + (u32)(n - 1);
    return x_cluster_at(ch, (n - 1) << XV.cshift);
}
// Frees its clusters from number keep on (it has have).
static void x_shrink(CHAIN *ch, u64 have, u64 keep) {
    if (keep >= have || !ch->first) return;
    if (ch->contiguous) for (u64 i = keep; i < have; i++) x_mark(ch->first + (u32)i, 0);
    else {
        u32 c = keep ? x_last(ch, keep) : 0, next = keep ? x_fat_get(c) : ch->first;
        if (keep) x_fat_set(c, 0xffffffffu);
        for (u64 i = keep; i < have && next >= 2 && next < X_END; i++) {
            u32 after = x_fat_get(next);
            x_fat_set(next, 0);
            x_mark(next, 0);
            next = after;
        }
    }
    if (!keep) { ch->first = 0; ch->contiguous = 0; }
    ch->at_cluster = 0;
}
// Gives it clusters up to want (it has have): the ones right after its end if they're free,
// so a file written straight through stays in one piece; zeroed for folders.
static int x_grow(CHAIN *ch, u64 have, u64 want, int zero) {
    u32 last = x_last(ch, have);
    if (!have) { ch->first = 0; ch->contiguous = 1; }
    for (u64 i = have; i < want; i++) {
        u32 c = last && last + 1 < XV.clusters + 2 && !x_used(last + 1) ? last + 1 : x_find_free();
        if (!c || XV.err) { x_shrink(ch, i, have); return 0; }
        x_mark(c, 1);
        if (ch->contiguous && last && c != last + 1) {      // not side by side: a FAT chain from here
            for (u32 k = ch->first; k < last; k++) x_fat_set(k, k + 1);
            x_fat_set(last, 0xffffffffu);
            ch->contiguous = 0;
        }
        if (!ch->contiguous) { x_fat_set(c, 0xffffffffu); if (last) x_fat_set(last, c); }
        if (!last) ch->first = c;
        last = c;
        XV.next_free = c + 1 < XV.clusters + 2 ? c + 1 : 2;
        if (zero) x_zero(c);
    }
    ch->at_cluster = 0;
    return !XV.err;
}

// ---------------------------------------------------------------- names
static u16 x_upc(CHAR16 c) {
    if (!XV.up && XV.up_first && (XV.up = malloc(65536 * 2))) {   // the up-case table, unpacked
        for (u32 i = 0; i < 65536; i++) XV.up[i] = (u16)i;
        u64 n = XV.up_len < 65536 * 4 ? XV.up_len : 65536 * 4;
        u16 *t = malloc(n + 2);
        CHAIN ch = { XV.up_first, 0, n, n, 0, 0 };
        if (t && x_read_at(&ch, 0, n, (u8 *)t)) {
            u32 at = 0;
            for (u64 i = 0; i < n / 2 && at < 65536; i++) {
                if (t[i] == 0xffff && i + 1 < n / 2) at += t[++i];   // a run that maps to itself
                else XV.up[at++] = t[i];
            }
        }
        free(t);
    }
    if (XV.up) return XV.up[c];
    return c >= 'a' && c <= 'z' ? (u16)(c - 32) : c;
}
static int x_same(const CHAR16 *a, const CHAR16 *b, int blen) {
    int i = 0;
    for (; i < blen && a[i]; i++) if (x_upc(a[i]) != x_upc(b[i])) return 0;
    return i == blen && !a[i];
}
static u16 x_hash(const CHAR16 *n, int len) {
    u16 h = 0;
    for (int i = 0; i < len; i++) {
        u16 c = x_upc(n[i]);
        h = (u16)(((h & 1) ? 0x8000 : 0) + (h >> 1) + (c & 0xff));
        h = (u16)(((h & 1) ? 0x8000 : 0) + (h >> 1) + (c >> 8));
    }
    return h;
}
static u16 x_sum(const u8 *e, int n) {          // an entry set's checksum (not its own 2 bytes)
    u16 s = 0;
    for (int i = 0; i < n; i++) if (i != 2 && i != 3) s = (u16)(((s & 1) ? 0x8000 : 0) + (s >> 1) + e[i]);
    return s;
}
// What macOS leaves on disks it writes to: ._ files beside each copy, and its own folders
static int x_hidden(const CHAR16 *n) {
    static const char *mac[] = { ".Spotlight-V100", ".fseventsd", ".Trashes", ".TemporaryItems", 0 };
    if (n[0] == '.' && n[1] == '_') return 1;
    for (int i = 0; mac[i]; i++) {
        int k = 0;
        while (mac[i][k] && n[k] == (CHAR16)mac[i][k]) k++;
        if (!mac[i][k] && !n[k]) return 1;
    }
    return 0;
}

// ---------------------------------------------------------------- folders
// One file's entry set, as found in a folder, and where it is.
typedef struct {
    u16 attr;
    u32 created, modified, accessed;            // FAT-style date and time
    CHAIN ch;
    CHAR16 name[256];
    int len;
    CHAIN dir;                                  // the folder it's in,
    u64 at;                                     // and where: its 0x85 entry,
    int count;                                  // the entries in its set
} XENTRY;

// The entry set at or after byte *off of a folder; 0 at the end (or on a damaged folder).
static int x_next(CHAIN *dir, u64 *off, XENTRY *d) {
    u8 e[32];
    for (;;) {
        if (*off + 32 > dir->size) return 0;
        if (!x_read_at(dir, *off, 32, e)) return 0;
        if (e[0] == 0) return 0;                // nothing past here
        u64 start = *off;
        *off += 32;
        if (e[0] != 0x85) continue;             // not a file (the bitmap, the label...), or deleted
        int more = e[1];
        if (more < 2 || more > 18) continue;
        memset(d, 0, sizeof *d);
        d->attr = *(u16 *)(e + 4);
        d->created = *(u32 *)(e + 8); d->modified = *(u32 *)(e + 12); d->accessed = *(u32 *)(e + 16);
        int len = 0, got = 0, namelen = 0;
        u64 at = *off;
        for (int i = 0; i < more; i++, at += 32) {
            if (!x_read_at(dir, at, 32, e)) return 0;
            if (e[0] == 0xc0) {                 // the stream: where and how big
                d->ch.contiguous = (e[1] & 2) != 0;
                namelen = e[3];
                d->ch.valid = *(u64 *)(e + 8);
                d->ch.first = *(u32 *)(e + 20);
                d->ch.size = *(u64 *)(e + 24);
                if (d->ch.valid > d->ch.size) d->ch.valid = d->ch.size;
                got = 1;
            } else if (e[0] == 0xc1) {          // a piece of the name
                for (int k = 0; k < 15 && len < 255; k++) d->name[len++] = *(u16 *)(e + 2 + k * 2);
            } else if (!(e[0] & 0x80)) break;   // the set ends early: damaged, skip it
        }
        if (!got) continue;
        if (namelen < len) len = namelen;
        d->name[len] = 0;
        d->len = len;
        *off = at;
        d->dir = *dir;
        d->dir.at_cluster = 0;
        d->at = start;
        d->count = more + 1;
        if (d->attr & 0x10) d->ch.valid = d->ch.size;
        return 1;
    }
}

// Writes an entry set back: its attributes, dates, clusters and size as they are now.
static void x_save(XENTRY *d) {
    u8 e[19 * 32];
    if (!d->count || !x_io_at(&d->dir, d->at, (u64)d->count * 32, e, 0)) return;
    *(u16 *)(e + 4) = d->attr;
    *(u32 *)(e + 12) = d->modified; *(u32 *)(e + 16) = d->accessed;
    e[21] = 0;                                  // (the 10 ms part of the modified time)
    u8 *s = e + 32;
    s[1] = (u8)(1 | (d->ch.contiguous && d->ch.first ? 2 : 0));
    *(u64 *)(s + 8) = d->ch.valid;
    *(u32 *)(s + 20) = d->ch.first;
    *(u64 *)(s + 24) = d->ch.size;
    *(u16 *)(e + 2) = x_sum(e, d->count * 32);
    x_io_at(&d->dir, d->at, (u64)d->count * 32, e, 1);
}
static void x_unlist(XENTRY *d) {              // marks its entries unused
    u8 e[19 * 32];
    if (!d->count || !x_io_at(&d->dir, d->at, (u64)d->count * 32, e, 0)) return;
    for (int i = 0; i < d->count; i++) e[i * 32] &= 0x7f;
    x_io_at(&d->dir, d->at, (u64)d->count * 32, e, 1);
}

// ---------------------------------------------------------------- open files
typedef struct {
    FILE f;                                     // first: it's what programs hold
    int is_dir, top, changed;
    CHAIN ch;                                   // its clusters (e.ch as it was opened)
    u64 pos;
    XENTRY e;                                   // its entry set (none for the top)
} XOPEN;

static FILE x_proto;
static XOPEN *x_new(void) {
    XOPEN *o = malloc(sizeof(XOPEN));
    if (!o) return 0;
    memset(o, 0, sizeof *o);
    o->f = x_proto;
    return o;
}
static XOPEN *x_root(void) {
    XOPEN *o = x_new();
    if (!o) return 0;
    o->is_dir = o->top = 1;
    o->ch = (CHAIN){ XV.root, 0, XV.root_size, XV.root_size, 0, 0 };   // always a FAT chain
    o->e.attr = 0x10;
    o->e.ch = o->ch;
    return o;
}
static XOPEN *x_from(XENTRY *d) {
    XOPEN *o = x_new();
    if (!o) return 0;
    o->e = *d;
    o->ch = d->ch;
    o->ch.at_cluster = 0;
    o->is_dir = (d->attr & 0x10) != 0;
    return o;
}
static void x_done(XOPEN *o) {                  // saves its entry if it changed
    if (!o->changed || !XV.writable) return;
    if (o->top) { XV.root_size = o->ch.size; o->changed = 0; return; }
    o->e.ch = o->ch;
    o->e.modified = o->e.accessed = exfat_now();
    if (!o->is_dir) o->e.attr |= 0x20;          // "archive": changed since the last backup
    x_save(&o->e);
    o->changed = 0;
}

// Adds an entry set for a new file or folder to folder dir; fills d. 0 if there's no room.
static int x_add(XOPEN *dir, const CHAR16 *name, int len, u16 attr, CHAIN *ch, u32 created, XENTRY *d) {
    if (len < 1 || len > 255) return 0;
    int need = 2 + (len + 14) / 15, run = 0;
    u64 off = 0, start = 0;
    u8 e[32];
    for (;;) {                                  // room: need unused entries in a row
        if (off + 32 > dir->ch.size) {          // the folder is full: give it another cluster
            u64 have = x_count(&dir->ch);
            if (!x_grow(&dir->ch, have, have + 1, 1)) return 0;
            dir->ch.size = dir->ch.valid = (have + 1) << XV.cshift;
            dir->changed = 1;
            x_done(dir);
            continue;
        }
        if (!x_read_at(&dir->ch, off, 32, e)) return 0;
        if (e[0] < 0x80) { if (!run++) start = off; if (run == need) break; }
        else run = 0;
        off += 32;
    }
    u8 set[19 * 32];
    memset(set, 0, sizeof set);
    u8 *f = set, *s = set + 32;
    u32 now = exfat_now();
    f[0] = 0x85; f[1] = (u8)(need - 1);
    *(u16 *)(f + 4) = attr;
    *(u32 *)(f + 8) = created ? created : now; *(u32 *)(f + 12) = now; *(u32 *)(f + 16) = now;
    s[0] = 0xc0; s[1] = (u8)(1 | (ch->contiguous && ch->first ? 2 : 0)); s[3] = (u8)len;
    *(u16 *)(s + 4) = x_hash(name, len);
    *(u64 *)(s + 8) = ch->valid; *(u32 *)(s + 20) = ch->first; *(u64 *)(s + 24) = ch->size;
    for (int i = 0; i < len; i++) {
        u8 *n = set + (2 + i / 15) * 32;
        n[0] = 0xc1;
        *(u16 *)(n + 2 + i % 15 * 2) = name[i];
    }
    *(u16 *)(f + 2) = x_sum(set, need * 32);
    if (!x_io_at(&dir->ch, start, (u64)need * 32, set, 1)) return 0;
    memset(d, 0, sizeof *d);
    d->attr = attr; d->created = *(u32 *)(f + 8); d->modified = d->accessed = now;
    d->ch = *ch;
    for (int i = 0; i < len; i++) d->name[i] = name[i];
    d->len = len;
    d->dir = dir->ch; d->dir.at_cluster = 0;
    d->at = start; d->count = need;
    return 1;
}

// Walks a path from the top (or from base) to the folder its last name is in: that folder,
// opened, and where the last name starts and how long it is. 0 if a folder on the way is missing.
static XOPEN *x_walk(XOPEN *base, const CHAR16 *path, const CHAR16 **last, int *last_len) {
    XOPEN *now = path[0] == '\\' || !base || !base->is_dir ? x_root() : base->top ? x_root() : x_from(&base->e);
    if (!now) return 0;
    if (base && base->is_dir && !base->top && path[0] != '\\') now->ch = base->ch;
    const CHAR16 *p = path;
    *last = 0; *last_len = 0;
    for (;;) {
        while (*p == '\\') p++;
        if (!*p) return now;
        const CHAR16 *name = p;
        int len = 0;
        while (p[len] && p[len] != '\\') len++;
        p += len;
        const CHAR16 *q = p;
        while (*q == '\\') q++;
        if (len == 1 && name[0] == '.') continue;
        if (len == 2 && name[0] == '.' && name[1] == '.') {   // up: only from the top (lib gives full paths)
            if (!now->top) { free(now); return 0; }
            continue;
        }
        if (!*q) { *last = name; *last_len = len; return now; }
        u64 off = 0;
        XENTRY d;
        int found = 0;
        while (x_next(&now->ch, &off, &d)) if (x_same(d.name, name, len)) { found = 1; break; }
        free(now);
        if (!found || !(d.attr & 0x10)) return 0;
        if (!(now = x_from(&d))) return 0;
    }
}

static EFI_STATUS x_open(FILE *self, FILE **out, CHAR16 *path, u64 mode, u64 attr) {
    if ((mode & MODE_WRITE) && !XV.writable) return X_WRITE_PROTECT;
    const CHAR16 *name;
    int len;
    XOPEN *dir = x_walk((XOPEN *)self, path, &name, &len);
    if (!dir) return X_NOT_FOUND;
    if (!name) { *out = &dir->f; return 0; }    // the path named a folder on the way: the top
    u64 off = 0;
    XENTRY d;
    while (x_next(&dir->ch, &off, &d))
        if (x_same(d.name, name, len)) {
            free(dir);
            XOPEN *o = x_from(&d);
            if (!o) return X_DEVICE_ERROR;
            *out = &o->f;
            return 0;
        }
    if (!(mode & MODE_CREATE)) { free(dir); return X_NOT_FOUND; }
    CHAIN ch = { 0, 0, 0, 0, 0, 0 };            // make it
    if (attr & ATTR_DIR) {
        if (!x_grow(&ch, 0, 1, 1)) { free(dir); return X_VOLUME_FULL; }
        ch.size = ch.valid = XV.cbytes;
    }
    int ok = x_add(dir, name, len, attr & ATTR_DIR ? 0x10 : 0x20, &ch, 0, &d);
    free(dir);
    if (!ok) { x_shrink(&ch, x_count(&ch), 0); return XV.err ? X_DEVICE_ERROR : X_VOLUME_FULL; }
    XOPEN *o = x_from(&d);
    if (!o) return X_DEVICE_ERROR;
    *out = &o->f;
    return 0;
}

static EFI_STATUS x_close(FILE *self) { x_done((XOPEN *)self); free(self); return XV.err ? X_DEVICE_ERROR : 0; }
static EFI_STATUS x_flush(FILE *self) { x_done((XOPEN *)self); return XV.err ? X_DEVICE_ERROR : 0; }

static EFI_STATUS x_delete(FILE *self) {
    XOPEN *o = (XOPEN *)self;
    if (o->top || !XV.writable) { free(o); return 2; }   // a "warning": it wasn't deleted
    if (o->is_dir) {                            // only empty folders
        u64 off = 0;
        XENTRY d;
        if (x_next(&o->ch, &off, &d)) { free(o); return 2; }
    }
    x_unlist(&o->e);
    x_shrink(&o->ch, x_count(&o->ch), 0);
    free(o);
    return XV.err ? X_DEVICE_ERROR : 0;
}

static void x_time(u32 t, EFI_TIME *o) {
    memset(o, 0, sizeof *o);
    if (!t) return;
    o->Year = (u16)(1980 + (t >> 25)); o->Month = (u8)(t >> 21 & 15); o->Day = (u8)(t >> 16 & 31);
    o->Hour = (u8)(t >> 11 & 31); o->Minute = (u8)(t >> 5 & 63); o->Second = (u8)((t & 31) * 2);
    o->TimeZone = 0x7ff;
}
static UINTN x_info_size(const CHAR16 *name) { UINTN n = 0; while (name[n]) n++; return 80 + (n + 1) * 2; }
static void x_fill(FILE_INFO *i, XENTRY *d, CHAIN *ch, int is_dir) {
    i->Size = x_info_size(d->name);
    i->FileSize = is_dir ? 0 : ch->size;
    i->PhysicalSize = x_count(ch) << XV.cshift;
    EFI_TIME *t = (EFI_TIME *)i->Times;
    x_time(d->created, &t[0]); x_time(d->accessed, &t[1]); x_time(d->modified, &t[2]);
    i->Attribute = d->attr & 0x37;
    if (!XV.writable) i->Attribute |= 0x01;
    if (is_dir) i->Attribute |= 0x10;
    int k = 0;
    for (; d->name[k]; k++) i->Name[k] = d->name[k];
    i->Name[k] = 0;
}

static EFI_STATUS x_read(FILE *self, UINTN *n, void *buf) {
    XOPEN *o = (XOPEN *)self;
    if (o->is_dir) {                            // a folder: the next entry's FILE_INFO
        if (o->top) o->ch.size = o->ch.valid = XV.root_size;   // (it may have grown since)
        u64 off = o->pos;
        XENTRY d;
        do if (!x_next(&o->ch, &off, &d)) { o->pos = off; *n = 0; return 0; }
        while (x_hidden(d.name));
        UINTN need = x_info_size(d.name);
        if (*n < need) { *n = need; return X_TOO_SMALL; }
        o->pos = off;
        x_fill(buf, &d, &d.ch, (d.attr & 0x10) != 0);
        *n = need;
        return 0;
    }
    if (o->pos >= o->ch.size) { *n = 0; return 0; }
    u64 want = *n < o->ch.size - o->pos ? *n : o->ch.size - o->pos;
    if (!x_read_at(&o->ch, o->pos, want, buf)) { *n = 0; return X_DEVICE_ERROR; }
    o->pos += want;
    *n = want;
    return 0;
}

static u8 x_zeros[4096];
static EFI_STATUS x_write(FILE *self, UINTN *n, void *buf) {
    XOPEN *o = (XOPEN *)self;
    if (!XV.writable) { *n = 0; return X_WRITE_PROTECT; }
    if (o->is_dir) { *n = 0; return X_UNSUPPORTED; }
    u64 end = o->pos + *n, have = x_count(&o->ch), want = (end + XV.cbytes - 1) >> XV.cshift;
    if (want > have && !x_grow(&o->ch, have, want, 0)) { *n = 0; return XV.err ? X_DEVICE_ERROR : X_VOLUME_FULL; }
    if (end > o->ch.size) o->ch.size = end;
    o->changed = 1;
    while (o->ch.valid < o->pos) {              // a gap past the data so far: zeros in it
        u64 k = o->pos - o->ch.valid < sizeof x_zeros ? o->pos - o->ch.valid : sizeof x_zeros;
        if (!x_io_at(&o->ch, o->ch.valid, k, x_zeros, 1)) { *n = 0; return X_DEVICE_ERROR; }
        o->ch.valid += k;
    }
    if (!x_io_at(&o->ch, o->pos, *n, buf, 1)) { *n = 0; return X_DEVICE_ERROR; }
    o->pos = end;
    if (end > o->ch.valid) o->ch.valid = end;
    return 0;
}

static EFI_STATUS x_get_pos(FILE *self, u64 *pos) { *pos = ((XOPEN *)self)->pos; return 0; }
static EFI_STATUS x_set_pos(FILE *self, u64 pos) {
    XOPEN *o = (XOPEN *)self;
    if (o->is_dir) { if (pos) return X_UNSUPPORTED; o->pos = 0; return 0; }
    o->pos = pos == ~0ull ? o->ch.size : pos;
    return 0;
}

static void x_count_free(void) {
    if (XV.free_known) return;
    XV.free_bytes = 0;
    u8 b[512];
    u64 used = 0, len = (XV.clusters + 7) / 8;
    for (u64 at = 0; at < len; at += 512) {
        u64 k = len - at < 512 ? len - at : 512;
        if (!x_io_at(&XV.bitmap, at, k, b, 0)) return;
        if (at + k == len && XV.clusters % 8) b[k - 1] &= (u8)((1 << XV.clusters % 8) - 1);
        for (u64 i = 0; i < k; i++) for (u8 v = b[i]; v; v &= v - 1) used++;
    }
    XV.free_bytes = ((u64)XV.clusters - used) << XV.cshift;
    XV.free_known = 1;
}

static EFI_GUID X_FILE_INFO = { 0x09576e92, 0x6d3f, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } };
static EFI_GUID X_FS_INFO   = { 0x09576e93, 0x6d3f, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } };
static int x_guid(EFI_GUID *a, EFI_GUID *b) { const u8 *x = (u8 *)a, *y = (u8 *)b; for (int i = 0; i < 16; i++) if (x[i] != y[i]) return 0; return 1; }

static EFI_STATUS x_get_info(FILE *self, EFI_GUID *type, UINTN *n, void *buf) {
    XOPEN *o = (XOPEN *)self;
    if (x_guid(type, &X_FILE_INFO)) {
        UINTN need = x_info_size(o->e.name);
        if (*n < need) { *n = need; return X_TOO_SMALL; }
        x_fill(buf, &o->e, &o->ch, o->is_dir);
        *n = need;
        return 0;
    }
    if (x_guid(type, &X_FS_INFO)) {
        UINTN need = 36 + 24;
        if (*n < need) { *n = need; return X_TOO_SMALL; }
        x_count_free();
        FILE_SYSTEM_INFO *i = buf;
        i->Size = need; i->ReadOnly = (u8)!XV.writable;
        i->VolumeSize = (u64)XV.clusters << XV.cshift;
        i->FreeSpace = XV.free_bytes;
        i->BlockSize = XV.cbytes;
        for (int k = 0; k < 12; k++) i->Label[k] = XV.label[k];
        *n = need;
        return 0;
    }
    return X_UNSUPPORTED;
}

// SetInfo: a new size (cut short or made longer: zeros) and/or a new name ("\folder\name" moves it).
static EFI_STATUS x_set_info(FILE *self, EFI_GUID *type, UINTN n, void *buf) {
    XOPEN *o = (XOPEN *)self;
    (void)n;
    if (!x_guid(type, &X_FILE_INFO)) return X_UNSUPPORTED;
    if (!XV.writable) return X_WRITE_PROTECT;
    FILE_INFO *i = buf;
    if (!o->is_dir && i->FileSize != o->ch.size) {
        u64 have = x_count(&o->ch), want = (i->FileSize + XV.cbytes - 1) >> XV.cshift;
        if (want < have) x_shrink(&o->ch, have, want);
        else if (want > have && !x_grow(&o->ch, have, want, 0)) return X_VOLUME_FULL;
        o->ch.size = i->FileSize;
        if (o->ch.valid > o->ch.size) o->ch.valid = o->ch.size;
        if (o->pos > o->ch.size) o->pos = o->ch.size;
        o->changed = 1;
    }
    const CHAR16 *to = i->Name;
    int same = 1;
    for (int k = 0; ; k++) { if (to[k] != o->e.name[k]) { same = 0; break; } if (!to[k]) break; }
    if (!same && to[0]) {
        if (o->top) return X_ACCESS_DENIED;
        int slash = 0;
        for (int k = 0; to[k]; k++) if (to[k] == '\\') slash = 1;
        const CHAR16 *name;
        int len;
        XOPEN *dir;
        if (slash) dir = x_walk(0, to, &name, &len);    // a path from the top (what lib.c gives)
        else {                                  // a bare name: the same folder. Its own entry
            if (o->e.dir.first != XV.root) return X_UNSUPPORTED;   // isn't kept, except the top's
            dir = x_root(); name = to;
            for (len = 0; to[len]; len++) ;
        }
        if (!dir || !name) { free(dir); return X_NOT_FOUND; }
        u64 off = 0;
        XENTRY d;
        while (x_next(&dir->ch, &off, &d))
            if (x_same(d.name, name, len) && !(d.dir.first == o->e.dir.first && d.at == o->e.at)) { free(dir); return X_ACCESS_DENIED; }
        x_done(o);
        o->e.ch = o->ch;
        XENTRY old = o->e;
        int ok = x_add(dir, name, len, o->e.attr, &o->ch, o->e.created, &d);   // the new set first,
        free(dir);
        if (!ok) return X_VOLUME_FULL;
        x_unlist(&old);                         // then the old one goes (they never overlap)
        o->e = d;
    }
    x_done(o);
    return XV.err ? X_DEVICE_ERROR : 0;
}

// Is there an exFAT file system at sector start? If so, its root folder; else 0.
static FILE *exfat_mount(exfat_io_fn io, void *ctx, u64 start, int writable) {
    static u8 b[512];
    memset(&XV, 0, sizeof XV);
    XV.io = io; XV.ctx = ctx; XV.writable = writable;
    x_sec_at = x_fat_at = x_bm_at = ~0ull;
    if (!io(ctx, start, 1, b, 0) || b[510] != 0x55 || b[511] != 0xaa) return 0;
    for (int i = 0; i < 8; i++) if (b[3 + i] != (u8)"EXFAT   "[i]) return 0;
    int bshift = b[108], cshift = b[108] + b[109];
    if (bshift < 9 || bshift > 12 || cshift > 25 || b[110] != 1) {   // (two FATs: only for TexFAT)
        if (b[110] != 1) XV.writable = 0;
        if (bshift < 9 || bshift > 12 || cshift > 25) return 0;
    }
    XV.fat = start + ((u64)*(u32 *)(b + 80) << (bshift - 9));
    XV.heap = start + ((u64)*(u32 *)(b + 88) << (bshift - 9));
    XV.clusters = *(u32 *)(b + 92);
    XV.root = *(u32 *)(b + 96);
    XV.cshift = (u32)cshift;
    XV.cbytes = 1u << cshift;
    XV.next_free = 2;
    u64 n = 0;                                  // the root folder's length: its chain's
    for (u32 c = XV.root; c >= 2 && c < X_END && n <= XV.clusters; c = x_fat_get(c)) n++;
    XV.root_size = n << cshift;
    x_proto = (FILE){ 0x10000, x_open, x_close, x_delete, x_read, x_write, (void *)x_get_pos, (void *)x_set_pos, x_get_info, x_set_info, x_flush };
    XOPEN *root = x_root();
    if (!root) return 0;
    u8 e[32];                                   // the label, the bitmap, the up-case table
    for (u64 off = 0; off + 32 <= XV.root_size; off += 32) {
        if (!x_read_at(&root->ch, off, 32, e) || e[0] == 0) break;
        if (e[0] == 0x83) for (int k = 0; k < e[1] && k < 11; k++) XV.label[k] = *(u16 *)(e + 2 + k * 2);
        if (e[0] == 0x81 && !XV.bitmap.first) {
            u64 len = *(u64 *)(e + 24);
            XV.bitmap = (CHAIN){ *(u32 *)(e + 20), 0, len, len, 0, 0 };
        }
        if (e[0] == 0x82) { XV.up_first = *(u32 *)(e + 20); XV.up_len = *(u64 *)(e + 24); }
    }
    if (!XV.bitmap.first) XV.writable = 0;
    return &root->f;
}
