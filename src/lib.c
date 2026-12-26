#include "lib.h"

SYSTEM_TABLE *ST;
BOOT_SERVICES *BS;
EFI_HANDLE IMAGE, BOOTDEV;
FILE *vol;
char cwd[400];
char args[400];

static TEXT_IN_EX *kbx;      // extended keyboard (reports Ctrl), if the firmware has it
static TASK_SERVICE *tsk;    // the terminals (src/tasks.c), if the shell made them
static int turn_in_time;     // time_us may hand over a turn (a program; not the shell itself)
void flush(void);

EFI_GUID LOADED_IMAGE_GUID = {0x5b1b31a1, 0x9562, 0x11d2, {0x8e, 0x3f, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}};
static EFI_GUID FS_GUID           = {0x964e5b22, 0x6459, 0x11d2, {0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}};
static EFI_GUID FILE_INFO_GUID    = {0x09576e92, 0x6d3f, 0x11d2, {0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}};
static EFI_GUID TEXT_IN_EX_GUID   = {0xdd9e7534, 0x7762, 0x4698, {0x8c, 0x14, 0xf5, 0x85, 0x17, 0xa6, 0x25, 0xaa}};

// ---------------------------------------------------------------- the stick's file systems
// A stick is one FAT32 partition (as it always was), or two (make usb-format): a small FAT32 one
// that PCs boot from, then an exFAT one with everything else, because FAT32 can't hold a file
// over 4 GB. Then exFAT (src/exfat.c, through Block I/O) is the top, /, and the FAT32 partition
// shows up as /boot. Big things go in /data, a folder each: /data/models, /data/wikipedia.
// vol, the top every program opens files through, is our own FILE that does this; and /models
// means /data/models when that's there, so programs that load models needn't know.
#include "exfat.c"
static u32 exfat_now(void) {
    EFI_TIME t;
    if (ERR(ST->RuntimeServices->GetTime(&t, 0)) || t.Year < 1980) return 0;
    return (u32)(t.Year - 1980) << 25 | (u32)t.Month << 21 | (u32)t.Day << 16 | (u32)t.Hour << 11 | (u32)t.Minute << 5 | t.Second / 2;
}

static EFI_GUID BLOCK_IO_GUID    = {0x964e5b21, 0x6459, 0x11d2, {0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}};
static EFI_GUID DEVICE_PATH_GUID = {0x09576e91, 0x6d3f, 0x11d2, {0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}};
typedef struct { u32 MediaId; u8 Removable, Present, LogicalPartition, ReadOnly, WriteCaching; u32 BlockSize, IoAlign; u64 LastBlock; } BLOCK_MEDIA;
typedef struct BLOCK_IO {
    u64 Revision; BLOCK_MEDIA *Media; void *Reset;
    EFI_STATUS (*ReadBlocks)(struct BLOCK_IO *, u32 media, u64 lba, UINTN size, void *buf);
    EFI_STATUS (*WriteBlocks)(struct BLOCK_IO *, u32 media, u64 lba, UINTN size, void *buf);
    EFI_STATUS (*FlushBlocks)(struct BLOCK_IO *);
} BLOCK_IO;

// 512-byte sectors to or from a disk: straight when the disk allows, else through an aligned
// buffer (disks with 4 KB blocks: a part block written is read first; or ones that need
// aligned memory).
static int disk_io(void *ctx, u64 lba, u32 count, void *buf, int write) {
    BLOCK_IO *b = ctx;
    u32 bs = b->Media->BlockSize, al = b->Media->IoAlign, id = b->Media->MediaId;
    if (write && b->Media->ReadOnly) return 0;
    if (bs == 512 && (al <= 1 || ((u64)buf & (al - 1)) == 0))
        return !ERR(write ? b->WriteBlocks(b, id, lba, (UINTN)count * 512, buf) : b->ReadBlocks(b, id, lba, (UINTN)count * 512, buf));
    static u8 *bounce;
    if (bs > 65536 || bs < 512) return 0;
    if (!bounce && !(bounce = malloc(65536 + 4096))) return 0;
    u8 *bb = (u8 *)(((u64)bounce + 4095) & ~4095ull), *at_buf = buf;
    u64 at = lba * 512, left = (u64)count * 512;
    while (left) {
        u64 blk = at / bs, in = at % bs, nblk = (in + left + bs - 1) / bs;
        if (nblk * bs > 65536) nblk = 65536 / bs;
        u64 k = nblk * bs - in;
        if (k > left) k = left;
        if ((!write || in || k % bs) && ERR(b->ReadBlocks(b, id, blk, nblk * bs, bb))) return 0;
        if (write) {
            memcpy(bb + in, at_buf, k);
            if (ERR(b->WriteBlocks(b, id, blk, nblk * bs, bb))) return 0;
        } else memcpy(at_buf, bb + in, k);
        at_buf += k; at += k; left -= k;
    }
    return 1;
}
// A device path's length in bytes: all of it (to its end node), or without its last node (a
// partition's path without the partition is its disk's).
static UINTN dp_len(const u8 *p, int drop_last) {
    UINTN at = 0, last = 0;
    while (!(p[at] == 0x7f && p[at + 1] == 0xff)) {
        UINTN l = p[at + 2] | p[at + 3] << 8;
        if (l < 4) break;
        last = at; at += l;
    }
    return drop_last ? last : at;
}
// An exFAT partition on the disk we started from, if there is one: its top folder.
static FILE *exfat_on_boot_disk(void) {
    UINTN n = 0;
    EFI_HANDLE *hs = 0;
    FILE *root = 0;
    if (ERR(BS->LocateHandleBuffer(2 /* by protocol */, &BLOCK_IO_GUID, 0, &n, &hs))) return 0;
    u8 *boot = 0;
    BS->HandleProtocol(BOOTDEV, &DEVICE_PATH_GUID, (void **)&boot);
    UINTN bl = boot ? dp_len(boot, 1) : 0;
    for (UINTN i = 0; i < n && !root; i++) {
        BLOCK_IO *b;
        if (ERR(BS->HandleProtocol(hs[i], &BLOCK_IO_GUID, (void **)&b)) || !b->Media->Present) continue;
        u8 *dp = 0;
        BS->HandleProtocol(hs[i], &DEVICE_PATH_GUID, (void **)&dp);
        if (boot && dp) {                               // (the BIOS bridge has one disk and no paths)
            UINTN l = dp_len(dp, b->Media->LogicalPartition);
            int same = l == bl;
            for (UINTN k = 0; same && k < l; k++) same = dp[k] == boot[k];
            if (!same) continue;
        }
        int rw = !b->Media->ReadOnly;
        if (b->Media->LogicalPartition) { root = exfat_mount(disk_io, b, 0, rw); continue; }
        u8 mbr[512];                                    // a whole disk: its MBR's exFAT partitions
        if (!disk_io(b, 0, 1, mbr, 0) || mbr[510] != 0x55 || mbr[511] != 0xaa) continue;
        for (int k = 0; k < 4 && !root; k++)
            if (mbr[446 + k * 16 + 4] == 7) root = exfat_mount(disk_io, b, *(u32 *)(mbr + 446 + k * 16 + 8), rw);
    }
    BS->FreePool(hs);
    return root;
}

// The top: the root file system (inner), plus "boot" when listing it if that's separate.
// Every exFAT file is opened through here, wrapped (top: the top folder itself, which lists
// "boot" too). The wrapper also holds the pane's turn (hold, below) while exFAT works: exFAT's
// own state isn't shared between programs, so another pane mustn't write the disk mid-way.
typedef struct { FILE f; FILE *inner; int listed_boot, top; } TOP;
static FILE *fat_vol, *root_vol;                        // root_vol: exFAT's top, or fat_vol
static TOP top_vol;
static FILE top_proto;
static volatile int no_hold, *hold = &no_hold;          // set: the turn isn't taken (src/tasks.c)
static const CHAR16 *under(const CHAR16 *p, const char *name) {  // \name or \name\...: what's after it
    while (*p == '\\') p++;
    for (; *name; p++, name++) if ((*p | 32) != *name) return 0;
    return *p && *p != '\\' ? 0 : p;
}
static int top_path(const CHAR16 *p) {                  // "", "\", "\." ...
    for (; *p; p++) if (*p != '\\' && !(*p == '.' && (p[1] == 0 || p[1] == '\\'))) return 0;
    return 1;
}
static EFI_STATUS wrap(FILE *f, int top, FILE **out) {
    TOP *t = malloc(sizeof *t);
    if (!t) { f->Close(f); return X_DEVICE_ERROR; }
    t->f = top_proto; t->inner = f; t->listed_boot = 0; t->top = top;
    *out = &t->f;
    return 0;
}
static EFI_STATUS open_in(FILE *self, FILE **out, CHAR16 *path, u64 mode, u64 attr) {
    TOP *me = (TOP *)self;
    FILE *f;
    if (me != &top_vol && !me->top) {                   // (from a folder: exFAT's own)
        EFI_STATUS s = me->inner->Open(me->inner, &f, path, mode, attr);
        return ERR(s) ? s : wrap(f, 0, out);
    }
    const CHAR16 *rest;
    static CHAR16 slash[] = { '\\', 0 };
    if (root_vol != fat_vol && (rest = under(path, "boot")))
        return fat_vol->Open(fat_vol, out, *rest ? (CHAR16 *)rest : slash, mode, attr);
    static int data_models = -1;                        // /models: /data/models, if that's there
    if ((rest = under(path, "models"))) {
        if (data_models < 0) {
            static CHAR16 dm[] = { '\\', 'd', 'a', 't', 'a', '\\', 'm', 'o', 'd', 'e', 'l', 's', 0 };
            FILE *f;
            data_models = !ERR(root_vol->Open(root_vol, &f, dm, MODE_READ, 0));
            if (data_models) f->Close(f);
        }
        if (data_models) {
            CHAR16 p[420] = { '\\', 'd', 'a', 't', 'a', '\\', 'm', 'o', 'd', 'e', 'l', 's', 0 };
            for (int k = 0; rest[k] && k < 400; k++) p[12 + k] = rest[k], p[13 + k] = 0;
            return root_vol->Open(root_vol, out, p, mode, attr);
        }
    }
    EFI_STATUS s = root_vol->Open(root_vol, &f, path, mode, attr);
    if (ERR(s)) return s;
    if (root_vol == fat_vol) { *out = f; return s; }
    return wrap(f, top_path(path), out);
}
static EFI_STATUS top_open(FILE *self, FILE **out, CHAR16 *path, u64 mode, u64 attr) {
    (*hold)++;
    EFI_STATUS s = open_in(self, out, path, mode, attr);
    (*hold)--;
    return s;
}
static EFI_STATUS top_close(FILE *self) {
    TOP *t = (TOP *)self;
    if (t == &top_vol) return 0;
    (*hold)++;
    EFI_STATUS s = t->inner->Close(t->inner);
    free(t);
    (*hold)--;
    return s;
}
static EFI_STATUS top_delete(FILE *self) {
    TOP *t = (TOP *)self;
    if (t == &top_vol || t->top) { top_close(self); return 2; }   // a "warning": the top stays
    (*hold)++;
    EFI_STATUS s = t->inner->Delete(t->inner);
    free(t);
    (*hold)--;
    return s;
}
static EFI_STATUS read_in(TOP *t, UINTN *n, void *buf) {
    UINTN room = *n;
    EFI_STATUS s = t->inner->Read(t->inner, n, buf);
    if (ERR(s) || *n || !t->top || t->listed_boot || root_vol == fat_vol) return s;
    static const CHAR16 name[] = { 'b', 'o', 'o', 't', 0 };
    if (room < 90) { *n = 90; return X_TOO_SMALL; }
    FILE_INFO *i = buf;
    memset(i, 0, 90);
    i->Size = 90; i->Attribute = 0x10;
    for (int k = 0; k < 5; k++) i->Name[k] = name[k];
    t->listed_boot = 1;
    *n = 90;
    return 0;
}
#define HELD(call) do { (*hold)++; EFI_STATUS s_ = (call); (*hold)--; return s_; } while (0)
#define INNER(self) (((TOP *)(self))->inner)
static EFI_STATUS top_read(FILE *self, UINTN *n, void *buf) { HELD(read_in((TOP *)self, n, buf)); }
static EFI_STATUS top_write(FILE *self, UINTN *n, void *buf) { HELD(INNER(self)->Write(INNER(self), n, buf)); }
static EFI_STATUS top_get_pos(FILE *self, u64 *pos) { HELD(((EFI_STATUS (*)(FILE *, u64 *))INNER(self)->GetPosition)(INNER(self), pos)); }
static EFI_STATUS top_set_pos(FILE *self, u64 pos) {
    ((TOP *)self)->listed_boot = 0;
    HELD(((EFI_STATUS (*)(FILE *, u64))INNER(self)->SetPosition)(INNER(self), pos));
}
static EFI_STATUS top_get_info(FILE *self, EFI_GUID *g, UINTN *n, void *buf) { HELD(INNER(self)->GetInfo(INNER(self), g, n, buf)); }
static EFI_STATUS top_set_info(FILE *self, EFI_GUID *g, UINTN n, void *buf) { HELD(INNER(self)->SetInfo(INNER(self), g, n, buf)); }
static EFI_STATUS top_flush(FILE *self) { HELD(INNER(self)->Flush(INNER(self))); }

// ---------------------------------------------------------------- one exFAT for everyone
// exFAT keeps the volume's state (its allocation bitmap, the folders it has read) in memory. With
// every program mounting the stick itself, two panes writing at once would each write from a
// state the other had changed, and could spoil the volume. So the shell mounts it once and
// shares it (files_share, a configuration table); programs and drivers open their files through
// that. Each call runs at TPL_CALLBACK, so a driver's timer (whisperd reading its model) never
// gets into exFAT while a program is half way through something, nor the other way round.
typedef struct { u64 magic; FILE *root; } SHARED_FS;
static EFI_GUID SHARED_FS_ID = { 0x8d3b6a10, 0x5c2e, 0x4f71, { 0x9a, 0x04, 0x2e, 0x6b, 0xd1, 0x73, 0xc8, 0x59 } };
#define SHARED_FS_MAGIC 0x7366646572616873ull
typedef struct { FILE f; FILE *inner; } SH;
static FILE sh_proto;
static UINTN fs_lock(void) {                            // (a timer's code is at TPL_CALLBACK already)
    UINTN t = BS->RaiseTPL(31);
    BS->RestoreTPL(t);
    return t < 8 ? BS->RaiseTPL(8) : t;
}
static void fs_unlock(UINTN t) { if (t < 8) BS->RestoreTPL(t); }
#define LOCKED(call) do { UINTN t_ = fs_lock(); EFI_STATUS s_ = (call); fs_unlock(t_); return s_; } while (0)
#define SHI(self) (((SH *)(self))->inner)
static EFI_STATUS sh_wrap(FILE *f, FILE **out) {
    SH *s = malloc(sizeof *s);
    if (!s) { f->Close(f); return X_DEVICE_ERROR; }
    s->f = sh_proto; s->inner = f;
    *out = &s->f;
    return 0;
}
static EFI_STATUS sh_open_in(FILE *self, FILE **out, CHAR16 *path, u64 mode, u64 attr) {
    FILE *f;
    EFI_STATUS s = SHI(self)->Open(SHI(self), &f, path, mode, attr);
    return ERR(s) ? s : sh_wrap(f, out);
}
static EFI_STATUS sh_close_in(FILE *self) { EFI_STATUS s = SHI(self)->Close(SHI(self)); free(self); return s; }
static EFI_STATUS sh_delete_in(FILE *self) { EFI_STATUS s = SHI(self)->Delete(SHI(self)); free(self); return s; }
static EFI_STATUS sh_open(FILE *self, FILE **out, CHAR16 *path, u64 mode, u64 attr) { LOCKED(sh_open_in(self, out, path, mode, attr)); }
static EFI_STATUS sh_close(FILE *self) { LOCKED(sh_close_in(self)); }
static EFI_STATUS sh_delete(FILE *self) { LOCKED(sh_delete_in(self)); }
static EFI_STATUS sh_read(FILE *self, UINTN *n, void *buf) { LOCKED(SHI(self)->Read(SHI(self), n, buf)); }
static EFI_STATUS sh_write(FILE *self, UINTN *n, void *buf) { LOCKED(SHI(self)->Write(SHI(self), n, buf)); }
static EFI_STATUS sh_get_pos(FILE *self, u64 *pos) { LOCKED(((EFI_STATUS (*)(FILE *, u64 *))SHI(self)->GetPosition)(SHI(self), pos)); }
static EFI_STATUS sh_set_pos(FILE *self, u64 pos) { LOCKED(((EFI_STATUS (*)(FILE *, u64))SHI(self)->SetPosition)(SHI(self), pos)); }
static EFI_STATUS sh_get_info(FILE *self, EFI_GUID *g, UINTN *n, void *buf) { LOCKED(SHI(self)->GetInfo(SHI(self), g, n, buf)); }
static EFI_STATUS sh_set_info(FILE *self, EFI_GUID *g, UINTN n, void *buf) { LOCKED(SHI(self)->SetInfo(SHI(self), g, n, buf)); }
static EFI_STATUS sh_flush(FILE *self) { LOCKED(SHI(self)->Flush(SHI(self))); }
// The shell, once: share its exFAT (if the stick has one), and use it that way itself
void files_share(void) {
    static SHARED_FS shared;
    static CHAR16 top[] = { '\\', 0 };
    if (root_vol == fat_vol || config_table(&SHARED_FS_ID)) return;
    sh_proto = (FILE){ 0x10000, sh_open, sh_close, sh_delete, sh_read, sh_write, (void *)sh_get_pos,
                       (void *)sh_set_pos, sh_get_info, sh_set_info, sh_flush };
    FILE *root, *mine;
    if (ERR(sh_wrap(root_vol, &root))) return;
    shared.magic = SHARED_FS_MAGIC; shared.root = root;
    if (ERR(BS->InstallConfigurationTable(&SHARED_FS_ID, &shared))) return;
    if (!ERR(root->Open(root, &mine, top, MODE_READ, 0))) root_vol = top_vol.inner = mine;
}
static FILE *shared_exfat(void) {                       // a top folder of its own on the shell's exFAT
    static CHAR16 top[] = { '\\', 0 };
    SHARED_FS *s = config_table(&SHARED_FS_ID);
    FILE *f;
    if (!s || s->magic != SHARED_FS_MAGIC || ERR(s->root->Open(s->root, &f, top, MODE_READ, 0))) return 0;
    return f;
}

// ---------------------------------------------------------------- start-up
int lib_init(EFI_HANDLE image, SYSTEM_TABLE *st) {
    ST = st; BS = st->BootServices; IMAGE = image;
    BS->SetWatchdogTimer(0, 0, 0, 0);       // otherwise the firmware resets the PC after 5 minutes
    BS->HandleProtocol(st->ConsoleInHandle, &TEXT_IN_EX_GUID, (void **)&kbx);
    LOADED_IMAGE *li; FS *fs;
    if (ERR(BS->HandleProtocol(image, &LOADED_IMAGE_GUID, (void **)&li))) return 0;
    BOOTDEV = li->DeviceHandle;
    if (ERR(BS->HandleProtocol(BOOTDEV, &FS_GUID, (void **)&fs)) || ERR(fs->OpenVolume(fs, &fat_vol))) return 0;
    top_proto = (FILE){ 0x10000, top_open, top_close, top_delete, top_read, top_write, (void *)top_get_pos,
                        (void *)top_set_pos, top_get_info, top_set_info, top_flush };
    root_vol = fat_vol;                     // exFAT is the top if it's on this stick with TryonOS on it
    FILE *x = shared_exfat(), *bin;         // (the shell's, shared: files_share)
    if (!x) x = exfat_on_boot_disk();
    static CHAR16 bin_path[] = { '\\', 'b', 'i', 'n', 0 };
    if (x && !ERR(x->Open(x, &bin, bin_path, MODE_READ, 0))) { bin->Close(bin); root_vol = x; }
    top_vol = (TOP){ top_proto, root_vol, 0, 1 };
    vol = &top_vol.f;
    // The terminals (src/tasks.c), for an app. A driver (voiced, micd ...) never hands over a
    // turn: other programs call it, and a second call while the first one waits would tangle it.
    static EFI_GUID task_id = TASK_SERVICE_GUID;
    TASK_SERVICE *t = config_table(&task_id);
    if (t && t->magic == TASK_SERVICE_MAGIC && li->ImageCodeType == 1) { tsk = t; turn_in_time = 1; }
    return 1;
}
// ---------------------------------------------------------------- the terminals' turns
TASK_SERVICE *tasks(void) { return tsk; }
void lib_hold(int on) { *hold += on ? 1 : -1; }     // (keys.c: while it reads the keyboard itself)

// ---------------------------------------------------------------- services (lib.h)
// The list is the terminals' (src/tasks.c); a driver finds it itself (its tsk stays 0).
static u64 rdtsc(void);
SERVICE_INFO *services(void) {
    static EFI_GUID id = TASK_SERVICE_GUID;
    TASK_SERVICE *t = tsk ? tsk : config_table(&id);
    return t && t->magic == TASK_SERVICE_MAGIC ? t->svcs : 0;
}
void service_add(const char *name, const char *what, int (*state)(int *), void (*stop)(void), u64 (*mem)(void)) {
    SERVICE_INFO *l = services();
    if (!l) return;
    int i = 0;
    while (i < SERVICES && l[i].name[0] && !seq(l[i].name, name)) i++;
    if (i == SERVICES) return;
    SERVICE_INFO *s = &l[i];
    memset(s, 0, sizeof *s);
    for (int k = 0; name[k] && k < 15; k++) s->name[k] = name[k];
    for (int k = 0; what && what[k] && k < 47; k++) s->what[k] = what[k];
    s->state = state; s->stop = stop; s->mem = mem;
    s->since = rdtsc();
}
SERVICE_INFO *service_find(const char *name) {
    SERVICE_INFO *l = services();
    for (int i = 0; l && i < SERVICES; i++) if (l[i].name[0] && seq(l[i].name, name)) return &l[i];
    return 0;
}
int service_stop(const char *name) {
    SERVICE_INFO *s = service_find(name);
    if (!s) return 0;
    void (*stop)(void) = s->stop;
    s->name[0] = 0;                             // (off the list first: stop may look)
    if (stop) stop();
    return 1;
}
void tasks_found(TASK_SERVICE *t) { tsk = t; turn_in_time = 0; }   // (the shell: not in time_us, which con.c and the sound driver call)
static int in_parallel;                         // (cores are working for us: no turns until they finish)
static int at_app_tpl(void) {                  // TPL_APPLICATION: not in a timer's code
    UINTN tpl = BS->RaiseTPL(31);
    BS->RestoreTPL(tpl);
    return tpl == 4;
}
static void give_turn(void) {
    if (!tsk || !*tsk->due || in_parallel || !at_app_tpl()) return;
    flush();
    tsk->yield();
}
// Killed (ps, kill): the program ends at its next key read, wait or print, as if it had
// returned from efi_main (lib_entry below), or with exit() in a program tcc made (lib_kill_hook).
// Never from time_us: that's called in the middle of things (writing a file, say).
static LIB_JMP kill_jump;
static int kill_ready;
static u64 my_lo, my_hi;                        // this program's code (0: the shell's, never preempted)
int lib_gfx_on;                                 // gfx_start was called (and not gfx_end yet)
#define gfx_on lib_gfx_on
void (*lib_kill_hook)(void);
static void check_killed(void) {
    if (!tsk || !tsk->killed() || in_parallel || !at_app_tpl()) return;
    if (lib_kill_hook) { void (*h)(void) = lib_kill_hook; lib_kill_hook = 0; h(); }
    if (kill_ready) { kill_ready = 0; lib_longjmp(kill_jump, 1); }
}
static void take_turn(void) {
    give_turn();
    check_killed();
}
// What the terminals call (src/tasks.c): its turn was taken and it's killed (ends if it can
// now), or it crashed (ends, from wherever it was: it never returns unless it can't).
static void end_now(int crashed) {
    if (!crashed) { check_killed(); return; }
    *hold = 0; in_parallel = 0;
    if (lib_kill_hook) { void (*h)(void) = lib_kill_hook; lib_kill_hook = 0; h(); }
    if (kill_ready) { kill_ready = 0; lib_longjmp(kill_jump, 1); }
}
#ifdef LIB_ENTRY
// Where programs start (the Makefile's -entry for /bin's programs): efi_main, with a way out
EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st);
EFI_STATUS lib_entry(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (lib_setjmp(kill_jump)) {                // killed: tidied as a program that returns is
        cores_stop();
        if (gfx_on) gfx_end();
        keys_end();
        con_palette(0);
        con_attr(0x0c); print("\n(killed)\n"); con_attr(0x07);
        flush();
        return 0x8000000000000015ull;           // EFI_ABORTED
    }
    kill_ready = 1;
    return efi_main(image, st);
}
#endif

char prog_name[64];
// The shell passes "<cwd>|<arguments>" as the program's load options.
int prog_init(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!lib_init(image, st)) return 0;
    LOADED_IMAGE *li;
    BS->HandleProtocol(image, &LOADED_IMAGE_GUID, (void **)&li);
    cwd[0] = args[0] = 0;
    if (tsk && tsk->code) {                     // its turn may be taken in its own code (src/tasks.c)
        my_lo = (u64)li->ImageBase; my_hi = my_lo + li->ImageSize;
        hold = tsk->code(my_lo, my_hi, end_now);
    }
    CHAR16 *o = li->LoadOptions;
    if (!o) return 1;
    int n = li->LoadOptionsSize / 2, i = 0, j = 0;
    for (; i < n && o[i] && o[i] != '|' && j < (int)sizeof cwd - 1; i++) cwd[j++] = (char)o[i];
    cwd[j] = 0;
    if (i < n && o[i] == '|') {
        i++; j = 0;
        for (; i < n && o[i] && o[i] != 1 && j < (int)sizeof args - 1; i++) args[j++] = (char)o[i];
        args[j] = 0;
        while (j > 0 && args[j - 1] == ' ') args[--j] = 0;
    }
    if (i + 36 <= n && o[i] == 1) {         // pipes: "\1o <where> <how long>" (see run_program)
        output_caught = o[i + 1] == 'o';
        u64 v[2] = { 0, 0 };
        for (int part = 0; part < 2; part++)
            for (int d = 0; d < 16; d++) {
                CHAR16 c = o[i + 3 + part * 17 + d];
                v[part] = v[part] * 16 + (u64)(c <= '9' ? c - '0' : c - 'a' + 10);
            }
        piped = (const char *)(UINTN)v[0];
        piped_len = (UINTN)v[1];
        if (!piped) piped_len = 0;
        i += 36;
        if (i < n && o[i] == 2)                // then "\2<its name>": what argv[0] is
            for (int k = 0; ++i < n && o[i] && k < (int)sizeof prog_name - 1; k++) { prog_name[k] = (char)o[i]; prog_name[k + 1] = 0; }
    }
    return 1;
}

// ---------------------------------------------------------------- memory and strings
void *malloc(UINTN n) {
    void *p;
    return ERR(BS->AllocatePool(2 /* EfiLoaderData */, n ? n : 1, &p)) ? 0 : p;
}
void free(void *p) { if (p) BS->FreePool(p); }
// memset and memcpy use the CPU's string instructions (rep stosb / rep movsb), which modern
// CPUs run many bytes at a time: much faster than a loop for big blocks like a screen.
void *memset(void *d, int c, UINTN n) {
    void *p = d;
    __asm__ volatile("rep stosb" : "+D"(p), "+c"(n) : "a"(c) : "memory");
    return d;
}
void *memcpy(void *d, const void *s, UINTN n) {
    void *a = d;
    __asm__ volatile("rep movsb" : "+D"(a), "+S"(s), "+c"(n) :: "memory");
    return d;
}
void *memmove(void *d, const void *s, UINTN n) {
    u8 *a = d; const u8 *b = s;
    if (a < b) while (n--) *a++ = *b++;
    else { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}
int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
int seq(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
int scmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return (u8)*a - (u8)*b; }
int memeq(const void *a, const void *b, UINTN n) {
    const u8 *x = a, *y = b;
    while (n--) if (*x++ != *y++) return 0;
    return 1;
}
int upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
int sieq(const char *a, const char *b) { while (*a && upper(*a) == upper(*b)) a++, b++; return upper(*a) == upper(*b); }
void scpy(char *d, const char *s) { while ((*d++ = *s++)); }
void scat(char *d, const char *s) { scpy(d + slen(d), s); }

// ---------------------------------------------------------------- console
static CHAR16 obuf[512];
static int olen;

void flush(void) {
    if (!olen) return;
    obuf[olen] = 0;
    ST->ConOut->OutputString(ST->ConOut, obuf);
    olen = 0;
    take_turn();                                // (printing a lot: the other terminals get turns)
}
void putw(CHAR16 c) {
#ifdef KEYBOARD_QEMU_TEST
    if (c < 128) __asm__ volatile("outb %0, $0xe9" :: "a"((u8)c));
#endif
    obuf[olen++] = c;
    if (olen >= 500) flush();
}
void putch(int c) {
    c &= 0xff;
    if (c == '\n') { putw('\r'); putw('\n'); flush(); return; }
    if (c == '\t') {                        // to the next column of 8 (into a pipe: the tab itself)
        if (output_caught) { putw('\t'); return; }
        flush();
        int col = (int)ST->ConOut->Mode->CursorColumn;
        do putw(' '); while (++col % 8);
        return;
    }
    if (c != '\r' && c != '\b' && (c < 32 || c > 126)) c = '?';
    putw((CHAR16)c);
}
void puts_(const char *s) { while (*s) putch(*s++); }

static void putnum(u64 v, int neg, int width, int left) {
    char b[24]; int n = 0;
    do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    if (neg) b[n++] = '-';
    int pad = width - n;
    if (!left) while (pad-- > 0) putch(' ');
    while (n) putch(b[--n]);
    if (left) while (pad-- > 0) putch(' ');
}
void print(const char *f, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, f);
    for (; *f; f++) {
        if (*f != '%') { putch(*f); continue; }
        f++;
        int left = 0, w = 0;
        if (*f == '-') { left = 1; f++; }
        while (*f >= '0' && *f <= '9') w = w * 10 + (*f++ - '0');
        if (*f == 'd') { int v = __builtin_va_arg(ap, int); putnum(v < 0 ? -(i64)v : v, v < 0, w, left); }
        else if (*f == 'u') putnum(__builtin_va_arg(ap, u64), 0, w, left);
        else if (*f == 'c') putch(__builtin_va_arg(ap, int));
        else if (*f == 'x') {                   // (a u64, in hex)
            u64 v = __builtin_va_arg(ap, u64);
            char b[17]; int n = 0;
            do b[n++] = "0123456789abcdef"[v & 15]; while (v >>= 4);
            if (!left) for (int i = n; i < w; i++) putch('0');
            while (n) putch(b[--n]);
        }
        else if (*f == 's' || *f == 'S') {
            const char *s = 0; const CHAR16 *ws = 0; int n = 0;
            if (*f == 's') { s = __builtin_va_arg(ap, const char *); n = slen(s); }
            else { ws = __builtin_va_arg(ap, const CHAR16 *); while (ws[n]) n++; }
            if (!left) for (int i = n; i < w; i++) putch(' ');
            for (int i = 0; i < n; i++) putch(s ? s[i] : (ws[i] > 126 ? '?' : ws[i]));
            if (left) for (int i = n; i < w; i++) putch(' ');
        } else putch(*f);
    }
    __builtin_va_end(ap);
}

void con_attr(int a) { flush(); ST->ConOut->SetAttribute(ST->ConOut, a); }
void con_clear(void) { flush(); ST->ConOut->ClearScreen(ST->ConOut); }
void con_goto(int c, int r) { flush(); ST->ConOut->SetCursorPosition(ST->ConOut, c, r); }
int con_col(void) { flush(); return ST->ConOut->Mode->CursorColumn; }
void con_cursor(int on) { flush(); ST->ConOut->EnableCursor(ST->ConOut, (u8)on); }
int con_palette(const u32 *rgb) {
    static EFI_GUID id = CON_COLOURS_GUID;
    CON_COLOURS *c = config_table(&id);
    if (!c || c->magic != CON_COLOURS_MAGIC) return 0;
    flush();
    memcpy(c->rgb, rgb ? rgb : c->standard, sizeof c->rgb);
    return 1;
}
static CON_PIXELS *con_px(void) {
    static EFI_GUID id = CON_PIXELS_GUID;
    CON_PIXELS *p = config_table(&id);
    return p && p->magic == CON_PIXELS_MAGIC ? p : 0;
}
int con_cell(int *w, int *h) {
    CON_PIXELS *p = con_px();
    if (!p) return 0;
    p->cell(w, h);
    return 1;
}
int con_pixels(int x, int y, const u32 *px, int w, int h, int stride) {
    CON_PIXELS *p = con_px();
    if (!p) return 0;
    flush();
    p->pixels(x, y, px, w, h, stride);
    return 1;
}
void con_hold(int on) {
    CON_PIXELS *p = con_px();
    flush();
    if (p) p->hold(on);
}
void con_size(int *cols, int *rows) {
    UINTN c = 80, r = 25;
    ST->ConOut->QueryMode(ST->ConOut, ST->ConOut->Mode->Mode, &c, &r);
    *cols = (int)c; *rows = (int)r;
}

// ---------------------------------------------------------------- keyboard
void firmware_keys_reset(void) {
    kbx = 0;
    BS->HandleProtocol(ST->ConsoleInHandle, &TEXT_IN_EX_GUID, (void **)&kbx);
    if (kbx) kbx->Reset(kbx, 0);
    if (ST->ConIn) ST->ConIn->Reset(ST->ConIn, 0);
}
// The keyboard as the firmware has it: the next key (-1 none), and the Shift/Ctrl/Alt state
// with it (UEFI's KeyShiftState: 0 if the firmware doesn't say). The terminals (src/tasks.c)
// read through this; programs get their keys from firmware_key.
int firmware_key_ex(u32 *shift) {
    // A game may have disconnected/reconnected a keyboard since our last read.
    // Never retain a pointer to the old firmware driver's protocol allocation.
    kbx = 0;
    BS->HandleProtocol(ST->ConsoleInHandle, &TEXT_IN_EX_GUID, (void **)&kbx);
    KEY_DATA k = {0}; EFI_STATUS s;
    if (kbx) s = kbx->ReadKeyStrokeEx(kbx, &k);
    else s = ST->ConIn->ReadKeyStroke(ST->ConIn, &k.Key);
    *shift = 0;
    if (ERR(s)) return -1;
    if (k.ShiftState & 0x80000000u) *shift = k.ShiftState;
    int c = k.Key.UnicodeChar;
    // Some firmware reports Ctrl+S as 's' plus a Ctrl flag rather than as 19.
    if ((k.ShiftState & 0x80000000u) && (k.ShiftState & 0x0c)) {
        if (c >= 'a' && c <= 'z') c = c - 'a' + 1;
        else if (c >= 'A' && c <= 'Z') c = c - 'A' + 1;
    }
    if (c) return c;
    if (k.Key.ScanCode) return 0x100 + k.Key.ScanCode;
    return -1;                     // a lone modifier key
}
static int want_resize;
void con_resizes(int on) { want_resize = on; }
int firmware_key(void) {        // -1 if no key is waiting
    if (tsk) {                                  // (the keys typed into this terminal)
        take_turn();
        int c = tsk->key();
        return c == K_RESIZE && !want_resize ? -1 : c;
    }
    u32 shift;
    return firmware_key_ex(&shift);
}
int pollkey(void) { flush(); return keys_active() ? keys_read() : firmware_key(); }
int getkey(void) {
    for (;;) {
        flush();
        if (keys_active()) {
            int c = keys_read();
            if (c >= 0) return c;
            take_turn();
            BS->Stall(1000);
            continue;
        }
        int c = firmware_key();
        if (c >= 0) return c;
        if (tsk) { tsk->wait(0, 1); check_killed(); continue; }    // (the others run meanwhile)
        UINTN idx;
        BS->WaitForEvent(1, kbx ? &kbx->WaitForKeyEx : &ST->ConIn->WaitForKey, &idx);
    }
}
int getkey_ms(int ms) {
    static EFI_EVENT timer;
    if (!timer && ERR(BS->CreateEvent(0x80000000 /* timer */, 0, 0, 0, &timer))) timer = 0;
    u64 end = time_us() + (u64)ms * 1000;
    for (;;) {
        flush();
        int c = keys_active() ? keys_read() : firmware_key();
        if (c >= 0) return c;
        u64 now = time_us();
        if (now >= end) return -1;
        if (tsk && !keys_active()) { tsk->wait(end - now, 1); check_killed(); continue; }
        if (keys_active() || !timer) { take_turn(); BS->Stall(1000); continue; }
        ((EFI_STATUS (*)(EFI_EVENT, u32, u64))BS->SetTimer)(timer, 1 /* relative */, (end - now) * 10);
        EFI_EVENT ev[2] = { kbx ? kbx->WaitForKeyEx : ST->ConIn->WaitForKey, timer };
        UINTN idx;
        BS->WaitForEvent(2, ev, &idx);              // resting: a key, or the time's up
    }
}
int readline(char *b, int max) {
    int n = 0;
    for (;;) {
        int c = getkey();
        if (c == '\r' || c == '\n') { putch('\n'); b[n] = 0; return n; }
        if (c == '\b' || c == 127) { if (n) { n--; puts_("\b \b"); } }
        else if (c == CTRL('c')) { puts_("^C\n"); b[0] = 0; return -1; }
        else if (c >= 32 && c <= 126 && n < max - 1) { b[n++] = (char)c; putch(c); }
    }
}

// ---------------------------------------------------------------- big memory
// UEFI doesn't free what a program allocated when it ends, so a program that loads a 9 GB
// model would leave 9 GB behind every time. Big blocks are listed in one list that every
// program shares (found through a UEFI configuration table that the OS makes): when a program
// ends, whatever started it (run, below) frees every block that run listed. Each run has a
// number; the terminals (src/tasks.c) keep one current run each, since their programs take
// turns. Memory that must outlive the program (the GPU's, see drivers/gpu/nvidia) is
// allocated directly instead.
typedef struct { u64 magic; u32 n, cap, next_run, run; struct { u64 addr, pages; u32 run, pad; } e[]; } BIG_LIST;
static EFI_GUID BIG_LIST_ID = { 0x7a1b3c5d, 0x2e4f, 0x4a61, { 0x9b, 0x8c, 0x71, 0x0d, 0x5e, 0x3f, 0x2a, 0x14 } };
enum { BIG_MAGIC = 0x7473696c67696222ull, BIG_CAP = 4000 };

void *config_table(EFI_GUID *id) {
    for (UINTN i = 0; i < ST->NumberOfTableEntries; i++)
        if (memeq(&ST->ConfigurationTable[i].guid, id, sizeof *id)) return ST->ConfigurationTable[i].table;
    return 0;
}
static BIG_LIST *big_list(void) {
    static BIG_LIST *list;
    if (list) return list;
    list = config_table(&BIG_LIST_ID);
    if (list && list->magic == BIG_MAGIC) return list;
    u64 a;                                      // the first program (the OS) makes it
    UINTN pages = (24 + BIG_CAP * 24ull + 4095) / 4096;
    if (ERR(BS->AllocatePages(0, 2, pages, &a))) return list = 0;
    list = (BIG_LIST *)a;
    list->magic = BIG_MAGIC; list->n = 0; list->cap = BIG_CAP; list->next_run = 1; list->run = 0;
    if (ERR(BS->InstallConfigurationTable(&BIG_LIST_ID, list))) { BS->FreePages(a, pages); return list = 0; }
    return list;
}
static u32 *run_now(BIG_LIST *l) { return tsk ? tsk->run_id() : &l->run; }   // the run in progress here
void *alloc_big(UINTN n) { return alloc_big_below(n, 0); }
void *alloc_big_below(UINTN n, u64 limit) {     // limit: it must end below this address (0: anywhere)
    u64 addr = limit - 1;
    UINTN pages = (n + 4095) / 4096;
    if (ERR(BS->AllocatePages(limit ? 1 : 0, 2 /* EfiLoaderData */, pages, &addr))) return 0;
    (*hold)++;                                  // (the list is every program's: not half written)
    BIG_LIST *l = big_list();
    if (l) {
        u32 i = 0;
        while (i < l->n && l->e[i].addr) i++;   // a gap, or the end
        if (i < l->cap) {
            l->e[i].addr = addr; l->e[i].pages = pages; l->e[i].run = *run_now(l);
            if (i == l->n) l->n++;
        }
    }
    (*hold)--;
    return (void *)addr;
}
void free_big(void *p) {
    (*hold)++;
    BIG_LIST *l = big_list();
    for (u32 i = 0; l && i < l->n; i++)
        if (l->e[i].addr == (u64)p) {
            BS->FreePages(l->e[i].addr, l->e[i].pages);
            l->e[i].addr = 0;
            while (l->n && !l->e[l->n - 1].addr) l->n--;
            break;
        }
    (*hold)--;
}
// A run begins: its number is now the current one here (the one before it is returned)
static u32 big_begin(void) {
    BIG_LIST *l = big_list();
    if (!l) return 0;
    u32 *r = run_now(l), before = *r;
    *r = l->next_run++;
    return before;
}
static void big_end(u32 before) {                 // frees every block the run listed
    BIG_LIST *l = big_list();
    if (!l) return;
    (*hold)++;
    u32 *r = run_now(l), run = *r;
    for (u32 i = 0; i < l->n; i++)
        if (l->e[i].addr && l->e[i].run == run) { BS->FreePages(l->e[i].addr, l->e[i].pages); l->e[i].addr = 0; }
    while (l->n && !l->e[l->n - 1].addr) l->n--;
    *r = before;
    (*hold)--;
}

// ---------------------------------------------------------------- time
void sleep_ms(u64 ms) {
    flush();
    if (tsk && !in_parallel) {                  // (the other terminals run meanwhile)
        u64 end = time_us() + ms * 1000, now;
        while ((now = time_us()) < end) { tsk->wait(end - now, 0); check_killed(); }
        return;
    }
    BS->Stall(ms * 1000);
}
// The CPU counts cycles in its time stamp counter. We measure how fast it counts
// against the firmware's Stall the first time we're asked.
static u64 rdtsc(void) { u32 lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); return (u64)hi << 32 | lo; }
static u64 tsc_hz, tsc_start;
u64 time_us(void) {
    if (!tsc_hz) {
        u64 a = rdtsc();
        BS->Stall(10000);
        tsc_hz = (rdtsc() - a) * 100;
        if (!tsc_hz) tsc_hz = 1;
        tsc_start = a;
    }
    if (turn_in_time) give_turn();              // (a program busy working: the other terminals get turns)
    u64 d = rdtsc() - tsc_start;
    return d / tsc_hz * 1000000 + (d % tsc_hz) * 1000000 / tsc_hz;
}
// (Each program's time_us counts from its own start: services keep the TSC instead.)
u64 service_up(const SERVICE_INFO *s) {
    if (!tsc_hz) time_us();
    u64 now = rdtsc();
    return now > s->since ? (now - s->since) / tsc_hz : 0;
}
int get_time(EFI_TIME *t) { return !ERR(ST->RuntimeServices->GetTime(t, 0)) && t->Month >= 1 && t->Month <= 12; }
u64 ticks_ms(void) {
    EFI_TIME t;
    if (ERR(ST->RuntimeServices->GetTime(&t, 0))) return 0;
    return ((t.Hour * 60 + t.Minute) * 60 + t.Second) * 1000ULL + t.Nanosecond / 1000000;
}

// ---------------------------------------------------------------- files
// Paths are the current directory plus a name, from the top of the USB stick.
// The EFI folder is what makes the stick bootable, so nothing may change it.
static CHAR16 wpath[512];
static union { FILE_INFO fi; u8 raw[1024]; } info;

// A name as typed (notes.txt, ../games, games/x.bas, /home/notes.txt) -> its full path from
// the top of the stick, the way the firmware writes it: \home\notes.txt ("" is the top).
// "." is this folder and ".." the one above.
void full_path(const char *name, char *out) {
    if (!name) name = "";
    if (name[0] == '/' || name[0] == '\\') out[0] = 0; else scpy(out, cwd);
    int n = slen(out);
    while (*name) {
        while (*name == '/' || *name == '\\') name++;
        char part[256];
        int k = 0;
        while (*name && *name != '/' && *name != '\\' && k < 255) part[k++] = *name++;
        part[k] = 0;
        if (!k || seq(part, ".")) continue;
        if (seq(part, "..")) { while (n > 0 && out[n - 1] != '\\') n--; if (n) n--; out[n] = 0; continue; }
        if (n + k + 2 < 400) { out[n++] = '\\'; scpy(out + n, part); n += k; }
    }
    out[n] = 0;
}
int valid_path(const char *p) {
    if (!*p) return 0;
    while (*p) {
        char part[256];
        int k = 0;
        while (*p == '/' || *p == '\\') p++;
        while (*p && *p != '/' && *p != '\\' && k < 255) part[k++] = *p++;
        part[k] = 0;
        if (k && !seq(part, ".") && !seq(part, "..") && !valid_name(part)) return 0;
    }
    return 1;
}
CHAR16 *mkpath(const char *name) {
    char p[512];
    full_path(name, p);
    if (!p[0]) scpy(p, "\\");
    int i = 0;
    for (; p[i]; i++) wpath[i] = (u8)p[i];
    wpath[i] = 0;
    return wpath;
}
int is_protected(const char *name) {
    char p[512];
    full_path(name, p);
    for (const char *top = "EFI"; top; top = top[0] == 'E' ? "BOOT" : 0) {   // \EFI, \boot (and all in them)
        int k = 0;
        while (top[k] && upper(p[1 + k]) == top[k]) k++;
        if (p[0] == '\\' && !top[k] && (p[1 + k] == 0 || p[1 + k] == '\\')) return 1;
    }
    return 0;
}
FILE *fopen_(const char *name, u64 mode, u64 attr) {
    FILE *f;
    if ((mode & (MODE_WRITE | MODE_CREATE)) && is_protected(name)) return 0;
    if (ERR(vol->Open(vol, &f, mkpath(name), mode, attr))) return 0;
    return f;
}
FILE_INFO *finfo(FILE *f) {
    UINTN n = sizeof info;
    return ERR(f->GetInfo(f, &FILE_INFO_GUID, &n, &info)) ? 0 : &info.fi;
}
int kind(const char *name) {
    FILE *f = fopen_(name, MODE_READ, 0);
    if (!f) return 0;
    FILE_INFO *i = finfo(f);
    int k = (i && (i->Attribute & ATTR_DIR)) ? 2 : 1;
    f->Close(f);
    return k;
}
int valid_name(const char *n) {
    if (!*n || seq(n, ".") || seq(n, "..")) return 0;
    for (; *n; n++)
        if (*n == '\\' || *n == '/' || *n == ':' || *n == '*' || *n == '?' ||
            *n == '"' || *n == '<' || *n == '>' || *n == '|') return 0;
    return 1;
}
char *read_file(const char *name, UINTN *len) {
    FILE *f = fopen_(name, MODE_READ, 0);
    if (!f) return 0;
    FILE_INFO *i = finfo(f);
    if (!i || (i->Attribute & ATTR_DIR)) { f->Close(f); return 0; }
    UINTN n = i->FileSize;
    char *buf = malloc(n + 1);
    if (buf && ERR(f->Read(f, &n, buf))) { free(buf); buf = 0; }
    f->Close(f);
    if (buf) { buf[n] = 0; *len = n; }
    return buf;
}
int write_file(const char *name, const void *data, UINTN len) {
    FILE *f = fopen_(name, MODE_READ | MODE_WRITE | MODE_CREATE, 0);
    if (!f) return 0;
    UINTN n = len;
    EFI_STATUS s = f->Write(f, &n, (void *)data);
    FILE_INFO *i = finfo(f);            // cut the file off at the new length
    if (i) { i->FileSize = len; f->SetInfo(f, &FILE_INFO_GUID, i->Size, i); }
    f->Flush(f);
    f->Close(f);
    return !ERR(s) && n == len;
}

// Settings files: a line "key value" (or "key=value") each
int conf_get(const char *path, const char *key, char *out, int max) {
    UINTN len;
    char *f = read_file(path, &len);
    int kl = slen(key), found = 0;
    for (UINTN i = 0; f && i < len && !found;) {
        UINTN e = i;
        while (e < len && f[e] != '\n' && f[e] != '\r') e++;
        if (e - i > (UINTN)kl && memeq(f + i, key, (UINTN)kl) && (f[i + kl] == ' ' || f[i + kl] == '=')) {
            int o = 0;
            for (UINTN j = i + kl + 1; j < e && o < max - 1; j++) out[o++] = f[j];
            while (o && out[o - 1] == ' ') o--;
            out[o] = 0;
            found = 1;
        }
        i = e + 1;
    }
    free(f);
    return found;
}
int conf_set(const char *path, const char *key, const char *value) {
    UINTN len;
    char *f = read_file(path, &len), *t = malloc(len + 200);
    if (!t) { free(f); return 0; }
    int kl = slen(key), o = 0, done = 0;
    for (UINTN i = 0; f && i < len;) {
        UINTN e = i;
        while (e < len && f[e] != '\n' && f[e] != '\r') e++;
        if (e > i) {
            if (e - i > (UINTN)kl && memeq(f + i, key, (UINTN)kl) && (f[i + kl] == ' ' || f[i + kl] == '=')) {
                if (!done) { memcpy(t + o, key, (UINTN)kl); o += kl; t[o++] = ' '; for (const char *v = value; *v; v++) t[o++] = *v; t[o++] = '\n'; }
                done = 1;
            } else { memcpy(t + o, f + i, e - i); o += (int)(e - i); t[o++] = '\n'; }
        }
        i = e + 1;
    }
    if (!done) { memcpy(t + o, key, (UINTN)kl); o += kl; t[o++] = ' '; for (const char *v = value; *v; v++) t[o++] = *v; t[o++] = '\n'; }
    int ok = write_file(path, t, (UINTN)o);
    free(f); free(t);
    return ok;
}

// ---------------------------------------------------------------- running programs
// Output capture: while it's on, everything printed (by us, or by a program we started: they
// all print through the same firmware screen) also goes into cap, or only there if quiet.
static char *cap;
static int cap_len, cap_max, cap_quiet;
static EFI_STATUS (*real_output)(TEXT_OUT *, CHAR16 *);
static EFI_STATUS capture_output(TEXT_OUT *o, CHAR16 *s) {
    for (CHAR16 *c = s; *c; c++)
        if (*c != '\r' && cap_len < cap_max - 1) cap[cap_len++] = *c < 128 ? (char)*c : '?';
    return cap_quiet ? 0 : real_output(o, s);
}
int output_caught;
void capture_begin(char *buf, int max, int quiet) {
    flush();
    cap = buf; cap_len = 0; cap_max = max; cap_quiet = quiet;
    real_output = ST->ConOut->OutputString;
    ST->ConOut->OutputString = capture_output;
    if (quiet) output_caught = 1;           // our own pager passes the text straight through
}
int capture_end(void) {
    flush();
    ST->ConOut->OutputString = real_output;
    cap[cap_len] = 0;
    output_caught = 0;
    return cap_len;
}

// Piped input, when the shell gave us some. The text stays in the shell's memory while we run
// (UEFI programs share one address space), so only where it is and how long it is pass along.
const char *piped;
UINTN piped_len;

char *read_input(const char *name, const char *prog, UINTN *len) {
    if (!name[0] && piped) {
        char *t = malloc(piped_len + 1);
        if (!t) { print("%s: not enough memory\n", prog); return 0; }
        memcpy(t, piped, piped_len);
        t[piped_len] = 0;
        *len = piped_len;
        return t;
    }
    if (!name[0]) { print("%s: name a file, or pipe something in: help | %s\n", prog, prog); return 0; }
    if (!valid_path(name)) { print("%s: bad name: %s\n", prog, name); return 0; }
    int k = kind(name);
    if (k != 1) { print(k ? "%s: %s is a folder\n" : "%s: no such file: %s\n", prog, name); return 0; }
    char *t = read_file(name, len);
    if (!t) print("%s: cannot read %s\n", prog, name);
    return t;
}

// Runs a program. With capture, what it prints goes there: only there when quiet (pipes), or
// on the screen as well (run_program's callers, like chat, show what a command printed).
// Programs: a command is /bin/<name>.efi, or /bin/<folder>/<name>.efi for any folder in /bin
// (apps, system, games ...). A few have a second name too, like rm for del.
const char *const program_aliases[][2] = {
    { "rm", "del" }, { "dir", "ls" }, { "edit", "texty" }, { "cls", "clear" }, { "less", "more" },
    { "type", "cat" }, { "rename", "mv" }, { "ren", "mv" }, { "calendar", "cal" }, { "fg", "jobs" }, { "bg", "jobs" },
    { 0, 0 } };
const char *real_name(const char *name) {
    for (int i = 0; program_aliases[i][0]; i++) if (sieq(name, program_aliases[i][0])) return program_aliases[i][1];
    return name;
}
int find_program(const char *name, char *path) {
    int len = slen(name), slash = 0;
    for (const char *c = name; *c; c++) slash |= *c == '/' || *c == '\\';
    if (slash || (len > 4 && sieq(name + len - 4, ".efi"))) {   // a path: ./hello.efi, games/x.efi
        char full[400];
        if (len < 5 || !sieq(name + len - 4, ".efi") || !valid_path(name) || kind(name) != 1) return 0;
        full_path(name, full);
        if (slen(full) > 190) return 0;
        for (int i = 0; (path[i] = full[i] == '\\' ? '/' : full[i]); i++);
        return 1;
    }
    name = real_name(name);
    if (!valid_name(name) || slen(name) > 60) return 0;
    scpy(path, "/bin/"); scat(path, name); scat(path, ".efi");
    if (file_size_abs(path) >= 0) return 1;
    static char dirs[32][64];
    int n = list_dir_abs("/bin", dirs, 32);
    for (int i = 0; i < n; i++) {
        int dot = 0;
        for (char *c = dirs[i]; *c; c++) dot |= *c == '.';
        if (dot) continue;                      // a file (folders here have no dots)
        scpy(path, "/bin/"); scat(path, dirs[i]); scat(path, "/"); scat(path, name); scat(path, ".efi");
        if (file_size_abs(path) >= 0) return 1;
    }
    return 0;
}

static int run(const char *name, const char *a, const char *input, UINTN input_len,
               char *capture, int capture_max, int quiet) {
    char p[200];
    CHAR16 w[200];
    if (!find_program(name, p)) return 0;
    for (int i = 0; (w[i] = (u8)(p[i] == '/' ? '\\' : p[i])); i++);
    FILE *f;
    if (ERR(vol->Open(vol, &f, w, MODE_READ, 0))) return 0;
    FILE_INFO *i = finfo(f);
    if (!i || (i->Attribute & ATTR_DIR)) { f->Close(f); return 0; }
    UINTN n = i->FileSize;
    void *buf = malloc(n);
    if (!buf || ERR(f->Read(f, &n, buf))) { f->Close(f); free(buf); print("%s: cannot read program\n", name); return 1; }
    f->Close(f);

    EFI_HANDLE child;
    EFI_STATUS s = BS->LoadImage(0, IMAGE, 0, buf, n, &child);
    free(buf);
    if (ERR(s)) { print("%s: not a valid program\n", name); return 1; }

    static CHAR16 opts[1500];               // cwd (< 400) | args (< 940) \1 pipe details (36)
    int k = 0;
    for (int j = 0; cwd[j]; j++) opts[k++] = (u8)cwd[j];
    opts[k++] = '|';
    for (int j = 0; a[j] && k < 940; j++) opts[k++] = (u8)a[j];
    // Then, after a 1: o if its output goes into a pipe (else -), and where the piped input
    // is and how long, in hex: "\1o 7f3a2000 1c4". The program reads them in prog_init.
    opts[k++] = 1;
    opts[k++] = capture && quiet ? 'o' : '-';
    for (int part = 0; part < 2; part++) {
        u64 v = part ? (u64)input_len : (u64)(UINTN)input;
        opts[k++] = ' ';
        for (int d = 15; d >= 0; d--) opts[k++] = (CHAR16)"0123456789abcdef"[(v >> (d * 4)) & 15];
    }
    opts[k++] = 2;                          // its name, without folders or .efi
    { const char *b = p;
      for (const char *c = p; *c; c++) if (*c == '/') b = c + 1;
      int bl = slen(b);
      if (bl > 4 && sieq(b + bl - 4, ".efi")) bl -= 4;
      for (int j = 0; j < bl && j < 60; j++) opts[k++] = (u8)b[j]; }
    opts[k++] = 0;
    LOADED_IMAGE *li;
    BS->HandleProtocol(child, &LOADED_IMAGE_GUID, (void **)&li);
    li->DeviceHandle = BOOTDEV;            // so the program can open the USB stick
    li->LoadOptions = opts;
    li->LoadOptionsSize = k * 2;

    flush();
    if (capture) capture_begin(capture, capture_max, quiet);   // listen in while it runs
    u32 before = big_begin();
    BS->StartImage(child, 0, 0);
    if (tsk && tsk->code) tsk->code(my_lo, my_hi, my_lo ? end_now : 0);   // (ours again)
    if (tsk) tsk->gfx(0);                   // (its picture's code is gone)
    big_end(before);                        // the big memory it didn't free
    { SOUND_SERVICE *s = config_table(&SOUND_SERVICE_ID);   // a tune it left playing
      if (s && s->magic == SOUND_SERVICE_MAGIC) s->stop(); }
    if (capture) capture_end();
    con_palette(0);                         // the colours it set
    con_attr(0x07);
    con_cursor(1);
    if (ST->ConOut->Mode->CursorColumn != 0) putch('\n');
    return 1;
}
int run_program(const char *name, const char *a, char *capture, int capture_max) {
    return run(name, a, 0, 0, capture, capture_max, 0);
}
int run_piped(const char *name, const char *a, const char *input, UINTN input_len, char *capture, int capture_max) {
    return run(name, a, input, input_len, capture, capture_max, 1);
}

// ---------------------------------------------------------------- files by full path
FILE *open_abs(const char *path) {
    CHAR16 w[300];
    int i = 0;
    for (; path[i] && i < 299; i++) w[i] = path[i] == '/' ? '\\' : (u8)path[i];
    w[i] = 0;
    if (!w[0]) { w[0] = '\\'; w[1] = 0; }
    FILE *f;
    return ERR(vol->Open(vol, &f, w, MODE_READ, 0)) ? 0 : f;
}
i64 file_size_abs(const char *path) {
    FILE *f = open_abs(path);
    if (!f) return -1;
    FILE_INFO *i = finfo(f);
    i64 n = (i && !(i->Attribute & ATTR_DIR)) ? (i64)i->FileSize : -1;
    f->Close(f);
    return n;
}
// Reads the first <size> bytes, 16 MB at a time (some firmware dislikes huge reads).
int read_abs(const char *path, void *buf, u64 size, void (*progress)(u64 done)) {
    FILE *f = open_abs(path);
    if (!f) return 0;
    u64 done = 0;
    while (done < size) {
        UINTN n = size - done > (16 << 20) ? (16 << 20) : size - done;
        if (ERR(f->Read(f, &n, (u8 *)buf + done)) || n == 0) { f->Close(f); return 0; }
        done += n;
        if (progress) progress(done);
    }
    f->Close(f);
    return 1;
}
int list_dir_abs(const char *path, char names[][64], int max) {
    FILE *d = open_abs(path);
    if (!d) return 0;
    static union { FILE_INFO fi; u8 raw[1024]; } e;
    int count = 0;
    while (count < max) {
        UINTN n = sizeof e;
        if (ERR(d->Read(d, &n, &e)) || n == 0) break;
        if (e.fi.Name[0] == '.') continue;
        int k = 0;
        for (; e.fi.Name[k] && k < 63; k++) names[count][k] = e.fi.Name[k] < 127 ? (char)e.fi.Name[k] : '?';
        names[count][k] = 0;
        count++;
    }
    d->Close(d);
    return count;
}

// ---------------------------------------------------------------- all cores
// The firmware's MP services start our worker on every other core. Each worker waits for a
// new job (a new "round" number), then everyone, the main core included, takes item numbers
// from a shared counter until they run out. Taking numbers like this keeps fast cores
// (and the slower "efficiency" cores of newer Intel CPUs) all busy until the very end.
static EFI_GUID MP_GUID = { 0x3fdda605, 0xa76e, 0x4f46, { 0xad, 0x29, 0x12, 0xf4, 0x53, 0x1b, 0x3d, 0x08 } };
static MP_SERVICES *mp;
static EFI_EVENT cores_done;
static int helpers;                             // other cores working right now
static struct { void (*fn)(int, void *); void *arg; int n; } job;
// Between jobs the counter is far past any job's end (NONE), so a core that comes late takes
// nothing; and the next job isn't set up until every core is out of take_items. (A core that
// had taken a number just past the end, but not yet compared it, could otherwise run an item
// of the next job, with the old job's arg: memory written at random.)
enum { NONE = 1 << 30 };
static volatile int next_item = NONE, items_done, round_no, quit, taking;

static void take_items(void) {
    __atomic_fetch_add(&taking, 1, __ATOMIC_SEQ_CST);
    for (;;) {
        int i = __atomic_fetch_add(&next_item, 1, __ATOMIC_SEQ_CST);
        if (i >= job.n) break;
        job.fn(i, job.arg);
        __atomic_fetch_add(&items_done, 1, __ATOMIC_SEQ_CST);
    }
    __atomic_fetch_add(&taking, -1, __ATOMIC_SEQ_CST);     // (tcc has no __atomic_fetch_sub)
}
// AVX2 does math on 32 bytes at once. The CPU has it, but the firmware leaves it switched
// off: it is turned on per core, in control register CR4 and in XCR0 (which says which
// registers the CPU saves). We only ever turn on, never off.
static int avx_on;
void cpuid(u32 leaf, u32 r[4]) {
    __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(0));
}
static void avx_this_core(void) {
    u64 cr4;
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    if (!(cr4 & (1 << 18))) __asm__ volatile("mov %0, %%cr4" :: "r"(cr4 | (1 << 18)));  // allow XCR0
    u32 lo, hi;
    __asm__ volatile(".byte 0x0f, 0x01, 0xd0" : "=a"(lo), "=d"(hi) : "c"(0));         // xgetbv (as bytes: tcc
    if ((lo & 7) != 7) __asm__ volatile(".byte 0x0f, 0x01, 0xd1" :: "a"(lo | 7), "d"(hi), "c"(0));   // compiles this too) xsetbv: x87, SSE, AVX
}
int enable_avx2(void) {
    u32 r[4];
    cpuid(0, r);
    if (r[0] < 7) return 0;
    cpuid(1, r);
    int xsave = r[2] >> 26 & 1, avx = r[2] >> 28 & 1, fma = r[2] >> 12 & 1;
    cpuid(7, r);
    if (!xsave || !avx || !fma || !(r[1] >> 5 & 1)) return 0;
    avx_this_core();
    avx_on = 1;
    return 1;
}

// ---- full speed
// An OS normally asks the CPU for more speed when it's busy (Intel's HWP or SpeedStep, AMD's
// P-states). TryonOS never did, so the CPU may stay at whatever speed the firmware left it,
// often its slow base speed or below. cpu_turbo asks every core for its highest speed. The
// CPU still protects itself: it slows down by itself if it gets too hot.
static int turbo_how;                           // 1: Intel HWP, 2: Intel SpeedStep, 3: AMD
static u64 rdmsr_(u32 r) { u32 lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(r)); return (u64)hi << 32 | lo; }
static void wrmsr_(u32 r, u64 v) { __asm__ volatile("wrmsr" : : "c"(r), "a"((u32)v), "d"((u32)(v >> 32))); }
static void turbo_this_core(void) {
    u32 r[4];
    if (turbo_how == 1) {
        wrmsr_(0x770, 1);                       // HWP on (it stays on until the CPU is reset)
        u64 caps = rdmsr_(0x771), top = caps & 0xff;
        cpuid(6, r);
        u64 req = top | top << 8;               // lowest and highest allowed: the highest
        if (r[0] >> 10 & 1) req |= 0ull << 24;  // energy preference: performance (0)
        else req |= rdmsr_(0x774) & 0xff000000ull;
        wrmsr_(0x774, req);
    } else if (turbo_how == 2) {
        u64 misc = rdmsr_(0x1a0);
        if (!(misc >> 16 & 1) && !(misc >> 20 & 1)) wrmsr_(0x1a0, misc |= 1ull << 16);   // SpeedStep on
        if (misc >> 38 & 1) wrmsr_(0x1a0, misc & ~(1ull << 38));                        // turbo allowed
        u64 most = rdmsr_(0xce) >> 8 & 0xff;     // the base speed's multiplier
        cpuid(6, r);
        if (r[0] >> 1 & 1) { u64 t = rdmsr_(0x1ad) & 0xff; if (t > most) most = t; }      // turbo's
        wrmsr_(0x199, most << 8);
    } else if (turbo_how == 3) wrmsr_(0xc0010062, 0);   // P-state 0: the fastest
}
// How fast this core runs now, in MHz, from how far its two counters move in 50 ms: one at
// the base speed (MPERF), one at the real speed (APERF). 0 if it can't tell.
static int core_mhz(void) {
    u32 r[4];
    cpuid(6, r);
    if (!(r[2] & 1)) return 0;
    cpuid(0, r);
    if (r[0] < 0x16) return 0;
    cpuid(0x16, r);
    u64 base = r[0] & 0xffff;
    if (!base) return 0;
    u64 m0 = rdmsr_(0xe7), a0 = rdmsr_(0xe8), t0 = time_us();
    volatile u64 spin = 0;
    while (time_us() - t0 < 50000) spin++;      // busy, so it doesn't sleep
    u64 m1 = rdmsr_(0xe7), a1 = rdmsr_(0xe8);
    return m1 > m0 ? (int)(base * (a1 - a0) / (m1 - m0)) : 0;
}
// How busy the main core has been since the last call (the share of the time it wasn't
// resting: MPERF only counts while it runs, at the time stamp counter's rate), and how hot
// the CPU is (Intel's digital sensor: degrees below its limit, TjMax). -1 when it can't tell:
// not Intel, or a virtual machine (whose CPU may not have these registers).
int cpu_stats(int *busy, int *celsius) {
    static int ok = -1, therm, pkg;
    static u64 m0, t0;
    u32 r[4];
    *busy = *celsius = -1;
    if (ok < 0) {
        cpuid(0, r);
        int intel = r[1] == 0x756e6547 && r[3] == 0x49656e69 && r[2] == 0x6c65746e, max = (int)r[0];
        cpuid(1, r);
        ok = intel && max >= 6 && !(r[2] >> 31 & 1);           // (bit 31: running under a hypervisor)
        if (ok) { cpuid(6, r); therm = r[0] & 1; pkg = r[0] >> 6 & 1; ok = (r[2] & 1) ? 2 : 1; }   // 2: has MPERF
    }
    if (!ok) return 0;
    if (ok == 2) {
        u64 m = rdmsr_(0xe7), t = rdtsc();
        if (t0 && t > t0) { u64 b = (m - m0) * 100 / (t - t0); *busy = b > 100 ? 100 : (int)b; }
        m0 = m; t0 = t;
    }
    if (therm) {
        int tjmax = (int)(rdmsr_(0x1a2) >> 16 & 0xff);
        u64 s = rdmsr_(pkg ? 0x1b1 : 0x19c);
        if (tjmax < 70 || tjmax > 120) tjmax = 100;
        if (s >> 31 & 1) *celsius = tjmax - (int)(s >> 16 & 0x7f);   // (bit 31: the reading is valid)
    }
    return 1;
}
static int turbo_on;
int cpu_turbo(char *report) {
    u32 r[4];
    cpuid(0, r);
    int intel = r[1] == 0x756e6547 && r[3] == 0x49656e69 && r[2] == 0x6c65746e;   // GenuineIntel
    int amd = r[1] == 0x68747541 && r[3] == 0x69746e65 && r[2] == 0x444d4163;     // AuthenticAMD
    int max = (int)r[0];
    turbo_how = 0;
    if (intel && max >= 6) {
        cpuid(6, r);
        if (r[0] >> 7 & 1) turbo_how = 1;
        else { cpuid(1, r); if (r[2] >> 7 & 1) turbo_how = 2; }
    } else if (amd) {
        cpuid(0x80000000, r);
        if (r[0] >= 0x80000007) { cpuid(0x80000007, r); if (r[3] >> 7 & 1) turbo_how = 3; }
    }
    if (!turbo_how) { scpy(report, "this CPU has no speed setting TryonOS knows (Intel HWP or SpeedStep, AMD P-states)"); return 0; }
    int before = core_mhz();
    turbo_this_core();
    turbo_on = 1;
    cores_start();                              // the other cores do it as they start (worker)
    cores_stop();
    int after = core_mhz();
    static const char *how[] = { "", "Intel HWP", "Intel SpeedStep", "AMD P-states" };
    scpy(report, "every core asked for full speed (");
    scat(report, how[turbo_how]);
    scat(report, ")");
    if (before && after) {
        char n[16]; int k;
        scat(report, ": ");
        k = 0; for (int v = before; ; v /= 10) { n[k++] = (char)('0' + v % 10); if (v < 10) break; }
        while (k) { char c[2] = { n[--k], 0 }; scat(report, c); }
        scat(report, " MHz before, ");
        k = 0; for (int v = after; ; v /= 10) { n[k++] = (char)('0' + v % 10); if (v < 10) break; }
        while (k) { char c[2] = { n[--k], 0 }; scat(report, c); }
        scat(report, " MHz now");
    }
    return 1;
}

static void worker(void *unused) {              // runs on each other core
    (void)unused;
    if (avx_on) avx_this_core();
    if (turbo_on) turbo_this_core();
    int seen = round_no;
    while (!quit) {
        if (round_no == seen) { __builtin_ia32_pause(); continue; }
        seen = round_no;
        take_items();
    }
}

int cores_start(void) {
    if (helpers) return helpers + 1;
    if (!mp && ERR(BS->LocateProtocol(&MP_GUID, 0, (void **)&mp))) mp = 0;
    UINTN total, enabled;
    if (!mp || ERR(mp->GetNumberOfProcessors(mp, &total, &enabled)) || enabled < 2) return 1;
    if (!cores_done && ERR(BS->CreateEvent(0, 0, 0, 0, &cores_done))) return 1;
    quit = 0;
    if (ERR(mp->StartupAllAPs(mp, worker, 0, cores_done, 0, 0, 0))) return 1;
    helpers = (int)enabled - 1;
    return helpers + 1;
}
void cores_stop(void) {
    if (!helpers) return;
    quit = 1;
    UINTN i;
    BS->WaitForEvent(1, &cores_done, &i);       // until every worker has returned
    helpers = 0;
}
void parallel(void (*fn)(int, void *), int n, void *arg) {
    in_parallel++;                              // (no turns for other terminals in the middle of a job)
    if (!helpers) { for (int i = 0; i < n; i++) fn(i, arg); in_parallel--; return; }
    (*hold)++;                                  // (the other cores are at it: not preempted either)
    job.fn = fn; job.arg = arg; job.n = n;
    items_done = 0;
    __atomic_store_n(&next_item, 0, __ATOMIC_SEQ_CST);
    __atomic_fetch_add(&round_no, 1, __ATOMIC_SEQ_CST);     // go
    take_items();
    while (__atomic_load_n(&items_done, __ATOMIC_SEQ_CST) < n) __builtin_ia32_pause();
    __atomic_store_n(&next_item, NONE, __ATOMIC_SEQ_CST);  // late cores take nothing
    while (__atomic_load_n(&taking, __ATOMIC_SEQ_CST)) __builtin_ia32_pause();
    (*hold)--;
    in_parallel--;
}

// ---------------------------------------------------------------- setjmp/longjmp
// Microsoft x64: rbx rbp rdi rsi r12-r15, the stack, where to return, xmm6-15. For a program
// that ends from deep inside: UEFI's Exit only works for the program started last, and with
// terminals (src/tasks.c) that may be another terminal's. (Code TinyCC makes keeps nothing in
// xmm6-15, and its assembler doesn't know movdqu: lib.c built by tcc leaves them out.)
#ifdef __TINYC__
#define LIB_XMM_SAVE ""
#define LIB_XMM_LOAD ""
#else
#define LIB_XMM_SAVE \
    "  movdqu %xmm6, 80(%rcx)\n  movdqu %xmm7, 96(%rcx)\n  movdqu %xmm8, 112(%rcx)\n" \
    "  movdqu %xmm9, 128(%rcx)\n  movdqu %xmm10, 144(%rcx)\n  movdqu %xmm11, 160(%rcx)\n" \
    "  movdqu %xmm12, 176(%rcx)\n  movdqu %xmm13, 192(%rcx)\n  movdqu %xmm14, 208(%rcx)\n" \
    "  movdqu %xmm15, 224(%rcx)\n"
#define LIB_XMM_LOAD \
    "  movdqu 80(%rcx), %xmm6\n  movdqu 96(%rcx), %xmm7\n  movdqu 112(%rcx), %xmm8\n" \
    "  movdqu 128(%rcx), %xmm9\n  movdqu 144(%rcx), %xmm10\n  movdqu 160(%rcx), %xmm11\n" \
    "  movdqu 176(%rcx), %xmm12\n  movdqu 192(%rcx), %xmm13\n  movdqu 208(%rcx), %xmm14\n" \
    "  movdqu 224(%rcx), %xmm15\n"
#endif
__asm__(
    ".text\n"
    ".globl lib_setjmp\n"
    "lib_setjmp:\n"
    "  movq %rbx, 0(%rcx)\n  movq %rbp, 8(%rcx)\n  movq %rdi, 16(%rcx)\n  movq %rsi, 24(%rcx)\n"
    "  movq %r12, 32(%rcx)\n  movq %r13, 40(%rcx)\n  movq %r14, 48(%rcx)\n  movq %r15, 56(%rcx)\n"
    "  leaq 8(%rsp), %rdx\n  movq %rdx, 64(%rcx)\n  movq (%rsp), %rdx\n  movq %rdx, 72(%rcx)\n"
    LIB_XMM_SAVE
    "  xorl %eax, %eax\n  ret\n"
    ".globl lib_longjmp\n"
    "lib_longjmp:\n"
    "  movl %edx, %eax\n  testl %eax, %eax\n  jnz 1f\n  incl %eax\n1:\n"
    "  movq 0(%rcx), %rbx\n  movq 8(%rcx), %rbp\n  movq 16(%rcx), %rdi\n  movq 24(%rcx), %rsi\n"
    "  movq 32(%rcx), %r12\n  movq 40(%rcx), %r13\n  movq 48(%rcx), %r14\n  movq 56(%rcx), %r15\n"
    LIB_XMM_LOAD
    "  movq 64(%rcx), %rsp\n  jmp *72(%rcx)\n");

// ---------------------------------------------------------------- pager
// Shows text a screenful at a time, like more: Space = next page, Enter = next line, q = quit.
void page(const char *t, UINTN n) {
    if (output_caught) {                    // going into a pipe: no stopping, all of it
        for (UINTN i = 0; i < n; i++) if (t[i] != '\r') putch(t[i]);
        if (n && t[n - 1] != '\n') putch('\n');
        return;
    }
    int W, H;
    con_size(&W, &H);
    int rows = 0, lines_left = H - 1;
    UINTN i = 0;
    while (i < n) {
        UINTN e = i;
        while (e < n && t[e] != '\n') e++;
        int len = 0;
        for (UINTN j = i; j < e; j++) if (t[j] != '\r') { putch(t[j]); len++; }
        putch('\n');
        rows += 1 + (len > 0 ? (len - 1) / W : 0);
        i = e + 1;
        if (rows >= lines_left && i < n) {
            con_attr(0x70);
            puts_(" -- more --  Space: next page   Enter: next line   q: quit ");
            con_attr(0x07);
            int k = getkey();
            puts_("\r                                                            \r");
            if (k == 'q' || k == 'Q' || k == K_ESC || k == CTRL('c')) return;
            rows = 0;
            lines_left = (k == '\r' || k == '\n' || k == K_DOWN) ? 1 : H - 1;
        }
    }
}

// ---------------------------------------------------------------- words, sizes, the machine
int split(char *s, char **w, int max) {
    int n = 0;
    while (*s && n < max) {
        while (*s == ' ') s++;
        if (!*s) break;
        if (*s == '"' || *s == '\'') {                     // "a name with spaces", 'or this'
            char q = *s;
            w[n++] = ++s;
            while (*s && *s != q) s++;
        } else {
            w[n++] = s;
            while (*s && *s != ' ') s++;
        }
        if (*s) *s++ = 0;
    }
    return n;
}

void print_size(u64 b) {
    static const char *unit[] = { "KB", "MB", "GB", "TB" };
    if (b < 1024) { print("%u bytes", b); return; }
    int u = 0;
    u64 tenths = b * 10 / 1024;                             // in tenths, to show one decimal
    while (tenths >= 10240 && u < 3) { tenths /= 1024; u++; }
    print("%u.%u %s", tenths / 10, tenths % 10, unit[u]);
}

static EFI_GUID MP_SERVICES_GUID = { 0x3fdda605, 0xa76e, 0x4f46, { 0xad, 0x29, 0x12, 0xf4, 0x53, 0x1b, 0x3d, 0x08 } };
int cpu_count(void) {
    MP_SERVICES *m;
    UINTN total, enabled;
    if (ERR(BS->LocateProtocol(&MP_SERVICES_GUID, 0, (void **)&m)) ||
        ERR(m->GetNumberOfProcessors(m, &total, &enabled))) return 1;
    return (int)enabled;
}

// The firmware's memory map lists every run of memory and what it is for. Type 7 is free.
// Only some types are real RAM: 0 (reserved) can be address space set aside for devices,
// and 11 and 12 are devices.
void memory_info(u64 *total, u64 *avail, u64 *largest) {
    UINTN size = 0, key, dsize;
    u32 version;
    *total = *avail = *largest = 0;
    BS->GetMemoryMap(&size, 0, &key, &dsize, &version);     // first: how big is the map?
    size += 4096;
    u8 *map = malloc(size);
    if (!map || ERR(BS->GetMemoryMap(&size, map, &key, &dsize, &version))) { free(map); return; }
    for (UINTN o = 0; o < size; o += dsize) {
        MEMORY_DESCRIPTOR *d = (MEMORY_DESCRIPTOR *)(map + o);
        u64 bytes = d->NumberOfPages * 4096;
        int ram = (d->Type >= 1 && d->Type <= 7) || d->Type == 9 || d->Type == 10 || d->Type == 14 || d->Type == 15;
        if (!ram) continue;
        *total += bytes;
        if (d->Type == 7) { *avail += bytes; if (bytes > *largest) *largest = bytes; }
    }
    free(map);
}

static EFI_GUID FILE_SYSTEM_INFO_GUID = { 0x09576e93, 0x6d3f, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } };
int disk_info(u64 *size, u64 *free_, char *label) {
    static union { FILE_SYSTEM_INFO fs; u8 raw[512]; } i;
    UINTN n = sizeof i;
    if (ERR(vol->GetInfo(vol, &FILE_SYSTEM_INFO_GUID, &n, &i))) return 0;
    *size = i.fs.VolumeSize; *free_ = i.fs.FreeSpace;
    if (label) { int k = 0; for (; i.fs.Label[k] && k < 63; k++) label[k] = (char)i.fs.Label[k]; label[k] = 0; }
    return 1;
}

// ---------------------------------------------------------------- graphics
static EFI_GUID GOP_GUID = { 0x9042a9de, 0x23dc, 0x4a38, { 0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a } };
static GOP *gop;
static u32 *pic, *line;                     // the picture programs draw, and one screen row
static int pic_w, pic_h;                    // the picture's size
static int scr_w, scr_h, zoom;              // the screen's size; each picture pixel is zoom x zoom

// ---- choosing the games' screen mode
// A 4K laptop screen has 9 million pixels, too many to redraw 40 times a second. So while a
// game runs the screen is switched to a smaller mode of the same shape, about 800 pixels high,
// and switched back by gfx_end: the shell and everything else stay sharp. /home/.screen can
// say otherwise (see the screen command):
//   game=auto       the smaller mode if there is one (the default)
//   game=native     the screen as it is
//   game=1280x800   that mode
//   fast=off        don't make the screen's memory write-combining (see fb_fast below)
//   shell=1920x1080 the shell's own screen mode (screen size), set at start
typedef EFI_STATUS (*GOP_QUERY_FN)(GOP *, u32, UINTN *, GOP_MODE_INFO **);
typedef EFI_STATUS (*GOP_SET_FN)(GOP *, u32);
static int home_mode = -1;                  // the mode to go back to, when we switched
const char *gfx_setting;                    // overrides /home/.screen's game= (screen test uses it)

// 1 if n bytes at a and b differ (8 at a time while it can).
static int mem_differ(const void *a, const void *b, u64 n) {
    const u8 *x = a, *y = b;
    for (; n >= 8; n -= 8, x += 8, y += 8) if (*(const u64 *)x != *(const u64 *)y) return 1;
    for (; n; n--) if (*x++ != *y++) return 1;
    return 0;
}

static char screen_conf[200];
static const char *conf(const char *key) {  // the value after key= in /home/.screen, or ""
    static int read;
    if (!read) {
        read = 1;
        UINTN n;
        char *t = read_file("/home/.screen", &n);
        if (t) { if (n >= sizeof screen_conf) n = sizeof screen_conf - 1; memcpy(screen_conf, t, n); screen_conf[n] = 0; free(t); }
    }
    static char val[40];
    int kl = slen(key);
    for (char *p = screen_conf; *p; ) {
        if (!mem_differ(p, key, (u64)kl) && p[kl] == '=') {
            int k = 0;
            for (p += kl + 1; *p && *p != '\n' && *p != '\r' && *p != ' ' && k < 39; p++) val[k++] = *p;
            val[k] = 0;
            return val;
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    return "";
}

int gfx_mode_info(int mode, int *w, int *h) {     // a mode's size; 0 if there's no such mode
    if (!gop && ERR(BS->LocateProtocol(&GOP_GUID, 0, (void **)&gop))) { gop = 0; return 0; }
    if (mode < 0 || mode >= (int)gop->Mode->MaxMode) return 0;
    UINTN size;
    GOP_MODE_INFO *info;
    if (ERR(((GOP_QUERY_FN)gop->QueryMode)(gop, (u32)mode, &size, &info))) return 0;
    *w = (int)info->Width; *h = (int)info->Height;
    return 1;
}
int gfx_mode_now(void) {
    if (!gop && ERR(BS->LocateProtocol(&GOP_GUID, 0, (void **)&gop))) { gop = 0; return -1; }
    return home_mode >= 0 ? home_mode : (int)gop->Mode->Mode;
}

// A mode by its size, "1920x1080"; -1 if there's none.
int gfx_find_mode(const char *size) {
    int ww = 0, hh = 0, w, h;
    const char *p = size;
    while (*p >= '0' && *p <= '9') ww = ww * 10 + *p++ - '0';
    if (*p == 'x' || *p == 'X') p++;
    while (*p >= '0' && *p <= '9') hh = hh * 10 + *p++ - '0';
    for (int m = 0; gfx_mode_info(m, &w, &h); m++) if (w == ww && h == hh) return m;
    return -1;
}
// The shell's screen mode (screen size): switches now, and the console fits its text to it.
int gfx_set_shell_mode(int mode) {
    if (!gop && ERR(BS->LocateProtocol(&GOP_GUID, 0, (void **)&gop))) { gop = 0; return 0; }
    if (mode < 0 || mode >= (int)gop->Mode->MaxMode) return 0;
    if ((int)gop->Mode->Mode != mode && ERR(((GOP_SET_FN)gop->SetMode)(gop, (u32)mode))) return 0;
    ST->ConOut->SetMode(ST->ConOut, 0);         // the console lays its text out again, and clears
    return 1;
}
// At start: the size /home/.screen's shell= asks for, if this screen has it.
void gfx_apply_shell_mode(void) {
    const char *want = conf("shell");
    if (want[0] >= '0' && want[0] <= '9') gfx_set_shell_mode(gfx_find_mode(want));
}

// The mode games should use, or -1 for the screen as it is.
int gfx_game_mode(void) {
    if (!gop && ERR(BS->LocateProtocol(&GOP_GUID, 0, (void **)&gop))) { gop = 0; return -1; }
    const char *want = gfx_setting ? gfx_setting : conf("game");
    int now = gfx_mode_now(), nw, nh, best = -1, best_d = 1 << 30;
    if (!gfx_mode_info(now, &nw, &nh) || !scmp(want, "native")) return -1;
    if (want[0] >= '0' && want[0] <= '9') {             // a size: WxH
        for (int m = 0; m < (int)gop->Mode->MaxMode; m++) {
            int w, h;
            if (!gfx_mode_info(m, &w, &h)) continue;
            const char *p = want;               // read W, an x, then H
            int ww = 0, hh = 0;
            while (*p >= '0' && *p <= '9') ww = ww * 10 + *p++ - '0';
            if (*p == 'x' || *p == 'X') p++;
            while (*p >= '0' && *p <= '9') hh = hh * 10 + *p++ - '0';
            if (ww == w && hh == h) return m;
        }
        return -1;
    }
    if (nh <= 1200) return -1;                          // already small enough
    for (int m = 0; m < (int)gop->Mode->MaxMode; m++) {
        int w, h;
        if (!gfx_mode_info(m, &w, &h) || h < 600 || h > 1200) continue;
        i64 shape = (i64)w * nh - (i64)h * nw;           // the same shape, so nothing stretches
        if (shape < 0) shape = -shape;
        if (shape * 50 > (i64)nw * nh) continue;
        int d = h > 800 ? h - 800 : 800 - h;
        if (d < best_d) { best_d = d; best = m; }
    }
    return best;
}

// ---- write-combining
// Firmware usually marks the screen's memory "uncached": every 4 bytes written waits for the
// graphics chip, so filling a 4K screen takes a good part of a second. Marked write-combining,
// writes are gathered into big bursts instead, often ten or more times faster. That takes
// two things: an entry in the CPU's PAT (its list of memory types) that means write-combining,
// and the page table entries for the screen's memory pointing at that entry. We use PAT
// entry 7 (PAT, PCD and PWT bits all set), which the firmware leaves alone.
static u64 rdmsr(u32 r) { u32 lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(r)); return (u64)hi << 32 | lo; }
static void wrmsr(u32 r, u64 v) { __asm__ volatile("wrmsr" : : "c"(r), "a"((u32)v), "d"((u32)(v >> 32))); }
static u64 read_cr(int n) {
    u64 v = 0;
    if (n == 0) __asm__ volatile("mov %%cr0, %0" : "=r"(v));
    if (n == 3) __asm__ volatile("mov %%cr3, %0" : "=r"(v));
    if (n == 4) __asm__ volatile("mov %%cr4, %0" : "=r"(v));
    return v;
}
static void write_cr0(u64 v) { __asm__ volatile("mov %0, %%cr0" : : "r"(v) : "memory"); }
static void write_cr3(u64 v) { __asm__ volatile("mov %0, %%cr3" : : "r"(v) : "memory"); }

enum { PG_P = 1, PG_PWT = 8, PG_PCD = 16, PG_PS = 128, PG_PAT4K = 128, PG_PATBIG = 1 << 12 };
#define PG_ADDR 0x000ffffffffff000ull
static u64 fb_lo, fb_hi;                    // the screen's memory: [fb_lo, fb_hi)

// Splits a big page (2 MB or 1 GB) into a table of 512 smaller ones that map the same memory
// the same way, so some of them can be changed. Returns 0 if there's no memory for it.
static int split_page(u64 *entry, u64 size) {
    u64 table;
    if (ERR(BS->AllocatePages(0, 2, 1, &table))) return 0;
    u64 e = *entry, base = e & PG_ADDR & ~(size - 1), flags = e & 0xfff & ~(u64)PG_PS, sub = size / 512;
    u64 pat = e & PG_PATBIG;
    u64 *t = (u64 *)table;
    for (int i = 0; i < 512; i++) {
        if (sub == 4096) t[i] = (base + i * sub) | flags | (pat ? PG_PAT4K : 0);      // 4 KB pages
        else t[i] = (base + i * sub) | flags | PG_PS | pat;                            // 2 MB pages
    }
    *entry = table | (e & 0x7) | 0x60 /* accessed, dirty */;
    return 1;
}
// Marks the pages of [fb_lo, fb_hi) write-combining. level 4 is the top table; size is
// how much memory one entry of this table maps.
static int mark(u64 *table, int level, u64 size, u64 from, u64 to) {
    for (u64 a = from; a < to; ) {
        u64 *e = &table[(a / size) & 511], next = (a / size + 1) * size;
        if (!(*e & PG_P)) return 0;
        u64 lo = a & ~(size - 1), hi = lo + size;
        int big = level == 1 || (level <= 3 && (*e & PG_PS));
        if (big && lo >= fb_lo && hi <= fb_hi)                          // wholly the screen's
            *e |= PG_PWT | PG_PCD | (level == 1 ? PG_PAT4K : PG_PATBIG);
        else if (big) {                                                 // partly: split it
            if (!split_page(e, size)) return 0;
            if (!mark((u64 *)(*e & PG_ADDR), level - 1, size / 512, a, next < to ? next : to)) return 0;
        } else if (!mark((u64 *)(*e & PG_ADDR), level - 1, size / 512, a, next < to ? next : to)) return 0;
        a = next;
    }
    return 1;
}
static void fb_fast(void) {
    static int done;
    GOP_MODE *m = gop->Mode;
    if (done == (int)m->Mode + 1 || !m->FrameBufferBase || !scmp(conf("fast"), "off")) return;
    done = (int)m->Mode + 1;
    if (read_cr(4) & (1 << 12)) return;     // 5-level page tables: not handled
    u32 a, b, c, d;                         // does this CPU have a PAT?
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1), "c"(0));
    if (!(d & (1 << 16))) return;
    fb_lo = m->FrameBufferBase & ~4095ull;
    fb_hi = (m->FrameBufferBase + m->FrameBufferSize + 4095) & ~4095ull;
    u64 flags;
    __asm__ volatile("pushfq; pop %0; cli" : "=r"(flags));
    u64 cr0 = read_cr(0);
    write_cr0(cr0 & ~(1ull << 16));         // let us write page tables marked read-only
    int ok = mark((u64 *)(read_cr(3) & PG_ADDR), 4, 1ull << 39, fb_lo, fb_hi);
    write_cr0(cr0 | (1ull << 30));          // caches off while the PAT changes (Intel's steps)
    __asm__ volatile("wbinvd" ::: "memory");
    u64 pat = rdmsr(0x277);
    pat = (pat & ~(0xffull << 56)) | (ok ? 0x01ull << 56 : 0x00ull << 56);    // entry 7: WC (or UC)
    wrmsr(0x277, pat);
    __asm__ volatile("wbinvd" ::: "memory");
    write_cr3(read_cr(3));                  // forget the old page table entries
    write_cr0(cr0);
    if (flags & 0x200) __asm__ volatile("sti");
}

// For the text console (con.c): the same, for the screen as it is now.
void screen_fast(void) {
    if (!gop && ERR(BS->LocateProtocol(&GOP_GUID, 0, (void **)&gop))) { gop = 0; return; }
    fb_fast();
}

// ---- the picture
static u32 *shown;                          // what's on the screen now, to skip rows that didn't change
static int fresh;                           // 1: draw every row next time
static u64 pic_cap, line_cap;               // how big the buffers are (a mode change can need more)

int gfx_sharp;
static void gfx_again(void);
u32 *gfx_start(int *w, int *h) {
    if (!gop && ERR(BS->LocateProtocol(&GOP_GUID, 0, (void **)&gop))) { gop = 0; return 0; }
    if (home_mode < 0) {
        int m = gfx_game_mode(), now = (int)gop->Mode->Mode;
        if (m >= 0 && m != now && !ERR(((GOP_SET_FN)gop->SetMode)(gop, (u32)m))) home_mode = now;
    }
    fb_fast();
    scr_w = (int)gop->Mode->Info->Width;
    scr_h = (int)gop->Mode->Info->Height;
    zoom = gfx_sharp ? 1 : scr_h / 800;
    if (zoom < 1) zoom = 1;
    pic_w = scr_w / zoom;
    pic_h = scr_h / zoom;
    u64 bytes = (u64)pic_w * pic_h * 4;
    if (bytes > pic_cap) { pic = alloc_big(bytes); shown = alloc_big(bytes); pic_cap = bytes; }
    if ((u64)scr_w * 4 > line_cap) { line = alloc_big((u64)scr_w * 4); line_cap = (u64)scr_w * 4; }
    if (!pic || !shown || !line) { pic_cap = line_cap = 0; return 0; }
    con_cursor(0);
    *w = pic_w; *h = pic_h;
    gfx_clear(0);
    fresh = 1;
    gfx_on = 1;
    if (tsk) tsk->gfx(gfx_again);
    return pic;
}

void gfx_size(int *w, int *h) { *w = pic_w; *h = pic_h; }

// Copies the picture to the screen, only the rows that changed since last time. When the
// screen's memory holds pixels the same way we do (blue, green, red, unused: format 1), we
// write straight into it; otherwise the firmware's Blt copies each row for us.
static void gfx_put(void);
static void gfx_again(void) { fresh = 1; gfx_put(); }   // (the terminals: this one is back on the screen)
void gfx_show(void) {
    if (tsk && !tsk->shown()) { take_turn(); return; }    // another terminal is on the screen
    gfx_put();
}
static void gfx_put(void) {
    GOP_MODE *m = gop->Mode;
    int direct = m->Info->PixelFormat == 1 && m->FrameBufferBase;
    u32 *fb = (u32 *)m->FrameBufferBase;
    for (int y = 0; y < pic_h; y++) {
        u32 *src = pic + (u64)y * pic_w, *row = src, *old = shown + (u64)y * pic_w;
        if (!fresh && !mem_differ(src, old, (u64)pic_w * 4)) continue;
        memcpy(old, src, (u64)pic_w * 4);
        if (zoom > 1) {                     // widen the row: each pixel becomes zoom pixels
            u32 *d = line;
            for (int x = 0; x < pic_w; x++)
                for (int k = 0; k < zoom; k++) *d++ = src[x];
            row = line;
        }
        for (int k = 0; k < zoom; k++) {
            int sy = y * zoom + k;
            if (direct) memcpy(fb + (u64)sy * m->Info->PixelsPerScanLine, row, (u64)pic_w * zoom * 4);
            else gop->Blt(gop, row, 2, 0, 0, 0, sy, pic_w * zoom, 1, 0);
        }
    }
    fresh = 0;
}
// Back to text: the screen's own mode again if a game changed it, and the text console set up
// for it afresh.
void gfx_end(void) {
    gfx_on = 0;
    if (tsk) tsk->gfx(0);
    keys_end();
    if (home_mode >= 0) {
        ((GOP_SET_FN)gop->SetMode)(gop, (u32)home_mode);
        home_mode = -1;
        ST->ConOut->SetMode(ST->ConOut, (UINTN)ST->ConOut->Mode->Mode);
    }
    con_attr(0x07); con_clear(); con_cursor(1);
}
void gfx_clear(u32 color) {
    if (!color) { memset(pic, 0, (u64)pic_w * pic_h * 4); return; }
    for (u64 i = 0; i < (u64)pic_w * pic_h; i++) pic[i] = color;
}
void gfx_pixel(int x, int y, u32 c) { if (x >= 0 && y >= 0 && x < pic_w && y < pic_h) pic[(u64)y * pic_w + x] = c; }

void gfx_rect(int x, int y, int w, int h, u32 c) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > pic_w) w = pic_w - x;
    if (y + h > pic_h) h = pic_h - y;
    for (int r = 0; r < h; r++) {
        u32 *p = pic + (u64)(y + r) * pic_w + x;
        for (int i = 0; i < w; i++) p[i] = c;
    }
}

// A filled circle, one row at a time: each row's half-width comes from x*x + y*y <= r*r.
void gfx_circle(int cx, int cy, int r, u32 c) {
    if (r < 1) { gfx_pixel(cx, cy, c); return; }
    int x = r;
    for (int y = 0; y <= r; y++) {
        while (x > 0 && x * x + y * y > r * r) x--;
        gfx_rect(cx - x, cy - y, 2 * x + 1, 1, c);
        if (y) gfx_rect(cx - x, cy + y, 2 * x + 1, 1, c);
    }
}

// Bresenham's line: step along the longer direction one pixel at a time, and keep a running
// error to know when to also step along the shorter one.
void gfx_line(int x0, int y0, int x1, int y1, u32 c) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (int n = 0; n < 100000; n++) {
        gfx_pixel(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

// A 5x7 pixel font: each character is 7 rows, each row 5 bits (16 = left pixel).
// gfx_text shows capitals only; the small letters and the rest are for gfx_glyph (BASIC's
// graphics screens).
static const char font_chars[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ:-.!$,'/()%?+=<>#*\""
                                 "abcdefghijklmnopqrstuvwxyz;[]_@&^\\|{}~`";
static const u8 font[][7] = {
    {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14}, {14,17,1,2,4,8,31}, {31,2,4,2,1,17,14},
    {2,6,10,18,31,2,2}, {31,16,30,1,1,17,14}, {6,8,16,30,17,17,14}, {31,1,2,4,8,8,8},
    {14,17,17,14,17,17,14}, {14,17,17,15,1,2,12},
    {14,17,17,17,31,17,17}, {30,17,17,30,17,17,30}, {14,17,16,16,16,17,14}, {28,18,17,17,17,18,28},
    {31,16,16,30,16,16,31}, {31,16,16,30,16,16,16}, {14,17,16,23,17,17,15}, {17,17,17,31,17,17,17},
    {14,4,4,4,4,4,14}, {7,2,2,2,2,18,12}, {17,18,20,24,20,18,17}, {16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17}, {17,17,25,21,19,17,17}, {14,17,17,17,17,17,14}, {30,17,17,30,16,16,16},
    {14,17,17,17,21,18,13}, {30,17,17,30,20,18,17}, {15,16,16,14,1,1,30}, {31,4,4,4,4,4,4},
    {17,17,17,17,17,17,14}, {17,17,17,17,17,10,4}, {17,17,17,21,21,21,10}, {17,17,10,4,10,17,17},
    {17,17,17,10,4,4,4}, {31,1,2,4,8,16,31},
    {0,12,12,0,12,12,0}, {0,0,0,31,0,0,0}, {0,0,0,0,0,12,12}, {4,4,4,4,4,0,4},
    {4,15,20,14,5,30,4}, {0,0,0,0,6,2,4}, {4,4,8,0,0,0,0}, {1,1,2,4,8,16,16},       // $ , ' /
    {2,4,8,8,8,4,2}, {8,4,2,2,2,4,8}, {24,25,2,4,8,19,3}, {14,17,1,2,4,0,4},        // ( ) % ?
    {0,4,4,31,4,4,0}, {0,0,31,0,31,0,0}, {2,4,8,16,8,4,2}, {8,4,2,1,2,4,8},          // + = < >
    {10,10,31,10,31,10,10}, {0,4,21,14,21,4,0}, {10,10,0,0,0,0,0},                   // # * "
    {0,0,14,1,15,17,15}, {16,16,22,25,17,17,30}, {0,0,14,16,16,17,14}, {1,1,13,19,17,17,15},   // a b c d
    {0,0,14,17,31,16,14}, {6,9,8,28,8,8,8}, {0,15,17,17,15,1,14}, {16,16,22,25,17,17,17},      // e f g h
    {4,0,12,4,4,4,14}, {2,0,6,2,2,18,12}, {16,16,18,20,24,20,18}, {12,4,4,4,4,4,14},           // i j k l
    {0,0,26,21,21,17,17}, {0,0,22,25,17,17,17}, {0,0,14,17,17,17,14}, {0,0,30,17,30,16,16},    // m n o p
    {0,0,13,19,15,1,1}, {0,0,22,25,16,16,16}, {0,0,14,16,14,1,30}, {8,8,28,8,8,9,6},           // q r s t
    {0,0,17,17,17,19,13}, {0,0,17,17,17,10,4}, {0,0,17,17,21,21,10}, {0,0,17,10,4,10,17},      // u v w x
    {0,17,17,15,1,17,14}, {0,0,31,2,4,8,31},                                                   // y z
    {0,12,12,0,12,4,8}, {14,8,8,8,8,8,14}, {14,2,2,2,2,2,14}, {0,0,0,0,0,0,31},                // ; [ ] _
    {14,17,23,21,23,16,14}, {12,18,20,8,21,18,13}, {4,10,17,0,0,0,0}, {16,16,8,4,2,1,1},       // @ & ^ backslash
    {4,4,4,4,4,4,4}, {2,4,4,8,4,4,2}, {8,4,4,2,4,4,8}, {0,0,8,21,2,0,0}, {8,4,2,0,0,0,0},       // | { } ~ `
};
#ifndef __TINYC__
_Static_assert(sizeof font / sizeof font[0] == sizeof font_chars - 1, "a glyph for each character");
#endif
const u8 *gfx_glyph(int c) {
    for (int i = 0; font_chars[i]; i++) if (font_chars[i] == c) return font[i];
    return 0;
}
int gfx_text_width(const char *s, int scale) { return slen(s) * 6 * scale - scale; }
void gfx_text(int x, int y, int scale, u32 c, const char *s) {
    for (; *s; s++, x += 6 * scale) {
        int ch = upper(*s), g = -1;
        for (int i = 0; i < 55 && font_chars[i]; i++) if (font_chars[i] == ch) g = i;   // (as before: the first 55)
        if (g < 0) continue;                                // a space, or a character we don't have
        for (int r = 0; r < 7; r++)
            for (int col = 0; col < 5; col++)
                if (font[g][r] >> (4 - col) & 1)
                    for (int a = 0; a < scale; a++)
                        for (int b = 0; b < scale; b++) gfx_pixel(x + col * scale + b, y + r * scale + a, c);
    }
}

// ---------------------------------------------------------------- sound
// The PC speaker is driven by channel 2 of the timer chip (the PIT), which counts down from a
// number at 1,193,182 Hz: count = 1193182 / pitch makes a square wave at that pitch. Bits 0 and
// 1 of port 0x61 connect the timer to the speaker and switch the speaker on.
static void outb(u16 port, u8 v) { __asm__ volatile("outb %0, %1" :: "a"(v), "Nd"(port)); }
static u8 inb(u16 port) { u8 v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port)); return v; }

int sound_muted;
static const short *tune_at;                // the note playing now, or 0
static u64 note_end;

static void tone(int hz) {
    if (hz <= 0 || sound_muted) { outb(0x61, inb(0x61) & ~3); return; }
    u32 count = 1193182 / (u32)hz;
    outb(0x43, 0xb6);                       // channel 2, low byte then high byte, square wave
    outb(0x42, (u8)count);
    outb(0x42, (u8)(count >> 8));
    outb(0x61, inb(0x61) | 3);
}
// Real sound hardware, if the OS has a driver for it (src/drivers/sound/hda): its sound
// service mixes and plays the tunes; else the PC speaker plays one at a time, from here.
static int service_gone;                     // the service found no sound hardware
static SOUND_SERVICE *service(void) {
    static SOUND_SERVICE *s;
    static int looked;
    if (!looked) {
        looked = 1;
        s = config_table(&SOUND_SERVICE_ID);
        if (s && s->magic != SOUND_SERVICE_MAGIC) s = 0;
    }
    return service_gone ? 0 : s;
}
void sound_stop(void) {
    tune_at = 0; tone(0);
    if (service()) service()->stop();
}
void sound_play(const short *tune) {
    SOUND_SERVICE *s = service();
    if (s) {
        if (sound_muted) return;
        if (s->play(tune)) return;
        service_gone = 1;                   // no sound hardware after all: the speaker from now on
    }
    tune_at = tune;
    tone(tune[0]);
    note_end = time_us() + (u64)tune[1] * 1000;
}
int sound_stream(const short *lr, int frames) { return service() ? service()->stream(lr, frames) : -1; }
int sound_stream_waiting(void) { return service() ? service()->stream_waiting() : -1; }
void sound_stream_clear(void) { if (service()) service()->stream_clear(); }
int sound_volume(int level) {
    SOUND_SERVICE *s = service();
    if (!s) return -1;
    if (level >= 0) s->set_volume(level);
    return s->get_volume();
}
void sound_tick(void) {
    if (!tune_at || time_us() < note_end) return;
    tune_at += 2;
    if (!tune_at[0] && !tune_at[1]) { sound_stop(); return; }
    tone(tune_at[0]);
    note_end = time_us() + (u64)tune_at[1] * 1000;
}
void sound_wait(void) {
    while (tune_at) { sleep_ms(2); sound_tick(); }
    while (service() && service()->busy()) sleep_ms(2);
}

// ---------------------------------------------------------------- battery
// A ThinkPad keeps its battery's numbers in its embedded controller (EC, ports 0x62/0x66), as
// its ACPI code reads them for _BST and _BIF: 0x38 the first battery's state (bit 7: there;
// 0x20 charging, 0x40 discharging; low 3 bits 0: critical, 7: no readings), 0x46 bit 4 the AC
// adapter, and 0x81 a page number choosing what 0xa0.. shows (16-bit, low byte first):
//   page 0: remaining, full charge, -, -, current (mA, + charging), voltage (mV)
//   page 1: mode (bit 15: capacities in 10 mWh, else mAh), -, cycle count
//   page 2: design capacity, design voltage     page 4: chemistry   5: maker   6: model
// Only on a Lenovo ThinkPad (SMBIOS): choosing a page writes to the EC, and other makers' ECs
// keep other things there.
static int ec_wait(int bit, int want) {
    for (int i = 0; i < 20000; i++) { if ((inb(0x66) >> bit & 1) == want) return 1; BS->Stall(1); }
    return 0;
}
static int ec_read(u8 a) {                          // -1 if the EC didn't answer
    if (!ec_wait(1, 0)) return -1;
    outb(0x66, 0x80);
    if (!ec_wait(1, 0)) return -1;
    outb(0x62, a);
    if (!ec_wait(0, 1)) return -1;
    return inb(0x62);
}
static int ec_write(u8 a, u8 v) {
    if (!ec_wait(1, 0)) return 0;
    outb(0x66, 0x81);
    if (!ec_wait(1, 0)) return 0;
    outb(0x62, a);
    if (!ec_wait(1, 0)) return 0;
    outb(0x62, v);
    return ec_wait(1, 0);
}
// Page p's 16-bit words (n of them) from 0xa0, or 0. Read again if something else changed the
// page meanwhile (the firmware's own code may use it too).
static int ec_page(int p, int *w, int n) {
    for (int tries = 0; tries < 3; tries++) {
        if (!ec_write(0x81, (u8)p)) return 0;
        int ok = 1;
        for (int i = 0; i < n && ok; i++) {
            int lo = ec_read((u8)(0xa0 + i * 2)), hi = ec_read((u8)(0xa1 + i * 2));
            if (lo < 0 || hi < 0) ok = 0; else w[i] = lo | hi << 8;
        }
        if (ok && ec_read(0x81) == p) return 1;
    }
    return 0;
}
static int ec_text(int p, char *out, int max) {     // a page of text (up to 16 bytes)
    int w[8];
    out[0] = 0;
    if (!ec_page(p, w, 8)) return 0;
    int k = 0;
    for (int i = 0; i < 16 && k < max - 1; i++) {
        int c = w[i / 2] >> (i % 2 * 8) & 0xff;
        if (!c) break;
        out[k++] = c >= 32 && c < 127 ? (char)c : '?';
    }
    while (k && out[k - 1] == ' ') k--;
    out[k] = 0;
    return 1;
}
static const char *smbios_str(u8 *s, int index) {
    if (!index) return "";
    char *p = (char *)s + s[1];
    while (--index && *p) p += slen(p) + 1;
    return *p ? p : "";
}
static int is_thinkpad(void) {                      // SMBIOS type 1: LENOVO, version "ThinkPad ..."
    static EFI_GUID S3 = { 0xf2fd1544, 0x9794, 0x4a2c, { 0x99, 0x2e, 0xe5, 0xbb, 0xcf, 0x20, 0xe3, 0x94 } };
    static EFI_GUID S2 = { 0xeb9d2d31, 0x2d88, 0x11d3, { 0x9a, 0x16, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x4d } };
    u8 *e = config_table(&S3), *t = 0, *end = 0;
    if (e && memeq(e, "_SM3_", 5)) { t = (u8 *)*(u64 *)(e + 0x10); end = t + *(u32 *)(e + 0x0c); }
    else if ((e = config_table(&S2)) && memeq(e, "_SM_", 4)) { t = (u8 *)(UINTN)*(u32 *)(e + 0x18); end = t + *(u16 *)(e + 0x16); }
    while (t && t + 4 <= end && t[0] != 127 && t[1] >= 4) {
        if (t[0] == 1) return seq(smbios_str(t, t[4]), "LENOVO") && memeq(smbios_str(t, t[6]), "ThinkPad", 8);
        u8 *p = t + t[1];
        while (p + 1 < end && (p[0] || p[1])) p++;
        t = p + 2;
    }
    return 0;
}
int battery(BATTERY *b, int details) {
    static int known = -1;                          // a ThinkPad with an EC: 1, not: 0
    memset(b, 0, sizeof *b);
    b->now_mwh = b->full_mwh = b->design_mwh = b->cycles = -1;
    if (known < 0) known = is_thinkpad() && inb(0x66) != 0xff;
    if (!known) return 0;
    if (inb(0x66) & 1) inb(0x62);                   // something left unread: drop it
    int s = ec_read(0x38), ac = ec_read(0x46);
    if (s < 0 || ac < 0 || !(s & 0x80)) return 0;   // no answer, or no battery
    b->ac = ac >> 4 & 1;
    b->charging = (s & 0x20) != 0;
    b->discharging = !b->charging && (s & 0x40);
    b->critical = (s & 7) == 0;
    if ((s & 7) == 7) return 0;                     // there, but no readings
    int p0[6], p1[3], p2[2];
    if (!ec_page(0, p0, 6) || !ec_page(1, p1, 3)) return 0;
    int tens = p1[0] >> 15 & 1, have_design = details && ec_page(2, p2, 2);
    int mv = p0[5], ma = p0[4] >= 0x8000 ? p0[4] - 0x10000 : p0[4];
    // in mWh: 10 mWh units, or mAh (times the design voltage, or the voltage now)
    int vmul = have_design && p2[1] ? p2[1] : mv;
    #define MWH(x) (tens ? (x) * 10 : (int)((long long)(x) * vmul / 1000))
    b->now_mwh = MWH(p0[0]);
    b->full_mwh = MWH(p0[1]);
    if (have_design) b->design_mwh = MWH(p2[0]);
    #undef MWH
    b->mv = mv;
    b->ma = ma;
    b->mw = (int)((long long)(ma < 0 ? -ma : ma) * mv / 1000);
    b->cycles = p1[2];
    if (b->full_mwh > 0) {
        b->percent = (b->now_mwh * 100 + b->full_mwh / 2) / b->full_mwh;
        if (b->percent > 100) b->percent = 100;
    }
    if (details) { ec_text(4, b->chemistry, sizeof b->chemistry); ec_text(5, b->maker, sizeof b->maker); ec_text(6, b->model, sizeof b->model); }
    return 1;
}
