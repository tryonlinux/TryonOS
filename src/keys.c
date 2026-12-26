// Scoped game input. Protocol layouts follow UEFI 2.10 section 17.2; USB reports follow
// HID 1.11 Appendix B (boot keyboard). No firmware, Linux or vendor driver code is embedded.
#include "lib.h"

#define NK 320
#define QN 128
static int active, ps2, bios, usb_on, caps, extended, pause_bytes;
static EFI_HANDLE ps2_handle, usb_handle;
static u8 command_saved;
static int command_valid;
static u8 held[3][NK];                     // PS/2, USB, remaining firmware inputs
static u64 expiry[NK], repeat_at;
static int repeat_key;
static KEY_EVENT events[QN];
static int presses[QN], er, ew, pr, pw;
static int press_batch, press_end;
static int switch_to;                      // Alt+F1..F6 pressed: that terminal (1-6) goes on the screen
static char begun[8] = "auto";             // keys_begin's mode (to take the keyboard back)

static int canonical(int k) { return k >= 'A' && k <= 'Z' ? k + 32 : k; }
static int down(int k) { return k > 0 && k < NK && (held[0][k] || held[1][k] || held[2][k]); }
static void push_press(int k) {
    if (k < 0) return;
    if (pw - pr == QN) pr++;                // bounded queues; held state never depends on them
    presses[pw++ % QN] = k;
}
static int character(int k) {
    if (k >= K_LCTRL) return -1;
    int shift = down(K_LSHIFT) || down(K_RSHIFT);
    if (k >= 'a' && k <= 'z') {
        if (down(K_LCTRL) || down(K_RCTRL)) return CTRL(k);
        return shift != caps ? k - 32 : k;
    }
    if (shift) {
        const char *plain = "1234567890-=[]\\;'`,./", *upper = "!@#$%^&*()_+{}|:\"~<>?";
        for (int i = 0; plain[i]; i++) if (k == plain[i]) return upper[i];
    }
    return k;
}
static void change(int source, int k, int on) {
    if (k <= 0 || k >= NK) return;
    int was = down(k);
    held[source][k] = (u8)on;
    if (was == down(k)) return;
    if (ew - er == QN) er++;
    events[ew++ % QN] = (KEY_EVENT){ k, on };
    if (source == 2) return;               // firmware already supplies characters and repeat
    // Alt+F1..F6 still switch terminals (src/tasks.c) while a game has the keyboard
    TASK_SERVICE *ts = tasks();
    if (on && ts && k >= K_F1 && k <= K_F6 && (down(K_LALT) || down(K_RALT))) { switch_to = k - K_F1 + 1; return; }
    if (on) {
        push_press(character(k));
        if (k < K_LCTRL) { repeat_key = k; repeat_at = time_us() + 350000; }
    } else if (repeat_key == k) repeat_key = 0;
}

// Set 1 after the i8042's set-2 translation. E0 fake shifts (Print Screen) and E1 Pause
// sequences must not turn into a held Shift/Ctrl or an arrow. Typematic makes aren't edges.
static const u16 set1[128] = {
    [1]=K_ESC,[2]='1',[3]='2',[4]='3',[5]='4',[6]='5',[7]='6',[8]='7',[9]='8',[10]='9',[11]='0',
    [12]='-',[13]='=',[14]='\b',[15]='\t',[16]='q',[17]='w',[18]='e',[19]='r',[20]='t',[21]='y',
    [22]='u',[23]='i',[24]='o',[25]='p',[26]='[',[27]=']',[28]='\r',[29]=K_LCTRL,
    [30]='a',[31]='s',[32]='d',[33]='f',[34]='g',[35]='h',[36]='j',[37]='k',[38]='l',
    [39]=';',[40]='\'',[41]='`',[42]=K_LSHIFT,[43]='\\',[44]='z',[45]='x',[46]='c',
    [47]='v',[48]='b',[49]='n',[50]='m',[51]=',',[52]='.',[53]='/',[54]=K_RSHIFT,
    [55]='*',[56]=K_LALT,[57]=' ',[59]=K_F1,[60]=K_F2,[61]=K_F3,[62]=K_F4,[63]=K_F5,
    [64]=K_F6,[65]=K_F7,[66]=K_F8,[67]=K_F9,[68]=K_F10,[71]=K_HOME,[72]=K_UP,[73]=K_PGUP,
    [74]='-',[75]=K_LEFT,[77]=K_RIGHT,[78]='+',[79]=K_END,[80]=K_DOWN,[81]=K_PGDN,
    [82]=K_INS,[83]=K_DEL,[87]=0x115,[88]=0x116
};
static void scan(u8 b) {
    if (pause_bytes) { pause_bytes--; return; }
    if (b == 0xe1) { pause_bytes = 5; extended = 0; return; }
    if (b == 0xe0) { extended = 1; return; }
    int sc = b & 127, k = set1[sc], on = !(b & 128);
    if (extended) {
        if (sc == 29) k = K_RCTRL;
        else if (sc == 56) k = K_RALT;
        else if (sc == 91) k = K_LGUI;
        else if (sc == 92) k = K_RGUI;
        else if (sc != 28 && sc != 53 && !(sc >= 71 && sc <= 83)) k = 0;
    } else if (sc == 58) { if (on && !held[0][0]) caps = !caps; held[0][0] = on; }
    extended = 0;
    change(0, k, on);
}

static int usage(u8 u) {
    if (u >= 4 && u <= 29) return 'a' + u - 4;
    if (u >= 30 && u <= 38) return '1' + u - 30;
    if (u >= 58 && u <= 69) return K_F1 + u - 58;
    if (u >= 0xe0 && u <= 0xe7) return K_LCTRL + u - 0xe0;
    switch (u) {
    case 39: return '0'; case 40: case 88: return '\r'; case 41: return K_ESC;
    case 42: return '\b'; case 43: return '\t'; case 44: return ' ';
    case 45: return '-'; case 46: return '='; case 47: return '['; case 48: return ']';
    case 49: return '\\'; case 51: return ';'; case 52: return '\''; case 53: return '`';
    case 54: return ','; case 55: return '.'; case 56: case 84: return '/';
    case 73: return K_INS; case 74: return K_HOME; case 75: return K_PGUP;
    case 76: return K_DEL; case 77: return K_END; case 78: return K_PGDN;
    case 79: return K_RIGHT; case 80: return K_LEFT; case 81: return K_DOWN; case 82: return K_UP;
    default: return 0;
    }
}
static void report(const u8 *r, UINTN n) {
    if (n != 8) return;
    // ErrorRollOver / POSTFail / ErrorUndefined are not releases. Keep the last good state.
    for (int i = 2; i < 8; i++) if (r[i] >= 1 && r[i] <= 3) return;
    u8 next[NK] = {0};
    for (int i = 0; i < 8; i++) next[K_LCTRL + i] = (r[0] >> i) & 1;
    for (int i = 2; i < 8; i++) {
        int k = usage(r[i]);
        if (k) next[k] = 1;
        if (r[i] == 57) next[0] = 1;
    }
    if (next[0] && !held[1][0]) caps = !caps;
    held[1][0] = next[0];
    // Update modifiers first so simultaneous Shift+A produces 'A'.
    for (int k = K_LCTRL; k <= K_RGUI; k++) change(1, k, next[k]);
    for (int k = 1; k < K_LCTRL; k++) change(1, k, next[k]);
}

#ifndef KEYS_TEST
static u8 port_in(u16 p) { u8 v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static void port_out(u16 p, u8 v) { __asm__ volatile("outb %0, %1" :: "a"(v), "Nd"(p)); }
#else
static u8 port_in(u16 p);
static void port_out(u16 p, u8 v);
#endif
static int ready(int output) {
    for (int i = 0; i < 2000; i++) {
        u8 s = port_in(0x64);
        if (s == 0xff) return 0;
        if (output ? (s & 1) && !(s & 0x20) : !(s & 2)) return 1;
        BS->Stall(10);
    }
    return 0;
}
static int send(u16 port, u8 b) { if (!ready(0)) return 0; port_out(port, b); return 1; }
static void drain(void) {
    for (int i = 0; i < 64; i++) {
        u8 s = port_in(0x64);
        if (!(s & 1) || (s & 0x20) || s == 0xff) break;  // leave mouse bytes for its driver
        port_in(0x60);
    }
}
static int set_command(u8 c) { return send(0x64, 0x60) && send(0x60, c); }
static int ps2_start(void) {
    drain();
    if (!send(0x64, 0x20) || !ready(1)) return 0;
    command_saved = port_in(0x60); command_valid = 1;
    // Firmware should already have selected set 2 + translation. Don't guess on other modes.
    if (!(command_saved & 0x40)) return 0;
    if (!set_command(command_saved & ~0x11)) return 0; // enable keyboard, disable its IRQ
    if (!send(0x60, 0xf4) || !ready(1) || port_in(0x60) != 0xfa) return 0;
    return 1;
}

// Only disconnect keyboard leaf handles, never the USB host controller or its storage bus.
static EFI_GUID input_guid = {0x387477c1,0x69c7,0x11d2,{0x8e,0x39,0,0xa0,0xc9,0x69,0x72,0x3b}};
static EFI_GUID path_guid = {0x09576e91,0x6d3f,0x11d2,{0x8e,0x39,0,0xa0,0xc9,0x69,0x72,0x3b}};
static EFI_GUID usb_guid = {0x2b2f68d6,0x0cd2,0x44cf,{0x8e,0x8b,0xbb,0xa2,0x0b,0x1b,0x5b,0x75}};
typedef struct { u8 type, request; u16 value, index, length; } USB_REQUEST;
typedef struct { u8 length, type, number, alt, endpoints, class_, subclass, protocol, string; } USB_INTERFACE;
typedef struct __attribute__((packed)) { u8 length, type, address, attributes; u16 packet; u8 interval; } USB_ENDPOINT;
typedef struct USB_IO {
    EFI_STATUS (*control)(struct USB_IO *, USB_REQUEST *, u32, u32, void *, UINTN, u32 *);
    void *bulk;
    EFI_STATUS (*async_interrupt)(struct USB_IO *, u8, u8, UINTN, UINTN,
                                  EFI_STATUS (*)(void *, UINTN, void *, u32), void *);
    EFI_STATUS (*interrupt)(struct USB_IO *, u8, void *, UINTN *, UINTN, u32 *);
    void *iso, *async_iso, *device, *config;
    EFI_STATUS (*interface)(struct USB_IO *, USB_INTERFACE *);
    EFI_STATUS (*endpoint)(struct USB_IO *, u8, USB_ENDPOINT *);
    void *string, *languages, *reset;
} USB_IO;
static USB_IO *usb;
static USB_INTERFACE iface;
static u8 endpoint, old_protocol;
static int protocol_valid;
static u64 usb_interval;
static int usb_async;
// Callbacks only copy reports. Foreground code parses them at application TPL; a short
// TPL_NOTIFY critical section prevents the callback from changing the queue mid-copy.
static u8 usb_reports[32][8];
static u32 usb_read, usb_write;
static volatile int usb_fault;
static EFI_STATUS usb_report(void *data, UINTN n, void *context, u32 result) {
    (void)context;
    if (result) { usb_fault = 1; return 0; }
    if (!data || n != 8) return 0;
    if (usb_write - usb_read == 32) usb_read++;
    memcpy(usb_reports[usb_write++ % 32], data, 8);
    return 0;
}

static int control_on(USB_IO *io, u8 number, u8 type, u8 request, u16 value, u8 *data) {
    USB_REQUEST r = {type, request, value, number, data ? 1 : 0};
    u32 status = 0;
    return !ERR(io->control(io, &r, data ? 0 : 2, 100, data, r.length, &status)) && !status;
}
static int control(u8 type, u8 request, u16 value, u8 *data) { return control_on(usb, iface.number, type, request, value, data); }
static void reconnect(EFI_HANDLE *h) {
    if (!*h) return;
    EFI_STATUS s = BS->ConnectController(*h, 0, 0, 1);
    if (ERR(s)) s = BS->ConnectController(*h, 0, 0, 1);
    if (ERR(s)) print("keyboard: firmware reconnect failed; restart if input is unavailable\n");
    *h = 0;
}
static void usb_stop(void) {
    usb_on = 0;
    if (usb_async) {
        // Cancel before reconnecting firmware or allowing this image to be unloaded.
        usb->async_interrupt(usb, endpoint, 0, 0, 0, 0, 0);
        usb_async = 0;
    }
    if (usb_handle && protocol_valid) control(0x21, 0x0b, old_protocol, 0);
    protocol_valid = 0;
    reconnect(&usb_handle);
    usb = 0;
}

// ---------------------------------------------------------------- the mouse
static EFI_GUID pointer_guid = {0x31878c87,0x0b75,0x11d5,{0x9a,0x4f,0,0x90,0x27,0x3f,0xc1,0x4d}};
typedef struct { i32 x, y, z; u8 left, right; } POINTER_STATE;
typedef struct POINTER {
    EFI_STATUS (*reset)(struct POINTER *, u8);
    EFI_STATUS (*state)(struct POINTER *, POINTER_STATE *);
    void *wait;
    struct { u64 x, y, z; u8 left, right; } *mode;
} POINTER;
static MOUSE moved;
static int mouse_ps2, mouse_size, mouse_got;
static u8 mouse_packet[4], mouse_endpoint, mouse_number, mouse_protocol;
static EFI_HANDLE mouse_handle, usb_mouse_handle;     // taken from the firmware
static USB_IO *usb_mouse;
static POINTER *pointers[8];                            // or left with it
static int npointers;
static u8 mouse_reports[32][4];
static u32 mouse_out, mouse_in;

static void mouse_moved(int buttons, int dx, int dy, int wheel) {
    moved.pressed |= buttons & ~moved.buttons;
    moved.buttons = buttons;
    moved.dx += dx; moved.dy += dy; moved.wheel += wheel;
}
// A packet starts with a byte whose bit 3 is set, which finds the start again after a lost byte.
static void mouse_byte(u8 b) {
    if (!mouse_got && !(b & 8)) return;
    mouse_packet[mouse_got++] = b;
    if (mouse_got < mouse_size) return;
    mouse_got = 0;
    int f = mouse_packet[0], still = f & 0xc0;          // too fast to measure
    int z = mouse_size == 4 ? (mouse_packet[3] & 15) - (mouse_packet[3] & 8) * 2 : 0;
    mouse_moved(f & 7, still ? 0 : mouse_packet[1] - (f << 4 & 0x100), still ? 0 : (f << 3 & 0x100) - mouse_packet[2], z);
}
static EFI_STATUS mouse_report(void *data, UINTN n, void *context, u32 result) {
    (void)context;
    if (result || !data || n < 3) return 0;
    if (mouse_in - mouse_out == 32) mouse_out++;
    u8 *r = mouse_reports[mouse_in++ % 32];
    r[3] = 0;
    memcpy(r, data, n < 4 ? n : 4);
    return 0;
}
static int mouse_answer(void) {
    for (int i = 0; i < 2000; i++) {
        u8 s = port_in(0x64);
        if (s == 0xff) return -1;
        if (s & 1) {
            u8 b = port_in(0x60);
            if (s & 0x20) return b;
            scan(b);
        } else BS->Stall(10);
    }
    return -1;
}
// Movement already on its way can come before the acknowledgement.
static int mouse_send(u8 b) {
    if (!send(0x64, 0xd4) || !send(0x60, b)) return 0;
    for (int i = 0; i < 16; i++) {
        int a = mouse_answer();
        if (a == 0xfa) return 1;
        if (a < 0) return 0;
    }
    return 0;
}
static int mouse_start(void) {
    // Clocks on, interrupts off. The three rates ask for a wheel; mouse type 3 then has one.
    if (!send(0x64, 0xa8) || !set_command(command_saved & ~0x33) || !mouse_send(0xf6)) return 0;
    static const u8 rates[] = { 200, 100, 80 };
    for (int i = 0; i < 3; i++) if (!mouse_send(0xf3) || !mouse_send(rates[i])) return 0;
    if (!mouse_send(0xf2)) return 0;
    mouse_size = mouse_answer() == 3 ? 4 : 3;
    mouse_got = 0;
    return mouse_send(0xf4);
}
static void mouse_stop(void) {
    if (usb_mouse) {
        usb_mouse->async_interrupt(usb_mouse, mouse_endpoint, 0, 0, 0, 0, 0);
        control_on(usb_mouse, mouse_number, 0x21, 0x0b, mouse_protocol, 0);
        usb_mouse = 0;
    }
    reconnect(&usb_mouse_handle);
    if (mouse_ps2) { mouse_ps2 = 0; mouse_send(0xf5); }
    npointers = 0;
    memset(&moved, 0, sizeof moved);
}
static void ps2_stop(void) {
    if (command_valid) { drain(); set_command(command_saved); command_valid = 0; }
    ps2 = 0;
    reconnect(&ps2_handle);
    reconnect(&mouse_handle);
}
static int ps2_path(EFI_HANDLE h, u32 id) {
    u8 *p = 0;
    if (ERR(BS->HandleProtocol(h, &path_guid, (void **)&p)) || !p) return 0;
    for (int bytes = 0; bytes < 1024;) {
        int n = p[2] | p[3] << 8;
        if (n < 4 || n > 1024 - bytes || p[0] == 0x7f) return 0;
        // Both ACPI HID and extended HID nodes.
        if (p[0] == 2 && (p[1] == 1 || p[1] == 2) && n >= 12 && *(u32 *)(p + 4) == id) return 1;
        p += n; bytes += n;
    }
    return 0;
}
static void find_ps2(void) {
    if (bios) { ps2 = ps2_start(); if (!ps2) ps2_stop(); return; }
    EFI_HANDLE *h = 0; UINTN n = 0;
    if (ERR(BS->LocateHandleBuffer(2, &input_guid, 0, &n, &h))) return;
    for (UINTN i = 0; i < n; i++) {
        if (!ps2_path(h[i], 0x030341d0)) continue;      // PNP0303, the standard i8042 keyboard
        if (ERR(BS->DisconnectController(h[i], 0, 0))) continue;
        ps2_handle = h[i];
        ps2 = ps2_start();
        if (!ps2) ps2_stop();
        break;
    }
    BS->FreePool(h);
}
static void find_usb(void) {
    EFI_HANDLE *h = 0; UINTN n = 0;
    if (ERR(BS->LocateHandleBuffer(2, &usb_guid, 0, &n, &h))) return;
    for (UINTN i = 0; i < n; i++) {
        if (ERR(BS->HandleProtocol(h[i], &usb_guid, (void **)&usb)) || !usb) continue;
        if (ERR(usb->interface(usb, &iface)) || iface.class_ != 3 || iface.subclass != 1 || iface.protocol != 1) continue;
        endpoint = 0;
        for (u8 j = 0; j < iface.endpoints; j++) {
            USB_ENDPOINT e;
            if (!ERR(usb->endpoint(usb, j, &e)) && (e.address & 0x80) && (e.attributes & 3) == 3 && e.packet >= 8) {
                endpoint = e.address; usb_interval = (e.interval ? e.interval : 1) * 1000ull; break;
            }
        }
        if (!endpoint || ERR(BS->DisconnectController(h[i], 0, 0))) continue;
        usb_handle = h[i];
        // Reacquire after detaching the class driver; the USB bus still owns this interface.
        if (ERR(BS->HandleProtocol(h[i], &usb_guid, (void **)&usb))) { usb_stop(); continue; }
        protocol_valid = control(0xa1, 3, 0, &old_protocol); // GET_PROTOCOL
        if (!protocol_valid || !control(0x21, 0x0b, 0, 0)) { usb_stop(); continue; }
        usb_read = usb_write = 0; usb_fault = 0;
        if (ERR(usb->async_interrupt(usb, endpoint, 1, usb_interval / 1000, 8, usb_report, 0))) {
            usb_stop(); continue;
        }
        usb_async = usb_on = 1; break;                  // one USB keyboard plus the internal PS/2
    }
    BS->FreePool(h);
}
static void find_usb_mouse(void) {
    EFI_HANDLE *h = 0; UINTN n = 0;
    if (ERR(BS->LocateHandleBuffer(2, &usb_guid, 0, &n, &h))) return;
    for (UINTN i = 0; i < n && !usb_mouse; i++) {
        USB_IO *io = 0;
        USB_INTERFACE f;
        USB_ENDPOINT e;
        if (ERR(BS->HandleProtocol(h[i], &usb_guid, (void **)&io)) || !io) continue;
        if (ERR(io->interface(io, &f)) || f.class_ != 3 || f.subclass != 1 || f.protocol != 2) continue;
        int found = 0;
        for (u8 j = 0; j < f.endpoints && !found; j++)
            found = !ERR(io->endpoint(io, j, &e)) && (e.address & 0x80) && (e.attributes & 3) == 3 && e.packet >= 3;
        if (!found || ERR(BS->DisconnectController(h[i], 0, 0))) continue;
        usb_mouse_handle = h[i];
        mouse_endpoint = e.address; mouse_number = f.number; mouse_out = mouse_in = 0;
        if (!ERR(BS->HandleProtocol(h[i], &usb_guid, (void **)&io)) && control_on(io, f.number, 0xa1, 3, 0, &mouse_protocol) &&
            control_on(io, f.number, 0x21, 0x0b, 0, 0) &&
            !ERR(io->async_interrupt(io, e.address, 1, e.interval ? e.interval : 1, e.packet < 8 ? e.packet : 8, mouse_report, 0))) usb_mouse = io;
        else reconnect(&usb_mouse_handle);
    }
    BS->FreePool(h);
}
int mouse_begin(void) {
    if (!active) return 0;
    if (mouse_ps2 || usb_mouse || npointers) return 1;
    EFI_HANDLE *h = 0; UINTN n = 0;
    if (ps2) {
        if (!bios && !ERR(BS->LocateHandleBuffer(2, &pointer_guid, 0, &n, &h))) {
            for (UINTN i = 0; i < n && !mouse_handle; i++)      // PNP0F13, the standard PS/2 mouse
                if (ps2_path(h[i], 0x0f1341d0) && !ERR(BS->DisconnectController(h[i], 0, 0))) mouse_handle = h[i];
            BS->FreePool(h);
        }
        mouse_ps2 = mouse_start();
        if (!mouse_ps2) { set_command(command_saved & ~0x11); reconnect(&mouse_handle); }
    }
    if (!bios) find_usb_mouse();
    // Whatever else the firmware can read, such as a touchpad on I2C.
    if (!bios && !ERR(BS->LocateHandleBuffer(2, &pointer_guid, 0, &n, &h))) {
        for (UINTN i = 0; i < n && npointers < 8; i++) {
            POINTER *p = 0;
            if (!ERR(BS->HandleProtocol(h[i], &pointer_guid, (void **)&p)) && p) pointers[npointers++] = p;
        }
        BS->FreePool(h);
    }
    return mouse_ps2 || usb_mouse || npointers;
}
void mouse_read(MOUSE *m) {
    keys_poll();
    for (int i = 0; usb_mouse && i < 32; i++) {
        u8 r[4];
        UINTN tpl = BS->RaiseTPL(16);
        int have = mouse_out != mouse_in;
        if (have) memcpy(r, mouse_reports[mouse_out++ % 32], 4);
        BS->RestoreTPL(tpl);
        if (!have) break;
        mouse_moved(r[0] & 7, (signed char)r[1], (signed char)r[2], -(signed char)r[3]);
    }
    for (int i = 0; i < npointers; i++) {
        POINTER_STATE s;
        if (ERR(pointers[i]->state(pointers[i], &s))) continue;     // not ready: nothing changed
        int x = pointers[i]->mode && pointers[i]->mode->x ? (int)pointers[i]->mode->x : 1;
        int y = pointers[i]->mode && pointers[i]->mode->y ? (int)pointers[i]->mode->y : 1;
        mouse_moved((s.left ? 1 : 0) | (s.right ? 2 : 0), s.x * 4 / x, s.y * 4 / y, 0);
    }
    *m = moved;
    moved.dx = moved.dy = moved.wheel = moved.pressed = 0;
}

int keys_active(void) { return active; }
int keys_direct(void) { return ps2 || usb_on; }
const char *keys_backend(void) {
    return ps2 ? (usb_on ? "PS/2 + USB HID (real releases)" : "PS/2 (real releases)") :
        usb_on ? "USB HID (real releases)" : "firmware (estimated releases)";
}
int keys_begin(const char *mode) {
    if (active) return keys_direct();
    if (mode && slen(mode) < (int)sizeof begun) scpy(begun, mode);
    memset(held, 0, sizeof held); memset(expiry, 0, sizeof expiry);
    er = ew = pr = pw = caps = extended = pause_bytes = repeat_key = press_batch = 0;
    bios = 1;
    const CHAR16 *v = ST->FirmwareVendor; const char *name = "TryonOS BIOS bridge";
    for (int i = 0; ; i++) { if (!v || v[i] != (u8)name[i]) { bios = 0; break; } if (!name[i]) break; }
    active = 1;
    lib_hold(1);                                // (not preempted while it has the keyboard: src/tasks.c)
    if (!mode || seq(mode, "auto") || seq(mode, "ps2")) find_ps2();
    if (!bios && (!mode || seq(mode, "auto") || seq(mode, "usb"))) find_usb();
    return keys_direct();
}
void keys_end(void) {
    if (!active) return;
    mouse_stop(); usb_stop(); ps2_stop();
    firmware_keys_reset();
    active = 0;
    lib_hold(0);
    memset(held, 0, sizeof held);
    repeat_key = 0; er = ew = pr = pw = 0;
}
// A game in a terminal that isn't on the screen (src/tasks.c) waits, paused, and gives the
// keyboard back to the firmware meanwhile, so the other terminals have it.
static void hidden(TASK_SERVICE *ts) {
    keys_end();
    while (!ts->shown() && !ts->killed()) ts->wait(50000, 0);   // (killed: ended at its next turn)
    keys_begin(begun);
}
void keys_poll(void) {
    if (!active) return;
    TASK_SERVICE *ts = tasks();
    if (ts && !ts->shown()) hidden(ts);
    u64 now = time_us();
    if (ps2) for (int i = 0; i < 64; i++) {
        u8 s = port_in(0x64);
        if (!(s & 1) || s == 0xff || ((s & 0x20) && !mouse_ps2)) break;
        u8 b = port_in(0x60);
        if (s & 0x20) { mouse_byte(b); continue; }
        if (s & 0xc0) { extended = pause_bytes = 0; continue; }
        scan(b);
    }
    if (usb_on) {
        for (int i = 0; i < 32; i++) {
            u8 r[8];
            UINTN tpl = BS->RaiseTPL(16);
            int have = usb_read != usb_write;
            if (have) memcpy(r, usb_reports[usb_read++ % 32], 8);
            BS->RestoreTPL(tpl);
            if (!have) break;
            report(r, 8);
        }
        if (usb_fault) {
            for (int k = 1; k < NK; k++) change(1, k, 0);
            usb_stop();
        }
    }
    // Serial consoles and keyboards we didn't take over still work. BIOS reads temporarily
    // enter real mode and would compete with our i8042 reader, so skip them while owning it.
    if (!(bios && ps2)) for (int i = 0; i < 32; i++) {
        int c = firmware_key();
        if (c < 0) break;
        int k = canonical(c);
        if (k > 0 && k < NK) { change(2, k, 1); expiry[k] = now + 180000; }
        push_press(c);
    }
    for (int k = 1; k < NK; k++) if (held[2][k] && now >= expiry[k]) change(2, k, 0);
    if (repeat_key && down(repeat_key) && now >= repeat_at) {
        push_press(character(repeat_key)); repeat_at = now + 50000;
    }
    if (switch_to && ts) {
        int n = switch_to - 1;
        switch_to = 0;
        ts->show(n);
        if (!ts->shown()) hidden(ts);
    }
}
int key_held(int key) { keys_poll(); return down(canonical(key)); }
int key_event(KEY_EVENT *e) { keys_poll(); if (er == ew) return 0; *e = events[er++ % QN]; return 1; }
int keys_read(void) {
    // A game's while(pollkey() >= 0) drains one finite batch. Generating fresh repeat
    // events inside that loop can otherwise starve rendering on a slow machine.
    if (!press_batch) { keys_poll(); press_end = pw; press_batch = 1; }
    if (pr >= press_end || pr == pw) { press_batch = 0; return -1; }
    return presses[pr++ % QN];
}
