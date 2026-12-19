// The BIOS bridge: a small stand-in for UEFI firmware, so TryonOS runs unchanged on PCs that
// only have a BIOS (from before ~2012, like a Core 2 Duo desktop). boot.S starts us in 64-bit
// mode; we start the drivers (src/drivers), build the same tables UEFI firmware would give
// (boot services, runtime services, the screen, keyboard and files) and start
// \EFI\BOOT\BOOTX64.EFI, the TryonOS shell, exactly as UEFI would.
//
// Only the part of UEFI that TryonOS uses is here. Calls it doesn't use return "unsupported".
#include "../drivers/driver.h"

TEXT_OUT *text_screen(DISPLAY *d, const u8 *font);
void text_screen_draw(void);
void text_screen_resize(void);
FS *fat_mount(BLOCK *dev, CLOCK *c);

#define UNSUPPORTED 0x8000000000000003ULL
#define TOO_SMALL   0x8000000000000005ULL
#define NOT_READY   0x8000000000000006ULL
#define NOT_FOUND   0x800000000000000eULL
#define LOAD_ERROR  0x8000000000000001ULL
#define NO_MEMORY   0x8000000000000009ULL

// What boot.S hands us.
typedef struct {
    void (*bios_call)(REGS *);
    u64 *isr;                           // the 32 crash stubs
    u8 *idtr;                           // the interrupt table register boot.S reloads after BIOS calls
    void (*exc_handler)(u64 *frame);
    u8 drive;
} BOOTINFO;
static BOOTINFO *bi;

static DISPLAY *display;
static TEXT_OUT *con;
static KEYBOARD *kb;
static CLOCK *clock;
static POWER *power;
static FS *fs;

int bios_int(int n, REGS *r) { r->intnum = (u8)n; bi->bios_call(r); return 1; }

// ---------------------------------------------------------------- C basics
void *memset(void *d, int c, UINTN n) { void *p = d; __asm__ volatile("rep stosb" : "+D"(p), "+c"(n) : "a"(c) : "memory"); return d; }
void *memcpy(void *d, const void *s, UINTN n) { void *a = d; __asm__ volatile("rep movsb" : "+D"(a), "+S"(s), "+c"(n) :: "memory"); return d; }
void *memmove(void *d, const void *s, UINTN n) {
    u8 *a = d; const u8 *b = s;
    if (a < b) while (n--) *a++ = *b++;
    else { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}

// Printing, before TryonOS is running: on our text screen, or through the BIOS before there is one.
static void say_char(char c) {
    if (con) { CHAR16 s[3] = { (CHAR16)c, 0, 0 }; if (c == '\n') { s[0] = '\r'; s[1] = '\n'; } con->OutputString(con, s); return; }
    REGS r = { 0 };
    if (c == '\n') { r.eax = 0x0e0d; bios_int(0x10, &r); r = (REGS){ 0 }; }
    r.eax = 0x0e00 | (u8)c;
    bios_int(0x10, &r);
}
void say(const char *f, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, f);
    for (; *f; f++) {
        if (*f != '%') { say_char(*f); continue; }
        f++;
        char b[24]; int n = 0;
        if (*f == 's') { for (const char *s = __builtin_va_arg(ap, const char *); *s; s++) say_char(*s); continue; }
        u64 v = *f == 'd' ? (u64)(i64)__builtin_va_arg(ap, int) : __builtin_va_arg(ap, u64);
        int base = *f == 'x' ? 16 : 10;
        if (*f == 'd' && (i64)v < 0) { say_char('-'); v = (u64)-(i64)v; }
        do { b[n++] = "0123456789abcdef"[v % base]; v /= base; } while (v);
        while (n) say_char(b[--n]);
    }
    __builtin_va_end(ap);
    if (con) text_screen_draw();
}

// A crash: say what happened and where, then stop (there's nothing to go back to).
static void crashed(u64 *frame) {
    static const char *names[32] = { "divide by zero", 0, 0, 0, 0, 0, "invalid instruction", 0, "double fault",
                                     0, 0, 0, "stack fault", "general protection fault", "page fault" };
    u64 cr2;
    __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    const char *what = frame[0] < 32 && names[frame[0]] ? names[frame[0]] : "CPU exception";
    say("\n\nTryonOS crashed: %s (%d), error %x, at %x", what, (int)frame[0], frame[1], frame[2]);
    if (frame[0] == 14) say(", address %x", cr2);
    say("\nTurn the computer off and on again.\n");
    for (;;) __asm__ volatile("cli; hlt");
}

// ---------------------------------------------------------------- memory
// Free memory is a list of free runs in address order, each starting with its size and the next.
// A block handed out has 16 bytes before it: its whole size and where it really starts.
typedef struct FREE { u64 size; struct FREE *next; } FREE;
static FREE *free_list;
static struct { u64 base, len; u32 type; } ram[64];
static int ram_n;

static void free_run(u64 a, u64 n) {
    if (n < 32) return;
    FREE **pp = &free_list, *prev = 0;
    while (*pp && (u64)*pp < a) { prev = *pp; pp = &(*pp)->next; }
    FREE *f = (FREE *)a;
    f->size = n; f->next = *pp; *pp = f;
    if (f->next && a + f->size == (u64)f->next) { f->size += f->next->size; f->next = f->next->next; }
    if (prev && (u64)prev + prev->size == a) { prev->size += f->size; prev->next = f->next; }
}
void *mem_alloc(u64 n, u64 align) {
    if (align < 16) align = 16;
    n = (n + 15) & ~15ull;
    for (FREE **pp = &free_list; *pp; pp = &(*pp)->next) {
        FREE *f = *pp;
        u64 start = (u64)f, end = start + f->size;
        u64 p = (start + 16 + align - 1) & ~(align - 1);
        if (p + n > end || p + n < p) continue;
        *pp = f->next;
        u64 from = p - 16, to = p + n;
        if (from - start >= 32) free_run(start, from - start); else from = start;
        if (end - to >= 32) free_run(to, end - to); else to = end;
        ((u64 *)(p - 16))[0] = to - from;
        ((u64 *)(p - 16))[1] = from;
        return (void *)p;
    }
    return 0;
}
void mem_free(void *p) { if (p) { u64 *h = (u64 *)p - 2; free_run(h[1], h[0]); } }

// The BIOS's memory map (int 15h E820), or on old BIOSes just how much there is (E801).
static void memory_init(void) {
    u32 next = 0;
    do {
        REGS r = { 0 };
        r.eax = 0xe820; r.edx = 0x534d4150; r.ecx = 24; r.ebx = next; r.es = LOW_SEG; r.edi = 0;
        *(u32 *)(LOW_BUF + 20) = 1;
        bios_int(0x15, &r);
        if (CARRY(r) || r.eax != 0x534d4150) break;
        ram[ram_n].base = *(u64 *)LOW_BUF;
        ram[ram_n].len = *(u64 *)(LOW_BUF + 8);
        ram[ram_n].type = *(u32 *)(LOW_BUF + 16);
        if (ram[ram_n].len) ram_n++;
        next = r.ebx;
    } while (next && ram_n < 64);
    if (!ram_n) {
        REGS r = { 0 };
        r.eax = 0xe801;
        bios_int(0x15, &r);
        if (!CARRY(r)) {
            u32 low = r.eax & 0xffff ? r.eax & 0xffff : r.ecx & 0xffff;
            u32 high = r.ebx & 0xffff ? r.ebx & 0xffff : r.edx & 0xffff;
            ram[ram_n++] = (typeof(ram[0])){ 0x100000, (u64)low * 1024, 1 };
            if (high) ram[ram_n++] = (typeof(ram[0])){ 0x1000000, (u64)high * 65536, 1 };
        }
    }
    for (int i = 0; i < ram_n; i++) {           // free: RAM from 2 MB up (below: us, page tables), to 64 GB
        if (ram[i].type != 1) continue;
        u64 a = ram[i].base, b = ram[i].base + ram[i].len;
        if (a < 0x200000) a = 0x200000;
        if (b > (64ull << 30)) b = 64ull << 30;
        a = (a + 4095) & ~4095ull; b &= ~4095ull;
        if (b > a) free_run(a, b - a);
    }
}

static EFI_STATUS get_memory_map(UINTN *size, void *map, UINTN *key, UINTN *dsize, u32 *version) {
    UINTN need = 0;
    MEMORY_DESCRIPTOR *out = map;
    int count = 0, room = (int)(*size / sizeof(MEMORY_DESCRIPTOR));
    for (int pass = 0; pass < 2; pass++) {      // first count, then fill in
        count = 0;
        for (int i = 0; i < ram_n; i++) {
            u64 a = ram[i].base & ~4095ull, b = (ram[i].base + ram[i].len) & ~4095ull;
            if (b <= a) continue;
            if (ram[i].type != 1) {
                u32 t = ram[i].type == 3 ? 9 : ram[i].type == 4 ? 10 : 0;
                if (pass && count < room) out[count] = (MEMORY_DESCRIPTOR){ t, a, 0, (b - a) / 4096, 0 };
                count++;
                continue;
            }
            u64 at = a;                         // RAM: free runs are type 7, the rest in use (2)
            for (FREE *f = free_list; f; f = f->next) {
                u64 fa = ((u64)f + 4095) & ~4095ull, fb = ((u64)f + f->size) & ~4095ull;
                if (fb <= at || fa >= b || fb <= fa) continue;
                if (fa < at) fa = at;
                if (fb > b) fb = b;
                if (fa > at) { if (pass && count < room) out[count] = (MEMORY_DESCRIPTOR){ 2, at, 0, (fa - at) / 4096, 0 }; count++; }
                if (pass && count < room) out[count] = (MEMORY_DESCRIPTOR){ 7, fa, 0, (fb - fa) / 4096, 0 };
                count++;
                at = fb;
            }
            if (at < b) { if (pass && count < room) out[count] = (MEMORY_DESCRIPTOR){ 2, at, 0, (b - at) / 4096, 0 }; count++; }
        }
        need = (UINTN)count * sizeof(MEMORY_DESCRIPTOR);
        if (!pass && (*size < need || !map)) { *size = need; if (dsize) *dsize = sizeof(MEMORY_DESCRIPTOR); return TOO_SMALL; }
    }
    *size = need;
    if (key) *key = 1;
    if (dsize) *dsize = sizeof(MEMORY_DESCRIPTOR);
    if (version) *version = 1;
    return 0;
}

static EFI_STATUS allocate_pool(u32 type, UINTN n, void **p) { (void)type; *p = mem_alloc(n, 16); return *p ? 0 : NO_MEMORY; }
static EFI_STATUS free_pool(void *p) { mem_free(p); return 0; }
static EFI_STATUS allocate_pages(u32 how, u32 type, UINTN pages, u64 *addr) {
    (void)type;
    if (how == 2) return NOT_FOUND;             // "at this address": not offered
    void *p = mem_alloc(pages * 4096, 4096);
    if (!p) return NO_MEMORY;
    if (how == 1 && (u64)p + pages * 4096 - 1 > *addr) { mem_free(p); return NO_MEMORY; }
    *addr = (u64)p;
    return 0;
}
static EFI_STATUS free_pages(u64 addr, UINTN pages) { (void)pages; mem_free((void *)addr); return 0; }

// ---------------------------------------------------------------- the screen (GOP)
static GOP gop;
static GOP_MODE gop_mode;
static GOP_MODE_INFO gop_info, query_info;
static void mode_info(int m, GOP_MODE_INFO *i) {
    SCREEN_MODE *s = &display->mode[m];
    *i = (GOP_MODE_INFO){ 0, s->width, s->height, 1 /* blue green red */, { 0, 0, 0, 0 }, s->pitch };
}
static void gop_update(void) {
    int m = display->now;
    mode_info(m, &gop_info);
    gop_mode = (GOP_MODE){ (u32)display->modes, (u32)m, &gop_info, sizeof gop_info, display->mode[m].fb,
                           (UINTN)display->mode[m].pitch * 4 * display->mode[m].height };
}
static EFI_STATUS gop_query(GOP *g, u32 m, UINTN *size, GOP_MODE_INFO **info) {
    (void)g;
    if ((int)m >= display->modes) return UNSUPPORTED;
    mode_info((int)m, &query_info);
    *size = sizeof query_info; *info = &query_info;
    return 0;
}
static EFI_STATUS gop_set(GOP *g, u32 m) {
    (void)g;
    if ((int)m >= display->modes || !display->set_mode(display, (int)m)) return UNSUPPORTED;
    gop_update();
    text_screen_resize();
    return 0;
}
static EFI_STATUS gop_blt(GOP *g, void *pic, u32 op, UINTN sx, UINTN sy, UINTN dx, UINTN dy, UINTN w, UINTN h, UINTN delta) {
    (void)g;
    text_screen_draw();                         // text first, so it doesn't land on the picture later
    SCREEN_MODE *s = &display->mode[display->now];
    u32 *fb = (u32 *)s->fb, *p = pic;
    if (!delta) delta = w * 4;
    UINTN pitch = delta / 4;
    UINTN vx = op == 1 ? sx : dx, vy = op == 1 ? sy : dy;           // the part of the screen
    if (vx + w > s->width || vy + h > s->height) return UNSUPPORTED;
    if (op == 3 && (sx + w > s->width || sy + h > s->height)) return UNSUPPORTED;
    for (UINTN r = 0; r < h; r++) {
        u32 *screen = fb + (vy + r) * s->pitch + vx;
        if (op == 0) for (UINTN c = 0; c < w; c++) screen[c] = p[0];
        else if (op == 1) memcpy(p + (dy + r) * pitch + dx, screen, w * 4);
        else if (op == 2) memcpy(screen, p + (sy + r) * pitch + sx, w * 4);
        else if (op == 3) memmove(fb + (dy + r) * s->pitch + dx, fb + (sy + r) * s->pitch + sx, w * 4);
        else return UNSUPPORTED;
    }
    if (op == 3 && dy > sy) {                   // copying down: rows overlap the other way
        for (UINTN r = h; r-- > 0; ) memmove(fb + (dy + r) * s->pitch + dx, fb + (sy + r) * s->pitch + sx, w * 4);
    }
    return 0;
}

// ---------------------------------------------------------------- keyboard and events
static int key_event, other_event;
static TEXT_IN conin;
static EFI_STATUS read_key(TEXT_IN *t, INPUT_KEY *k) {
    (void)t;
    text_screen_draw();
    return kb->read(kb, k) ? 0 : NOT_READY;
}
static EFI_STATUS reset_in(TEXT_IN *t, u8 x) { (void)t; (void)x; return 0; }
static EFI_STATUS create_event(u32 type, UINTN tpl, void *fn, void *ctx, EFI_EVENT *e) {
    (void)type; (void)tpl; (void)fn; (void)ctx;
    *e = &other_event;
    return 0;
}
static EFI_STATUS wait_for_event(UINTN n, EFI_EVENT *events, UINTN *index) {
    (void)n;
    if (index) *index = 0;
    if (events[0] == &key_event) { text_screen_draw(); kb->wait(kb); }
    return 0;
}
static EFI_STATUS close_event(EFI_EVENT e) { (void)e; return 0; }
static EFI_STATUS check_event(EFI_EVENT e) { (void)e; return NOT_READY; }
static EFI_STATUS stall(UINTN us) { text_screen_draw(); stall_us(us); return 0; }
static EFI_STATUS watchdog(UINTN a, u64 b, UINTN c, CHAR16 *d) { (void)a; (void)b; (void)c; (void)d; return 0; }
static EFI_STATUS get_time(EFI_TIME *t, void *caps) { (void)caps; return clock->get(t) ? 0 : UNSUPPORTED; }
static void reset_system(u32 type, EFI_STATUS s, UINTN n, void *d) {
    (void)s; (void)n; (void)d;
    text_screen_draw();
    if (type == 2) {
        power->off();
        say("\nIt's now safe to turn off the computer.\n");
        for (;;) __asm__ volatile("cli; hlt");
    }
    power->restart();
}

// ---------------------------------------------------------------- programs (PE files)
typedef struct {
    u32 magic;
    LOADED_IMAGE li;
    u8 *base;
    EFI_STATUS (*entry)(EFI_HANDLE, SYSTEM_TABLE *);
} IMAGE;
#define IMAGE_MAGIC 0x45474d49
static int disk_handle, conin_handle, conout_handle;
static SYSTEM_TABLE st;

static EFI_STATUS load_image(u8 policy, EFI_HANDLE parent, void *path, void *src, UINTN size, EFI_HANDLE *out) {
    (void)policy; (void)path;
    u8 *f = src;
    if (!f || size < 0x200 || f[0] != 'M' || f[1] != 'Z') return LOAD_ERROR;
    u32 pe = *(u32 *)(f + 0x3c);
    if (pe + 264 > size || *(u32 *)(f + pe) != 0x4550 || *(u16 *)(f + pe + 4) != 0x8664) return LOAD_ERROR;
    u8 *opt = f + pe + 24;
    if (*(u16 *)opt != 0x20b) return LOAD_ERROR;       // PE32+ (64-bit)
    u32 image_size = *(u32 *)(opt + 56), headers = *(u32 *)(opt + 60);
    u64 want_base = *(u64 *)(opt + 24);
    u8 *base = mem_alloc(image_size, 4096);
    if (!base) return NO_MEMORY;
    memset(base, 0, image_size);
    memcpy(base, f, headers < size ? headers : size);
    int sections = *(u16 *)(f + pe + 6);
    u8 *sh = opt + *(u16 *)(f + pe + 20);
    for (int i = 0; i < sections; i++, sh += 40) {
        u32 vsize = *(u32 *)(sh + 8), va = *(u32 *)(sh + 12), raw = *(u32 *)(sh + 16), at = *(u32 *)(sh + 20);
        u32 n = raw < vsize ? raw : vsize;
        if (va + n > image_size || at + n > size) { mem_free(base); return LOAD_ERROR; }
        memcpy(base + va, f + at, n);
    }
    u64 delta = (u64)base - want_base;              // fix the addresses inside it for where it landed
    u32 rva = *(u32 *)(opt + 152), rsize = *(u32 *)(opt + 156);
    for (u32 o = 0; delta && o + 8 <= rsize; ) {
        u32 page = *(u32 *)(base + rva + o), len = *(u32 *)(base + rva + o + 4);
        if (len < 8) break;
        for (u32 k = 8; k + 2 <= len; k += 2) {
            u16 e = *(u16 *)(base + rva + o + k);
            if (e >> 12 == 10) *(u64 *)(base + page + (e & 0xfff)) += delta;
            else if (e >> 12 == 3) *(u32 *)(base + page + (e & 0xfff)) += (u32)delta;
        }
        o += len;
    }
    IMAGE *img = mem_alloc(sizeof(IMAGE), 16);
    if (!img) { mem_free(base); return NO_MEMORY; }
    memset(img, 0, sizeof *img);
    img->magic = IMAGE_MAGIC;
    img->base = base;
    img->entry = (void *)(base + *(u32 *)(opt + 16));
    int app = *(u16 *)(opt + 68) == 10;         // the PE subsystem: 10 an app, 11 a boot services driver
    img->li = (LOADED_IMAGE){ 0x1000, parent, &st, &disk_handle, 0, 0, 0, 0, (void *)base, 0, app ? 1 : 3, app ? 2 : 4, 0 };
    *out = img;
    return 0;
}
static EFI_STATUS start_image(EFI_HANDLE h, UINTN *n, CHAR16 **data) {
    (void)n; (void)data;
    IMAGE *img = h;
    if (!img || img->magic != IMAGE_MAGIC) return UNSUPPORTED;
    EFI_STATUS s = img->entry(h, &st);
    img->magic = 0;                             // a program is done when it returns: free it
    mem_free(img->base);
    mem_free(img);
    return s;
}

static EFI_GUID LOADED_IMAGE_ID = { 0x5b1b31a1, 0x9562, 0x11d2, { 0x8e, 0x3f, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } };
static EFI_GUID FS_ID           = { 0x964e5b22, 0x6459, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } };
static EFI_GUID GOP_ID          = { 0x9042a9de, 0x23dc, 0x4a38, { 0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a } };
static int guid_is(EFI_GUID *a, EFI_GUID *b) { const u8 *x = (u8 *)a, *y = (u8 *)b; for (int i = 0; i < 16; i++) if (x[i] != y[i]) return 0; return 1; }

// The whole disk as UEFI's Block I/O, for lib.c to find the exFAT partition on (TryonOS's /).
static EFI_GUID BLOCK_IO_ID = { 0x964e5b21, 0x6459, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } };
typedef struct { u32 MediaId; u8 Removable, Present, LogicalPartition, ReadOnly, WriteCaching; u32 BlockSize, IoAlign; u64 LastBlock; } BLOCK_MEDIA;
typedef struct BLOCK_IO {
    u64 Revision; BLOCK_MEDIA *Media; void *Reset;
    EFI_STATUS (*ReadBlocks)(struct BLOCK_IO *, u32 media, u64 lba, UINTN size, void *buf);
    EFI_STATUS (*WriteBlocks)(struct BLOCK_IO *, u32 media, u64 lba, UINTN size, void *buf);
    void *FlushBlocks;
} BLOCK_IO;
static BLOCK *disk;
static BLOCK_MEDIA media;
static EFI_STATUS blocks(u64 lba, UINTN n, u8 *p, int write) {
    if (n % 512) return UNSUPPORTED;
    while (n) {
        u32 c = n / 512 > 0x8000 ? 0x8000 : (u32)(n / 512);
        if (!(write ? disk->write(disk, lba, c, p) : disk->read(disk, lba, c, p))) return 0x8000000000000007ULL;   // a device error
        lba += c; p += (u64)c * 512; n -= (u64)c * 512;
    }
    return 0;
}
static EFI_STATUS read_blocks(BLOCK_IO *b, u32 id, u64 lba, UINTN n, void *buf) { (void)b; (void)id; return blocks(lba, n, buf, 0); }
static EFI_STATUS write_blocks(BLOCK_IO *b, u32 id, u64 lba, UINTN n, void *buf) { (void)b; (void)id; return blocks(lba, n, buf, 1); }
static BLOCK_IO blockio = { 0x10000, &media, 0, read_blocks, write_blocks, 0 };
static EFI_STATUS locate_handle_buffer(u32 how, EFI_GUID *g, void *key, UINTN *n, EFI_HANDLE **out) {
    (void)key;
    if (how != 2 || !guid_is(g, &BLOCK_IO_ID) || !(*out = mem_alloc(sizeof(EFI_HANDLE), 16))) return NOT_FOUND;
    (*out)[0] = &disk_handle;
    *n = 1;
    return 0;
}

static EFI_STATUS handle_protocol(EFI_HANDLE h, EFI_GUID *g, void **out) {
    if (guid_is(g, &BLOCK_IO_ID) && h == &disk_handle) { *out = &blockio; return 0; }
    if (guid_is(g, &LOADED_IMAGE_ID) && h && h != &disk_handle && h != &conin_handle && h != &conout_handle &&
        ((IMAGE *)h)->magic == IMAGE_MAGIC) { *out = &((IMAGE *)h)->li; return 0; }
    if (guid_is(g, &FS_ID) && h == &disk_handle) { *out = fs; return 0; }
    if (guid_is(g, &GOP_ID) && h == &conout_handle) { *out = &gop; return 0; }
    return UNSUPPORTED;
}
static EFI_STATUS locate_protocol(EFI_GUID *g, void *reg, void **out) {
    (void)reg;
    if (guid_is(g, &GOP_ID)) { text_screen_draw(); *out = &gop; return 0; }
    if (guid_is(g, &FS_ID)) { *out = fs; return 0; }
    return NOT_FOUND;
}

static EFI_STATUS unsupported(void) { return UNSUPPORTED; }

// ---------------------------------------------------------------- start
static BOOT_SERVICES bs;
// Configuration tables: what one program leaves for the next (lib.c's list of big blocks,
// the GPU's state). A few, kept in st.
static struct { EFI_GUID guid; void *table; } tables[8];
static int same_guid(const EFI_GUID *a, const EFI_GUID *b) {
    const u8 *x = (const u8 *)a, *y = (const u8 *)b;
    for (int i = 0; i < 16; i++) if (x[i] != y[i]) return 0;
    return 1;
}
static EFI_STATUS install_table(EFI_GUID *id, void *table) {
    UINTN i = 0;
    while (i < st.NumberOfTableEntries && !same_guid(&tables[i].guid, id)) i++;
    if (i == st.NumberOfTableEntries) { if (i == 8) return 0x8000000000000009ull; st.NumberOfTableEntries++; }
    tables[i].guid = *id; tables[i].table = table;
    return 0;
}
static RUNTIME_SERVICES rt;

__attribute__((noreturn)) static void stop(const char *why) {
    say("\nTryonOS: %s\n", why);
    for (;;) __asm__ volatile("cli; hlt");
}

static void zero_bss(void) {                    // the parts of us not in the file start as zeros
    u8 *me = (u8 *)0x10000;
    u32 pe = *(u32 *)(me + 0x3c);
    int sections = *(u16 *)(me + pe + 6);
    u8 *sh = me + pe + 24 + *(u16 *)(me + pe + 20);
    for (int i = 0; i < sections; i++, sh += 40) {
        u32 vsize = *(u32 *)(sh + 8), va = *(u32 *)(sh + 12), raw = *(u32 *)(sh + 16);
        for (u32 k = raw; k < vsize; k++) me[va + k] = 0;
    }
}

EFI_STATUS bridge_main(BOOTINFO *b) {
    zero_bss();
    bi = b;
    static u8 idt[32 * 16];                     // crashes come to crashed()
    for (int i = 0; i < 32; i++) {
        u64 a = b->isr[i];
        u8 *e = idt + i * 16;
        *(u16 *)e = (u16)a; *(u16 *)(e + 2) = 0x18; e[4] = 0; e[5] = 0x8e;
        *(u16 *)(e + 6) = (u16)(a >> 16); *(u32 *)(e + 8) = (u32)(a >> 32); *(u32 *)(e + 12) = 0;
    }
    *(u16 *)b->idtr = sizeof idt - 1;
    *(u64 *)(b->idtr + 2) = (u64)idt;
    __asm__ volatile("lidt (%0)" :: "r"(b->idtr));
    b->exc_handler = crashed;

    memory_init();
    timer_init();
    static u8 font[4096];                       // the BIOS's 8x16 font, for our text screen
    REGS r = { 0 };
    r.eax = 0x1130; r.ebx = 0x0600;
    bios_int(0x10, &r);
    memcpy(font, (u8 *)(u64)(r.es * 16u + (r.ebp & 0xffff)), sizeof font);

    display = vbe_display();
    if (!display) stop("this PC's video card has no VESA modes with 32-bit pixels");
    con = text_screen(display, font);
    clock = cmos_clock();
    kb = bios_keyboard();
    power = apm_power();
    disk = bios_disk(b->drive);
    media = (BLOCK_MEDIA){ 0, 0, 1, 0, 0, 0, 512, 0, disk->sectors ? disk->sectors - 1 : 0 };
    fs = fat_mount(disk, clock);
    if (!fs) stop("no FAT32 partition on the disk we started from");

    gop = (GOP){ (void *)gop_query, (void *)gop_set, gop_blt, &gop_mode };
    gop_update();
    conin = (TEXT_IN){ reset_in, read_key, &key_event };

    void **slots = (void **)&bs.RaiseTPL;       // everything we don't do: "unsupported"
    for (u64 i = 0; i < (sizeof bs - sizeof bs.Hdr) / 8; i++) slots[i] = (void *)unsupported;
    bs.Hdr = (TABLE_HEADER){ 0x56524553544f4f42ULL, (2 << 16) | 70, sizeof bs, 0, 0 };
    bs.AllocatePages = allocate_pages; bs.FreePages = free_pages; bs.GetMemoryMap = get_memory_map;
    bs.AllocatePool = allocate_pool; bs.FreePool = free_pool;
    bs.CreateEvent = create_event; bs.WaitForEvent = wait_for_event; bs.CloseEvent = close_event; bs.CheckEvent = check_event;
    bs.HandleProtocol = handle_protocol; bs.LocateProtocol = locate_protocol;
    bs.LocateHandleBuffer = locate_handle_buffer;
    bs.LoadImage = load_image; bs.StartImage = start_image;
    bs.Stall = stall; bs.SetWatchdogTimer = watchdog;
    bs.InstallConfigurationTable = install_table;
    slots = (void **)&rt.GetTime;
    for (u64 i = 0; i < (sizeof rt - sizeof rt.Hdr) / 8; i++) slots[i] = (void *)unsupported;
    rt.Hdr = (TABLE_HEADER){ 0x56524553544e5552ULL, (2 << 16) | 70, sizeof rt, 0, 0 };
    rt.GetTime = get_time; rt.ResetSystem = reset_system;
    static CHAR16 vendor[] = L"TryonOS BIOS bridge";
    st = (SYSTEM_TABLE){ { 0x5453595320494249ULL, (2 << 16) | 70, sizeof st, 0, 0 }, vendor, 1,
                         &conin_handle, &conin, &conout_handle, con, &conout_handle, con, &rt, &bs,
                         0, (void *)tables };

    // Start the TryonOS shell from the disk, as UEFI firmware would.
    FILE *root, *f;
    if (ERR(fs->OpenVolume(fs, &root)) || ERR(root->Open(root, &f, L"\\EFI\\BOOT\\BOOTX64.EFI", MODE_READ, 0)))
        stop("can't find \\EFI\\BOOT\\BOOTX64.EFI on the disk");
    UINTN n = 8 << 20;
    u8 *file = mem_alloc(n, 16);
    if (!file || ERR(f->Read(f, &n, file))) stop("can't read \\EFI\\BOOT\\BOOTX64.EFI");
    f->Close(f);
    root->Close(root);
    EFI_HANDLE shell;
    if (ERR(load_image(0, 0, 0, file, n, &shell))) stop("\\EFI\\BOOT\\BOOTX64.EFI isn't a 64-bit UEFI program");
    mem_free(file);
    start_image(shell, 0, 0);
    stop("the shell ended");
    return 0;
}
