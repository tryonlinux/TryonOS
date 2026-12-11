// cal: a calendar.  cal = this month, cal 2027 = a whole year, cal 3 2027 = March 2027.
// (calendar is another name for it)
#include "../lib.h"

ABOUT("[[month] year]", "show a calendar: this month, a month, or a whole year")

static const char *months[] = { "January", "February", "March", "April", "May", "June", "July",
                                "August", "September", "October", "November", "December" };
static int today_y, today_m, today_d;

static int leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
static int days_in(int y, int m) {
    static const int d[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return m == 2 && leap(y) ? 29 : d[m - 1];
}
static int weekday(int y, int m, int d) {           // 0 = Sunday (Sakamoto's method)
    static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) y--;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

// One line (0 = title, 1 = day names, 2..7 = weeks) of a month, 20 characters wide.
static void month_line(int y, int m, int line, int with_year) {
    if (line == 0) {
        char t[40];
        scpy(t, months[m - 1]);
        if (with_year) {
            int l = slen(t), v = y, k = 0; char num[8];
            do { num[k++] = '0' + v % 10; v /= 10; } while (v);
            t[l++] = ' ';
            while (k) t[l++] = num[--k];
            t[l] = 0;
        }
        int pad = (20 - slen(t)) / 2;
        for (int i = 0; i < 20; i++) putch(i >= pad && i - pad < slen(t) ? t[i - pad] : ' ');
        return;
    }
    if (line == 1) { con_attr(0x0b); puts_("Su Mo Tu We Th Fr Sa"); con_attr(0x07); return; }
    int first = weekday(y, m, 1), n = days_in(y, m);
    for (int col = 0; col < 7; col++) {
        int d = (line - 2) * 7 + col - first + 1;
        if (col) putch(' ');
        if (d < 1 || d > n) { puts_("  "); continue; }
        if (y == today_y && m == today_m && d == today_d) con_attr(0x70);     // today
        if (d < 10) putch(' ');
        print("%d", d);
        con_attr(0x07);
    }
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    EFI_TIME t;
    if (!ERR(ST->RuntimeServices->GetTime(&t, 0))) { today_y = t.Year; today_m = t.Month; today_d = t.Day; }
    char *w[3];
    int n = split(args, w, 3), num[2] = { 0, 0 };
    for (int i = 0; i < n && i < 2; i++) for (char *p = w[i]; *p >= '0' && *p <= '9'; p++) num[i] = num[i] * 10 + *p - '0';

    if (n == 1) {                                   // a whole year: 4 rows of 3 months
        int y = num[0];
        if (y < 1 || y > 9999) { print("cal: the year must be 1 to 9999\n"); return 1; }
        for (int i = 0; i < 30; i++) putch(' ');
        print("%d\n\n", y);
        for (int row = 0; row < 4; row++) {
            for (int line = 0; line < 8; line++) {
                for (int c = 0; c < 3; c++) { if (c) puts_("   "); month_line(y, row * 3 + c + 1, line, 0); }
                putch('\n');
            }
        }
        return 0;
    }
    int y = today_y, m = today_m;
    if (n == 2) { m = num[0]; y = num[1]; }
    if (m < 1 || m > 12 || y < 1 || y > 9999) { print("usage: cal, cal <year>, or cal <month> <year>\n"); return 1; }
    for (int line = 0; line < 8; line++) { month_line(y, m, line, 1); putch('\n'); }
    return 0;
}
