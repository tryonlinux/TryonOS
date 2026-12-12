// src/exfat.c on the Mac, against disk images macOS's own exFAT made (tests/exfat_test.py).
//   exfat_test IMAGE                       every file as "path size fnv1a", and the volume's
//                                          label and size (the first exFAT partition in the MBR)
//   exfat_test IMAGE /path OFFSET LENGTH   one piece of a file after seeking: "length fnv1a"
//   exfat_test IMAGE -write                writes, makes, grows, cuts, renames, moves and deletes
//                                          things, then prints what should be there now:
//                                          "EXPECT path size fnv1a", "GONE path". The Python side
//                                          checks that with macOS's fsck_exfat and its own reads.
#include "../src/efi.h"
extern int printf(const char *, ...);
extern void *malloc(unsigned long);
extern void free(void *);
extern void *memset(void *, int, unsigned long);
extern void *memcpy(void *, const void *, unsigned long);
extern int open(const char *, int, ...);
extern long pread(int, void *, unsigned long, long);
extern long pwrite(int, const void *, unsigned long, long);
extern unsigned long long strtoull(const char *, char **, int);
extern int strcmp(const char *, const char *);
static u32 exfat_now(void) { return (u32)(46 << 25 | 12 << 21 | 12 << 16 | 12 << 11 | 30 << 5 | 7); }   // 2026-12-12 12:30:14
#include "../src/exfat.c"

static int disk;
static int io(void *ctx, u64 lba, u32 count, void *buf, int write) {
    (void)ctx;
    long n = (long)count * 512;
    return (write ? pwrite(disk, buf, (unsigned long)n, (long)(lba * 512)) : pread(disk, buf, (unsigned long)n, (long)(lba * 512))) == n;
}
static u64 fnv(u64 h, const u8 *p, u64 n) { while (n--) h = (h ^ *p++) * 0x100000001b3ULL; return h; }
#define FNV0 0xcbf29ce484222325ULL
static void narrow(const CHAR16 *w, char *o) { int i = 0; for (; w[i] && i < 1000; i++) o[i] = w[i] < 128 ? (char)w[i] : '?'; o[i] = 0; }
static CHAR16 *widen(const char *s) {
    static CHAR16 o[4][600];
    static int k;
    CHAR16 *w = o[k++ % 4];
    int i = 0, j = 0;
    while (s[i]) {                              // UTF-8 in, UTF-16 out (2-byte characters are enough here)
        u8 c = (u8)s[i];
        if (c >= 0xc0 && s[i + 1]) { w[j++] = (CHAR16)((c & 0x1f) << 6 | (s[i + 1] & 0x3f)); i += 2; }
        else { w[j++] = c == '/' ? '\\' : c; i++; }
    }
    w[j] = 0;
    return w;
}

static u8 buf[1 << 20];
static void walk(FILE *dir, const char *path) {
    static u8 info[1024];
    for (;;) {
        UINTN n = sizeof info;
        if (dir->Read(dir, &n, info) || n == 0) return;
        FILE_INFO *i = (FILE_INFO *)info;
        char name[1100], full[2200];
        narrow(i->Name, name);
        int k = 0;
        for (const char *s = path; *s; s++) full[k++] = *s;
        full[k++] = '/';
        for (const char *s = name; *s; s++) full[k++] = *s;
        full[k] = 0;
        FILE *f;
        if (dir->Open(dir, &f, i->Name, MODE_READ, 0)) { printf("%s CANNOT-OPEN\n", full); continue; }
        if (i->Attribute & 0x10) { printf("%s/ dir\n", full); walk(f, full); }
        else {
            u64 h = FNV0, total = 0;
            for (;;) {
                UINTN m = sizeof buf;
                if (f->Read(f, &m, buf)) { printf("%s READ-ERROR\n", full); break; }
                if (!m) break;
                h = fnv(h, buf, m); total += m;
            }
            printf("%s %llu %016llx\n", full, total, h);
            if (total != i->FileSize) printf("%s SIZE-MISMATCH %llu\n", full, i->FileSize);
        }
        f->Close(f);
    }
}

// ---------------------------------------------------------------- the writing test
static FILE *root;
static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); fails++; } } while (0)
typedef EFI_STATUS (*SETPOS)(FILE *, u64);
static u64 rnd = 12345;
static u8 next_byte(void) { rnd = rnd * 6364136223846793005ULL + 1442695040888963407ULL; return (u8)(rnd >> 56); }
static void fill(u8 *p, u64 n) { while (n--) *p++ = next_byte(); }

static FILE *opn(const char *path, int create) {
    FILE *f = 0;
    EFI_STATUS s = root->Open(root, &f, widen(path), MODE_READ | MODE_WRITE | (create ? MODE_CREATE : 0), 0);
    return s ? 0 : f;
}
static int put(FILE *f, const u8 *p, u64 n) { UINTN m = n; return !f->Write(f, &m, (void *)p) && m == n; }
static void expect(const char *path, const u8 *p, u64 n) { printf("EXPECT %s %llu %016llx\n", path, n, fnv(FNV0, p, n)); }
static int set_info(FILE *f, const char *newname, i64 size) {   // newname 0: keep; size -1: keep
    static u8 info[2048];
    UINTN n = sizeof info;
    if (f->GetInfo(f, &X_FILE_INFO, &n, info)) return 0;
    FILE_INFO *i = (FILE_INFO *)info;
    if (size >= 0) i->FileSize = (u64)size;
    if (newname) { CHAR16 *w = widen(newname); int k = 0; for (; w[k]; k++) i->Name[k] = w[k]; i->Name[k] = 0; i->Size = 80 + (UINTN)(k + 1) * 2; }
    return !f->SetInfo(f, &X_FILE_INFO, i->Size, i);
}

static int write_test(void) {
    static u8 a[6 << 20], b[3 << 20];
    FILE *f, *g;
    // 1. a new file in a new folder, written in uneven pieces
    CHECK(opn("/home", 0) == 0);
    CHECK(!root->Open(root, &f, widen("/home"), MODE_READ | MODE_WRITE | MODE_CREATE, ATTR_DIR));
    if (f) f->Close(f);
    fill(a, 100000);
    CHECK((f = opn("/home/notes.txt", 1)) != 0);
    for (u64 at = 0; f && at < 100000; at += 7000) CHECK(put(f, a + at, at + 7000 > 100000 ? 100000 - at : 7000));
    if (f) f->Close(f);
    expect("/home/notes.txt", a, 100000);
    // 2. two files written in turns: their clusters interleave (FAT chains), one goes over 4 MB
    CHECK((f = opn("/home/one.bin", 1)) != 0);
    CHECK((g = opn("/home/two.bin", 1)) != 0);
    fill(a, 5 << 20); fill(b, 2 << 20);
    for (int i = 0; i < 50 && f && g; i++) {
        CHECK(put(f, a + i * ((5 << 20) / 50), (5 << 20) / 50));
        CHECK(put(g, b + i * ((2 << 20) / 50), (2 << 20) / 50));
    }
    // an overwrite in the middle, and a seek past the end then a write (a gap of zeros)
    if (f) { ((SETPOS)f->SetPosition)(f, 1000000); fill(a + 1000000, 3333); CHECK(put(f, a + 1000000, 3333)); f->Close(f); }
    if (g) { ((SETPOS)g->SetPosition)(g, (2 << 20) + 50000); memset(b + 50 * ((2 << 20) / 50), 0, (2 << 20) + 50000 - 50 * ((2 << 20) / 50)); fill(b + (2 << 20) + 50000, 777); CHECK(put(g, b + (2 << 20) + 50000, 777)); g->Close(g); }
    expect("/home/one.bin", a, 5 << 20);
    expect("/home/two.bin", b, (2 << 20) + 50777);
    // 3. a folder with more entries than one cluster holds (it grows), names long and short
    CHECK(!root->Open(root, &f, widen("/many"), MODE_READ | MODE_WRITE | MODE_CREATE, ATTR_DIR));
    if (f) f->Close(f);
    for (int i = 0; i < 600; i++) {
        char p[100] = "/many/";
        int k = 6;
        if (i % 3 == 0) for (const char *s = "a rather long file name to need more entries "; *s; s++) p[k++] = *s;
        p[k++] = (char)('0' + i / 100); p[k++] = (char)('0' + i / 10 % 10); p[k++] = (char)('0' + i % 10); p[k] = 0;
        CHECK((f = opn(p, 1)) != 0);
        u8 t[4] = { (u8)i, (u8)(i >> 8), 'x', '\n' };
        if (f) { CHECK(put(f, t, 4)); f->Close(f); }
        if (i % 5 == 0) expect(p, t, 4);
        if (i % 5 == 1) printf("EXPECT-EXISTS %s\n", p);
    }
    // 4. the root folder grows too (more than a cluster of entries)
    for (int i = 0; i < 400; i++) {
        char p[40] = "/r";
        p[2] = (char)('0' + i / 100); p[3] = (char)('0' + i / 10 % 10); p[4] = (char)('0' + i % 10); p[5] = 0;
        CHECK((f = opn(p, 1)) != 0);
        if (f) f->Close(f);
        if (i % 50 == 0) expect(p, a, 0);
    }
    // 5. cut a file short, make one longer (zeros), change a Mac-written file in place
    CHECK((f = opn("/home/one.bin", 0)) != 0);
    if (f) { CHECK(set_info(f, 0, 70000)); f->Close(f); }
    printf("EXPECT /home/one.bin 70000 %016llx\n", fnv(FNV0, a, 70000));
    CHECK((f = opn("/home/notes.txt", 0)) != 0);
    if (f) { CHECK(set_info(f, 0, 300000)); f->Close(f); }
    {
        static u8 c[300000];
        memcpy(c, a, 0);
        rnd = 12345; fill(c, 100000); memset(c + 100000, 0, 200000);
        expect("/home/notes.txt", c, 300000);
    }
    CHECK((f = opn("/random.bin", 0)) != 0);
    if (f) {
        UINTN m = 3000000;
        static u8 r[3000000];
        CHECK(!f->Read(f, &m, r) && m == 3000000);
        ((SETPOS)f->SetPosition)(f, 1234567);
        fill(r + 1234567, 99999);
        CHECK(put(f, r + 1234567, 99999));
        f->Close(f);
        expect("/random.bin", r, 3000000);
    }
    // 6. rename in place, move between folders (with a new name), a folder moved with its files
    CHECK((f = opn("/hello.txt", 0)) != 0);
    if (f) { CHECK(set_info(f, "\\hello again.txt", -1)); f->Close(f); }
    printf("GONE /hello.txt\nEXPECT-EXISTS /hello again.txt\n");
    CHECK((f = opn("/home/two.bin", 0)) != 0);
    if (f) { CHECK(set_info(f, "\\a\\b\\moved two.bin", -1)); f->Close(f); }
    printf("GONE /home/two.bin\nEXPECT /a/b/moved two.bin %llu %016llx\n", (2ULL << 20) + 50777, fnv(FNV0, b, (2 << 20) + 50777));
    CHECK(!root->Open(root, &f, widen("/a/b/c"), MODE_READ | MODE_WRITE, 0));
    if (f) { CHECK(set_info(f, "\\home\\c moved", -1)); f->Close(f); }
    printf("GONE /a/b/c/deep.txt\nEXPECT-EXISTS /home/c moved/deep.txt\n");
    CHECK(opn("/home/c moved/deep.txt", 0) != 0);
    // 7. delete files, an empty folder; a folder with files in it must stay
    CHECK((f = opn("/many/001", 0)) != 0);
    if (f) CHECK(f->Delete(f) == 0);
    printf("GONE /many/001\n");
    CHECK(!root->Open(root, &f, widen("/emptydir"), MODE_READ | MODE_WRITE | MODE_CREATE, ATTR_DIR));
    if (f) CHECK(f->Delete(f) == 0);
    printf("GONE /emptydir\n");
    CHECK(!root->Open(root, &f, widen("/many"), MODE_READ | MODE_WRITE, 0));
    if (f) CHECK(f->Delete(f) == 2);
    CHECK((f = opn("/split/one.bin", 0)) != 0);
    if (f) CHECK(f->Delete(f) == 0);
    printf("GONE /split/one.bin\n");
    // 8. a non-English name; then the names read back as written
    CHECK((f = opn("/caf\xc3\xa9 \xc3\xa0 la carte.txt", 1)) != 0);
    if (f) { CHECK(put(f, (const u8 *)"menu\n", 5)); f->Close(f); }
    CHECK(opn("/CAF\xc3\x89 \xc3\x80 LA CARTE.TXT", 0) != 0);   // case doesn't matter, accents too
    printf("EXPECT /caf? ? la carte.txt 5 %016llx\n", fnv(FNV0, (const u8 *)"menu\n", 5));
    CHECK(opn("/many/a rather long file name to need more entries 300", 0) != 0);
    CHECK(opn("/no such", 0) == 0);
    return fails;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    int writing = argc > 2 && !strcmp(argv[2], "-write");
    disk = open(argv[1], writing ? 2 : 0);
    if (disk < 0) { printf("cannot open %s\n", argv[1]); return 2; }
    u64 start = 0;
    u8 mbr[512];
    io(0, 0, 1, mbr, 0);
    for (int i = 0; i < 4; i++) if (mbr[446 + i * 16 + 4] == 7) { start = *(u32 *)(mbr + 446 + i * 16 + 8); break; }
    root = exfat_mount(io, 0, start, writing);
    if (!root) { printf("no exFAT at sector %llu\n", start); return 1; }
    if (writing) return write_test() ? 1 : 0;
    if (argc > 4) {                             // one piece, after a seek
        FILE *f;
        if (root->Open(root, &f, widen(argv[2]), MODE_READ, 0)) { printf("not found\n"); return 1; }
        ((SETPOS)f->SetPosition)(f, strtoull(argv[3], 0, 10));
        UINTN m = (UINTN)strtoull(argv[4], 0, 10);
        if (m > sizeof buf) m = sizeof buf;
        if (f->Read(f, &m, buf)) { printf("read error\n"); return 1; }
        printf("%llu %016llx\n", m, fnv(FNV0, buf, m));
        return 0;
    }
    char label[40];
    narrow(XV.label, label);
    static u8 fsi[200];
    UINTN n = sizeof fsi;
    root->GetInfo(root, &X_FS_INFO, &n, fsi);
    FILE_SYSTEM_INFO *v = (FILE_SYSTEM_INFO *)fsi;
    printf("label %s cluster %u size %llu free %llu\n", label, XV.cbytes, v->VolumeSize, v->FreeSpace);
    walk(root, "");
    FILE *f;
    if (!root->Open(root, &f, widen("no/such/file"), MODE_READ, 0)) printf("FOUND-MISSING\n");
    if (!root->Open(root, &f, widen("x"), MODE_READ | MODE_WRITE, 0)) printf("OPENED-FOR-WRITE\n");
    return 0;
}
