// Parser and ownership tests run on the host; no real I/O ports are touched.
#define KEYS_TEST
#include "../src/keys.c"
extern int printf(const char *, ...);
extern void exit(int);
SYSTEM_TABLE *ST;
BOOT_SERVICES *BS;
static u64 clock_us;
static int resets, cancels;
static int fw = -1, connects, disconnects, fail_connect, fail_disconnect, fail_control;
static int saved_write, controller_pending, controller_command;
static u8 packet[8];

#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
u64 time_us(void) { return clock_us; }
void firmware_keys_reset(void) { resets++; fw = -1; }
static UINTN raise_tpl(UINTN n) { (void)n; return 4; }
static void restore_tpl(UINTN n) { (void)n; }
int firmware_key(void) { int k = fw; fw = -1; return k; }
TASK_SERVICE *tasks(void) { return 0; }         // (no terminals here)
void lib_hold(int on) { (void)on; }
int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
void scpy(char *d, const char *s) { while ((*d++ = *s++)) ; }
int seq(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
void print(const char *f, ...) { (void)f; }
static EFI_STATUS stall(UINTN n) { clock_us += n; return 0; }
static EFI_STATUS connect(EFI_HANDLE h, EFI_HANDLE *a, void *p, u8 r) {
    (void)a; (void)p; (void)r; CHECK(h); connects++; return fail_connect ? 0x8000000000000007ull : 0;
}
static EFI_STATUS disconnect(EFI_HANDLE h, EFI_HANDLE d, EFI_HANDLE c) {
    (void)h; (void)d; (void)c; disconnects++; return fail_disconnect ? 0x8000000000000007ull : 0;
}
static EFI_STATUS usb_control(USB_IO *u, USB_REQUEST *r, u32 d, u32 t, void *b, UINTN n, u32 *s) {
    (void)u; (void)d; (void)t; (void)n; *s = 0;
    if (r->request == 3 && b) *(u8 *)b = 1;
    return fail_control ? 0x8000000000000007ull : 0;
}
static EFI_STATUS async_interrupt(USB_IO *u, u8 e, u8 start, UINTN interval, UINTN length,
                                  EFI_STATUS (*callback)(void *, UINTN, void *, u32), void *ctx) {
    (void)u; (void)e; (void)interval; (void)length; (void)callback; (void)ctx;
    if (!start) cancels++;
    return 0;
}
static u8 port_in(u16 p) {
    if (p == 0x64) return controller_pending ? 1 : 0;
    int result = controller_pending; controller_pending = 0; return result;
}
static void port_out(u16 p, u8 v) {
    if (p == 0x64 && v == 0x20) controller_pending = 0x45;
    if (p == 0x64 && v == 0x60) controller_command = 1;
    if (p == 0x60) {
        if (controller_command) { saved_write = v; controller_command = 0; }
        else if (v == 0xf4) controller_pending = 0xfa;
    }
}
static void reset(void) {
    keys_end(); clock_us = 1000000; keys_begin("firmware"); fw = -1;
}
static void edge(int k, int d) { KEY_EVENT e; CHECK(key_event(&e)); CHECK(e.key == k && e.down == d); }
static void no_edge(void) { KEY_EVENT e; CHECK(!key_event(&e)); }
int main(void) {
    static BOOT_SERVICES bs;
    static SYSTEM_TABLE st;
    static CHAR16 vendor[] = {'t','e','s','t',0};
    BS = &bs; ST = &st; st.FirmwareVendor = vendor;
    bs.RaiseTPL = raise_tpl; bs.RestoreTPL = restore_tpl; bs.Stall = stall; bs.ConnectController = connect; bs.DisconnectController = disconnect;
    reset();
    scan(0xe0); scan(0x4b); scan(0x1e); // Left + A
    CHECK(key_held(K_LEFT) && key_held('A')); edge(K_LEFT, 1); edge('a', 1);
    scan(0x1e); no_edge();            // typematic is not another press edge
    scan(0xe0); scan(0xcb); CHECK(!key_held(K_LEFT) && key_held('a')); edge(K_LEFT, 0);
    scan(0x9e); edge('a', 0); CHECK(!key_held('a'));
    reset(); scan(0xe1); scan(0x1d); scan(0x45); scan(0xe1); scan(0x9d); scan(0xc5); no_edge();
    scan(0xe0); scan(0x2a); scan(0xe0); scan(0x37); no_edge(); CHECK(!key_held(K_LSHIFT));
    scan(0xe0); scan(0x1d); scan(0x2e); CHECK(keys_read() == CTRL('c'));
    scan(0xae); scan(0xe0); scan(0x9d); CHECK(!key_held(K_RCTRL));
    reset(); scan(0x2a); scan(0x1e); CHECK(keys_read() == 'A');
    scan(0xaa); scan(0x9e); CHECK(!key_held(K_LSHIFT));
    reset(); scan(0x1e); CHECK(keys_read() == 'a'); clock_us += 349000; CHECK(keys_read() == -1);
    clock_us += 1000; CHECK(keys_read() == 'a'); scan(0x9e); clock_us += 500000; CHECK(keys_read() == -1);
    reset();
    u8 r[8] = {2,0,4,80,0,0,0,0}; report(r,8); // Shift+A+Left
    CHECK(key_held('a') && key_held(K_LEFT) && key_held(K_LSHIFT));
    CHECK(keys_read() == 'A'); CHECK(keys_read() == K_LEFT);
    r[2] = 1; report(r,8); CHECK(key_held('a')); // rollover keeps last state
    r[2] = 0; report(r,7); CHECK(key_held('a')); // short report ignored
    report(r,8); CHECK(!key_held('a') && key_held(K_LEFT));
    memset(r,0,8); report(r,8); CHECK(!key_held(K_LEFT) && !key_held(K_LSHIFT));
    reset(); scan(0x1e); r[2] = 4; report(r,8); edge('a',1); no_edge();
    scan(0x9e); CHECK(key_held('a')); no_edge(); memset(r,0,8); report(r,8); edge('a',0);
    reset(); fw = 'W'; CHECK(keys_read() == 'W'); CHECK(key_held('w')); edge('w',1);
    clock_us += 179999; CHECK(key_held('w')); clock_us++; CHECK(!key_held('w')); edge('w',0);
    reset(); for (int i = 0; i < 200; i++) { scan(0x1e); scan(0x9e); }
    CHECK(!key_held('a')); CHECK(ew-er <= QN && pw-pr <= QN);
    reset(); CHECK(ps2_start()); CHECK(saved_write == 0x44); ps2 = 1; ps2_handle = (void *)1;
    int old = connects; keys_end(); CHECK(saved_write == 0x45 && connects == old+1);
    keys_end(); CHECK(connects == old+1); // repeated cleanup is harmless
    reset(); static USB_IO u; u.control = usb_control; u.async_interrupt = async_interrupt;
    usb = &u; usb_handle = (void *)2; usb_on = 1; protocol_valid = 1; old_protocol = 1;
    usb_async = 1; usb_read = usb_write = 0; usb_fault = 0;
    packet[2] = 4; usb_report(packet,8,0,0); keys_poll(); CHECK(key_held('a'));
    clock_us += 1000000; CHECK(key_held('a')); // silence isn't a release
    memset(packet,0,8); usb_report(packet,8,0,0); keys_poll(); CHECK(!key_held('a'));
    packet[2]=4; usb_report(packet,8,0,0); keys_poll();
    usb_report(0,0,0,2); keys_poll();
    CHECK(!usb_on && !key_held('a') && !usb_handle && cancels == 1); keys_end();
    CHECK(resets > 0);
    reset(); scan(0x1e); CHECK(keys_read() == 'a');
    clock_us += 1000000; CHECK(keys_read() == -1); // finite batch even when repeat is overdue
    CHECK(keys_read() == 'a'); CHECK(keys_read() == -1); scan(0x9e);
    // The mouse: signs, a wheel, a click shorter than a frame, and finding the start again after a lost byte.
    MOUSE m;
    reset(); mouse_size = 4;
    static const u8 mouse[] = { 0x18, 0xfb, 7, 0x0f,  0x29, 3, 0xfe, 1,  0x08, 0, 0, 0 };  // left 5, up 7, wheel up; then left button, right 3, down 2, wheel down
    for (int i = 0; i < 4; i++) mouse_byte(mouse[i]);
    mouse_read(&m); CHECK(m.dx == -5 && m.dy == -7 && m.wheel == -1 && !m.buttons && !m.pressed);
    for (int i = 4; i < 12; i++) mouse_byte(mouse[i]);
    mouse_read(&m); CHECK(m.dx == 3 && m.dy == 2 && m.wheel == 1 && !m.buttons && m.pressed == 1);
    mouse_read(&m); CHECK(!m.dx && !m.dy && !m.wheel && !m.pressed);
    mouse_size = 3; mouse_byte(0x01); mouse_byte(0x0a); mouse_byte(9); mouse_byte(0);   // the first is not a start
    mouse_read(&m); CHECK(m.dx == 9 && !m.dy && m.buttons == 2 && m.pressed == 2);
    mouse_byte(0x4a); mouse_byte(200); mouse_byte(200); mouse_read(&m); CHECK(!m.dx && !m.dy && m.buttons == 2 && !m.pressed);
    keys_end(); mouse_read(&m); CHECK(!m.buttons);
    printf("keyboard and mouse parser/state/cleanup tests passed\n");
    return 0;
}
