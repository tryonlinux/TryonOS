// TryonOS BASIC: a Microsoft BASIC interpreter for TryonOS.
//
// It runs programs written for Microsoft BASIC on the Commodore 64 (BASIC V2) and on
// the PC (GW-BASIC / BASICA). It works in one of two modes, chosen per program:
//   classic: like C64 / old Microsoft BASIC. Keywords are found even with no spaces
//            ("FORI=1TO9"), only the first 2 letters of a variable name count, numbers
//            print with 9 digits, and PETSCII screen codes and common POKEs work.
//   gw:      like GW-BASIC. Long variable names, keywords need spaces around them,
//            numbers print with 7 digits, and CLS / LOCATE / COLOR / INKEY$ / WHILE work.
// Text programs are checked to pick the mode; C64 .PRG files use classic mode and
// GW-BASIC tokenized .BAS files use gw mode. "basic -c64" or "basic -gw" forces one.
//
// Usage: basic [-c64|-gw] [program]
#include "../../lib.h"

ABOUT("[file]", "BASIC: runs Microsoft, GW-BASIC and C64 programs")


#define MAXSTR 255
#define MAXTOK 600
static int classic;           // 1 = C64 / classic Microsoft BASIC, 0 = GW-BASIC
static int forced_mode = -1;  // set by -c64 / -gw

// ================================================================ keywords
// X(name, spelling, also-a-keyword-in-classic-mode)
#define KEYWORDS \
 X(END,"END",1) X(FOR,"FOR",1) X(NEXT,"NEXT",1) X(DATA,"DATA",1) X(INPUT,"INPUT",1) X(DIM,"DIM",1) \
 X(READ,"READ",1) X(LET,"LET",1) X(GOTO,"GOTO",1) X(RUN,"RUN",1) X(IF,"IF",1) X(RESTORE,"RESTORE",1) \
 X(GOSUB,"GOSUB",1) X(RETURN,"RETURN",1) X(REM,"REM",1) X(STOP,"STOP",1) X(ON,"ON",1) X(WAIT,"WAIT",1) \
 X(LOAD,"LOAD",1) X(SAVE,"SAVE",1) X(VERIFY,"VERIFY",1) X(DEF,"DEF",1) X(POKE,"POKE",1) X(PRINT,"PRINT",1) \
 X(CONT,"CONT",1) X(LIST,"LIST",1) X(CLR,"CLR",1) X(CMD,"CMD",1) X(SYS,"SYS",1) X(OPEN,"OPEN",1) \
 X(CLOSE,"CLOSE",1) X(GET,"GET",1) X(NEW,"NEW",1) X(TAB,"TAB(",1) X(TO,"TO",1) X(FN,"FN",1) X(SPC,"SPC(",1) \
 X(THEN,"THEN",1) X(NOT,"NOT",1) X(STEP,"STEP",1) X(AND,"AND",1) X(OR,"OR",1) X(SGN,"SGN",1) X(INT,"INT",1) \
 X(ABS,"ABS",1) X(USR,"USR",1) X(FRE,"FRE",1) X(POS,"POS",1) X(SQR,"SQR",1) X(RND,"RND",1) X(LOG,"LOG",1) \
 X(EXP,"EXP",1) X(COS,"COS",1) X(SIN,"SIN",1) X(TAN,"TAN",1) X(ATN,"ATN",1) X(PEEK,"PEEK",1) X(LEN,"LEN",1) \
 X(STRS,"STR$",1) X(VAL,"VAL",1) X(ASC,"ASC",1) X(CHRS,"CHR$",1) X(LEFTS,"LEFT$",1) X(RIGHTS,"RIGHT$",1) \
 X(MIDS,"MID$",1) X(GO,"GO",1) X(PI,"{PI}",1) \
 X(ELSE,"ELSE",0) X(CLS,"CLS",0) X(LOCATE,"LOCATE",0) X(COLOR,"COLOR",0) X(BEEP,"BEEP",0) X(WIDTH,"WIDTH",0) \
 X(RANDOMIZE,"RANDOMIZE",0) X(SWAP,"SWAP",0) X(WHILE,"WHILE",0) X(WEND,"WEND",0) X(KEY,"KEY",0) \
 X(DEFINT,"DEFINT",0) X(DEFSNG,"DEFSNG",0) X(DEFDBL,"DEFDBL",0) X(DEFSTR,"DEFSTR",0) X(ERASE,"ERASE",0) \
 X(SYSTEM,"SYSTEM",1) X(CLEAR,"CLEAR",0) X(SLEEP,"SLEEP",0) X(LINE,"LINE",0) X(BYE,"BYE",1) X(QUIT,"QUIT",1) \
 X(FILES,"FILES",1) X(TRON,"TRON",0) X(TROFF,"TROFF",0) X(OPTION,"OPTION",0) X(SOUND,"SOUND",0) \
 X(PLAY,"PLAY",0) X(SCREEN,"SCREEN",0) X(USING,"USING",0) X(OFF,"OFF",0) X(XOR,"XOR",0) X(EQV,"EQV",0) \
 X(IMP,"IMP",0) X(MOD,"MOD",0) X(INKEYS,"INKEY$",0) X(FIX,"FIX",0) X(CINT,"CINT",0) X(CSNG,"CSNG",0) \
 X(CDBL,"CDBL",0) X(INSTR,"INSTR",0) X(SPACES,"SPACE$",0) X(STRINGS,"STRING$",0) X(HEXS,"HEX$",0) \
 X(OCTS,"OCT$",0) X(TIMER,"TIMER",0) X(CSRLIN,"CSRLIN",0) X(LCASES,"LCASE$",0) X(UCASES,"UCASE$",0) \
 X(RESUME,"RESUME",0) X(ERROR,"ERROR",0) X(PSET,"PSET",0) X(PRESET,"PRESET",0) X(CIRCLE,"CIRCLE",0) \
 X(WRITE,"WRITE",0) X(KILL,"KILL",0) X(PAINT,"PAINT",0) X(DRAW,"DRAW",0)
// (No room for more: tokens are one byte. OPEN's OUTPUT, APPEND and AS are read as words, and
// ERR, ERL, EOF, LOF and POINT as names: see read_word and e_atom.)

enum {
#define X(id, s, c) T_##id,
    KEYWORDS
#undef X
    T_COUNT
};
static const char *kw_name[] = {
#define X(id, s, c) s,
    KEYWORDS
#undef X
};
static const u8 kw_classic[] = {
#define X(id, s, c) c,
    KEYWORDS
#undef X
};
#define TOK(id) (0x80 + T_##id)
_Static_assert(T_COUNT <= 127, "too many keywords");

// ================================================================ errors
enum { E_SYNTAX, E_RETURN, E_DATA, E_QTY, E_OVERFLOW, E_MEMORY, E_LINE, E_SUBSCRIPT, E_REDIM,
       E_DIV0, E_DIRECT, E_TYPE, E_STRLONG, E_CONT, E_UNDEF_FN, E_NEXT, E_FILE, E_WEND, E_WHILE,
       E_UNSUP, E_PROTECTED, E_BADFILE, E_FILEOPEN, E_PASTEND, E_MODE, E_NORESUME, E_RESUME,
       E_DEVICE, E_USER };
static const char *err_c64[] = {
    "SYNTAX", "RETURN WITHOUT GOSUB", "OUT OF DATA", "ILLEGAL QUANTITY", "OVERFLOW", "OUT OF MEMORY",
    "UNDEF'D STATEMENT", "BAD SUBSCRIPT", "REDIM'D ARRAY", "DIVISION BY ZERO", "ILLEGAL DIRECT",
    "TYPE MISMATCH", "STRING TOO LONG", "CAN'T CONTINUE", "UNDEF'D FUNCTION", "NEXT WITHOUT FOR",
    "FILE NOT FOUND", "WEND WITHOUT WHILE", "WHILE WITHOUT WEND", "NOT SUPPORTED", "PROTECTED FILE",
    "FILE NOT OPEN", "FILE OPEN", "INPUT PAST END", "BAD FILE MODE", "NO RESUME", "RESUME WITHOUT ERROR",
    "DEVICE NOT PRESENT", "UNPRINTABLE" };
static const char *err_gw[] = {
    "Syntax error", "RETURN without GOSUB", "Out of DATA", "Illegal function call", "Overflow",
    "Out of memory", "Undefined line number", "Subscript out of range", "Duplicate Definition",
    "Division by zero", "Illegal direct", "Type mismatch", "String too long", "Can't continue",
    "Undefined user function", "NEXT without FOR", "File not found", "WEND without WHILE",
    "WHILE without WEND", "Feature not supported", "Protected file", "Bad file number",
    "File already open", "Input past end", "Bad file mode", "No RESUME", "RESUME without error",
    "Device unavailable", "Unprintable error" };
// GW-BASIC's number for each (what ERR gives, and ERROR n makes)
static const u8 gw_errnum[] = { 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 15, 17, 18, 1, 53, 30, 29, 73, 70,
                                52, 55, 62, 54, 19, 20, 68, 0 };
_Static_assert(sizeof gw_errnum == E_USER + 1, "a number for each error");

// Files a program opens (OPEN), by number: their whole text is kept in memory, and written
// back to the stick at CLOSE (and when the program ends).
enum { NFILES = 16 };
typedef struct {
    char mode;              // 0 closed, 'I' input, 'O' output, 'A' append, 'S' the screen (C64
                            // devices 3 and 4), 'C' the C64 disk drive's command channel
    char name[120];
    char *data;
    UINTN len, cap, pos;
    int col;                // for PRINT #'s commas and TAB
} BFile;
static BFile bfiles[NFILES];
static BFile *sink;         // where PRINT is going now: 0 is the screen
static int file_st;         // the C64's ST: 64 at the end of a file
static void close_all(void);
static BFile *file_of(int n);
static int file_eof(BFile *f);
static u64 pace_t0, pace_n;  // basic -slow: see pace

// ON ERROR GOTO: where errors go, and what RESUME needs
static int on_error_line, in_handler, err_num, err_line, user_errnum, trapped_code;
static int stmt_li, resume_li;
static u8 *stmt_p, *resume_p;
// Our own setjmp/longjmp for the UEFI (Microsoft x64) calling convention: errors jump
// straight back to the prompt from anywhere inside the interpreter.
__attribute__((returns_twice)) int b_setjmp(u64 *buf);
__attribute__((noreturn)) void b_longjmp(u64 *buf, int v);
__asm__(
    ".intel_syntax noprefix\n"
    ".globl b_setjmp\n"
    "b_setjmp:\n"
    "  mov [rcx], rbx\n  mov [rcx+8], rbp\n  mov [rcx+16], rdi\n  mov [rcx+24], rsi\n"
    "  mov [rcx+32], r12\n  mov [rcx+40], r13\n  mov [rcx+48], r14\n  mov [rcx+56], r15\n"
    "  lea rdx, [rsp+8]\n  mov [rcx+64], rdx\n  mov rdx, [rsp]\n  mov [rcx+72], rdx\n"
    "  movdqu [rcx+80], xmm6\n  movdqu [rcx+96], xmm7\n  movdqu [rcx+112], xmm8\n"
    "  movdqu [rcx+128], xmm9\n  movdqu [rcx+144], xmm10\n  movdqu [rcx+160], xmm11\n"
    "  movdqu [rcx+176], xmm12\n  movdqu [rcx+192], xmm13\n  movdqu [rcx+208], xmm14\n"
    "  movdqu [rcx+224], xmm15\n"
    "  xor eax, eax\n  ret\n"
    ".globl b_longjmp\n"
    "b_longjmp:\n"
    "  mov rbx, [rcx]\n  mov rbp, [rcx+8]\n  mov rdi, [rcx+16]\n  mov rsi, [rcx+24]\n"
    "  mov r12, [rcx+32]\n  mov r13, [rcx+40]\n  mov r14, [rcx+48]\n  mov r15, [rcx+56]\n"
    "  movdqu xmm6, [rcx+80]\n  movdqu xmm7, [rcx+96]\n  movdqu xmm8, [rcx+112]\n"
    "  movdqu xmm9, [rcx+128]\n  movdqu xmm10, [rcx+144]\n  movdqu xmm11, [rcx+160]\n"
    "  movdqu xmm12, [rcx+176]\n  movdqu xmm13, [rcx+192]\n  movdqu xmm14, [rcx+208]\n"
    "  movdqu xmm15, [rcx+224]\n"
    "  mov eax, edx\n  mov rsp, [rcx+64]\n  jmp qword ptr [rcx+72]\n"
    ".att_syntax\n");
static u64 jb[30];
static int errcode;
static const char *errwhat;   // extra detail for E_UNSUP
__attribute__((noreturn)) static void error(int e) { errcode = e; sink = 0; b_longjmp(jb, 1); }
__attribute__((noreturn)) static void unsupported(const char *what) { errwhat = what; error(E_UNSUP); }

// ================================================================ math (no libc here)
#define PI_ 3.14159265358979323846
#define LN2 0.69314718055994530942
#define BIG 1.70141183e38      // the largest number Microsoft BASIC can hold
static double fix_(double x) { return x < 0 ? -m_floor(-x) : m_floor(x); }
static double atan_(double x) {
    int neg = x < 0, inv = 0;
    if (neg) x = -x;
    if (x > 1) { x = 1 / x; inv = 1; }
    x = x / (1 + m_sqrt(1 + x * x));       // atan(x) = 2 atan(x / (1 + sqrt(1 + x^2)))
    x = x / (1 + m_sqrt(1 + x * x));
    double t = x, s = x, x2 = x * x;
    for (int i = 1; i < 40; i++) { t *= -x2; s += t / (2 * i + 1); }
    s *= 4;
    if (inv) s = PI_ / 2 - s;
    return neg ? -s : s;
}
static double check(double x) {
    if (x != x || x > BIG || x < -BIG) error(E_OVERFLOW);
    return x;
}
static double pow_(double x, double y) {
    if (y == m_floor(y) && y > -1e9 && y < 1e9) {           // whole powers: exact, like BASIC
        i64 n = (i64)y; double r = 1, b = x;
        if (n < 0) { if (x == 0) error(E_DIV0); n = -n; b = 1 / x; }
        while (n) { if (n & 1) r *= b; b *= b; n >>= 1; if (r > 1e300 || r < -1e300) error(E_OVERFLOW); }
        return check(r);
    }
    if (x < 0) error(E_QTY);
    if (x == 0) return 0;
    return check(m_exp(y * m_log(x)));
}

// Numbers print with 9 significant digits on a C64 and 7 in GW-BASIC, a leading space or
// minus sign, no leading zero (.5), and E notation outside 0.01 ... 10^digits.
static void fmt_num(double x, char *o) {
    char *q = o;
    *q++ = x < 0 ? '-' : ' ';
    if (x < 0) x = -x;
    if (x == 0) { *q++ = '0'; *q = 0; return; }
    int digs = classic ? 9 : 7, e = 0;
    static const double p10[] = {1e0,1e1,1e2,1e3,1e4,1e5,1e6,1e7,1e8,1e9,1e10,1e11,1e12,1e13,1e14,1e15,1e16};
    double m = x;
    while (m >= 1e16) { m /= 1e16; e += 16; }
    while (m < 1) { m *= 1e8; e -= 8; }
    while (m >= 10) { m /= 10; e++; }
    u64 v = (u64)(m * p10[digs - 1] + 0.5);
    if (v >= (u64)p10[digs]) { v /= 10; e++; }
    char d[20];
    for (int i = digs - 1; i >= 0; i--) { d[i] = (char)('0' + v % 10); v /= 10; }
    int nd = digs;
    while (nd > 1 && d[nd - 1] == '0') nd--;
    if (e >= digs || e < -2) {
        *q++ = d[0];
        if (nd > 1) { *q++ = '.'; for (int i = 1; i < nd; i++) *q++ = d[i]; }
        *q++ = 'E'; *q++ = e < 0 ? '-' : '+';
        if (e < 0) e = -e;
        if (e >= 100) *q++ = (char)('0' + e / 100);
        *q++ = (char)('0' + e / 10 % 10); *q++ = (char)('0' + e % 10);
    } else if (e >= 0) {
        for (int i = 0; i <= e; i++) *q++ = i < nd ? d[i] : '0';
        if (nd > e + 1) { *q++ = '.'; for (int i = e + 1; i < nd; i++) *q++ = d[i]; }
    } else {
        *q++ = '.';
        for (int i = -1; i > e; i--) *q++ = '0';
        for (int i = 0; i < nd; i++) *q++ = d[i];
    }
    *q = 0;
}

static int is_letter(int c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
static int is_digit(int c) { return c >= '0' && c <= '9'; }

// Reads a number (no sign) at *s and moves *s past it. Handles 1.5E-3, 1D5, &HFF, &O17.
static double scale10(double m, int e) {
    static const double t[] = {1e0,1e1,1e2,1e3,1e4,1e5,1e6,1e7,1e8,1e9,1e10,1e11,1e12,1e13,1e14,1e15,
                               1e16,1e17,1e18,1e19,1e20,1e21,1e22};
    while (e > 22) { m *= 1e22; e -= 22; }
    while (e < -22) { m /= 1e22; e += 22; }
    return e >= 0 ? m * t[e] : m / t[-e];
}
static double read_number(const u8 **ps) {
    const u8 *s = *ps;
    if (*s == '&') {
        s++;
        int base = 8;
        if (upper(*s) == 'H') { base = 16; s++; } else if (upper(*s) == 'O') s++;
        i64 v = 0;
        for (;;) {
            int c = upper(*s), d;
            if (is_digit(c)) d = c - '0';
            else if (base == 16 && c >= 'A' && c <= 'F') d = c - 'A' + 10;
            else break;
            if (d >= base) break;
            v = v * base + d; s++;
        }
        *ps = s;
        if (v > 65535) error(E_OVERFLOW);
        return (double)(v > 32767 ? v - 65536 : v);
    }
    u64 mant = 0; int nd = 0, e10 = 0;
    while (is_digit(*s)) { if (nd < 18) { mant = mant * 10 + (*s - '0'); if (mant) nd++; } else e10++; s++; }
    if (*s == '.') {
        s++;
        while (is_digit(*s)) { if (nd < 18) { mant = mant * 10 + (*s - '0'); if (mant) nd++; e10--; } s++; }
    }
    int c = upper(*s);
    if ((c == 'E' || c == 'D') && (is_digit(s[1]) || ((s[1] == '-' || s[1] == '+') && is_digit(s[2])))) {
        s++;
        int neg = *s == '-';
        if (*s == '-' || *s == '+') s++;
        int x = 0;
        while (is_digit(*s)) { if (x < 10000) x = x * 10 + (*s - '0'); s++; }
        e10 += neg ? -x : x;
    }
    if (*s == '!' || *s == '#' || *s == '%') s++;
    *ps = s;
    return check(scale10((double)mant, e10));
}

// ================================================================ program storage and tokenizing
typedef struct { int num; u8 *tok; } Line;
static Line *lines;
static int nlines, caplines;

// PETSCII control codes, written {name} in text listings (the usual petcat names).
static const struct { const char *n; u8 c; } pet_names[] = {
    {"wht",5},{"white",5},{"ret",13},{"swlc",14},{"down",17},{"rvon",18},{"rvs on",18},{"rvs",18},
    {"home",19},{"del",20},{"red",28},{"rght",29},{"right",29},{"grn",30},{"green",30},{"blu",31},
    {"blue",31},{"orng",129},{"orange",129},{"f1",133},{"f3",134},{"f5",135},{"f7",136},{"f2",137},
    {"f4",138},{"f6",139},{"f8",140},{"sret",141},{"swuc",142},{"blk",144},{"black",144},{"up",145},
    {"rvof",146},{"rvs off",146},{"clr",147},{"clear",147},{"inst",148},{"brn",149},{"brown",149},
    {"lred",150},{"gry1",151},{"gry2",152},{"lgrn",153},{"lblu",154},{"gry3",155},{"pur",156},
    {"purple",156},{"left",157},{"yel",158},{"yellow",158},{"cyn",159},{"cyan",159},
};
#define NPET ((int)(sizeof pet_names / sizeof pet_names[0]))

// Reads "{name}", "{3 down}" or "{$a0}" at s. Returns the end, or 0 if it is not one.
static const char *read_brace(const char *s, int *code, int *count) {
    char in[24]; int n = 0;
    const char *e = s + 1;
    while (*e && *e != '}' && n < 23) in[n++] = *e++;
    if (*e != '}') return 0;
    in[n] = 0;
    char *nm = in;
    *count = 1;
    if (is_digit(*nm)) {
        int k = 0;
        while (is_digit(*nm)) k = k * 10 + (*nm++ - '0');
        while (*nm == ' ') nm++;
        *count = k > 0 && k < 100 ? k : 1;
    }
    if (*nm == '$') {
        int v = 0;
        for (nm++; *nm; nm++) {
            int c = upper(*nm);
            v = v * 16 + (is_digit(c) ? c - '0' : c - 'A' + 10);
        }
        *code = v & 0xff;
        return v ? e + 1 : 0;
    }
    for (int i = 0; i < NPET; i++) if (sieq(nm, pet_names[i].n)) { *code = pet_names[i].c; return e + 1; }
    return 0;
}

// Keyword whose spelling is at s (any case), longest match; -1 if none.
static int kw_at(const char *s, int *len) {
    int best = -1, bl = 0;
    for (int k = 0; k < T_COUNT; k++) {
        if (classic && !kw_classic[k]) continue;
        const char *n = kw_name[k];
        int i = 0;
        while (n[i] && upper((u8)s[i]) == n[i]) i++;
        if (!n[i] && i > bl) { best = k; bl = i; }
    }
    *len = bl;
    return best;
}
// Keyword spelled exactly s[0..n) (any case); -1 if none.
static int kw_exact(const char *s, int n) {
    for (int k = 0; k < T_COUNT; k++) {
        const char *w = kw_name[k];
        int i = 0;
        while (i < n && w[i] && upper((u8)s[i]) == w[i]) i++;
        if (i == n && !w[i]) return k;
    }
    return -1;
}

static int hint_classic;       // GW-style tokenizing saw signs of crunched C64 code ("FORI=1TO9")

// Turns program text into tokens: keywords become one byte (0x80 + keyword number),
// everything else stays as text. Strings, REM and DATA are kept exactly as written.
static int tokenize(const char *s, u8 *o) {
    int n = 0, quote = 0, start = 1;
#define EMIT(c) do { if (n < MAXTOK - 1) o[n++] = (u8)(c); } while (0)
    while (*s) {
        u8 c = (u8)*s;
        if (quote) {
            int code, cnt;
            const char *e;
            if (c == '"') quote = 0;
            else if (c == '{' && (e = read_brace(s, &code, &cnt))) { while (cnt--) EMIT(code); s = e; continue; }
            EMIT(c); s++; continue;
        }
        int k = -1, len = 0;
        if (c == '"') { quote = 1; EMIT(c); s++; start = 0; continue; }
        if (c == ' ') { EMIT(c); s++; continue; }
        if (c == ':') { EMIT(c); s++; start = 1; continue; }
        if (c == '?') { EMIT(TOK(PRINT)); s++; start = 0; continue; }
        if (c == 0xff) { EMIT(TOK(PI)); s++; continue; }
        if (c == '\'') { EMIT(TOK(REM)); while (*s) EMIT(*s++); break; }
        if (c == '{' && (k = kw_at(s, &len)) == T_PI) { EMIT(TOK(PI)); s += len; continue; }
        if (is_letter(c)) {
            if (classic) {
                k = kw_at(s, &len);
                if (k < 0) { EMIT(upper(c)); s++; start = 0; continue; }
                s += len;
            } else {
                const char *e = s;
                while (is_letter(*e) || is_digit(*e) || *e == '.') e++;
                int rl = (int)(e - s);
                if (start && rl > 3 && kw_exact(s, 3) == T_REM) { k = T_REM; s += 3; }   // REMARK...
                else if ((*e == '$' || *e == '(') && (k = kw_exact(s, rl + 1)) >= 0) s = e + 1;
                else if ((k = kw_exact(s, rl)) >= 0) s = e;
                else {
                    // GOTO100, THEN20: a keyword stuck to a line number
                    static const u8 glue[] = {T_GOTO, T_GOSUB, T_THEN, T_ELSE, T_RUN, T_LIST, T_RESTORE, T_TO, T_STEP};
                    for (int g = 0; g < (int)sizeof glue && k < 0; g++) {
                        int kl = slen(kw_name[glue[g]]);
                        if (rl <= kl || kw_exact(s, kl) != glue[g]) continue;
                        int all = 1;
                        for (int i = kl; i < rl; i++) if (!is_digit(s[i])) all = 0;
                        if (all) { k = glue[g]; s += kl; }
                    }
                    // A word straight after a number, ')' or a closing quote ("1TOS1", "X)THEN"):
                    // no variable can go there, so it must start with a keyword.
                    int pn = n;
                    while (pn > 0 && o[pn - 1] == ' ') pn--;
                    u8 prev = pn ? o[pn - 1] : 0;
                    if (k < 0 && (is_digit(prev) || prev == '.' || prev == ')' || (prev == '"' && !quote))) {
                        static const u8 ops[] = {T_THEN, T_TO, T_STEP, T_AND, T_OR, T_XOR, T_MOD, T_EQV,
                                                 T_IMP, T_GOTO, T_GOSUB, T_ELSE};
                        for (int g = 0; g < (int)sizeof ops && k < 0; g++) {
                            int kl = slen(kw_name[ops[g]]);
                            if (rl > kl && kw_exact(s, kl) == ops[g]) { k = ops[g]; s += kl; }
                        }
                    }
                    if (k < 0 && rl > 2 && upper(s[0]) == 'F' && upper(s[1]) == 'N') { k = T_FN; s += 2; }
                    if (k < 0) {
                        // Signs of crunched code: a statement starting "PRINTX" / "IFA>B", or "XTHEN".
                        static const u8 stm[] = {T_PRINT, T_IF, T_GOTO, T_GOSUB, T_INPUT, T_NEXT, T_POKE,
                                                 T_RETURN, T_DIM, T_READ, T_GET, T_FOR};
                        const char *after = e;
                        while (*after == ' ') after++;
                        if (*after == '$' || *after == '%') { after++; while (*after == ' ') after++; }
                        for (int g = 0; g < (int)sizeof stm; g++) {
                            int kl = slen(kw_name[stm[g]]);
                            if (start && rl > kl && kw_exact(s, kl) == stm[g] && *after != '=' && *after != '(') hint_classic++;
                        }
                        for (int i = 1; i + 4 <= rl; i++) if (kw_exact(s + i, 4) == T_THEN) hint_classic++;
                        while (s < e) EMIT(upper(*s++));
                        start = 0;
                        continue;
                    }
                }
            }
            EMIT(0x80 + k);
            start = (k == T_THEN || k == T_ELSE);
            if (k == T_REM) { while (*s) EMIT(*s++); break; }
            if (k == T_DATA) {
                int q = 0;
                while (*s && (q || *s != ':')) { if (*s == '"') q = !q; EMIT(*s++); }
            }
            continue;
        }
        if (is_digit(c) || (c == '.' && is_digit(s[1])) || c == '&') {
            const u8 *e = (const u8 *)s;
            if (c == '&') { e++; if (is_letter(*e)) e++; while (is_digit(*e) || (upper(*e) >= 'A' && upper(*e) <= 'F')) e++; }
            else {
                while (is_digit(*e) || *e == '.') e++;
                int u = upper(*e);
                if ((u == 'E' || u == 'D') && (is_digit(e[1]) || ((e[1] == '-' || e[1] == '+') && is_digit(e[2])))) {
                    e += 2;
                    while (is_digit(*e)) e++;
                }
                if (*e == '!' || *e == '#' || *e == '%') e++;
            }
            while (s < (const char *)e) EMIT(upper(*s++));
            start = 0;
            continue;
        }
        EMIT(c); s++;
        start = 0;
    }
    o[n] = 0;
    return n;
#undef EMIT
}

static int find_line(int num, int *exact) {          // index of the first line >= num
    int lo = 0, hi = nlines;
    while (lo < hi) { int m = (lo + hi) / 2; if (lines[m].num < num) lo = m + 1; else hi = m; }
    *exact = lo < nlines && lines[lo].num == num;
    return lo;
}
static void clear_all(void);
static void store_line(int num, const char *text) {
    u8 tok[MAXTOK];
    while (*text == ' ') text++;
    int len = tokenize(text, tok);
    int exact, i = find_line(num, &exact);
    if (exact) { free(lines[i].tok); memmove(&lines[i], &lines[i + 1], (nlines - i - 1) * sizeof(Line)); nlines--; }
    if (!*text) return;
    if (nlines == caplines) {
        int nc = caplines ? caplines * 2 : 256;
        Line *nl = malloc(nc * sizeof(Line));
        if (!nl) error(E_MEMORY);
        if (lines) { memcpy(nl, lines, nlines * sizeof(Line)); free(lines); }
        lines = nl; caplines = nc;
    }
    u8 *t = malloc(len + 1);
    if (!t) error(E_MEMORY);
    memcpy(t, tok, len + 1);
    memmove(&lines[i + 1], &lines[i], (nlines - i) * sizeof(Line));
    lines[i].num = num; lines[i].tok = t;
    nlines++;
}
static void new_program(void) {
    for (int i = 0; i < nlines; i++) free(lines[i].tok);
    nlines = 0;
    clear_all();
}

// ================================================================ screen output
static int scr_cols = 80, scr_rows = 25, width = 80, col;
static int fg = 7, bg = 0, rvs;
static u8 ram[65536];          // what PEEK and POKE see
static u8 scr[1000], colram[1000];   // C64 screen memory (40 x 25)

// ---------------------------------------------------------------- GW-BASIC graphics
// SCREEN 1, 2, 7, 8, 9 and 12: the picture is kept as colour numbers in canvas, at the mode's
// own size, and shown stretched into a 4:3 box on the real screen, at most 30 times a second.
// Text on a graphics screen (PRINT, LOCATE, INPUT, the Ok prompt) is drawn into it too, in
// cells 8 pixels wide.
static int gmode;                          // the SCREEN mode; 0 is text
static int gw_w, gw_h, gcolors;            // its size, and how many colours (2, 4 or 16)
static u8 *canvas;
static int gpalette = 1, gbgc, gfg;        // SCREEN 1's palette (0 or 1), the background, the colour
static int lastx, lasty;                   // the last point: STEP(x, y) is from here
static int gdirty;
static u64 gshown;
static u32 *fbuf;                          // the real screen
static int fbw, fbh, gox, goy, gdw, gdh, *xmap, *ymap;
static int tcols, trows, cell_h, gcol, grow;   // the text cursor on a graphics screen
static int text_cols, text_rows, text_width;   // the text screen's, while graphics are on

static const u32 ega[16] = { 0x000000, 0x0000aa, 0x00aa00, 0x00aaaa, 0xaa0000, 0xaa00aa, 0xaa5500, 0xaaaaaa,
                             0x555555, 0x5555ff, 0x55ff55, 0x55ffff, 0xff5555, 0xff55ff, 0xffff55, 0xffffff };
static u32 gcolor(int i) {                 // colour number -> 0xRRGGBB, as the mode shows it
    if (i == 0) return ega[gbgc & 15];
    if (gmode == 1) { static const u8 pal[2][3] = { { 10, 12, 14 }, { 11, 13, 15 } }; return ega[pal[gpalette & 1][(i - 1) % 3]]; }
    if (gmode == 2) return 0xffffff;
    return ega[i & 15];
}
static void gshow(void) {
    if (!gmode) return;
    u32 pal[16];
    for (int i = 0; i < 16; i++) pal[i] = gcolor(i);
    for (int y = 0; y < gdh; y++) {
        u32 *d = fbuf + (u64)(goy + y) * fbw + gox;
        const u8 *s = canvas + ymap[y] * gw_w;
        for (int x = 0; x < gdw; x++) d[x] = pal[s[xmap[x]] & 15];
    }
    gfx_show();
    gdirty = 0;
    gshown = time_us();
}
static void gmaybe_show(void) { if (gdirty && time_us() - gshown > 33000) gshow(); }
static void gpset(int x, int y, int c) {
    if ((unsigned)x < (unsigned)gw_w && (unsigned)y < (unsigned)gw_h) { canvas[y * gw_w + x] = (u8)(c & (gcolors - 1)); gdirty = 1; }
}
static void gline(int x0, int y0, int x1, int y1, int c) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0;
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
    for (int guard = 0; guard < 100000; guard++) {
        gpset(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x0 += sx; }
        if (e2 <= dx) { e += dx; y0 += sy; }
    }
}
static int tcolor(void) { return gmode == 1 ? 3 : gmode == 2 ? 1 : gfg; }
static void gcell(int ch, int cx, int cy) {   // a character (ASCII, or the Unicode of a block) in a text cell
    int x0 = cx * 8, y0 = cy * cell_h, tc = tcolor();
    for (int y = 0; y < cell_h; y++) for (int x = 0; x < 8; x++) {
        int on = 0;
        switch (ch) {
            case 0x2588: on = 1; break;                                     // full block
            case 0x2584: on = y >= cell_h / 2; break;                       // lower half
            case 0x2580: on = y < cell_h / 2; break;                        // upper half
            case 0x258c: on = x < 4; break;                                 // left half
            case 0x2590: on = x >= 4; break;                                // right half
            case 0x2591: on = !(x & 1) && !(y & 1); break;                  // shades
            case 0x2592: on = (x + y) & 1; break;
            case 0x2593: on = (x & 1) || (y & 1); break;
        }
        gpset(x0 + x, y0 + y, on ? tc : 0);
    }
    if (ch >= 0x2500 && ch < 0x2580) ch = '+';                              // box lines
    const u8 *g = ch > 32 && ch < 127 ? gfx_glyph(ch) : 0;
    if (g) for (int r = 0; r < 7; r++) for (int b = 0; b < 5; b++)
        if (g[r] >> (4 - b) & 1) gpset(x0 + 1 + b, y0 + (cell_h - 7) / 2 + r, tc);
}
static void gnewline(void) {
    gcol = 0;
    if (++grow < trows) return;
    grow = trows - 1;                                                       // scroll up a line
    memmove(canvas, canvas + cell_h * gw_w, (UINTN)cell_h * (trows - 1) * gw_w);
    memset(canvas + cell_h * (trows - 1) * gw_w, 0, (UINTN)(gw_h - cell_h * (trows - 1)) * gw_w);
    gdirty = 1;
}

static void apply_attr(void) { if (!gmode) con_attr(rvs ? ((fg & 7) << 4) | bg : fg | (bg & 7) << 4); }
static void cursor_pos(int *c, int *r) {
    if (gmode) { *c = gcol; *r = grow; return; }
    flush(); *c = ST->ConOut->Mode->CursorColumn; *r = ST->ConOut->Mode->CursorRow;
}
static void goto_rc(int c, int r) { if (gmode) { gcol = c; grow = r; } else con_goto(c, r); }
static void newline(void) {
    col = 0;
    if (gmode) { gnewline(); return; }
    putw('\r'); putw('\n'); flush();
}
static void out_glyph(CHAR16 w) {
    if (gmode) { if (gcol >= tcols) gnewline(); gcell(w, gcol++, grow); }
    else putw(w);
    if (++col >= width) { if (width < scr_cols) newline(); else col = 0; }
}
static void cls(void) {
    col = 0;
    if (gmode) {
        memset(canvas, 0, (UINTN)gw_w * gw_h);
        gcol = grow = 0;
        lastx = gw_w / 2; lasty = gw_h / 2;
        gdirty = 1;
        return;
    }
    apply_attr(); con_clear(); memset(scr, 32, sizeof scr);
}

// C64 colour number -> UEFI colour
static const u8 c64_fg[16] = {0, 15, 4, 11, 5, 2, 1, 14, 6, 6, 12, 8, 7, 10, 9, 7};
static const u8 c64_bg[16] = {0, 7, 4, 3, 5, 2, 1, 6, 6, 6, 4, 0, 0, 2, 1, 7};
static int c64_color_code(int c) {      // PETSCII colour control code -> C64 colour number, or -1
    static const u8 codes[16] = {144, 5, 28, 159, 156, 30, 31, 158, 129, 149, 150, 151, 152, 153, 154, 155};
    for (int i = 0; i < 16; i++) if (codes[i] == c) return i;
    return -1;
}
// A C64 screen code (0-127) as a character we can show.
static CHAR16 screen_glyph(int sc) {
    sc &= 0x7f;
    if (sc == 0) return '@';
    if (sc <= 26) return (CHAR16)('A' + sc - 1);
    if (sc == 28) return 0x00a3;               // pound sign
    if (sc == 30) return 0x2191;               // up arrow
    if (sc == 31) return 0x2190;               // left arrow
    if (sc < 64) return (CHAR16)sc;
    switch (sc) {
        case 64: case 67: case 68: case 69: case 70: case 82: return 0x2500;
        case 66: case 71: case 72: case 93: case 89: case 84: return 0x2502;
        case 81: case 87: return 0x25cf;       // ball
        case 83: return 0x2665;
        case 88: return 0x2663;
        case 90: return 0x2666;
        case 65: return 0x2660;
        case 91: return 0x253c;
        case 85: case 112: return 0x250c;
        case 73: case 110: return 0x2510;
        case 74: case 109: return 0x2514;
        case 75: case 125: return 0x2518;
        case 107: return 0x251c;
        case 115: return 0x2524;
        case 113: return 0x2534;
        case 114: return 0x252c;
        case 94: return 0x03c0;                // pi
        case 96: return ' ';
        case 97: case 117: case 116: return 0x258c;
        case 98: case 121: case 100: return 0x2584;
        case 99: case 119: case 111: return 0x2580;
        case 103: case 106: case 118: return 0x2590;
        case 102: case 92: case 104: return 0x2592;
        case 95: case 105: case 77: return '\\';
        case 78: return '/';
        case 86: return 'X';
        case 76: case 122: return 0x2514;
        default: return 0x2588;
    }
}
static int petscii_to_screen(int c) {
    if (c >= 0x40 && c < 0x60) return c - 0x40;
    if (c >= 0x60 && c < 0x80) return c - 0x20;
    if (c >= 0xa0 && c < 0xc0) return c - 0x40;
    if (c >= 0xc0 && c < 0xff) return c - 0x80;
    if (c == 0xff) return 94;
    return c;
}
// IBM PC code page 437 box drawing and blocks (0xB0-0xDF) for GW-BASIC programs.
static const u16 cp437_b0[48] = {
    0x2591,0x2592,0x2593,0x2502,0x2524,0x2561,0x2562,0x2556,0x2555,0x2563,0x2551,0x2557,0x255d,0x255c,0x255b,0x2510,
    0x2514,0x2534,0x252c,0x251c,0x2500,0x253c,0x255e,0x255f,0x255a,0x2554,0x2569,0x2566,0x2560,0x2550,0x256c,0x2567,
    0x2568,0x2564,0x2565,0x2559,0x2558,0x2552,0x2553,0x256b,0x256a,0x2518,0x250c,0x2588,0x2584,0x258c,0x2590,0x2580 };

static void move_cursor(int dc, int dr) {
    int c, r;
    cursor_pos(&c, &r);
    c += dc; r += dr;
    if (c < 0) { c = scr_cols - 1; r--; }
    if (c >= scr_cols) { c = 0; r++; }
    if (r < 0) r = 0;
    if (r >= scr_rows) r = scr_rows - 1;
    goto_rc(c, r);
    col = c % width;
}

static void out_char(int c) {
    c &= 0xff;
    if (classic) {
        int cc = c64_color_code(c);
        if (cc >= 0) { fg = c64_fg[cc]; ram[646] = (u8)cc; apply_attr(); return; }
        switch (c) {
            case 13: case 10: newline(); return;
            case 147: cls(); return;
            case 19: goto_rc(0, 0); col = 0; return;
            case 17: move_cursor(0, 1); return;
            case 145: move_cursor(0, -1); return;
            case 29: move_cursor(1, 0); return;
            case 157: move_cursor(-1, 0); return;
            case 18: rvs = 1; apply_attr(); return;
            case 146: rvs = 0; apply_attr(); return;
            case 20: if (col > 0) { putw('\b'); putw(' '); putw('\b'); col--; } return;
        }
        if (c < 32 || (c >= 128 && c < 160)) return;
        if (c < 0x60 || (c >= 'a' && c <= 'z')) out_glyph((CHAR16)c);
        else if (c == 0xa0) out_glyph(' ');
        else out_glyph(screen_glyph(petscii_to_screen(c)));
    } else {
        switch (c) {
            case 7: return;
            case 9: do out_glyph(' '); while (col % 8); return;
            case 10: case 13: newline(); return;
            case 11: goto_rc(0, 0); col = 0; return;
            case 12: cls(); return;
            case 28: move_cursor(1, 0); return;
            case 29: move_cursor(-1, 0); return;
            case 30: move_cursor(0, -1); return;
            case 31: move_cursor(0, 1); return;
        }
        if (c >= 32 && c < 127) out_glyph((CHAR16)c);
        else if (c >= 0xb0 && c < 0xe0) out_glyph(cp437_b0[c - 0xb0]);
        else if (c == 0xfe) out_glyph(0x25a0);
        else out_glyph(c == 0 ? ' ' : '?');
    }
}
static void out_text(const char *s) { while (*s) out_char((u8)*s++); }
static void spaces(int n) { while (n-- > 0) out_char(' '); }
static void new_line_if_needed(void) { if (col) newline(); }

// C64 screen memory: POKE 1024..2023 puts a character on the screen.
static void draw_cell(int off) {
    int c, r;
    cursor_pos(&c, &r);
    int ch = scr[off];
    int f = c64_fg[colram[off] & 15];
    con_attr(ch & 0x80 ? ((f & 7) << 4) | bg : f | (bg & 7) << 4);
    con_goto(off % 40, off / 40);
    CHAR16 s[2] = { screen_glyph(ch), 0 };
    if ((ch & 0x7f) == 32 || (ch & 0x7f) == 96) s[0] = ' ';
    ST->ConOut->OutputString(ST->ConOut, s);
    con_goto(c, r);
    apply_attr();
}

// ================================================================ keyboard
static int keyq[32], kq_head, kq_tail;
static int broken;                 // Ctrl+C was pressed
static int run_only;               // basic -run file: run it, then leave (chat's run_basic tool)
static u64 deadline;               // and stop it at this time_us(), if it's still going
static int timed_out;
static void poll_keys(void) {
    int k;
    if (gmode) gmaybe_show();
    if (deadline && time_us() > deadline) { broken = timed_out = 1; return; }
    while ((k = pollkey()) >= 0) {
        if (k == CTRL('c')) { broken = 1; kq_head = kq_tail = 0; return; }
        if ((kq_tail + 1) % 32 != kq_head) { keyq[kq_tail] = k; kq_tail = (kq_tail + 1) % 32; }
    }
}
static int next_key(void) {        // -1 if none
    poll_keys();
    if (kq_head == kq_tail) return -1;
    int k = keyq[kq_head];
    kq_head = (kq_head + 1) % 32;
    return k;
}

// ================================================================ values and variables
typedef struct { char *s; int len; } SS;
typedef struct { int str; double n; char *s; int len; } Val;
typedef struct { char name[41]; char type; } Name;     // type: 'n' number, 'd' double, 'i' integer, 's' string
typedef struct Var { struct Var *next; Name nm; double n; SS str; } Var;
typedef struct Arr { struct Arr *next; Name nm; int nd, dim[8], total; double *n; SS *s; } Arr;
typedef struct Fn { struct Fn *next; Name nm; int np; Name par[4]; u8 *body; } Fn;
typedef struct { char type; double *n; SS *s; } Ref;

static Var *vars[128];
static Arr *arrs;
static Fn *fns;
static char deftype[26];

static Val num_v(double n) { Val v = {0}; v.n = n; return v; }
static Val str_v(const char *s, int len) {
    if (len > MAXSTR) error(E_STRLONG);
    Val v = {0};
    v.str = 1;
    v.s = malloc(len + 1);
    if (!v.s) error(E_MEMORY);
    memcpy(v.s, s, len);
    v.len = len;
    return v;
}
static void vfree(Val *v) { if (v->str) { free(v->s); v->s = 0; v->str = 0; } }

static int name_hash(Name *nm) {
    unsigned h = (u8)nm->type;
    for (const char *c = nm->name; *c; c++) h = h * 31 + (u8)*c;
    return h & 127;
}
static int name_eq(Name *a, Name *b) { return a->type == b->type && seq(a->name, b->name); }
static Var *find_var(Name *nm) {
    int h = name_hash(nm);
    for (Var *v = vars[h]; v; v = v->next) if (name_eq(&v->nm, nm)) return v;
    Var *v = malloc(sizeof *v);
    if (!v) error(E_MEMORY);
    memset(v, 0, sizeof *v);
    v->nm = *nm;
    v->next = vars[h];
    vars[h] = v;
    return v;
}

// ================================================================ interpreter state
static u8 *p;                    // where we are reading tokens
static int li = -1;              // current line index; -1 = the line typed at the prompt
static u8 imm[MAXTOK];           // the line typed at the prompt
static int halted, quit;
static int jumped;               // the last statement moved p to the start of a statement
static int cont_li = -2; static u8 *cont_p;

typedef struct { double *var; double limit, step; int li; u8 *p; } ForF;
typedef struct { int li; u8 *p; } Pos;
static ForF fors[64]; static int nfor;
static Pos gosubs[256]; static int ngosub;
static Pos whiles[64]; static int nwhile;
static int dli; static u8 *dp;   // DATA read position
static u64 rng = 88172645463325252ULL;
static double last_rnd;
static u64 ti_start_ms; static i64 ti_offset_ms;

static void clear_all(void) {
    for (int i = 0; i < 128; i++) {
        Var *v = vars[i];
        while (v) { Var *n = v->next; free(v->str.s); free(v); v = n; }
        vars[i] = 0;
    }
    while (arrs) {
        Arr *a = arrs->next;
        if (arrs->s) { for (int i = 0; i < arrs->total; i++) free(arrs->s[i].s); free(arrs->s); }
        free(arrs->n); free(arrs);
        arrs = a;
    }
    while (fns) { Fn *f = fns->next; free(fns); fns = f; }
    for (int i = 0; i < 26; i++) deftype[i] = 'n';
    nfor = ngosub = nwhile = 0;
    dli = 0; dp = 0;
    cont_li = -2;
    close_all();
    on_error_line = in_handler = err_num = err_line = 0;
    pace_t0 = 0;
}

static void sp(void) { while (*p == ' ') p++; }
static int accept(int c) { sp(); if (*p == c) { p++; return 1; } return 0; }
static void expect(int c) { if (!accept(c)) error(E_SYNTAX); }
static int at_end(void) { sp(); return *p == 0 || *p == ':' || *p == TOK(ELSE) || *p == TOK(REM); }
static void skip_stmt(void) {        // to the next ':' or end of line
    int q = 0;
    while (*p && (q || (*p != ':' && *p != TOK(ELSE)))) { if (*p == '"') q = !q; p++; }
}
static int cur_line_num(void) { return li >= 0 && li < nlines ? lines[li].num : -1; }

static Val eval(void);
static double eval_num(void) {
    Val v = eval();
    if (v.str) { vfree(&v); error(E_TYPE); }
    return v.n;
}
static Val eval_str(void) {
    Val v = eval();
    if (!v.str) error(E_TYPE);
    return v;
}
static int to_int(double d) {
    d = m_floor(d);
    if (d < -2147483647.0 || d > 2147483647.0) error(E_QTY);
    return (int)d;
}
static int eval_int(void) { return to_int(eval_num()); }
static int to_i16(double d) {          // for AND, OR, NOT ...
    d = m_floor(d);
    if (d < -32768 || d > 65535) error(classic ? E_QTY : E_OVERFLOW);
    int i = (int)d;
    return i > 32767 ? i - 65536 : i;
}

static void read_name(Name *nm) {
    sp();
    if (!is_letter(*p)) error(E_SYNTAX);
    int n = 0;
    while (is_letter(*p) || is_digit(*p) || (!classic && *p == '.')) {
        if (n < 40 && (!classic || n < 2)) nm->name[n++] = (char)upper(*p);
        p++;
    }
    nm->name[n] = 0;
    char t = 0;
    if (*p == '$') t = 's'; else if (*p == '%') t = 'i'; else if (*p == '!') t = 'n'; else if (*p == '#') t = 'd';
    if (t) p++;
    else t = deftype[nm->name[0] - 'A'];
    nm->type = t;
}

static Arr *find_arr(Name *nm) {
    for (Arr *a = arrs; a; a = a->next) if (name_eq(&a->nm, nm)) return a;
    return 0;
}
static Arr *make_arr(Name *nm, int nd, int *dims) {
    Arr *a = malloc(sizeof *a);
    if (!a) error(E_MEMORY);
    memset(a, 0, sizeof *a);
    a->nm = *nm; a->nd = nd; a->total = 1;
    for (int i = 0; i < nd; i++) {
        if (dims[i] < 0) error(E_QTY);
        a->dim[i] = dims[i] + 1;
        a->total *= dims[i] + 1;
        if (a->total > 4000000) error(E_MEMORY);
    }
    if (nm->type == 's') { a->s = malloc(a->total * sizeof(SS)); if (!a->s) error(E_MEMORY); memset(a->s, 0, a->total * sizeof(SS)); }
    else { a->n = malloc(a->total * sizeof(double)); if (!a->n) error(E_MEMORY); memset(a->n, 0, a->total * sizeof(double)); }
    a->next = arrs; arrs = a;
    return a;
}

// Special C64 variables TI, TI$ and ST.
static u64 now_ms(void) { return ticks_ms(); }
static i64 elapsed_ms(void) {
    i64 e = (i64)now_ms() - (i64)ti_start_ms;
    if (e < 0) e += 86400000;
    return e;
}

static Ref get_ref(void) {
    Name nm;
    read_name(&nm);
    Ref r = {0};
    r.type = nm.type;
    sp();
    if (*p == '(' || *p == '[') {
        p++;
        int idx[8], nd = 0;
        do { if (nd == 8) error(E_SYNTAX); idx[nd++] = eval_int(); } while (accept(','));
        if (!accept(')')) expect(']');
        Arr *a = find_arr(&nm);
        if (!a) { int d[8]; for (int i = 0; i < nd; i++) d[i] = 10; a = make_arr(&nm, nd, d); }
        if (a->nd != nd) error(E_SUBSCRIPT);
        int off = 0;
        for (int i = 0; i < nd; i++) {
            if (idx[i] < 0 || idx[i] >= a->dim[i]) error(E_SUBSCRIPT);
            off = off * a->dim[i] + idx[i];
        }
        if (a->s) r.s = &a->s[off]; else r.n = &a->n[off];
        return r;
    }
    Var *v = find_var(&nm);
    r.n = &v->n; r.s = &v->str;
    return r;
}
static void assign(Ref *r, Val *v) {
    if (r->type == 's') {
        if (!v->str) error(E_TYPE);
        free(r->s->s);
        r->s->s = v->s; r->s->len = v->len;
        v->s = 0; v->str = 0;
    } else {
        if (v->str) { vfree(v); error(E_TYPE); }
        double x = v->n;
        if (r->type == 'i') {
            x = classic ? m_floor(x) : m_floor(x + 0.5);
            if (x < -32768 || x > 32767) error(classic ? E_QTY : E_OVERFLOW);
        }
        *r->n = x;
    }
}

// ================================================================ expressions
static double rnd_next(void) {
    rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
    return (double)(rng >> 11) * (1.0 / 9007199254740992.0);
}
static void rnd_seed(double x) {
    union { double d; u64 u; } v = { .d = x };
    rng = v.u * 0x9e3779b97f4a7c15ULL + 0x632be59bd9b4e019ULL;
    if (!rng) rng = 1;
}

static int peek(int a) {
    a &= 0xffff;
    if (classic) {
        if (a >= 1024 && a < 2024) return scr[a - 1024];
        if (a >= 55296 && a < 56296) return colram[a - 55296] | 0xf0;
        if (a == 197 || a == 203) { poll_keys(); return kq_head == kq_tail ? 64 : 0; }
        if (a >= 160 && a <= 162) { i64 j = (elapsed_ms() + ti_offset_ms) * 60 / 1000; return (int)(j >> (8 * (162 - a))) & 0xff; }
    }
    return ram[a];
}
static void poke(int a, int v) {
    if (a < 0 || a > 65535 || v < 0 || v > 255) error(E_QTY);
    ram[a] = (u8)v;
    if (!classic) return;
    if (a >= 1024 && a < 2024) { scr[a - 1024] = (u8)v; draw_cell(a - 1024); }
    else if (a >= 55296 && a < 56296) { colram[a - 55296] = (u8)(v & 15); draw_cell(a - 55296); }
    else if (a == 646) { fg = c64_fg[v & 15]; apply_attr(); }
    else if (a == 53281) { bg = c64_bg[v & 15]; apply_attr(); }
}

static Val call_fn(void);
static Val e_or(void);
static Val eval(void) { return e_or(); }

static Val func(int k) {
    Val a, b;
    double x;
    switch (k) {
    case T_PI: return num_v(PI_);
    case T_FN: return call_fn();
    case T_INKEYS: {
        int c = next_key();
        if (c < 0) return str_v("", 0);
        if (c >= 0x100) {                 // special keys: CHR$(0) + PC scan code
            char s[2] = {0, 0};
            switch (c) {
                case K_UP: s[1] = 72; break; case K_DOWN: s[1] = 80; break;
                case K_LEFT: s[1] = 75; break; case K_RIGHT: s[1] = 77; break;
                case K_HOME: s[1] = 71; break; case K_END: s[1] = 79; break;
                case K_PGUP: s[1] = 73; break; case K_PGDN: s[1] = 81; break;
                case K_INS: s[1] = 82; break; case K_DEL: s[1] = 83; break;
                case K_ESC: return str_v("\x1b", 1);
                default: if (c >= K_F1 && c <= K_F10) s[1] = (char)(59 + c - K_F1); else return str_v("", 0);
            }
            return str_v(s, 2);
        }
        char ch = (char)c;
        return str_v(&ch, 1);
    }
    case T_TIMER: return num_v(now_ms() / 1000.0);
    case T_CSRLIN: { int c, r; cursor_pos(&c, &r); return num_v(r + 1); }
    case T_RND:
        x = 1;
        if (accept('(')) { x = eval_num(); expect(')'); }
        if (x < 0) { rnd_seed(x); last_rnd = rnd_next(); }
        else if (x > 0 || classic) last_rnd = rnd_next();
        return num_v(last_rnd);
    }
    expect('(');
    switch (k) {
    case T_SGN: x = eval_num(); a = num_v(x > 0 ? 1 : x < 0 ? -1 : 0); break;
    case T_INT: a = num_v(m_floor(eval_num())); break;
    case T_FIX: a = num_v(fix_(eval_num())); break;
    case T_CINT: x = m_floor(eval_num() + 0.5); if (x < -32768 || x > 32767) error(E_OVERFLOW); a = num_v(x); break;
    case T_CSNG: case T_CDBL: a = num_v(eval_num()); break;
    case T_ABS: x = eval_num(); a = num_v(x < 0 ? -x : x); break;
    case T_SQR: x = eval_num(); if (x < 0) error(E_QTY); a = num_v(m_sqrt(x)); break;
    case T_LOG: x = eval_num(); if (x <= 0) error(E_QTY); a = num_v(m_log(x)); break;
    case T_EXP: a = num_v(check(m_exp(eval_num()))); break;
    case T_SIN: a = num_v(m_sin(eval_num())); break;
    case T_COS: a = num_v(m_cos(eval_num())); break;
    case T_TAN: x = eval_num(); if (m_cos(x) == 0) error(E_DIV0); a = num_v(m_sin(x) / m_cos(x)); break;
    case T_ATN: a = num_v(atan_(eval_num())); break;
    case T_PEEK: a = num_v(peek(eval_int())); break;
    case T_FRE: b = eval(); vfree(&b); a = num_v(classic ? 38911 : 60000); break;
    case T_POS: b = eval(); vfree(&b); a = num_v(classic ? col : col + 1); break;
    case T_USR: unsupported("USR (machine code)");
    case T_LEN: b = eval_str(); a = num_v(b.len); vfree(&b); break;
    case T_ASC: b = eval_str(); if (!b.len) { vfree(&b); error(E_QTY); } a = num_v((u8)b.s[0]); vfree(&b); break;
    case T_VAL: {
        b = eval_str();
        char t[MAXSTR + 1];
        int n = 0;
        for (int i = 0; i < b.len; i++) if (b.s[i] != ' ') t[n++] = b.s[i];
        t[n] = 0;
        vfree(&b);
        const u8 *s = (const u8 *)t;
        int neg = 0;
        if (*s == '-' || *s == '+') neg = *s++ == '-';
        x = (is_digit(*s) || *s == '.' || *s == '&') ? read_number(&s) : 0;
        a = num_v(neg ? -x : x);
        break;
    }
    case T_STRS: { char t[40]; fmt_num(eval_num(), t); a = str_v(t[0] == ' ' && !classic ? t : t, slen(t)); break; }
    case T_CHRS: { int c = eval_int(); if (c < 0 || c > 255) error(E_QTY); char ch = (char)c; a = str_v(&ch, 1); break; }
    case T_SPACES: { int n = eval_int(); if (n < 0) error(E_QTY); char t[MAXSTR + 1]; if (n > MAXSTR) error(E_STRLONG); memset(t, ' ', n); a = str_v(t, n); break; }
    case T_HEXS: case T_OCTS: {
        int v = to_i16(eval_num()) & 0xffff, base = k == T_HEXS ? 16 : 8;
        char t[12]; int n = 0;
        do { int d = v % base; t[n++] = (char)(d < 10 ? '0' + d : 'A' + d - 10); v /= base; } while (v);
        char r[12];
        for (int i = 0; i < n; i++) r[i] = t[n - 1 - i];
        a = str_v(r, n);
        break;
    }
    case T_LCASES: case T_UCASES:
        a = eval_str();
        for (int i = 0; i < a.len; i++) {
            char c = a.s[i];
            if (k == T_UCASES && c >= 'a' && c <= 'z') a.s[i] = c - 32;
            if (k == T_LCASES && c >= 'A' && c <= 'Z') a.s[i] = c + 32;
        }
        break;
    case T_LEFTS: case T_RIGHTS: {
        b = eval_str(); expect(',');
        int n = eval_int();
        if (n < 0) { vfree(&b); error(E_QTY); }
        if (n > b.len) n = b.len;
        a = str_v(k == T_LEFTS ? b.s : b.s + b.len - n, n);
        vfree(&b);
        break;
    }
    case T_MIDS: {
        b = eval_str(); expect(',');
        int st = eval_int(), n = 255;
        if (accept(',')) n = eval_int();
        if (st < 1 || n < 0) { vfree(&b); error(E_QTY); }
        st--;
        if (st > b.len) st = b.len;
        if (n > b.len - st) n = b.len - st;
        a = str_v(b.s + st, n);
        vfree(&b);
        break;
    }
    case T_INSTR: {
        int st = 1;
        Val h = eval();
        if (!h.str) { st = to_int(h.n); expect(','); h = eval_str(); }
        expect(',');
        Val nd = eval_str();
        int r = 0;
        if (st < 1) error(E_QTY);
        for (int i = st - 1; i + nd.len <= h.len; i++) {
            int ok = 1;
            for (int j = 0; j < nd.len && ok; j++) if (h.s[i + j] != nd.s[j]) ok = 0;
            if (ok) { r = i + 1; break; }
        }
        if (st > h.len && nd.len) r = 0;
        vfree(&h); vfree(&nd);
        a = num_v(r);
        break;
    }
    case T_STRINGS: {
        int n = eval_int(); expect(',');
        b = eval();
        int c = b.str ? (b.len ? (u8)b.s[0] : -1) : to_int(b.n);
        vfree(&b);
        if (n < 0 || c < 0 || c > 255) error(E_QTY);
        if (n > MAXSTR) error(E_STRLONG);
        char t[MAXSTR + 1];
        memset(t, c, n);
        a = str_v(t, n);
        break;
    }
    default: error(E_SYNTAX);
    }
    expect(')');
    return a;
}

static int name_at(const char *w) {      // the whole name w at p (the tokenizer wrote it in capitals)
    int i = 0;
    while (w[i] && p[i] == w[i]) i++;
    u8 n = p[i];
    return !w[i] && !is_letter(n) && !is_digit(n) && n != '$' && n != '%' && n != '!' && n != '#' && n != '.';
}
static Val e_atom(void) {
    sp();
    u8 c = *p;
    if (is_digit(c) || c == '.' || c == '&') return num_v(read_number((const u8 **)&p));
    if (c == '"') {
        u8 *s = ++p;
        while (*p && *p != '"') p++;
        Val v = str_v((char *)s, (int)(p - s));
        if (*p == '"') p++;
        return v;
    }
    if (c == '(') { p++; Val v = eval(); expect(')'); return v; }
    if (c == TOK(NOT)) { p++; Val v = e_atom(); if (v.str) error(E_TYPE); return num_v(~to_i16(v.n)); }
    if (c == '-') { p++; Val v = e_atom(); if (v.str) error(E_TYPE); v.n = -v.n; return v; }
    if (c == '+') { p++; return e_atom(); }
    if (c >= 0x80) { p++; return func(c - 0x80); }
    if (is_letter(c)) {
        if (classic && upper(c) == 'T' && upper(p[1]) == 'I' && !is_letter(p[2]) && !is_digit(p[2]) && p[2] != '(') {
            if (p[2] == '$') {
                p += 3;
                i64 s = (now_ms() + ti_offset_ms) / 1000 % 86400;
                char t[6] = { (char)('0' + s / 36000), (char)('0' + s / 3600 % 10), (char)('0' + s / 600 % 6),
                              (char)('0' + s / 60 % 10), (char)('0' + s / 10 % 6), (char)('0' + s % 10) };
                return str_v(t, 6);
            }
            p += 2;
            return num_v((double)((elapsed_ms() + ti_offset_ms) * 60 / 1000));
        }
        if (classic && upper(c) == 'S' && upper(p[1]) == 'T' && !is_letter(p[2]) && !is_digit(p[2]) &&
            p[2] != '$' && p[2] != '(' && p[2] != '%') { p += 2; return num_v(file_st); }
        if (!classic) {                     // GW-BASIC's functions that aren't keywords (see KEYWORDS)
            if (name_at("ERR")) { p += 3; return num_v(err_num); }
            if (name_at("ERL")) { p += 3; return num_v(err_line); }
            if ((name_at("EOF") || name_at("LOF")) && p[3] == '(') {
                int lof = upper(*p) == 'L';
                p += 4;
                BFile *f = file_of(eval_int());
                expect(')');
                return num_v(lof ? (double)f->len : file_eof(f) ? -1 : 0);
            }
            if (name_at("POINT") && p[5] == '(') {
                p += 6;
                int x = eval_int(); expect(','); int y = eval_int(); expect(')');
                return num_v(gmode && x >= 0 && y >= 0 && x < gw_w && y < gw_h ? canvas[y * gw_w + x] : -1);
            }
        }
        Ref r = get_ref();
        if (r.type == 's') return str_v(r.s->s ? r.s->s : "", r.s->len);
        return num_v(*r.n);
    }
    error(E_SYNTAX);
}
static Val e_pow(void) {
    Val a = e_atom();
    while (accept('^')) {
        sp();
        int neg = 0;
        while (*p == '-' || *p == '+') { if (*p == '-') neg = !neg; p++; sp(); }
        Val b = e_atom();
        if (a.str || b.str) error(E_TYPE);
        a.n = pow_(a.n, neg ? -b.n : b.n);
    }
    return a;
}
static Val e_neg(void) {
    sp();
    if (*p == '-') { p++; Val v = e_neg(); if (v.str) error(E_TYPE); v.n = -v.n; return v; }
    if (*p == '+') { p++; return e_neg(); }
    return e_pow();
}
static Val e_mul(void) {
    Val a = e_neg();
    for (;;) {
        sp();
        int op = *p;
        if (op != '*' && op != '/') return a;
        p++;
        Val b = e_neg();
        if (a.str || b.str) error(E_TYPE);
        if (op == '*') a.n = check(a.n * b.n);
        else { if (b.n == 0) error(E_DIV0); a.n = check(a.n / b.n); }
    }
}
static Val e_idiv(void) {
    Val a = e_mul();
    while (accept('\\')) {
        Val b = e_mul();
        if (a.str || b.str) error(E_TYPE);
        int x = to_i16(m_floor(a.n + 0.5)), y = to_i16(m_floor(b.n + 0.5));
        if (!y) error(E_DIV0);
        a.n = x / y;
    }
    return a;
}
static Val e_mod(void) {
    Val a = e_idiv();
    while (accept(TOK(MOD))) {
        Val b = e_idiv();
        if (a.str || b.str) error(E_TYPE);
        int x = to_i16(m_floor(a.n + 0.5)), y = to_i16(m_floor(b.n + 0.5));
        if (!y) error(E_DIV0);
        a.n = x % y;
    }
    return a;
}
static Val e_add(void) {
    Val a = e_mod();
    for (;;) {
        sp();
        int op = *p;
        if (op != '+' && op != '-') return a;
        p++;
        Val b = e_mod();
        if (a.str != b.str) { vfree(&a); vfree(&b); error(E_TYPE); }
        if (a.str) {
            if (op == '-') error(E_TYPE);
            if (a.len + b.len > MAXSTR) { vfree(&a); vfree(&b); error(E_STRLONG); }
            Val c = str_v("", 0);
            free(c.s);
            c.s = malloc(a.len + b.len + 1);
            memcpy(c.s, a.s, a.len); memcpy(c.s + a.len, b.s, b.len);
            c.len = a.len + b.len;
            vfree(&a); vfree(&b);
            a = c;
        } else a.n = check(op == '+' ? a.n + b.n : a.n - b.n);
    }
}
static Val e_rel(void) {
    Val a = e_add();
    for (;;) {
        sp();
        int op = 0;
        while (*p == '<' || *p == '=' || *p == '>') { op |= *p == '<' ? 1 : *p == '=' ? 2 : 4; p++; sp(); }
        if (!op) return a;
        Val b = e_add();
        if (a.str != b.str) { vfree(&a); vfree(&b); error(E_TYPE); }
        int c;
        if (a.str) {
            int n = a.len < b.len ? a.len : b.len, i = 0;
            while (i < n && a.s[i] == b.s[i]) i++;
            c = i < n ? ((u8)a.s[i] < (u8)b.s[i] ? -1 : 1) : (a.len < b.len ? -1 : a.len > b.len);
        } else c = a.n < b.n ? -1 : a.n > b.n;
        int r = (c < 0 && (op & 1)) || (c == 0 && (op & 2)) || (c > 0 && (op & 4));
        vfree(&a); vfree(&b);
        a = num_v(r ? -1 : 0);
    }
}
static Val e_not(void) {
    if (accept(TOK(NOT))) {
        Val v = e_not();
        if (v.str) error(E_TYPE);
        return num_v(~to_i16(v.n));
    }
    return e_rel();
}
static Val e_and(void) {
    Val a = e_not();
    while (accept(TOK(AND))) {
        Val b = e_not();
        if (a.str || b.str) error(E_TYPE);
        a.n = to_i16(a.n) & to_i16(b.n);
    }
    return a;
}
static Val e_or(void) {
    Val a = e_and();
    for (;;) {
        sp();
        int op = *p;
        if (op != TOK(OR) && op != TOK(XOR) && op != TOK(EQV) && op != TOK(IMP)) return a;
        p++;
        Val b = e_and();
        if (a.str || b.str) error(E_TYPE);
        int x = to_i16(a.n), y = to_i16(b.n);
        a.n = op == TOK(OR) ? (x | y) : op == TOK(XOR) ? (x ^ y) : op == TOK(EQV) ? ~(x ^ y) : (~x | y);
        a.n = (i16)a.n;
    }
}

static Val call_fn(void) {
    Name nm;
    read_name(&nm);
    Fn *f = fns;
    while (f && !name_eq(&f->nm, &nm)) f = f->next;
    if (!f) error(E_UNDEF_FN);
    Val args[4];
    int n = 0;
    if (accept('(')) {
        do { if (n == 4) error(E_SYNTAX); args[n++] = eval(); } while (accept(','));
        expect(')');
    }
    if (n != f->np) error(E_SYNTAX);
    Var *pv[4]; double old_n[4]; SS old_s[4];
    for (int i = 0; i < n; i++) {
        pv[i] = find_var(&f->par[i]);
        old_n[i] = pv[i]->n; old_s[i] = pv[i]->str;
        pv[i]->str.s = 0; pv[i]->str.len = 0;
        Ref r = { f->par[i].type, &pv[i]->n, &pv[i]->str };
        assign(&r, &args[i]);
    }
    u8 *save = p;
    p = f->body;
    Val v = eval();
    p = save;
    for (int i = 0; i < n; i++) { free(pv[i]->str.s); pv[i]->n = old_n[i]; pv[i]->str = old_s[i]; }
    if ((nm.type == 's') != (v.str != 0)) error(E_TYPE);
    return v;
}

// ================================================================ statements
static void goto_line(int num) {
    int exact, i = find_line(num, &exact);
    if (!exact) error(E_LINE);
    li = i;
    p = lines[i].tok;
    jumped = 1;
}
static int read_linenum(void) {
    sp();
    if (!is_digit(*p)) error(E_SYNTAX);
    int n = 0;
    while (is_digit(*p)) { n = n * 10 + (*p++ - '0'); if (n > 65535) error(E_SYNTAX); }
    return n;
}

// ---------------------------------------------------------------- files
static void file_arg(char *name);
static int parse_num_text(const char *t, int n, double *out);
static BFile *file_of(int n) {
    if (n < 1 || n >= NFILES || !bfiles[n].mode) error(E_BADFILE);
    return &bfiles[n];
}
static void file_add(BFile *f, int c) {
    if (f->mode == 'S') { out_char(c); return; }
    if (f->mode == 'C') return;                     // disk commands: none is carried out
    if (f->len + 1 > f->cap) {
        UINTN cap = f->cap ? f->cap * 2 : 4096;
        char *d = malloc(cap);
        if (!d) error(E_MEMORY);
        if (f->len) memcpy(d, f->data, f->len);
        free(f->data);
        f->data = d; f->cap = cap;
    }
    f->data[f->len++] = (char)c;
    f->col = c == '\n' ? 0 : f->col + 1;
}
static int file_close(BFile *f) {                   // 0 if it couldn't be saved
    int ok = 1;
    if (f->mode == 'O' || f->mode == 'A') ok = write_file(f->name, f->data ? f->data : "", f->len);
    free(f->data);
    memset(f, 0, sizeof *f);
    return ok;
}
static void close_all(void) { for (int i = 1; i < NFILES; i++) if (bfiles[i].mode) file_close(&bfiles[i]); }
static void file_open(int n, char mode, const char *name, int len) {
    if (n < 1 || n >= NFILES) error(E_BADFILE);
    BFile *f = &bfiles[n];
    if (f->mode) error(E_FILEOPEN);
    if (len <= 0 || len >= (int)sizeof f->name) error(E_FILE);
    memcpy(f->name, name, len);
    f->name[len] = 0;
    if (!valid_path(f->name) || kind(f->name) == 2) { f->name[0] = 0; error(E_FILE); }
    if (mode != 'O' && kind(f->name) == 1) {
        UINTN size;
        char *d = read_file(f->name, &size);
        if (!d) error(E_FILE);
        f->data = d; f->len = f->cap = size;
    } else if (mode == 'I') error(E_FILE);
    if (mode != 'I' && (is_protected(f->name) || !write_file(f->name, f->data ? f->data : "", f->len))) {
        free(f->data); memset(f, 0, sizeof *f);
        error(E_PROTECTED);
    }
    f->mode = mode;
    f->pos = 0;
    f->col = 0;
}
static int file_peek(BFile *f) { return f->pos < f->len ? (u8)f->data[f->pos] : -1; }
static int file_getc(BFile *f) { return f->pos < f->len ? (u8)f->data[f->pos++] : -1; }
static int file_eof(BFile *f) { return f->mode == 'I' || f->mode == 'C' ? f->pos >= f->len : 1; }

// A plain word in the program at p (OUTPUT, AS ...: words that aren't keywords).
static int read_word(const char *w) {
    sp();
    int i = 0;
    while (w[i] && upper(p[i]) == w[i]) i++;
    if (w[i] || is_letter(p[i]) || is_digit(p[i])) return 0;
    p += i;
    return 1;
}
// GW-BASIC: OPEN "name" FOR INPUT|OUTPUT|APPEND AS #n, or OPEN "I"|"O"|"A", #n, "name".
// C64: OPEN n, 8, channel, "name,S,R|W|A" (the disk drive), OPEN n, 3 or 4 (the screen).
static void st_open(void) {
    char name[120];
    int n, len = 0;
    char mode = 0;
    if (classic) {
        int dev = 1, sa = 0;
        Val nm = str_v("", 0);
        n = eval_int();
        if (accept(',')) { dev = eval_int(); if (accept(',')) { sa = eval_int(); if (accept(',')) { vfree(&nm); nm = eval_str(); } } }
        if (n < 1 || n >= NFILES) { vfree(&nm); error(E_QTY); }
        if (bfiles[n].mode) { vfree(&nm); error(E_FILEOPEN); }
        if (dev == 3 || dev == 4) { bfiles[n].mode = 'S'; vfree(&nm); return; }
        if (dev < 8 || dev > 11) { vfree(&nm); error(E_DEVICE); }
        const char *s = nm.s;
        int l = nm.len;
        if (sa == 15) {                         // the command channel: S0:NAME deletes; the status is OK
            if (l > 2 && upper(s[0]) == 'S') {
                int c = 1;
                while (c < l && s[c] != ':') c++;
                if (c < l - 1 && l - c - 1 < 100) {
                    memcpy(name, s + c + 1, l - c - 1); name[l - c - 1] = 0;
                    FILE *f = valid_path(name) && kind(name) == 1 ? fopen_(name, MODE_READ | MODE_WRITE, 0) : 0;
                    if (f) f->Delete(f);
                }
            }
            vfree(&nm);
            BFile *f = &bfiles[n];
            f->mode = 'C';
            f->data = malloc(16);
            if (f->data) { memcpy(f->data, "00, OK,00,00\n", 13); f->len = f->cap = 13; }
            return;
        }
        if (l && s[0] == '@') { s++; l--; }     // @0:NAME (save over)
        for (int c = 0; c < l && c < 3; c++) if (s[c] == ':') { s += c + 1; l -= c + 1; break; }   // 0:NAME
        while (len < l && s[len] != ',' && len < 100) { name[len] = s[len]; len++; }
        mode = sa == 1 ? 'O' : 'I';
        for (int c = len; c + 1 < l; c++)
            if (s[c] == ',') { char m = (char)upper(s[c + 1]); if (m == 'W') mode = 'O'; else if (m == 'A') mode = 'A'; else if (m == 'R') mode = 'I'; }
        vfree(&nm);
        file_open(n, mode, name, len);
        return;
    }
    Val a = eval_str();
    if (accept(',')) {                          // OPEN "O", #1, "NAME"
        mode = a.len ? (char)upper(a.s[0]) : 0;
        vfree(&a);
        accept('#');
        n = eval_int();
        expect(',');
        Val nm = eval_str();
        len = nm.len < 100 ? nm.len : 100;
        memcpy(name, nm.s, len);
        vfree(&nm);
        while (accept(',')) eval_num();         // a record length
    } else {                                    // OPEN "NAME" FOR OUTPUT AS #1
        len = a.len < 100 ? a.len : 100;
        memcpy(name, a.s, len);
        vfree(&a);
        mode = 'R';
        if (accept(TOK(FOR))) {
            sp();
            if (*p == TOK(INPUT)) { p++; mode = 'I'; }
            else if (read_word("OUTPUT")) mode = 'O';
            else if (read_word("APPEND")) mode = 'A';
            else if (read_word("RANDOM")) mode = 'R';
            else error(E_SYNTAX);
        }
        if (read_word("ACCESS")) { while (*p && !read_word("AS")) p++; }    // ACCESS READ WRITE: all files are
        else if (!read_word("AS")) error(E_SYNTAX);
        accept('#');
        n = eval_int();
        if (read_word("LEN")) { expect('='); eval_num(); }
    }
    if (mode == 'R') unsupported("random-access files (FOR RANDOM)");
    if (mode != 'I' && mode != 'O' && mode != 'A') error(E_MODE);
    file_open(n, mode, name, len);
}
static void st_close(void) {
    if (at_end()) { close_all(); return; }
    do {
        accept('#');
        int n = eval_int();
        if (n >= 1 && n < NFILES && bfiles[n].mode && !file_close(&bfiles[n])) error(E_PROTECTED);
    } while (accept(','));
}
static void st_kill(void) {
    char name[110];
    file_arg(name);
    if (!valid_path(name) || kind(name) != 1) error(E_FILE);
    for (int i = 1; i < NFILES; i++) if (bfiles[i].mode && sieq(bfiles[i].name, name)) error(E_FILEOPEN);
    FILE *f = is_protected(name) ? 0 : fopen_(name, MODE_READ | MODE_WRITE, 0);
    if (!f || ERR(f->Delete(f))) error(E_PROTECTED);
}
// One item for INPUT #: "a quoted string", or text up to a comma or the end of the line (for a
// number, up to a space too). LINE INPUT #: the whole line.
static int file_item(BFile *f, char *out, int line_mode, int number) {
    int n = 0, c;
    if (line_mode) {
        while ((c = file_getc(f)) >= 0 && c != '\n') if (c != '\r' && n < MAXSTR) out[n++] = (char)c;
        return n;
    }
    while ((c = file_peek(f)) == ' ' || c == '\t' || c == '\r' || c == '\n') f->pos++;
    if (!number && file_peek(f) == '"') {
        f->pos++;
        while ((c = file_getc(f)) >= 0 && c != '"') if (n < MAXSTR) out[n++] = (char)c;
    } else {
        while ((c = file_peek(f)) >= 0 && c != ',' && c != '\n' && c != '\r' && !(number && c == ' ')) {
            f->pos++;
            if (n < MAXSTR) out[n++] = (char)c;
        }
        while (n && out[n - 1] == ' ') n--;
    }
    while (file_peek(f) == ' ') f->pos++;
    c = file_peek(f);
    if (c == ',') f->pos++;
    else if (c == '\r') { f->pos++; if (file_peek(f) == '\n') f->pos++; }
    else if (c == '\n') f->pos++;
    return n;
}
static void st_input_file(int line_mode) {     // INPUT #n, a, b$   LINE INPUT #n, a$
    p++;
    BFile *f = file_of(eval_int());
    if (f->mode != 'I' && f->mode != 'C') error(E_MODE);
    if (!accept(',')) expect(';');
    file_st = 0;
    do {
        Ref r = get_ref();
        if (line_mode && r.type != 's') error(E_TYPE);
        if (f->mode == 'C' && file_eof(f)) f->pos = 0;      // the drive's status, again
        Val v;
        if (file_eof(f)) {
            if (!classic) error(E_PASTEND);
            file_st = 66;                       // a C64 reads nothing more, and says so in ST
            v = r.type == 's' ? str_v("", 0) : num_v(0);
        } else {
            char item[MAXSTR + 1];
            int n = file_item(f, item, line_mode, r.type != 's');
            double x;
            if (r.type == 's') v = str_v(item, n);
            else v = num_v(parse_num_text(item, n, &x) ? x : 0);
        }
        assign(&r, &v);
    } while (!line_mode && accept(','));
    if (file_eof(f) && !file_st) file_st = 64;
}

// PRINT goes to the screen, or to a file (PRINT #): these send it to the right one.
static int pr_col(void) { return sink ? sink->col : col; }
static void pr_char(int c) { if (sink) file_add(sink, c); else out_char(c); }
static void pr_newline(void) { if (sink) file_add(sink, '\n'); else newline(); }
static void pr_spaces(int n) { while (n-- > 0) pr_char(' '); }
static void tab_to(int target) {
    if (target < pr_col()) { if (classic) return; pr_newline(); }
    pr_spaces(target - pr_col());
}

// ---------------------------------------------------------------- PRINT USING
// A format's fields: # a digit, . the point, , thousands, + and - signs, ** and $$ before the
// number, ^^^^ E notation; ! & and \  \ for strings; _ shows the next character as it is.
static int using_string_len(const char *f, int i, int n) {   // a string field's width in the format, or 0
    if (f[i] == '!' || f[i] == '&') return 1;
    if (f[i] == '\\') { int j = i + 1; while (j < n && f[j] == ' ') j++; if (j < n && f[j] == '\\') return j - i + 1; }
    return 0;
}
static int using_number_at(const char *f, int i, int n) {
    char c = f[i], d = i + 1 < n ? f[i + 1] : 0, e = i + 2 < n ? f[i + 2] : 0;
    if (c == '+') { c = d; d = e; }
    return c == '#' || (c == '.' && d == '#') || (c == '*' && d == '*') || (c == '$' && d == '$');
}
static int using_field_at(const char *f, int i, int n) { return using_string_len(f, i, n) || using_number_at(f, i, n); }
static double pow10i(int e) { double r = 1; while (e > 0) { r *= 10; e--; } while (e < 0) { r /= 10; e++; } return r; }
static void using_number(const char *f, int *pi, int n, double x) {
    int i = *pi, lead = 0, star = 0, dollar = 0, left = 0, comma = 0, point = 0, dec = 0, expo = 0;
    char trail = 0;
    if (f[i] == '+') { lead = 1; left++; i++; }
    if (i + 1 < n && f[i] == '*' && f[i + 1] == '*') { star = 1; left += 2; i += 2; if (i < n && f[i] == '$') { dollar = 1; left++; i++; } }
    else if (i + 1 < n && f[i] == '$' && f[i + 1] == '$') { dollar = 1; left += 2; i += 2; }
    while (i < n && (f[i] == '#' || f[i] == ',')) { if (f[i] == ',') comma = 1; left++; i++; }
    if (i < n && f[i] == '.') { point = 1; i++; while (i < n && f[i] == '#') { dec++; i++; } }
    if (i + 3 < n && f[i] == '^' && f[i + 1] == '^' && f[i + 2] == '^' && f[i + 3] == '^') {
        expo = 2; i += 4;
        if (i < n && f[i] == '^') { expo = 3; i++; }
    }
    if (!lead && i < n && (f[i] == '+' || f[i] == '-')) trail = f[i++];
    *pi = i;
    if (dec > 15) dec = 15;
    int neg = x < 0;
    double a = neg ? -x : x;
    char sign = lead ? (neg ? '-' : '+') : !trail && neg ? '-' : 0;
    char out[100];
    int k = 0;
    if (expo) {                                 // d.ddE+xx, with as many digits before the point as there's room for
        int nd = left - (trail ? 0 : 1) - dollar;
        if (nd < 0) nd = 0;
        if (nd > 15) nd = 15;
        int e = 0;
        double m = 0;
        if (a > 0) {
            e = (int)m_floor(m_log(a) / 2.302585092994046) + 1 - nd;
            for (int tries = 0; tries < 3; tries++) {
                m = m_floor(a / pow10i(e) * pow10i(dec) + 0.5);
                if (m >= pow10i(nd + dec) && (nd || m >= pow10i(dec))) e++;
                else break;
            }
        }
        u64 v = (u64)m, sc = (u64)pow10i(dec);
        if (!trail) out[k++] = sign ? sign : ' ';
        if (dollar) out[k++] = '$';
        char t[24]; int tl = 0;
        u64 ip = v / sc;
        if (nd) { do { t[tl++] = (char)('0' + ip % 10); ip /= 10; } while (ip); }
        while (tl) out[k++] = t[--tl];
        if (point) {
            out[k++] = '.';
            u64 fp = v % sc;
            for (int d = dec - 1; d >= 0; d--) { out[k + d] = (char)('0' + fp % 10); fp /= 10; }
            k += dec;
        }
        int ee = a > 0 ? e : 0;
        out[k++] = 'E'; out[k++] = ee < 0 ? '-' : '+';
        if (ee < 0) ee = -ee;
        if (expo == 3) out[k++] = (char)('0' + ee / 100 % 10);
        out[k++] = (char)('0' + ee / 10 % 10); out[k++] = (char)('0' + ee % 10);
    } else {
        double sc = pow10i(dec), r = m_floor(a * sc + 0.5);
        if (r >= 1e17) {                        // too big to show this way: %, then as PRINT would
            char t[40]; fmt_num(x, t);
            pr_char('%');
            for (char *q = t[0] == ' ' ? t + 1 : t; *q; q++) pr_char(*q);
            return;
        }
        u64 v = (u64)r, isc = (u64)sc, ip = v / isc;
        char digits[40]; int dl = 0;               // the whole part, backwards
        do { digits[dl++] = (char)('0' + ip % 10); ip /= 10; } while (ip);
        int whole = 0;
        char w[60];
        for (int d = dl - 1; d >= 0; d--) { w[whole++] = digits[d]; if (comma && d > 0 && d % 3 == 0) w[whole++] = ','; }
        int pre = (sign ? 1 : 0) + dollar;
        if (v / isc == 0 && point && pre + whole > left) whole = 0;      // .50 when there's no room for 0.50
        if (pre + whole > left) out[k++] = '%';
        else for (int pad = left - pre - whole; pad > 0; pad--) out[k++] = star ? '*' : ' ';
        if (sign) out[k++] = sign;
        if (dollar) out[k++] = '$';
        memcpy(out + k, w, whole); k += whole;
        if (point) {
            out[k++] = '.';
            u64 fp = v % isc;
            for (int d = dec - 1; d >= 0; d--) { out[k + d] = (char)('0' + fp % 10); fp /= 10; }
            k += dec;
        }
    }
    if (trail) out[k++] = trail == '+' ? (neg ? '-' : '+') : (neg ? '-' : ' ');
    for (int j = 0; j < k; j++) pr_char(out[j]);
}
static void print_using(void) {
    p++;                                        // USING
    Val fv = eval_str();
    if (!accept(';')) expect(',');
    const char *f = fv.s;
    int n = fv.len, i = 0, nl = 1, any = 0;
    for (int j = 0; j < n; j++) if (using_field_at(f, j, n)) any = 1;
    if (!any) { vfree(&fv); error(E_QTY); }
    while (!at_end()) {
        Val v = eval();
        for (;;) {                              // the text before the next field (from the start again at the end)
            if (i >= n) i = 0;
            if (f[i] == '_' && i + 1 < n) { pr_char(f[i + 1]); i += 2; continue; }
            if (using_field_at(f, i, n)) break;
            pr_char(f[i++]);
        }
        int sl = using_string_len(f, i, n);
        if (sl) {
            if (!v.str) { vfree(&fv); error(E_TYPE); }
            int w = f[i] == '!' ? 1 : f[i] == '&' ? v.len : sl;
            for (int j = 0; j < w; j++) pr_char(j < v.len ? (u8)v.s[j] : ' ');
            i += sl;
        } else {
            if (v.str) { vfree(&v); vfree(&fv); error(E_TYPE); }
            using_number(f, &i, n, v.n);
        }
        vfree(&v);
        nl = 1;
        sp();
        if (*p == ';' || *p == ',') { p++; nl = 0; continue; }
        if (!at_end()) { vfree(&fv); error(E_SYNTAX); }
    }
    while (i < n && !using_field_at(f, i, n)) {         // the text after the last field
        if (f[i] == '_' && i + 1 < n) { pr_char(f[i + 1]); i += 2; }
        else pr_char(f[i++]);
    }
    vfree(&fv);
    if (nl) pr_newline();
}

static void st_print(void) {
    sp();
    if (*p == '#') {                            // PRINT #n, ...: into a file
        p++;
        BFile *f = file_of(eval_int());
        if (f->mode == 'I' || f->mode == 'C') { if (f->mode == 'C') { skip_stmt(); return; } error(E_MODE); }
        sink = f->mode == 'S' ? 0 : f;
        if (!accept(',')) accept(';');
    }
    sp();
    if (*p == TOK(USING)) { print_using(); sink = 0; return; }
    int nl = 1, w = sink ? 255 : width;
    for (;;) {
        sp();
        u8 c = *p;
        if (c == 0 || c == ':' || c == TOK(ELSE) || c == TOK(REM)) break;
        if (c == ';') { p++; nl = 0; continue; }
        if (c == ',') {
            p++; nl = 0;
            int zone = classic ? 10 : 14, next = (pr_col() / zone + 1) * zone;
            if (next >= w) pr_newline(); else pr_spaces(next - pr_col());
            continue;
        }
        if (c == TOK(TAB) || c == TOK(SPC)) {
            p++;
            int n = eval_int();
            expect(')');
            if (n < 0 || n > 255) error(E_QTY);
            if (c == TOK(SPC)) pr_spaces(n); else tab_to(classic ? n : n - 1);
            nl = 0;
            continue;
        }
        Val v = eval();
        if (v.str) { for (int i = 0; i < v.len; i++) pr_char((u8)v.s[i]); vfree(&v); }
        else { char t[40]; fmt_num(v.n, t); scat(t, " "); for (char *q = t; *q; q++) { if (sink) pr_char((u8)*q); else out_glyph((u8)*q); } }
        nl = 1;
    }
    if (nl) pr_newline();
    sink = 0;
}
static void st_write(void) {                    // WRITE [#n,] a, b$: commas between, strings in quotes
    sp();
    if (*p == '#') {
        p++;
        BFile *f = file_of(eval_int());
        if (f->mode == 'I' || f->mode == 'C') error(E_MODE);
        sink = f->mode == 'S' ? 0 : f;
        expect(',');
    }
    int first = 1;
    while (!at_end()) {
        Val v = eval();
        if (!first) pr_char(',');
        first = 0;
        if (v.str) { pr_char('"'); for (int i = 0; i < v.len; i++) pr_char((u8)v.s[i]); pr_char('"'); vfree(&v); }
        else { char t[40]; fmt_num(v.n, t); for (char *q = t[0] == ' ' ? t + 1 : t; *q; q++) pr_char((u8)*q); }
        if (!accept(',') && !accept(';')) break;
    }
    pr_newline();
    sink = 0;
}

static int g_readline(char *buf, int max) {     // a line typed on a graphics screen
    int n = 0;
    for (;;) {
        int cx = gcol < tcols ? gcol : tcols - 1;
        gcell('_', cx, grow);
        gshow();
        int k;
        while ((k = next_key()) < 0 && !broken) sleep_ms(10);
        gcell(' ', cx, grow);
        if (broken) { gdirty = 1; return -1; }
        if (k == '\r' || k == '\n') { buf[n] = 0; newline(); gshow(); return n; }
        if (k == 8 || k == 127) {
            if (!n) continue;
            n--;
            if (gcol > 0) gcol--; else if (grow > 0) { grow--; gcol = tcols - 1; }
            gcell(' ', gcol, grow);
            col = gcol;
            continue;
        }
        if (k >= 32 && k < 127 && n < max - 1) { buf[n++] = (char)k; out_glyph((CHAR16)k); }
    }
}
static int read_input_line(char *buf, int max) {
    flush();
    int n = gmode ? g_readline(buf, max) : readline(buf, max);
    if (deadline) deadline = time_us() + 20000000;      // time spent typing doesn't count
    col = 0;
    if (n < 0) { broken = 1; return -1; }
    return n;
}

// Parses one INPUT / READ item from s; returns the end.
static const char *input_item(const char *s, char *out, int *len, int stop_colon) {
    while (*s == ' ') s++;
    int n = 0;
    if (*s == '"') {
        s++;
        while (*s && *s != '"') { if (n < MAXSTR) out[n++] = *s; s++; }
        if (*s == '"') s++;
        while (*s == ' ') s++;
    } else {
        while (*s && *s != ',' && !(stop_colon && *s == ':')) { if (n < MAXSTR) out[n++] = *s; s++; }
        while (n > 0 && out[n - 1] == ' ') n--;
    }
    *len = n;
    return s;
}
static int parse_num_text(const char *t, int n, double *out) {   // whole text must be a number
    char b[MAXSTR + 1];
    memcpy(b, t, n); b[n] = 0;
    const u8 *s = (const u8 *)b;
    while (*s == ' ') s++;
    int neg = 0;
    if (*s == '-' || *s == '+') neg = *s++ == '-';
    if (!*s) { *out = 0; return 1; }
    if (!is_digit(*s) && *s != '.' && *s != '&') return 0;
    double x = read_number(&s);
    while (*s == ' ') s++;
    if (*s) return 0;
    *out = neg ? -x : x;
    return 1;
}

static void st_input(int line_mode) {
    sp();
    if (*p == '#') { st_input_file(line_mode); return; }
    if (*p == ';') p++;
    int question = !line_mode;
    Val prompt = {0};
    sp();
    if (*p == '"') {
        prompt = e_atom();
        if (accept(',')) { if (!classic) question = 0; }
        else expect(';');
    }
    Ref refs[16];
    int nr = 0;
    do { if (nr == 16) error(E_SYNTAX); refs[nr++] = get_ref(); } while (!line_mode && accept(','));
    if (line_mode && refs[0].type != 's') error(E_TYPE);
    if (li < 0) error(E_DIRECT);
    for (;;) {
        new_line_if_needed();
        if (prompt.str) for (int i = 0; i < prompt.len; i++) out_char((u8)prompt.s[i]);
        if (question) { out_char('?'); out_char(' '); }
        char buf[260];
        if (read_input_line(buf, sizeof buf) < 0) { vfree(&prompt); return; }
        if (line_mode) {
            Val v = str_v(buf, slen(buf));
            assign(&refs[0], &v);
            break;
        }
        const char *s = buf;
        int ok = 1;
        for (int i = 0; i < nr && ok; i++) {
            if (i > 0) {
                if (*s == ',') s++;
                else if (classic) {                 // C64 asks for the rest with ??
                    out_text("?? ");
                    if (read_input_line(buf, sizeof buf) < 0) { vfree(&prompt); return; }
                    s = buf;
                } else { ok = 0; break; }
            }
            char item[MAXSTR + 1]; int n;
            s = input_item(s, item, &n, 0);
            Val v;
            if (refs[i].type == 's') v = str_v(item, n);
            else { double x; if (!parse_num_text(item, n, &x)) { ok = 0; break; } v = num_v(x); }
            assign(&refs[i], &v);
        }
        if (ok) {
            if (*s == ',' && classic) { out_text("?EXTRA IGNORED"); newline(); }
            else if (*s == ',') { ok = 0; }
        }
        if (ok) break;
        out_text(classic ? "?REDO FROM START" : "?Redo from start");
        newline();
    }
    vfree(&prompt);
}

static void st_get(void) {                 // C64 GET: read a key without waiting
    sp();
    if (*p == '#') {                       // GET #n, a$: the next character of a file
        p++;
        BFile *f = file_of(eval_int());
        if (f->mode != 'I' && f->mode != 'C') error(E_MODE);
        expect(',');
        file_st = 0;
        do {
            Ref r = get_ref();
            int c = file_getc(f);
            if (file_eof(f)) file_st = 64;
            char ch = (char)c;
            Val v = r.type == 's' ? (c < 0 ? str_v("", 0) : str_v(&ch, 1)) : num_v(c >= '0' && c <= '9' ? c - '0' : 0);
            assign(&r, &v);
        } while (accept(','));
        return;
    }
    do {
        Ref r = get_ref();
        int c = next_key();
        if (c >= 0x100) {
            switch (c) {
                case K_UP: c = 145; break; case K_DOWN: c = 17; break;
                case K_LEFT: c = 157; break; case K_RIGHT: c = 29; break;
                case K_HOME: c = 19; break; case K_DEL: c = 20; break;
                case K_ESC: c = 3; break;
                default: c = (c >= K_F1 && c <= K_F8) ? 133 + (c - K_F1) / 2 + ((c - K_F1) & 1) * 4 : -1;
            }
        } else if (c == 8 || c == 127) c = 20;
        else if (c >= 'a' && c <= 'z' && classic) c -= 32;    // C64 keyboards type capitals
        Val v;
        if (r.type == 's') { char ch = (char)c; v = c < 0 ? str_v("", 0) : str_v(&ch, 1); }
        else v = num_v(c >= '0' && c <= '9' ? c - '0' : 0);
        assign(&r, &v);
    } while (accept(','));
}

static void data_seek(void) {              // move dp to the start of the next DATA item
    for (;;) {
        if (dp && *dp == ',') { dp++; return; }
        if (!dp) { if (dli >= nlines) error(E_DATA); dp = lines[dli].tok; }
        int q = 0;
        while (*dp) {
            if (*dp == '"') q = !q;
            else if (!q && *dp == TOK(REM)) { while (*dp) dp++; break; }
            else if (!q && *dp == TOK(DATA)) { dp++; return; }
            dp++;
        }
        dli++; dp = 0;
    }
}
static void st_read(void) {
    do {
        Ref r = get_ref();
        data_seek();
        char item[MAXSTR + 1]; int n;
        dp = (u8 *)input_item((const char *)dp, item, &n, 1);
        Val v;
        if (r.type == 's') v = str_v(item, n);
        else {
            double x;
            if (!parse_num_text(item, n, &x)) { li = dli; error(E_SYNTAX); }
            v = num_v(x);
        }
        assign(&r, &v);
    } while (accept(','));
}
static void st_restore(void) {
    dli = 0; dp = 0;
    sp();
    if (is_digit(*p)) { int exact; dli = find_line(read_linenum(), &exact); }
}

static void st_dim(void) {
    do {
        Name nm;
        read_name(&nm);
        expect('(');
        int d[8], nd = 0;
        do { if (nd == 8) error(E_SYNTAX); d[nd++] = eval_int(); } while (accept(','));
        expect(')');
        if (find_arr(&nm)) error(E_REDIM);
        make_arr(&nm, nd, d);
    } while (accept(','));
}

static void st_let(void) {
    Ref r = get_ref();
    expect('=');
    Val v = eval();
    assign(&r, &v);
}

// Finds the statement after the matching close token (NEXT for FOR, WEND for WHILE).
static void skip_block(int open, int close) {
    int depth = 1, q = 0;
    for (;;) {
        if (!*p) {
            if (li < 0 || ++li >= nlines) error(close == TOK(WEND) ? E_WHILE : E_NEXT);
            p = lines[li].tok; q = 0;
            continue;
        }
        if (*p == '"') q = !q;
        else if (!q && *p == TOK(REM)) { while (*p) p++; continue; }
        else if (!q && *p == open) depth++;
        else if (!q && *p == close) {
            if (--depth == 0) {
                p++;
                if (close == TOK(NEXT)) { sp(); while (is_letter(*p) || is_digit(*p) || *p == '$' || *p == '%') p++; }
                return;
            }
        }
        p++;
    }
}

static void st_for(void) {
    Name nm;
    read_name(&nm);
    if (nm.type == 's') error(E_TYPE);
    Var *v = find_var(&nm);
    expect('=');
    Val start = num_v(eval_num());
    Ref r = { nm.type, &v->n, &v->str };
    assign(&r, &start);
    expect(TOK(TO));
    double limit = eval_num(), step = 1;
    if (accept(TOK(STEP))) step = eval_num();
    for (int i = nfor - 1; i >= 0; i--) if (fors[i].var == &v->n) { nfor = i; break; }
    if (!classic && (step >= 0 ? v->n > limit : v->n < limit)) {   // GW-BASIC skips an empty loop
        skip_block(TOK(FOR), TOK(NEXT));
        return;
    }
    if (nfor == 64) error(E_MEMORY);
    fors[nfor++] = (ForF){ &v->n, limit, step, li, p };
}
static void st_next(void) {
    do {
        double *target = 0;
        sp();
        if (is_letter(*p)) { Name nm; read_name(&nm); target = &find_var(&nm)->n; }
        while (nfor > 0 && target && fors[nfor - 1].var != target) nfor--;
        if (!nfor) error(E_NEXT);
        ForF *f = &fors[nfor - 1];
        *f->var += f->step;
        if (f->step >= 0 ? *f->var <= f->limit : *f->var >= f->limit) { li = f->li; p = f->p; return; }
        nfor--;
    } while (accept(','));
}

static void st_if(void) {
    Val c = eval();
    int t = c.str ? c.len > 0 : c.n != 0;
    vfree(&c);
    sp();
    if (*p == TOK(THEN)) p++;
    else if (*p != TOK(GOTO)) error(E_SYNTAX);
    jumped = 1;
    if (t) {
        sp();
        if (is_digit(*p)) goto_line(read_linenum());
        return;
    }
    int depth = 0, q = 0;                  // false: look for a matching ELSE
    for (; *p; p++) {
        if (*p == '"') q = !q;
        if (q) continue;
        if (*p == TOK(IF)) depth++;
        else if (*p == TOK(REM)) break;
        else if (*p == TOK(ELSE) && depth-- == 0) {
            p++;
            sp();
            if (is_digit(*p)) goto_line(read_linenum());
            return;
        }
    }
    while (*p) p++;
}

// ---------------------------------------------------------------- graphics statements
static void need_graphics(void) { if (!gmode) error(E_QTY); }
static int round_i(double d) { return (int)m_floor(d + 0.5); }
static void read_xy(int *x, int *y) {           // (x, y), or STEP(dx, dy) from the last point
    sp();
    int rel = 0;
    if (*p == TOK(STEP)) { p++; rel = 1; }
    expect('(');
    double a = eval_num(); expect(',');
    double b = eval_num(); expect(')');
    *x = round_i(a) + (rel ? lastx : 0);
    *y = round_i(b) + (rel ? lasty : 0);
}
static void screen_mode(int m) {
    if (m == 0) {
        if (gmode) {
            gmode = 0;
            gfx_end();
            free(canvas); free(xmap); free(ymap);
            canvas = 0; xmap = ymap = 0;
            scr_cols = text_cols; scr_rows = text_rows; width = text_width;
        }
        cls();
        return;
    }
    int w, h, n;
    switch (m) {
        case 1: w = 320; h = 200; n = 4; break;
        case 2: w = 640; h = 200; n = 2; break;
        case 7: w = 320; h = 200; n = 16; break;
        case 8: w = 640; h = 200; n = 16; break;
        case 9: w = 640; h = 350; n = 16; break;
        case 12: w = 640; h = 480; n = 16; break;
        default: error(E_QTY);
    }
    if (!gmode) {
        flush();
        fbuf = gfx_start(&fbw, &fbh);
        if (!fbuf) unsupported("graphics (this screen has no pixels)");
        text_cols = scr_cols; text_rows = scr_rows; text_width = width;
    }
    free(canvas); free(xmap); free(ymap);
    gdh = fbh; gdw = fbh * 4 / 3;                 // a 4:3 box, as big as fits
    if (gdw > fbw) { gdw = fbw; gdh = fbw * 3 / 4; }
    gox = (fbw - gdw) / 2; goy = (fbh - gdh) / 2;
    canvas = malloc((UINTN)w * h);
    xmap = malloc(sizeof(int) * gdw);
    ymap = malloc(sizeof(int) * gdh);
    if (!canvas || !xmap || !ymap) { gmode = m; screen_mode(0); error(E_MEMORY); }
    for (int x = 0; x < gdw; x++) xmap[x] = x * w / gdw;
    for (int y = 0; y < gdh; y++) ymap[y] = y * h / gdh;
    gmode = m; gw_w = w; gw_h = h; gcolors = n;
    gfg = n - 1; gbgc = 0; gpalette = 1;
    cell_h = h >= 480 ? 16 : h >= 350 ? 14 : 8;
    tcols = w / 8; trows = h / cell_h;
    scr_cols = width = tcols; scr_rows = trows;
    gfx_clear(0);
    cls();
    gshow();
}
static void st_screen(void) {
    int m = eval_int();
    while (accept(',')) { if (!at_end() && *p != ',') eval_num(); }     // colour switch, pages: not needed
    screen_mode(m);
}
static int colour_arg(int def) {                // [, colour]
    if (!accept(',')) return def;
    sp();
    if (*p == ',' || at_end()) return def;
    return eval_int();
}
static void st_line_graphics(void) {            // LINE [(x1, y1)]-(x2, y2) [, colour [, B | BF]]
    need_graphics();
    int x0 = lastx, y0 = lasty, x1, y1, box = 0;
    sp();
    if (*p == '(' || *p == TOK(STEP)) read_xy(&x0, &y0);
    expect('-');
    lastx = x0; lasty = y0;                     // STEP for the end is from the start
    read_xy(&x1, &y1);
    int c = colour_arg(gfg);
    if (accept(',')) {
        sp();
        if (upper(*p) == 'B') { p++; box = 1; if (upper(*p) == 'F') { p++; box = 2; } }
        while (accept(',')) { if (!at_end() && *p != ',') eval_num(); }   // a dash pattern: drawn solid
    }
    if (box) {
        int ax = x0 < x1 ? x0 : x1, bx = x0 < x1 ? x1 : x0, ay = y0 < y1 ? y0 : y1, by = y0 < y1 ? y1 : y0;
        if (box == 2) { for (int y = ay; y <= by; y++) for (int x = ax; x <= bx; x++) gpset(x, y, c); }
        else { gline(ax, ay, bx, ay, c); gline(ax, by, bx, by, c); gline(ax, ay, ax, by, c); gline(bx, ay, bx, by, c); }
    } else gline(x0, y0, x1, y1, c);
    lastx = x1; lasty = y1;
    gmaybe_show();
}
static void st_circle(void) {                   // CIRCLE (x, y), r [, colour [, start, end [, aspect]]]
    need_graphics();
    int cx, cy;
    read_xy(&cx, &cy);
    expect(',');
    double r = eval_num(), a0 = 0, a1 = 2 * PI_, aspect = 4.0 / 3.0 * gw_h / gw_w;
    int c = gfg;
    if (accept(',')) {
        sp(); if (*p != ',' && !at_end()) c = eval_int();
        if (accept(',')) { sp(); if (*p != ',' && !at_end()) a0 = eval_num();
            if (accept(',')) { sp(); if (*p != ',' && !at_end()) a1 = eval_num();
                if (accept(',')) aspect = eval_num(); } }
    }
    int spoke0 = a0 < 0, spoke1 = a1 < 0;       // a minus angle: a line from the middle too (a pie slice)
    if (a0 < 0) a0 = -a0;
    if (a1 < 0) a1 = -a1;
    if (a1 <= a0) a1 += 2 * PI_;
    double rx = r, ry = r;
    if (aspect < 1) ry = r * aspect; else rx = r / aspect;
    int steps = (int)((rx + ry) * 4 * (a1 - a0) / (2 * PI_)) + 8;
    int px = 0, py = 0;
    for (int i = 0; i <= steps; i++) {
        double a = a0 + (a1 - a0) * i / steps;
        int x = cx + round_i(rx * m_cos(a)), y = cy - round_i(ry * m_sin(a));
        if (i) gline(px, py, x, y, c); else gpset(x, y, c);
        if (i == 0 && spoke0) gline(cx, cy, x, y, c);
        if (i == steps && spoke1) gline(cx, cy, x, y, c);
        px = x; py = y;
    }
    lastx = cx; lasty = cy;
    gmaybe_show();
}
static void gpaint(int x, int y, int c, int border) {   // fill from (x, y) out to the border colour
    if (x < 0 || y < 0 || x >= gw_w || y >= gw_h) return;
    c &= gcolors - 1; border &= gcolors - 1;
    int total = gw_w * gw_h, *stack = malloc(sizeof(int) * total), n = 0;
    u8 *seen = malloc(total);
    if (!stack || !seen) { free(stack); free(seen); error(E_MEMORY); }
    memset(seen, 0, total);
    int start = y * gw_w + x;
    if (canvas[start] != border) { stack[n++] = start; seen[start] = 1; }
    while (n) {
        int i = stack[--n], px = i % gw_w, py = i / gw_w;
        canvas[i] = (u8)c;
        int next[4] = { px > 0 ? i - 1 : -1, px < gw_w - 1 ? i + 1 : -1, py > 0 ? i - gw_w : -1, py < gw_h - 1 ? i + gw_w : -1 };
        for (int k = 0; k < 4; k++)
            if (next[k] >= 0 && !seen[next[k]] && canvas[next[k]] != border) { seen[next[k]] = 1; stack[n++] = next[k]; }
    }
    free(stack); free(seen);
    gdirty = 1;
}
static void st_paint(void) {                    // PAINT (x, y) [, colour [, border]]
    need_graphics();
    int x, y;
    read_xy(&x, &y);
    int c = gfg;
    if (accept(',')) {
        sp();
        if (*p != ',' && !at_end()) { Val v = eval(); if (v.str) vfree(&v); else c = to_int(v.n); }   // a tile pattern: plain colour
    }
    int border = colour_arg(c);
    while (accept(',')) { if (!at_end() && *p != ',') { Val v = eval(); vfree(&v); } }
    gpaint(x, y, c, border);
    lastx = x; lasty = y;
    gmaybe_show();
}
// DRAW "U10 R10 D10 L10": a little language for lines. U D L R E F G H move (up, down, left,
// right, and the diagonals), M x,y moves to a point (M +x,-y: by that much), B moves without
// drawing, N comes back after; C colour, S scale (4 = 1 pixel a step), A turn (0-3 quarter
// turns), TA turn in degrees, P colour,border paints.
static int draw_scale = 4, draw_angle, draw_colour = -1;
static int draw_number(const Val *s, int *i, int *v) {  // 0 none, 1 a number, 2 one with a sign
    while (*i < s->len && s->s[*i] == ' ') (*i)++;
    int sign = 0, neg = 0, n = 0, any = 0;
    if (*i < s->len && (s->s[*i] == '+' || s->s[*i] == '-')) { sign = 1; neg = s->s[*i] == '-'; (*i)++; }
    while (*i < s->len && is_digit(s->s[*i])) { n = n * 10 + (s->s[*i] - '0'); (*i)++; any = 1; }
    *v = neg ? -n : n;
    return any ? 1 + sign : 0;
}
static void st_draw(void) {
    need_graphics();
    Val s = eval_str();
    int i = 0;
    while (i < s.len) {
        int c = upper((u8)s.s[i++]), nodraw = 0, back = 0, v;
        if (c == ' ' || c == ';') continue;
        while ((c == 'B' || c == 'N') && i < s.len) {
            if (c == 'B') nodraw = 1; else back = 1;
            c = upper((u8)s.s[i++]);
        }
        if (c == 'T' && i < s.len && upper((u8)s.s[i]) == 'A') { i++; c = 'Q'; }
        double dx = 0, dy = 0;
        int absolute = 0, tx = 0, ty = 0;
        switch (c) {
        case 'U': case 'D': case 'L': case 'R': case 'E': case 'F': case 'G': case 'H': {
            int n = draw_number(&s, &i, &v) ? v : 1;
            static const char dirs[] = "UDLREFGH";
            static const signed char ddx[] = { 0, 0, -1, 1, 1, 1, -1, -1 }, ddy[] = { -1, 1, 0, 0, -1, 1, 1, -1 };
            int d = 0;
            while (dirs[d] != c) d++;
            dx = ddx[d] * n; dy = ddy[d] * n;
            break;
        }
        case 'M': {
            int kind_x = draw_number(&s, &i, &v), x = v;
            while (i < s.len && (s.s[i] == ',' || s.s[i] == ' ')) i++;
            draw_number(&s, &i, &v);
            if (kind_x == 2) { dx = x; dy = v; } else { absolute = 1; tx = x; ty = v; }
            break;
        }
        case 'C': draw_number(&s, &i, &v); draw_colour = v; continue;
        case 'S': draw_number(&s, &i, &v); draw_scale = v > 0 ? v : 4; continue;
        case 'A': draw_number(&s, &i, &v); draw_angle = (v & 3) * 90; continue;
        case 'Q': draw_number(&s, &i, &v); draw_angle = v; continue;
        case 'P': {
            int fill = draw_number(&s, &i, &v) ? v : gfg, border = fill;
            while (i < s.len && (s.s[i] == ',' || s.s[i] == ' ')) i++;
            if (draw_number(&s, &i, &v)) border = v;
            gpaint(lastx, lasty, fill, border);
            continue;
        }
        default: vfree(&s); error(E_QTY);
        }
        if (!absolute) {                        // scaled and turned (counter-clockwise; y grows downwards)
            double k = draw_scale / 4.0, a = draw_angle * PI_ / 180, ca = m_cos(a), sa = m_sin(a);
            dx *= k; dy *= k;
            tx = lastx + round_i(dx * ca + dy * sa);
            ty = lasty + round_i(-dx * sa + dy * ca);
        }
        if (!nodraw) gline(lastx, lasty, tx, ty, draw_colour >= 0 ? draw_colour : gfg);
        if (!back) { lastx = tx; lasty = ty; }
    }
    vfree(&s);
    gmaybe_show();
}

// ---------------------------------------------------------------- errors a program handles
// ON ERROR GOTO n sends errors to line n (while the program runs); RESUME goes back.
static int trap_error(void) {                   // 1 if the program's ON ERROR takes this error
    if (!on_error_line || in_handler || li < 0 || broken) return 0;
    int exact, i = find_line(on_error_line, &exact);
    if (!exact) return 0;
    err_num = errcode == E_USER ? user_errnum : gw_errnum[errcode];
    err_line = cur_line_num();
    trapped_code = errcode;
    resume_li = stmt_li; resume_p = stmt_p;
    in_handler = 1;
    errwhat = 0;
    li = i; p = lines[i].tok;
    return 1;
}
static void st_resume(void) {                   // RESUME, RESUME NEXT, RESUME line
    if (!in_handler) error(E_RESUME);
    in_handler = 0;
    sp();
    if (*p == TOK(NEXT)) {
        li = resume_li; p = resume_p;
        skip_stmt();
        if (*p == TOK(ELSE)) while (*p) p++;
    } else if (is_digit(*p) && !(*p == '0' && !is_digit(p[1]))) goto_line(read_linenum());
    else { if (*p == '0') p++; li = resume_li; p = resume_p; }
    jumped = 1;
}
static void st_error(void) {                    // ERROR n: as if error n happened
    int n = eval_int();
    if (n < 1 || n > 255) error(E_QTY);
    int code = E_USER;
    for (int k = 0; k < E_USER; k++) if (gw_errnum[k] == n) code = k;
    user_errnum = n;
    error(code);
}

static void st_on(void) {
    sp();
    if (*p == TOK(ERROR)) {                     // ON ERROR GOTO n (0: errors stop the program again)
        p++;
        if (!accept(TOK(GOTO))) error(E_SYNTAX);
        int n = read_linenum(), exact;
        if (n) { find_line(n, &exact); if (!exact) error(E_LINE); }
        on_error_line = n;
        if (!n && in_handler) { in_handler = 0; li = resume_li; error(trapped_code); }   // in the handler: stop with its error
        return;
    }
    int n = eval_int();
    sp();
    int sub = 0;
    if (*p == TOK(GOSUB)) sub = 1;
    else if (*p == TOK(GO) && 0) {}
    else if (*p != TOK(GOTO)) error(E_SYNTAX);
    p++;
    if (n < 0 || n > 255) error(E_QTY);
    int i = 1, target = -1;
    do {
        int l = read_linenum();
        if (i++ == n) target = l;
    } while (accept(','));
    if (target < 0) return;
    if (sub) {
        if (ngosub == 256) error(E_MEMORY);
        gosubs[ngosub++] = (Pos){ li, p };
    }
    goto_line(target);
}

static void st_def(void) {
    sp();
    if (upper(*p) == 'S' && upper(p[1]) == 'E' && upper(p[2]) == 'G') { skip_stmt(); return; }   // DEF SEG
    expect(TOK(FN));
    Fn *f = malloc(sizeof *f);
    if (!f) error(E_MEMORY);
    memset(f, 0, sizeof *f);
    read_name(&f->nm);
    if (accept('(')) {
        do { if (f->np == 4) error(E_SYNTAX); read_name(&f->par[f->np++]); } while (accept(','));
        expect(')');
    }
    expect('=');
    if (li < 0) { free(f); error(E_DIRECT); }
    f->body = p;
    skip_stmt();
    Fn **pp = &fns;                        // a new DEF replaces an old one
    while (*pp && !name_eq(&(*pp)->nm, &f->nm)) pp = &(*pp)->next;
    if (*pp) { Fn *old = *pp; *pp = old->next; free(old); }
    f->next = fns; fns = f;
}

static void st_deftype(char t) {
    do {
        sp();
        if (!is_letter(*p)) error(E_SYNTAX);
        int a = upper(*p++) - 'A', b = a;
        if (accept('-')) { sp(); if (!is_letter(*p)) error(E_SYNTAX); b = upper(*p++) - 'A'; }
        for (int i = a; i <= b; i++) deftype[i] = t;
    } while (accept(','));
}

static void st_locate(void) {
    int c, r;
    cursor_pos(&c, &r);
    sp();
    if (*p != ',' && !at_end()) r = eval_int() - 1;
    if (accept(',')) { sp(); if (*p != ',' && !at_end()) c = eval_int() - 1; }
    while (accept(',')) { if (!at_end() && *p != ',') eval_num(); }
    if (r < 0 || r >= scr_rows || c < 0 || c >= scr_cols) error(E_QTY);
    goto_rc(c, r);
    col = c % width;
}
static void st_color(void) {
    sp();
    if (gmode) {                            // SCREEN 1: COLOR background, palette; 7-12: COLOR colour, background
        int a = -1, b = -1;
        if (*p != ',' && !at_end()) a = eval_int();
        if (accept(',')) { sp(); if (*p != ',' && !at_end()) b = eval_int(); }
        while (accept(',')) { if (!at_end() && *p != ',') eval_num(); }
        if (gmode == 1) { if (a >= 0) gbgc = a & 15; if (b >= 0) gpalette = b & 1; }
        else if (gmode != 2) { if (a >= 0) gfg = a & 15; if (b >= 0) gbgc = b & 15; }
        gdirty = 1;
        return;
    }
    if (*p != ',' && !at_end()) fg = eval_int() & 15;
    if (accept(',')) { sp(); if (*p != ',' && !at_end()) bg = eval_int() & 7; }
    while (accept(',')) { if (!at_end() && *p != ',') eval_num(); }
    apply_attr();
}

static void detok_line(Line *l, char *out, int max);
static void list_program(int from, int to) {
    char buf[1200];
    for (int i = 0; i < nlines; i++) {
        if (lines[i].num < from || lines[i].num > to) continue;
        poll_keys();
        if (broken) return;
        detok_line(&lines[i], buf, sizeof buf);
        char num[12]; int n = 0, v = lines[i].num;
        do { num[n++] = (char)('0' + v % 10); v /= 10; } while (v);
        while (n) out_glyph(num[--n]);
        out_glyph(' ');
        for (char *q = buf; *q; q++) {
            u8 c = (u8)*q;
            if (classic) {
                if (c >= 32 && c < 127) out_glyph(c);
                else out_char(c);
            } else out_char(c);
        }
        newline();
    }
}
static void st_list(void) {
    int from = 0, to = 65535;
    sp();
    if (is_digit(*p)) { from = to = read_linenum(); }
    if (accept('-')) { to = 65535; sp(); if (is_digit(*p)) to = read_linenum(); }
    list_program(from, to);
}

static int load_file(const char *name);
static int save_file(const char *name);
static void file_arg(char *name) {
    Val v = eval_str();
    int n = v.len < 100 ? v.len : 100;
    memcpy(name, v.s, n); name[n] = 0;
    vfree(&v);
    while (accept(',')) eval_num();        // ,8 and ,8,1 on a C64
}

static void start_run(int line) {
    clear_all();
    if (!nlines) { halted = 1; return; }
    if (line >= 0) goto_line(line);
    else { li = 0; p = lines[0].tok; }
    jumped = 1;
}

static void st_files(void) {
    FILE *d = fopen_("", MODE_READ, 0);
    if (!d) error(E_FILE);
    static union { FILE_INFO fi; u8 raw[1024]; } e;
    new_line_if_needed();
    for (;;) {
        UINTN n = sizeof e;
        if (ERR(d->Read(d, &n, &e)) || n == 0) break;
        CHAR16 *nm = e.fi.Name;
        if (nm[0] == '.') continue;
        int len = 0;
        while (nm[len]) { out_char(nm[len] < 127 ? (u8)nm[len] : '?'); len++; }
        if (e.fi.Attribute & ATTR_DIR) { out_text("<DIR>"); len += 5; }
        spaces(20 - len % 20);
    }
    d->Close(d);
    new_line_if_needed();
}

static void statement(void) {
    u8 c = *p;
    if (is_letter(c)) { st_let(); return; }
    if (c < 0x80) error(E_SYNTAX);
    p++;
    char name[104];
    switch (c - 0x80) {
    case T_PRINT: st_print(); break;
    case T_LET: st_let(); break;
    case T_IF: st_if(); break;
    case T_GOTO: goto_line(read_linenum()); break;
    case T_GO: expect(TOK(TO)); goto_line(read_linenum()); break;
    case T_GOSUB: {
        int n = read_linenum();
        if (ngosub == 256) error(E_MEMORY);
        gosubs[ngosub++] = (Pos){ li, p };
        goto_line(n);
        break;
    }
    case T_RETURN:
        if (!ngosub) error(E_RETURN);
        ngosub--;
        li = gosubs[ngosub].li; p = gosubs[ngosub].p;
        break;
    case T_FOR: st_for(); break;
    case T_NEXT: st_next(); break;
    case T_REM: while (*p) p++; break;
    case T_DATA: skip_stmt(); break;
    case T_READ: st_read(); break;
    case T_RESTORE: st_restore(); break;
    case T_INPUT: st_input(0); break;
    case T_LINE:
        if (accept(TOK(INPUT))) { st_input(1); break; }
        st_line_graphics(); break;
    case T_GET: st_get(); break;
    case T_DIM: st_dim(); break;
    case T_ON: st_on(); break;
    case T_DEF: st_def(); break;
    case T_DEFINT: st_deftype('i'); break;
    case T_DEFSNG: st_deftype('n'); break;
    case T_DEFDBL: st_deftype('d'); break;
    case T_DEFSTR: st_deftype('s'); break;
    case T_POKE: { int a = eval_int(); expect(','); poke(a, eval_int()); break; }
    case T_END: halted = 1; cont_li = li; cont_p = p; close_all(); break;
    case T_STOP:
        new_line_if_needed();
        if (classic) { out_text("BREAK IN "); } else { out_text("Break in "); }
        { char t[12]; fmt_num(cur_line_num(), t); out_text(t + 1); }
        newline();
        halted = 1; cont_li = li; cont_p = p;
        break;
    case T_CONT:
        if (cont_li < -1) error(E_CONT);
        li = cont_li; p = cont_p;
        if (li < 0) { halted = 1; }
        break;
    case T_RUN:
        sp();
        if (*p == '"') { file_arg(name); if (!load_file(name)) error(E_FILE); start_run(-1); }
        else if (is_digit(*p)) start_run(read_linenum());
        else start_run(-1);
        break;
    case T_LIST: st_list(); break;
    case T_NEW: new_program(); halted = 1; li = -1; break;
    case T_CLR: case T_CLEAR: skip_stmt(); clear_all(); break;
    case T_LOAD: file_arg(name); if (!load_file(name)) error(E_FILE); halted = 1; li = -1; break;
    case T_SAVE: file_arg(name); if (!save_file(name)) error(E_FILE); break;
    case T_VERIFY: case T_WAIT: case T_KEY: case T_OPTION: case T_SOUND: case T_PLAY:
    case T_TRON: case T_TROFF: case T_BEEP:
        skip_stmt(); break;
    case T_WIDTH: { int w = eval_int(); if (w != 40 && w != 80) error(E_QTY); width = w < scr_cols ? w : scr_cols; skip_stmt(); break; }
    case T_SCREEN: st_screen(); break;
    case T_PSET: case T_PRESET: {
        need_graphics();
        int x, y;
        read_xy(&x, &y);
        gpset(x, y, colour_arg(c == TOK(PSET) ? gfg : 0));
        lastx = x; lasty = y;
        gmaybe_show();
        break;
    }
    case T_CIRCLE: st_circle(); break;
    case T_PAINT: st_paint(); break;
    case T_DRAW: st_draw(); break;
    case T_WRITE: st_write(); break;
    case T_KILL: st_kill(); break;
    case T_RESUME: st_resume(); break;
    case T_ERROR: st_error(); break;
    case T_CLS: cls(); break;
    case T_LOCATE: st_locate(); break;
    case T_COLOR: st_color(); break;
    case T_RANDOMIZE:
        if (at_end()) rnd_seed((double)now_ms());
        else rnd_seed(eval_num());
        break;
    case T_SWAP: {
        Ref a = get_ref(); expect(','); Ref b = get_ref();
        if (a.type != b.type && (a.type == 's' || b.type == 's')) error(E_TYPE);
        if (a.type == 's') { SS t = *a.s; *a.s = *b.s; *b.s = t; }
        else { double t = *a.n; *a.n = *b.n; *b.n = t; }
        break;
    }
    case T_ERASE:
        do {
            Name nm; read_name(&nm);
            Arr **pp = &arrs;
            while (*pp && !name_eq(&(*pp)->nm, &nm)) pp = &(*pp)->next;
            if (!*pp) error(E_QTY);
            Arr *a = *pp; *pp = a->next;
            if (a->s) { for (int i = 0; i < a->total; i++) free(a->s[i].s); free(a->s); }
            free(a->n); free(a);
        } while (accept(','));
        break;
    case T_WHILE: {
        u8 *start = p - 1;
        Val cv = eval();
        int t = cv.str ? cv.len > 0 : cv.n != 0;
        vfree(&cv);
        if (t) {
            if (nwhile == 64) error(E_MEMORY);
            whiles[nwhile++] = (Pos){ li, start };
        } else skip_block(TOK(WHILE), TOK(WEND));
        break;
    }
    case T_WEND:
        if (!nwhile) error(E_WEND);
        nwhile--;
        li = whiles[nwhile].li; p = whiles[nwhile].p;
        jumped = 1;
        break;
    case T_SLEEP: {
        double s = at_end() ? 1 : eval_num();
        u64 ms = (u64)(s * 1000);
        while (ms > 0 && !broken) {
            u64 step = ms > 50 ? 50 : ms;
            sleep_ms(step); ms -= step;
            poll_keys();
            if (kq_head != kq_tail && !at_end()) break;
        }
        break;
    }
    case T_FILES: st_files(); break;
    case T_SYSTEM: case T_BYE: case T_QUIT: quit = 1; halted = 1; break;
    case T_SYS: unsupported("SYS (machine code)");
    case T_OPEN: st_open(); break;
    case T_CLOSE: st_close(); break;
    case T_CMD: unsupported("CMD (printing to a device)");
    default: error(E_SYNTAX);
    }
}

// basic -slow: about as fast as a Commodore 64, for games written for its speed. A C64 runs
// roughly a thousand simple statements a second (FOR I=1 TO 1000:NEXT takes about a second).
static int speed_limit;                         // statements a second; 0 = as fast as it goes
static void pace(void) {
    if (++pace_n & 7) return;
    u64 now = time_us(), due = pace_t0 + pace_n * 1000000 / (u64)speed_limit;
    if (!pace_t0 || now > due + 200000) { pace_t0 = now; pace_n = 0; return; }   // waited for a key: count afresh
    if (due <= now) return;
    flush();
    if (gdirty) gshow();
    while (time_us() < due && !broken) poll_keys();
}
static void exec(void) {
    halted = 0;
    broken = 0;
    int count = 0;
    while (!halted && !quit) {
        sp();
        u8 c = *p;
        if (c == ':') { p++; continue; }
        if (c == 0) {
            if (li < 0) { cont_li = -2; break; }
            if (++li >= nlines) {               // the end of the program
                if (in_handler) { in_handler = 0; li = nlines - 1; error(E_NORESUME); }
                close_all();
                cont_li = -2;
                break;
            }
            p = lines[li].tok;
            continue;
        }
        if (++count >= 100) { count = 0; poll_keys(); }
        if (broken) {
            new_line_if_needed();
            out_text(timed_out ? "Stopped after 20 seconds" : classic ? "BREAK" : "Break");
            if (li >= 0) { char t[12]; fmt_num(lines[li].num, t); out_text(classic ? " IN " : " in "); out_text(t + 1); }
            newline();
            cont_li = li; cont_p = p;
            halted = 1;
            break;
        }
        jumped = 0;
        stmt_li = li; stmt_p = p;               // where RESUME goes back to
        statement();
        if (speed_limit) pace();
        if (broken) continue;
        if (halted) break;
        if (jumped) continue;
        sp();
        if (*p == TOK(ELSE) || *p == TOK(REM)) while (*p) p++;     // ELSE after a true IF; ' comment
        else if (*p != ':' && *p != 0) error(E_SYNTAX);
    }
    if (gdirty) gshow();
}
// exec, with errors going to the program's ON ERROR GOTO line when it has one
static void run_exec(void) {
    u64 outer[30];
    memcpy(outer, jb, sizeof jb);
    if (b_setjmp(jb) && !trap_error()) { memcpy(jb, outer, sizeof jb); b_longjmp(jb, 1); }
    exec();
    memcpy(jb, outer, sizeof jb);
}

// ================================================================ loading and saving
// Program text with keywords spelled out; PETSCII codes in strings become {name} in classic mode.
static void detok_line(Line *l, char *out, int max) {
    int n = 0, q = 0, raw = 0;
#define PUT(c) do { if (n < max - 1) out[n++] = (char)(c); } while (0)
    for (u8 *t = l->tok; *t; t++) {
        u8 c = *t;
        if (raw || q || c < 0x80) {
            if (c == '"' && !raw) q = !q;
            if ((q || raw) && classic && (c < 32 || c >= 128)) {
                const char *nm = 0;
                for (int i = 0; i < NPET; i++) if (pet_names[i].c == c) { nm = pet_names[i].n; break; }
                PUT('{');
                if (nm) for (; *nm; nm++) PUT(*nm);
                else { PUT('$'); PUT("0123456789abcdef"[c >> 4]); PUT("0123456789abcdef"[c & 15]); }
                PUT('}');
            } else PUT(c);
            continue;
        }
        int k = c - 0x80;
        if (k >= T_COUNT) { PUT('?'); continue; }
        if (k == T_REM && t[1] == '\'') { raw = 1; continue; }
        for (const char *w = k == T_PI ? "{pi}" : kw_name[k]; *w; w++) PUT(*w);
        if (k == T_REM || k == T_DATA) raw = (k == T_REM) ? 1 : 0;
    }
    out[n] = 0;
#undef PUT
}

static int save_file(const char *name) {
    char fname[110];
    scpy(fname, name);
    int dot = 0;
    for (char *q = fname; *q; q++) if (*q == '.') dot = 1;
    if (!dot) scat(fname, ".bas");
    if (!valid_path(fname)) return 0;
    UINTN cap = 1024, len = 0;
    for (int i = 0; i < nlines; i++) cap += 1300;
    char *buf = malloc(cap);
    if (!buf) error(E_MEMORY);
    char line[1200];
    for (int i = 0; i < nlines; i++) {
        char num[12]; int k = 0, v = lines[i].num;
        do { num[k++] = (char)('0' + v % 10); v /= 10; } while (v);
        while (k) buf[len++] = num[--k];
        buf[len++] = ' ';
        detok_line(&lines[i], line, sizeof line);
        for (char *q = line; *q; q++) buf[len++] = *q;
        buf[len++] = '\n';
    }
    int ok = write_file(fname, buf, len);
    free(buf);
    return ok;
}

// C64 .PRG: two bytes of load address, then lines of [next][number][tokens...0].
static const char *c64_tokens[] = {
    "END","FOR","NEXT","DATA","INPUT#","INPUT","DIM","READ","LET","GOTO","RUN","IF","RESTORE","GOSUB",
    "RETURN","REM","STOP","ON","WAIT","LOAD","SAVE","VERIFY","DEF","POKE","PRINT#","PRINT","CONT","LIST",
    "CLR","CMD","SYS","OPEN","CLOSE","GET","NEW","TAB(","TO","FN","SPC(","THEN","NOT","STEP","+","-","*",
    "/","^","AND","OR",">","=","<","SGN","INT","ABS","USR","FRE","POS","SQR","RND","LOG","EXP","COS","SIN",
    "TAN","ATN","PEEK","LEN","STR$","VAL","ASC","CHR$","LEFT$","RIGHT$","MID$","GO" };
static char *c64_prg_to_text(const u8 *d, UINTN n) {
    char *out = malloc(n * 8 + 64);
    if (!out) return 0;
    UINTN o = 0, i = 2;
    while (i + 4 <= n) {
        if (d[i] == 0 && d[i + 1] == 0) break;
        int num = d[i + 2] | d[i + 3] << 8;
        i += 4;
        char t[8]; int k = 0;
        do { t[k++] = (char)('0' + num % 10); num /= 10; } while (num);
        while (k) out[o++] = t[--k];
        out[o++] = ' ';
        int q = 0, raw = 0;
        while (i < n && d[i]) {
            u8 c = d[i++];
            if (c == '"' && !raw) q = !q;
            if (q || raw || c < 0x80) { out[o++] = (char)c; continue; }
            if (c == 0xff) { out[o++] = (char)0xff; continue; }
            int idx = c - 0x80;
            if (idx < (int)(sizeof c64_tokens / sizeof *c64_tokens))
                for (const char *w = c64_tokens[idx]; *w; w++) out[o++] = *w;
            if (c == 0x8f) raw = 1;          // REM
        }
        i++;
        out[o++] = '\n';
    }
    out[o] = 0;
    return out;
}

// GW-BASIC tokenized .BAS: 0xFF, then lines of [next][number][tokens...0].
static const char *gw_tok1[] = {          // 0x81 ..
    "END","FOR","NEXT","DATA","INPUT","DIM","READ","LET","GOTO","RUN","IF","RESTORE","GOSUB","RETURN",
    "REM","STOP","PRINT","CLEAR","LIST","NEW","ON","WAIT","DEF","POKE","CONT","","","OUT","LPRINT","LLIST",
    "","WIDTH","ELSE","TRON","TROFF","SWAP","ERASE","EDIT","ERROR","RESUME","DELETE","AUTO","RENUM","DEFSTR",
    "DEFINT","DEFSNG","DEFDBL","LINE","WHILE","WEND","CALL","","","","WRITE","OPTION","RANDOMIZE","OPEN",
    "CLOSE","LOAD","MERGE","SAVE","COLOR","CLS","MOTOR","BSAVE","BLOAD","SOUND","BEEP","PSET","PRESET",
    "SCREEN","KEY","LOCATE","","TO","THEN","TAB(","STEP","USR","FN","SPC(","NOT","ERL","ERR","STRING$",
    "USING","INSTR","'","VARPTR","CSRLIN","POINT","OFF","INKEY$","","","","","","","",">","=","<","+","-",
    "*","/","^","AND","OR","XOR","EQV","IMP","MOD","\\" };
static const char *gw_tokff[] = {         // 0xFF 0x81 ..
    "LEFT$","RIGHT$","MID$","SGN","INT","ABS","SQR","RND","SIN","LOG","EXP","COS","TAN","ATN","FRE","INP",
    "POS","LEN","STR$","VAL","ASC","CHR$","PEEK","SPACE$","OCT$","HEX$","LPOS","CINT","CSNG","CDBL","FIX",
    "PEN","STICK","STRIG","EOF","LOC","LOF" };
static const char *gw_tokfe[] = {         // 0xFE 0x81 ..
    "FILES","FIELD","SYSTEM","NAME","LSET","RSET","KILL","PUT","GET","RESET","COMMON","CHAIN","DATE$",
    "TIME$","PAINT","COM","CIRCLE","DRAW","PLAY","TIMER","ERDEV","IOCTL","CHDIR","MKDIR","RMDIR","SHELL",
    "ENVIRON","VIEW","WINDOW","PMAP","PALETTE","LCOPY","CALLS" };
static const char *gw_tokfd[] = { "CVI","CVS","CVD","MKI$","MKS$","MKD$" };
static double mbf(const u8 *b, int bytes) {         // Microsoft Binary Format number
    int ex = b[bytes - 1];
    if (!ex) return 0;
    u64 m = 0;
    for (int i = bytes - 2; i >= 0; i--) m = m << 8 | (i == bytes - 2 ? (b[i] & 0x7f) | 0x80 : b[i]);
    double v = (double)m;
    v = m_ldexp(v, ex - 128 - (bytes - 1) * 8);
    return (b[bytes - 2] & 0x80) ? -v : v;
}
static char *gw_bas_to_text(const u8 *d, UINTN n) {
    char *out = malloc(n * 10 + 64);
    if (!out) return 0;
    UINTN o = 0, i = 1;
    while (i + 4 <= n) {
        if (d[i] == 0 && d[i + 1] == 0) break;
        int num = d[i + 2] | d[i + 3] << 8;
        i += 4;
        char t[40]; int k = 0;
        do { t[k++] = (char)('0' + num % 10); num /= 10; } while (num);
        while (k) out[o++] = t[--k];
        out[o++] = ' ';
        int q = 0, raw = 0;
#define WORD(w) do { const char *w_ = (w); \
            if (o && (is_letter(out[o - 1]) || is_digit(out[o - 1]) || out[o - 1] == '"') && is_letter(*w_)) out[o++] = ' '; \
            for (; *w_; w_++) out[o++] = *w_; \
            if (is_letter(out[o - 1]) && i < n && (is_letter(d[i]) || is_digit(d[i]))) out[o++] = ' '; } while (0)
        while (i < n && d[i]) {
            u8 c = d[i++];
            if (q || raw) { if (c == '"') q = 0; out[o++] = (char)c; continue; }
            if (c == '"') { q = 1; out[o++] = '"'; continue; }
            if (c == ':' && i < n && (d[i] == 0xa1 || (d[i] == 0x8f && i + 1 < n && d[i + 1] == 0xd9))) continue;
            if (c >= 0x20 && c < 0x7f) { out[o++] = (char)c; continue; }
            if (c >= 0x11 && c <= 0x1b) { out[o++] = (char)('0' + c - 0x11); if (c == 0x1b) { out[o - 1] = '1'; out[o++] = '0'; } continue; }
            if (c == 0x0f) { fmt_num(d[i++], t); for (char *s = t + 1; *s; s++) out[o++] = *s; continue; }
            if (c == 0x0e || c == 0x0d || c == 0x1c) {
                int v = d[i] | d[i + 1] << 8;
                i += 2;
                if (c == 0x1c && v > 32767) v -= 65536;
                fmt_num(v, t);
                for (char *s = t[0] == ' ' ? t + 1 : t; *s; s++) out[o++] = *s;
                continue;
            }
            if (c == 0x0b || c == 0x0c) {
                int v = d[i] | d[i + 1] << 8, base = c == 0x0c ? 16 : 8;
                i += 2;
                out[o++] = '&'; out[o++] = c == 0x0c ? 'H' : 'O';
                char h[8]; int hn = 0;
                do { int dd = v % base; h[hn++] = (char)(dd < 10 ? '0' + dd : 'A' + dd - 10); v /= base; } while (v);
                while (hn) out[o++] = h[--hn];
                continue;
            }
            if (c == 0x1d || c == 0x1f) {
                int b = c == 0x1d ? 4 : 8;
                fmt_num(mbf(d + i, b), t);
                i += b;
                for (char *s = t[0] == ' ' ? t + 1 : t; *s; s++) out[o++] = *s;
                if (c == 0x1f) out[o++] = '#';
                continue;
            }
            const char *w = 0;
            if (c == 0xff || c == 0xfe || c == 0xfd) {
                u8 e = d[i++];
                int idx = e - 0x81;
                if (c == 0xff && idx >= 0 && idx < (int)(sizeof gw_tokff / sizeof *gw_tokff)) w = gw_tokff[idx];
                if (c == 0xfe && idx >= 0 && idx < (int)(sizeof gw_tokfe / sizeof *gw_tokfe)) w = gw_tokfe[idx];
                if (c == 0xfd && idx >= 0 && idx < (int)(sizeof gw_tokfd / sizeof *gw_tokfd)) w = gw_tokfd[idx];
            } else if (c >= 0x81 && c - 0x81 < (int)(sizeof gw_tok1 / sizeof *gw_tok1)) w = gw_tok1[c - 0x81];
            if (!w || !*w) { out[o++] = '?'; continue; }
            if (c == 0xb1 && i < n && d[i] == 0xe9) i++;          // WHILE is stored with a '+' after it
            if (c == 0x8f && i < n && d[i] == 0xd9) { i++; c = 0xd9; }          // ' is stored as REM + 0xD9
            if (c == 0x8f || c == 0xd9) { WORD(c == 0xd9 ? "'" : "REM"); raw = 1; continue; }
            WORD(w);
        }
#undef WORD
        i++;
        out[o++] = '\n';
    }
    out[o] = 0;
    return out;
}

static int ends_with(const char *s, const char *suf) {
    int a = slen(s), b = slen(suf);
    return a >= b && sieq(s + a - b, suf);
}

// Loads a program: plain text, a C64 .PRG, or a GW-BASIC tokenized .BAS.
static int load_file(const char *name) {
    char fname[110];
    scpy(fname, name);
    if (!valid_path(fname)) return 0;
    UINTN n;
    u8 *d = (u8 *)read_file(fname, &n);
    int dot = 0;
    for (const char *q = name; *q; q++) if (*q == '.') dot = 1;
    if (!d && !dot) { scpy(fname, name); scat(fname, ".bas"); d = (u8 *)read_file(fname, &n); }
    if (!d && !dot) { scpy(fname, name); scat(fname, ".prg"); d = (u8 *)read_file(fname, &n); }
    if (!d) return 0;

    char *text = (char *)d;
    int mode = -1;
    if (n > 0 && d[0] == 0xfe) { free(d); error(E_PROTECTED); }
    if (n > 3 && d[0] == 0xff) { text = gw_bas_to_text(d, n); mode = 0; }
    else if (n > 4 && (ends_with(fname, ".prg") || (d[1] >= 0x04 && d[1] <= 0x20 && d[0] == 0x01))) {
        text = c64_prg_to_text(d, n); mode = 1;
    }
    if (text != (char *)d) free(d);
    if (!text) error(E_MEMORY);

    // Pick the mode for a text program: tokenize GW-style and look for signs of C64-style code.
    if (forced_mode >= 0) mode = forced_mode;
    if (mode < 0) {
        classic = 0;
        hint_classic = 0;
        u8 tok[MAXTOK];
        for (char *s = text; *s;) {
            char *e = s;
            while (*e && *e != '\n') e++;
            char save = *e; *e = 0;
            char *t = s;
            while (*t == ' ' || *t == '\t') t++;
            while (is_digit(*t)) t++;
            tokenize(t, tok);
            *e = save;
            s = *e ? e + 1 : e;
        }
        mode = hint_classic > 0;
    }
    classic = mode;

    new_program();
    int numbered = 0, unnumbered = 0, auto_num = 0;
    for (char *s = text; *s;) {
        char *e = s;
        while (*e && *e != '\n') e++;
        char save = *e; *e = 0;
        char *t = s;
        int len = slen(t);
        while (len > 0 && (t[len - 1] == '\r' || t[len - 1] == ' ' || t[len - 1] == 0x1a)) t[--len] = 0;
        while (*t == ' ' || *t == '\t') t++;
        if (*t) {
            if (is_digit(*t)) {
                int num = 0;
                while (is_digit(*t)) num = num * 10 + (*t++ - '0');
                if (*t == ' ') t++;
                numbered++;
                store_line(num, t);
                auto_num = num;
            } else {                       // a program without line numbers: number it 10, 20, 30...
                unnumbered++;
                auto_num = (auto_num / 10 + 1) * 10;
                store_line(auto_num, t);
            }
        }
        *e = save;
        s = *e ? e + 1 : e;
    }
    free(text);
    if (numbered && unnumbered) {
        new_line_if_needed();
        out_text(classic ? "?SOME LINES HAVE NO LINE NUMBER" : "Warning: some lines have no line number");
        newline();
    }
    return 1;
}

// ================================================================ main loop
static void report_error(void) {
    new_line_if_needed();
    int ln = cur_line_num();
    if (classic) {
        out_char('?');
        out_text(err_c64[errcode]);
        out_text(" ERROR");
    } else out_text(err_gw[errcode]);
    if (errcode == E_UNSUP && errwhat) { out_text(": "); out_text(errwhat); }
    if (ln >= 0) {
        char t[12]; fmt_num(ln, t);
        out_text(classic ? " IN " : " in ");
        out_text(t + 1);
    }
    newline();
    errwhat = 0;
    halted = 1;
    li = -1;
    rvs = 0;
}

static void ready(void) {
    new_line_if_needed();
    out_text(classic ? "READY." : "Ok");
    newline();
}

static char startfile[110];
static int stage;

static void interpreter(void) {
    if (b_setjmp(jb)) { report_error(); if (run_only) return; ready(); }
    if (stage == 0) {
        stage = 1;
        if (startfile[0]) {
            if (!load_file(startfile)) {
                out_text(classic ? "?FILE NOT FOUND ERROR" : "File not found");
                newline();
            } else {
                start_run(-1);
                if (!halted) run_exec();
            }
        }
        if (run_only) { new_line_if_needed(); return; }
        ready();
    }
    char line[260];
    while (!quit) {
        if (read_input_line(line, sizeof line) < 0) { broken = 0; continue; }
        char *s = line;
        while (*s == ' ') s++;
        if (!*s) continue;
        if (is_digit(*s)) {
            int num = 0;
            while (is_digit(*s)) { num = num * 10 + (*s++ - '0'); if (num > 63999) { num = -1; break; } }
            if (num < 0) error(E_SYNTAX);
            if (*s == ' ') s++;
            store_line(num, s);
            clear_all();                   // editing the program clears variables, like the originals
            continue;
        }
        tokenize(s, imm);
        li = -1;
        p = imm;
        run_exec();
        if (!quit) ready();
    }
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    con_size(&scr_cols, &scr_rows);
    width = scr_cols;
    memset(scr, 32, sizeof scr);
    memset(colram, 14, sizeof colram);
    ti_start_ms = now_ms();
    rnd_seed((double)ti_start_ms + 1);
    for (int i = 0; i < 26; i++) deftype[i] = 'n';

    // Arguments: [-c64|-gw] [file]
    char *a = args;
    while (*a) {
        while (*a == ' ') a++;
        char *e = a;
        while (*e && *e != ' ') e++;
        char save = *e; *e = 0;
        if (sieq(a, "-c64") || sieq(a, "-classic")) forced_mode = 1;
        else if (sieq(a, "-run")) { run_only = 1; deadline = time_us() + 20000000; }
        else if (sieq(a, "-gw")) forced_mode = 0;
        else if (sieq(a, "-slow")) speed_limit = 1000;
        else if (a[0] == '-' && upper(a[1]) == 'S' && upper(a[2]) == 'L' && a[5] == '=') {   // -slow=N statements a second
            speed_limit = 0;
            for (const char *d = a + 6; *d >= '0' && *d <= '9'; d++) speed_limit = speed_limit * 10 + (*d - '0');
        }
        else if (*a) { int n = slen(a) < 100 ? slen(a) : 100; memcpy(startfile, a, n); startfile[n] = 0; }
        *e = save;
        a = e;
    }
    classic = forced_mode == 1;
    if (classic) width = scr_cols < 40 ? scr_cols : 40;

    apply_attr();
    if (!startfile[0] && !run_only) {
        if (classic) {
            out_text("    **** TRYONOS BASIC V2 ****"); newline();
            out_text(" C64 AND MICROSOFT BASIC COMPATIBLE"); newline();
        } else {
            out_text("TryonOS BASIC - runs Microsoft, GW-BASIC and C64 BASIC programs"); newline();
        }
        out_text(classic ? " TYPE BYE TO LEAVE" : "Type BYE to leave, FILES to list programs.");
        newline();
    }
    interpreter();
    close_all();
    if (gmode) gfx_end();
    con_attr(0x07);
    return 0;
}
