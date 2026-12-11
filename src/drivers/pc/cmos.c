// Driver: the PC's battery-backed clock (the "CMOS" real-time clock, ports 0x70/0x71).
// Gives: CLOCK. We read it once at start and count on from there with the CPU's timer, which
// also gives the parts of a second the clock itself doesn't have.
#include "../driver.h"

static u8 cmos(u8 reg) { outb(0x70, reg); return inb(0x71); }
static i64 start_secs;                          // seconds since 1970 when we read the clock
static u64 start_us;

// Days since 1970-01-01 <-> a date (Howard Hinnant's algorithms).
static i64 days_from_date(i64 y, int m, int d) {
    y -= m <= 2;
    i64 era = (y >= 0 ? y : y - 399) / 400;
    i64 yoe = y - era * 400;
    i64 doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    i64 doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
static void date_from_days(i64 z, int *y, int *m, int *d) {
    z += 719468;
    i64 era = (z >= 0 ? z : z - 146096) / 146097;
    i64 doe = z - era * 146097;
    i64 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    i64 doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    i64 mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yoe + era * 400 + (*m <= 2));
}

static int get(EFI_TIME *t) {
    u64 us = timer_us() - start_us;
    i64 s = start_secs + (i64)(us / 1000000);
    int y, mo, d;
    date_from_days(s / 86400, &y, &mo, &d);
    i64 in_day = s % 86400;
    *t = (EFI_TIME){ (u16)y, (u8)mo, (u8)d, (u8)(in_day / 3600), (u8)(in_day / 60 % 60), (u8)(in_day % 60),
                     0, (u32)(us % 1000000) * 1000, 0x7ff, 0, 0 };
    return 1;
}

CLOCK *cmos_clock(void) {
    static CLOCK c = { "CMOS clock", get };
    u8 r[7], again[7];
    for (int tries = 0; tries < 5; tries++) {   // read until two reads agree (it ticks under us)
        while (cmos(0x0a) & 0x80) ;             // an update is happening
        static const u8 regs[7] = { 0x00, 0x02, 0x04, 0x07, 0x08, 0x09, 0x32 };
        for (int i = 0; i < 7; i++) r[i] = cmos(regs[i]);
        while (cmos(0x0a) & 0x80) ;
        for (int i = 0; i < 7; i++) again[i] = cmos(regs[i]);
        int same = 1;
        for (int i = 0; i < 7; i++) if (r[i] != again[i]) same = 0;
        if (same) break;
    }
    u8 b = cmos(0x0b);
    int pm = r[2] & 0x80;
    r[2] &= 0x7f;
    if (!(b & 4))                               // BCD: 0x59 means 59
        for (int i = 0; i < 7; i++) r[i] = (u8)((r[i] >> 4) * 10 + (r[i] & 15));
    if (!(b & 2)) r[2] = (u8)(r[2] % 12 + (pm ? 12 : 0));   // a 12-hour clock
    int century = r[6] >= 19 && r[6] <= 21 ? r[6] : 20;
    start_secs = days_from_date(century * 100 + r[5], r[4], r[3]) * 86400 + r[2] * 3600 + r[1] * 60 + r[0];
    start_us = timer_us();
    return &c;
}
