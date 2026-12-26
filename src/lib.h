// TryonOS runtime library: shared by the OS and by every program in \BIN.
#pragma once
#include "efi.h"

#ifdef __TINYC__     // tcc compiles this library too, for the .efi programs it makes (src/tcc)
#include <stdarg.h>
#define __builtin_va_list va_list
#define __builtin_va_arg va_arg
#define __builtin_va_end va_end
#define __builtin_ia32_pause() __asm__ volatile("pause")
double tcc_sqrt(double x);
#define __builtin_sqrt tcc_sqrt
#define __ATOMIC_SEQ_CST 5
static int tcc_atomic_add(volatile int *p, int v) { __asm__ volatile("lock xaddl %0, %1" : "+r"(v), "+m"(*p)); return v; }
#define __atomic_fetch_add(p, v, order) tcc_atomic_add((volatile int *)(p), (v))
#define __atomic_store_n(p, v, order) tcc_atomic_xchg((volatile int *)(p), (v))
static int tcc_atomic_xchg(volatile int *p, int v) { __asm__ volatile("xchgl %0, %1" : "+r"(v), "+m"(*p)); return v; }
#define __atomic_load_n(p, order) (*(volatile int *)(p))
#endif

extern SYSTEM_TABLE *ST;
extern BOOT_SERVICES *BS;
extern EFI_HANDLE IMAGE;      // this program's image handle
extern EFI_HANDLE BOOTDEV;    // the USB stick
extern FILE *vol;             // root directory of the USB stick
extern char cwd[400];         // current directory: "" (the top of the stick) or "\home\notes"
extern char args[400];        // command-line arguments (programs only)
extern char prog_name[64];    // the program's own name, as run ("lua" for /bin/lua.efi); "" if unknown
extern EFI_GUID LOADED_IMAGE_GUID;

#define TRYONOS_VERSION "0.1.0"

// Start-up. The OS calls lib_init; programs call prog_init, which also reads the
// current directory and arguments the shell passed in. Both return 0 on failure.
int lib_init(EFI_HANDLE image, SYSTEM_TABLE *st);

// Every program describes itself for `help`, e.g. ABOUT("<file>", "print a file").
// The text is stored inside the .EFI file, where the shell finds it.
#define ABOUT(usage, text) \
    __attribute__((used)) const char tryonos_about[] = "TRYONOS-ABOUT:" usage "\t" text;
int prog_init(EFI_HANDLE image, SYSTEM_TABLE *st);

// Memory and strings
void *malloc(UINTN n);
void free(void *p);
void *memset(void *d, int c, UINTN n);
void *memcpy(void *d, const void *s, UINTN n);
void *memmove(void *d, const void *s, UINTN n);
int slen(const char *s);
int seq(const char *a, const char *b);          // strings equal
int scmp(const char *a, const char *b);         // <0, 0, >0 like strcmp
int memeq(const void *a, const void *b, UINTN n);
int sieq(const char *a, const char *b);         // equal, ignoring case
void scpy(char *d, const char *s);
void scat(char *d, const char *s);
int upper(int c);

// Console output. putch turns '\n' into a new line; print supports %d %u(64-bit) %s %S(UTF-16) %c and widths.
void flush(void);
void putch(int c);
void putw(CHAR16 c);                            // any UTF-16 character, e.g. box drawing
void puts_(const char *s);
void print(const char *fmt, ...);
void con_attr(int attr);                        // foreground | background << 4
void con_clear(void);
void con_goto(int col, int row);
void con_size(int *cols, int *rows);
void con_cursor(int on);
int con_col(void);                              // the column the cursor is in
// The console's 16 colours, as 0x00RRGGBB, for attributes 0-15 (text) and 0-15 << 4
// (background): rgb, or the standard ones for 0. Text already on the screen keeps its old
// colours until it's drawn again. A program's colours last until it ends. Returns 0 if the
// console can't (only TryonOS's own console can).
int con_palette(const u32 *rgb);
typedef struct { u64 magic; u32 rgb[16], standard[16]; } CON_COLOURS;   // the console's, shared
#define CON_COLOURS_GUID { 0x5b7c2e91, 0x4d3a, 0x4f6e, { 0x8a, 0x17, 0xc2, 0x6e, 0x90, 0x3b, 0x5d, 0x48 } }
#define CON_COLOURS_MAGIC 0x73726f6c6f636e6full
// Pictures among the text (wiki's): con_cell gives a character cell's size in pixels (0 if
// the console can't do this: only TryonOS's own can). con_pixels puts a w x h picture
// (0xRRGGBB, stride pixels a row) at pixel x, y of the text area, clipped to it; text drawn
// there later covers it. con_hold(1) keeps changes off the screen until con_hold(0), so a
// screen can be drawn (text, then pictures) without flickering.
int con_cell(int *w, int *h);
int con_pixels(int x, int y, const u32 *px, int w, int h, int stride);
void con_hold(int on);
typedef struct {
    u64 magic;
    void (*cell)(int *w, int *h);
    void (*pixels)(int x, int y, const u32 *px, int w, int h, int stride);
    void (*hold)(int on);
} CON_PIXELS;
#define CON_PIXELS_GUID { 0x0f3e8a42, 0x91c7, 0x4b5d, { 0xa6, 0x2e, 0x7d, 0x14, 0xc8, 0x53, 0xe9, 0x0b } }
#define CON_PIXELS_MAGIC 0x736c6578697063ull

// Terminals (src/tasks.c, in the shell). Alt+F1..F6, or Ctrl+B then 1..6, show another
// terminal; each has its own shell, and the programs in them all keep running. The terminals
// take turns on the CPU (cooperative: no program is interrupted mid-step). Turns pass when a
// program waits for a key or sleeps, and when it calls time_us, prints, or reads a key after
// `due` has been set (every 20 ms when there's more than one terminal). Programs don't call this
// themselves: lib.c's key reads, waits, output and gfx_show do.
// A terminal can be split into panes (Ctrl+B % or ", like tmux), each with its own shell too.
enum { TERMS = 6, TERM_PANES = 16 };            // terminals; panes in all of them together
typedef struct {
    int state;                                  // 0 not started; T_PROMPT, T_BUSY, T_WAITING (its pane in use)
    int done;                                   // a command ended in one of its panes while you weren't in it
    int shown;                                  // it's the one on the screen
    char what[24];                              // the command its pane in use runs ("" at the prompt)
    int panes;                                  // how many panes it has
} TERM_INFO;
enum { T_PROMPT = 1, T_BUSY, T_WAITING };       // at the shell's prompt; running; waiting for a key
typedef struct {                                // a pane, for ps: what runs in it
    int pane, term;                             // its number (the task's: 0 is terminal 1's first) and its terminal (0-5)
    int state;                                  // T_PROMPT, T_BUSY, T_WAITING
    int cpu;                                    // % of the main core it had in the last second
    u64 cpu_ms;                                 // the main core's time it has had
    u64 secs;                                   // how long its command has run (0 at the prompt)
    char cmd[64];                               // its command line ("" at the prompt)
    int me, shown, killing;                     // the caller's pane; the pane in use; told to end
    int job, stopped;                           // its job number (help jobs; 0: it has a pane), and Ctrl+Z'd
} PROC_INFO;
// Services: drivers that stay loaded and work in the background (voiced, micd, whisperd,
// chatd, gpuchatd). Each lists itself when it starts (service_add), so ps and `service` show
// it. stop frees what it holds, takes its table away and ends its timer. Its code stays
// loaded: a program that still has its table then hears "not loaded" instead of crashing.
// Starting it again loads it anew.
enum { SERVICES = 8 };
typedef struct {
    char name[16], what[48];                    // "whisperd", "tiny.en"
    int (*state)(int *pct);                     // 1 ready, 0 loading (pct done), -1 failed or stopped
    void (*stop)(void);
    u64 (*mem)(void);                           // bytes it holds
    u64 since;                                  // the TSC when it started (service_up: seconds since)
} SERVICE_INFO;                                 // (a free slot has name[0] == 0)
void service_add(const char *name, const char *what, int (*state)(int *pct), void (*stop)(void), u64 (*mem)(void));
SERVICE_INFO *services(void);                   // SERVICES slots, or 0 (no terminals)
SERVICE_INFO *service_find(const char *name);   // a running one, or 0
int service_stop(const char *name);             // 1 if it was running
u64 service_up(const SERVICE_INFO *s);          // seconds since it started
typedef struct {
    u64 magic;
    volatile int *due;                          // set when another terminal should have a turn
    void (*yield)(void);                        // a turn for the others (if any is ready)
    int (*key)(void);                           // the next key typed into this terminal, or -1
    void (*wait)(u64 us, int keys);             // for us microseconds (0: no limit), or until a key (keys)
    int (*shown)(void);                         // 1 if the calling terminal is on the screen
    u32 *(*run_id)(void);                       // this terminal's current run (lib.c's run, alloc_big)
    void (*gfx)(void (*redraw)(void));          // gfx_start/gfx_end: what puts its picture back
    int (*list)(TERM_INFO *t);                  // TERMS entries; returns the calling terminal's number (0-5)
    int (*show)(int n);                         // put terminal n (0-5) on the screen, starting it if needed
    void (*doing)(const char *what);            // the shell: what this terminal runs now ("" none)
    int (*pane)(int op);                        // the terminal on the screen: '%' split it side by side,
                                                // '"' one above the other, 'z' zoom (or not), 'o' the
                                                // next pane; 0x100 + n: pane n's terminal, with
                                                // pane n in use; 1 if done
    int (*procs)(PROC_INFO *p);                 // what runs in each pane (TERM_PANES at most): how many
    int (*kill)(int pane);                      // end pane's program (at the prompt: close the pane); 1 if asked
    int (*killed)(void);                        // this pane's program is to end (lib.c ends it)
    SERVICE_INFO *svcs;                         // SERVICES of them
    // Preemption: a program's code (lo..hi), and what ends it when killed. Its turn can then
    // be taken from it in the middle of its own code, but not while *hold (returned) is set:
    // lib.c holds it in files, parallel and direct keys. lo 0: nothing here may be (the shell).
    volatile int *(*code)(u64 lo, u64 hi, void (*end)(int crashed));   // end: killed, or crashed (never returns then)
    const char *preempt;                        // "on (...)" or "off: why" (ps shows it)
    // Jobs (help jobs): op '&' starts cmd as one (its number); 'f' puts job n (0: the newest) in
    // this pane, and returns when it ends or is stopped (its number; 0 none; -1 no pane here);
    // 'b' lets job n go on (its number); 'e': 1 if this shell is to end after its command.
    int (*job)(int op, int n, const char *cmd);
    const char *(*once)(void);                  // a cmd & shell: its command (0: an ordinary shell)
    const char *(*note)(void);                  // what this shell is to say at its prompt (0 none)
} TASK_SERVICE;
#define TASK_SERVICE_GUID { 0x4c9d2e71, 0x3a58, 0x4f0b, { 0x86, 0x1d, 0x5e, 0xa7, 0x20, 0xc4, 0x9b, 0x36 } }
#define TASK_SERVICE_MAGIC 0x736b7361746d7269ull
TASK_SERVICE *tasks(void);                      // the service, or 0 (the firmware's console; tests)
// Ending a program from deep inside it: lib_setjmp in efi_main (0 the first time), then
// lib_longjmp(env, 1) from anywhere makes that lib_setjmp return 1. (Not UEFI's Exit: that
// only works for the program started last, which with terminals may be another one.)
typedef u64 LIB_JMP[30];
int lib_setjmp(LIB_JMP env) __attribute__((returns_twice));
void lib_longjmp(LIB_JMP env, int value) __attribute__((noreturn));
void tasks_found(TASK_SERVICE *t);              // (the shell: its own, as soon as it's made)
void files_share(void);                         // (the shell, once: its exFAT is every program's, lib.c)

// Keyboard. Printable and control characters come back as themselves (Ctrl+S = 19);
// special keys as K_* values.
enum { K_UP = 0x101, K_DOWN, K_RIGHT, K_LEFT, K_HOME, K_END, K_INS, K_DEL, K_PGUP, K_PGDN,
       K_F1, K_F2, K_F3, K_F4, K_F5, K_F6, K_F7, K_F8, K_F9, K_F10, K_ESC = 0x117,
       K_RESIZE = 0x11f };                      // the screen (a pane: src/tasks.c) changed size: con_size again
#define CTRL(c) ((c) & 0x1f)
void con_resizes(int on);                       // getkey/pollkey give K_RESIZE (off: it's dropped)
int getkey(void);                               // waits for a key
int pollkey(void);                              // a key, or -1 if none is waiting
int getkey_ms(int ms);                          // a key, or -1 after ms (resting meanwhile, as getkey)
// Direct input is scoped to a game/keytest. Shell input remains with the firmware.
enum { K_LCTRL = 0x120, K_LSHIFT, K_LALT, K_LGUI, K_RCTRL, K_RSHIFT, K_RALT, K_RGUI };
typedef struct { int key, down; } KEY_EVENT;     // canonical lowercase key, press=1 / release=0
int keys_begin(const char *mode);               // auto, ps2, usb, firmware; idempotent
void keys_end(void);                            // restore firmware ownership; idempotent
void keys_poll(void);
int keys_active(void);
int keys_direct(void);
const char *keys_backend(void);
int key_held(int key);
int key_event(KEY_EVENT *event);                // independent of pollkey's press queue
int keys_read(void);                            // internal: press/repeat queue
// A mouse, touchpad or TrackPoint, after keys_begin. keys_end gives it back too.
typedef struct { int dx, dy, wheel, buttons, pressed; } MOUSE;   // dy and wheel grow downwards; buttons: 1 left, 2 right, 4 middle
int mouse_begin(void);                          // 1 if there is one
void mouse_read(MOUSE *m);                      // movement and new presses since the last call, and what is held now
int firmware_key(void);                         // internal: never calls the direct reader
void lib_hold(int on);                          // internal: no preempting this pane while on (src/tasks.c)
int firmware_key_ex(u32 *shift);                // internal: the firmware's next key and its Shift/Ctrl/Alt
void firmware_keys_reset(void);                 // discard buffered game input at handoff
int readline(char *buf, int max);               // line input with echo; -1 if Ctrl+C

// Arguments: splits s into words, in place (quotes keep spaces: "my notes.txt" or 'my notes.txt').
// Returns how many.
int split(char *s, char **words, int max);

// Sizes as people read them: 512 bytes, 14.2 KB, 3.1 MB, 7.8 GB
void print_size(u64 bytes);

// The machine
void cpuid(u32 leaf, u32 r[4]);                 // the CPU describes itself (see Intel's manuals)
int cpu_count(void);                            // CPU cores the firmware has started
void memory_info(u64 *total, u64 *free, u64 *largest_free);   // RAM, from the firmware's memory map
int disk_info(u64 *size, u64 *free, char *label);             // the USB stick; label: 64 bytes

// Big memory: whole 4 KB pages, for model weights and other large buffers. 0 if there isn't enough.
void *alloc_big(UINTN bytes);
void *alloc_big_below(UINTN bytes, u64 limit);   // ending below limit
void free_big(void *p);                          // (big blocks are freed when the program ends anyway)
void *config_table(EFI_GUID *id);                // a UEFI configuration table, 0 if there is none

// All CPU cores. parallel(fn, n, arg) calls fn(0, arg) ... fn(n-1, arg), spread over every
// core, and returns when all are done. Other cores only help between cores_start() and
// cores_stop() (while stopped they rest and parallel uses this core alone), and a program
// must call cores_stop() before it ends. Work run this way must not print or use files.
int enable_avx2(void);                          // turn on AVX2 (fast vector math) if the CPU has it:
                                                // 1 if on. Call it before cores_start.
int cpu_turbo(char *report);                    // every core at full speed; report: what happened
int cpu_stats(int *busy, int *celsius);         // the main core's busy % since last call, CPU °C (-1: unknown)
int cores_start(void);                          // returns how many cores will work
void cores_stop(void);
void parallel(void (*fn)(int i, void *arg), int n, void *arg);

// Graphics: the screen as pixels. gfx_start gives a picture in memory, w x h pixels, each
// 0xRRGGBB; draw into it, then gfx_show puts it on the screen. 0 if there is no graphics.
// gfx_end clears the screen for text again.
u32 *gfx_start(int *w, int *h);
void gfx_show(void);
void gfx_end(void);
void gfx_size(int *w, int *h);                   // the picture's size, after gfx_start
// Screen modes: a mode's size (0 if none), the mode in use outside games, and the mode games
// switch to (-1: none). gfx_setting, when set, stands in for /home/.screen's game= value.
int gfx_mode_info(int mode, int *w, int *h);
int gfx_mode_now(void);
int gfx_game_mode(void);
int gfx_find_mode(const char *size);             // the mode that is "1920x1080", or -1
int gfx_set_shell_mode(int mode);                // the shell's mode, now (screen size): 1 if set
void gfx_apply_shell_mode(void);                 // at start: /home/.screen's shell= size
void screen_fast(void);                          // make the screen's memory write-combining (fast)
extern const char *gfx_setting;
extern int gfx_sharp;           // 1 before gfx_start: a picture pixel for each screen pixel, however big the
                                // screen (for photos; games get bigger pixels on big screens)
void gfx_clear(u32 color);
void gfx_pixel(int x, int y, u32 color);
void gfx_line(int x0, int y0, int x1, int y1, u32 color);
void gfx_rect(int x, int y, int w, int h, u32 color);           // a filled box, clipped to the screen
void gfx_circle(int cx, int cy, int r, u32 color);               // a filled circle
void gfx_text(int x, int y, int scale, u32 color, const char *s);   // A-Z 0-9 : - . ! and space
int gfx_text_width(const char *s, int scale);
const u8 *gfx_glyph(int c);    // c's 5x7 picture (7 rows, 5 bits: 16 is the left), any printable ASCII but space; 0 if none

// Sound, from the PC speaker: one square-wave tone at a time, like old computers.
// A tune is pairs of {pitch in Hz, length in ms}, ending with 0; pitch 0 is a rest.
// sound_play starts one and returns at once; call sound_tick often (games do it every
// frame) to move on to the next note. sound_wait plays the rest of it, sound_stop cuts it.
void sound_play(const short *tune);
void sound_tick(void);
void sound_wait(void);

// The battery, from a ThinkPad's embedded controller (the numbers its ACPI _BST/_BIF read).
// 1 if there's one it can read (a ThinkPad, for now); details: also the design capacity
// and the chemistry, maker and model (a little slower). -1: not known.
typedef struct {
    int percent;                                // charge, 0-100
    int ac, charging, discharging, critical;    // plugged in; what the battery is doing
    int now_mwh, full_mwh, design_mwh;          // energy now, when full, when new
    int mw, mv, ma;                             // power in or out; voltage; current (+ charging)
    int cycles;
    char chemistry[8], maker[20], model[20];
} BATTERY;
int battery(BATTERY *b, int details);
void sound_stop(void);
extern int sound_muted;
int sound_volume(int level);                    // 0-10 sets it (and returns it); -1 only asks.
                                                // -1 back: no volume here (the PC speaker)
// The OS's sound service, when it has real sound hardware (src/drivers/sound/hda): it mixes
// up to 4 tunes at once and keeps them playing between frames. Found as a UEFI configuration
// table; lib's sound_* use it when it's there, else the PC speaker.
typedef struct {
    u64 magic;
    int (*play)(const short *tune);             // 1: playing; 0: no sound hardware after all
    void (*stop)(void);                         // all of them
    int (*busy)(void);                          // 1 while any is playing
    void (*set_volume)(int level);              // 0-10
    int (*get_volume)(void);
    int (*stream)(const short *lr, int frames); // recorded sound, 48 kHz stereo: how many it took
    int (*stream_waiting)(void);                // frames handed over and not played yet
    void (*stream_clear)(void);                 // forget them (pause, skip)
} SOUND_SERVICE;
// Recorded sound (a .wav, music) through the service: 48 kHz 16-bit stereo pairs. Returns how
// many frames it took (it holds 2 s), or -1 with no sound hardware.
int sound_stream(const short *lr, int frames);
int sound_stream_waiting(void);                 // -1 with no sound hardware
void sound_stream_clear(void);
#define SOUND_SERVICE_MAGIC 0x6563697672657364ull
static EFI_GUID SOUND_SERVICE_ID = { 0x2f8a6c41, 0x93d7, 0x4b52, { 0xae, 0x10, 0x6d, 0x2c, 0x84, 0xf9, 0x37, 0x5b } };

// The built-in microphones, kept recording by micd (src/bin/system/micd.c, ThinkPad build): the
// last 30 s of sound, 16 kHz mono, numbered from when micd started. A UEFI configuration table.
typedef struct {
    u64 magic;
    int (*state)(void);                         // 1 recording, 0 starting, -1 failed (why: reason)
    const char *(*why)(void);
    u64 (*now)(void);                           // samples heard so far
    u32 (*get)(u64 from, i16 *out, u32 n);      // samples from..from+n (those still kept): how many
    int (*wake)(int on);                        // "hey paddy" listening: 1 on, 0 off, -1 just ask
    int (*heard)(u64 *from, u64 *to);           // with wake on: the next stretch of speech, 1 if any
} MIC_SERVICE;
#define MIC_SERVICE_MAGIC 0x6563697672656369ull
#define MIC_RATE 16000
// whisper kept loaded by whisperd (src/bin/system/whisperd.c), for "hey paddy": started at boot
// when wake is on, and by wake on.
typedef struct {
    u64 magic;
    int (*state)(int *pct);                     // 1 ready, 0 loading (pct done), -1 failed
    int (*text)(const i16 *s, u32 n, char *out, int max);   // 16 kHz mono -> the words; -1 not ready
} WHISPER_SERVICE;
#define WHISPER_SERVICE_MAGIC 0x6563697672657377ull
static EFI_GUID WHISPER_SERVICE_ID = { 0x8c3f2b61, 0x7a4e, 0x4d19, { 0xb5, 0x02, 0x6e, 0x91, 0x3d, 0xc7, 0x48, 0xa2 } };
// A chat model kept loaded for "hey paddy": by chatd (src/bin/system/chatd.c) on the CPU, or by
// gpuchatd (src/bin/system/gpuchatd.c) on the NVIDIA GPU. Started at boot when wake is on (the
// one wake ai names), and by wake on.
typedef struct {
    u64 magic;
    int (*state)(int *pct);                     // 1 ready, 2 loaded but needs prepare, 0 loading (pct), -1 failed
    const char *(*model)(void);                 // what it was started with: "4b"
    int (*ask)(const char *text, char *reply, int max, int speak);   // answers, shown (and spoken) as it's written; -1 not ready
    int (*prepare)(void);                       // (state 2) the GPU started and the model put on it: seconds; from the shell
    const u8 *(*file)(u64 *size, const char **path);   // the model file, in memory (chat/gpuchat borrow it), or 0
    int (*on_gpu)(void);                        // 1: it's on the GPU now; 0: the CPU (or not ready yet)
} CHAT_SERVICE;
#define CHAT_SERVICE_MAGIC 0x6563697672746863ull
static EFI_GUID CHAT_SERVICE_ID = { 0x2b7d9e44, 0x15a3, 0x4c8f, { 0x9e, 0x61, 0x3a, 0xd0, 0x7c, 0x58, 0xe2, 0x19 } };
static EFI_GUID GPUCHAT_SERVICE_ID = { 0x6e1a3c58, 0x92d7, 0x4b0e, { 0x8f, 0x24, 0x5b, 0xc9, 0x01, 0x7d, 0xa3, 0x66 } };
static EFI_GUID MIC_SERVICE_ID = {0x5d1e7a93, 0x4c2b, 0x4f86, { 0x8a, 0x31, 0x0e, 0x6b, 0x92, 0xd4, 0x17, 0xc8 } };

// Time
void sleep_ms(u64 ms);
u64 ticks_ms(void);                             // milliseconds since midnight (from the clock)
int get_time(EFI_TIME *t);                      // the date and time from the clock: 0 if it can't be read
u64 time_us(void);                              // microseconds since the program started (CPU cycle counter)

// Math (math.c): there is no C library, so these are our own.
double m_floor(double x);
double m_sqrt(double x);
double m_exp(double x);
double m_log(double x);                         // natural log, x > 0
double m_sin(double x);
double m_cos(double x);
double m_ldexp(double x, int k);                // x * 2^k
double m_pow(double x, double y);               // x > 0
double m_atan2(double y, double x);             // the angle to (x, y), -pi..pi

// Files, relative to the current directory. Names may be paths: games/x.bas, ../notes, /home/a. /EFI (what makes the stick boot) is protected:
// opening anything there for writing fails.
int is_protected(const char *name);             // would changing <name> touch /EFI?
void full_path(const char *name, char *out);    // "../x" -> "\\home\\x": the full path, from the top
int valid_path(const char *path);               // a name, or names joined with / (.. allowed)
CHAR16 *mkpath(const char *name);
FILE *fopen_(const char *name, u64 mode, u64 attr);
FILE_INFO *finfo(FILE *f);                      // points to a shared buffer
int kind(const char *name);                     // 0 = missing, 1 = file, 2 = directory
int valid_name(const char *name);
char *read_file(const char *name, UINTN *len);  // malloc'd copy, 0 if it fails
int write_file(const char *name, const void *data, UINTN len);
// Settings files (/home/.startup ...): a line "key value" (or "key=value") each
int conf_get(const char *path, const char *key, char *out, int max);     // 1 if the key is there
int conf_set(const char *path, const char *key, const char *value);      // replaces or adds its line
void page(const char *text, UINTN len);       // show text a screenful at a time (Space, Enter, q)

// Files by their full path from the top of the stick, e.g. "/models/qwen3.gguf".
i64 file_size_abs(const char *path);            // -1 if it doesn't exist
int read_abs(const char *path, void *buf, u64 size, void (*progress)(u64 bytes_done));
int list_dir_abs(const char *path, char names[][64], int max);   // names of the entries; returns how many

// Runs /bin/<name>.efi with arguments, in the current directory. Returns 0 if there is
// no such program. If capture is given, what the program prints is also copied there.
int run_program(const char *name, const char *args, char *capture, int capture_max);
// Where program <name> is: "/bin/games/snake.efi" (1), or 0 if there's none. Aliases count.
int find_program(const char *name, char *path);
const char *real_name(const char *name);        // the program an alias stands for (rm -> del)
extern const char *const program_aliases[][2];  // { alias, program }, ending with { 0, 0 }

// Pipes: `help | grep game | more`. The shell runs each command in turn; what one prints is
// caught (not shown) and handed to the next as its input.
int run_piped(const char *name, const char *args, const char *input, UINTN input_len,
              char *capture, int capture_max);  // capture 0: output goes to the screen
void capture_begin(char *buf, int max, int quiet);   // catch what's printed from now on
int capture_end(void);                          // stop; returns how many bytes were caught
extern const char *piped;                       // the input piped into this program, or 0
extern UINTN piped_len;
extern int output_caught;                       // 1 if what this program prints is going into a pipe
// The text a filter works on: the file named, or the piped input when none is named. Prints
// the trouble ("no such file") and returns 0 if there's neither. Free it when done.
char *read_input(const char *name, const char *prog, UINTN *len);
