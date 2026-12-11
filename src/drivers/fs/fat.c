// The FAT32 file system on any BLOCK device: gives UEFI's file protocol (FS and FILE), the
// same thing the firmware gives TryonOS on a UEFI PC. Long names, folders, reading, writing,
// renaming and moving, deleting.
//
// FAT32 in short: the partition starts with a boot sector that says where everything is. Then
// the FAT (two copies): one 32-bit number per cluster (a block of a few KB) saying which cluster
// comes next in its file, 0 if it's free, or 0x0ffffff8+ for "the end". Then the clusters. A
// folder is a file of 32-byte entries: name (8.3), attributes, dates, first cluster, size. Long
// names are kept in extra entries just before the short one, 13 characters each.
#include "../driver.h"

#define NOT_FOUND     0x800000000000000eULL
#define UNSUPPORTED   0x8000000000000003ULL
#define TOO_SMALL     0x8000000000000005ULL
#define DEVICE_ERROR  0x8000000000000007ULL
#define VOLUME_FULL   0x800000000000000bULL
#define ACCESS_DENIED 0x800000000000000fULL
#define WRITE_PROTECT 0x8000000000000008ULL
#define END 0x0ffffff8u

static struct {
    BLOCK *dev;
    u64 start, fat, data;               // sectors: the partition, the first FAT, cluster 2
    u32 spc, cbytes;                    // sectors a cluster, bytes a cluster
    u32 fat_sectors, nfats, root, clusters, fsinfo;
    u32 free_count, next_free;
    int free_known, fat_changed;
    CHAR16 label[12];
} V;
static CLOCK *clock;

// ---------------------------------------------------------------- sectors and the FAT
static u8 sec[512];                     // one sector of folder entries, cached
static u64 sec_at = ~0ull;
static int sec_dirty, io_error;
static void sec_flush(void) {
    if (sec_dirty && !V.dev->write(V.dev, sec_at, 1, sec)) io_error = 1;
    sec_dirty = 0;
}
static u8 *sector(u64 lba) {
    if (lba != sec_at) {
        sec_flush();
        if (!V.dev->read(V.dev, lba, 1, sec)) { sec_at = ~0ull; io_error = 1; return 0; }
        sec_at = lba;
    }
    return sec;
}

static u8 fat_buf[4096];                // 8 sectors of the FAT, cached
static u32 fat_at = ~0u;                // which (sector number within the FAT)
static int fat_dirty;
static void fat_flush(void) {
    if (!fat_dirty) return;
    u32 n = V.fat_sectors - fat_at < 8 ? V.fat_sectors - fat_at : 8;
    for (u32 f = 0; f < V.nfats; f++)
        if (!V.dev->write(V.dev, V.fat + (u64)f * V.fat_sectors + fat_at, n, fat_buf)) io_error = 1;
    fat_dirty = 0;
}
static u32 *fat_slot(u32 c) {
    u32 s = c / 128 & ~7u;
    if (s != fat_at) {
        fat_flush();
        u32 n = V.fat_sectors - s < 8 ? V.fat_sectors - s : 8;
        if (!V.dev->read(V.dev, V.fat + s, n, fat_buf)) { fat_at = ~0u; io_error = 1; return 0; }
        fat_at = s;
    }
    return (u32 *)fat_buf + (c - s * 128);
}
static u32 fat_get(u32 c) {
    if (c < 2 || c >= V.clusters + 2) return END;
    u32 *p = fat_slot(c);
    return p ? *p & 0x0fffffff : END;
}
static void fat_set(u32 c, u32 v) {
    u32 *p = fat_slot(c);
    if (p) { *p = (*p & 0xf0000000) | (v & 0x0fffffff); fat_dirty = 1; V.fat_changed = 1; }
}
static u64 lba_of(u32 c) { return V.data + (u64)(c - 2) * V.spc; }

static void count_free(void) {
    if (V.free_known) return;
    V.free_count = 0;
    for (u32 c = 2; c < V.clusters + 2; c++) if (fat_get(c) == 0) V.free_count++;
    V.free_known = 1;
}

// A free cluster, marked as the end of a chain and linked after prev (if any); 0 if the disk is full.
static u32 alloc_cluster(u32 prev) {
    for (u32 i = 0; i < V.clusters; i++) {
        u32 c = 2 + (V.next_free - 2 + i) % V.clusters;
        if (fat_get(c) != 0) continue;
        fat_set(c, 0x0fffffff);
        if (prev) fat_set(prev, c);
        V.next_free = c + 1 >= V.clusters + 2 ? 2 : c + 1;
        if (V.free_known) V.free_count--;
        return c;
    }
    return 0;
}
static void free_chain(u32 c) {
    while (c >= 2 && c < END) {
        u32 next = fat_get(c);
        fat_set(c, 0);
        if (V.free_known) V.free_count++;
        c = next;
    }
}
static void zero_cluster(u32 c) {
    static u8 *zeros;
    if (!zeros) { zeros = mem_alloc(V.cbytes, 16); memset(zeros, 0, V.cbytes); }
    sec_flush();
    sec_at = ~0ull;
    if (!V.dev->write(V.dev, lba_of(c), V.spc, zeros)) io_error = 1;
}

// Bytes at a byte position inside a run of clusters starting at sector lba: whole sectors go
// straight to or from the disk, part sectors through the sector cache.
static int disk_bytes(u64 lba, u64 at, u64 n, u8 *buf, int write) {
    lba += at / 512; at %= 512;
    while (n) {
        if (at == 0 && n >= 512) {
            u64 count = n / 512;
            if (count > 0x8000) count = 0x8000;
            sec_flush();
            if (sec_at >= lba && sec_at < lba + count) sec_at = ~0ull;
            int ok = write ? V.dev->write(V.dev, lba, (u32)count, buf) : V.dev->read(V.dev, lba, (u32)count, buf);
            if (!ok) { io_error = 1; return 0; }
            lba += count; buf += count * 512; n -= count * 512;
            continue;
        }
        u8 *s = sector(lba);
        if (!s) return 0;
        u64 k = 512 - at < n ? 512 - at : n;
        if (write) { memcpy(s + at, buf, k); sec_dirty = 1; } else memcpy(buf, s + at, k);
        buf += k; n -= k; at = 0; lba++;
    }
    return 1;
}

// ---------------------------------------------------------------- folders
typedef struct { u8 e[32]; CHAR16 name[256]; u32 off, first_off; } ENTRY;   // first_off: its long name's first entry

static u32 entry_cluster(const u8 *e) { return (u32)(*(u16 *)(e + 20)) << 16 | *(u16 *)(e + 26); }
static u8 checksum(const u8 *n) { u8 s = 0; for (int i = 0; i < 11; i++) s = (u8)(((s & 1) << 7) + (s >> 1) + n[i]); return s; }
static const u8 lfn_at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };

// The 32 bytes at byte off in a folder (starting at cluster dir), in the sector cache; 0 past its end.
static u8 *slot(u32 dir, u32 off) {
    u32 c = dir;
    for (u32 i = off / V.cbytes; i > 0; i--) { c = fat_get(c); if (c >= END || c < 2) return 0; }
    u8 *s = sector(lba_of(c) + off % V.cbytes / 512);
    return s ? s + off % 512 : 0;
}

// The next entry of a folder from byte *off; 0 at the end.
static int next_entry(u32 dir, u32 *off, ENTRY *d) {
    CHAR16 lfn[260];
    int have = 0;
    u8 sum = 0;
    u32 first = 0;
    for (;;) {
        u8 *p = slot(dir, *off);
        if (!p || p[0] == 0) return 0;
        u32 here = *off;
        *off += 32;
        if (p[0] == 0xe5) { have = 0; continue; }
        if (p[11] == 0x0f) {                            // a piece of a long name
            int seq = p[0] & 0x1f;
            if (p[0] & 0x40) { memset(lfn, 0, sizeof lfn); have = 1; sum = p[13]; first = here; }
            if (!have || seq < 1 || seq > 20 || p[13] != sum) { have = 0; continue; }
            for (int k = 0; k < 13; k++) lfn[(seq - 1) * 13 + k] = (CHAR16)(p[lfn_at[k]] | p[lfn_at[k] + 1] << 8);
            continue;
        }
        if (p[11] & 0x08) { have = 0; continue; }       // the volume's label
        memcpy(d->e, p, 32);
        d->off = here;
        if (have && checksum(p) == sum) {
            int n = 0;
            for (; n < 255 && lfn[n] && lfn[n] != 0xffff; n++) d->name[n] = lfn[n];
            d->name[n] = 0;
            d->first_off = first;
        } else {                                        // only the 8.3 name
            int n = 0;
            for (int i = 0; i < 8 && p[i] != ' '; i++) {
                u8 c = i == 0 && p[0] == 0x05 ? 0xe5 : p[i];
                d->name[n++] = (p[12] & 0x08) && c >= 'A' && c <= 'Z' ? c + 32 : c;
            }
            if (p[8] != ' ') {
                d->name[n++] = '.';
                for (int i = 8; i < 11 && p[i] != ' '; i++) d->name[n++] = (p[12] & 0x10) && p[i] >= 'A' && p[i] <= 'Z' ? p[i] + 32 : p[i];
            }
            d->name[n] = 0;
            d->first_off = here;
        }
        return 1;
    }
}

static int up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static int same_name(const CHAR16 *a, const CHAR16 *b, int blen) {
    int i = 0;
    for (; i < blen && a[i]; i++) if (up(a[i]) != up(b[i])) return 0;
    return i == blen && !a[i];
}
static int find(u32 dir, const CHAR16 *name, int len, ENTRY *d) {
    u32 off = 0;
    while (next_entry(dir, &off, d)) if (same_name(d->name, name, len)) return 1;
    return 0;
}

static void fat_now(u16 *date, u16 *time) {
    EFI_TIME t = { 2026, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0 };
    if (clock) clock->get(&t);
    *date = (u16)((t.Year - 1980) << 9 | t.Month << 5 | t.Day);
    *time = (u16)(t.Hour << 11 | t.Minute << 5 | t.Second / 2);
}

// A short (8.3) name for a long one, not used yet in the folder: NOTES~1.TXT.
static void short_name(u32 dir, const CHAR16 *name, int len, u8 sn[11]) {
    int dot = -1;
    for (int i = 0; i < len; i++) if (name[i] == '.') dot = i;
    if (dot == 0) dot = -1;
    char base[9], ext[4];
    int nb = 0, ne = 0, lossy = 0;
    for (int i = 0; i < (dot < 0 ? len : dot); i++) {
        int c = up(name[i]);
        if (c == ' ' || c == '.') { lossy = 1; continue; }
        int good = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        for (const char *o = "$%'-_@~`!(){}^#&"; *o && !good; o++) if (*o == c) good = 1;
        if (!good) { c = '_'; lossy = 1; }
        if (nb < 8) base[nb++] = (char)c; else lossy = 1;
    }
    for (int i = dot + 1; dot >= 0 && i < len; i++) {
        int c = up(name[i]);
        if (c == ' ') { lossy = 1; continue; }
        if (c > 126 || c < 33) { c = '_'; lossy = 1; }
        if (ne < 3) ext[ne++] = (char)c; else lossy = 1;
    }
    if (!nb) { base[nb++] = '_'; lossy = 1; }
    for (int tail = lossy ? 1 : 0; tail < 1000; tail++) {
        memset(sn, ' ', 11);
        char t[6];
        int tl = 0;
        if (tail) { t[tl++] = '~'; if (tail >= 100) t[tl++] = (char)('0' + tail / 100); if (tail >= 10) t[tl++] = (char)('0' + tail / 10 % 10); t[tl++] = (char)('0' + tail % 10); }
        int keep = nb + tl > 8 ? 8 - tl : nb;
        memcpy(sn, base, (u64)keep);
        memcpy(sn + keep, t, (u64)tl);
        memcpy(sn + 8, ext, (u64)ne);
        if (sn[0] == 0xe5) sn[0] = 0x05;
        u32 off = 0;                                    // taken?
        ENTRY d;
        int taken = 0;
        while (!taken && next_entry(dir, &off, &d)) {
            int same = 1;
            for (int i = 0; i < 11; i++) if (d.e[i] != sn[i]) same = 0;
            taken = same;
        }
        if (!taken) return;
    }
}

// Makes an entry in a folder: its long name, then the short one. first/size/attr as given.
static int add_entry(u32 dir, const CHAR16 *name, int len, u8 attr, u32 first, u32 size, ENTRY *d) {
    if (len < 1 || len > 255) return 0;
    u8 sn[11];
    short_name(dir, name, len, sn);
    int pieces = (len + 12) / 13, need = pieces + 1, run = 0;
    u32 off = 0, start = 0;
    for (;;) {                                          // room: need entries in a row
        u8 *p = slot(dir, off);
        if (!p) {                                       // the folder is full: give it another cluster
            u32 last = dir;
            while (fat_get(last) < END && fat_get(last) >= 2) last = fat_get(last);
            u32 c = alloc_cluster(last);
            if (!c) return 0;
            zero_cluster(c);
            continue;
        }
        if (p[0] == 0 || p[0] == 0xe5) { if (!run++) start = off; if (run == need) break; }
        else run = 0;
        off += 32;
    }
    u8 sum = checksum(sn);
    for (int i = 0; i < pieces; i++) {
        int seq = pieces - i;
        u8 *p = slot(dir, start + (u32)i * 32);
        if (!p) return 0;
        memset(p, 0, 32);
        p[0] = (u8)(seq | (i == 0 ? 0x40 : 0));
        p[11] = 0x0f;
        p[13] = sum;
        for (int k = 0; k < 13; k++) {
            int at = (seq - 1) * 13 + k;
            u16 c = at < len ? name[at] : at == len ? 0 : 0xffff;
            p[lfn_at[k]] = (u8)c; p[lfn_at[k] + 1] = (u8)(c >> 8);
        }
        sec_dirty = 1;
    }
    u32 at = start + (u32)pieces * 32;
    u8 *p = slot(dir, at);
    if (!p) return 0;
    memset(p, 0, 32);
    memcpy(p, sn, 11);
    p[11] = attr;
    u16 date, time;
    fat_now(&date, &time);
    *(u16 *)(p + 14) = time; *(u16 *)(p + 16) = date; *(u16 *)(p + 18) = date;
    *(u16 *)(p + 22) = time; *(u16 *)(p + 24) = date;
    *(u16 *)(p + 20) = (u16)(first >> 16); *(u16 *)(p + 26) = (u16)first;
    *(u32 *)(p + 28) = size;
    sec_dirty = 1;
    memcpy(d->e, p, 32);
    for (int i = 0; i < len; i++) d->name[i] = name[i];
    d->name[len] = 0;
    d->off = at; d->first_off = start;
    return !io_error;
}
static void remove_entry(u32 dir, u32 first_off, u32 off) {
    for (u32 o = first_off; o <= off; o += 32) { u8 *p = slot(dir, o); if (p) { p[0] = 0xe5; sec_dirty = 1; } }
}

// ---------------------------------------------------------------- open files
typedef struct {
    FILE f;                             // first: it's what programs hold
    int is_dir, has_entry, changed;
    u32 first, size;
    u64 pos;
    u8 attr;
    u32 dir, off, first_off;            // where its entry is: the folder, the entry, its long name
    u8 e[32];                           // the entry
    u32 at_cluster, at_index;           // the cluster at index at_index of its chain, remembered
    CHAR16 name[256];
} OPEN;

static FILE proto;
static OPEN *new_open(void) {
    OPEN *o = mem_alloc(sizeof(OPEN), 16);
    if (!o) return 0;
    memset(o, 0, sizeof *o);
    o->f = proto;
    return o;
}
static OPEN *open_entry(u32 dir, ENTRY *d) {
    OPEN *o = new_open();
    if (!o) return 0;
    memcpy(o->e, d->e, 32);
    o->attr = d->e[11];
    o->is_dir = (o->attr & 0x10) != 0;
    o->first = entry_cluster(d->e);
    o->size = o->is_dir ? 0 : *(u32 *)(d->e + 28);
    o->has_entry = 1;
    o->dir = dir; o->off = d->off; o->first_off = d->first_off;
    for (int i = 0; i < 256 && (o->name[i] = d->name[i]); i++) ;
    if (o->is_dir && o->first == 0) { o->first = V.root; o->has_entry = 0; }   // ".." up to the top
    return o;
}
static OPEN *open_root(void) {
    OPEN *o = new_open();
    if (!o) return 0;
    o->is_dir = 1; o->first = V.root; o->attr = 0x10;
    return o;
}

static void write_entry(OPEN *o) {
    if (!o->has_entry || !o->changed) return;
    u8 *p = slot(o->dir, o->off);
    if (!p) return;
    *(u16 *)(p + 20) = (u16)(o->first >> 16); *(u16 *)(p + 26) = (u16)o->first;
    if (!o->is_dir) *(u32 *)(p + 28) = o->size;
    u16 date, time;
    fat_now(&date, &time);
    *(u16 *)(p + 22) = time; *(u16 *)(p + 24) = date; *(u16 *)(p + 18) = date;
    p[11] |= o->is_dir ? 0 : 0x20;                      // "archive": changed since the last backup
    sec_dirty = 1;
    memcpy(o->e, p, 32);
    o->changed = 0;
}
static void flush_all(void) {
    sec_flush();
    fat_flush();
    if (V.fsinfo && V.fat_changed) {                    // keep the FSInfo sector's free count right,
        u8 *s = sector(V.start + V.fsinfo);             // or say it's unknown if we haven't counted
        if (s && *(u32 *)s == 0x41615252) {
            *(u32 *)(s + 488) = V.free_known ? V.free_count : 0xffffffff;
            *(u32 *)(s + 492) = V.next_free;
            sec_dirty = 1;
        }
        sec_flush();
        V.fat_changed = 0;
    }
}

// The cluster holding byte pos of a file; with grow, clusters are added up to it. 0 if none.
static u32 cluster_at(OPEN *o, u64 pos, int grow) {
    u32 index = (u32)(pos / V.cbytes);
    if (!o->first) {
        if (!grow) return 0;
        o->first = alloc_cluster(0);
        if (!o->first) return 0;
        o->changed = 1;
        o->at_cluster = o->first; o->at_index = 0;
    }
    if (!o->at_cluster || o->at_index > index) { o->at_cluster = o->first; o->at_index = 0; }
    while (o->at_index < index) {
        u32 next = fat_get(o->at_cluster);
        if (next >= END || next < 2) {
            if (!grow) return 0;
            next = alloc_cluster(o->at_cluster);
            if (!next) return 0;
        }
        o->at_cluster = next;
        o->at_index++;
    }
    return o->at_cluster;
}

// Reads or writes n bytes at the file's position, a run of side-by-side clusters at a time.
static u64 file_io(OPEN *o, u64 n, u8 *buf, int write) {
    u64 done = 0;
    while (done < n) {
        u32 c = cluster_at(o, o->pos, write);
        if (!c) break;
        u64 in = o->pos % V.cbytes, want = n - done;
        u32 run = 1;                                    // more clusters right after this one?
        while ((u64)run * V.cbytes < in + want) {
            u32 next = fat_get(c + run - 1);
            if (next == c + run) { run++; continue; }
            if (write && next >= END && fat_get(c + run) == 0 && c + run < V.clusters + 2) {
                fat_set(c + run - 1, c + run); fat_set(c + run, 0x0fffffff);
                if (V.free_known) V.free_count--;
                run++; continue;
            }
            break;
        }
        u64 k = (u64)run * V.cbytes - in;
        if (k > want) k = want;
        if (!disk_bytes(lba_of(c), in, k, buf + done, write)) break;
        o->at_cluster = c + run - 1;                    // remember where we got to
        o->at_index += run - 1;
        done += k;
        o->pos += k;
    }
    return done;
}

// ---- FILE functions
static EFI_STATUS f_open(FILE *self, FILE **out, CHAR16 *path, u64 mode, u64 attr) {
    OPEN *base = (OPEN *)self;
    u32 dir = path[0] == '\\' ? V.root : base->is_dir ? base->first : V.root;
    OPEN *now = 0;                                      // what the path names so far (0: dir itself)
    ENTRY d;
    const CHAR16 *p = path;
    while (*p) {
        while (*p == '\\') p++;
        if (!*p) break;
        const CHAR16 *name = p;
        int len = 0;
        while (p[len] && p[len] != '\\') len++;
        p += len;
        while (*p == '\\') p++;
        int last = !*p;
        if (len == 1 && name[0] == '.') continue;
        if (now) {                                      // it must be a folder to go on into
            if (!now->is_dir) { mem_free(now); return NOT_FOUND; }
            dir = now->first;
            mem_free(now); now = 0;
        }
        if (find(dir, name, len, &d)) {
            now = open_entry(dir, &d);
            if (!now) return DEVICE_ERROR;
            continue;
        }
        if (!last || !(mode & MODE_CREATE)) return NOT_FOUND;
        u32 first = 0;                                  // make it
        if (attr & ATTR_DIR) {
            first = alloc_cluster(0);
            if (!first) return VOLUME_FULL;
            zero_cluster(first);
            u8 *s = slot(first, 0);
            if (!s) return DEVICE_ERROR;
            u16 date, time;
            fat_now(&date, &time);
            for (int i = 0; i < 2; i++) {               // "." and ".."
                u8 *e = s + i * 32;
                memset(e, ' ', 11);
                e[0] = '.'; if (i) e[1] = '.';
                e[11] = 0x10;
                u32 c = i == 0 ? first : dir == V.root ? 0 : dir;
                *(u16 *)(e + 20) = (u16)(c >> 16); *(u16 *)(e + 26) = (u16)c;
                *(u16 *)(e + 22) = time; *(u16 *)(e + 24) = date;
            }
            sec_dirty = 1;
        }
        if (!add_entry(dir, name, len, attr & ATTR_DIR ? 0x10 : 0x20, first, 0, &d)) {
            if (first) free_chain(first);
            flush_all();
            return VOLUME_FULL;
        }
        flush_all();
        now = open_entry(dir, &d);
        if (!now) return DEVICE_ERROR;
    }
    if (!now) {                                         // the path named the folder we started in
        now = new_open();
        if (!now) return DEVICE_ERROR;
        if (base->has_entry) { u8 keep[sizeof(FILE)]; memcpy(keep, &now->f, sizeof keep); memcpy(now, base, sizeof *now); memcpy(&now->f, keep, sizeof keep); }
        else { now->is_dir = 1; now->first = dir; now->attr = 0x10; }
        now->pos = 0;
    }
    *out = &now->f;
    return 0;
}

static EFI_STATUS f_close(FILE *self) {
    OPEN *o = (OPEN *)self;
    write_entry(o);
    flush_all();
    mem_free(o);
    return 0;
}

static EFI_STATUS f_delete(FILE *self) {
    OPEN *o = (OPEN *)self;
    if (!o->has_entry) { mem_free(o); return 2; }       // the top: a "warning", it can't go
    if (o->is_dir) {                                    // only empty folders
        u32 off = 0;
        ENTRY d;
        while (next_entry(o->first, &off, &d))
            if (!(d.name[0] == '.' && (!d.name[1] || (d.name[1] == '.' && !d.name[2])))) { mem_free(o); return 2; }
    }
    remove_entry(o->dir, o->first_off, o->off);
    free_chain(o->first);
    flush_all();
    mem_free(o);
    return io_error ? DEVICE_ERROR : 0;
}

static void fat_to_time(u16 date, u16 time, EFI_TIME *t) {
    memset(t, 0, sizeof *t);
    if (!date) return;
    t->Year = (u16)(1980 + (date >> 9)); t->Month = (u8)(date >> 5 & 15); t->Day = (u8)(date & 31);
    t->Hour = (u8)(time >> 11); t->Minute = (u8)(time >> 5 & 63); t->Second = (u8)((time & 31) * 2);
    t->TimeZone = 0x7ff;
}
static UINTN info_size(const CHAR16 *name) { UINTN n = 0; while (name[n]) n++; return 80 + (n + 1) * 2; }
static void fill_info(FILE_INFO *i, const u8 *e, const CHAR16 *name, int is_dir, u32 size) {
    i->Size = info_size(name);
    i->FileSize = is_dir ? 0 : size;
    i->PhysicalSize = (i->FileSize + V.cbytes - 1) / V.cbytes * V.cbytes;
    EFI_TIME *t = (EFI_TIME *)i->Times;
    if (e) {
        fat_to_time(*(u16 *)(e + 16), *(u16 *)(e + 14), &t[0]);
        fat_to_time(*(u16 *)(e + 18), 0, &t[1]);
        fat_to_time(*(u16 *)(e + 24), *(u16 *)(e + 22), &t[2]);
    } else memset(t, 0, 48);
    i->Attribute = e ? (e[11] & 0x37) : 0x10;
    if (is_dir) i->Attribute |= 0x10;
    int k = 0;
    for (; name[k]; k++) i->Name[k] = name[k];
    i->Name[k] = 0;
}

static EFI_STATUS f_read(FILE *self, UINTN *n, void *buf) {
    OPEN *o = (OPEN *)self;
    if (o->is_dir) {                                    // a folder: the next entry's FILE_INFO
        u32 off = (u32)o->pos;
        ENTRY d;
        for (;;) {
            if (!next_entry(o->first, &off, &d)) { o->pos = off; *n = 0; return io_error ? DEVICE_ERROR : 0; }
            if (d.name[0] == '.' && (!d.name[1] || (d.name[1] == '.' && !d.name[2]))) continue;
            break;
        }
        UINTN need = info_size(d.name);
        if (*n < need) { *n = need; return TOO_SMALL; }
        o->pos = off;
        fill_info(buf, d.e, d.name, (d.e[11] & 0x10) != 0, *(u32 *)(d.e + 28));
        *n = need;
        return 0;
    }
    if (o->pos >= o->size) { *n = 0; return 0; }
    u64 want = *n < o->size - o->pos ? *n : o->size - o->pos;
    *n = file_io(o, want, buf, 0);
    return *n == want ? 0 : DEVICE_ERROR;
}

static EFI_STATUS f_write(FILE *self, UINTN *n, void *buf) {
    OPEN *o = (OPEN *)self;
    if (o->is_dir) return UNSUPPORTED;
    if (o->pos + *n > 0xffffffffULL) return VOLUME_FULL;  // FAT32 files stop at 4 GB
    u64 want = *n;
    *n = file_io(o, want, buf, 1);
    if (o->pos > o->size) o->size = (u32)o->pos;
    o->changed = 1;
    return *n == want ? 0 : io_error ? DEVICE_ERROR : VOLUME_FULL;
}

static EFI_GUID FILE_INFO_ID = { 0x09576e92, 0x6d3f, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } };
static EFI_GUID FS_INFO_ID   = { 0x09576e93, 0x6d3f, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } };
static int guid_is(EFI_GUID *a, EFI_GUID *b) { const u8 *x = (u8 *)a, *y = (u8 *)b; for (int i = 0; i < 16; i++) if (x[i] != y[i]) return 0; return 1; }

static EFI_STATUS f_get_info(FILE *self, EFI_GUID *type, UINTN *n, void *buf) {
    OPEN *o = (OPEN *)self;
    if (guid_is(type, &FILE_INFO_ID)) {
        static CHAR16 top[1] = { 0 };
        const CHAR16 *name = o->has_entry ? o->name : top;
        UINTN need = info_size(name);
        if (*n < need) { *n = need; return TOO_SMALL; }
        fill_info(buf, o->has_entry ? o->e : 0, name, o->is_dir, o->size);
        *n = need;
        return 0;
    }
    if (guid_is(type, &FS_INFO_ID)) {
        UINTN need = 36 + 24;
        if (*n < need) { *n = need; return TOO_SMALL; }
        count_free();
        FILE_SYSTEM_INFO *i = buf;
        i->Size = need; i->ReadOnly = 0;
        i->VolumeSize = (u64)V.clusters * V.cbytes;
        i->FreeSpace = (u64)V.free_count * V.cbytes;
        i->BlockSize = V.cbytes;
        for (int k = 0; k < 12; k++) i->Label[k] = V.label[k];
        *n = need;
        return 0;
    }
    return UNSUPPORTED;
}

// SetInfo: a new size (cut it off or make it longer) and/or a new name ("\folder\name" moves it).
static EFI_STATUS f_set_info(FILE *self, EFI_GUID *type, UINTN n, void *buf) {
    OPEN *o = (OPEN *)self;
    (void)n;
    if (!guid_is(type, &FILE_INFO_ID)) return UNSUPPORTED;
    FILE_INFO *i = buf;
    if (!o->is_dir && i->FileSize != o->size) {
        if (i->FileSize > 0xffffffffULL) return VOLUME_FULL;
        u32 size = (u32)i->FileSize;
        if (size < o->size) {                           // shorter: free the clusters past the end
            if (size == 0) { free_chain(o->first); o->first = 0; }
            else {
                u32 last = cluster_at(o, size - 1, 0);
                if (last) { free_chain(fat_get(last)); fat_set(last, 0x0fffffff); }
            }
            o->at_cluster = 0;
        } else {                                        // longer: zeros
            u64 keep = o->pos;
            o->pos = o->size;
            u8 zeros[512];
            memset(zeros, 0, sizeof zeros);
            while (o->pos < size) {
                u64 k = size - o->pos < 512 ? size - o->pos : 512;
                if (file_io(o, k, zeros, 1) != k) { o->pos = keep; return VOLUME_FULL; }
            }
            o->pos = keep;
        }
        o->size = size;
        if (o->pos > size) o->pos = size;
        o->changed = 1;
    }
    // A new name?
    const CHAR16 *to = i->Name;
    int same = 1;
    for (int k = 0; ; k++) { if (to[k] != o->name[k]) { same = 0; break; } if (!to[k]) break; }
    if (!same && to[0]) {
        if (!o->has_entry) return ACCESS_DENIED;
        u32 dir = o->dir;
        int start = 0, end = 0;
        while (to[end]) end++;
        int cut = -1;
        for (int k = 0; k < end; k++) if (to[k] == '\\') cut = k;
        if (cut >= 0) {                                 // a path: find the folder it goes in
            dir = V.root;
            for (int k = 0; k < cut; ) {
                while (k < cut && to[k] == '\\') k++;
                int len = 0;
                while (k + len < cut && to[k + len] != '\\') len++;
                if (!len) break;
                ENTRY d;
                if (!find(dir, to + k, len, &d) || !(d.e[11] & 0x10)) return NOT_FOUND;
                dir = entry_cluster(d.e) ? entry_cluster(d.e) : V.root;
                k += len;
            }
            start = cut + 1;
        }
        int len = end - start;
        if (len < 1) return ACCESS_DENIED;
        ENTRY d;
        if (find(dir, to + start, len, &d) && !(dir == o->dir && d.off == o->off)) return ACCESS_DENIED;
        write_entry(o);
        u8 keep[32];
        memcpy(keep, o->e, 32);
        remove_entry(o->dir, o->first_off, o->off);     // the old entry goes, the new one comes
        if (!add_entry(dir, to + start, len, keep[11], o->first, o->size, &d)) { flush_all(); return VOLUME_FULL; }
        u8 *p = slot(dir, d.off);                       // keep its dates
        if (p) { memcpy(p + 13, keep + 13, 7); memcpy(p + 22, keep + 22, 4); sec_dirty = 1; memcpy(d.e, p, 32); }
        if (o->is_dir && dir != o->dir) {               // a moved folder: its ".." points at the new one
            u8 *dd = slot(o->first, 32);
            u32 c = dir == V.root ? 0 : dir;
            if (dd && dd[0] == '.' && dd[1] == '.') { *(u16 *)(dd + 20) = (u16)(c >> 16); *(u16 *)(dd + 26) = (u16)c; sec_dirty = 1; }
        }
        o->dir = dir; o->off = d.off; o->first_off = d.first_off;
        memcpy(o->e, d.e, 32);
        for (int k = 0; k < 256 && (o->name[k] = d.name[k]); k++) ;
    }
    write_entry(o);
    flush_all();
    return io_error ? DEVICE_ERROR : 0;
}

static EFI_STATUS f_flush(FILE *self) { write_entry((OPEN *)self); flush_all(); return io_error ? DEVICE_ERROR : 0; }

static EFI_STATUS open_volume(FS *fs, FILE **root) {
    (void)fs;
    OPEN *o = open_root();
    if (!o) return DEVICE_ERROR;
    *root = &o->f;
    return 0;
}

// Finds the FAT32 partition on the disk (from the partition table in its first sector) and
// gives it as a UEFI file system. 0 if there isn't one.
FS *fat_mount(BLOCK *dev, CLOCK *c) {
    static FS fs = { 0x10000, open_volume };
    static u8 b[512];
    V.dev = dev; clock = c;
    if (!dev->read(dev, 0, 1, b) || b[510] != 0x55 || b[511] != 0xaa) return 0;
    V.start = 0;
    for (int i = 0; i < 4; i++) {                       // the first FAT32 partition
        u8 *p = b + 446 + i * 16;
        if (p[4] == 0x0b || p[4] == 0x0c) { V.start = *(u32 *)(p + 8); break; }
    }
    if (V.start && !dev->read(dev, V.start, 1, b)) return 0;
    if (*(u16 *)(b + 11) != 512 || !b[13] || *(u16 *)(b + 22) != 0 || !*(u32 *)(b + 36)) return 0;   // FAT32, 512-byte sectors
    V.spc = b[13];
    V.cbytes = V.spc * 512;
    V.nfats = b[16];
    V.fat_sectors = *(u32 *)(b + 36);
    V.fat = V.start + *(u16 *)(b + 14);
    V.data = V.fat + (u64)V.nfats * V.fat_sectors;
    V.root = *(u32 *)(b + 44);
    V.fsinfo = *(u16 *)(b + 48);
    u32 total = *(u16 *)(b + 19) ? *(u16 *)(b + 19) : *(u32 *)(b + 32);
    V.clusters = (u32)((V.start + total - V.data) / V.spc);
    if (V.clusters > V.fat_sectors * 128 - 2) V.clusters = V.fat_sectors * 128 - 2;
    for (int i = 0; i < 11; i++) V.label[i] = b[71 + i];
    for (int i = 10; i >= 0 && V.label[i] == ' '; i--) V.label[i] = 0;
    V.next_free = 2;
    u8 *s = V.fsinfo ? sector(V.start + V.fsinfo) : 0;
    if (s && *(u32 *)s == 0x41615252 && *(u32 *)(s + 484) == 0x61417272) {
        u32 hint = *(u32 *)(s + 492);
        if (hint >= 2 && hint < V.clusters + 2) V.next_free = hint;
    } else V.fsinfo = 0;
    proto = (FILE){ 0x10000, f_open, f_close, f_delete, f_read, f_write, 0, 0, f_get_info, f_set_info, f_flush };
    return &fs;
}
