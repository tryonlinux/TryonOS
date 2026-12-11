// date: show today's date and the time, from the PC's battery-backed clock.
#include "../lib.h"

ABOUT("", "show the date and time")

static const char *days[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
static const char *months[] = { "January", "February", "March", "April", "May", "June", "July",
                                "August", "September", "October", "November", "December" };

// Day of the week (0 = Sunday) for any date, by Sakamoto's method.
static int weekday(int y, int m, int d) {
    static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) y--;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    EFI_TIME t;
    if (ERR(ST->RuntimeServices->GetTime(&t, 0)) || t.Month < 1 || t.Month > 12) {
        print("date: the clock can't be read\n");
        return 1;
    }
    print("%s %d %s %d  %d:", days[weekday(t.Year, t.Month, t.Day)], t.Day, months[t.Month - 1], t.Year, t.Hour);
    print("%c%d:%c%d", '0' + t.Minute / 10, t.Minute % 10, '0' + t.Second / 10, t.Second % 10);
    // The clock may say which time zone it keeps (minutes from UTC); 2047 means it doesn't say.
    if (t.TimeZone != 2047) {
        int z = t.TimeZone < 0 ? -t.TimeZone : t.TimeZone;
        print("  UTC%c%d:%c%d", t.TimeZone < 0 ? '-' : '+', z / 60, '0' + z % 60 / 10, z % 60 % 10);
    }
    print("\n");
    return 0;
}
