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
 X(OCTS,"OCT$",0) X(TIMER,"TIMER",0) X(CSRLIN,"CSRLIN",0) X(LCASES,"LCASE$",0) X(UCASES,"UCASE$",0)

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
       E_UNSUP, E_PROTECTED };
static const char *err_c64[] = {
    "SYNTAX", "RETURN WITHOUT GOSUB", "OUT OF DATA", "ILLEGAL QUANTITY", "OVERFLOW", "OUT OF MEMORY",
    "UNDEF'D STATEMENT", "BAD SUBSCRIPT", "REDIM'D ARRAY", "DIVISION BY ZERO", "ILLEGAL DIRECT",
    "TYPE MISMATCH", "STRING TOO LONG", "CAN'T CONTINUE", "UNDEF'D FUNCTION", "NEXT WITHOUT FOR",
    "FILE NOT FOUND", "WEND WITHOUT WHILE", "WHILE WITHOUT WEND", "NOT SUPPORTED", "PROTECTED FILE" };
static const char *err_gw[] = {
    "Syntax error", "RETURN without GOSUB", "Out of DATA", "Illegal function call", "Overflow",
    "Out of memory", "Undefined line number", "Subscript out of range", "Duplicate Definition",
    "Division by zero", "Illegal direct", "Type mismatch", "String too long", "Can't continue",
    "Undefined user function", "NEXT without FOR", "File not found", "WEND without WHILE",
    "WHILE without WEND", "Feature not supported", "Protected file" };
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
__attribute__((noreturn)) static void error(int e) { errcode = e; b_longjmp(jb, 1); }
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

static void apply_attr(void) { con_attr(rvs ? ((fg & 7) << 4) | bg : fg | (bg & 7) << 4); }
static void cursor_pos(int *c, int *r) { flush(); *c = ST->ConOut->Mode->CursorColumn; *r = ST->ConOut->Mode->CursorRow; }
static void newline(void) { putw('\r'); putw('\n'); col = 0; flush(); }
static void out_glyph(CHAR16 w) {
    putw(w);
    if (++col >= width) { if (width < scr_cols) newline(); else col = 0; }
}
static void cls(void) { apply_attr(); con_clear(); col = 0; memset(scr, 32, sizeof scr); }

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
    con_goto(c, r);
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
            case 19: con_goto(0, 0); col = 0; return;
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
            case 11: con_goto(0, 0); col = 0; return;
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
            p[2] != '$' && p[2] != '(' && p[2] != '%') { p += 2; return num_v(0); }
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

static void tab_to(int target) {
    if (target < col) { if (classic) return; newline(); }
    spaces(target - col);
}
static void st_print(void) {
    sp();
    if (*p == '#') unsupported("PRINT# (files)");
    if (*p == TOK(USING)) unsupported("PRINT USING");
    int nl = 1;
    for (;;) {
        sp();
        u8 c = *p;
        if (c == 0 || c == ':' || c == TOK(ELSE) || c == TOK(REM)) break;
        if (c == ';') { p++; nl = 0; continue; }
        if (c == ',') {
            p++; nl = 0;
            int zone = classic ? 10 : 14, next = (col / zone + 1) * zone;
            if (next >= width) newline(); else spaces(next - col);
            continue;
        }
        if (c == TOK(TAB) || c == TOK(SPC)) {
            p++;
            int n = eval_int();
            expect(')');
            if (n < 0 || n > 255) error(E_QTY);
            if (c == TOK(SPC)) spaces(n); else tab_to(classic ? n : n - 1);
            nl = 0;
            continue;
        }
        Val v = eval();
        if (v.str) { for (int i = 0; i < v.len; i++) out_char((u8)v.s[i]); vfree(&v); }
        else { char t[40]; fmt_num(v.n, t); scat(t, " "); for (char *q = t; *q; q++) out_glyph((u8)*q); }
        nl = 1;
    }
    if (nl) newline();
}

static int read_input_line(char *buf, int max) {
    flush();
    int n = readline(buf, max);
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
    if (*p == '#') unsupported("INPUT# (files)");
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
    if (*p == '#') unsupported("GET# (files)");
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

static void st_on(void) {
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
    con_goto(c, r);
    col = c % width;
}
static void st_color(void) {
    sp();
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
        unsupported("LINE (graphics)");
    case T_GET: st_get(); break;
    case T_DIM: st_dim(); break;
    case T_ON: st_on(); break;
    case T_DEF: st_def(); break;
    case T_DEFINT: st_deftype('i'); break;
    case T_DEFSNG: st_deftype('n'); break;
    case T_DEFDBL: st_deftype('d'); break;
    case T_DEFSTR: st_deftype('s'); break;
    case T_POKE: { int a = eval_int(); expect(','); poke(a, eval_int()); break; }
    case T_END: halted = 1; cont_li = li; cont_p = p; break;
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
    case T_SCREEN: { int m = eval_int(); skip_stmt(); if (m) unsupported("SCREEN (graphics)"); break; }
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
    case T_OPEN: case T_CLOSE: case T_CMD: unsupported("files and devices (OPEN/CLOSE/CMD)");
    default: error(E_SYNTAX);
    }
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
            if (li < 0 || ++li >= nlines) { cont_li = -2; break; }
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
        statement();
        if (broken) continue;
        if (halted) break;
        if (jumped) continue;
        sp();
        if (*p == TOK(ELSE) || *p == TOK(REM)) while (*p) p++;     // ELSE after a true IF; ' comment
        else if (*p != ':' && *p != 0) error(E_SYNTAX);
    }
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
                if (!halted) exec();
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
        exec();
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
    con_attr(0x07);
    return 0;
}
